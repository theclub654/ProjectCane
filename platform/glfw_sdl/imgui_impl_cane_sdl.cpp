// Minimal ImGui platform backend over the GLFW-on-SDL2 shim.
// Feeds display size, delta time, pointer position and buttons. Keyboard,
// text input and clipboard are not wired up yet (not needed for touch menus).

#include "imgui/imgui.h"
#include "imgui/imgui_impl_glfw.h"

namespace
{
GLFWwindow* g_window = nullptr;
double g_lastTime = 0.0;
}

bool ImGui_ImplGlfw_InitForOpenGL(GLFWwindow* window, bool install_callbacks)
{
    (void)install_callbacks;
    g_window = window;
    g_lastTime = glfwGetTime();

    ImGuiIO& io = ImGui::GetIO();
    io.BackendPlatformName = "cane_sdl_glfw_shim";
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
    return true;
}

void ImGui_ImplGlfw_Shutdown()
{
    g_window = nullptr;
    ImGuiIO& io = ImGui::GetIO();
    io.BackendPlatformName = nullptr;
}

void ImGui_ImplGlfw_NewFrame()
{
    if (g_window == nullptr)
        return;

    ImGuiIO& io = ImGui::GetIO();

    int width = 0;
    int height = 0;
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    glfwGetWindowSize(g_window, &width, &height);
    glfwGetFramebufferSize(g_window, &framebufferWidth, &framebufferHeight);
    io.DisplaySize = ImVec2(static_cast<float>(width), static_cast<float>(height));
    if (width > 0 && height > 0)
    {
        io.DisplayFramebufferScale = ImVec2(
            static_cast<float>(framebufferWidth) / static_cast<float>(width),
            static_cast<float>(framebufferHeight) / static_cast<float>(height));
    }

    const double now = glfwGetTime();
    io.DeltaTime = now > g_lastTime ? static_cast<float>(now - g_lastTime) : (1.0f / 60.0f);
    g_lastTime = now;

    double x = 0.0;
    double y = 0.0;
    glfwGetCursorPos(g_window, &x, &y);
    io.AddMousePosEvent(static_cast<float>(x), static_cast<float>(y));
    io.AddMouseButtonEvent(0, glfwGetMouseButton(g_window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
    io.AddMouseButtonEvent(1, glfwGetMouseButton(g_window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS);
    io.AddMouseButtonEvent(2, glfwGetMouseButton(g_window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS);
}
