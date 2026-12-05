<p align="center">
  <img alt="ProjectCane" src="README-assets/projectcane-logo.png" />
</p>

# ProjectCane

ProjectCane is a native PC port of the release of *Sly Cooper and the
Thievius Raccoonus*. It began as a map viewer and has grown into a complete,
playable port for Windows and Linux.

> [!IMPORTANT]
> ProjectCane does not include the original game's copyrighted data. You must
> provide a legally obtained copy of the game and extract its data with
> the included File Extractor GUI.

## Download

Prebuilt Windows and Linux packages are available from the
[GitHub Releases page](https://github.com/theclub654/ProjectCane/releases).

The Linux release is distributed as a portable x86-64 AppImage and is built
against Ubuntu 22.04 / glibc 2.35 for compatibility with SteamOS and other
modern Linux distributions.

## Installation

### Windows

1. Download and extract the Windows release into a normal writable folder.
2. Run the included **File Extractor GUI**.
3. Select your legally obtained ISO.
4. Choose the same folder that contains ProjectCane as the installation
   destination.
5. Wait for extraction to finish, then launch
   `Sly Cooper and the Thievius Raccoonus.exe`.

The extractor creates the required `Worlds` and `Cutscenes` directories.
Keep these directories beside the game executable.

### Linux and Steam Deck

1. Download and extract the complete Linux package into a normal writable
   folder. Do not run it from inside the archive.
2. Open a terminal in that folder. Steam Deck users can use **Konsole** in
   Desktop Mode.
3. Start the extractor:

   ```bash
   bash "Run File Extractor.sh"
   ```

4. Select your ISO and extract the game data into the same folder as
   `ProjectCane-x86_64.AppImage`.
5. Start the game:

   ```bash
   bash "Run ProjectCane.sh"
   ```

The launch scripts automatically set the required executable permissions.
The AppImage includes the non-system runtime libraries needed by ProjectCane;
graphics drivers and normal operating-system libraries are supplied by the
host system.

## Save Data and Settings

On Windows, writable game data is stored beside the executable, including the
`Saves` directory.

On Linux, they are stored in:

```text
~/.local/share/ProjectCane
```

If `XDG_DATA_HOME` is configured, ProjectCane uses
`$XDG_DATA_HOME/ProjectCane` instead.

## Troubleshooting

Make sure the extracted `Worlds` and `Cutscenes` directories are beside the
game executable or AppImage.

To capture a Linux startup log, run:

```bash
./ProjectCane-x86_64.AppImage 2>&1 | tee projectcane_startup.log
```

When reporting a problem, include the log, your operating system, GPU, CPU,
audio device, and the steps needed to reproduce the issue.

## Building from Source

### Windows with Visual Studio

Requirements:

- Visual Studio 2022
- **Desktop development with C++** workload
- .NET 9 SDK for the File Extractor GUI

Open `ProjectCane.sln`, select the `Release` and `x64` configuration, and
build the `Sly1-Release` project. The shaders are embedded into the executable
at build time, so external shader files are not required.

The cross-platform extractor is the `File Extractor GUI` project in the same
solution.

### Windows with CMake

```powershell
cmake --preset windows-release
cmake --build --preset windows-release
```

### Linux development build

The Linux build requires CMake 3.22 or newer, Ninja, a C++20 compiler,
PkgConfig, and FFmpeg development packages providing `libavformat`,
`libavcodec`, `libavutil`, and `libswscale`.

```bash
cmake --preset linux-release
cmake --build --preset linux-release
```

The executable is written to `build/linux-release/bin/ProjectCane`.

### Portable Linux AppImage

Distribution builds must use the Ubuntu 22.04 / glibc 2.35 baseline. Detailed
Docker and packaging instructions are available in
[`packaging/linux/README.md`](packaging/linux/README.md).

## iOS Port (work in progress)

This fork ([907470/projectcane-iOS](https://github.com/907470/projectcane-iOS))
is an attempt to run ProjectCane on iPhone and iPad. It is **not playable on
iOS yet**. Work happens on the `ios-port` branch, and the game itself is still
the upstream project by [theclub654](https://github.com/theclub654/ProjectCane).
Nothing here is guaranteed to work, and an iOS build has not been run on a
device yet.

No local Mac is used: builds run on GitHub Actions cloud Macs and produce an
unsigned `.ipa` meant for sideloading (for example LiveContainer or SideStore).
You provide your own legally obtained copy of the game, as with the desktop
version.

### Plan

1. **Platform layer:** replace GLFW (not available on iOS) with SDL2 through a
   small GLFW-compatible layer, so the game code stays unchanged.
2. **Build:** iOS arm64 CMake build and a GitHub Actions workflow.
3. **Renderer:** port from OpenGL 4.3 core to OpenGL ES 3.0, the most that iOS
   supports. This is the largest piece (details below).
4. **Cutscenes:** static FFmpeg built for iOS arm64.
5. **Game data:** import the user's own extracted `Worlds` and `Cutscenes`
   folders into the app's storage.
6. **Touch controls and launcher UI.**

The full audit and plan is in [`docs/IOS_PORT.md`](docs/IOS_PORT.md).

### Steps taken so far

- [x] Audited the code: GLFW, desktop OpenGL 4.3 core, GLSL 430 shaders using
  shader storage buffers, `glDrawElementsBaseVertex`, FFmpeg through pkg-config,
  FAudio and SDL2 for audio and controllers.
- [x] Added `platform/glfw_sdl`: a GLFW 3.4 compatible subset on SDL2 (about 45
  functions plus the key, button and gamepad constants), and a minimal ImGui
  backend for it. Enabled with `-DCANE_SDL_WINDOW=ON`, which is the default when
  targeting iOS. Windows and Linux builds still use real GLFW.
- [x] Checked that the files that use GLFW (input, mouse, window, main, debug)
  compile against the shim without changes to the game code.
- [x] iOS app storage paths in `platform/platform.h` (SDL's per-app directory)
  and `SDL_main` for the UIKit entry point.
- [x] CMake: iOS app bundle settings, SDL2 built statically, desktop-only
  extractor tools skipped on iOS.
- [x] `.github/workflows/ios-build.yml`: builds FFmpeg and ProjectCane for iOS
  arm64 on a macOS runner, uploads the logs and, if the build succeeds, an
  unsigned `.ipa`.
- [x] **Milestone M0 reached (2026-12-04):** the whole project compiles and links
  for iOS arm64 in CI and produces an unsigned `.ipa`. Getting there took fixes
  for the macOS runner label, the include order of the SDL2 layer, `system()`
  in the file dialog, static FAudio, and linking `SDL2main` for the app entry
  point.
- [x] **App icon, Info.plist and Files access:** custom `ios/Info.plist.in`
  (landscape full screen, `UIFileSharingEnabled` and
  `LSSupportsOpeningDocumentsInPlace` so the app's folders show up in the Files
  app) and an asset-catalog app icon (`ios/Assets.xcassets`).
- [x] **First-run import screen** (`platform/ios`): shown before the renderer
  starts when no game data is found. It can pick an already-extracted game
  folder (copied into `GameData`, with progress) and a disc image (moved into
  `Discs`) through the system Files picker, and lists any disc images dropped
  into the app's folders. It leaves as soon as `extraction_manifest.json` is
  found. Confirmed on a device (iPhone 14 Pro): the screen shows and the loop
  runs. Getting it visible needed the fixes listed under "Lessons" below.
- [x] **On-device disc extraction (NTSC-U only, untested with a real disc):**
  `platform/extractor` is a C++ port of the File Extractor (ISO9660 detection,
  level table and decompression, music/sound bank/dialog/cutscene extraction with
  VAG and PSS decoding, manifest) plus the existing native BRX rebuilder, built as
  a library and run on a worker thread from the import screen. Self-test on
  Linux (`platform/extractor/selftest.cpp`) covers SHA-256, CRC-32, decompression,
  VAG decode, container round trip and ISO detection with a synthetic image.
  PAL and Japanese discs are detected but not extracted yet.
- [x] **ES 3.0 bring-up, step 1:** `CANE_GFX_BACKEND` CMake option (`GL43`,
  `GLES3`, `METAL`; iOS defaults to `GLES3`). On `GLES3` the context is OpenGL ES
  3.0, the desktop SSBO requirement check is skipped, and ImGui uses
  `#version 300 es`. The shaders and draw calls are **not** ported yet.
- [x] **Metal groundwork:** backend selection (`platform/gfx/backend.h`) and a
  written plan, see [`docs/IOS_PORT.md`](docs/IOS_PORT.md). No Metal code yet.

### Not done yet

- After the import screen the game itself still cannot render on iOS (see below).
- The renderer still requests OpenGL 4.3 core. `glob.vert`, `celborder.vert`,
  `dysh.vert` and `glob.frag` use `std430` shader storage buffers, and the code
  uses `glDrawElementsBaseVertex`. These do not exist in OpenGL ES 3.0, so the
  game will not render on iOS until they are rewritten. The cached-lighting
  buffer in `glob.vert` is written by the shader and needs its own solution.
- iOS draws into SDL's framebuffer, not framebuffer 0, so the final blit also
  needs adjusting.
- The folder/disc pickers and the on-device extraction have not been tried with
  real game data yet.
- The game's shaders still fail to compile on OpenGL ES, so after the import
  screen the app is expected to stop with a shader error.
- PAL and Japanese disc extraction on the device, touch controls for gameplay,
  and keyboard/clipboard support in ImGui.

### Lessons from the first device runs

- ImGui's desktop GL loader cannot open OpenGL on iOS; build its backend with
  `IMGUI_IMPL_OPENGL_ES3`.
- The game's startup code binds its own offscreen framebuffer and renderbuffers.
  SDL on iOS presents whatever renderbuffer is bound, so the shim rebinds SDL's
  colour renderbuffer in `glfwSwapBuffers`, and the import screen binds SDL's
  framebuffer (`caneGetDefaultFramebuffer`).
- iOS has no console: stdout/stderr go to `Files > ProjectCane > cane_log.txt`; the last 3 runs are kept (`cane_log_prev1.txt`, `cane_log_prev2.txt`) and fatal signals/uncaught exceptions are written as `[CRASH]` lines.
- Until the ES 3.0 renderer exists, the app stops at a "renderer not ready" status screen once game data is present (instead of crashing in desktop-only GL code).

### Credits

- ProjectCane by [theclub654](https://github.com/theclub654/ProjectCane) and its
  contributors. All game code is theirs.
- The iOS groundwork on this branch was written with Claude (Anthropic).
- Libraries used: SDL2, FAudio, FFmpeg (LGPL), Dear ImGui and GLFW (desktop
  builds).

## Project Status

The full game is playable. Development continues to focus on accuracy,
performance, controller support, platform compatibility, and remaining
differences from the original PlayStation 2 release.

## Help Bring Sly 2 and Sly 3 to PC

ProjectCane is not intended to stop with *Sly Cooper and the Thievius
Raccoonus*. The long-term goal is to bring *Sly 2: Band of Thieves* and
*Sly 3: Honor Among Thieves* to PC as native ports as well.

If you know where to find a debug build of *Sly 2* or *Sly 3* containing debug
symbols, please contact [projectcane182@gmail.com](mailto:projectcane182@gmail.com).

## Legal

ProjectCane is an unofficial fan project and is not affiliated with or
endorsed by Sony Interactive Entertainment or Sucker Punch Productions.
*Sly Cooper* and related names and assets belong to their respective owners.
No original game data is distributed with this repository or its releases.
