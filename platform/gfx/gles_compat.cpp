// See gles_compat.h. Only compiled for the GLES3 backend.
#define CANE_GLES_COMPAT_IMPL
#include <glad/glad.h>
#include "gles_compat.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <unordered_map>
#include <vector>

namespace
{
constexpr GLenum kShaderStorageBuffer = 0x90D2;
constexpr int kTexWidth = 1024;
constexpr int kMaxAttribs = 16;

struct FrameStats
{
    unsigned long long draws = 0, uploads = 0, uploadBytes = 0, allocs = 0, rePoints = 0;
};
FrameStats g_stats;

// ---------------------------------------------------------------- SSBO emulation
struct SsboBuffer
{
    GLsizeiptr size = 0;            // logical size requested by the game
    std::vector<std::uint8_t> data; // shadow copy, padded to 16 bytes; empty until used
    GLuint tex = 0;
    int texRows = 0;
    bool texStale = true;           // texture must be (re)allocated
    std::size_t dirtyLo = SIZE_MAX; // dirty byte range in `data`
    std::size_t dirtyHi = 0;

    std::size_t PaddedSize() const { return (static_cast<std::size_t>(size) + 15u) & ~std::size_t(15); }
    void MarkDirty(std::size_t lo, std::size_t hi)
    {
        dirtyLo = std::min(dirtyLo, lo);
        dirtyHi = std::max(dirtyHi, hi);
    }
    void EnsureShadow()
    {
        const std::size_t padded = PaddedSize();
        if (data.size() != padded)
        {
            data.assign(padded, 0);
            MarkDirty(0, padded);
        }
    }
};

std::unordered_map<GLuint, SsboBuffer> g_ssbos;
GLuint g_ssboTarget = 0;
GLuint g_ssboSlots[kCaneSsboSlots] = {};
GLuint g_unitTexture[kCaneSsboSlots] = {};
GLuint g_dummyTexture = 0;

SsboBuffer& Ssbo(GLuint id) { return g_ssbos[id]; }

// ------------------------------------------------------------- programs & state
struct ProgramInfo
{
    unsigned ssboMask = 0;
    GLint baseVertexLoc = -1;
    GLint appliedBaseVertex = 0;
};
std::unordered_map<GLuint, ProgramInfo> g_programs;
GLuint g_program = 0;
ProgramInfo* g_programInfo = nullptr;

GLuint g_defaultFramebuffer = 0;
GLuint g_arrayBuffer = 0;
GLenum g_activeUnit = GL_TEXTURE0;
constexpr int kTrackedUnits = 48;
GLuint g_bound2D[kTrackedUnits] = {};
std::unordered_map<GLuint, std::pair<GLint, GLint>> g_texSize;

// ------------------------------------------------------------------- VAO state
struct Attrib
{
    bool enabled = false;
    bool integer = false;
    GLuint buffer = 0;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    GLboolean normalized = GL_FALSE;
    GLsizei stride = 0;
    std::uintptr_t offset = 0;
    GLuint divisor = 0;
};
struct VaoState
{
    Attrib attrib[kMaxAttribs];
    GLint appliedBase = 0;
    GLuint appliedInstance = 0;
};
std::unordered_map<GLuint, VaoState> g_vaos;
VaoState* g_vao = nullptr;
GLuint g_vaoId = 0;

int TypeSize(GLenum type)
{
    switch (type)
    {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return 2;
    default: return 4;
    }
}

std::intptr_t EffectiveStride(const Attrib& a)
{
    return a.stride != 0 ? a.stride : static_cast<std::intptr_t>(a.size) * TypeSize(a.type);
}

void ApplyPointer(GLuint index, const Attrib& a, GLint base, GLuint instance)
{
    const std::intptr_t shift = (a.divisor == 0 ? static_cast<std::intptr_t>(base) : static_cast<std::intptr_t>(instance)) * EffectiveStride(a);
    const void* pointer = reinterpret_cast<const void*>(a.offset + shift);
    if (a.integer)
        glad_glVertexAttribIPointer(index, a.size, a.type, a.stride, pointer);
    else
        glad_glVertexAttribPointer(index, a.size, a.type, a.normalized, a.stride, pointer);
}

void ApplyBase(GLint base, GLuint instance)
{
    if (g_vao == nullptr)
        g_vao = &g_vaos[0];
    VaoState& v = *g_vao;
    if (v.appliedBase == base && v.appliedInstance == instance)
        return;
    for (int i = 0; i < kMaxAttribs; ++i)
    {
        const Attrib& a = v.attrib[i];
        if (!a.enabled || a.buffer == 0)
            continue;
        const bool changes = a.divisor == 0 ? (v.appliedBase != base) : (v.appliedInstance != instance);
        if (!changes)
            continue;
        glad_glBindBuffer(GL_ARRAY_BUFFER, a.buffer);
        ApplyPointer(static_cast<GLuint>(i), a, base, instance);
    }
    glad_glBindBuffer(GL_ARRAY_BUFFER, g_arrayBuffer);
    ++g_stats.rePoints;
    v.appliedBase = base;
    v.appliedInstance = instance;
}

void SetBaseVertexUniform(GLint base)
{
    if (g_programInfo != nullptr && g_programInfo->baseVertexLoc >= 0 && g_programInfo->appliedBaseVertex != base)
    {
        glad_glUniform1i(g_programInfo->baseVertexLoc, base);
        g_programInfo->appliedBaseVertex = base;
    }
}

// ------------------------------------------------------------ SSBO texture sync
void EnsureDummyTexture()
{
    if (g_dummyTexture != 0)
        return;
    glad_glGenTextures(1, &g_dummyTexture);
    glad_glBindTexture(GL_TEXTURE_2D, g_dummyTexture);
    const GLint zero[4] = {};
    glad_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, 1, 1, 0, GL_RGBA_INTEGER, GL_INT, zero);
    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

void UploadRows(SsboBuffer& b, int row0, int row1) // inclusive rows
{
    const std::size_t totalTexels = b.data.size() / 16;
    for (int row = row0; row <= row1;)
    {
        const std::size_t first = static_cast<std::size_t>(row) * kTexWidth;
        const std::size_t count = std::min<std::size_t>(kTexWidth, totalTexels - first);
        if (count == static_cast<std::size_t>(kTexWidth))
        {
            // Merge consecutive full rows into one upload.
            int last = row;
            while (last + 1 <= row1 && (static_cast<std::size_t>(last) + 2) * kTexWidth <= totalTexels)
                ++last;
            glad_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, row, kTexWidth, last - row + 1,
                GL_RGBA_INTEGER, GL_INT, b.data.data() + first * 16);
            row = last + 1;
        }
        else
        {
            glad_glTexSubImage2D(GL_TEXTURE_2D, 0, 0, row, static_cast<GLsizei>(count), 1,
                GL_RGBA_INTEGER, GL_INT, b.data.data() + first * 16);
            ++row;
        }
    }
}

// Binds the buffer's texture on its unit (creating/uploading as needed).
bool SyncSlot(int slot) // returns true if the active texture unit was changed
{
    bool touchedUnit = false;
    const GLenum unit = GL_TEXTURE0 + kCaneSsboUnitBase + slot;
    const GLuint id = g_ssboSlots[slot];
    GLuint wanted = 0;

    if (id != 0)
    {
        SsboBuffer& b = Ssbo(id);
        if (b.size > 0)
        {
            b.EnsureShadow();
            const int rows = static_cast<int>((b.data.size() / 16 + kTexWidth - 1) / kTexWidth);
            const bool needAlloc = b.tex == 0 || b.texRows != rows;
            if (needAlloc || b.dirtyLo < b.dirtyHi)
            {
                glad_glActiveTexture(unit);
                touchedUnit = true;
                if (b.tex == 0)
                {
                    glad_glGenTextures(1, &b.tex);
                    glad_glBindTexture(GL_TEXTURE_2D, b.tex);
                    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glad_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                }
                else
                    glad_glBindTexture(GL_TEXTURE_2D, b.tex);
                if (needAlloc)
                {
                    glad_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, kTexWidth, rows, 0, GL_RGBA_INTEGER, GL_INT, nullptr);
                    ++g_stats.allocs;
                    b.texRows = rows;
                    b.dirtyLo = 0;
                    b.dirtyHi = b.data.size();
                }
                const int row0 = static_cast<int>(b.dirtyLo / 16 / kTexWidth);
                const int row1 = static_cast<int>((std::max<std::size_t>(b.dirtyHi, 1) - 1) / 16 / kTexWidth);
                UploadRows(b, row0, std::min(row1, rows - 1));
                ++g_stats.uploads;
                g_stats.uploadBytes += static_cast<unsigned long long>(std::min(row1, rows - 1) - row0 + 1) * kTexWidth * 16;
                b.dirtyLo = SIZE_MAX;
                b.dirtyHi = 0;
                g_unitTexture[slot] = b.tex;
            }
            wanted = b.tex;
        }
    }

    if (wanted == 0)
    {
        EnsureDummyTexture();
        wanted = g_dummyTexture;
    }
    if (g_unitTexture[slot] != wanted)
    {
        glad_glActiveTexture(unit);
        touchedUnit = true;
        glad_glBindTexture(GL_TEXTURE_2D, wanted);
        g_unitTexture[slot] = wanted;
    }
    return touchedUnit;
}

void FlushForDraw()
{
    if (g_programInfo == nullptr || g_programInfo->ssboMask == 0)
        return;
    const unsigned mask = g_programInfo->ssboMask;
    bool touchedUnit = false;
    for (int slot = 0; slot < kCaneSsboSlots; ++slot)
        if (mask & (1u << slot))
            touchedUnit |= SyncSlot(slot);
    if (touchedUnit)
        glad_glActiveTexture(g_activeUnit);
}

void PrepareDraw(GLint base, GLuint instance)
{
    ++g_stats.draws;
    ApplyBase(base, instance);
    SetBaseVertexUniform(base);
    FlushForDraw();
}
GLADloadproc g_realLoader = nullptr;
const GLubyte* (*g_realGetString)(GLenum) = nullptr;
bool g_loading = false;

const GLubyte* APIENTRY LoadTimeGetString(GLenum name)
{
    if (g_loading && name == GL_VERSION)
        return reinterpret_cast<const GLubyte*>("4.3.0 (OpenGL ES, ProjectCane compat)");
    return g_realGetString != nullptr ? g_realGetString(name) : nullptr;
}

void* WrappedLoader(const char* name)
{
    if (std::strcmp(name, "glGetString") == 0)
    {
        g_realGetString = reinterpret_cast<const GLubyte* (*)(GLenum)>(g_realLoader(name));
        return reinterpret_cast<void*>(&LoadTimeGetString);
    }
    return g_realLoader(name);
}
} // namespace

// =============================================================== public interface
int cane_gles_load_glad(GLADloadproc loader)
{
    g_realLoader = loader;
    g_loading = true;
    const int result = gladLoadGLLoader(&WrappedLoader);
    g_loading = false;
    return result;
}

void cane_gles_init(unsigned int defaultFramebuffer)
{
    g_defaultFramebuffer = defaultFramebuffer;
    g_vaos[0];
    g_vao = &g_vaos[0];
    std::cout << "[gles] compat layer ready, default framebuffer " << defaultFramebuffer << std::endl;
}

void cane_gles_register_program(unsigned int program)
{
    ProgramInfo info;
    glad_glUseProgram(program);
    for (int slot = 0; slot < kCaneSsboSlots; ++slot)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "ssboTex%d", slot);
        const GLint loc = glad_glGetUniformLocation(program, name);
        if (loc >= 0)
        {
            glad_glUniform1i(loc, kCaneSsboUnitBase + slot);
            info.ssboMask |= 1u << slot;
        }
    }
    info.baseVertexLoc = glad_glGetUniformLocation(program, "cane_baseVertex");
    if (info.baseVertexLoc >= 0)
        glad_glUniform1i(info.baseVertexLoc, 0);

    struct Block { const char* name; GLuint binding; };
    static const Block blocks[] = { {"CMGL", 0}, {"RO", 1}, {"ROCEL", 1}, {"BlipGroup", 1} };
    for (const Block& block : blocks)
    {
        const GLuint index = glad_glGetUniformBlockIndex(program, block.name);
        if (index != GL_INVALID_INDEX)
            glad_glUniformBlockBinding(program, index, block.binding);
    }

    g_programs[program] = info;
    glad_glUseProgram(g_program);
    g_programInfo = g_program != 0 && g_programs.count(g_program) ? &g_programs[g_program] : nullptr;
    std::cout << "[gles] program " << program << " ssboMask=0x" << std::hex << info.ssboMask << std::dec
        << " baseVertexUniform=" << info.baseVertexLoc << std::endl;
}

void cane_gles_log_frame_stats(int frames)
{
    const double f = frames > 0 ? frames : 1;
    std::cout << "draws=" << g_stats.draws / f << " attrib_repoints=" << g_stats.rePoints / f
        << " ssbo_uploads=" << g_stats.uploads / f << " ssbo_KB=" << g_stats.uploadBytes / 1024.0 / f
        << " tex_allocs=" << g_stats.allocs / f;
    g_stats = FrameStats();
}

void cane_gles_log_state()
{
    std::size_t bytes = 0;
    for (const auto& kv : g_ssbos)
        bytes += kv.second.data.size();
    std::cout << "[gles] ssbo emulation: " << g_ssbos.size() << " buffers, " << bytes / 1024 << " KiB shadow" << std::endl;
}

// --------------------------------------------------------------------- buffers
void cane_glBindBuffer(GLenum target, GLuint buffer)
{
    if (target == kShaderStorageBuffer)
    {
        g_ssboTarget = buffer;
        return;
    }
    if (target == GL_ARRAY_BUFFER)
        g_arrayBuffer = buffer;
    glad_glBindBuffer(target, buffer);
}

void cane_glBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage)
{
    if (target != kShaderStorageBuffer)
    {
        glad_glBufferData(target, size, data, usage);
        return;
    }
    if (g_ssboTarget == 0)
        return;
    SsboBuffer& b = Ssbo(g_ssboTarget);
    b.size = size;
    if (data != nullptr)
    {
        b.data.assign(b.PaddedSize(), 0);
        std::memcpy(b.data.data(), data, static_cast<std::size_t>(size));
        b.MarkDirty(0, b.data.size());
    }
    else
    {
        // Contents are undefined: do not allocate until a shader actually reads it.
        b.data.clear();
        b.dirtyLo = SIZE_MAX;
        b.dirtyHi = 0;
    }
}

void cane_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data)
{
    if (target != kShaderStorageBuffer)
    {
        glad_glBufferSubData(target, offset, size, data);
        return;
    }
    if (g_ssboTarget == 0 || data == nullptr || size <= 0)
        return;
    SsboBuffer& b = Ssbo(g_ssboTarget);
    if (offset < 0 || offset + size > b.size)
    {
        std::cout << "[gles] ssbo SubData out of range (offset " << offset << " size " << size << " buffer " << b.size << ")" << std::endl;
        return;
    }
    b.EnsureShadow();
    std::memcpy(b.data.data() + offset, data, static_cast<std::size_t>(size));
    b.MarkDirty(static_cast<std::size_t>(offset), static_cast<std::size_t>(offset + size));
}

void cane_glBindBufferBase(GLenum target, GLuint index, GLuint buffer)
{
    if (target != kShaderStorageBuffer)
    {
        glad_glBindBufferBase(target, index, buffer);
        return;
    }
    if (index < kCaneSsboSlots)
        g_ssboSlots[index] = buffer;
    g_ssboTarget = buffer;
}

void cane_glDeleteBuffers(GLsizei n, const GLuint* buffers)
{
    for (GLsizei i = 0; i < n; ++i)
    {
        const GLuint id = buffers[i];
        auto it = g_ssbos.find(id);
        if (it != g_ssbos.end())
        {
            if (it->second.tex != 0)
            {
                for (int s = 0; s < kCaneSsboSlots; ++s)
                    if (g_unitTexture[s] == it->second.tex)
                        g_unitTexture[s] = 0;
                glad_glDeleteTextures(1, &it->second.tex);
            }
            g_ssbos.erase(it);
        }
        for (int s = 0; s < kCaneSsboSlots; ++s)
            if (g_ssboSlots[s] == id)
                g_ssboSlots[s] = 0;
        if (g_ssboTarget == id)
            g_ssboTarget = 0;
        if (g_arrayBuffer == id)
            g_arrayBuffer = 0;
    }
    glad_glDeleteBuffers(n, buffers);
}

// ------------------------------------------------------------- program and VAO
void cane_glUseProgram(GLuint program)
{
    g_program = program;
    auto it = g_programs.find(program);
    g_programInfo = it != g_programs.end() ? &it->second : nullptr;
    glad_glUseProgram(program);
}

void cane_glBindVertexArray(GLuint array)
{
    g_vaoId = array;
    g_vao = &g_vaos[array];
    glad_glBindVertexArray(array);
}

void cane_glDeleteVertexArrays(GLsizei n, const GLuint* arrays)
{
    for (GLsizei i = 0; i < n; ++i)
    {
        if (arrays[i] == g_vaoId)
        {
            g_vaoId = 0;
            g_vao = &g_vaos[0];
        }
        g_vaos.erase(arrays[i]);
    }
    g_vao = &g_vaos[g_vaoId];
    glad_glDeleteVertexArrays(n, arrays);
}

void cane_glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)
{
    if (index < kMaxAttribs)
    {
        if (g_vao == nullptr) g_vao = &g_vaos[0];
        Attrib& a = g_vao->attrib[index];
        a.integer = false; a.buffer = g_arrayBuffer; a.size = size; a.type = type;
        a.normalized = normalized; a.stride = stride; a.offset = reinterpret_cast<std::uintptr_t>(pointer);
        ApplyPointer(index, a, g_vao->appliedBase, g_vao->appliedInstance);
        return;
    }
    glad_glVertexAttribPointer(index, size, type, normalized, stride, pointer);
}

void cane_glVertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void* pointer)
{
    if (index < kMaxAttribs)
    {
        if (g_vao == nullptr) g_vao = &g_vaos[0];
        Attrib& a = g_vao->attrib[index];
        a.integer = true; a.buffer = g_arrayBuffer; a.size = size; a.type = type;
        a.normalized = GL_FALSE; a.stride = stride; a.offset = reinterpret_cast<std::uintptr_t>(pointer);
        ApplyPointer(index, a, g_vao->appliedBase, g_vao->appliedInstance);
        return;
    }
    glad_glVertexAttribIPointer(index, size, type, stride, pointer);
}

void cane_glVertexAttribDivisor(GLuint index, GLuint divisor)
{
    if (index < kMaxAttribs)
    {
        if (g_vao == nullptr) g_vao = &g_vaos[0];
        g_vao->attrib[index].divisor = divisor;
    }
    glad_glVertexAttribDivisor(index, divisor);
}

void cane_glEnableVertexAttribArray(GLuint index)
{
    if (index < kMaxAttribs)
    {
        if (g_vao == nullptr) g_vao = &g_vaos[0];
        g_vao->attrib[index].enabled = true;
    }
    glad_glEnableVertexAttribArray(index);
}

void cane_glDisableVertexAttribArray(GLuint index)
{
    if (index < kMaxAttribs)
    {
        if (g_vao == nullptr) g_vao = &g_vaos[0];
        g_vao->attrib[index].enabled = false;
    }
    glad_glDisableVertexAttribArray(index);
}

// ------------------------------------------------------------------------ draws
void cane_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    PrepareDraw(0, 0);
    glad_glDrawArrays(mode, first, count);
}

void cane_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices)
{
    PrepareDraw(0, 0);
    glad_glDrawElements(mode, count, type, indices);
}

void cane_glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instances)
{
    PrepareDraw(0, 0);
    glad_glDrawArraysInstanced(mode, first, count, instances);
}

void cane_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instances)
{
    PrepareDraw(0, 0);
    glad_glDrawElementsInstanced(mode, count, type, indices, instances);
}

void cane_glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint baseVertex)
{
    PrepareDraw(baseVertex, 0);
    glad_glDrawElements(mode, count, type, indices);
}

void cane_glDrawElementsInstancedBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei instances, GLuint baseInstance)
{
    PrepareDraw(0, baseInstance);
    glad_glDrawElementsInstanced(mode, count, type, indices, instances);
}

// ---------------------------------------------------------------- framebuffers
void cane_glBindFramebuffer(GLenum target, GLuint framebuffer)
{
    glad_glBindFramebuffer(target, framebuffer == 0 ? g_defaultFramebuffer : framebuffer);
}

void cane_glDrawBuffer(GLenum mode)
{
    glad_glDrawBuffers(1, &mode);
}

// -------------------------------------------------------------------- textures
void cane_glActiveTexture(GLenum texture)
{
    g_activeUnit = texture;
    glad_glActiveTexture(texture);
}

void cane_glBindTexture(GLenum target, GLuint texture)
{
    if (target == GL_TEXTURE_2D)
    {
        const GLuint unit = g_activeUnit - GL_TEXTURE0;
        if (unit < kTrackedUnits)
            g_bound2D[unit] = texture;
    }
    glad_glBindTexture(target, texture);
}

void cane_glDeleteTextures(GLsizei n, const GLuint* textures)
{
    for (GLsizei i = 0; i < n; ++i)
        g_texSize.erase(textures[i]);
    glad_glDeleteTextures(n, textures);
}

static void RecordSize(GLenum target, GLint level, GLsizei width, GLsizei height)
{
    if (target != GL_TEXTURE_2D || level != 0)
        return;
    const GLuint unit = g_activeUnit - GL_TEXTURE0;
    if (unit < kTrackedUnits && g_bound2D[unit] != 0)
        g_texSize[g_bound2D[unit]] = { width, height };
}

void cane_glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width, GLsizei height, GLint border, GLenum format, GLenum type, const void* pixels)
{
    RecordSize(target, level, width, height);
    glad_glTexImage2D(target, level, internalformat, width, height, border, format, type, pixels);
}

void cane_glTexStorage2D(GLenum target, GLsizei levels, GLenum internalformat, GLsizei width, GLsizei height)
{
    RecordSize(target, 0, width, height);
    glad_glTexStorage2D(target, levels, internalformat, width, height);
}

void cane_glGetTexLevelParameteriv(GLenum target, GLint level, GLenum pname, GLint* params)
{
    *params = 0;
    if (target != GL_TEXTURE_2D)
        return;
    const GLuint unit = g_activeUnit - GL_TEXTURE0;
    if (unit >= kTrackedUnits || g_bound2D[unit] == 0)
        return;
    auto it = g_texSize.find(g_bound2D[unit]);
    if (it == g_texSize.end())
        return;
    const GLint shift = std::min<GLint>(level, 30);
    if (pname == GL_TEXTURE_WIDTH)
        *params = std::max<GLint>(1, it->second.first >> shift);
    else if (pname == GL_TEXTURE_HEIGHT)
        *params = std::max<GLint>(1, it->second.second >> shift);
}

// -------------------------------------------------------- desktop-only shims
void cane_glDepthRange(double nearVal, double farVal) { glad_glDepthRangef(static_cast<GLfloat>(nearVal), static_cast<GLfloat>(farVal)); }
void cane_glClearDepth(double depth) { glad_glClearDepthf(static_cast<GLfloat>(depth)); }
void cane_glGetDoublev(GLenum pname, double* data)
{
    GLfloat values[4] = {};
    glad_glGetFloatv(pname, values);
    const int count = pname == GL_DEPTH_RANGE ? 2 : 4;
    for (int i = 0; i < count; ++i)
        data[i] = values[i];
}
void cane_glPolygonMode(GLenum, GLenum) {}
void cane_glPointSize(GLfloat) {}
void cane_glMemoryBarrier(GLbitfield) {}
void cane_glGetTexImage(GLenum, GLint, GLenum, GLenum, void*) {}

// Desktop-only queries answered locally so they do not leave GL_INVALID_ENUM pending.
void cane_glGetFloatv(GLenum pname, GLfloat* data)
{
    if (pname == GL_POINT_SIZE)
    {
        data[0] = 1.0f;
        return;
    }
    glad_glGetFloatv(pname, data);
}

void cane_glGetIntegerv(GLenum pname, GLint* data)
{
    switch (pname)
    {
    case GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS:
    case GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS:
    case GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS:
        *data = kCaneSsboSlots; // emulated
        return;
    default:
        glad_glGetIntegerv(pname, data);
    }
}
