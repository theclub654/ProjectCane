// GLFW-compatible subset on SDL2. See GLFW/glfw3.h.
//
// Scope: exactly the calls ProjectCane makes. On iOS SDL turns touches into
// left-button mouse events by default, so menus work by tapping; dedicated
// touch controls for gameplay are a separate step.

#include "GLFW/glfw3.h"

#include <atomic>
#include <SDL.h>
#include <SDL_syswm.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#include <OpenGLES/ES3/gl.h>
#endif
#endif

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct GLFWwindow
{
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
    bool shouldClose = false;
    bool autoIconify = true;
    int cursorMode = GLFW_CURSOR_NORMAL;
    double cursorX = 0.0;
    double cursorY = 0.0;
    GLFWframebuffersizefun framebufferSizeCallback = nullptr;
    GLFWwindowfocusfun focusCallback = nullptr;
    GLFWcursorposfun cursorPosCallback = nullptr;
    GLFWmousebuttonfun mouseButtonCallback = nullptr;
    GLFWscrollfun scrollCallback = nullptr;
};

struct GLFWmonitor
{
    int displayIndex = 0;
    std::string name;
    GLFWvidmode mode{};
};

namespace
{
GLFWerrorfun g_errorCallback = nullptr;
int g_lastError = GLFW_NO_ERROR;
std::string g_lastErrorText;
bool g_initialized = false;
Uint64 g_timerStart = 0;
GLFWwindow* g_window = nullptr;
int g_hintMajor = 4;
int g_hintMinor = 3;
bool g_hintAutoIconify = true;
std::vector<GLFWmonitor*> g_monitors;
std::vector<GLFWvidmode> g_videoModes;

void SetError(int code, const char* text)
{
    g_lastError = code;
    g_lastErrorText = text != nullptr ? text : "";
    if (g_errorCallback != nullptr)
        g_errorCallback(code, g_lastErrorText.c_str());
}

void RefreshMonitors()
{
    for (GLFWmonitor* monitor : g_monitors)
        delete monitor;
    g_monitors.clear();

    const int count = SDL_GetNumVideoDisplays();
    for (int i = 0; i < count; ++i)
    {
        auto* monitor = new GLFWmonitor();
        monitor->displayIndex = i;
        const char* name = SDL_GetDisplayName(i);
        monitor->name = name != nullptr ? name : "Display";

        SDL_DisplayMode mode{};
        if (SDL_GetDesktopDisplayMode(i, &mode) == 0)
        {
            monitor->mode.width = mode.w;
            monitor->mode.height = mode.h;
            monitor->mode.redBits = 8;
            monitor->mode.greenBits = 8;
            monitor->mode.blueBits = 8;
            monitor->mode.refreshRate = mode.refresh_rate != 0 ? mode.refresh_rate : 60;
        }
        g_monitors.push_back(monitor);
    }
}

// GLFW key code -> SDL scancode. Returns SDL_SCANCODE_UNKNOWN when unmapped.
SDL_Scancode ScancodeForKey(int key)
{
    if (key >= GLFW_KEY_A && key <= GLFW_KEY_Z)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (key - GLFW_KEY_A));
    if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (key - GLFW_KEY_1));
    if (key == GLFW_KEY_0)
        return SDL_SCANCODE_0;
    if (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F12)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_F1 + (key - GLFW_KEY_F1));
    if (key >= GLFW_KEY_KP_1 && key <= GLFW_KEY_KP_9)
        return static_cast<SDL_Scancode>(SDL_SCANCODE_KP_1 + (key - GLFW_KEY_KP_1));

    switch (key)
    {
    case GLFW_KEY_SPACE: return SDL_SCANCODE_SPACE;
    case GLFW_KEY_APOSTROPHE: return SDL_SCANCODE_APOSTROPHE;
    case GLFW_KEY_COMMA: return SDL_SCANCODE_COMMA;
    case GLFW_KEY_MINUS: return SDL_SCANCODE_MINUS;
    case GLFW_KEY_PERIOD: return SDL_SCANCODE_PERIOD;
    case GLFW_KEY_SLASH: return SDL_SCANCODE_SLASH;
    case GLFW_KEY_SEMICOLON: return SDL_SCANCODE_SEMICOLON;
    case GLFW_KEY_EQUAL: return SDL_SCANCODE_EQUALS;
    case GLFW_KEY_LEFT_BRACKET: return SDL_SCANCODE_LEFTBRACKET;
    case GLFW_KEY_BACKSLASH: return SDL_SCANCODE_BACKSLASH;
    case GLFW_KEY_RIGHT_BRACKET: return SDL_SCANCODE_RIGHTBRACKET;
    case GLFW_KEY_GRAVE_ACCENT: return SDL_SCANCODE_GRAVE;
    case GLFW_KEY_ESCAPE: return SDL_SCANCODE_ESCAPE;
    case GLFW_KEY_ENTER: return SDL_SCANCODE_RETURN;
    case GLFW_KEY_TAB: return SDL_SCANCODE_TAB;
    case GLFW_KEY_BACKSPACE: return SDL_SCANCODE_BACKSPACE;
    case GLFW_KEY_INSERT: return SDL_SCANCODE_INSERT;
    case GLFW_KEY_DELETE: return SDL_SCANCODE_DELETE;
    case GLFW_KEY_RIGHT: return SDL_SCANCODE_RIGHT;
    case GLFW_KEY_LEFT: return SDL_SCANCODE_LEFT;
    case GLFW_KEY_DOWN: return SDL_SCANCODE_DOWN;
    case GLFW_KEY_UP: return SDL_SCANCODE_UP;
    case GLFW_KEY_PAGE_UP: return SDL_SCANCODE_PAGEUP;
    case GLFW_KEY_PAGE_DOWN: return SDL_SCANCODE_PAGEDOWN;
    case GLFW_KEY_HOME: return SDL_SCANCODE_HOME;
    case GLFW_KEY_END: return SDL_SCANCODE_END;
    case GLFW_KEY_CAPS_LOCK: return SDL_SCANCODE_CAPSLOCK;
    case GLFW_KEY_SCROLL_LOCK: return SDL_SCANCODE_SCROLLLOCK;
    case GLFW_KEY_NUM_LOCK: return SDL_SCANCODE_NUMLOCKCLEAR;
    case GLFW_KEY_PRINT_SCREEN: return SDL_SCANCODE_PRINTSCREEN;
    case GLFW_KEY_PAUSE: return SDL_SCANCODE_PAUSE;
    case GLFW_KEY_KP_0: return SDL_SCANCODE_KP_0;
    case GLFW_KEY_KP_DECIMAL: return SDL_SCANCODE_KP_PERIOD;
    case GLFW_KEY_KP_DIVIDE: return SDL_SCANCODE_KP_DIVIDE;
    case GLFW_KEY_KP_MULTIPLY: return SDL_SCANCODE_KP_MULTIPLY;
    case GLFW_KEY_KP_SUBTRACT: return SDL_SCANCODE_KP_MINUS;
    case GLFW_KEY_KP_ADD: return SDL_SCANCODE_KP_PLUS;
    case GLFW_KEY_KP_ENTER: return SDL_SCANCODE_KP_ENTER;
    case GLFW_KEY_KP_EQUAL: return SDL_SCANCODE_KP_EQUALS;
    case GLFW_KEY_LEFT_SHIFT: return SDL_SCANCODE_LSHIFT;
    case GLFW_KEY_LEFT_CONTROL: return SDL_SCANCODE_LCTRL;
    case GLFW_KEY_LEFT_ALT: return SDL_SCANCODE_LALT;
    case GLFW_KEY_LEFT_SUPER: return SDL_SCANCODE_LGUI;
    case GLFW_KEY_RIGHT_SHIFT: return SDL_SCANCODE_RSHIFT;
    case GLFW_KEY_RIGHT_CONTROL: return SDL_SCANCODE_RCTRL;
    case GLFW_KEY_RIGHT_ALT: return SDL_SCANCODE_RALT;
    case GLFW_KEY_RIGHT_SUPER: return SDL_SCANCODE_RGUI;
    case GLFW_KEY_MENU: return SDL_SCANCODE_MENU;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

int ButtonFromSdl(Uint8 sdlButton)
{
    switch (sdlButton)
    {
    case SDL_BUTTON_LEFT: return GLFW_MOUSE_BUTTON_LEFT;
    case SDL_BUTTON_RIGHT: return GLFW_MOUSE_BUTTON_RIGHT;
    case SDL_BUTTON_MIDDLE: return GLFW_MOUSE_BUTTON_MIDDLE;
    case SDL_BUTTON_X1: return GLFW_MOUSE_BUTTON_4;
    case SDL_BUTTON_X2: return GLFW_MOUSE_BUTTON_5;
    default: return -1;
    }
}

void GetFramebufferSizeInternal(GLFWwindow* window, int* width, int* height)
{
    int w = 0;
    int h = 0;
    SDL_GL_GetDrawableSize(window->window, &w, &h);
    if (width != nullptr)
        *width = w;
    if (height != nullptr)
        *height = h;
}

void HandleEvent(const SDL_Event& event)
{
    GLFWwindow* window = g_window;
    if (window == nullptr)
        return;

    switch (event.type)
    {
    case SDL_QUIT:
        window->shouldClose = true;
        break;

    case SDL_WINDOWEVENT:
        switch (event.window.event)
        {
        case SDL_WINDOWEVENT_CLOSE:
            window->shouldClose = true;
            break;
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_RESIZED:
            if (window->framebufferSizeCallback != nullptr)
            {
                int w = 0;
                int h = 0;
                GetFramebufferSizeInternal(window, &w, &h);
                window->framebufferSizeCallback(window, w, h);
            }
            break;
        case SDL_WINDOWEVENT_FOCUS_GAINED:
            if (window->focusCallback != nullptr)
                window->focusCallback(window, GLFW_TRUE);
            break;
        case SDL_WINDOWEVENT_FOCUS_LOST:
            if (window->focusCallback != nullptr)
                window->focusCallback(window, GLFW_FALSE);
            break;
        default:
            break;
        }
        break;

    case SDL_MOUSEMOTION:
        if (window->cursorMode == GLFW_CURSOR_DISABLED)
        {
            // GLFW reports an unbounded virtual position while the cursor is captured.
            window->cursorX += event.motion.xrel;
            window->cursorY += event.motion.yrel;
        }
        else
        {
            window->cursorX = event.motion.x;
            window->cursorY = event.motion.y;
        }
        if (window->cursorPosCallback != nullptr)
            window->cursorPosCallback(window, window->cursorX, window->cursorY);
        break;

    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
    {
        const int button = ButtonFromSdl(event.button.button);
        if (button >= 0 && window->mouseButtonCallback != nullptr)
        {
            const int action = event.type == SDL_MOUSEBUTTONDOWN ? GLFW_PRESS : GLFW_RELEASE;
            window->mouseButtonCallback(window, button, action, 0);
        }
        break;
    }

    case SDL_MOUSEWHEEL:
        if (window->scrollCallback != nullptr)
            window->scrollCallback(window, event.wheel.x, event.wheel.y);
        break;

    default:
        break;
    }
}
} // namespace

extern "C" {

#if defined(__APPLE__) && TARGET_OS_IPHONE
static std::atomic<bool> g_appInBackground{ false };

// Runs on the thread iOS delivers the lifecycle callback on, before the app is
// suspended; GL calls after WILLENTERBACKGROUND make the GPU driver fail.
static int SDLCALL LifecycleWatch(void*, SDL_Event* event)
{
    switch (event->type)
    {
    case SDL_APP_WILLENTERBACKGROUND:
    case SDL_APP_DIDENTERBACKGROUND:
        g_appInBackground = true;
        break;
    case SDL_APP_DIDENTERFOREGROUND:
    case SDL_APP_WILLENTERFOREGROUND:
        g_appInBackground = false;
        break;
    default:
        break;
    }
    return 1;
}
bool caneIsAppInBackground(void) { return g_appInBackground.load(); }
#else
bool caneIsAppInBackground(void) { return false; }
#endif

int glfwInit(void)
{
    if (g_initialized)
        return GLFW_TRUE;
#if defined(__APPLE__) && TARGET_OS_IPHONE
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0)
    {
        SetError(1, SDL_GetError());
        return GLFW_FALSE;
    }
#if defined(__APPLE__) && TARGET_OS_IPHONE
    SDL_AddEventWatch(LifecycleWatch, nullptr);
#endif
    g_timerStart = SDL_GetPerformanceCounter();
    RefreshMonitors();
    g_initialized = true;
    return GLFW_TRUE;
}

void glfwTerminate(void)
{
    if (!g_initialized)
        return;
    for (GLFWmonitor* monitor : g_monitors)
        delete monitor;
    g_monitors.clear();
    SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
    g_initialized = false;
}

GLFWerrorfun glfwSetErrorCallback(GLFWerrorfun callback)
{
    GLFWerrorfun previous = g_errorCallback;
    g_errorCallback = callback;
    return previous;
}

int glfwGetError(const char** description)
{
    const int error = g_lastError;
    if (description != nullptr)
        *description = error != GLFW_NO_ERROR ? g_lastErrorText.c_str() : nullptr;
    g_lastError = GLFW_NO_ERROR;
    return error;
}

double glfwGetTime(void)
{
    const Uint64 now = SDL_GetPerformanceCounter();
    return static_cast<double>(now - g_timerStart) /
        static_cast<double>(SDL_GetPerformanceFrequency());
}

void glfwWindowHint(int hint, int value)
{
    switch (hint)
    {
    case GLFW_CONTEXT_VERSION_MAJOR: g_hintMajor = value; break;
    case GLFW_CONTEXT_VERSION_MINOR: g_hintMinor = value; break;
    case GLFW_AUTO_ICONIFY: g_hintAutoIconify = value != GLFW_FALSE; break;
    default: break; // Profile request is derived from the target below.
    }
}

GLFWwindow* glfwCreateWindow(int width, int height, const char* title,
    GLFWmonitor* monitor, GLFWwindow* share)
{
    (void)share;
    if (!g_initialized && glfwInit() != GLFW_TRUE)
        return nullptr;

#if defined(__APPLE__) && TARGET_OS_IPHONE
    // iOS only offers OpenGL ES. The renderer must target ES 3.0.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_FULLSCREEN;
#else
    // Non-iOS builds of this shim (used for desktop testing) keep the
    // requested desktop core profile.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, g_hintMajor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, g_hintMinor);
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE;
    if (monitor != nullptr)
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    auto* handle = new GLFWwindow();
    handle->autoIconify = g_hintAutoIconify;
    handle->window = SDL_CreateWindow(title != nullptr ? title : "",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
    if (handle->window == nullptr)
    {
        SetError(2, SDL_GetError());
        delete handle;
        return nullptr;
    }

    handle->context = SDL_GL_CreateContext(handle->window);
    if (handle->context == nullptr)
    {
        SetError(3, SDL_GetError());
        SDL_DestroyWindow(handle->window);
        delete handle;
        return nullptr;
    }

    g_window = handle;
    return handle;
}

void glfwDestroyWindow(GLFWwindow* window)
{
    if (window == nullptr)
        return;
    if (window->context != nullptr)
        SDL_GL_DeleteContext(window->context);
    if (window->window != nullptr)
        SDL_DestroyWindow(window->window);
    if (g_window == window)
        g_window = nullptr;
    delete window;
}

int glfwWindowShouldClose(GLFWwindow* window)
{
    return window != nullptr && window->shouldClose ? GLFW_TRUE : GLFW_FALSE;
}

void glfwMakeContextCurrent(GLFWwindow* window)
{
    if (window != nullptr)
        SDL_GL_MakeCurrent(window->window, window->context);
    else
        SDL_GL_MakeCurrent(nullptr, nullptr);
}

void glfwSwapBuffers(GLFWwindow* window)
{
    if (window == nullptr)
        return;
#if defined(__APPLE__) && TARGET_OS_IPHONE
    // SDL presents whichever renderbuffer is bound. Game code binds its own
    // (depth) renderbuffers, so rebind the one the screen shows before presenting.
    const unsigned int colorbuffer = caneGetDefaultColorbuffer(window);
    if (colorbuffer != 0)
        glBindRenderbuffer(GL_RENDERBUFFER, colorbuffer);
#endif
    SDL_GL_SwapWindow(window->window);
}

unsigned int caneGetDefaultFramebuffer(GLFWwindow* window)
{
#if defined(__APPLE__) && TARGET_OS_IPHONE
    if (window == nullptr)
        return 0;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window->window, &info) && info.subsystem == SDL_SYSWM_UIKIT)
        return info.info.uikit.framebuffer;
#else
    (void)window;
#endif
    return 0;
}

unsigned int caneGetDefaultColorbuffer(GLFWwindow* window)
{
#if defined(__APPLE__) && TARGET_OS_IPHONE
    if (window == nullptr)
        return 0;
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (SDL_GetWindowWMInfo(window->window, &info) && info.subsystem == SDL_SYSWM_UIKIT)
        return info.info.uikit.colorbuffer;
#else
    (void)window;
#endif
    return 0;
}

void glfwSwapInterval(int interval)
{
    SDL_GL_SetSwapInterval(interval);
}

GLFWglproc glfwGetProcAddress(const char* procname)
{
    return reinterpret_cast<GLFWglproc>(SDL_GL_GetProcAddress(procname));
}

void glfwPollEvents(void)
{
    SDL_Event event;
    while (SDL_PollEvent(&event))
        HandleEvent(event);
}

void glfwWaitEventsTimeout(double timeout)
{
    SDL_Event event;
    const int ms = timeout > 0.0 ? static_cast<int>(timeout * 1000.0) : 0;
    if (SDL_WaitEventTimeout(&event, ms))
        HandleEvent(event);
    glfwPollEvents();
}

void glfwGetWindowSize(GLFWwindow* window, int* width, int* height)
{
    int w = 0;
    int h = 0;
    if (window != nullptr)
        SDL_GetWindowSize(window->window, &w, &h);
    if (width != nullptr)
        *width = w;
    if (height != nullptr)
        *height = h;
}

void glfwGetFramebufferSize(GLFWwindow* window, int* width, int* height)
{
    int w = 0;
    int h = 0;
    if (window != nullptr)
        GetFramebufferSizeInternal(window, &w, &h);
    if (width != nullptr)
        *width = w;
    if (height != nullptr)
        *height = h;
}

void glfwGetWindowPos(GLFWwindow* window, int* xpos, int* ypos)
{
    int x = 0;
    int y = 0;
    if (window != nullptr)
        SDL_GetWindowPosition(window->window, &x, &y);
    if (xpos != nullptr)
        *xpos = x;
    if (ypos != nullptr)
        *ypos = y;
}

void glfwSetWindowPos(GLFWwindow* window, int xpos, int ypos)
{
    if (window != nullptr)
        SDL_SetWindowPosition(window->window, xpos, ypos);
}

void glfwGetWindowContentScale(GLFWwindow* window, float* xscale, float* yscale)
{
    float sx = 1.0f;
    float sy = 1.0f;
    if (window != nullptr)
    {
        int ww = 0;
        int wh = 0;
        int fw = 0;
        int fh = 0;
        SDL_GetWindowSize(window->window, &ww, &wh);
        GetFramebufferSizeInternal(window, &fw, &fh);
        if (ww > 0 && wh > 0)
        {
            sx = static_cast<float>(fw) / static_cast<float>(ww);
            sy = static_cast<float>(fh) / static_cast<float>(wh);
        }
    }
    if (xscale != nullptr)
        *xscale = sx;
    if (yscale != nullptr)
        *yscale = sy;
}

int glfwGetWindowAttrib(GLFWwindow* window, int attrib)
{
    if (window == nullptr)
        return 0;
    const Uint32 flags = SDL_GetWindowFlags(window->window);
    switch (attrib)
    {
    case GLFW_FOCUSED: return (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
    case GLFW_ICONIFIED: return (flags & SDL_WINDOW_MINIMIZED) != 0;
    case GLFW_DECORATED: return (flags & SDL_WINDOW_BORDERLESS) == 0;
    case GLFW_AUTO_ICONIFY: return window->autoIconify ? 1 : 0;
    default: return 0;
    }
}

void glfwSetWindowAttrib(GLFWwindow* window, int attrib, int value)
{
    if (window == nullptr)
        return;
    switch (attrib)
    {
    case GLFW_DECORATED:
        SDL_SetWindowBordered(window->window, value != GLFW_FALSE ? SDL_TRUE : SDL_FALSE);
        break;
    case GLFW_AUTO_ICONIFY:
        window->autoIconify = value != GLFW_FALSE;
        break;
    default:
        break;
    }
}

void glfwIconifyWindow(GLFWwindow* window)
{
    if (window != nullptr)
        SDL_MinimizeWindow(window->window);
}

GLFWmonitor* glfwGetWindowMonitor(GLFWwindow* window)
{
    if (window == nullptr)
        return nullptr;
    const Uint32 flags = SDL_GetWindowFlags(window->window);
    if ((flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) == 0)
        return nullptr;
    const int index = SDL_GetWindowDisplayIndex(window->window);
    if (g_monitors.empty())
        RefreshMonitors();
    if (index >= 0 && index < static_cast<int>(g_monitors.size()))
        return g_monitors[index];
    return glfwGetPrimaryMonitor();
}

void glfwSetWindowMonitor(GLFWwindow* window, GLFWmonitor* monitor,
    int xpos, int ypos, int width, int height, int refreshRate)
{
    (void)refreshRate;
    if (window == nullptr)
        return;
    if (monitor != nullptr)
    {
        SDL_SetWindowFullscreen(window->window, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    else
    {
        SDL_SetWindowFullscreen(window->window, 0);
        SDL_SetWindowSize(window->window, width, height);
        SDL_SetWindowPosition(window->window, xpos, ypos);
    }
}

GLFWmonitor** glfwGetMonitors(int* count)
{
    if (g_monitors.empty())
        RefreshMonitors();
    if (count != nullptr)
        *count = static_cast<int>(g_monitors.size());
    return g_monitors.empty() ? nullptr : g_monitors.data();
}

GLFWmonitor* glfwGetPrimaryMonitor(void)
{
    if (g_monitors.empty())
        RefreshMonitors();
    return g_monitors.empty() ? nullptr : g_monitors[0];
}

void glfwGetMonitorPos(GLFWmonitor* monitor, int* xpos, int* ypos)
{
    SDL_Rect bounds{};
    if (monitor != nullptr)
        SDL_GetDisplayBounds(monitor->displayIndex, &bounds);
    if (xpos != nullptr)
        *xpos = bounds.x;
    if (ypos != nullptr)
        *ypos = bounds.y;
}

void glfwGetMonitorWorkarea(GLFWmonitor* monitor, int* xpos, int* ypos,
    int* width, int* height)
{
    SDL_Rect area{};
    if (monitor != nullptr)
        SDL_GetDisplayUsableBounds(monitor->displayIndex, &area);
    if (xpos != nullptr)
        *xpos = area.x;
    if (ypos != nullptr)
        *ypos = area.y;
    if (width != nullptr)
        *width = area.w;
    if (height != nullptr)
        *height = area.h;
}

const char* glfwGetMonitorName(GLFWmonitor* monitor)
{
    return monitor != nullptr ? monitor->name.c_str() : nullptr;
}

const GLFWvidmode* glfwGetVideoMode(GLFWmonitor* monitor)
{
    return monitor != nullptr ? &monitor->mode : nullptr;
}

const GLFWvidmode* glfwGetVideoModes(GLFWmonitor* monitor, int* count)
{
    g_videoModes.clear();
    if (monitor != nullptr)
    {
        const int modes = SDL_GetNumDisplayModes(monitor->displayIndex);
        for (int i = 0; i < modes; ++i)
        {
            SDL_DisplayMode mode{};
            if (SDL_GetDisplayMode(monitor->displayIndex, i, &mode) != 0)
                continue;
            GLFWvidmode converted{};
            converted.width = mode.w;
            converted.height = mode.h;
            converted.redBits = 8;
            converted.greenBits = 8;
            converted.blueBits = 8;
            converted.refreshRate = mode.refresh_rate;
            g_videoModes.push_back(converted);
        }
    }
    if (count != nullptr)
        *count = static_cast<int>(g_videoModes.size());
    return g_videoModes.empty() ? nullptr : g_videoModes.data();
}

int glfwGetKey(GLFWwindow* window, int key)
{
    (void)window;
    const SDL_Scancode scancode = ScancodeForKey(key);
    if (scancode == SDL_SCANCODE_UNKNOWN)
        return GLFW_RELEASE;
    const Uint8* state = SDL_GetKeyboardState(nullptr);
    return state != nullptr && state[scancode] != 0 ? GLFW_PRESS : GLFW_RELEASE;
}

const char* glfwGetKeyName(int key, int scancode)
{
    (void)scancode;
    const SDL_Scancode sdlScancode = ScancodeForKey(key);
    if (sdlScancode == SDL_SCANCODE_UNKNOWN)
        return nullptr;
    const char* name = SDL_GetKeyName(SDL_GetKeyFromScancode(sdlScancode));
    return name != nullptr && *name != '\0' ? name : nullptr;
}

int glfwGetMouseButton(GLFWwindow* window, int button)
{
    (void)window;
    const Uint32 state = SDL_GetMouseState(nullptr, nullptr);
    switch (button)
    {
    case GLFW_MOUSE_BUTTON_LEFT: return (state & SDL_BUTTON_LMASK) != 0;
    case GLFW_MOUSE_BUTTON_RIGHT: return (state & SDL_BUTTON_RMASK) != 0;
    case GLFW_MOUSE_BUTTON_MIDDLE: return (state & SDL_BUTTON_MMASK) != 0;
    case GLFW_MOUSE_BUTTON_4: return (state & SDL_BUTTON_X1MASK) != 0;
    case GLFW_MOUSE_BUTTON_5: return (state & SDL_BUTTON_X2MASK) != 0;
    default: return GLFW_RELEASE;
    }
}

void glfwGetCursorPos(GLFWwindow* window, double* xpos, double* ypos)
{
    if (xpos != nullptr)
        *xpos = window != nullptr ? window->cursorX : 0.0;
    if (ypos != nullptr)
        *ypos = window != nullptr ? window->cursorY : 0.0;
}

void glfwSetInputMode(GLFWwindow* window, int mode, int value)
{
    if (window == nullptr || mode != GLFW_CURSOR)
        return;
    window->cursorMode = value;
    SDL_SetRelativeMouseMode(value == GLFW_CURSOR_DISABLED ? SDL_TRUE : SDL_FALSE);
    SDL_ShowCursor(value == GLFW_CURSOR_NORMAL ? SDL_ENABLE : SDL_DISABLE);
}

int glfwGetInputMode(GLFWwindow* window, int mode)
{
    if (window != nullptr && mode == GLFW_CURSOR)
        return window->cursorMode;
    return 0;
}

GLFWframebuffersizefun glfwSetFramebufferSizeCallback(GLFWwindow* window,
    GLFWframebuffersizefun callback)
{
    GLFWframebuffersizefun previous = window->framebufferSizeCallback;
    window->framebufferSizeCallback = callback;
    return previous;
}

GLFWwindowfocusfun glfwSetWindowFocusCallback(GLFWwindow* window,
    GLFWwindowfocusfun callback)
{
    GLFWwindowfocusfun previous = window->focusCallback;
    window->focusCallback = callback;
    return previous;
}

GLFWcursorposfun glfwSetCursorPosCallback(GLFWwindow* window,
    GLFWcursorposfun callback)
{
    GLFWcursorposfun previous = window->cursorPosCallback;
    window->cursorPosCallback = callback;
    return previous;
}

GLFWmousebuttonfun glfwSetMouseButtonCallback(GLFWwindow* window,
    GLFWmousebuttonfun callback)
{
    GLFWmousebuttonfun previous = window->mouseButtonCallback;
    window->mouseButtonCallback = callback;
    return previous;
}

GLFWscrollfun glfwSetScrollCallback(GLFWwindow* window, GLFWscrollfun callback)
{
    GLFWscrollfun previous = window->scrollCallback;
    window->scrollCallback = callback;
    return previous;
}

} // extern "C"
