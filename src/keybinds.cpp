// SPDX-License-Identifier: GPL-3.0-or-later
#include "keybinds.h"

#include "config.h"
#include "vicesuite.h"

#include <Windows.h>

#include <iterator>

namespace s6::keys {

namespace {

constexpr unsigned kCtrl = 1u;
constexpr unsigned kShift = 2u;
constexpr unsigned kAlt = 4u;

struct Def {
    const char* group;
    const char* label;
    const wchar_t* section;
    const wchar_t* key;
    uint32_t& (*vk)(vc::Config&);
    unsigned (*mods)(const vc::Config&);
};

unsigned NoMods(const vc::Config&) { return 0u; }
unsigned CtrlMod(const vc::Config&) { return kCtrl; }
unsigned FreecamAltMods(const vc::Config& c) { return static_cast<unsigned>(c.controls.keyToggleFreecamAltMods); }
unsigned TeleportMods(const vc::Config& c) { return static_cast<unsigned>(c.controls.keyTeleportMods); }
unsigned StripMods(const vc::Config& c) {
    return (c.requireCtrl ? kCtrl : 0u) | (c.requireShift ? kShift : 0u) | (c.requireAlt ? kAlt : 0u);
}

// Only keys that the code reads. The [keys] forward/back/left/right/up/down/boost/slow/teleport entries are
// never read, so they are not listed.
const Def kDefs[] = {
    { "General", "FreeCam on / off", L"controls", L"key_toggle_freecam",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyToggleFreecam; }, NoMods },
    { "General", "FreeCam on / off (alt)", L"controls", L"key_toggle_freecam_alt",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyToggleFreecamAlt; }, FreecamAltMods },
    { "General", "Open / close this panel", L"controls", L"key_toggle_menu",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyToggleMenu; }, NoMods },
    { "General", "Telemetry strip", L"hotkeys", L"toggle_hud",
      [](vc::Config& c) -> uint32_t& { return c.toggleHudVk; }, StripMods },
    { "General", "Strip corner", L"hotkeys", L"corner",
      [](vc::Config& c) -> uint32_t& { return c.cornerVk; }, CtrlMod },
    { "General", "Hide game HUD", L"controls", L"key_game_hud",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyGameHud; }, NoMods },
    { "Capture", "Shutter", L"controls", L"key_shutter",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyShutter; }, NoMods },
    { "Capture", "Shutter (alt)", L"controls", L"key_shutter_alt",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyShutterAlt; }, NoMods },
    { "Capture", "Time stop", L"controls", L"key_timestop",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyTimestop; }, NoMods },
    { "Capture", "Time stop (alt)", L"controls", L"key_timestop_alt",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyTimestopAlt; }, NoMods },
    { "Capture", "Frame skip", L"controls", L"key_frame_skip",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyFrameSkip; }, NoMods },
    { "Capture", "Frame skip (alt)", L"controls", L"key_frame_skip_alt",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyFrameSkipAlt; }, NoMods },
    { "Capture", "Teleport player here", L"controls", L"key_teleport",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyTeleport; }, TeleportMods },
    { "Capture", "Play / stop shot", L"controls", L"key_play_shot",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyPlayShot; }, NoMods },
    { "Capture", "Hide / show stage", L"controls", L"key_show_stage",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyShowStage; }, NoMods },
    { "Camera", "Forward", L"controls", L"key_move_forward",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveForward; }, NoMods },
    { "Camera", "Back", L"controls", L"key_move_back",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveBack; }, NoMods },
    { "Camera", "Left", L"controls", L"key_move_left",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveLeft; }, NoMods },
    { "Camera", "Right", L"controls", L"key_move_right",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveRight; }, NoMods },
    { "Camera", "Up", L"controls", L"key_move_up",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveUp; }, NoMods },
    { "Camera", "Down", L"controls", L"key_move_down",
      [](vc::Config& c) -> uint32_t& { return c.controls.keyMoveDown; }, NoMods },
    { "Camera", "Fast", L"controls", L"key_speed_fast",
      [](vc::Config& c) -> uint32_t& { return c.controls.keySpeedFast; }, NoMods },
    { "Camera", "Slow", L"controls", L"key_speed_slow",
      [](vc::Config& c) -> uint32_t& { return c.controls.keySpeedSlow; }, NoMods },
    { "Camera", "Roll left", L"keys", L"roll_left",
      [](vc::Config& c) -> uint32_t& { return c.keys.rollLeft; }, NoMods },
    { "Camera", "Roll right", L"keys", L"roll_right",
      [](vc::Config& c) -> uint32_t& { return c.keys.rollRight; }, NoMods },
    { "Camera", "Zoom in", L"keys", L"fov_in",
      [](vc::Config& c) -> uint32_t& { return c.keys.fovIn; }, NoMods },
    { "Camera", "Zoom out", L"keys", L"fov_out",
      [](vc::Config& c) -> uint32_t& { return c.keys.fovOut; }, NoMods },
    { "Camera", "Reset camera", L"keys", L"reset",
      [](vc::Config& c) -> uint32_t& { return c.keys.reset; }, NoMods },
    { "Camera", "Speed +", L"keys", L"speed_up",
      [](vc::Config& c) -> uint32_t& { return c.keys.speedUp; }, NoMods },
    { "Camera", "Speed -", L"keys", L"speed_down",
      [](vc::Config& c) -> uint32_t& { return c.keys.speedDown; }, NoMods },
};

std::string Narrow(const std::wstring& ws) {
    std::string out;
    out.reserve(ws.size());
    for (const wchar_t ch : ws) {
        out.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
    }
    return out;
}

std::string ModPrefix(unsigned mods) {
    std::string s;
    if (mods & kCtrl) s += "Ctrl+";
    if (mods & kShift) s += "Shift+";
    if (mods & kAlt) s += "Alt+";
    return s;
}

} // namespace

size_t BindingCount() noexcept {
    return std::size(kDefs);
}

std::vector<Row> LoadRows(const std::filesystem::path& dataDir) {
    vc::Config cfg = vc::LoadOrCreateConfig(dataDir);
    std::vector<Row> rows;
    std::vector<unsigned> mods;
    rows.reserve(std::size(kDefs));
    for (const Def& d : kDefs) {
        Row r;
        r.group = d.group;
        r.label = d.label;
        r.vk = d.vk(cfg);
        mods.push_back(d.mods(cfg));
        r.prefix = ModPrefix(mods.back());
        r.name = Narrow(vc::FriendlyKeyName(r.vk));
        rows.push_back(std::move(r));
    }
    for (size_t i = 0; i < rows.size(); ++i) {
        // A slot key recalls a camera slot and Ctrl + it saves: those chords are fixed, so a row on them collides.
        for (const uint32_t slotVk : vc::kSlotKeys) {
            if (rows[i].vk == slotVk && (mods[i] == 0u || mods[i] == vicesuite::kModCtrl)) {
                rows[i].conflict = true;
            }
        }
        for (size_t j = 0; j < rows.size(); ++j) {
            if (i != j && rows[i].vk != 0u && rows[i].vk == rows[j].vk && mods[i] == mods[j]) {
                rows[i].conflict = true;
            }
        }
    }
    return rows;
}

bool SetBinding(const std::filesystem::path& dataDir, size_t index, uint32_t vk) {
    if (index >= std::size(kDefs) || !IsBindableVk(vk)) {
        return false;
    }
    const std::wstring ini = vc::GetIniPath(dataDir).wstring();
    return WritePrivateProfileStringW(kDefs[index].section, kDefs[index].key, vc::KeyName(vk).c_str(), ini.c_str()) != 0;
}

void ResetAll(const std::filesystem::path& dataDir) {
    const std::wstring ini = vc::GetIniPath(dataDir).wstring();
    for (const Def& d : kDefs) {
        WritePrivateProfileStringW(d.section, d.key, nullptr, ini.c_str());
    }
}

bool IsBindableVk(uint32_t vk) noexcept {
    if (vk < 0x08u || vk > 0xFEu) {
        return false;
    }
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU:       // use the left or right key
        case VK_ESCAPE: case VK_LWIN: case VK_RWIN:
        case 0x0Au: case 0x0Bu: case 0x0Eu: case 0x0Fu:     // unassigned
            return false;
        default:
            return true;
    }
}

} // namespace s6::keys
