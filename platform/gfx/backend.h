// Which graphics API the renderer is built for.
//
// Chosen with the CMake cache variable CANE_GFX_BACKEND (GL43, GLES3, METAL),
// which defines CANE_GFX_BACKEND_ID. Use it for code that only makes sense on
// one backend:
//
//     #if CANE_GFX_BACKEND_ID == CANE_GFX_GLES3
//     ...
//     #endif
//
// Status: GL43 is the desktop renderer. GLES3 is the iOS bring-up (context,
// limits check and ImGui are ES-aware; the shaders and draw calls are not ported
// yet). METAL is reserved; see docs/IOS_PORT.md for the plan.
#pragma once

#define CANE_GFX_GL43 1
#define CANE_GFX_GLES3 2
#define CANE_GFX_METAL 3

#ifndef CANE_GFX_BACKEND_ID
#define CANE_GFX_BACKEND_ID CANE_GFX_GL43
#endif

namespace cane
{
constexpr const char* GfxBackendName()
{
#if CANE_GFX_BACKEND_ID == CANE_GFX_GLES3
    return "OpenGL ES 3.0";
#elif CANE_GFX_BACKEND_ID == CANE_GFX_METAL
    return "Metal";
#else
    return "OpenGL 4.3";
#endif
}
}
