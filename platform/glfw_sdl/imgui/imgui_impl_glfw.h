// Stand-in for Dear ImGui's GLFW backend, used when CANE_SDL_WINDOW=ON.
// Same entry points the game calls; implemented in imgui_impl_cane_sdl.cpp
// on top of the GLFW-on-SDL2 shim (taps arrive as left-button mouse events).
#pragma once
#include "imgui/imgui.h"
#include <GLFW/glfw3.h>

bool ImGui_ImplGlfw_InitForOpenGL(GLFWwindow* window, bool install_callbacks);
void ImGui_ImplGlfw_Shutdown();
void ImGui_ImplGlfw_NewFrame();
