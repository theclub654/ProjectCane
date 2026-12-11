// First-run import screen (ImGui). See import_screen.h.
//
// What works today: choose an already-extracted game folder (or drop it into
// Files > ProjectCane > GameData), and choose/drop a disc image into Discs.
// What does not: extracting a disc image on the phone. That button is shown but
// disabled, with an explanation, so nobody waits on something that cannot run.

#include "ios/import_screen.h"
#include "ios/ios_support.h"
#include "sly1_extractor.h"

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_glfw.h"
#include "imgui/imgui_impl_opengl3.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace cane::ios
{
namespace
{
struct DiscEntry
{
    fs::path path;
    std::uintmax_t size = 0;
};

bool HasDiscExtension(const fs::path& path)
{
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".iso" || extension == ".bin" || extension == ".img";
}

void ScanForDiscs(const fs::path& directory, std::vector<DiscEntry>& out)
{
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
        std::error_code fileError;
        if (!it->is_regular_file(fileError) || !HasDiscExtension(it->path()))
            continue;
        DiscEntry entry;
        entry.path = it->path();
        entry.size = it->file_size(fileError);
        out.push_back(std::move(entry));
    }
}

std::vector<DiscEntry> FindDiscs()
{
    std::vector<DiscEntry> discs;
    ScanForDiscs(DocumentsDirectory(), discs);
    ScanForDiscs(DiscsDirectory(), discs);
    std::sort(discs.begin(), discs.end(),
        [](const DiscEntry& a, const DiscEntry& b) { return a.path < b.path; });
    return discs;
}

// Runs ExtractDisc on a worker thread and exposes its progress to the UI loop.
class ExtractionTask
{
public:
    ~ExtractionTask() { CancelAndJoin(); }

    bool Running() const { return running_.load(); }

    void Start(const fs::path& iso, const fs::path& output)
    {
        CancelAndJoin();
        cancel_ = false;
        fraction_ = 0.0;
        finished_ = false;
        success_ = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            item_ = "Starting...";
            error_.clear();
        }
        running_ = true;
        SetIdleTimerDisabled(true);
        worker_ = std::thread([this, iso, output]() {
            std::string error;
            const bool ok = cane::extractor::ExtractDisc(iso, output,
                [this](const std::string& item, double fraction) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    item_ = item;
                    fraction_ = fraction;
                },
                &cancel_, error);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                error_ = error;
            }
            success_ = ok;
            running_ = false;
            finished_ = true;
            SetIdleTimerDisabled(false);
        });
    }

    void Cancel() { cancel_ = true; }

    void CancelAndJoin()
    {
        cancel_ = true;
        if (worker_.joinable())
            worker_.join();
        cancel_ = false;
    }

    // True once per finished run; fills ok/error.
    bool TakeResult(bool& ok, std::string& error)
    {
        if (!finished_.exchange(false))
            return false;
        if (worker_.joinable())
            worker_.join();
        std::lock_guard<std::mutex> lock(mutex_);
        ok = success_;
        error = error_;
        return true;
    }

    void Snapshot(std::string& item, double& fraction)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        item = item_;
        fraction = fraction_;
    }

private:
    std::thread worker_;
    std::mutex mutex_;
    std::string item_, error_;
    double fraction_ = 0.0;
    std::atomic<bool> running_{false}, cancel_{false}, finished_{false}, success_{false};
};

std::string FormatSize(std::uintmax_t bytes)
{
    char text[32];
    if (bytes >= (1ull << 30))
        std::snprintf(text, sizeof(text), "%.2f GB", static_cast<double>(bytes) / (1ull << 30));
    else
        std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1ull << 20));
    return text;
}
}

bool RunDiscImportScreen(GLFWwindow* window, const std::function<std::string()>& detectGameData)
{
    std::printf("[import] enter, window=%p\n", static_cast<void*>(window));
    if (window == nullptr)
        return false;
    if (!detectGameData().empty())
    {
        std::printf("[import] game data already present, skipping\n");
        return true;
    }
    unsigned long frameCount = 0;
    ExtractionTask extraction;

    // The game uses the same ImGui context afterwards, so restore what we change.
    ImGuiIO& io = ImGui::GetIO();
    const char* savedIni = io.IniFilename;
    const float savedScale = io.FontGlobalScale;
    io.IniFilename = nullptr;
    io.FontGlobalScale = 1.15f;

    using Clock = std::chrono::steady_clock;
    std::vector<DiscEntry> discs = FindDiscs();
    Clock::time_point lastScan = Clock::now();
    std::string message;
    bool messageIsError = false;
    int selectedDisc = -1;
    bool ready = false;

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        const PickState pick = PollPick();
        if (pick.done)
        {
            if (!pick.error.empty())
            {
                message = pick.error;
                messageIsError = true;
            }
            else if (!pick.cancelled)
            {
                message = pick.status;
                messageIsError = false;
            }
            AckPick();
            discs = FindDiscs();
            lastScan = Clock::now();
        }

        if (!pick.active && Clock::now() - lastScan > std::chrono::seconds(1))
        {
            discs = FindDiscs();
            lastScan = Clock::now();
            if (!detectGameData().empty())
            {
                ready = true;
                break;
            }
        }
        if (pick.done && !detectGameData().empty())
        {
            ready = true;
            break;
        }
        {
            bool extractionOk = false;
            std::string extractionError;
            if (extraction.TakeResult(extractionOk, extractionError))
            {
                if (extractionOk)
                {
                    message = "Extraction finished.";
                    messageIsError = false;
                    if (!detectGameData().empty())
                    {
                        ready = true;
                        break;
                    }
                }
                else
                {
                    message = extractionError;
                    messageIsError = true;
                }
            }
        }
        if (selectedDisc >= static_cast<int>(discs.size()))
            selectedDisc = -1;

        int framebufferWidth = 0;
        int framebufferHeight = 0;
        glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
        // The game's startup code leaves its own offscreen framebuffer bound; draw
        // into the one SDL actually shows.
        while (glGetError() != GL_NO_ERROR) {}
        glBindFramebuffer(GL_FRAMEBUFFER, caneGetDefaultFramebuffer(window));
        const GLenum eBind = glGetError();
        if (frameCount < 2)
        {
            GLint type = -1, name = -1, rbBound = -1;
            glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &type);
            glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &rbBound);
            std::printf("[import] fbo %u color attachment type=0x%X name=%d; SDL colorbuffer=%u; bound renderbuffer=%d\n",
                caneGetDefaultFramebuffer(window), type, name, caneGetDefaultColorbuffer(window), rbBound);
            const unsigned int sdlColor = caneGetDefaultColorbuffer(window);
            if (sdlColor != 0 && (type != GL_RENDERBUFFER || static_cast<unsigned int>(name) != sdlColor))
            {
                std::printf("[import] color attachment was changed by startup code; restoring SDL's renderbuffer\n");
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sdlColor);
            }
        }
        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, framebufferWidth, framebufferHeight);
        const bool probe = frameCount < 240; // first ~seconds: solid magenta, no UI
        if (probe)
            glClearColor(1.0f, 0.0f, 1.0f, 1.0f);
        else
            glClearColor(0.10f, 0.16f, 0.30f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        const GLenum eClear = glGetError();
        if (frameCount < 3 || frameCount % 300 == 0)
        {
            GLint boundFbo = -1;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &boundFbo);
            unsigned char px[4] = {0, 0, 0, 0};
            glReadPixels(framebufferWidth / 2, framebufferHeight / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            std::printf("[import] frame %lu fb=%dx%d fbo=%d status=0x%X bindErr=0x%X clearErr=0x%X "
                "readErr=0x%X px=%d,%d,%d,%d\n",
                frameCount, framebufferWidth, framebufferHeight, boundFbo,
                glCheckFramebufferStatus(GL_FRAMEBUFFER), eBind, eClear, glGetError(),
                px[0], px[1], px[2], px[3]);
        }
        if (probe)
        {
            ++frameCount;
            if (frameCount == 2 || frameCount == 120)
                DumpAndFixWindows(frameCount == 2 ? "probe frame 2" : "probe frame 120");
            glfwSwapBuffers(window);
            continue;
        }
        ++frameCount;
        if (frameCount == 2 || frameCount == 120 || frameCount == 600)
            DumpAndFixWindows(frameCount == 2 ? "frame 2" : frameCount == 120 ? "frame 120" : "frame 600");

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(48.0f, 16.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 6.0f));
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("##import", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);

        ImGui::TextColored(ImVec4(0.96f, 0.80f, 0.25f, 1.0f), "ProjectCane");
        ImGui::TextWrapped("Sly Cooper and the Thievius Raccoonus needs your own copy of the game's data.");
        ImGui::Separator();

        const float buttonWidth = ImGui::GetContentRegionAvail().x;
        const ImVec2 bigButton(buttonWidth, 42.0f);

        ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), "1. Import extracted game data");
        ImGui::TextWrapped(
            "Run the File Extractor on a computer, then pick the folder it created (it contains "
            "extraction_manifest.json, Worlds and Cutscenes). You can also copy that folder into "
            "Files > On My iPhone > ProjectCane > GameData.");
        ImGui::BeginDisabled(pick.active || extraction.Running());
        if (ImGui::Button("Choose extracted folder...", bigButton))
        {
            message.clear();
            BeginPick(PickKind::ExtractedFolder);
        }
        ImGui::EndDisabled();

        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), "2. Disc image");
        ImGui::TextWrapped(
            "Pick your game disc image (.iso) or drop it into Files > ProjectCane > Discs.");
        ImGui::BeginDisabled(pick.active || extraction.Running());
        if (ImGui::Button("Choose disc image from Files...", bigButton))
        {
            message.clear();
            BeginPick(PickKind::DiscImage);
        }
        ImGui::EndDisabled();

        if (discs.empty())
        {
            ImGui::TextDisabled("No disc images found yet.");
        }
        else
        {
            for (int i = 0; i < static_cast<int>(discs.size()); ++i)
            {
                const std::string label = discs[i].path.filename().string() + "   (" +
                    FormatSize(discs[i].size) + ")";
                if (ImGui::Selectable(label.c_str(), selectedDisc == i, 0, ImVec2(0.0f, 36.0f)))
                    selectedDisc = i;
            }
        }

        ImGui::BeginDisabled(!kDiscExtractionAvailable || selectedDisc < 0 || pick.active ||
            extraction.Running());
        if (ImGui::Button("Extract selected disc on this device", bigButton))
        {
            message.clear();
            const cane::extractor::IsoInfo info = cane::extractor::DetectIso(discs[selectedDisc].path);
            if (!info.valid)
            {
                message = info.message;
                messageIsError = true;
            }
            else if (info.region != cane::extractor::Region::NtscU)
            {
                message = info.message + " Only NTSC-U discs can be extracted on the device so far.";
                messageIsError = true;
            }
            else
            {
                extraction.Start(discs[selectedDisc].path, GameDataDirectory());
            }
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled(
            "Works for the NTSC-U disc (SCUS-971.98). Needs roughly 2 GB free and a few minutes; keep the app open.");

        ImGui::Spacing();
        if (extraction.Running())
        {
            std::string item;
            double fraction = 0.0;
            extraction.Snapshot(item, fraction);
            ImGui::TextWrapped("Extracting: %s", item.c_str());
            ImGui::ProgressBar(static_cast<float>(fraction), ImVec2(buttonWidth, 18.0f));
            if (ImGui::Button("Cancel extraction", ImVec2(buttonWidth, 44.0f)))
                extraction.Cancel();
        }
        else if (pick.active)
        {
            ImGui::TextWrapped("%s", pick.status.c_str());
            ImGui::ProgressBar(pick.progress >= 0.0 ? static_cast<float>(pick.progress) : -1.0f *
                static_cast<float>(ImGui::GetTime()), ImVec2(buttonWidth, 18.0f));
        }
        else if (!message.empty())
        {
            ImGui::TextColored(messageIsError ? ImVec4(1.0f, 0.45f, 0.40f, 1.0f)
                                              : ImVec4(0.50f, 0.90f, 0.55f, 1.0f),
                "%s", message.c_str());
        }

        // Touch scrolling: ImGui only scrolls with a wheel, so drag the content.
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 8.0f))
            ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);

        ImGui::End();
        ImGui::PopStyleVar(2);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }

    std::printf("[import] leaving, ready=%d after %lu frames\n", ready ? 1 : 0, frameCount);
    io.IniFilename = savedIni;
    io.FontGlobalScale = savedScale;
    return ready;
}

void RunRendererNotReadyScreen(GLFWwindow* window, const char* errorDetail)
{
    if (window == nullptr)
        return;
    std::printf("[ready] showing renderer-not-ready screen\n");
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.FontGlobalScale = 1.15f;
    bool confirmDelete = false;
    std::string message;

    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();
        int w = 0, h = 0;
        glfwGetFramebufferSize(window, &w, &h);
        glBindFramebuffer(GL_FRAMEBUFFER, caneGetDefaultFramebuffer(window));
        glDisable(GL_SCISSOR_TEST);
        glViewport(0, 0, w, h);
        glClearColor(0.04f, 0.06f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(48.0f, 16.0f));
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("##ready", nullptr,
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextColored(ImVec4(0.96f, 0.80f, 0.25f, 1.0f), "ProjectCane");
        ImGui::TextColored(ImVec4(0.50f, 0.90f, 0.55f, 1.0f), "Game data is installed.");
        ImGui::Separator();
        if (errorDetail != nullptr)
        {
            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "The game stopped with an error:");
            ImGui::TextWrapped("%s", errorDetail);
            ImGui::Spacing();
            ImGui::TextWrapped("Please send Files > ProjectCane > cane_log.txt so this can be fixed.");
        }
        else
            ImGui::TextWrapped("The game could not be started.");
        ImGui::Spacing();
        ImGui::TextWrapped("Your extracted data stays on the device (Files > ProjectCane > GameData). "
            "Logs: Files > ProjectCane > cane_log.txt (the last 3 runs are kept).");
        ImGui::Spacing();
        const float buttonWidth = ImGui::GetContentRegionAvail().x;
        if (!confirmDelete)
        {
            if (ImGui::Button("Delete extracted game data...", ImVec2(buttonWidth, 42.0f)))
                confirmDelete = true;
        }
        else
        {
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.4f, 1.0f),
                "This deletes GameData so you can extract again. Disc images are kept.");
            if (ImGui::Button("Yes, delete it", ImVec2(buttonWidth * 0.5f - 4.0f, 42.0f)))
            {
                std::error_code error;
                for (fs::directory_iterator it(GameDataDirectory(), error), end; !error && it != end; it.increment(error))
                {
                    std::error_code removeError;
                    fs::remove_all(it->path(), removeError);
                }
                message = "Game data deleted. Close and reopen the app to import again.";
                confirmDelete = false;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(buttonWidth * 0.5f - 4.0f, 42.0f)))
                confirmDelete = false;
        }
        if (!message.empty())
            ImGui::TextColored(ImVec4(0.50f, 0.90f, 0.55f, 1.0f), "%s", message.c_str());
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 8.0f))
            ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
        ImGui::End();
        ImGui::PopStyleVar();
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
}
}
