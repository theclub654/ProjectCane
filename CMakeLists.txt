cmake_minimum_required(VERSION 3.22)
project(ProjectCane VERSION 0.4.0 LANGUAGES C CXX)

# CMake 4 no longer enables compatibility policies older than 3.5 by default.
# Some pinned third-party projects (currently FAudio 25.02) still declare an
# older minimum, so provide the supported policy floor to those subprojects.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING
    "Minimum policy compatibility for bundled third-party projects")

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(brx_rebuilder_sources
    "File Extractor GUI/NativeTools/BrxRebuilder/AssetWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/BinaryInputStream.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/BrxWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/GeometryWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/main.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/ObjectWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/OptionWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/SpliceWalker.cpp"
    "File Extractor GUI/NativeTools/BrxRebuilder/TriangleList.cpp")
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_executable(Sly1BrxRebuilder ${brx_rebuilder_sources})
    target_compile_definitions(Sly1BrxRebuilder PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

set(pal_extractor_sources
    "File Extractor GUI/NativeTools/PalExtractor/AssetWalker.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/BinaryInputStream.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/BrxWalker.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/GeometryWalker.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/main.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/ObjectWalker.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/OptionWalker.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/PalIsoExtractor.cpp"
    "File Extractor GUI/NativeTools/PalExtractor/SpliceWalker.cpp")
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_executable(Sly1PalExtractor ${pal_extractor_sources})
    target_compile_definitions(Sly1PalExtractor PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# iOS cannot use GLFW. CANE_SDL_WINDOW swaps in a GLFW-compatible layer built on
# SDL2 (platform/glfw_sdl), so the game code is unchanged.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_cane_sdl_window_default ON)
else()
    set(_cane_sdl_window_default OFF)
endif()
option(CANE_SDL_WINDOW "Use the SDL2-based GLFW shim instead of GLFW"
    ${_cane_sdl_window_default})

set(CANE_FFMPEG_ROOT "" CACHE PATH "FFmpeg development prefix")
if(CANE_FFMPEG_ROOT AND NOT WIN32)
    list(PREPEND CMAKE_PREFIX_PATH "${CANE_FFMPEG_ROOT}")
endif()

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

include(FetchContent)
find_package(Threads REQUIRED)

if(NOT CANE_SDL_WINDOW)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        URL https://codeload.github.com/glfw/glfw/tar.gz/refs/tags/3.4
        URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01)
    FetchContent_MakeAvailable(glfw)
endif()

find_package(SDL2 2.24 CONFIG QUIET)
if(NOT SDL2_FOUND)
    if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
    else()
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    endif()
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL2_DISABLE_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(sdl2
        URL https://codeload.github.com/libsdl-org/SDL/tar.gz/refs/tags/release-2.30.11
        URL_HASH SHA256=cc6136dd964854e8846c679703322f3e2a341d27a06a53f8b3f642c26f1b0cfd)
    FetchContent_MakeAvailable(sdl2)
endif()

add_library(cane_platform INTERFACE)
if(CANE_SDL_WINDOW)
    # Listed first so <GLFW/glfw3.h> and "imgui/imgui_impl_glfw.h" resolve to the shim.
    target_include_directories(cane_platform BEFORE INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/glfw_sdl")
endif()
target_include_directories(cane_platform INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/platform")
if(WIN32)
    target_link_libraries(cane_platform INTERFACE shell32)
endif()

# Graphics backend. GL43 is the desktop renderer; GLES3 is the iOS bring-up;
# METAL is reserved for a later native backend (see docs/IOS_PORT.md).
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(_cane_gfx_default GLES3)
else()
    set(_cane_gfx_default GL43)
endif()
set(CANE_GFX_BACKEND "${_cane_gfx_default}" CACHE STRING
    "Graphics backend: GL43, GLES3 or METAL")
set_property(CACHE CANE_GFX_BACKEND PROPERTY STRINGS GL43 GLES3 METAL)
if(CANE_GFX_BACKEND STREQUAL "GL43")
    set(_cane_gfx_id 1)
elseif(CANE_GFX_BACKEND STREQUAL "GLES3")
    set(_cane_gfx_id 2)
elseif(CANE_GFX_BACKEND STREQUAL "METAL")
    message(FATAL_ERROR "The Metal backend is not implemented yet (docs/IOS_PORT.md).")
else()
    message(FATAL_ERROR "Unknown CANE_GFX_BACKEND '${CANE_GFX_BACKEND}' (use GL43, GLES3 or METAL)")
endif()
target_compile_definitions(cane_platform INTERFACE CANE_GFX_BACKEND_ID=${_cane_gfx_id})
if(CANE_GFX_BACKEND STREQUAL "GLES3")
    # ImGui must use the ES 3 headers/entry points; its desktop loader cannot open GL on iOS.
    target_compile_definitions(cane_platform INTERFACE IMGUI_IMPL_OPENGL_ES3)
endif()
message(STATUS "Graphics backend: ${CANE_GFX_BACKEND}")

set(imgui_root "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/include/imgui")
add_library(cane_ui STATIC
    "${imgui_root}/imgui.cpp"
    "${imgui_root}/imgui_draw.cpp"
    "${imgui_root}/imgui_tables.cpp"
    "${imgui_root}/imgui_widgets.cpp"
    "${imgui_root}/imgui_impl_opengl3.cpp"
    "${imgui_root}/ImGuiFileDialog.cpp"
    Sly1-Release/glad.c)
if(CANE_SDL_WINDOW)
    add_library(cane_glfw_sdl STATIC
        platform/glfw_sdl/glfw_sdl.cpp
        platform/glfw_sdl/imgui_impl_cane_sdl.cpp)
    target_link_libraries(cane_glfw_sdl PUBLIC cane_platform SDL2::SDL2)
    target_link_libraries(cane_ui PUBLIC cane_platform cane_glfw_sdl ${CMAKE_DL_LIBS})
else()
    target_sources(cane_ui PRIVATE "${imgui_root}/imgui_impl_glfw.cpp")
    target_link_libraries(cane_ui PUBLIC cane_platform glfw ${CMAKE_DL_LIBS})
endif()
target_compile_definitions(cane_ui PUBLIC IMGUI_DEFINE_MATH_OPERATORS GLFW_INCLUDE_NONE)

# Keep Visual Studio's source list authoritative while the two build systems coexist.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Sly1-Release/Sly1-Release.vcxproj"
    source_lines REGEX "<ClCompile Include=")
set(game_sources "")
foreach(line IN LISTS source_lines)
    string(REGEX REPLACE ".*Include=\"([^\"]+)\".*" "\\1" source "${line}")
    string(REPLACE "\\" "/" source "${source}")
    if(NOT source MATCHES "^\\.\\." AND NOT source STREQUAL "glad.c")
        list(APPEND game_sources "Sly1-Release/${source}")
    endif()
endforeach()

if(NOT WIN32)
    list(REMOVE_ITEM game_sources "Sly1-Release/spu_reverb_xapo.cpp")
endif()

add_executable(ProjectCane ${game_sources} "${imgui_root}/imgui_demo.cpp")
target_link_libraries(ProjectCane PRIVATE cane_ui Threads::Threads SDL2::SDL2)
if(CANE_GFX_BACKEND STREQUAL "GLES3")
    # OpenGL ES 3.0 emulation of the desktop renderer's SSBO / base-vertex calls.
    target_sources(ProjectCane PRIVATE platform/gfx/gles_compat.cpp)
endif()
target_compile_definitions(ProjectCane PRIVATE
    CANE_PORTABLE_SHADERS
    _CRT_SECURE_NO_WARNINGS
    _ENABLE_EXTENDED_ALIGNED_STORAGE)
target_include_directories(ProjectCane PRIVATE "${CMAKE_BINARY_DIR}/generated")

if(NOT MSVC)
    target_compile_options(ProjectCane PRIVATE -fno-strict-aliasing -Wno-invalid-offsetof)
endif()

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(GLOB shader_inputs CONFIGURE_DEPENDS
    "Sly1-Release/*.vert" "Sly1-Release/*.frag" "Sly1-Release/*.geom"
    "Sly1-Release/es/*.vert" "Sly1-Release/es/*.frag" "Sly1-Release/es/*.geom")
add_custom_command(
    OUTPUT "${CMAKE_BINARY_DIR}/generated/embedded_shaders.h"
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/Sly1-Release
        -DOUTPUT=${CMAKE_BINARY_DIR}/generated/embedded_shaders.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed-shaders.cmake
    DEPENDS ${shader_inputs} cmake/embed-shaders.cmake
    VERBATIM)
target_sources(ProjectCane PRIVATE "${CMAKE_BINARY_DIR}/generated/embedded_shaders.h")

foreach(header
    platform/platform.h
    Sly1-Release/sw.h Sly1-Release/save.h Sly1-Release/freeze.h
    Sly1-Release/act.h Sly1-Release/wr.h Sly1-Release/shadow.h
    Sly1-Release/fader.h Sly1-Release/splicemap.h Sly1-Release/gc.h)
    target_precompile_headers(ProjectCane PRIVATE
        "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/${header}>")
endforeach()
set_source_files_properties(Sly1-Release/alo.cpp PROPERTIES
    COMPILE_DEFINITIONS ALO_IMPLEMENTATION SKIP_PRECOMPILE_HEADERS ON)

if(WIN32)
    if(NOT CANE_FFMPEG_ROOT)
        set(CANE_FFMPEG_ROOT
            "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/ffmpeg/ffmpeg-master-latest-win64-lgpl-shared")
    endif()
    target_include_directories(ProjectCane PRIVATE "${CANE_FFMPEG_ROOT}/include")
    target_link_directories(ProjectCane PRIVATE "${CANE_FFMPEG_ROOT}/lib")
    target_link_libraries(ProjectCane PRIVATE
        opengl32 winmm xaudio2 avformat avcodec avutil swscale)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
        libavformat libavcodec libavutil libswscale)

    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        # A shared FAudio would not be bundled into the app (and fails to link).
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    endif()
    FetchContent_Declare(faudio
        URL https://codeload.github.com/FNA-XNA/FAudio/tar.gz/refs/tags/25.02
        URL_HASH SHA256=eab667d231e5036b0e5c3c6f89fb4ea792284493d46161bc056a88a6dadc2683)
    FetchContent_MakeAvailable(faudio)
    set(cane_audio_target "")
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        foreach(candidate FAudio-static FAudio FAudio-shared)
            if(NOT cane_audio_target AND TARGET ${candidate})
                set(cane_audio_target ${candidate})
            endif()
        endforeach()
    elseif(TARGET FAudio-shared)
        set(cane_audio_target FAudio-shared)
    else()
        set(cane_audio_target FAudio-static)
    endif()
    message(STATUS "FAudio target: ${cane_audio_target}")
    if(NOT cane_audio_target)
        message(FATAL_ERROR "No FAudio target found")
    endif()

    target_link_libraries(ProjectCane PRIVATE PkgConfig::FFMPEG ${cane_audio_target})
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # First-run import screen and the Files-app picker (Objective-C++).
    enable_language(OBJCXX)
    add_library(cane_ios STATIC
        platform/ios/import_screen.cpp
        platform/ios/touch_controls.cpp
        platform/ios/ios_support.mm)
    set_source_files_properties(platform/ios/ios_support.mm PROPERTIES
        COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(cane_ios PUBLIC cane_platform cane_ui SDL2::SDL2
        "-framework Foundation" "-framework UIKit" "-framework UniformTypeIdentifiers" "-framework OpenGLES")
    target_compile_definitions(cane_ios PUBLIC CANE_IOS=1)
    # On-device disc extraction: the File Extractor ported to C++ (platform/extractor)
    # plus the existing native level rebuilder, compiled as a library. The rebuilder
    # has its own CBinaryInputStream/Vec3/... that clash with the game's, so those
    # names are renamed for this target only.
    set(cane_rebuilder_dir "File Extractor GUI/NativeTools/BrxRebuilder")
    add_library(cane_extractor STATIC
        platform/extractor/sly1_extractor.cpp
        "${cane_rebuilder_dir}/AssetWalker.cpp"
        "${cane_rebuilder_dir}/BinaryInputStream.cpp"
        "${cane_rebuilder_dir}/BrxWalker.cpp"
        "${cane_rebuilder_dir}/GeometryWalker.cpp"
        "${cane_rebuilder_dir}/ObjectWalker.cpp"
        "${cane_rebuilder_dir}/OptionWalker.cpp"
        "${cane_rebuilder_dir}/SpliceWalker.cpp"
        "${cane_rebuilder_dir}/TriangleList.cpp")
    target_include_directories(cane_extractor PUBLIC platform/extractor)
    target_include_directories(cane_extractor PRIVATE "File Extractor GUI" "${cane_rebuilder_dir}")
    target_compile_features(cane_extractor PUBLIC cxx_std_17)
    target_compile_definitions(cane_extractor PRIVATE
        CBinaryInputStream=RbxBinaryInputStream BrxWalker=RbxBrxWalker
        StringEncoding=RbxStringEncoding BrxSourceRegion=RbxBrxSourceRegion
        Vec2=RbxVec2 Vec3=RbxVec3 Vec4=RbxVec4 WalkStats=RbxWalkStats
        GeometrySummary=RbxGeometrySummary OptionKind=RbxOptionKind
        TriangleList=RbxTriangleList)
    target_link_libraries(cane_ios PUBLIC cane_extractor)

    target_link_libraries(ProjectCane PRIVATE cane_ios)

    # Static FFmpeg needs the system zlib; SDL2 pulls in the UIKit frameworks.
    target_link_libraries(ProjectCane PRIVATE z)
    # SDL provides the real iOS entry point (UIApplicationMain) in SDL2main and
    # calls the game main as SDL_main (see platform/platform.h).
    if(TARGET SDL2::SDL2main)
        target_link_libraries(ProjectCane PRIVATE SDL2::SDL2main)
    elseif(TARGET SDL2main)
        target_link_libraries(ProjectCane PRIVATE SDL2main)
    else()
        message(FATAL_ERROR "SDL2main target not found; iOS needs it for main()")
    endif()
    # Release version v0.1.<commit count>; CI passes -DCANE_APP_VERSION and -DCANE_GIT_SHA.
    if(NOT CANE_APP_VERSION)
        set(CANE_APP_VERSION "0.1.0")
    endif()
    if(NOT CANE_GIT_SHA)
        set(CANE_GIT_SHA "dev")
    endif()
    target_compile_definitions(ProjectCane PRIVATE
        CANE_APP_VERSION="${CANE_APP_VERSION}" CANE_GIT_SHA="${CANE_GIT_SHA}")
    set_target_properties(ProjectCane PROPERTIES
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.projectcane.ios"
        MACOSX_BUNDLE_BUNDLE_NAME "ProjectCane"
        MACOSX_BUNDLE_BUNDLE_VERSION "${CANE_APP_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${CANE_APP_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist.in"
        XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO"
        XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO"
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
    # App icon (single 1024x1024 image; Xcode generates the other sizes).
    target_sources(ProjectCane PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets")
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/ios/Assets.xcassets" PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)
endif()

if(MSVC)
    set_property(TARGET ProjectCane cane_ui PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if(TARGET glfw)
        set_property(TARGET glfw PROPERTY
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    install(TARGETS ProjectCane BUNDLE DESTINATION .)
else()
    install(TARGETS ProjectCane Sly1BrxRebuilder Sly1PalExtractor RUNTIME DESTINATION bin)
endif()
