// Optional script/animation trace for debugging. Off by default.
// Turn it on by creating an empty file named trace_scripts.txt in the app's
// Documents folder (Files > On My iPhone > ProjectCane), or on desktop by setting
// the environment variable CANE_TRACE=1. Lines are printed to the normal log
// (cane_log.txt on iOS), prefixed with [trace] and the frame number.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#ifdef CANE_IOS
#include "ios/ios_support.h"
#endif

extern int g_cframe;

namespace cane_trace
{
inline bool Enabled()
{
    static const bool on = []
    {
#ifdef CANE_IOS
        std::error_code ec;
        return std::filesystem::exists(cane::ios::DocumentsDirectory() / "trace_scripts.txt", ec);
#else
        const char* v = std::getenv("CANE_TRACE");
        return v != nullptr && v[0] != '\0' && v[0] != '0';
#endif
    }();
    return on;
}

inline void Print(const char* fmt, ...)
{
    static int lines = 0;
    static int lastFrame = 0;
    if (g_cframe < lastFrame)
        lines = 0; // frame counter restarted: a new world was loaded, give it a fresh budget
    lastFrame = g_cframe;
    if (++lines > 40000)
        return; // keep the log from growing without bound
    std::printf("[trace] f=%d ", g_cframe);
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
}
}

#define CANE_TRACE(...) do { if (cane_trace::Enabled()) cane_trace::Print(__VA_ARGS__); } while (0)
