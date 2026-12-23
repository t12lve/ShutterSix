// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camera.h"
#include "config.h"
#include "vicesuite.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>

namespace vc {

// Radial stick deadzone + response curve. Raw axes in [-32768, 32767]; output vector
// has length in [0, 1]. Curve: c = expo*n^3 + (1-expo)*n on the rescaled magnitude n.
inline void ApplyStickCurve(int rawX, int rawY, int deadzone, float expo, float& outX, float& outY) {
    const float x = static_cast<float>(rawX);
    const float y = static_cast<float>(rawY);
    const float mag = std::sqrt(x * x + y * y);
    outX = outY = 0.0f;
    if (mag <= static_cast<float>(deadzone) || mag <= 0.0f) {
        return;
    }
    const float n = std::min((mag - static_cast<float>(deadzone)) / (32767.0f - static_cast<float>(deadzone)), 1.0f);
    const float c = expo * n * n * n + (1.0f - expo) * n;
    outX = x / mag * c;
    outY = y / mag * c;
}

// Trigger pressure in [0, 1], with the stick curve above so that a light press stays slow.
inline float ApplyTriggerCurve(int raw, int threshold, float expo = 0.0f) {
    if (raw <= threshold) {
        return 0.0f;
    }
    const float n = std::min(static_cast<float>(raw - threshold) / static_cast<float>(255 - threshold), 1.0f);
    return expo * n * n * n + (1.0f - expo) * n;
}

// The D-pad is on / off (XInput gives no pressure): the time held replaces it. 20% at first, 100% after 1.2 s.
inline float DpadRamp(float heldSec) {
    return std::clamp(0.2f + heldSec * (0.8f / 1.2f), 0.2f, 1.0f);
}

// What the sticks and triggers do. Each input is already curved and scaled; the outputs keep that scale.
struct PadFlight {
    float strafe = 0.0f;  // + = right
    float climb = 0.0f;   // + = world up
    float forward = 0.0f;
    float yaw = 0.0f;     // + = turn right
    float tilt = 0.0f;    // + = look up
    bool level = false;   // forward ignores the camera tilt
};

// Classic: left stick flies, right stick looks, triggers climb.
// DJI remote, Mode 2: left stick climbs and turns, right stick flies level, triggers tilt the gimbal.
inline PadFlight MapPadFlight(bool dji, float lx, float ly, float rx, float ry, float triggers) {
    if (dji) {
        return { rx, ly, ry, lx, triggers, rx != 0.0f || ry != 0.0f };
    }
    return { lx, triggers, ly, rx, ry, false };
}

// Roll direction: D-pad Right / RB = +1, D-pad Left / LB = -1. The open drawer keeps the D-pad for navigation.
inline float PadRollDir(uint16_t buttons, bool uiOpen) {
    const uint16_t right = uiOpen ? 0x0200u : 0x0208u; // RB | D-pad Right
    const uint16_t left = uiOpen ? 0x0100u : 0x0104u;  // LB | D-pad Left
    return ((buttons & right) ? 1.0f : 0.0f) - ((buttons & left) ? 1.0f : 0.0f);
}

struct MenuInput {
    int navY = 0;           // -1 up, +1 down (with hold-to-repeat)
    int adjustX = 0;        // -1 left, +1 right (with hold-to-repeat)
    float adjustAccel = 1.0f;
    bool select = false;        // A / Enter
    bool back = false;          // B / Backspace
    bool resetOrDelete = false; // X / Delete
    bool quickTeleport = false; // Y in menu
};

struct GlobalChords {
    bool toggleCam = false;  // LB + RB + pad_toggle_freecam (off by default)
    bool toggleMenu = false; // LB + RB + Y, only while FreeCam or the drawer is on
    bool teleport = false;   // LB + RB + A
};

struct MenuRawHardware {
    bool keyUp = false;
    bool keyDown = false;
    bool keyLeft = false;
    bool keyRight = false;
    bool keyEnter = false;
    bool keyBack = false;
    bool keyDelete = false;
    uint16_t padButtons = 0; // Bitwise OR of XINPUT_GAMEPAD_* across connected slots 0..3
};

struct MenuRepeatAxis {
    int dir = 0;
    float heldSec = 0.0f;
    float repeatAccum = 0.0f;

    int Update(int curDir, float dt, float initialDelay, float repeatPeriod, float* outAccel = nullptr) {
        if (curDir == 0) {
            dir = 0;
            heldSec = 0.0f;
            repeatAccum = 0.0f;
            if (outAccel) *outAccel = 1.0f;
            return 0;
        }
        if (curDir != dir) {
            dir = curDir;
            heldSec = 0.0f;
            repeatAccum = 0.0f;
            if (outAccel) *outAccel = 1.0f;
            return curDir; // immediate fire on rising edge
        }
        heldSec += dt;
        if (outAccel) {
            *outAccel = std::clamp(1.0f + heldSec * 1.5f, 1.0f, 4.0f);
        }
        if (heldSec < initialDelay) {
            return 0;
        }
        const float period = std::max(0.035f, repeatPeriod / std::clamp(1.0f + heldSec, 1.0f, 2.5f));
        repeatAccum += dt;
        if (repeatAccum >= period) {
            repeatAccum -= period;
            return curDir;
        }
        return 0;
    }

    void Reset() {
        dir = 0;
        heldSec = 0.0f;
        repeatAccum = 0.0f;
    }
};

struct MenuNavTracker {
    uint16_t prevPadButtons = 0;
    bool prevKeyEnter = false;
    bool prevKeyBack = false;
    bool prevKeyDelete = false;
    MenuRepeatAxis navYRepeat;
    MenuRepeatAxis adjustXRepeat;

    void Reset() {
        prevPadButtons = 0;
        prevKeyEnter = false;
        prevKeyBack = false;
        prevKeyDelete = false;
        navYRepeat.Reset();
        adjustXRepeat.Reset();
    }

    MenuInput Update(const MenuRawHardware& hw, float dt, bool textInputActive = false) {
        MenuInput out{};
        const float safeDt = std::clamp(dt, 0.001f, 0.1f);

        constexpr uint16_t kDpadUp = 0x0001u;
        constexpr uint16_t kDpadDown = 0x0002u;
        constexpr uint16_t kDpadLeft = 0x0004u;
        constexpr uint16_t kDpadRight = 0x0008u;
        constexpr uint16_t kBumpers = 0x0300u; // LB | RB
        constexpr uint16_t kBtnA = 0x1000u;
        constexpr uint16_t kBtnB = 0x2000u;
        constexpr uint16_t kBtnX = 0x4000u;
        constexpr uint16_t kBtnY = 0x8000u;

        const uint16_t padPressed = static_cast<uint16_t>(hw.padButtons & ~prevPadButtons);
        prevPadButtons = hw.padButtons;

        const bool enterPressed = hw.keyEnter && !prevKeyEnter;
        const bool backPressed = hw.keyBack && !prevKeyBack;
        const bool delPressed = hw.keyDelete && !prevKeyDelete;
        prevKeyEnter = hw.keyEnter;
        prevKeyBack = hw.keyBack;
        prevKeyDelete = hw.keyDelete;

        int dirY = 0;
        int dirX = 0;
        if (!textInputActive) {
            if (hw.keyUp) dirY -= 1;
            if (hw.keyDown) dirY += 1;
            if (hw.keyLeft) dirX -= 1;
            if (hw.keyRight) dirX += 1;
        }
        if (hw.padButtons & kDpadUp) dirY -= 1;
        if (hw.padButtons & kDpadDown) dirY += 1;
        if (hw.padButtons & kDpadLeft) dirX -= 1;
        if (hw.padButtons & kDpadRight) dirX += 1;
        dirY = std::clamp(dirY, -1, 1);
        dirX = std::clamp(dirX, -1, 1);

        out.navY = navYRepeat.Update(dirY, safeDt, 0.32f, 0.09f);
        out.adjustX = adjustXRepeat.Update(dirX, safeDt, 0.28f, 0.09f, &out.adjustAccel);

        const bool bumpersHeld = (hw.padButtons & kBumpers) == kBumpers;
        out.select = (!textInputActive && enterPressed) || (!bumpersHeld && (padPressed & kBtnA) != 0);
        out.back = (!textInputActive && backPressed) || (!bumpersHeld && (padPressed & kBtnB) != 0);
        out.resetOrDelete = (!textInputActive && delPressed) || (!bumpersHeld && (padPressed & kBtnX) != 0);
        out.quickTeleport = !bumpersHeld && (padPressed & kBtnY) != 0;
        return out;
    }
};

namespace Input {

// Called once from the render thread after MinHook is initialized: subclasses the game
// window, makes sure raw mouse input exists, and hooks user32 + XInput.
bool Install(HWND gameHwnd);
// Process is terminating (module is pinned): only stop interfering, touch nothing else.
void Shutdown();

// Hotkey chords the WndProc swallows so the game never sees them.
void SetHotkeys(const Config& cfg);
// FreeCam active: suppress all KBM + gamepad input to the game and fly the camera.
void SetCaptured(bool captured);
bool IsCaptured();
// Inspector open: suppress game input, route mouse/keyboard to ImGui, free the cursor.
void SetUiOpen(bool open);
bool IsUiOpen();
// Alt-Tab Focus-Loss Guard: when enabled and FreeCam is active, swallow WM_KILLFOCUS /
// WM_ACTIVATE(WA_INACTIVE) / WM_ACTIVATEAPP(FALSE) so Alt-Tabbing does not pause the game.
void SetFocusLossGuard(bool enabled);
bool IsFocusLossGuardEnabled();

// While alive on a thread, the user32 hooks pass real key state through (used around
// ImGui calls so its modifier keys and Ctrl+V keep working).
struct ScopedPassthrough {
    ScopedPassthrough();
    ~ScopedPassthrough();
    ScopedPassthrough(const ScopedPassthrough&) = delete;
    ScopedPassthrough& operator=(const ScopedPassthrough&) = delete;
};

// Window messages captured for ImGui while the UI is open, replayed on the render thread
// (ImGui's input queue is not thread-safe).
using UiMessageFn = LRESULT (*)(HWND, UINT, WPARAM, LPARAM);
void DrainUiMessages(UiMessageFn handler);

// Physical key state through the GetAsyncKeyState trampoline (never masked).
bool RealKeyDown(uint32_t vk);
// Exact modifier set ([hotkeys] require_*) for the HUD and corner keys, as vicesuite::kMod* bits.
inline unsigned HotkeyMods(const Config& cfg) {
    return (cfg.requireCtrl ? vicesuite::kModCtrl : 0u) | (cfg.requireShift ? vicesuite::kModShift : 0u) |
           (cfg.requireAlt ? vicesuite::kModAlt : 0u);
}

// Gathers one frame of KBM + gamepad input. Returns zero flight input (but still reports
// the drawer chord) when FreeCam is off or the game is not focused. When textInputActive
// is true (typing in an ImGui text box), keyboard flight keys are skipped.
CamInput Poll(const Config& cfg, float dt, bool focused, bool textInputActive = false);

// Unconditionally polls hardware keyboard (GetAsyncKeyState trampoline) and XInput slots 0..3
// for trainer menu navigation. Must be called exactly once per rendered ImGui frame inside Inspector::Render.
MenuInput PollMenu(float dt, bool textInputActive = false);

// Clears menu edge/repeat state when the trainer closes or reopens.
void ResetMenuState();

// Polls global controller chords (configured mod1 + mod2 + action) independently of menu navigation state.
GlobalChords PollGlobalChords(const ControlsConfig& ctrl, bool focused);

} // namespace Input
} // namespace vc
