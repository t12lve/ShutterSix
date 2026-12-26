// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "optics/dlss_nr_presets.h"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace vc {

enum class HudMode : uint8_t { Minimal = 0, Hidden = 1 };
// Ctrl+F4 cycles clockwise through the corners.
enum class HudCorner : uint8_t { TopLeft = 0, TopRight = 1, BottomRight = 2, BottomLeft = 3 };

constexpr float kSpeedMin = 0.05f;
constexpr float kSpeedMax = 50.0f;
constexpr size_t kNumCameraSlots = 5;
// F5 belongs to VODKA, so slot 5 uses Numpad 5. The bare key recalls, Ctrl + key saves.
constexpr uint32_t kSlotKeys[kNumCameraSlots] = { VK_F1, VK_F2, VK_F3, VK_F4, VK_NUMPAD5 };

constexpr uint32_t kPadTriggerRT = 0xFF01u;
constexpr uint32_t kPadTriggerLT = 0xFF02u;

struct CameraSlot {
    bool valid = false;
    float pos[3]{};
    float pitch = 0.0f;
    float yaw = 0.0f;
    float roll = 0.0f;
    float vFovDeg = 50.0f;
    float nearClip = 0.05f;
};

struct ControlsConfig {
    // Keyboard bindings (VK_*)
    uint32_t keyToggleFreecam = VK_END;     // End (conflict-free)
    uint32_t keyToggleFreecamAlt = 'P';     // Secondary: Ctrl+Shift+P
    int keyToggleFreecamAltMods = 3;        // Ctrl (1) + Shift (2)
    uint32_t keyToggleMenu = VK_INSERT;     // Right Drawer (Tab is LB in the game)
    uint32_t keyTeleport = 'T';             // Ctrl+T, freecam only
    int keyTeleportMods = 1;                // exact modifiers: 1 Ctrl + 2 Shift + 4 Alt
    uint32_t keyShutter = VK_F12;           // Shutter capture
    uint32_t keyShutterAlt = VK_NUMPAD1;    // Alternate shutter capture
    uint32_t keyTimestop = 'P';             // Freeze / timestop
    uint32_t keyTimestopAlt = VK_NUMPAD0;   // Alternate freeze / timestop
    uint32_t keyFrameSkip = VK_OEM_PERIOD;  // '.' frame advance
    uint32_t keyFrameSkipAlt = VK_NEXT;     // PageDown frame advance
    uint32_t keyGameHud = VK_DELETE;        // Toggle in-game HUD/radar
    uint32_t keyPlayShot = 0;               // Play / stop the video shot, no key by default
    uint32_t keyShowStage = VK_NUMPAD2;     // Hide / show ShutterSix Stage: it covers the menu of native Photo Mode
    uint32_t keyMoveForward = 'W';          // Auto-switched to Z on AZERTY
    uint32_t keyMoveBack = 'S';
    uint32_t keyMoveLeft = 'A';             // Auto-switched to Q on AZERTY
    uint32_t keyMoveRight = 'D';
    uint32_t keyMoveUp = '6';
    uint32_t keyMoveDown = '5';
    uint32_t keySpeedFast = VK_LSHIFT;      // Shift = fast
    uint32_t keySpeedSlow = VK_LCONTROL;    // Ctrl = micro-precision
    // Controller bindings (XINPUT_GAMEPAD_* bitmasks + virtual trigger codes)
    uint32_t padChordMod1 = 0x0100;         // LB
    uint32_t padChordMod2 = 0x0200;         // RB
    uint32_t padToggleFreecam = 0;          // off: the game uses every pad button
    uint32_t padToggleMenu = 0x8000;        // Y (LB + RB + Y, only while FreeCam or the drawer is on)
    uint32_t padTeleport = 0x1000;          // A
    uint32_t padMoveUp = kPadTriggerRT;     // RT
    uint32_t padMoveDown = kPadTriggerLT;   // LT
    uint32_t padSpeedBoost = 0x0040;        // LS click
};

struct FlightKeys {
    uint32_t forward = 'W';
    uint32_t back = 'S';
    uint32_t left = 'A';
    uint32_t right = 'D';
    uint32_t up = '6';
    uint32_t down = '5';
    uint32_t rollLeft = '1';
    uint32_t rollRight = '2';
    uint32_t boost = VK_SHIFT;
    uint32_t slow = VK_CONTROL;
    uint32_t fovIn = '3';
    uint32_t fovOut = '4';
    uint32_t reset = 'B';
    uint32_t teleport = 'T';
    uint32_t speedUp = VK_OEM_PLUS;     // numpad + also works
    uint32_t speedDown = VK_OEM_MINUS;  // numpad - also works
};

inline constexpr float kPadSensMin = 0.05f;
inline constexpr float kPadSensMax = 2.0f;

struct Config {
    // [hotkeys]
    bool requireCtrl = false;     // exact modifiers for toggleHudVk
    bool requireShift = false;
    bool requireAlt = false;
    uint32_t toggleHudVk = VK_PRIOR; // Minimal Telemetry Strip toggle
    uint32_t cornerVk = VK_PRIOR; // Corner cycle (used with Ctrl)
    // [hud]
    HudMode hudMode = HudMode::Minimal;
    HudCorner hudCorner = HudCorner::BottomLeft;
    float hudOpacity = 0.85f;
    float menuScale = 1.00f;      // 0.75 - 1.75 drawer & strip UI scale
    // [mouse]
    float mouseSens = 0.08f;      // degrees per raw count
    bool mouseInvertY = false;
    bool wheelAdjustsFov = true;  // Default: scroll wheel adjusts focal length (mm)
    // [gamepad]
    float padLookRate = 120.0f;   // degrees/s at full deflection
    int dzLeft = 7849;            // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
    int dzRight = 8689;           // XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE
    int dzTrigger = 30;           // XINPUT_GAMEPAD_TRIGGER_THRESHOLD
    float responseExpo = 0.6f;    // sticks and triggers: 0 = linear, 1 = cubic
    bool padInvertY = false;
    float padStickSens = 0.35f;   // multipliers on the gamepad only: keyboard and mouse keep their speed
    float padTriggerSens = 0.35f;
    float padDpadSens = 0.35f;
    bool padDji = false;          // DJI remote layout (Mode 2) instead of the classic one
    // [camera]
    float baseSpeed = 18.0f;      // meters/s at 1.0x
    float speedDefault = 1.0f;
    float speedStep = 1.25f;      // multiplier per +- press / D-pad left/right
    float boostMult = 4.0f;
    float slowMult = 0.15f;       // Micro-precision crawl (Ctrl)
    float moveDamping = 8.0f;     // exponential smoothing rate (0 = instant)
    float rollRate = 45.0f;       // degrees/s
    float fovRate = 30.0f;        // degrees/s (3/4 keys, scales D-pad up/down smooth zoom)
    float fovDefault = 50.0f;     // fallback FOV in degrees
    float fovMin = 1.0f;          // Decoupled optics range [1.0..145.0]
    float fovMax = 145.0f;
    float fovStep = 2.0f;         // legacy linear step fallback
    float nearClipDefault = 0.05f;
    bool foliageLodPersist = true;
    bool freezePlayer = true;
    bool updateStreamingFocus = true;
    bool teleportGroundSnap = true;
    bool focusLossGuard = true;
    bool disableNativeDof = false;
    bool removeLetterbox = false;
    bool cutsceneAutoPause = true; // auto-enable script-safe 0.0001x slow-time in cutscenes
    // [capture]
    int defaultNrMode = 0;        // 0=Off, 1=Live, 2=CaptureOnly
    int frameSkipCount = 1;       // 1..10 frames
    std::string captureDir;       // default %USERPROFILE%\Pictures\ShutterSix
    // [mcp]
    bool mcpEnabled = false;      // Opt-in local-only Named Pipe bridge for AI agents (zero networking)
    // [updates]
    bool checkUpdates = true;     // One-shot GitHub Releases HEAD check on startup (0 to disable)
    // [layout]
    std::string keyboardLayout = "AUTO"; // AUTO | QWERTY | AZERTY
    // [keys]
    FlightKeys keys{};
    // [controls]
    ControlsConfig controls{};
    // [slot1..slot5]
    std::array<CameraSlot, kNumCameraSlots> cameraSlots{};
};

// Returns true when active Windows keyboard layout is French/Belgian AZERTY (0x040C / 0x080C).
bool DetectAzertyLayout() noexcept;

std::filesystem::path GetModuleDirectory(HMODULE hModule);
std::filesystem::path GetIniPath(const std::filesystem::path& moduleDir);
std::string GetDefaultCaptureDirectory();

// Writes a commented default ShutterSix.ini when none exists, then loads it.
Config LoadOrCreateConfig(const std::filesystem::path& moduleDir);
void SaveHudMode(const std::filesystem::path& moduleDir, HudMode mode);
void SaveHudCorner(const std::filesystem::path& moduleDir, HudCorner corner);
void SaveMenuScale(const std::filesystem::path& moduleDir, float scale);
void SaveControlTuning(const std::filesystem::path& moduleDir, float padLookRate, float responseExpo, float mouseSens);
void SavePadTuning(const std::filesystem::path& moduleDir, const Config& cfg);
void SaveMcpEnabled(const std::filesystem::path& moduleDir, bool enabled);
void SaveCutsceneAutoPause(const std::filesystem::path& moduleDir, bool enabled);
void SaveCameraSlots(const std::filesystem::path& moduleDir, const std::array<CameraSlot, kNumCameraSlots>& slots);
s6::optics::NrFilterSettings LoadDlssNrFilter(const std::filesystem::path& moduleDir);
void SaveDlssNrFilter(const std::filesystem::path& moduleDir, const s6::optics::NrFilterSettings& settings);

// "W", "f2", "Space", "Insert", "Plus", "0x41" ... -> virtual-key code; 0 when unknown.
uint32_t ParseKey(std::wstring_view name);
// Inverse of ParseKey: the INI name for a virtual-key code ("F2", "Insert", "0x6A").
std::wstring KeyName(uint32_t vk);
// Friendly human-readable display names for UI badges/legends.
std::wstring FriendlyKeyName(uint32_t vk);
std::wstring FriendlyPadName(uint32_t code);

// Reads one key from an INI file, with a trailing "; comment" and whitespace stripped.
std::wstring ReadIniString(const std::wstring& iniPath, const wchar_t* section, const wchar_t* key);

} // namespace vc
