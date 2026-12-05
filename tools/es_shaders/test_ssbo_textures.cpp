// Functional test of the SSBO-as-texture helpers using transform feedback on a
// headless GLES 3 context. Reads the generated glob.vert helper code, feeds it a
// std430-style byte image and checks the decoded LIGHT/SHADOW/mat4 values.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
typedef unsigned int GLuint; typedef int GLint; typedef unsigned int GLenum; typedef char GLchar; typedef int GLsizei; typedef ptrdiff_t GLsizeiptr;
static void* gl; static void* egl;
template <class T> T F(const char* n) { void* p = dlsym(gl, n); if (!p) p = dlsym(egl, n); if (!p) { std::printf("missing %s\n", n); std::exit(2);} return (T)p; }
static std::string Read(const std::string& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)

int main(int argc, char** argv)
{
    egl = dlopen("libEGL.so.1", RTLD_NOW); gl = dlopen("libGLESv2.so.2", RTLD_NOW);
    auto eglGetPlatformDisplay = F<void*(*)(unsigned, void*, const long*)>("eglGetPlatformDisplay");
    auto eglInitialize = F<int(*)(void*, int*, int*)>("eglInitialize");
    auto eglBindAPI = F<int(*)(unsigned)>("eglBindAPI");
    auto eglChooseConfig = F<int(*)(void*, const int*, void**, int, int*)>("eglChooseConfig");
    auto eglCreateContext = F<void*(*)(void*, void*, void*, const int*)>("eglCreateContext");
    auto eglMakeCurrent = F<int(*)(void*, void*, void*, void*)>("eglMakeCurrent");
    void* d = eglGetPlatformDisplay(0x31DD, nullptr, nullptr); int a, b; eglInitialize(d, &a, &b); eglBindAPI(0x30A0);
    int attr[] = {0x3040, 0x40, 0x3033, 1, 0x3038}; void* cfg; int n; eglChooseConfig(d, attr, &cfg, 1, &n);
    int ca[] = {0x3098, 3, 0x3038}; void* ctx = eglCreateContext(d, cfg, nullptr, ca); eglMakeCurrent(d, nullptr, nullptr, ctx);
#define G(ret, name, args) auto name = F<ret(*) args>(#name)
    G(GLuint, glCreateShader, (GLenum)); G(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*));
    G(void, glCompileShader, (GLuint)); G(void, glGetShaderiv, (GLuint, GLenum, GLint*));
    G(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*)); G(GLuint, glCreateProgram, ());
    G(void, glAttachShader, (GLuint, GLuint)); G(void, glLinkProgram, (GLuint)); G(void, glUseProgram, (GLuint));
    G(void, glGetProgramiv, (GLuint, GLenum, GLint*)); G(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*));
    G(void, glTransformFeedbackVaryings, (GLuint, GLsizei, const GLchar* const*, GLenum));
    G(void, glGenBuffers, (GLsizei, GLuint*)); G(void, glBindBuffer, (GLenum, GLuint));
    G(void, glBufferData, (GLenum, GLsizeiptr, const void*, GLenum)); G(void, glBindBufferBase, (GLenum, GLuint, GLuint));
    G(void, glBeginTransformFeedback, (GLenum)); G(void, glEndTransformFeedback, ()); G(void, glEnable, (GLenum));
    G(void, glDrawArrays, (GLenum, GLint, GLsizei)); G(void*, glMapBufferRange, (GLenum, ptrdiff_t, GLsizeiptr, unsigned));
    G(void, glUnmapBuffer, (GLenum)); G(void, glGenTextures, (GLsizei, GLuint*)); G(void, glBindTexture, (GLenum, GLuint));
    G(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*));
    G(void, glTexParameteri, (GLenum, GLenum, GLint)); G(GLint, glGetUniformLocation, (GLuint, const GLchar*));
    G(void, glUniform1i, (GLint, GLint)); G(void, glGenVertexArrays, (GLsizei, GLuint*)); G(void, glBindVertexArray, (GLuint));
    G(void, glFinish, ()); G(GLenum, glGetError, ());
    G(void, glGenFramebuffers, (GLsizei, GLuint*)); G(void, glBindFramebuffer, (GLenum, GLuint));
    G(void, glGenRenderbuffers, (GLsizei, GLuint*)); G(void, glBindRenderbuffer, (GLenum, GLuint));
    G(void, glRenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei)); G(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint));

    // Build a std430 image: header texel, then 2 lights, like the LIGHTBLK buffer.
    std::vector<float> img(4 + 52 * 2, 0.0f);
    int* iimg = reinterpret_cast<int*>(img.data());
    iimg[0] = 2; // numLights
    for (int l = 0; l < 2; ++l)
    {
        float* L = &img[4 + 52 * l]; int* LI = reinterpret_cast<int*>(L);
        LI[0] = 3 + l; LI[1] = 1; LI[2] = 1; LI[3] = l;          // lightk fExclude fActive fDynamic
        for (int i = 0; i < 4; ++i) { L[4 + i] = 10 * l + 1 + i; L[8 + i] = 10 * l + 5 + i; L[12 + i] = 10 * l + 9 + i; } // pos dir color
        L[16] = 100 + l; L[17] = 101 + l; L[18] = 102 + l; L[19] = 103 + l;        // constant invDst pad4 dst
        for (int i = 0; i < 4; ++i) { L[20 + i] = 200 + 10 * l + i; L[24 + i] = 300 + 10 * l + i; } // ru du
        for (int i = 0; i < 16; ++i) L[28 + i] = 400 + 100 * l + i;                // matFrustrum
        for (int i = 0; i < 4; ++i) { L[44 + i] = 700 + 10 * l + i; L[48 + i] = 800 + 10 * l + i; }
    }
    const int texels = (int)img.size() / 4; const int rows = (texels + 1023) / 1024;
    std::vector<int> tex(rows * 1024 * 4, 0); std::memcpy(tex.data(), img.data(), img.size() * 4);

    const std::string full = Read(argv[1]); // es/glob.vert
    const size_t a0 = full.find("uniform isampler2D ssboTex2;"); const size_t a1 = full.find("struct MATERIAL");
    // struct LIGHT definition
    const size_t s0 = full.find("struct LIGHT"); const size_t s1 = full.find("};", s0) + 3;
    const size_t h0 = full.find("ivec4 SsboTexel(");
    const size_t h1 = full.find("LIGHT LoadLightAt("); const size_t h2 = full.find("SHADOW LoadShadowAt(");
    std::string vs = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp isampler2D;\n";
    vs += "uniform isampler2D ssboTex2;\n" + full.substr(s0, s1 - s0) + "\n" + full.substr(h0, h2 - h0) +
        R"(
#define numLights SsboInt(ssboTex2, 0)
out vec4 o0; out vec4 o1; out vec4 o2; out vec4 o3; out vec4 o4;
void main()
{
    int i = gl_VertexID;
    LIGHT L = LoadLightAt(ssboTex2, 1 + i * 13);
    o0 = vec4(float(L.lightk), float(L.fExcludeDynamicObjects), float(L.fActive), float(L.fDynamic));
    o1 = L.pos + L.dir * 0.0001 + L.color * 0.00000001;
    o2 = vec4(L.constant, L.invDst, L.pad4, L.dst);
    o3 = L.ru + L.du * 0.001 + L.matFrustrum[3] * 0.000001 + L.matFrustrum[0] * 0.0000001;
    o4 = vec4(L.falloffScale.x, L.falloffBias.w, float(numLights), SsboFloat(ssboTex2, 4 + 52 * i + 17));
    gl_Position = vec4(0.0);
})";
    GLuint v = glCreateShader(0x8B31); const char* s = vs.c_str(); glShaderSource(v, 1, &s, nullptr); glCompileShader(v);
    GLint st; glGetShaderiv(v, 0x8B81, &st); if (!st) { char log[4096]; glGetShaderInfoLog(v, 4096, nullptr, log); std::printf("%s\n", log); return 3; }
    const char* fs = "#version 300 es\nprecision highp float;\nout vec4 c;\nvoid main(){c=vec4(1.0);}\n";
    GLuint f = glCreateShader(0x8B30); glShaderSource(f, 1, &fs, nullptr); glCompileShader(f);
    GLuint prog = glCreateProgram(); glAttachShader(prog, v); glAttachShader(prog, f);
    const char* varyings[] = {"o0", "o1", "o2", "o3", "o4"}; glTransformFeedbackVaryings(prog, 5, varyings, 0x8C8C /*INTERLEAVED*/);
    glLinkProgram(prog); glGetProgramiv(prog, 0x8B82, &st); if (!st) { char log[4096]; glGetProgramInfoLog(prog, 4096, nullptr, log); std::printf("%s\n", log); return 4; }
    glUseProgram(prog);
    { GLuint fb, rb; glGenFramebuffers(1,&fb); glBindFramebuffer(0x8D40,fb); glGenRenderbuffers(1,&rb); glBindRenderbuffer(0x8D41,rb); glRenderbufferStorage(0x8D41,0x8058,4,4); glFramebufferRenderbuffer(0x8D40,0x8CE0,0x8D41,rb); }
    GLuint t; glGenTextures(1, &t); glBindTexture(0x0DE1, t);
    glTexImage2D(0x0DE1, 0, 0x8D82 /*RGBA32I*/, 1024, rows, 0, 0x8D99 /*RGBA_INTEGER*/, 0x1404 /*INT*/, tex.data());
    glTexParameteri(0x0DE1, 0x2801, 0x2600); glTexParameteri(0x0DE1, 0x2800, 0x2600);
    glUniform1i(glGetUniformLocation(prog, "ssboTex2"), 0);
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    GLuint buf; glGenBuffers(1, &buf); glBindBuffer(0x8C8E, buf); glBufferData(0x8C8E, 2 * 20 * 4, nullptr, 0x88E8);
    glBindBufferBase(0x8C8E, 0, buf); glEnable(0x8C89 /*RASTERIZER_DISCARD*/);
    glBeginTransformFeedback(0x0000 /*POINTS*/); glDrawArrays(0x0000, 0, 2); glEndTransformFeedback(); glFinish();
    std::printf("GL error before map: 0x%x\n", glGetError());
    float* out = (float*)glMapBufferRange(0x8C8E, 0, 2 * 20 * 4, 1);
    for (int l = 0; l < 2; ++l)
    {
        float* o = out + 20 * l;
        CHECK(o[0] == 3 + l && o[1] == 1 && o[2] == 1 && o[3] == l);
        CHECK(std::abs(o[4] - (10 * l + 1)) < 0.01f && std::abs(o[5] - (10 * l + 2)) < 0.01f);
        CHECK(o[8] == 100 + l && o[9] == 101 + l && o[10] == 102 + l && o[11] == 103 + l);
        CHECK(std::abs(o[12] - (200 + 10 * l)) < 0.5f);
        CHECK(std::abs(o[16] - (700 + 10 * l)) < 0.01f && std::abs(o[17] - (800 + 10 * l + 3)) < 0.01f && o[18] == 2);
        CHECK(o[19] == 100 + l + 0 + 1 + 0 + 0 || o[19] == 101 + l); // float index 17 = invDst
        std::printf("light %d: kind=%g pos0=%g const=%g ru0=%g falloffScale=%g falloffBias.w=%g numLights=%g\n", l, o[0], o[4], o[8], o[12], o[16], o[17], o[18]);
    }
    std::printf(fails ? "SSBO TEXTURE TEST FAILED (%d)\n" : "SSBO TEXTURE TEST OK\n", fails);
    return fails != 0;
}
