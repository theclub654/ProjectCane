// On-screen PS2-style controller for iOS, drawn in a Sly Cooper look (night navy
// with gold trim, raccoon-mask stick caps). It is exposed to the game as a virtual
// gamepad, so no game code needs to know about touch.
#pragma once

#include <vector>

struct GLFWgamepadstate;

namespace cane::ios
{
struct TouchPoint
{
    long long id = 0;
    float x = 0.0f; // pixels, top-left origin
    float y = 0.0f;
};

// Pure logic (no SDL / ImGui), used by the tests: updates the pad from the current
// fingers on a screen of the given size.
void TouchControlsUpdate(const std::vector<TouchPoint>& fingers, float width, float height);

// Fills `state` from the touch pad. Returns false when the overlay is hidden/off or a
// physical controller is in use, so the caller can fall back to other input.
bool PollTouchGamepad(GLFWgamepadstate* state);

// Tells the overlay that a real controller is driving the game (overlay hides).
void SetPhysicalControllerActive(bool active);

// Draws the overlay with ImGui's foreground draw list. Call once per frame, after
// ImGui::NewFrame and before ImGui::Render.
void DrawTouchControls();
}
