// iOS-only helpers: app folders that show up in the Files app, and a bridge to
// the system document picker. The implementation is Objective-C++
// (ios_support.mm); this header is plain C++ so game code can include it.
#pragma once

#include <filesystem>
#include <string>

namespace cane::ios
{
// <App>/Documents. Anything here is visible in Files > On My iPhone > ProjectCane
// because Info.plist sets UIFileSharingEnabled.
std::filesystem::path DocumentsDirectory();

// Documents/GameData: where the extracted game (extraction_manifest.json,
// Worlds, Cutscenes) lives. Created on first use.
std::filesystem::path GameDataDirectory();

// Documents/Discs: disc images waiting to be imported. Created on first use.
std::filesystem::path DiscsDirectory();

// Keeps a (potentially multi-GB) folder out of iCloud and device backups.
void ExcludeFromBackup(const std::filesystem::path& path);

enum class PickKind
{
    DiscImage,       // a single file; moved into Discs/
    ExtractedFolder  // a folder holding extraction_manifest.json; copied into GameData/
};

struct PickState
{
    bool active = false;     // a picker or copy is in progress
    bool done = false;       // finished (successfully, cancelled or with an error)
    bool cancelled = false;
    double progress = -1.0;  // 0..1 while copying, negative when unknown
    std::string status;      // short message for the user
    std::string error;       // non-empty when the import failed
    std::filesystem::path result;
};

// Opens the system Files picker. Returns false if one is already running or
// the platform has no way to present it. The outcome arrives through PollPick.
bool BeginPick(PickKind kind);

// Thread-safe snapshot of the current pick. Call AckPick once `done` has been
// handled to reset it.
PickState PollPick();
void AckPick();

// Writes every UIWindow (class, hidden, alpha, level, frame, root controller) to
// stdout, then hides any window that is not SDL's own (e.g. a launch-screen
// window that is still covering the game). Diagnostic for a blank screen.
void DumpAndFixWindows(const char* tag);

// Keeps the screen from auto-locking (long extractions).
void SetIdleTimerDisabled(bool disabled);
}
