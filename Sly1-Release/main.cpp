#include <cstdio>
#ifdef CANE_IOS
#include <csignal>
#include <exception>
#include <filesystem>
#include <unistd.h>
#include "ios/import_screen.h"
#include "ios/touch_controls.h"
#endif
#include "main.h"
#include "hide.h"
#include "update.h"
#include "jump.h"
#include "pipe.h"
#include "target.h"
#include "sensor.h"
#include "save.h"
#include "fmv.h"
#include "sound.h"
#include "tv.h"
#include "resource1.h"
#include "runtime_error.h"
#include "emitter.h"
#include "blip.h"
#include "content.h"
#include "../platform/platform.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <exception>
#include <filesystem>
#include <iostream>
#include <thread>

#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

bool g_fDeveloperDebugMode = false;

namespace
{
void LoadDebugModeSetting()
{
	g_fDeveloperDebugMode = cane::DebugMode();
}

class FramePacer
{
public:
    using Clock = std::chrono::steady_clock;

    FramePacer()
        : m_deadline(Clock::now())
    {
#ifdef _WIN32
        // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION is 0x2. Use the value directly
        // so this still builds with Windows SDKs that predate the named flag.
        m_timer = CreateWaitableTimerExW(
            nullptr, nullptr, 0x2, TIMER_MODIFY_STATE | SYNCHRONIZE);

        if (m_timer == nullptr)
            m_timer = CreateWaitableTimerExW(
                nullptr, nullptr, 0, TIMER_MODIFY_STATE | SYNCHRONIZE);
#endif
    }

    ~FramePacer()
    {
#ifdef _WIN32
        if (m_timer != nullptr)
            CloseHandle(m_timer);
#endif
    }

    void Wait()
    {
        constexpr auto kSpinMargin = std::chrono::microseconds(500);
        if (m_frameRate != g_targetFrameRate)
        {
            m_frameRate = g_targetFrameRate;
            m_deadline = Clock::now();
        }

        const auto frameDuration = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / static_cast<double>(m_frameRate)));

        m_deadline += frameDuration;
        auto now = Clock::now();

        if (now >= m_deadline)
        {
            // Drop missed presentation deadlines. The next call schedules one
            // complete interval from this presentation rather than catching up.
            m_deadline = now;
            return;
        }

        const auto coarseDeadline = m_deadline - kSpinMargin;
        if (now < coarseDeadline)
        {
#ifdef _WIN32
            if (m_timer != nullptr)
            {
                const auto wait100ns = std::chrono::duration_cast<
                    std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>>(
                        coarseDeadline - now).count();

                LARGE_INTEGER dueTime{};
                dueTime.QuadPart = -(std::max<LONGLONG>)(1, wait100ns);

                if (SetWaitableTimer(m_timer, &dueTime, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(m_timer, INFINITE);
                else
                    std::this_thread::sleep_until(coarseDeadline);
            }
            else
            {
                std::this_thread::sleep_until(coarseDeadline);
            }
#else
			std::this_thread::sleep_until(coarseDeadline);
#endif
        }

        // YieldProcessor is a CPU pause hint, not a scheduler yield. It keeps
        // the final sub-millisecond boundary precise without giving up a full
        // Windows scheduling quantum.
        while (Clock::now() < m_deadline)
#ifdef _WIN32
            YieldProcessor();
#else
			std::this_thread::yield();
#endif
    }

    void Resync()
    {
        m_frameRate = g_targetFrameRate;
        m_deadline = Clock::now();
    }

private:
#ifdef _WIN32
    HANDLE m_timer = nullptr;
#endif
    Clock::time_point m_deadline;
    int m_frameRate = 60;
};

FramePacer* s_framePacer = nullptr;
bool s_runningFrame = false;

void FlushTransitionFrame()
{
    // The previous game frame has already been presented. Drain outstanding
    // GPU work and leave that front-buffer image visible while the synchronous
    // world transition runs. This is the original lightweight desktop path:
    // no extra framebuffer allocation, copy, redraw, or swap.
    glFinish();
}

void RunGameFrame()
{
#ifdef CANE_IOS
    // iOS fails GPU submissions made while the app is in the background; idle
    // instead of rendering until it returns.
    if (caneIsAppInBackground())
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        glfwPollEvents();
        if (s_framePacer != nullptr)
            s_framePacer->Resync();
        return;
    }
#endif
    if (s_runningFrame)
        return;

    s_runningFrame = true;

    // Retail leaves the movie queued while the outgoing wipe is visible.
    // Once the screen reaches black, play the movie before executing the
    // transition that replaces the current world.
    if (FCutscenePending() && g_wipe.wipes != WIPES_WipingOut)
    {
        ExecutePendingCutscenes();
    }

    if (g_transition.m_fPending != 0)
    {
		FlushTransitionFrame();
		g_transition.Execute(file);
		if (s_framePacer != nullptr)
			s_framePacer->Resync();
    }

    if (FCutscenePending() && g_wipe.wipes != WIPES_WipingOut)
    {
        ExecutePendingCutscenes();
    }

    static bool s_fF3WasDown = false;
	const bool fF3Down = g_fDeveloperDebugMode && g_gl.window != nullptr &&
        glfwGetKey(g_gl.window, GLFW_KEY_F3) == GLFW_PRESS;
    if (fF3Down && !s_fF3WasDown)
    {
        g_fDebugGuiOpen = !g_fDebugGuiOpen;

        int framebufferWidth = 0;
        int framebufferHeight = 0;
        glfwGetFramebufferSize(g_gl.window, &framebufferWidth, &framebufferHeight);
        FrameBufferSizeCallBack(g_gl.window, framebufferWidth, framebufferHeight);
    }
    s_fF3WasDown = fF3Down;

    g_sceneFbo = g_fMsaa ? g_gl.fboMSAA : g_gl.fbo;
    glBindFramebuffer(GL_FRAMEBUFFER, g_sceneFbo);

    glViewport(0, 0, g_gl.renderWidth, g_gl.renderHeight);
    glClearColor(rgbaSky.r, rgbaSky.g, rgbaSky.b, rgbaSky.a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

#ifdef CANE_IOS
    using PerfClock = std::chrono::steady_clock;
    const auto perfT0 = PerfClock::now();
    auto perfT1 = perfT0, perfT2 = perfT0, perfT3 = perfT0;
#endif
    g_joy.Update(g_gl.window);
    RenderMenuGui(g_psw);

    if (g_psw != nullptr)
    {
        UpdateUi(&g_ui);
        UpdateGameState(g_clock.dt);

        SetupCm(g_pcm);
        OpenFrame();
        MarkClockTick(&g_clock);
        UpdateCodes();
        UpdateSw(g_psw, g_clock.dt);
#ifdef CANE_IOS
        perfT1 = PerfClock::now();
#endif

        if (g_fRenderModels == true)
        {
            RenderSw(g_psw, g_pcm);
            RenderUi(&g_ui);
            DrawSw(g_psw, g_pcm);
        }
#ifdef CANE_IOS
        perfT2 = PerfClock::now();
#endif

        if (g_fRenderCollision == true)
		{
            DrawSwCollisionAll(g_pcm);
		}

		if (g_fRenderDialogTriggers == true)
			DrawSwDialogTriggers(g_pcm);

        DrawUi(&g_ui);
    }
#ifdef CANE_IOS
    perfT3 = PerfClock::now();
#endif

    if (g_fMsaa)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, g_gl.fboMSAA);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g_gl.fbo);
        glBlitFramebuffer(0, 0, g_gl.renderWidth, g_gl.renderHeight,
            0, 0, g_gl.renderWidth, g_gl.renderHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(g_gl.presentX, g_gl.presentY, g_gl.presentWidth, g_gl.presentHeight);

	// Presentation is a hard OpenGL state boundary. World, shadow, particle,
	// and UI passes are allowed to use these states internally, but none of
	// them may influence the default-framebuffer clear or fullscreen composite.
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);

    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    {
        glScreenShader.Use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_gl.fbc);
        glBindVertexArray(g_gl.sao);
        glDrawArrays(GL_TRIANGLES, 0, 6);

#ifdef CANE_IOS
        cane::ios::DrawTouchControls();
#endif
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
#ifdef CANE_IOS
    const auto perfBeforeSwap = std::chrono::steady_clock::now();
#endif
    glfwSwapBuffers(g_gl.window);
#ifdef CANE_IOS
    const auto perfAfterSwap = std::chrono::steady_clock::now();
#endif
    if (s_framePacer != nullptr)
        s_framePacer->Wait();
#ifdef CANE_IOS
    {
        // Frame timing log (every 120 frames) to find what limits the frame rate.
        static auto s_windowStart = perfBeforeSwap;
        static double s_cpuMs = 0, s_swapMs = 0, s_worstMs = 0, s_simMs = 0, s_rendMs = 0, s_uiMs = 0;
        static int s_frames = 0;
        static auto s_frameStart = perfBeforeSwap;
        const auto perfEnd = std::chrono::steady_clock::now();
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        s_cpuMs += ms(s_frameStart, perfBeforeSwap);
        s_swapMs += ms(perfBeforeSwap, perfAfterSwap);
        s_simMs += ms(perfT0, perfT1);
        s_rendMs += ms(perfT1, perfT2);
        s_uiMs += ms(perfT2, perfT3);
        s_worstMs = std::max(s_worstMs, ms(s_frameStart, perfEnd));
        s_frameStart = perfEnd;
        if (++s_frames >= 120)
        {
            const double total = ms(s_windowStart, perfEnd);
            std::cout << "[perf] fps=" << (s_frames * 1000.0 / total) << " frame_ms=" << total / s_frames
                << " cpu_ms=" << s_cpuMs / s_frames << " sim_ms=" << s_simMs / s_frames << " render_ms=" << s_rendMs / s_frames
                << " ui_ms=" << s_uiMs / s_frames << " swap_ms=" << s_swapMs / s_frames
                << " worst_ms=" << s_worstMs << " target=" << g_targetFrameRate
                << " res=" << g_gl.renderWidth << "x" << g_gl.renderHeight
                << " msaa=" << (g_fMsaa ? g_msaaSamples : 0) << ' ';
            cane_gles_log_frame_stats(s_frames);
            std::cout << std::endl;
            s_frames = 0; s_cpuMs = s_swapMs = s_worstMs = s_simMs = s_rendMs = s_uiMs = 0; s_windowStart = perfEnd;
        }
    }
#endif

    ++g_cframe;
    s_runningFrame = false;
}

#ifdef _WIN32
WNDPROC s_glfwWindowProc = nullptr;
constexpr UINT kRunTrackedWindowFrame = WM_APP + 0x504;
std::atomic_bool s_windowTracking = false;
std::atomic_bool s_windowFrameThreadRunning = false;
HWND s_gameWindow = nullptr;
std::thread s_windowFrameThread;
int s_cutsceneNcDrag = HTNOWHERE;
POINT s_cutsceneNcDragStart{};
RECT s_cutsceneNcWindowStart{};

bool BeginCutsceneNonClientDrag(HWND hwnd, int hitTest)
{
	switch (hitTest)
	{
	case HTCAPTION:
	case HTLEFT:
	case HTRIGHT:
	case HTTOP:
	case HTTOPLEFT:
	case HTTOPRIGHT:
	case HTBOTTOM:
	case HTBOTTOMLEFT:
	case HTBOTTOMRIGHT:
		break;
	default:
		return false;
	}

	s_cutsceneNcDrag = hitTest;
	GetCursorPos(&s_cutsceneNcDragStart);
	GetWindowRect(hwnd, &s_cutsceneNcWindowStart);
	SetCapture(hwnd);
	return true;
}

void UpdateCutsceneNonClientDrag(HWND hwnd)
{
	if (s_cutsceneNcDrag == HTNOWHERE)
		return;

	POINT cursor{};
	GetCursorPos(&cursor);
	const int dx = cursor.x - s_cutsceneNcDragStart.x;
	const int dy = cursor.y - s_cutsceneNcDragStart.y;
	RECT rect = s_cutsceneNcWindowStart;

	if (s_cutsceneNcDrag == HTCAPTION)
	{
		OffsetRect(&rect, dx, dy);
	}
	else
	{
		if (s_cutsceneNcDrag == HTLEFT || s_cutsceneNcDrag == HTTOPLEFT ||
			s_cutsceneNcDrag == HTBOTTOMLEFT)
			rect.left += dx;
		if (s_cutsceneNcDrag == HTRIGHT || s_cutsceneNcDrag == HTTOPRIGHT ||
			s_cutsceneNcDrag == HTBOTTOMRIGHT)
			rect.right += dx;
		if (s_cutsceneNcDrag == HTTOP || s_cutsceneNcDrag == HTTOPLEFT ||
			s_cutsceneNcDrag == HTTOPRIGHT)
			rect.top += dy;
		if (s_cutsceneNcDrag == HTBOTTOM || s_cutsceneNcDrag == HTBOTTOMLEFT ||
			s_cutsceneNcDrag == HTBOTTOMRIGHT)
			rect.bottom += dy;

		constexpr int minimumWidth = 320;
		constexpr int minimumHeight = 240;
		if (rect.right - rect.left < minimumWidth)
		{
			if (s_cutsceneNcDrag == HTLEFT || s_cutsceneNcDrag == HTTOPLEFT ||
				s_cutsceneNcDrag == HTBOTTOMLEFT)
				rect.left = rect.right - minimumWidth;
			else
				rect.right = rect.left + minimumWidth;
		}
		if (rect.bottom - rect.top < minimumHeight)
		{
			if (s_cutsceneNcDrag == HTTOP || s_cutsceneNcDrag == HTTOPLEFT ||
				s_cutsceneNcDrag == HTTOPRIGHT)
				rect.top = rect.bottom - minimumHeight;
			else
				rect.bottom = rect.top + minimumHeight;
		}
	}

	SetWindowPos(hwnd, nullptr, rect.left, rect.top,
		rect.right - rect.left, rect.bottom - rect.top,
		SWP_NOACTIVATE | SWP_NOZORDER);
}

void EndCutsceneNonClientDrag(HWND hwnd)
{
	if (s_cutsceneNcDrag == HTNOWHERE)
		return;
	s_cutsceneNcDrag = HTNOWHERE;
	if (GetCapture() == hwnd)
		ReleaseCapture();
}

void WindowFrameThreadMain()
{
	while (s_windowFrameThreadRunning.load(std::memory_order_acquire))
	{
		if (s_windowTracking.load(std::memory_order_acquire) && s_gameWindow != nullptr)
		{
			DWORD_PTR result = 0;
			SendMessageTimeoutW(s_gameWindow, kRunTrackedWindowFrame, 0, 0,
				SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &result);
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
}

LRESULT CALLBACK LiveResizeWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	// DefWindowProc enters a modal tracking loop for caption dragging, resizing,
	// caption buttons, and the system menu. A movie is driven by the main thread,
	// so that loop freezes its video while XAudio continues independently. During
	// an FMV, handle these interactions without entering the modal loop.
	if (FCutscenePlaying())
	{
		if (message == WM_NCLBUTTONDOWN)
		{
			const int hitTest = static_cast<int>(wParam);
			if (BeginCutsceneNonClientDrag(hwnd, hitTest))
				return 0;
			if (hitTest == HTMINBUTTON)
			{
				ShowWindow(hwnd, SW_MINIMIZE);
				return 0;
			}
			if (hitTest == HTMAXBUTTON)
			{
				ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
				return 0;
			}
			if (hitTest == HTCLOSE)
			{
				PostMessageW(hwnd, WM_CLOSE, 0, 0);
				return 0;
			}
			// Do not pass any remaining caption presses (for example the window
			// icon) to DefWindowProc while an FMV is active; they can also start a
			// modal system-menu loop.
			return 0;
		}
		else if (message == WM_NCLBUTTONDBLCLK && wParam == HTCAPTION)
		{
			ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
			return 0;
		}
		else if (message == WM_NCRBUTTONDOWN || message == WM_NCRBUTTONUP ||
			message == WM_NCMBUTTONDOWN || message == WM_NCMBUTTONUP ||
			message == WM_NCXBUTTONDOWN || message == WM_NCXBUTTONUP ||
			message == WM_CONTEXTMENU)
		{
			// The native system menu is modal too. Suppress it only while a movie
			// is active so right-clicking or holding the caption cannot stop video.
			return 0;
		}
		else if (message == WM_MOUSEMOVE && s_cutsceneNcDrag != HTNOWHERE)
		{
			UpdateCutsceneNonClientDrag(hwnd);
			return 0;
		}
		else if (message == WM_LBUTTONUP && s_cutsceneNcDrag != HTNOWHERE)
		{
			EndCutsceneNonClientDrag(hwnd);
			return 0;
		}
		else if (message == WM_CAPTURECHANGED && s_cutsceneNcDrag != HTNOWHERE)
		{
			s_cutsceneNcDrag = HTNOWHERE;
		}
		else if (message == WM_CANCELMODE && s_cutsceneNcDrag != HTNOWHERE)
		{
			EndCutsceneNonClientDrag(hwnd);
			return 0;
		}
	}
	else if (s_cutsceneNcDrag != HTNOWHERE)
	{
		EndCutsceneNonClientDrag(hwnd);
	}

	// Any mouse hold in the non-client area can enter a private Windows tracking
	// loop before GLFW receives another event. Start pumping immediately instead
	// of waiting for WM_ENTERSIZEMOVE or WM_ENTERMENULOOP. This covers caption
	// buttons, title-bar dragging, and holding right-click before the system menu
	// is shown, while still letting GLFW's original procedure own the behavior.
	if (message == WM_NCLBUTTONDOWN ||
		message == WM_NCRBUTTONDOWN ||
		message == WM_NCMBUTTONDOWN)
	{
		s_windowTracking.store(true, std::memory_order_release);
		const LRESULT result = CallWindowProcW(s_glfwWindowProc, hwnd, message, wParam, lParam);
		s_windowTracking.store(false, std::memory_order_release);
		return result;
	}

    switch (message)
    {
        case WM_ENTERSIZEMOVE:
		case WM_ENTERMENULOOP:
		s_windowTracking.store(true, std::memory_order_release);
		break;

        case kRunTrackedWindowFrame:
        if (s_windowTracking.load(std::memory_order_acquire))
        {
            RunGameFrame();
            return 0;
        }
        break;

        case WM_EXITSIZEMOVE:
		case WM_EXITMENULOOP:
		s_windowTracking.store(false, std::memory_order_release);
		break;

        case WM_DESTROY:
		s_windowTracking.store(false, std::memory_order_release);
        break;
    }

    return CallWindowProcW(s_glfwWindowProc, hwnd, message, wParam, lParam);
}

void InstallLiveResizeWindowProc()
{
    HWND hwnd = glfwGetWin32Window(g_gl.window);
    if (hwnd == nullptr)
        return;

	HINSTANCE instance = GetModuleHandleW(nullptr);
	HICON largeIcon = static_cast<HICON>(LoadImageW(instance,
		MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
		GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
	HICON smallIcon = static_cast<HICON>(LoadImageW(instance,
		MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
		GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
	if (largeIcon != nullptr)
		SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon));
	if (smallIcon != nullptr)
		SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));

    s_glfwWindowProc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(LiveResizeWindowProc));
	s_gameWindow = hwnd;
	s_windowFrameThreadRunning.store(true, std::memory_order_release);
	s_windowFrameThread = std::thread(WindowFrameThreadMain);
}

void ShutdownLiveResizeWindowProc()
{
	s_windowTracking.store(false, std::memory_order_release);
	s_windowFrameThreadRunning.store(false, std::memory_order_release);
	if (s_windowFrameThread.joinable())
		s_windowFrameThread.join();
}
#endif
}

int RunApplication(const std::vector<std::string>& arguments)
{
#ifdef CANE_IOS
    {
        // iOS has no console: keep a log in Files > ProjectCane > cane_log.txt.
        const std::filesystem::path docs = cane::ios::DocumentsDirectory();
        // Keep the last 3 runs: cane_log.txt (this run), cane_log_prev1.txt, cane_log_prev2.txt.
        std::error_code logError;
        std::filesystem::remove(docs / "cane_log_prev2.txt", logError);
        std::filesystem::rename(docs / "cane_log_prev1.txt", docs / "cane_log_prev2.txt", logError);
        std::filesystem::rename(docs / "cane_log.txt", docs / "cane_log_prev1.txt", logError);
        const std::string logPath = (docs / "cane_log.txt").string();
        std::freopen(logPath.c_str(), "w", stdout);
        std::freopen(logPath.c_str(), "a", stderr);
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
        for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE, SIGTRAP})
            std::signal(sig, [](int received)
            {
                const char text[] = "\n[CRASH] fatal signal received (see number below)\n";
                (void)!write(2, text, sizeof(text) - 1);
                char number[16];
                int n = 0;
                int value = received;
                char reversed[8];
                do { reversed[n++] = static_cast<char>('0' + value % 10); value /= 10; } while (value > 0 && n < 8);
                for (int i = 0; i < n; ++i)
                    number[i] = reversed[n - 1 - i];
                number[n++] = '\n';
                (void)!write(2, number, static_cast<size_t>(n));
                std::signal(received, SIG_DFL);
                std::raise(received);
            });
        std::set_terminate([]()
        {
            std::fprintf(stderr, "\n[CRASH] std::terminate called\n");
            try
            {
                if (auto current = std::current_exception())
                    std::rethrow_exception(current);
            }
            catch (const std::exception& ex)
            {
                std::fprintf(stderr, "[CRASH] uncaught exception: %s\n", ex.what());
            }
            catch (...)
            {
                std::fprintf(stderr, "[CRASH] uncaught non-standard exception\n");
            }
            std::abort();
        });
        std::printf("ProjectCane iOS start (v%s, %s)\n", CANE_APP_VERSION, CANE_GIT_SHA);
    }
#endif
    InstallRuntimeErrorHandlers();
    try
    {
		cane::ConfigureRuntime(arguments);
        RefreshContentPackage(cane::DataDirectory());
        Startup();
		#ifdef _WIN32
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
		#endif
		FramePacer framePacer;
		s_framePacer = &framePacer;
#ifdef _WIN32
		InstallLiveResizeWindowProc();
#endif

		while (!glfwWindowShouldClose(g_gl.window) && fQuitGame != true)
		{
			RunGameFrame();
			glfwPollEvents();

		}
		s_framePacer = nullptr;

#ifdef _WIN32
		ShutdownLiveResizeWindowProc();
#endif

		if (g_psw != nullptr)
			DeleteWorld(g_psw);

		ShutdownSound();
		ShutdownControllerInput();
		FreeTvGL();
		g_gl.TerminateGL();
		return EXIT_SUCCESS;
	}
	catch (const std::exception& exception)
	{
		ReportFatalRuntimeError(exception.what());
#ifdef CANE_IOS
		cane::ios::RunRendererNotReadyScreen(g_gl.window, exception.what());
#endif
		return EXIT_FAILURE;
	}
	catch (...)
	{
		ReportFatalRuntimeError("Unknown C++ exception");
#ifdef CANE_IOS
		cane::ios::RunRendererNotReadyScreen(g_gl.window, "Unknown C++ exception");
#endif
		return EXIT_FAILURE;
	}
}

#if defined(_WIN32) && defined(NDEBUG)
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	return RunApplication(cane::Arguments(0, nullptr));
}
#else
int main(int argc, char* argv[])
{
	return RunApplication(cane::Arguments(argc, argv));
}
#endif

void Startup()
{
	// Debug mode is intentionally sampled once. Editing the INI while running
	// takes effect only after restarting the program.
	LoadDebugModeSetting();
    g_gl.InitGL();
    StartupControllerInput();
    glfwSwapInterval(g_fVsync ? 1 : 0);

    std::cout << "Sly Cooper 2002 Sony Computer Entertainment America & Sucker Punch Productions\n";
    SetPhase(PHASE_Startup);

    StartupClock();
    StartupBrx();
    StartupScreen();
    StartupUi();
    StartupFrame();
    StartupTarget();
    StartupJmt();
    StartupPipe();
    StartupHide();
    StartupSaveData(&g_saveData);
    StartupGame();
    StartupSound();
    StartupCodes();
}

bool fQuitGame;
