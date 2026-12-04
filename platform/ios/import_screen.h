// First-run screen for iOS: gets the game's data onto the device.
#pragma once

#include <functional>
#include <string>

struct GLFWwindow;

namespace cane::ios
{
// True once disc extraction can run on the device. It cannot yet: the File
// Extractor is a .NET tool (ISO reading, level rebuilding, audio decoding) that
// has not been ported. Until then the supported route is to extract on a PC and
// import the resulting folder.
constexpr bool kDiscExtractionAvailable = false;

// Shows the import screen until `detectGameData` reports usable data (returns a
// non-empty description) or the window is closed. Runs its own frame loop, so it
// must be called after the window, GL context and ImGui are initialized.
// Returns true when data is ready, false if the user closed the app.
bool RunDiscImportScreen(GLFWwindow* window, const std::function<std::string()>& detectGameData);
}
