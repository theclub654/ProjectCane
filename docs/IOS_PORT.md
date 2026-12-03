# ProjectCane iOS port: audit and plan

Status: planning. Nothing here builds for iOS yet. This file records what the
first audit of the code found (fork of theclub654/ProjectCane, commit f77825d)
and the order of work.

## What the code uses today

| Area | Current | iOS problem |
|---|---|---|
| Build | CMake (Linux/Windows presets) plus the Visual Studio project; `CMakeLists.txt` reads the source list from `Sly1-Release.vcxproj` | No iOS toolchain/preset; PkgConfig and FetchContent assumptions |
| Window / GL context | GLFW 3.4, requests OpenGL **4.3 core**, glad loader (`gl.cpp`) | GLFW does not support iOS |
| Shaders | GLSL `#version 430 core`; 15 files in `Sly1-Release/` | iOS supports OpenGL ES **3.0** at most (no 4.3, no SSBOs, no geometry shaders) |
| GPU data | `layout(std430) buffer` SSBOs in `glob.vert`, `celborder.vert`, `dysh.vert`, `glob.frag` (lights, shadows, bones, poses, edges, warp state) | Not available in ES 3.0 |
| Draw calls | `glDrawElementsBaseVertex` (9 uses) | Not in ES 3.0 |
| Input | GLFW keyboard + SDL2 GameController (`Input.cpp`) | Needs touch controls; SDL2 controllers work on iOS |
| UI | Dear ImGui with GLFW and OpenGL3 backends | Needs SDL2 backend and GLES3 shader version string |
| Audio | FAudio (SDL2-based) on Linux, XAudio2 on Windows | FAudio builds on iOS via SDL2, expected to be fine |
| FMV | FFmpeg (libavformat/avcodec/avutil/swscale) found via PkgConfig | Needs a static iOS arm64 FFmpeg build (LGPL) |
| Paths | Executable dir / `/proc/self/exe` / XDG (`platform/platform.h`) | Must use the app sandbox Documents folder |
| Game data | Separate File Extractor GUI (.NET) plus native BrxRebuilder/PalExtractor tools | Extractor is desktop-only |

`glob.geom` is an empty stub (`main() {}`), so geometry shaders look unused.

## Recommended approach

Render with native OpenGL ES 3.0 through SDL2 (SDL2 supports iOS and already
ships in the build). This avoids bundling ANGLE and fits sideloading.

1. **Platform layer.** Replace GLFW with SDL2 for window, context, events and
   timing, behind a thin wrapper so Windows/Linux keep working. Switch ImGui to
   the SDL2 backend.
2. **Renderer to GLES 3.0.**
   - Move each std430 SSBO to data textures (RGBA32F + `texelFetch`) or
     uniform blocks, whichever fits the size.
   - Replace `glDrawElementsBaseVertex` by offsetting indices or rebasing
     vertex attribute pointers.
   - Rewrite shader headers to `#version 300 es` with precision qualifiers.
   - Open question: `glob.vert` binding 7 (`CACHEDLIGHTING`) is read-write.
     That needs its own solution (drop the cache, or transform feedback).
3. **Build.** Add an iOS CMake toolchain/preset (arm64, SDL2 static), built
   in GitHub Actions on a cloud Mac, unsigned `.ipa` for LiveContainer or
   SideStore like the other ports.
4. **FFmpeg.** Build static iOS arm64 FFmpeg in CI (decoders only), or skip
   FMV at first.
5. **Data import.** Import the user's own disc or already extracted
   `Worlds` and `Cutscenes` folders into the app Documents folder. Extraction
   on-device would mean porting the extractor tools, so a first version can
   import pre-extracted data.
6. **Touch controls and launcher UI.** Virtual pad overlay plus controller
   support, then a start screen.

## Milestones

- M0: CI builds `ProjectCane` sources for iOS arm64 (link may fail on GL).
- M1: SDL2 window + GLES3 clear color and ImGui on device.
- M2: Title screen renders (first shader set ported).
- M3: In-level rendering, then lighting, shadows, cel borders.
- M4: Input, audio, FMV, data import.
