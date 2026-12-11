// First-run screen for iOS: gets the game's data onto the device.
#pragma once

#include <functional>
#include <string>

struct GLFWwindow;

namespace cane::ios
{
// Disc extraction runs on the device (platform/extractor, a C++ port of the File
// Extractor). Only NTSC-U (SCUS-971.98) discs are supported so far.
constexpr bool kDiscExtractionAvailable = true;

// Shows the import screen until `detectGameData` reports usable data (returns a
// non-empty description) or the window is closed. Runs its own frame loop, so it
// must be called after the window, GL context and ImGui are initialized.
// Returns true when data is ready, false if the user closed the app.
bool RunDiscImportScreen(GLFWwindow* window, const std::function<std::string()>& detectGameData);

// Shown once game data exists but the renderer cannot run on OpenGL ES yet.
// Offers to delete the extracted data (to import again). Runs until the window
// is closed.
// Status screen shown when the game cannot start. `errorDetail` (optional) is shown to the user.
void RunRendererNotReadyScreen(GLFWwindow* window, const char* errorDetail = nullptr);
}
