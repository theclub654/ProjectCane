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

## Status update (2026-12-04)

- M0 reached: CI builds an unsigned `.ipa` (see README).
- Added: app icon, Info.plist with Files access, first-run import screen, the
  `CANE_GFX_BACKEND` option and ES-aware context setup.

### Where game data lives on the device

| Folder (Files > On My iPhone > ProjectCane) | Purpose |
|---|---|
| `GameData/` | The extracted game: `extraction_manifest.json`, `Worlds`, `Cutscenes`. This is `cane::DataDirectory()` on iOS. |
| `Discs/` | Disc images picked or dropped in for later extraction. |
| (hidden app storage) | Saves and settings (`cane::UserDirectory()`). |

`GameData` and `Discs` are excluded from device and iCloud backups.

### On-device disc extraction

The File Extractor GUI is a .NET (Avalonia) app, but its logic is small and the
heavy part (`Sly1BrxRebuilder`) is already C++. `platform/extractor` ports the
rest to C++ (ISO detection, level table, LZ decompression, media and cutscene
extraction, VAG/PSS decoding, manifest, unified level container). The rebuilder
sources are compiled into a library with its colliding class names renamed
(`CBinaryInputStream` etc. exist in the game too). NTSC-U only for now; PAL and
Japanese need the separate `PalExtractor` sources (same class names again, so
they need the same renaming treatment) and are not wired in.

### ES 3.0: how it works

Measured on the original code: 137 distinct GL functions, about 1,700 call sites
across 30 files, mostly valid in ES 3.0. The narrow blockers were handled like this:

1. **Shaders.** `tools/es_shaders/convert.py` generates ES 3.00 versions of the 14
   shaders into `Sly1-Release/es/` (embedded as `es/<name>`, loaded automatically on
   the GLES3 backend). Re-run it after editing a desktop shader.
2. **SSBOs.** ES 3.0 has none. `platform/gfx/gles_compat.*` keeps each SSBO as a CPU
   shadow copy mirrored into an RGBA32I texture (1024 texels wide, bit-exact) that
   the ES shaders read with `texelFetch`. Slot N is sampler `ssboTexN` on texture
   unit 16+N. Dirty ranges are uploaded just before a draw that uses the slot.
3. **Cached lighting** (shader-written buffer): not possible without SSBOs, so a baked
   vertex recomputes its static light every frame.
4. **`glDrawElementsBaseVertex` / `...InstancedBaseInstance`.** Emulated by re-pointing
   the vertex attributes; `glob.vert` gets the base vertex in `cane_baseVertex` so
   `gl_VertexID` keeps its desktop meaning.
5. **Framebuffer 0** maps to SDL's framebuffer; `glfwSwapBuffers` presents SDL's colorbuffer.
6. **BC1/BC3 textures**: Apple GPUs have no S3TC, so `shd.cpp` decodes them to RGBA8
   on load (`platform/gfx/bc_decode.h`).
7. **glad** gates functions by desktop version; `cane_gles_load_glad` reports 4.3 while
   loading so ES 3.0 functions such as `glVertexAttribDivisor` are loaded.
8. Desktop-only calls (`glPolygonMode`, `glPointSize`, `glMemoryBarrier`, ...) are
   shims in `gles_compat.cpp`.

Tests (Linux, Mesa's software GLES 3.2): `tools/es_shaders/validate_es.cpp` compiles
and links every shader pair, `test_ssbo_textures.cpp` checks the std430 decoding,
`test_compat.cpp` runs the compat layer. If the game fails to start, a status screen
shows the error and `cane_log.txt` has the details.

### Metal: groundwork and plan

Done: `CANE_GFX_BACKEND` and `platform/gfx/backend.h`. `METAL` is rejected at
configure time until a backend exists.

Plan, in order, after ES 3.0 renders:

1. Put the dominant GL calls behind a small `gfx::` interface so game files stop
   calling `gl*` directly (today they do, in about 30 files).
2. Convert the existing GLSL to Metal in CI, not on the device: glslang to
   SPIR-V, SPIRV-Cross to MSL, `xcrun metal` to a `.metallib` in the app bundle.
   SPIRV-Cross maps SSBOs to Metal buffers, so the 430 shaders can be reused
   unchanged, including the shader-written lighting cache.
3. SDL window with `SDL_WINDOW_METAL` and `SDL_Metal_CreateView`, a
   `CAMetalLayer`, and `glDrawElementsBaseVertex` as `drawIndexedPrimitives` with
   a base vertex.
4. Pipeline-state and sampler caches keyed by blend, depth and vertex layout.


### Touch controls

`platform/ios/touch_controls.*`: an on-screen PS2-style pad (D-pad, two sticks with
raccoon-mask caps, face buttons with the PlayStation symbols, L1/L2/R1/R2, Select,
Start) in navy and gold. It is exposed as a virtual gamepad from `Input.cpp`, so the
game's own bindings apply (Cross=A, Circle=B, Square=X, Triangle=Y). It hides itself
when a real controller is connected; the small gold button at the top centre hides or
shows it. Hit-testing is covered by a Linux test of `TouchControlsUpdate`.

## Script trace (debugging)

Off by default. Create an empty file named `trace_scripts.txt` in Files > On My
iPhone > ProjectCane, then relaunch the game. `cane_log.txt` then gets `[trace]`
lines (with the frame number) for object messages (`msg <id> -> <object>`),
sounds started on objects, and animation (aseg) start, event, retract and remove.
On desktop set `CANE_TRACE=1` instead. Output stops after 60,000 lines per run.
Delete the file to turn it off. Source: `Sly1-Release/cane_trace.h`.
