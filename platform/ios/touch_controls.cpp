#include "ios/touch_controls.h"

#include <GLFW/glfw3.h>
#include "imgui/imgui.h"
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cane::ios
{
namespace
{
enum Button
{
    kCross, kCircle, kSquare, kTriangle,
    kUp, kDown, kLeft, kRight,
    kL1, kL2, kR1, kR2,
    kSelect, kStart,
    kButtonCount
};

struct Pad
{
    bool down[kButtonCount] = {};
    float leftX = 0, leftY = 0, rightX = 0, rightY = 0; // GLFW convention: down is +Y
    // Finger ids that own each stick (-1 = none) plus the stick positions in pixels.
    long long leftFinger = -1, rightFinger = -1;
    bool visible = true;
    bool toggleHeld = false;
    float width = 0, height = 0;
    bool physicalController = false;
    bool anyTouchSeen = false;
};
Pad g_pad;

struct Circle { float x, y, r; };
struct Rect { float x, y, w, h; };

// All sizes are in units of the screen height so the pad scales with the display.
struct Layout
{
    float u = 1;      // screen height in px
    float right = 1;  // screen width in units of u
    Circle leftStick, rightStick;
    Circle dpad;      // r = arm length
    Circle face;      // centre of the diamond; r = offset of each button
    float faceR = 0;  // button radius
    Rect l1, l2, r1, r2, select, start;
    Circle toggle;
};

Layout MakeLayout(float width, float height)
{
    Layout l;
    l.u = height;
    l.right = width / height;
    const float R = l.right;
    l.leftStick = { 0.33f, 0.72f, 0.155f };
    l.rightStick = { R - 0.33f, 0.72f, 0.155f };
    l.dpad = { 0.20f, 0.36f, 0.115f };
    l.face = { R - 0.20f, 0.36f, 0.105f };
    l.faceR = 0.072f;
    const float pw = 0.20f, ph = 0.085f, py = 0.045f;
    l.l2 = { 0.09f, py, pw, ph };
    l.l1 = { 0.31f, py, pw, ph };
    l.r1 = { R - 0.31f - pw, py, pw, ph };
    l.r2 = { R - 0.09f - pw, py, pw, ph };
    l.select = { R * 0.5f - 0.20f, 0.90f, 0.15f, 0.065f };
    l.start = { R * 0.5f + 0.05f, 0.90f, 0.15f, 0.065f };
    l.toggle = { R * 0.5f, 0.07f, 0.035f };
    return l;
}

bool InCircle(float px, float py, float cx, float cy, float r) { return (px - cx) * (px - cx) + (py - cy) * (py - cy) <= r * r; }
// `r` is in layout units; `u` converts to pixels.
bool InRect(float px, float py, const Rect& r, float u, float pad) { return px >= r.x * u - pad && px <= (r.x + r.w) * u + pad && py >= r.y * u - pad && py <= (r.y + r.h) * u + pad; }

float Clamp1(float v) { return std::max(-1.0f, std::min(1.0f, v)); }
} // namespace

void TouchControlsUpdate(const std::vector<TouchPoint>& fingers, float width, float height)
{
    Pad& p = g_pad;
    p.width = width;
    p.height = height;
    std::memset(p.down, 0, sizeof(p.down));
    if (width <= 0 || height <= 0)
        return;
    const Layout L = MakeLayout(width, height);
    const float u = L.u;
    const float pad = 0.02f * u; // forgiving hit areas

    // Release stick ownership of fingers that lifted.
    auto alive = [&](long long id) { for (const TouchPoint& f : fingers) if (f.id == id) return true; return false; };
    if (p.leftFinger >= 0 && !alive(p.leftFinger)) { p.leftFinger = -1; p.leftX = p.leftY = 0; }
    if (p.rightFinger >= 0 && !alive(p.rightFinger)) { p.rightFinger = -1; p.rightX = p.rightY = 0; }

    bool toggleNow = false;
    for (const TouchPoint& f : fingers)
    {
        p.anyTouchSeen = true;
        const float fx = f.x, fy = f.y;
        if (InCircle(fx, fy, L.toggle.x * u, L.toggle.y * u, L.toggle.r * u * 1.6f))
        {
            toggleNow = true;
            continue;
        }
        if (!p.visible)
            continue;

        // Sticks: a finger that starts in the zone owns the stick until it lifts.
        auto stick = [&](const Circle& c, long long& owner, float& ax, float& ay)
        {
            const float cx = c.x * u, cy = c.y * u, r = c.r * u;
            if (owner == f.id || (owner < 0 && InCircle(fx, fy, cx, cy, r * 1.45f)))
            {
                owner = f.id;
                ax = Clamp1((fx - cx) / r);
                ay = Clamp1((fy - cy) / r);
                const float len = std::sqrt(ax * ax + ay * ay);
                if (len > 1.0f) { ax /= len; ay /= len; }
                return true;
            }
            return false;
        };
        if (stick(L.leftStick, p.leftFinger, p.leftX, p.leftY)) continue;
        if (stick(L.rightStick, p.rightFinger, p.rightX, p.rightY)) continue;

        // D-pad: direction from the offset to its centre (8-way).
        {
            const float cx = L.dpad.x * u, cy = L.dpad.y * u, arm = L.dpad.r * u;
            if (InCircle(fx, fy, cx, cy, arm * 1.7f))
            {
                const float dx = fx - cx, dy = fy - cy;
                const float dead = arm * 0.28f;
                if (dy < -dead && std::abs(dy) > std::abs(dx) * 0.45f) p.down[kUp] = true;
                if (dy > dead && std::abs(dy) > std::abs(dx) * 0.45f) p.down[kDown] = true;
                if (dx < -dead && std::abs(dx) > std::abs(dy) * 0.45f) p.down[kLeft] = true;
                if (dx > dead && std::abs(dx) > std::abs(dy) * 0.45f) p.down[kRight] = true;
                continue;
            }
        }
        // Face buttons (PS2 diamond: triangle top, cross bottom, square left, circle right).
        {
            const float cx = L.face.x * u, cy = L.face.y * u, off = L.face.r * u, br = L.faceR * u * 1.2f;
            if (InCircle(fx, fy, cx, cy - off, br)) p.down[kTriangle] = true;
            if (InCircle(fx, fy, cx, cy + off, br)) p.down[kCross] = true;
            if (InCircle(fx, fy, cx - off, cy, br)) p.down[kSquare] = true;
            if (InCircle(fx, fy, cx + off, cy, br)) p.down[kCircle] = true;
        }
        if (InRect(fx, fy, L.l1, u, pad)) p.down[kL1] = true;
        if (InRect(fx, fy, L.l2, u, pad)) p.down[kL2] = true;
        if (InRect(fx, fy, L.r1, u, pad)) p.down[kR1] = true;
        if (InRect(fx, fy, L.r2, u, pad)) p.down[kR2] = true;
        if (InRect(fx, fy, L.select, u, pad)) p.down[kSelect] = true;
        if (InRect(fx, fy, L.start, u, pad)) p.down[kStart] = true;
    }

    if (toggleNow && !p.toggleHeld)
    {
        p.visible = !p.visible;
        if (!p.visible)
        {
            p.leftFinger = p.rightFinger = -1;
            p.leftX = p.leftY = p.rightX = p.rightY = 0;
        }
    }
    p.toggleHeld = toggleNow;
    if (!p.visible)
        std::memset(p.down, 0, sizeof(p.down));
}

void SetPhysicalControllerActive(bool active) { g_pad.physicalController = active; }

static void CollectFingers(std::vector<TouchPoint>& out, float width, float height)
{
    out.clear();
    const int devices = SDL_GetNumTouchDevices();
    for (int d = 0; d < devices; ++d)
    {
        const SDL_TouchID device = SDL_GetTouchDevice(d);
        const int count = SDL_GetNumTouchFingers(device);
        for (int i = 0; i < count; ++i)
        {
            const SDL_Finger* finger = SDL_GetTouchFinger(device, i);
            if (finger == nullptr)
                continue;
            out.push_back({ static_cast<long long>(finger->id), finger->x * width, finger->y * height });
        }
    }
}

bool PollTouchGamepad(GLFWgamepadstate* state)
{
    if (state == nullptr || g_pad.physicalController)
        return false;
    const ImVec2 size = ImGui::GetCurrentContext() != nullptr ? ImGui::GetIO().DisplaySize : ImVec2(0, 0);
    static std::vector<TouchPoint> fingers;
    CollectFingers(fingers, size.x, size.y);
    TouchControlsUpdate(fingers, size.x, size.y);
    if (!g_pad.visible)
        return false;

    const Pad& p = g_pad;
    std::memset(state->buttons, 0, sizeof(state->buttons));
    for (float& axis : state->axes) axis = 0.0f;
    state->axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] = p.down[kL2] ? 1.0f : -1.0f;
    state->axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] = p.down[kR2] ? 1.0f : -1.0f;
    state->axes[GLFW_GAMEPAD_AXIS_LEFT_X] = p.leftX;
    state->axes[GLFW_GAMEPAD_AXIS_LEFT_Y] = p.leftY;
    state->axes[GLFW_GAMEPAD_AXIS_RIGHT_X] = p.rightX;
    state->axes[GLFW_GAMEPAD_AXIS_RIGHT_Y] = p.rightY;
    auto set = [&](int glfwButton, bool on) { state->buttons[glfwButton] = on ? GLFW_PRESS : GLFW_RELEASE; };
    set(GLFW_GAMEPAD_BUTTON_A, p.down[kCross]);
    set(GLFW_GAMEPAD_BUTTON_B, p.down[kCircle]);
    set(GLFW_GAMEPAD_BUTTON_X, p.down[kSquare]);
    set(GLFW_GAMEPAD_BUTTON_Y, p.down[kTriangle]);
    set(GLFW_GAMEPAD_BUTTON_DPAD_UP, p.down[kUp]);
    set(GLFW_GAMEPAD_BUTTON_DPAD_DOWN, p.down[kDown]);
    set(GLFW_GAMEPAD_BUTTON_DPAD_LEFT, p.down[kLeft]);
    set(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, p.down[kRight]);
    set(GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, p.down[kL1]);
    set(GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, p.down[kR1]);
    set(GLFW_GAMEPAD_BUTTON_BACK, p.down[kSelect]);
    set(GLFW_GAMEPAD_BUTTON_START, p.down[kStart]);
    return true;
}

// ----------------------------------------------------------------- drawing
namespace
{
const ImU32 kNavy = IM_COL32(20, 24, 52, 255);
const ImU32 kNavyLight = IM_COL32(38, 46, 92, 255);
const ImU32 kGold = IM_COL32(236, 188, 66, 255);
const ImU32 kGoldDim = IM_COL32(170, 132, 48, 255);
const ImU32 kInk = IM_COL32(14, 14, 22, 255);

ImU32 Fade(ImU32 c, float a)
{
    const int alpha = static_cast<int>(((c >> IM_COL32_A_SHIFT) & 0xFF) * a);
    return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT);
}

void DrawRound(ImDrawList* dl, ImVec2 c, float r, bool pressed, float a)
{
    dl->AddCircleFilled(c, r, Fade(pressed ? kGold : kNavy, a), 40);
    dl->AddCircle(c, r, Fade(pressed ? kNavyLight : kGold, a), 40, std::max(2.0f, r * 0.09f));
    dl->AddCircle(c, r * 0.82f, Fade(pressed ? kGoldDim : kNavyLight, a * 0.8f), 40, 1.5f);
}

void DrawGlyph(ImDrawList* dl, ImVec2 c, float r, int which, bool pressed, float a)
{
    const float s = r * 0.42f, t = std::max(2.5f, r * 0.13f);
    ImU32 col;
    switch (which)
    {
    case kCross:    col = IM_COL32(124, 178, 238, 255); break;
    case kCircle:   col = IM_COL32(255, 104, 104, 255); break;
    case kSquare:   col = IM_COL32(236, 134, 206, 255); break;
    default:        col = IM_COL32(70, 204, 160, 255); break;
    }
    if (pressed) col = kInk;
    col = Fade(col, std::min(1.0f, a * 1.3f));
    if (which == kCross)
    {
        dl->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), col, t);
        dl->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + s, c.y - s), col, t);
    }
    else if (which == kCircle)
        dl->AddCircle(c, s * 1.05f, col, 28, t);
    else if (which == kSquare)
        dl->AddRect(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), col, 0.0f, 0, t);
    else
        dl->AddTriangle(ImVec2(c.x, c.y - s * 1.1f), ImVec2(c.x + s * 1.1f, c.y + s * 0.8f),
            ImVec2(c.x - s * 1.1f, c.y + s * 0.8f), col, t);
}

void DrawPill(ImDrawList* dl, const Rect& r, const char* label, bool pressed, float a)
{
    const ImVec2 p0(r.x, r.y), p1(r.x + r.w, r.y + r.h);
    const float rounding = r.h * 0.5f;
    dl->AddRectFilled(p0, p1, Fade(pressed ? kGold : kNavy, a), rounding, ImDrawFlags_RoundCornersAll);
    dl->AddRect(p0, p1, Fade(pressed ? kNavyLight : kGold, a), rounding, ImDrawFlags_RoundCornersAll, std::max(2.5f, r.h * 0.07f));
    ImFont* font = ImGui::GetFont();
    const float fs = r.h * 0.5f;
    const ImVec2 ts = font->CalcTextSizeA(fs, 1e9f, 0.0f, label);
    dl->AddText(font, fs, ImVec2(r.x + (r.w - ts.x) * 0.5f, r.y + (r.h - ts.y) * 0.5f),
        Fade(pressed ? kInk : kGold, std::min(1.0f, a * 1.3f)), label);
}

// A stick: gold-ringed base with cane-hook notches, and a knob wearing the bandit mask.
void DrawStick(ImDrawList* dl, const Circle& c, float u, float ax, float ay, bool active, float a)
{
    const ImVec2 centre(c.x * u, c.y * u);
    const float r = c.r * u;
    dl->AddCircleFilled(centre, r, Fade(kNavy, a * 0.75f), 48);
    dl->AddCircle(centre, r, Fade(kGold, a), 48, std::max(2.0f, r * 0.04f));
    for (int i = 0; i < 4; ++i)
    {
        const float ang = 3.14159265f * 0.5f * i;
        const ImVec2 d(std::cos(ang), std::sin(ang));
        dl->AddLine(ImVec2(centre.x + d.x * r * 0.78f, centre.y + d.y * r * 0.78f),
            ImVec2(centre.x + d.x * r * 0.95f, centre.y + d.y * r * 0.95f), Fade(kGold, a), 3.0f);
    }
    const float kr = r * 0.46f;
    const ImVec2 k(centre.x + ax * (r - kr * 0.55f), centre.y + ay * (r - kr * 0.55f));
    dl->AddCircleFilled(k, kr, Fade(active ? kNavyLight : kNavy, std::min(1.0f, a * 1.25f)), 40);
    dl->AddCircle(k, kr, Fade(kGold, std::min(1.0f, a * 1.25f)), 40, std::max(2.5f, kr * 0.1f));
    // Raccoon bandit mask: a dark band with two eye cut-outs.
    const float bw = kr * 0.82f, bh = kr * 0.34f;
    dl->AddRectFilled(ImVec2(k.x - bw, k.y - bh), ImVec2(k.x + bw, k.y + bh), Fade(kInk, std::min(1.0f, a * 1.5f)), bh * 0.9f, ImDrawFlags_RoundCornersAll);
    dl->AddCircleFilled(ImVec2(k.x - bw * 0.42f, k.y), bh * 0.42f, Fade(IM_COL32(245, 240, 225, 255), std::min(1.0f, a * 1.5f)), 16);
    dl->AddCircleFilled(ImVec2(k.x + bw * 0.42f, k.y), bh * 0.42f, Fade(IM_COL32(245, 240, 225, 255), std::min(1.0f, a * 1.5f)), 16);
}

void DrawDpad(ImDrawList* dl, const Circle& c, float u, const bool* down, float a)
{
    const ImVec2 centre(c.x * u, c.y * u);
    const float arm = c.r * u, w = arm * 0.62f;
    struct Arm { float dx, dy; bool on; };
    const Arm arms[4] = { { 0, -1, down[kUp] }, { 0, 1, down[kDown] }, { -1, 0, down[kLeft] }, { 1, 0, down[kRight] } };
    dl->AddCircleFilled(centre, w * 0.9f, Fade(kNavy, a), 24);
    for (const Arm& m : arms)
    {
        const ImVec2 a0(centre.x + (m.dx != 0 ? 0 : -w * 0.5f), centre.y + (m.dy != 0 ? 0 : -w * 0.5f));
        ImVec2 p0 = a0, p1;
        if (m.dx != 0) { p0 = ImVec2(centre.x + (m.dx > 0 ? 0 : -arm), centre.y - w * 0.5f); p1 = ImVec2(p0.x + arm, p0.y + w); }
        else { p0 = ImVec2(centre.x - w * 0.5f, centre.y + (m.dy > 0 ? 0 : -arm)); p1 = ImVec2(p0.x + w, p0.y + arm); }
        dl->AddRectFilled(p0, p1, Fade(m.on ? kGold : kNavy, a), w * 0.25f, ImDrawFlags_RoundCornersAll);
        dl->AddRect(p0, p1, Fade(m.on ? kNavyLight : kGold, a), w * 0.25f, ImDrawFlags_RoundCornersAll, std::max(2.0f, w * 0.07f));
        // Arrow tip.
        const ImVec2 tip(centre.x + m.dx * arm * 0.72f, centre.y + m.dy * arm * 0.72f);
        const ImVec2 px(-m.dy, m.dx);
        dl->AddTriangleFilled(ImVec2(tip.x + m.dx * w * 0.22f, tip.y + m.dy * w * 0.22f),
            ImVec2(tip.x - m.dx * w * 0.12f + px.x * w * 0.2f, tip.y - m.dy * w * 0.12f + px.y * w * 0.2f),
            ImVec2(tip.x - m.dx * w * 0.12f - px.x * w * 0.2f, tip.y - m.dy * w * 0.12f - px.y * w * 0.2f),
            Fade(m.on ? kInk : kGold, std::min(1.0f, a * 1.3f)));
    }
}
} // namespace

void DrawTouchControls()
{
    if (g_pad.physicalController || ImGui::GetCurrentContext() == nullptr)
        return;
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x <= 0 || size.y <= 0)
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const Layout L = MakeLayout(size.x, size.y);
    const float u = L.u;
    const Pad& p = g_pad;

    // Show/hide toggle (a small gold-ringed knob with the mask band).
    {
        const ImVec2 c(L.toggle.x * u, L.toggle.y * u);
        const float r = L.toggle.r * u;
        DrawRound(dl, c, r, p.toggleHeld, 0.5f);
        dl->AddRectFilled(ImVec2(c.x - r * 0.6f, c.y - r * 0.2f), ImVec2(c.x + r * 0.6f, c.y + r * 0.2f),
            Fade(p.visible ? kGold : kGoldDim, 0.8f), r * 0.2f, ImDrawFlags_RoundCornersAll);
    }
    if (!p.visible)
        return;

    const float a = 0.62f;
    DrawStick(dl, L.leftStick, u, p.leftX, p.leftY, p.leftFinger >= 0, a);
    DrawStick(dl, L.rightStick, u, p.rightX, p.rightY, p.rightFinger >= 0, a);
    DrawDpad(dl, L.dpad, u, p.down, a);

    const float cx = L.face.x * u, cy = L.face.y * u, off = L.face.r * u, br = L.faceR * u;
    const struct { float dx, dy; int which; } faces[4] = {
        { 0, -1, kTriangle }, { 0, 1, kCross }, { -1, 0, kSquare }, { 1, 0, kCircle } };
    for (const auto& f : faces)
    {
        const ImVec2 c(cx + f.dx * off, cy + f.dy * off);
        const bool pressed = p.down[f.which];
        DrawRound(dl, c, br, pressed, a);
        DrawGlyph(dl, c, br, f.which, pressed, a);
    }

    auto pill = [&](const Rect& r, const char* label, int which)
    {
        Rect px{ r.x * u, r.y * u, r.w * u, r.h * u };
        DrawPill(dl, px, label, p.down[which], a);
    };
    pill(L.l1, "L1", kL1); pill(L.l2, "L2", kL2); pill(L.r1, "R1", kR1); pill(L.r2, "R2", kR2);
    pill(L.select, "SELECT", kSelect); pill(L.start, "START", kStart);
}
} // namespace cane::ios
