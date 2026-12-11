// Compiles and links the generated GLSL ES shaders on a headless OpenGL ES 3.x
// context (Mesa/EGL surfaceless). Usage: validate_es <shader dir>
// Build: g++ -std=c++17 validate_es.cpp -ldl -o validate_es
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
typedef unsigned int GLuint; typedef int GLint; typedef unsigned int GLenum; typedef char GLchar; typedef int GLsizei;
static void* gl; static void* egl;
template <class T> T F(const char* n) { void* p = dlsym(gl, n); if (!p) p = dlsym(egl, n); if (!p) { std::printf("missing %s\n", n); std::exit(2);} return (T)p; }
static std::string Read(const std::string& p) { std::ifstream f(p, std::ios::binary); std::stringstream s; s << f.rdbuf(); return s.str(); }
int main(int argc, char** argv)
{
    if (argc < 2) return 2;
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
    auto glCreateShader = F<GLuint(*)(GLenum)>("glCreateShader");
    auto glShaderSource = F<void(*)(GLuint, GLsizei, const GLchar* const*, const GLint*)>("glShaderSource");
    auto glCompileShader = F<void(*)(GLuint)>("glCompileShader");
    auto glGetShaderiv = F<void(*)(GLuint, GLenum, GLint*)>("glGetShaderiv");
    auto glGetShaderInfoLog = F<void(*)(GLuint, GLsizei, GLsizei*, GLchar*)>("glGetShaderInfoLog");
    auto glCreateProgram = F<GLuint(*)()>("glCreateProgram");
    auto glAttachShader = F<void(*)(GLuint, GLuint)>("glAttachShader");
    auto glLinkProgram = F<void(*)(GLuint)>("glLinkProgram");
    auto glGetProgramiv = F<void(*)(GLuint, GLenum, GLint*)>("glGetProgramiv");
    auto glGetProgramInfoLog = F<void(*)(GLuint, GLsizei, GLsizei*, GLchar*)>("glGetProgramInfoLog");
    auto glGetString = F<const unsigned char*(*)(GLenum)>("glGetString");
    std::printf("context: %s\n", glGetString(0x1F02));
    const std::string dir = argv[1];
    const char* pairs[][2] = {{"screen", ""}, {"dysh", ""}, {"glob", ""}, {"celborder", ""}, {"geom", ""}, {"blot", ""}, {"blip", ""}};
    int failures = 0;
    for (auto& pr : pairs)
    {
        GLuint prog = glCreateProgram(); bool ok = true;
        for (int stage = 0; stage < 2; ++stage)
        {
            const std::string file = dir + "/" + pr[0] + (stage == 0 ? ".vert" : ".frag");
            const std::string src = Read(file);
            GLuint sh = glCreateShader(stage == 0 ? 0x8B31 : 0x8B30);
            const char* s = src.c_str(); glShaderSource(sh, 1, &s, nullptr); glCompileShader(sh);
            GLint st = 0; glGetShaderiv(sh, 0x8B81, &st);
            if (!st) { char log[8192]; glGetShaderInfoLog(sh, sizeof(log), nullptr, log); std::printf("COMPILE FAIL %s:\n%s\n", file.c_str(), log); ok = false; }
            else std::printf("compiled %s\n", file.c_str());
            glAttachShader(prog, sh);
        }
        if (ok)
        {
            glLinkProgram(prog); GLint st = 0; glGetProgramiv(prog, 0x8B82, &st);
            if (!st) { char log[8192]; glGetProgramInfoLog(prog, sizeof(log), nullptr, log); std::printf("LINK FAIL %s:\n%s\n", pr[0], log); ok = false; }
            else std::printf("linked %s\n", pr[0]);
        }
        if (!ok) ++failures;
    }
    std::printf(failures ? "VALIDATION FAILED (%d programs)\n" : "ALL PROGRAMS OK\n", failures);
    return failures != 0;
}
