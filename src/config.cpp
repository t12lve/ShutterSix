// SPDX-License-Identifier: GPL-3.0-or-later
#include "config.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <fstream>
#include <sstream>
#include <string>

namespace vc {

namespace {

std::string NarrowUtf8(const std::wstring& ws) {
    if (ws.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring WidenUtf8(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string BuildDefaultIni(bool isAzerty) {
    std::ostringstream ss;
    ss << "; ShutterSix configuration (Precision Virtual Photography Suite)\n"
       << "; Edits are hot-reloaded while the game runs.\n"
       << "; Key names: A-Z, 0-9, F1-F24, Space, Shift, Ctrl, Alt, Tab, End, Delete, Insert,\n"
       << ";            Period, PageDown, Numpad0, Plus, Minus, or hex (0x41).\n"
       << "\n"
       << "[layout]\n"
       << "keyboard=AUTO       ; AUTO|QWERTY|AZERTY (detected: " << (isAzerty ? "AZERTY" : "QWERTY") << ")\n"
       << "\n"
       << "[hotkeys]\n"
       << "require_ctrl=0      ; exact modifiers for toggle_hud (telemetry strip)\n"
       << "require_shift=0\n"
       << "require_alt=0\n"
       << "toggle_hud=PageUp\n"
       << "corner=PageUp       ; used with Ctrl\n"
       << "\n"
       << "[hud]\n"
       << "mode=minimal        ; minimal|hidden\n"
       << "corner=bottom_left  ; top_left|top_right|bottom_right|bottom_left\n"
       << "opacity=0.85\n"
       << "menu_scale=1.00     ; 0.75 - 1.75 drawer & strip UI scale\n"
       << "\n"
       << "[mouse]\n"
       << "sens=0.08           ; degrees per raw count\n"
       << "invert_y=0\n"
       << "wheel_mode=fov      ; fov|speed (default: smooth focal length mm)\n"
       << "\n"
       << "[gamepad]\n"
       << "look_rate=120       ; degrees/s at full deflection\n"
       << "dz_left=7849\n"
       << "dz_right=8689\n"
       << "dz_trigger=30\n"
       << "response_expo=0.6   ; sticks and triggers: 0 = linear, 1 = cubic\n"
       << "invert_y=0\n"
       << "control_mode=classic ; classic|dji (DJI remote, Mode 2)\n"
       << "stick_sens=0.35     ; 0.05 - 2, multiplies stick flight and look\n"
       << "trigger_sens=0.35   ; 0.05 - 2, multiplies RT / LT (follows the pressure)\n"
       << "dpad_sens=0.35      ; 0.05 - 2, multiplies D-pad roll and zoom (ramps up while held)\n"
       << "\n"
       << "[camera]\n"
       << "base_speed=18       ; meters/s at 1.0x\n"
       << "speed_default=1     ; 0.05 - 50\n"
       << "speed_step=1.25     ; multiplier per +- press\n"
       << "boost_mult=4\n"
       << "slow_mult=0.15      ; Ctrl micro-precision speed multiplier\n"
       << "move_damping=8      ; exponential velocity damping (0 = instant)\n"
       << "roll_rate=45        ; degrees/s\n"
       << "fov_rate=30         ; degrees/s\n"
       << "fov_default=50\n"
       << "fov_min=1\n"
       << "fov_max=145\n"
       << "fov_step=2\n"
       << "near_clip=0.05      ; 0.01 - 5.0\n"
       << "foliage_lod_persist=1\n"
       << "freeze_player=1\n"
       << "update_streaming_focus=1\n"
       << "teleport_ground_snap=1\n"
       << "focus_loss_guard=1  ; keep game unpaused when Alt-Tabbing during FreeCam\n"
       << "disable_native_dof=0\n"
       << "remove_letterbox=0\n"
       << "cutscene_auto_pause=1 ; auto-slow-time (0.0001x safe) when opening FreeCam in a cutscene\n"
       << "\n"
       << "[capture]\n"
       << "default_nr_mode=0   ; 0=Off, 1=Live, 2=CaptureOnly\n"
       << "frame_skip_count=1  ; 1..10 frames\n"
       << "capture_dir=" << GetDefaultCaptureDirectory() << "\n"
       << "\n"
       << "[mcp]\n"
       << "enabled=0           ; 1 = start local-only Named Pipe \\\\.\\pipe\\ShutterSix_MCP_v1 for AI agents\n"
       << "\n"
       << "[updates]\n"
       << "check_updates=1     ; 1 = check GitHub Releases on startup and show a brief in-game card if newer\n"
       << "\n"
       << "[keys]\n"
       << "forward=" << (isAzerty ? "Z" : "W") << "\n"
       << "back=S\n"
       << "left=" << (isAzerty ? "Q" : "A") << "\n"
       << "right=D\n"
       << "up=6\n"
       << "down=5\n"
       << "roll_left=1\n"
       << "roll_right=2\n"
       << "boost=Shift\n"
       << "slow=Ctrl\n"
       << "fov_in=3\n"
       << "fov_out=4\n"
       << "reset=B\n"
       << "teleport=T\n"
       << "speed_up=Plus\n"
       << "speed_down=Minus\n"
       << "\n"
       << "[controls]\n"
       << "key_toggle_freecam=End\n"
       << "key_toggle_freecam_alt=P\n"
       << "key_toggle_freecam_alt_mods=3 ; Ctrl+Shift\n"
       << "key_toggle_menu=Insert\n"
       << "key_teleport=T\n"
       << "key_teleport_mods=1\n"
       << "key_shutter=F12\n"
       << "key_shutter_alt=Numpad1\n"
       << "key_timestop=P\n"
       << "key_timestop_alt=Numpad0\n"
       << "key_frame_skip=Period\n"
       << "key_frame_skip_alt=PageDown\n"
       << "key_game_hud=Delete\n"
       << "key_show_stage=Numpad2\n"
       << "key_move_forward=" << (isAzerty ? "Z" : "W") << "\n"
       << "key_move_back=S\n"
       << "key_move_left=" << (isAzerty ? "Q" : "A") << "\n"
       << "key_move_right=D\n"
       << "key_move_up=6\n"
       << "key_move_down=5\n"
       << "key_speed_fast=0xA0\n"
       << "key_speed_slow=0xA2\n"
       << "pad_chord_mod1=0x0100\n"
       << "pad_chord_mod2=0x0200\n"
       << "pad_toggle_freecam=0x0000\n"
       << "pad_toggle_menu=0x8000\n"
       << "pad_teleport=0x1000\n"
       << "pad_move_up=0xFF01\n"
       << "pad_move_down=0xFF02\n"
       << "pad_speed_boost=0x0040\n"
       << "\n"
       << "[meta]\n"
       << "keys_version=2      ; default keys that GTA VI and VODKA do not use\n";
    return ss.str();
}

void ReadFloat(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, float& out, float lo, float hi) {
    const std::wstring s = ReadIniString(ini, sec, key);
    wchar_t* end = nullptr;
    const float v = std::wcstof(s.c_str(), &end);
    if (!s.empty() && end != s.c_str()) {
        out = std::clamp(v, lo, hi);
    }
}

void ReadInt(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, int& out, int lo, int hi) {
    const std::wstring s = ReadIniString(ini, sec, key);
    wchar_t* end = nullptr;
    const long v = std::wcstol(s.c_str(), &end, 10);
    if (!s.empty() && end != s.c_str()) {
        out = std::clamp(static_cast<int>(v), lo, hi);
    }
}

void ReadBool(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, bool& out) {
    const std::wstring s = ReadIniString(ini, sec, key);
    if (!s.empty()) {
        out = (s == L"1" || _wcsicmp(s.c_str(), L"true") == 0);
    }
}

void ReadKey(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, uint32_t& out) {
    if (const uint32_t vk = ParseKey(ReadIniString(ini, sec, key)); vk != 0) {
        out = vk;
    }
}

void ReadHexOrKey(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, uint32_t& out) {
    const std::wstring s = ReadIniString(ini, sec, key);
    if (s.empty()) {
        return;
    }
    if (const uint32_t vk = ParseKey(s); vk != 0) {
        out = vk;
        return;
    }
    wchar_t* end = nullptr;
    const unsigned long v = std::wcstoul(s.c_str(), &end, 0);
    if (end != s.c_str() && v > 0 && v <= 0xFFFFu) {
        out = static_cast<uint32_t>(v);
    }
}

void ReadPadCode(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, uint32_t& out) {
    const std::wstring s = ReadIniString(ini, sec, key);
    if (s.empty()) {
        return;
    }
    wchar_t* end = nullptr;
    const unsigned long v = std::wcstoul(s.c_str(), &end, 0);
    if (end != s.c_str() && v > 0 && v <= 0xFFFFu) {
        out = static_cast<uint32_t>(v);
    }
}

bool ReadChoice(const std::wstring& ini, const wchar_t* sec, const wchar_t* key, const wchar_t* value) {
    return _wcsicmp(ReadIniString(ini, sec, key).c_str(), value) == 0;
}

constexpr const wchar_t* kCornerNames[] = { L"top_left", L"top_right", L"bottom_right", L"bottom_left" };

struct NamedKey {
    const wchar_t* name;
    uint32_t vk;
};
constexpr NamedKey kNamedKeys[] = {
    { L"Space", VK_SPACE }, { L"Shift", VK_SHIFT }, { L"Ctrl", VK_CONTROL }, { L"Control", VK_CONTROL },
    { L"Alt", VK_MENU }, { L"Tab", VK_TAB }, { L"Insert", VK_INSERT }, { L"Ins", VK_INSERT },
    { L"Delete", VK_DELETE }, { L"Del", VK_DELETE }, { L"End", VK_END }, { L"Home", VK_HOME },
    { L"PageUp", VK_PRIOR }, { L"PageDown", VK_NEXT }, { L"Period", VK_OEM_PERIOD },
    { L"Numpad0", VK_NUMPAD0 }, { L"Numpad1", VK_NUMPAD1 }, { L"Plus", VK_OEM_PLUS }, { L"Minus", VK_OEM_MINUS },
    { L"LBracket", VK_OEM_4 }, { L"RBracket", VK_OEM_6 },
    { L"Up", VK_UP }, { L"Down", VK_DOWN }, { L"Left", VK_LEFT }, { L"Right", VK_RIGHT },
};

void ApplyLayoutDefaults(Config& c, bool isAzerty) {
    if (isAzerty) {
        c.keys.forward = 'Z';
        c.keys.back = 'S';
        c.keys.left = 'Q';
        c.keys.right = 'D';
        c.controls.keyMoveForward = 'Z';
        c.controls.keyMoveBack = 'S';
        c.controls.keyMoveLeft = 'Q';
        c.controls.keyMoveRight = 'D';
    } else {
        c.keys.forward = 'W';
        c.keys.back = 'S';
        c.keys.left = 'A';
        c.keys.right = 'D';
        c.controls.keyMoveForward = 'W';
        c.controls.keyMoveBack = 'S';
        c.controls.keyMoveLeft = 'A';
        c.controls.keyMoveRight = 'D';
    }
}

// Version 1 defaults used keys that GTA VI or VODKA also use. Replaces a value only when it is still the old
// default: a key that the user chose is never touched. Runs once per file.
void MigrateGameKeys(const std::wstring& ini) {
    if (!ReadIniString(ini, L"meta", L"keys_version").empty()) {
        return;
    }
    struct Move {
        const wchar_t* section;
        const wchar_t* key;
        const wchar_t* oldKey;
        const wchar_t* newKey;
    };
    constexpr Move kMoves[] = {
        { L"hotkeys", L"toggle_hud", L"H", L"PageUp" },
        { L"hotkeys", L"corner", L"F4", L"PageUp" },
        { L"keys", L"up", L"Space", L"6" },
        { L"keys", L"down", L"C", L"5" },
        { L"keys", L"roll_left", L"Q", L"1" },
        { L"keys", L"roll_left", L"A", L"1" },
        { L"keys", L"roll_right", L"E", L"2" },
        { L"keys", L"fov_in", L"Z", L"3" },
        { L"keys", L"fov_out", L"X", L"4" },
        { L"keys", L"reset", L"R", L"B" },
        { L"controls", L"key_toggle_menu", L"Tab", L"Insert" },
        { L"controls", L"key_shutter", L"Space", L"F12" },
        { L"controls", L"key_shutter_alt", L"F11", L"Numpad1" },
        { L"controls", L"key_move_up", L"Space", L"6" },
        { L"controls", L"key_move_down", L"C", L"5" },
    };
    for (const Move& m : kMoves) {
        const uint32_t cur = ParseKey(ReadIniString(ini, m.section, m.key));
        if (cur != 0u && cur == ParseKey(m.oldKey)) {
            WritePrivateProfileStringW(m.section, m.key, m.newKey, ini.c_str());
        }
    }
    // The strip ignored its corner and always sat bottom left: keep it there for the old default.
    if (_wcsicmp(ReadIniString(ini, L"hud", L"corner").c_str(), L"top_right") == 0) {
        WritePrivateProfileStringW(L"hud", L"corner", L"bottom_left", ini.c_str());
    }
    WritePrivateProfileStringW(L"meta", L"keys_version", L"2", ini.c_str());
}

} // namespace

bool DetectAzertyLayout() noexcept {
    const HKL hkl = GetKeyboardLayout(0);
    const LANGID langId = LOWORD(reinterpret_cast<ULONG_PTR>(hkl));
    return langId == 0x040Cu || langId == 0x080Cu; // French (France) or French (Belgium)
}

std::wstring ReadIniString(const std::wstring& iniPath, const wchar_t* section, const wchar_t* key) {
    wchar_t buf[1024]{};
    GetPrivateProfileStringW(section, key, L"", buf, static_cast<DWORD>(std::size(buf)), iniPath.c_str());
    std::wstring s(buf);
    if (const size_t semi = s.find(L';'); semi != std::wstring::npos) {
        s.resize(semi);
    }
    while (!s.empty() && std::iswspace(s.back())) {
        s.pop_back();
    }
    return s;
}

std::filesystem::path GetModuleDirectory(HMODULE hModule) {
    wchar_t path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(hModule, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(path).parent_path();
}

std::filesystem::path GetIniPath(const std::filesystem::path& moduleDir) {
    return moduleDir / L"ShutterSix.ini";
}

std::string GetDefaultCaptureDirectory() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    std::filesystem::path base = (len > 0 && len < MAX_PATH) ? std::filesystem::path(buf) : std::filesystem::current_path();
    return NarrowUtf8((base / L"Pictures" / L"ShutterSix").wstring());
}

uint32_t ParseKey(std::wstring_view name) {
    if (name.empty()) {
        return 0;
    }
    if (name.size() == 1) {
        const wchar_t c = static_cast<wchar_t>(std::towupper(name[0]));
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9')) {
            return c;
        }
        switch (c) {
            case L'+': return VK_OEM_PLUS;
            case L'-': return VK_OEM_MINUS;
            case L'.': return VK_OEM_PERIOD;
            case L'[': return VK_OEM_4;
            case L']': return VK_OEM_6;
            default: return 0;
        }
    }
    const std::wstring s(name);
    if ((s[0] == L'F' || s[0] == L'f') && std::iswdigit(s[1])) {
        const int n = _wtoi(s.c_str() + 1);
        return (n >= 1 && n <= 24) ? static_cast<uint32_t>(VK_F1 + n - 1) : 0;
    }
    if (s.size() > 2 && s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) {
        const unsigned long v = std::wcstoul(s.c_str() + 2, nullptr, 16);
        return (v > 0 && v < 0xFF) ? static_cast<uint32_t>(v) : 0;
    }
    for (const NamedKey& n : kNamedKeys) {
        if (_wcsicmp(s.c_str(), n.name) == 0) {
            return n.vk;
        }
    }
    return 0;
}

std::wstring KeyName(uint32_t vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    for (const NamedKey& n : kNamedKeys) {
        if (n.vk == vk) {
            return n.name;
        }
    }
    wchar_t hex[8]{};
    swprintf_s(hex, L"0x%02X", vk & 0xFF);
    return hex;
}

std::wstring FriendlyKeyName(uint32_t vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F24) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return L"Num " + std::to_wstring(vk - VK_NUMPAD0);
    }
    switch (vk) {
        case VK_SPACE: return L"Space";
        case VK_LSHIFT: return L"LShift";
        case VK_RSHIFT: return L"RShift";
        case VK_SHIFT: return L"Shift";
        case VK_LCONTROL: return L"Left Ctrl";
        case VK_RCONTROL: return L"Right Ctrl";
        case VK_CONTROL: return L"Ctrl";
        case VK_LMENU: return L"LAlt";
        case VK_RMENU: return L"RAlt";
        case VK_MENU: return L"Alt";
        case VK_TAB: return L"Tab";
        case VK_RETURN: return L"Enter";
        case VK_BACK: return L"Backspace";
        case VK_DELETE: return L"Delete";
        case VK_INSERT: return L"Insert";
        case VK_ESCAPE: return L"Esc";
        case VK_CAPITAL: return L"Caps Lock";
        case VK_UP: return L"Up";
        case VK_DOWN: return L"Down";
        case VK_LEFT: return L"Left";
        case VK_RIGHT: return L"Right";
        case VK_HOME: return L"Home";
        case VK_END: return L"End";
        case VK_PRIOR: return L"Page Up";
        case VK_NEXT: return L"Page Down";
        case VK_OEM_PERIOD: return L".";
        case VK_OEM_PLUS: return L"+";
        case VK_OEM_MINUS: return L"-";
        case VK_OEM_4: return L"[";
        case VK_OEM_6: return L"]";
        case VK_OEM_3: return L"~";
        case 0: return L"Unbound";
        default: break;
    }
    wchar_t hex[8]{};
    swprintf_s(hex, L"0x%02X", vk & 0xFFu);
    return hex;
}

std::wstring FriendlyPadName(uint32_t code) {
    switch (code) {
        case kPadTriggerRT: return L"RT";
        case kPadTriggerLT: return L"LT";
        case 0x0001u: return L"D-Up";
        case 0x0002u: return L"D-Down";
        case 0x0004u: return L"D-Left";
        case 0x0008u: return L"D-Right";
        case 0x0010u: return L"Start";
        case 0x0020u: return L"Back";
        case 0x0040u: return L"LS";
        case 0x0080u: return L"RS";
        case 0x0100u: return L"LB";
        case 0x0200u: return L"RB";
        case 0x1000u: return L"A";
        case 0x2000u: return L"B";
        case 0x4000u: return L"X";
        case 0x8000u: return L"Y";
        case 0: return L"Unbound";
        default: break;
    }
    wchar_t hex[10]{};
    swprintf_s(hex, L"0x%04X", code & 0xFFFFu);
    return hex;
}

Config LoadOrCreateConfig(const std::filesystem::path& moduleDir) {
    const std::filesystem::path iniPath = GetIniPath(moduleDir);
    std::error_code ec;
    const bool detectedAzerty = DetectAzertyLayout();
    if (!std::filesystem::exists(iniPath, ec)) {
        std::filesystem::create_directories(moduleDir, ec);
        std::ofstream(iniPath, std::ios::binary) << BuildDefaultIni(detectedAzerty);
    }

    Config c{};
    c.captureDir = GetDefaultCaptureDirectory();
    const std::wstring ini = iniPath.wstring();
    MigrateGameKeys(ini);

    const std::wstring layoutStr = ReadIniString(ini, L"layout", L"keyboard");
    bool useAzerty = detectedAzerty;
    if (_wcsicmp(layoutStr.c_str(), L"AZERTY") == 0) {
        c.keyboardLayout = "AZERTY";
        useAzerty = true;
    } else if (_wcsicmp(layoutStr.c_str(), L"QWERTY") == 0) {
        c.keyboardLayout = "QWERTY";
        useAzerty = false;
    } else {
        c.keyboardLayout = "AUTO";
    }
    ApplyLayoutDefaults(c, useAzerty);

    ReadBool(ini, L"hotkeys", L"require_ctrl", c.requireCtrl);
    ReadBool(ini, L"hotkeys", L"require_shift", c.requireShift);
    ReadBool(ini, L"hotkeys", L"require_alt", c.requireAlt);
    ReadKey(ini, L"hotkeys", L"toggle_hud", c.toggleHudVk);
    ReadKey(ini, L"hotkeys", L"corner", c.cornerVk);

    c.hudMode = ReadChoice(ini, L"hud", L"mode", L"hidden") ? HudMode::Hidden : HudMode::Minimal;
    const std::wstring corner = ReadIniString(ini, L"hud", L"corner");
    for (uint8_t i = 0; i < 4; ++i) {
        if (_wcsicmp(corner.c_str(), kCornerNames[i]) == 0) {
            c.hudCorner = static_cast<HudCorner>(i);
        }
    }
    ReadFloat(ini, L"hud", L"opacity", c.hudOpacity, 0.15f, 1.0f);
    ReadFloat(ini, L"hud", L"menu_scale", c.menuScale, 0.75f, 1.75f);

    ReadFloat(ini, L"mouse", L"sens", c.mouseSens, 0.001f, 10.0f);
    ReadBool(ini, L"mouse", L"invert_y", c.mouseInvertY);
    if (!ReadIniString(ini, L"mouse", L"wheel_mode").empty()) {
        c.wheelAdjustsFov = !ReadChoice(ini, L"mouse", L"wheel_mode", L"speed");
    }

    ReadFloat(ini, L"gamepad", L"look_rate", c.padLookRate, 1.0f, 1000.0f);
    ReadInt(ini, L"gamepad", L"dz_left", c.dzLeft, 0, 32000);
    ReadInt(ini, L"gamepad", L"dz_right", c.dzRight, 0, 32000);
    ReadInt(ini, L"gamepad", L"dz_trigger", c.dzTrigger, 0, 250);
    ReadFloat(ini, L"gamepad", L"response_expo", c.responseExpo, 0.0f, 1.0f);
    ReadBool(ini, L"gamepad", L"invert_y", c.padInvertY);
    ReadFloat(ini, L"gamepad", L"stick_sens", c.padStickSens, kPadSensMin, kPadSensMax);
    ReadFloat(ini, L"gamepad", L"trigger_sens", c.padTriggerSens, kPadSensMin, kPadSensMax);
    ReadFloat(ini, L"gamepad", L"dpad_sens", c.padDpadSens, kPadSensMin, kPadSensMax);
    c.padDji = ReadChoice(ini, L"gamepad", L"control_mode", L"dji");

    ReadFloat(ini, L"camera", L"base_speed", c.baseSpeed, 0.001f, 100000.0f);
    ReadFloat(ini, L"camera", L"speed_default", c.speedDefault, kSpeedMin, kSpeedMax);
    ReadFloat(ini, L"camera", L"speed_step", c.speedStep, 1.01f, 10.0f);
    ReadFloat(ini, L"camera", L"boost_mult", c.boostMult, 1.0f, 100.0f);
    ReadFloat(ini, L"camera", L"slow_mult", c.slowMult, 0.001f, 1.0f);
    ReadFloat(ini, L"camera", L"move_damping", c.moveDamping, 0.0f, 60.0f);
    ReadFloat(ini, L"camera", L"roll_rate", c.rollRate, 0.0f, 720.0f);
    ReadFloat(ini, L"camera", L"fov_rate", c.fovRate, 0.0f, 720.0f);
    ReadFloat(ini, L"camera", L"fov_min", c.fovMin, 1.0f, 145.0f);
    ReadFloat(ini, L"camera", L"fov_max", c.fovMax, c.fovMin, 145.0f);
    ReadFloat(ini, L"camera", L"fov_default", c.fovDefault, c.fovMin, c.fovMax);
    c.fovDefault = std::clamp(c.fovDefault, c.fovMin, c.fovMax);
    ReadFloat(ini, L"camera", L"fov_step", c.fovStep, 0.1f, 30.0f);
    ReadFloat(ini, L"camera", L"near_clip", c.nearClipDefault, 0.01f, 5.0f);
    ReadBool(ini, L"camera", L"foliage_lod_persist", c.foliageLodPersist);
    ReadBool(ini, L"camera", L"freeze_player", c.freezePlayer);
    ReadBool(ini, L"camera", L"update_streaming_focus", c.updateStreamingFocus);
    ReadBool(ini, L"camera", L"teleport_ground_snap", c.teleportGroundSnap);
    ReadBool(ini, L"camera", L"focus_loss_guard", c.focusLossGuard);
    ReadBool(ini, L"camera", L"disable_native_dof", c.disableNativeDof);
    ReadBool(ini, L"camera", L"remove_letterbox", c.removeLetterbox);
    ReadBool(ini, L"camera", L"cutscene_auto_pause", c.cutsceneAutoPause);

    ReadInt(ini, L"capture", L"default_nr_mode", c.defaultNrMode, 0, 2);
    ReadInt(ini, L"capture", L"frame_skip_count", c.frameSkipCount, 1, 10);
    if (const std::wstring dir = ReadIniString(ini, L"capture", L"capture_dir"); !dir.empty()) {
        c.captureDir = NarrowUtf8(dir);
    }

    ReadBool(ini, L"mcp", L"enabled", c.mcpEnabled);
    ReadBool(ini, L"updates", L"check_updates", c.checkUpdates);

    FlightKeys& k = c.keys;
    ReadKey(ini, L"keys", L"forward", k.forward);
    ReadKey(ini, L"keys", L"back", k.back);
    ReadKey(ini, L"keys", L"left", k.left);
    ReadKey(ini, L"keys", L"right", k.right);
    ReadKey(ini, L"keys", L"up", k.up);
    ReadKey(ini, L"keys", L"down", k.down);
    ReadKey(ini, L"keys", L"roll_left", k.rollLeft);
    ReadKey(ini, L"keys", L"roll_right", k.rollRight);
    ReadKey(ini, L"keys", L"boost", k.boost);
    ReadKey(ini, L"keys", L"slow", k.slow);
    ReadKey(ini, L"keys", L"fov_in", k.fovIn);
    ReadKey(ini, L"keys", L"fov_out", k.fovOut);
    ReadKey(ini, L"keys", L"reset", k.reset);
    ReadKey(ini, L"keys", L"teleport", k.teleport);
    ReadKey(ini, L"keys", L"speed_up", k.speedUp);
    ReadKey(ini, L"keys", L"speed_down", k.speedDown);

    ControlsConfig& ctrl = c.controls;
    ReadHexOrKey(ini, L"controls", L"key_toggle_freecam", ctrl.keyToggleFreecam);
    ReadHexOrKey(ini, L"controls", L"key_toggle_freecam_alt", ctrl.keyToggleFreecamAlt);
    ReadInt(ini, L"controls", L"key_toggle_freecam_alt_mods", ctrl.keyToggleFreecamAltMods, 0, 7);
    ReadHexOrKey(ini, L"controls", L"key_toggle_menu", ctrl.keyToggleMenu);
    ReadHexOrKey(ini, L"controls", L"key_teleport", ctrl.keyTeleport);
    ReadInt(ini, L"controls", L"key_teleport_mods", ctrl.keyTeleportMods, 0, 7);
    ReadHexOrKey(ini, L"controls", L"key_shutter", ctrl.keyShutter);
    ReadHexOrKey(ini, L"controls", L"key_shutter_alt", ctrl.keyShutterAlt);
    ReadHexOrKey(ini, L"controls", L"key_timestop", ctrl.keyTimestop);
    ReadHexOrKey(ini, L"controls", L"key_timestop_alt", ctrl.keyTimestopAlt);
    ReadHexOrKey(ini, L"controls", L"key_frame_skip", ctrl.keyFrameSkip);
    ReadHexOrKey(ini, L"controls", L"key_frame_skip_alt", ctrl.keyFrameSkipAlt);
    ReadHexOrKey(ini, L"controls", L"key_game_hud", ctrl.keyGameHud);
    ReadHexOrKey(ini, L"controls", L"key_play_shot", ctrl.keyPlayShot);
    ReadHexOrKey(ini, L"controls", L"key_show_stage", ctrl.keyShowStage);
    ReadHexOrKey(ini, L"controls", L"key_move_forward", ctrl.keyMoveForward);
    ReadHexOrKey(ini, L"controls", L"key_move_back", ctrl.keyMoveBack);
    ReadHexOrKey(ini, L"controls", L"key_move_left", ctrl.keyMoveLeft);
    ReadHexOrKey(ini, L"controls", L"key_move_right", ctrl.keyMoveRight);
    ReadHexOrKey(ini, L"controls", L"key_move_up", ctrl.keyMoveUp);
    ReadHexOrKey(ini, L"controls", L"key_move_down", ctrl.keyMoveDown);
    ReadHexOrKey(ini, L"controls", L"key_speed_fast", ctrl.keySpeedFast);
    ReadHexOrKey(ini, L"controls", L"key_speed_slow", ctrl.keySpeedSlow);
    ReadPadCode(ini, L"controls", L"pad_chord_mod1", ctrl.padChordMod1);
    ReadPadCode(ini, L"controls", L"pad_chord_mod2", ctrl.padChordMod2);
    ReadPadCode(ini, L"controls", L"pad_toggle_freecam", ctrl.padToggleFreecam);
    ReadPadCode(ini, L"controls", L"pad_toggle_menu", ctrl.padToggleMenu);
    ReadPadCode(ini, L"controls", L"pad_teleport", ctrl.padTeleport);
    ReadPadCode(ini, L"controls", L"pad_move_up", ctrl.padMoveUp);
    ReadPadCode(ini, L"controls", L"pad_move_down", ctrl.padMoveDown);
    ReadPadCode(ini, L"controls", L"pad_speed_boost", ctrl.padSpeedBoost);

    for (size_t i = 0; i < kNumCameraSlots; ++i) {
        const std::wstring sec = L"slot" + std::to_wstring(i + 1);
        CameraSlot& sl = c.cameraSlots[i];
        ReadBool(ini, sec.c_str(), L"valid", sl.valid);
        if (sl.valid) {
            ReadFloat(ini, sec.c_str(), L"x", sl.pos[0], -100000.0f, 100000.0f);
            ReadFloat(ini, sec.c_str(), L"y", sl.pos[1], -100000.0f, 100000.0f);
            ReadFloat(ini, sec.c_str(), L"z", sl.pos[2], -100000.0f, 100000.0f);
            ReadFloat(ini, sec.c_str(), L"pitch", sl.pitch, -89.0f, 89.0f);
            ReadFloat(ini, sec.c_str(), L"yaw", sl.yaw, -180.0f, 180.0f);
            ReadFloat(ini, sec.c_str(), L"roll", sl.roll, -180.0f, 180.0f);
            ReadFloat(ini, sec.c_str(), L"fov", sl.vFovDeg, 1.0f, 145.0f);
            ReadFloat(ini, sec.c_str(), L"near_clip", sl.nearClip, 0.01f, 5.0f);
        }
    }

    (void)WidenUtf8("");
    return c;
}

void SaveHudMode(const std::filesystem::path& moduleDir, HudMode mode) {
    WritePrivateProfileStringW(
        L"hud", L"mode", mode == HudMode::Hidden ? L"hidden" : L"minimal", GetIniPath(moduleDir).c_str());
}

void SaveHudCorner(const std::filesystem::path& moduleDir, HudCorner corner) {
    WritePrivateProfileStringW(
        L"hud", L"corner", kCornerNames[static_cast<uint8_t>(corner) & 3], GetIniPath(moduleDir).c_str());
}

void SaveMenuScale(const std::filesystem::path& moduleDir, float scale) {
    const float clamped = std::clamp(scale, 0.75f, 1.75f);
    wchar_t buf[16]{};
    swprintf_s(buf, L"%.2f", static_cast<double>(clamped));
    WritePrivateProfileStringW(L"hud", L"menu_scale", buf, GetIniPath(moduleDir).c_str());
}

void SaveControlTuning(const std::filesystem::path& moduleDir, float padLookRate, float responseExpo, float mouseSens) {
    const std::wstring ini = GetIniPath(moduleDir).wstring();
    wchar_t buf[32]{};
    swprintf_s(buf, L"%.1f", static_cast<double>(std::clamp(padLookRate, 10.0f, 500.0f)));
    WritePrivateProfileStringW(L"gamepad", L"look_rate", buf, ini.c_str());
    swprintf_s(buf, L"%.2f", static_cast<double>(std::clamp(responseExpo, 0.0f, 1.0f)));
    WritePrivateProfileStringW(L"gamepad", L"response_expo", buf, ini.c_str());
    swprintf_s(buf, L"%.3f", static_cast<double>(std::clamp(mouseSens, 0.005f, 1.0f)));
    WritePrivateProfileStringW(L"mouse", L"sens", buf, ini.c_str());
}

void SavePadTuning(const std::filesystem::path& moduleDir, const Config& cfg) {
    const std::wstring ini = GetIniPath(moduleDir).wstring();
    const auto write = [&ini](const wchar_t* key, float value) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%.2f", static_cast<double>(value));
        WritePrivateProfileStringW(L"gamepad", key, buf, ini.c_str());
    };
    write(L"stick_sens", cfg.padStickSens);
    write(L"trigger_sens", cfg.padTriggerSens);
    write(L"dpad_sens", cfg.padDpadSens);
    WritePrivateProfileStringW(L"gamepad", L"control_mode", cfg.padDji ? L"dji" : L"classic", ini.c_str());
}

void SaveMcpEnabled(const std::filesystem::path& moduleDir, bool enabled) {
    WritePrivateProfileStringW(L"mcp", L"enabled", enabled ? L"1" : L"0", GetIniPath(moduleDir).c_str());
}

void SaveCutsceneAutoPause(const std::filesystem::path& moduleDir, bool enabled) {
    WritePrivateProfileStringW(L"camera", L"cutscene_auto_pause", enabled ? L"1" : L"0", GetIniPath(moduleDir).c_str());
}

void SaveCameraSlots(const std::filesystem::path& moduleDir, const std::array<CameraSlot, kNumCameraSlots>& slots) {
    const std::wstring ini = GetIniPath(moduleDir).wstring();
    auto writeF = [&](const wchar_t* sec, const wchar_t* key, float val) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%.4f", static_cast<double>(val));
        WritePrivateProfileStringW(sec, key, buf, ini.c_str());
    };
    for (size_t i = 0; i < kNumCameraSlots; ++i) {
        const std::wstring sec = L"slot" + std::to_wstring(i + 1);
        const CameraSlot& sl = slots[i];
        WritePrivateProfileStringW(sec.c_str(), L"valid", sl.valid ? L"1" : L"0", ini.c_str());
        if (sl.valid) {
            writeF(sec.c_str(), L"x", sl.pos[0]);
            writeF(sec.c_str(), L"y", sl.pos[1]);
            writeF(sec.c_str(), L"z", sl.pos[2]);
            writeF(sec.c_str(), L"pitch", sl.pitch);
            writeF(sec.c_str(), L"yaw", sl.yaw);
            writeF(sec.c_str(), L"roll", sl.roll);
            writeF(sec.c_str(), L"fov", sl.vFovDeg);
            writeF(sec.c_str(), L"near_clip", sl.nearClip);
        }
    }
}

s6::optics::NrFilterSettings LoadDlssNrFilter(const std::filesystem::path& moduleDir) {
    s6::optics::NrFilterSettings s{};
    const std::filesystem::path iniPath = GetIniPath(moduleDir);
    std::error_code ec;
    if (!std::filesystem::exists(iniPath, ec)) {
        return s;
    }
    const std::wstring ini = iniPath.wstring();
    int preset = static_cast<int>(s.preset);
    int passes = static_cast<int>(s.passes);
    int style = static_cast<int>(s.style);
    ReadInt(ini, L"dlss5", L"filter_preset", preset, 0, static_cast<int>(s6::optics::NrFilterPreset::Count) - 1);
    ReadInt(ini, L"dlss5", L"passes", passes, 1, s6::optics::kMaxNrPasses);
    ReadInt(ini, L"dlss5", L"style", style, 0, static_cast<int>(s6::optics::NrStyle::Count) - 1);
    s.preset = static_cast<uint8_t>(preset);
    s.passes = static_cast<uint8_t>(passes);
    s.style = static_cast<uint8_t>(style);
    ReadFloat(ini, L"dlss5", L"intensity", s.intensity, 0.0f, 1.5f);
    ReadFloat(ini, L"dlss5", L"local_structure", s.localStructure, 0.0f, 2.0f);
    ReadFloat(ini, L"dlss5", L"local_tone", s.localTone, 0.0f, 2.0f);
    ReadFloat(ini, L"dlss5", L"skin_structure", s.skinStructure, -1.0f, 2.0f);
    ReadBool(ini, L"dlss5", L"use_auto_mask", s.useAutoMask);
    ReadBool(ini, L"dlss5", L"multipass_capture_only", s.multipassCaptureOnly);
    ReadBool(ini, L"dlss5", L"override_tuning", s.overrideTuning);
    ReadBool(ini, L"dlss5", L"allow_standalone", s.allowStandalone);
    return s6::optics::SanitizeNrFilterSettings(s);
}

void SaveDlssNrFilter(const std::filesystem::path& moduleDir, const s6::optics::NrFilterSettings& raw) {
    const s6::optics::NrFilterSettings s = s6::optics::SanitizeNrFilterSettings(raw);
    const std::filesystem::path iniPath = GetIniPath(moduleDir);
    std::error_code ec;
    if (iniPath.has_parent_path()) {
        std::filesystem::create_directories(iniPath.parent_path(), ec);
    }
    const std::wstring ini = iniPath.wstring();
    auto writeInt = [&](const wchar_t* key, int val) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%d", val);
        WritePrivateProfileStringW(L"dlss5", key, buf, ini.c_str());
    };
    auto writeFloat = [&](const wchar_t* key, float val) {
        wchar_t buf[32]{};
        swprintf_s(buf, L"%.2f", static_cast<double>(val));
        WritePrivateProfileStringW(L"dlss5", key, buf, ini.c_str());
    };
    writeInt(L"filter_preset", static_cast<int>(s.preset));
    writeInt(L"passes", static_cast<int>(s.passes));
    writeInt(L"style", static_cast<int>(s.style));
    writeFloat(L"intensity", s.intensity);
    writeFloat(L"local_structure", s.localStructure);
    writeFloat(L"local_tone", s.localTone);
    writeFloat(L"skin_structure", s.skinStructure);
    writeInt(L"use_auto_mask", s.useAutoMask ? 1 : 0);
    writeInt(L"multipass_capture_only", s.multipassCaptureOnly ? 1 : 0);
    writeInt(L"override_tuning", s.overrideTuning ? 1 : 0);
    writeInt(L"allow_standalone", s.allowStandalone ? 1 : 0);
}

} // namespace vc
