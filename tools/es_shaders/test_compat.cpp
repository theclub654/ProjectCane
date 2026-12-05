// Runs the GLES compat layer (platform/gfx/gles_compat.cpp) against a real GLES 3 context
// (Mesa, headless): SSBO emulation incl. partial updates and multi-row buffers, and
// glDrawElementsBaseVertex / InstancedBaseInstance emulation.
#include <glad/glad.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
typedef void* (*EglProc)(const char*);
static void* g_egl; static EglProc g_getProc;
static void* Loader(const char* n) { void* p = g_getProc(n); if (!p) p = dlsym(dlopen("libGLESv2.so.2", RTLD_NOW), n); return p; }

static GLuint Prog(const char* vs, const char** tf, int ntf)
{
    GLuint v = glCreateShader(GL_VERTEX_SHADER); glShaderSource(v, 1, &vs, nullptr); glCompileShader(v);
    GLint ok; glGetShaderiv(v, GL_COMPILE_STATUS, &ok); if (!ok) { char l[2048]; glGetShaderInfoLog(v, 2048, nullptr, l); std::printf("%s\n", l); std::exit(3); }
    const char* fs = "#version 300 es\nprecision highp float;\nout vec4 c;\nvoid main(){c=vec4(1.0);}\n";
    GLuint f = glCreateShader(GL_FRAGMENT_SHADER); glShaderSource(f, 1, &fs, nullptr); glCompileShader(f);
    GLuint p = glCreateProgram(); glAttachShader(p, v); glAttachShader(p, f);
    glTransformFeedbackVaryings(p, ntf, tf, GL_INTERLEAVED_ATTRIBS); glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok); if (!ok) { char l[2048]; glGetProgramInfoLog(p, 2048, nullptr, l); std::printf("%s\n", l); std::exit(4); }
    return p;
}

int main()
{
    g_egl = dlopen("libEGL.so.1", RTLD_NOW); g_getProc = (EglProc)dlsym(g_egl, "eglGetProcAddress");
    auto eglGetPlatformDisplay = (void*(*)(unsigned, void*, const long*))dlsym(g_egl, "eglGetPlatformDisplay");
    auto eglInitialize = (int(*)(void*, int*, int*))dlsym(g_egl, "eglInitialize");
    auto eglBindAPI = (int(*)(unsigned))dlsym(g_egl, "eglBindAPI");
    auto eglChooseConfig = (int(*)(void*, const int*, void**, int, int*))dlsym(g_egl, "eglChooseConfig");
    auto eglCreateContext = (void*(*)(void*, void*, void*, const int*))dlsym(g_egl, "eglCreateContext");
    auto eglMakeCurrent = (int(*)(void*, void*, void*, void*))dlsym(g_egl, "eglMakeCurrent");
    void* d = eglGetPlatformDisplay(0x31DD, nullptr, nullptr); int a, b; eglInitialize(d, &a, &b); eglBindAPI(0x30A0);
    int attr[] = {0x3040, 0x40, 0x3033, 1, 0x3038}; void* cfg; int n; eglChooseConfig(d, attr, &cfg, 1, &n);
    int ca[] = {0x3098, 3, 0x3038}; void* ctx = eglCreateContext(d, cfg, nullptr, ca); eglMakeCurrent(d, nullptr, nullptr, ctx);
    if (!cane_gles_load_glad((GLADloadproc)Loader)) { std::printf("glad load failed\n"); return 2; }
    std::printf("GL_VERSION: %s\n", glGetString(GL_VERSION));
    GLuint fb, rb; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glGenRenderbuffers(1, &rb); glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 4, 4);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb);
    cane_gles_init(fb);
    glEnable(GL_RASTERIZER_DISCARD);

    // ---------- SSBO emulation: 3000 ints (multi-row), slot 5 and slot 3
    const char* vs1 = R"(#version 300 es
precision highp float; precision highp int; precision highp isampler2D;
uniform isampler2D ssboTex5; uniform isampler2D ssboTex3;
ivec4 T(isampler2D t, int i){ return texelFetch(t, ivec2(i & 1023, i >> 10), 0); }
int I(isampler2D t, int i){ ivec4 v = T(t, i >> 2); int c = i & 3; return c==0?v.x:c==1?v.y:c==2?v.z:v.w; }
out vec4 o;
void main(){ int i = gl_VertexID; o = vec4(float(I(ssboTex5, i*700)), float(I(ssboTex5, 2999)), float(I(ssboTex3, i)), 0.0); gl_Position = vec4(0.0); })";
    const char* tf1[] = {"o"};
    GLuint p1 = Prog(vs1, tf1, 1);
    cane_gles_register_program(p1);
    GLuint buf[2]; glGenBuffers(2, buf);
    std::vector<int> big(3000); for (int i = 0; i < 3000; ++i) big[i] = i;
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[0]);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 3000 * 4, big.data(), GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, buf[0]);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    int small[4] = {70, 71, 72, 73};
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[1]);
    glBufferData(GL_SHADER_STORAGE_BUFFER, 16, nullptr, GL_DYNAMIC_DRAW);   // lazy
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, 16, small);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, buf[1]);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);

    GLuint tfb; glGenBuffers(1, &tfb); glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tfb);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, 64 * 16, nullptr, GL_DYNAMIC_READ);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, tfb);
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    auto run = [&](GLuint prog, int count, int instances, std::vector<float>& out)
    {
        glUseProgram(prog); glBeginTransformFeedback(GL_POINTS);
        if (instances) glDrawArraysInstanced(GL_POINTS, 0, count, instances); else glDrawArrays(GL_POINTS, 0, count);
        glEndTransformFeedback(); glFinish();
        float* m = (float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 64 * 16, GL_MAP_READ_BIT);
        out.assign(m, m + 64 * 4); glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);
    };
    std::vector<float> o;
    run(p1, 4, 0, o);
    CHECK(o[0] == 0 && o[1] == 2999 && o[2] == 70);
    CHECK(o[4] == 700 && o[6] == 71);
    CHECK(o[12] == 2100 && o[14] == 73);
    // Partial update in the middle of the multi-row buffer, then re-read.
    int patch[2] = {-5, -6};
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[0]); glBufferSubData(GL_SHADER_STORAGE_BUFFER, 2100 * 4, 8, patch);
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 2999 * 4, 4, patch); glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    run(p1, 4, 0, o);
    CHECK(o[12] == -5 && o[1] == -5 && o[4] == 700);
    // Re-allocate with a different size (smaller): old rows must not leak.
    std::vector<int> smallBig(1500, 9);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf[0]); glBufferData(GL_SHADER_STORAGE_BUFFER, 1500 * 4, smallBig.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    run(p1, 2, 0, o);
    CHECK(o[0] == 9 && o[4] == 9);
    // Unbind slot 3: shader reads zeros from the dummy texture.
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, 0);
    run(p1, 2, 0, o);
    CHECK(o[2] == 0);

    // ---------- base vertex: attribute re-pointing + gl_VertexID semantic
    const char* vs2 = R"(#version 300 es
precision highp float; precision highp int;
uniform int cane_baseVertex;
layout(location=0) in vec2 pos;
out vec4 o;
void main(){ o = vec4(pos, float(gl_VertexID + cane_baseVertex), 0.0); gl_Position = vec4(0.0); })";
    GLuint p2 = Prog(vs2, tf1, 1); cane_gles_register_program(p2);
    float verts[10 * 2]; for (int i = 0; i < 10; ++i) { verts[i * 2] = float(i); verts[i * 2 + 1] = float(i) * 10; }
    unsigned short idx[3] = {0, 1, 2};
    GLuint vao2, vb, eb; glGenVertexArrays(1, &vao2); glBindVertexArray(vao2);
    glGenBuffers(1, &vb); glBindBuffer(GL_ARRAY_BUFFER, vb); glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glGenBuffers(1, &eb); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, eb); glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void*)0);
    glUseProgram(p2);
    glBeginTransformFeedback(GL_POINTS);
    glDrawElementsBaseVertex(GL_POINTS, 3, GL_UNSIGNED_SHORT, nullptr, 4);
    glDrawElementsBaseVertex(GL_POINTS, 3, GL_UNSIGNED_SHORT, nullptr, 7);
    glDrawElementsBaseVertex(GL_POINTS, 3, GL_UNSIGNED_SHORT, nullptr, 0);
    glEndTransformFeedback(); glFinish();
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tfb);
    float* m = (float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 64 * 16, GL_MAP_READ_BIT);
    CHECK(m[0] == 4 && m[1] == 40 && m[2] == 4);     // index 0 + base 4
    CHECK(m[8] == 6 && m[10] == 6);
    CHECK(m[12] == 7 && m[14] == 7);                 // base 7, index 0
    CHECK(m[20] == 9 && m[22] == 9);
    CHECK(m[24] == 0 && m[26] == 0 && m[32] == 2);   // base 0 again
    glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);

    // ---------- base instance
    const char* vs3 = R"(#version 300 es
precision highp float;
layout(location=0) in vec2 pos; layout(location=1) in vec2 inst;
out vec4 o;
void main(){ o = vec4(pos, inst); gl_Position = vec4(0.0); })";
    GLuint p3 = Prog(vs3, tf1, 1); cane_gles_register_program(p3);
    float instData[6 * 2]; for (int i = 0; i < 6; ++i) { instData[i * 2] = 100.f + i; instData[i * 2 + 1] = 200.f + i; }
    GLuint vao3, ib; glGenVertexArrays(1, &vao3); glBindVertexArray(vao3);
    glBindBuffer(GL_ARRAY_BUFFER, vb);
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, (void*)0);
    glGenBuffers(1, &ib); glBindBuffer(GL_ARRAY_BUFFER, ib); glBufferData(GL_ARRAY_BUFFER, sizeof(instData), instData, GL_STATIC_DRAW);
    glEnableVertexAttribArray(1); glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8, (void*)0); glVertexAttribDivisor(1, 1);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, eb);
    glUseProgram(p3);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, tfb);
    glBeginTransformFeedback(GL_POINTS);
    glDrawElementsInstancedBaseInstance(GL_POINTS, 1, GL_UNSIGNED_SHORT, nullptr, 2, 3);
    glEndTransformFeedback(); glFinish();
    m = (float*)glMapBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 64 * 16, GL_MAP_READ_BIT);
    CHECK(m[2] == 103 && m[3] == 203 && m[6] == 104 && m[7] == 204);
    glUnmapBuffer(GL_TRANSFORM_FEEDBACK_BUFFER);

    // ---------- depth range and misc shims must not raise errors
    glDepthRange(0.0, 0.5); double dr[2]; glGetDoublev(GL_DEPTH_RANGE, dr); CHECK(dr[0] == 0.0 && dr[1] == 0.5);
    glClearDepth(1.0); glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); glPointSize(2.0f); glMemoryBarrier(0);
    CHECK(glGetError() == GL_NO_ERROR);
    cane_gles_log_state();
    std::printf(fails ? "COMPAT TEST FAILED (%d)\n" : "COMPAT TEST OK\n", fails);
    return fails != 0;
}
