// SPDX-License-Identifier: GPL-3.0-or-later
#include "input.h"
#include "vicesuite.h"

#include <MinHook.h>
#include <Xinput.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

namespace vc::Input {

namespace {

using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);
using GetKeyStateFn = SHORT(WINAPI*)(int);
using GetKeyboardStateFn = BOOL(WINAPI*)(PBYTE);
using GetRawInputDataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using GetRawInputBufferFn = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
using ClipCursorFn = BOOL(WINAPI*)(const RECT*);
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

constexpr WORD kChordMods = XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER;
constexpr USHORT kMouseUpFlags = RI_MOUSE_LEFT_BUTTON_UP | RI_MOUSE_RIGHT_BUTTON_UP |
    RI_MOUSE_MIDDLE_BUTTON_UP | RI_MOUSE_BUTTON_4_UP | RI_MOUSE_BUTTON_5_UP;
constexpr ULONGLONG kRescanMs = 2000;

std::atomic<bool> g_captured{ false };
std::atomic<WORD> g_padChordMods{ 0 };
std::atomic<WORD> g_padFreecam{ 0 };
std::atomic<bool> g_uiOpen{ false };
std::atomic<bool> g_focusLossGuard{ true };
std::atomic<bool> g_shutdown{ false };
std::atomic<int32_t> g_mouseDx{ 0 };
std::atomic<int32_t> g_mouseDy{ 0 };
std::atomic<int32_t> g_wheel{ 0 };
std::atomic<uint32_t> g_fakePacket{ 0 };
std::atomic<HRAWINPUT> g_lastRaw{ nullptr };

// Keyboard hotkeys (freecam, HUD, menu, corner), each with the exact modifier set it fires on.
std::atomic<uint32_t> g_hkVk[4]{};
std::atomic<uint32_t> g_hkMods[4]{};
HWND g_subclassedHwnd = nullptr;

bool g_unicodeWnd = true;
std::atomic<WNDPROC> g_origWndProc{ nullptr };

GetAsyncKeyStateFn g_oGetAsyncKeyState = nullptr;
GetKeyStateFn g_oGetKeyState = nullptr;
GetKeyboardStateFn g_oGetKeyboardState = nullptr;
GetRawInputDataFn g_oGetRawInputData = nullptr;
GetRawInputBufferFn g_oGetRawInputBuffer = nullptr;
SetCursorPosFn g_oSetCursorPos = nullptr;
ClipCursorFn g_oClipCursor = nullptr;

thread_local int t_passthrough = 0;
// Our own pad reads go through the (hooked) export; this flag tells the detour to pass
// the real state through, whatever the DLL's internal call chain looks like.
thread_local bool t_ownPadRead = false;
XInputGetStateFn g_xiRead = nullptr;

struct UiMessage {
    HWND hwnd;
    UINT msg;
    WPARAM w;
    LPARAM l;
};
std::mutex g_uiMutex;
std::vector<UiMessage> g_uiQueue;

// Present-thread-only state.
int g_padSlot = -1;
ULONGLONG g_nextPadProbe = 0;
ULONGLONG g_nextXiRescan = 0;
WORD g_prevButtons = 0;
WORD g_prevChordButtons = 0;
int g_wheelRemainder = 0;
WORD g_dpadHeld = 0;       // D-pad direction held in FreeCam, and for how long (DpadRamp)
float g_dpadHeldSec = 0.0f;
bool g_prevKeys[6]{};  // speed up, speed down, numpad +, numpad -, reset, teleport
POINT g_prevCursor{};
bool g_havePrevCursor = false;
MenuNavTracker g_menuTracker;

bool Blocked() {
    return (g_captured.load(std::memory_order_relaxed) || g_uiOpen.load(std::memory_order_relaxed)) &&
           t_passthrough == 0;
}

void ClearAccumulators() {
    g_mouseDx.store(0);
    g_mouseDy.store(0);
    g_wheel.store(0);
}

// ---------------------------------------------------------------- raw input

// Accumulates one raw record for the camera (once per HRAWINPUT) and strips everything
// except button/key releases, so the game sees no movement but never a stuck button.
void ConsumeRaw(RAWINPUT& ri, HRAWINPUT handle) {
    const bool fresh = (handle == nullptr) || (g_lastRaw.exchange(handle) != handle);
    if (ri.header.dwType == RIM_TYPEMOUSE) {
        RAWMOUSE& m = ri.data.mouse;
        if (m.usFlags & MOUSE_MOVE_ABSOLUTE) {
            return;  // tablets / remote desktop: zeroing would teleport the game's cursor
        }
        if (fresh) {
            g_mouseDx.fetch_add(m.lLastX);
            g_mouseDy.fetch_add(m.lLastY);
            if (m.usButtonFlags & RI_MOUSE_WHEEL) {
                g_wheel.fetch_add(static_cast<SHORT>(m.usButtonData));
            }
        }
        if (m.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) {
            m.usButtonData = 0;
        }
        m.usButtonFlags &= kMouseUpFlags;
        m.lLastX = 0;
        m.lLastY = 0;
    } else if (ri.header.dwType == RIM_TYPEKEYBOARD) {
        RAWKEYBOARD& k = ri.data.keyboard;
        if ((k.Flags & RI_KEY_BREAK) == 0) {
            k.VKey = 0xFF;  // "no key"
            k.MakeCode = 0;
        }
    }
}

void ReadRawMessage(HRAWINPUT handle) {
    // Mouse/keyboard records fit; larger HID records fail the call and are ignored.
    alignas(8) BYTE buf[sizeof(RAWINPUT) + 64];
    UINT size = sizeof(buf);
    const auto fn = g_oGetRawInputData ? g_oGetRawInputData : &::GetRawInputData;
    if (fn(handle, RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1)) {
        ConsumeRaw(*reinterpret_cast<RAWINPUT*>(buf), handle);
    }
}

UINT WINAPI hkGetRawInputData(HRAWINPUT h, UINT cmd, LPVOID data, PUINT size, UINT headerSize) {
    const UINT r = g_oGetRawInputData(h, cmd, data, size, headerSize);
    if (Blocked() && cmd == RID_INPUT && data && r != static_cast<UINT>(-1) && r >= sizeof(RAWINPUTHEADER)) {
        ConsumeRaw(*static_cast<RAWINPUT*>(data), h);
    }
    return r;
}

UINT WINAPI hkGetRawInputBuffer(PRAWINPUT data, PUINT size, UINT headerSize) {
    const UINT r = g_oGetRawInputBuffer(data, size, headerSize);
    if (Blocked() && data && r != static_cast<UINT>(-1)) {
        PRAWINPUT p = data;
        for (UINT i = 0; i < r; ++i) {
            ConsumeRaw(*p, nullptr);
            // NEXTRAWINPUTBLOCK, spelled out (its QWORD typedef is cut by WIN32_LEAN_AND_MEAN).
            const auto next = reinterpret_cast<ULONG_PTR>(p) + p->header.dwSize;
            p = reinterpret_cast<PRAWINPUT>((next + 7) & ~static_cast<ULONG_PTR>(7));
        }
    }
    return r;
}

// Raw Input allows one registration per usage per process: registering over the game's
// would replace its flags/target. Only register the mouse when nobody has.
void EnsureRawMouse(HWND hwnd) {
    UINT count = 0;
    GetRegisteredRawInputDevices(nullptr, &count, sizeof(RAWINPUTDEVICE));
    std::vector<RAWINPUTDEVICE> devs(count);
    if (count > 0 &&
        GetRegisteredRawInputDevices(devs.data(), &count, sizeof(RAWINPUTDEVICE)) == static_cast<UINT>(-1)) {
        return;  // cannot tell: do not risk overriding the game
    }
    for (const RAWINPUTDEVICE& d : devs) {
        if (d.usUsagePage == 0x01 && d.usUsage == 0x02) {
            return;
        }
    }
    RAWINPUTDEVICE rid{ 0x01, 0x02, 0, hwnd };
    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        rid.hwndTarget = nullptr;  // follow keyboard focus instead
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
    }
}

// ---------------------------------------------------------------- key polling / cursor

SHORT WINAPI hkGetAsyncKeyState(int vk) {
    return Blocked() ? 0 : g_oGetAsyncKeyState(vk);
}

SHORT WINAPI hkGetKeyState(int vk) {
    return Blocked() ? 0 : g_oGetKeyState(vk);
}

BOOL WINAPI hkGetKeyboardState(PBYTE keys) {
    const BOOL ok = g_oGetKeyboardState(keys);
    if (ok && keys && Blocked()) {
        std::memset(keys, 0, 256);
    }
    return ok;
}

// While the inspector is open the game must not recenter or clip the cursor.
BOOL WINAPI hkSetCursorPos(int x, int y) {
    return g_uiOpen.load(std::memory_order_relaxed) ? TRUE : g_oSetCursorPos(x, y);
}

BOOL WINAPI hkClipCursor(const RECT* rect) {
    return g_oClipCursor(g_uiOpen.load(std::memory_order_relaxed) ? nullptr : rect);
}

// ---------------------------------------------------------------- XInput

struct XiSlot {
    const wchar_t* dll;
    const char* proc;
    bool done = false;
    XInputGetStateFn orig = nullptr;
};

// Ordinal 100 = XInputGetStateEx (reports the Guide button; used by many engines).
XiSlot g_xi[] = {
    { L"xinput1_4.dll", "XInputGetState" },
    { L"xinput1_4.dll", MAKEINTRESOURCEA(100) },
    { L"xinput1_3.dll", "XInputGetState" },
    { L"xinput1_3.dll", MAKEINTRESOURCEA(100) },
    { L"xinput9_1_0.dll", "XInputGetState" },
    { L"xinput1_2.dll", "XInputGetState" },
    { L"xinput1_1.dll", "XInputGetState" },
};

void FilterPadForGame(DWORD result, XINPUT_STATE* s) {
    if (result != ERROR_SUCCESS || !s || t_ownPadRead) {
        return;
    }
    if (g_captured.load(std::memory_order_relaxed) || g_uiOpen.load(std::memory_order_relaxed)) {
        // Zero payload with a packet number the game has never seen (it skips unchanged
        // packets), and stay "connected" so no disconnect/pause screen appears.
        s->Gamepad = {};
        s->dwPacketNumber = 0x80000000u | g_fakePacket.load(std::memory_order_relaxed);
        return;
    }
    // The game uses every pad button: only a FreeCam chord that the user bound is taken from it.
    const WORD mods = g_padChordMods.load(std::memory_order_relaxed);
    if (mods != 0 && (s->Gamepad.wButtons & mods) == mods) {
        s->Gamepad.wButtons &= static_cast<WORD>(~g_padFreecam.load(std::memory_order_relaxed));
    }
}

template <size_t I>
DWORD WINAPI hkXInputGetState(DWORD index, XINPUT_STATE* state) {
    const DWORD r = g_xi[I].orig(index, state);
    FilterPadForGame(r, state);
    return r;
}

template <size_t... I>
constexpr std::array<XInputGetStateFn, sizeof...(I)> MakeXiDetours(std::index_sequence<I...>) {
    return { &hkXInputGetState<I>... };
}
const auto kXiDetours = MakeXiDetours(std::make_index_sequence<std::size(g_xi)>{});

// Games may load XInput late, so this runs at install and every 2 s afterwards.
void InstallXInputHooks() {
    for (size_t i = 0; i < std::size(g_xi); ++i) {
        XiSlot& slot = g_xi[i];
        if (slot.done) {
            continue;
        }
        const HMODULE mod = GetModuleHandleW(slot.dll);
        if (!mod) {
            continue;
        }
        slot.done = true;
        void* target = reinterpret_cast<void*>(GetProcAddress(mod, slot.proc));
        if (target &&
            MH_CreateHook(target, reinterpret_cast<void*>(kXiDetours[i]), reinterpret_cast<void**>(&slot.orig)) == MH_OK) {
            MH_EnableHook(target);
        }
    }
}

void EnsureXInputReader() {
    if (g_xiRead) {
        return;
    }
    constexpr const wchar_t* kDlls[] = { L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll" };
    for (const wchar_t* dll : kDlls) {
        if (const HMODULE xi = LoadLibraryExW(dll, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
            if (auto* fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(xi, "XInputGetState"))) {
                g_xiRead = fn;
                return;
            }
        }
    }
}

// Polls all XInput slots 0..3 unconditionally and returns the bitwise OR of connected buttons.
uint16_t ReadAllPadButtons() {
    EnsureXInputReader();
    if (!g_xiRead) {
        return 0;
    }
    t_ownPadRead = true;
    uint16_t combined = 0;
    for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
        XINPUT_STATE st{};
        if (g_xiRead(slot, &st) == ERROR_SUCCESS) {
            combined = static_cast<uint16_t>(combined | st.Gamepad.wButtons);
            if (g_padSlot < 0) {
                g_padSlot = static_cast<int>(slot);
            }
        }
    }
    t_ownPadRead = false;
    return combined;
}

// Reads the first connected pad. Empty slots are probed at most every 2 s because
// XInputGetState on a disconnected slot can stall for milliseconds.
bool ReadPad(XINPUT_STATE& s, ULONGLONG now) {
    EnsureXInputReader();
    if (!g_xiRead) {
        return false;
    }
    t_ownPadRead = true;
    bool ok = false;
    if (g_padSlot >= 0) {
        ok = g_xiRead(static_cast<DWORD>(g_padSlot), &s) == ERROR_SUCCESS;
        if (!ok) {
            g_padSlot = -1;
        }
    }
    if (!ok && now >= g_nextPadProbe) {
        g_nextPadProbe = now + kRescanMs;
        for (DWORD i = 0; i < XUSER_MAX_COUNT && !ok; ++i) {
            if (g_xiRead(i, &s) == ERROR_SUCCESS) {
                g_padSlot = static_cast<int>(i);
                ok = true;
            }
        }
    }
    t_ownPadRead = false;
    return ok;
}

// ---------------------------------------------------------------- window

bool IsHotkeyChord(uint32_t vk) {
    // Swallow exactly what PollHotkeys acts on: same key, same modifier set, nothing extra held.
    const unsigned held = vicesuite::HeldMods();
    for (size_t i = 0; i < std::size(g_hkVk); ++i) {
        if (vk != 0 && vk == g_hkVk[i].load() && held == g_hkMods[i].load()) {
            return true;
        }
    }
    return false;
}

bool IsUiInputMessage(UINT msg) {
    return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
           (msg >= WM_KEYFIRST && msg <= WM_KEYLAST);
}

void QueueUiMessage(HWND h, UINT msg, WPARAM w, LPARAM l) {
    std::lock_guard<std::mutex> lock(g_uiMutex);
    if (g_uiQueue.size() < 512) {
        g_uiQueue.push_back({ h, msg, w, l });
    }
}

LRESULT CallOriginal(HWND h, UINT msg, WPARAM w, LPARAM l) {
    const WNDPROC orig = g_origWndProc.load();
    return g_unicodeWnd ? CallWindowProcW(orig, h, msg, w, l) : CallWindowProcA(orig, h, msg, w, l);
}

LRESULT CALLBACK hkWndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (g_shutdown.load(std::memory_order_relaxed)) {
        return CallOriginal(h, msg, w, l);
    }
    // Our hotkeys never reach the game. Key-ups always do (see below).
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && IsHotkeyChord(static_cast<uint32_t>(w))) {
        return 0;
    }
    const bool ui = g_uiOpen.load(std::memory_order_relaxed);
    if (ui && IsUiInputMessage(msg)) {
        QueueUiMessage(h, msg, w, l);
    }
    if (g_captured.load(std::memory_order_relaxed) || ui) {
        switch (msg) {
            case WM_INPUT:
                ReadRawMessage(reinterpret_cast<HRAWINPUT>(l));
                // DefWindowProc performs the required raw input cleanup.
                return g_unicodeWnd ? DefWindowProcW(h, msg, w, l) : DefWindowProcA(h, msg, w, l);
            case WM_KEYDOWN:
            case WM_CHAR:
            case WM_DEADCHAR:
            case WM_MOUSEMOVE:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONDBLCLK:
            case WM_XBUTTONDOWN:
            case WM_XBUTTONDBLCLK:
                return 0;
            case WM_SYSCOMMAND:
                // Alt is "slow crawl": keep its release from opening the window menu.
                if ((w & 0xFFF0) == SC_KEYMENU) {
                    return 0;
                }
                break;
            case WM_KILLFOCUS:
                ClearAccumulators();
                if (g_focusLossGuard.load(std::memory_order_relaxed) &&
                    g_captured.load(std::memory_order_relaxed)) {
                    return 0;
                }
                break;
            case WM_ACTIVATE:
                if (LOWORD(w) == WA_INACTIVE) {
                    ClearAccumulators();
                    if (g_focusLossGuard.load(std::memory_order_relaxed) &&
                        g_captured.load(std::memory_order_relaxed)) {
                        return 0;
                    }
                }
                break;
            case WM_ACTIVATEAPP:
                if (!w) {
                    ClearAccumulators();
                    if (g_focusLossGuard.load(std::memory_order_relaxed) &&
                        g_captured.load(std::memory_order_relaxed)) {
                        return 0;
                    }
                }
                break;
            default:
                // WM_KEYUP, WM_SYSKEY*, WM_*BUTTONUP, focus/activation and everything
                // else pass through: no stuck keys, Alt+Tab and system keys keep working.
                break;
        }
    }
    return CallOriginal(h, msg, w, l);
}

template <typename Fn>
void HookApi(const char* name, Fn detour, Fn& original) {
    void* target = nullptr;
    if (MH_CreateHookApiEx(L"user32", name, reinterpret_cast<void*>(detour),
            reinterpret_cast<void**>(&original), &target) == MH_OK) {
        MH_EnableHook(target);
    }
}

// Edge-triggered key press through the trampoline.
bool KeyPressed(uint32_t vk, bool& prev) {
    const bool down = vk != 0 && RealKeyDown(vk);
    const bool pressed = down && !prev;
    prev = down;
    return pressed;
}

} // namespace

ScopedPassthrough::ScopedPassthrough() {
    ++t_passthrough;
}

ScopedPassthrough::~ScopedPassthrough() {
    --t_passthrough;
}

bool Install(HWND gameHwnd) {
    // One ViceSuite DLL at a time reads-then-swaps the WndProc, so no subclass is lost between the two.
    const vicesuite::ScopedLock installLock(vicesuite::kWndProcLock);
    HookApi("GetAsyncKeyState", &hkGetAsyncKeyState, g_oGetAsyncKeyState);
    HookApi("GetKeyState", &hkGetKeyState, g_oGetKeyState);
    HookApi("GetKeyboardState", &hkGetKeyboardState, g_oGetKeyboardState);
    HookApi("GetRawInputData", &hkGetRawInputData, g_oGetRawInputData);
    HookApi("GetRawInputBuffer", &hkGetRawInputBuffer, g_oGetRawInputBuffer);
    HookApi("SetCursorPos", &hkSetCursorPos, g_oSetCursorPos);
    HookApi("ClipCursor", &hkClipCursor, g_oClipCursor);

    EnsureXInputReader();
    InstallXInputHooks();

    EnsureRawMouse(gameHwnd);

    g_unicodeWnd = IsWindowUnicode(gameHwnd) != FALSE;
    // Publish the original before swapping, so a message racing the swap still chains.
    g_origWndProc.store(reinterpret_cast<WNDPROC>(
        g_unicodeWnd ? GetWindowLongPtrW(gameHwnd, GWLP_WNDPROC) : GetWindowLongPtrA(gameHwnd, GWLP_WNDPROC)));
    const LONG_PTR prev = g_unicodeWnd
        ? SetWindowLongPtrW(gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hkWndProc))
        : SetWindowLongPtrA(gameHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&hkWndProc));
    if (prev == 0) {
        return false;
    }
    g_origWndProc.store(reinterpret_cast<WNDPROC>(prev));
    g_subclassedHwnd = gameHwnd;
    return true;
}

void Shutdown() {
    g_shutdown.store(true);
    g_captured.store(false);
    g_uiOpen.store(false);
    // Unlink only while we are still the top of the chain; if a later subclass sits on us, restoring would
    // cut it out, so hkWndProc stays in place as a pure pass-through (g_shutdown) instead.
    const HWND h = g_subclassedHwnd;
    if (h && IsWindow(h)) {
        const LONG_PTR self = reinterpret_cast<LONG_PTR>(&hkWndProc);
        const LONG_PTR orig = reinterpret_cast<LONG_PTR>(g_origWndProc.load());
        const LONG_PTR top = g_unicodeWnd ? GetWindowLongPtrW(h, GWLP_WNDPROC) : GetWindowLongPtrA(h, GWLP_WNDPROC);
        if (top == self && orig) {
            g_unicodeWnd ? SetWindowLongPtrW(h, GWLP_WNDPROC, orig) : SetWindowLongPtrA(h, GWLP_WNDPROC, orig);
        }
    }
    g_subclassedHwnd = nullptr;
}

void SetHotkeys(const Config& cfg) {
    const unsigned hudMods = HotkeyMods(cfg);
    g_hkVk[0].store(cfg.controls.keyToggleFreecam);
    g_hkMods[0].store(0);
    g_hkVk[1].store(cfg.toggleHudVk);
    g_hkMods[1].store(hudMods);
    g_hkVk[2].store(cfg.controls.keyToggleMenu);
    g_hkMods[2].store(0);
    g_hkVk[3].store(cfg.cornerVk);
    g_hkMods[3].store(vicesuite::kModCtrl);
    g_padChordMods.store(static_cast<WORD>((cfg.controls.padChordMod1 | cfg.controls.padChordMod2) & 0xFFFFu));
    g_padFreecam.store(static_cast<WORD>(cfg.controls.padToggleFreecam & 0xFFFFu));
    g_focusLossGuard.store(cfg.focusLossGuard, std::memory_order_relaxed);
}

void SetFocusLossGuard(bool enabled) {
    g_focusLossGuard.store(enabled, std::memory_order_relaxed);
}

bool IsFocusLossGuardEnabled() {
    return g_focusLossGuard.load(std::memory_order_relaxed);
}

void SetCaptured(bool captured) {
    if (g_captured.exchange(captured) != captured) {
        g_fakePacket.fetch_add(1);
        ClearAccumulators();
        g_wheelRemainder = 0;
    }
}

bool IsCaptured() {
    return g_captured.load();
}

void SetUiOpen(bool open) {
    if (g_uiOpen.exchange(open) != open) {
        g_fakePacket.fetch_add(1);
        if (open && g_oClipCursor) {
            g_oClipCursor(nullptr);
        }
        if (!open) {
            std::lock_guard<std::mutex> lock(g_uiMutex);
            g_uiQueue.clear();
        }
    }
}

bool IsUiOpen() {
    return g_uiOpen.load();
}

void DrainUiMessages(UiMessageFn handler) {
    std::vector<UiMessage> batch;
    {
        std::lock_guard<std::mutex> lock(g_uiMutex);
        batch.swap(g_uiQueue);
    }
    for (const UiMessage& m : batch) {
        handler(m.hwnd, m.msg, m.w, m.l);
    }
}

bool RealKeyDown(uint32_t vk) {
    // Below every user32 detour (ours and other mods'), so hook order never changes what we read.
    return vicesuite::RawKeyDown(static_cast<int>(vk));
}

CamInput Poll(const Config& cfg, float dt, bool focused, bool textInputActive) {
    CamInput in{};
    const int32_t dx = g_mouseDx.exchange(0);
    const int32_t dy = g_mouseDy.exchange(0);
    const int32_t wheel = g_wheel.exchange(0);

    const ULONGLONG now = GetTickCount64();
    if (now >= g_nextXiRescan) {
        g_nextXiRescan = now + kRescanMs;
        InstallXInputHooks();
    }

    XINPUT_STATE pad{};
    const bool hasPad = focused && ReadPad(pad, now);
    in.padConnected = hasPad;
    const WORD buttons = hasPad ? pad.Gamepad.wButtons : 0;
    const WORD pressed = static_cast<WORD>(buttons & ~g_prevButtons);
    g_prevButtons = buttons;

    const FlightKeys& k = cfg.keys;
    const ControlsConfig& ctrl = cfg.controls;
    const bool allowKbm = focused && !textInputActive;
    const bool speedUp = allowKbm && KeyPressed(k.speedUp, g_prevKeys[0]);
    const bool speedDown = allowKbm && KeyPressed(k.speedDown, g_prevKeys[1]);
    const bool padPlus = allowKbm && KeyPressed(VK_ADD, g_prevKeys[2]);
    const bool padMinus = allowKbm && KeyPressed(VK_SUBTRACT, g_prevKeys[3]);
    const bool resetKey = allowKbm && KeyPressed(k.reset, g_prevKeys[4]);

    if (!focused || !g_captured.load(std::memory_order_relaxed)) {
        g_havePrevCursor = false;
        g_dpadHeld = 0;
        return in;
    }

    const bool uiOpen = g_uiOpen.load(std::memory_order_relaxed);
    const float safeDt = (dt > 0.0f) ? dt : (1.0f / 60.0f);

    // Keyboard flight (active even with HUD open unless typing in a text field)
    if (!textInputActive) {
        auto key = [](uint32_t vk) { return (vk != 0 && RealKeyDown(vk)) ? 1.0f : 0.0f; };
        in.move[0] = key(ctrl.keyMoveRight) - key(ctrl.keyMoveLeft);
        in.move[1] = key(ctrl.keyMoveUp) - key(ctrl.keyMoveDown);
        in.move[2] = key(ctrl.keyMoveForward) - key(ctrl.keyMoveBack);
        in.lookDeg[2] = (key(k.rollRight) - key(k.rollLeft)) * cfg.rollRate * safeDt;
        in.fovDeltaDeg = (key(k.fovOut) - key(k.fovIn)) * cfg.fovRate * safeDt;
        in.speedMul = (ctrl.keySpeedFast != 0 && RealKeyDown(ctrl.keySpeedFast))
            ? cfg.boostMult
            : ((ctrl.keySpeedSlow != 0 && RealKeyDown(ctrl.keySpeedSlow)) ? cfg.slowMult : 1.0f);
        in.speedSteps = (speedUp || padPlus ? 1 : 0) - (speedDown || padMinus ? 1 : 0);
        in.reset = resetKey;
        // Keyboard teleport is the exact Ctrl+T chord in PollHotkeys (freecam only); a bare T here would double it.
    }

    // Mouse look: always active when HUD closed, or while holding RMB when HUD is open.
    const bool allowMouseLook = !uiOpen || RealKeyDown(VK_RBUTTON);
    if (allowMouseLook) {
        int32_t lookDx = dx;
        int32_t lookDy = dy;
        POINT cur{};
        if (GetCursorPos(&cur)) {
            if (lookDx == 0 && lookDy == 0 && g_havePrevCursor) {
                lookDx = static_cast<int32_t>(cur.x - g_prevCursor.x);
                lookDy = static_cast<int32_t>(cur.y - g_prevCursor.y);
            }
            g_prevCursor = cur;
            g_havePrevCursor = true;
        }
        in.lookDeg[0] = static_cast<float>(lookDx) * cfg.mouseSens;
        in.lookDeg[1] = static_cast<float>(lookDy) * cfg.mouseSens * (cfg.mouseInvertY ? -1.0f : 1.0f);
    } else {
        g_havePrevCursor = false;
    }

    if (!uiOpen) {
        if (cfg.wheelAdjustsFov) {
            in.wheelNotches = static_cast<float>(wheel) / static_cast<float>(WHEEL_DELTA);
        } else {
            g_wheelRemainder += wheel;
            in.speedSteps += g_wheelRemainder / WHEEL_DELTA;
            g_wheelRemainder %= WHEEL_DELTA;
        }
    } else {
        g_wheelRemainder = 0;
    }

    // Gamepad (works whether HUD is open or closed, summed with KBM)
    if (hasPad) {
        const XINPUT_GAMEPAD& g = pad.Gamepad;
        float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f;
        ApplyStickCurve(g.sThumbLX, g.sThumbLY, cfg.dzLeft, cfg.responseExpo, lx, ly);
        ApplyStickCurve(g.sThumbRX, g.sThumbRY, cfg.dzRight, cfg.responseExpo, rx, ry);
        auto padAxis = [&g, &cfg](uint32_t code) -> float {
            if (code == kPadTriggerRT) return ApplyTriggerCurve(g.bRightTrigger, cfg.dzTrigger, cfg.responseExpo);
            if (code == kPadTriggerLT) return ApplyTriggerCurve(g.bLeftTrigger, cfg.dzTrigger, cfg.responseExpo);
            if (code == 0 || code > 0xFFFFu) return 0.0f;
            return (g.wButtons & static_cast<WORD>(code)) ? 1.0f : 0.0f;
        };
        const float ss = cfg.padStickSens;
        const float triggers = (padAxis(ctrl.padMoveUp) - padAxis(ctrl.padMoveDown)) * cfg.padTriggerSens;
        const PadFlight f = MapPadFlight(cfg.padDji, lx * ss, ly * ss, rx * ss, ry * ss, triggers);
        in.move[0] += f.strafe;
        in.move[1] += f.climb;
        in.move[2] += f.forward;
        in.levelFlight = f.level;
        if (padAxis(ctrl.padSpeedBoost) > 0.5f) {
            in.speedMul = cfg.boostMult;
        }
        in.lookDeg[0] += f.yaw * cfg.padLookRate * safeDt;
        in.lookDeg[1] -= f.tilt * cfg.padLookRate * safeDt * (cfg.padInvertY ? -1.0f : 1.0f);

        auto held = [&g](WORD b) { return (g.wButtons & b) ? 1.0f : 0.0f; };
        const WORD dpad = uiOpen ? 0 : static_cast<WORD>(g.wButtons & 0x000Fu);
        g_dpadHeldSec = (dpad != 0 && dpad == g_dpadHeld) ? g_dpadHeldSec + safeDt : 0.0f;
        g_dpadHeld = dpad;
        const float dpadGain = cfg.padDpadSens * DpadRamp(g_dpadHeldSec);
        const float rollGain = (g.wButtons & kChordMods) ? 1.0f : dpadGain; // LB / RB keep the full roll rate
        in.lookDeg[2] += PadRollDir(g.wButtons, uiOpen) * rollGain * cfg.rollRate * safeDt;
        if (!uiOpen) {
            // D-pad Up zooms IN (longer focal length), D-pad Down zooms OUT smoothly across 12mm..600mm.
            const float padZoomDir = held(XINPUT_GAMEPAD_DPAD_UP) - held(XINPUT_GAMEPAD_DPAD_DOWN);
            if (padZoomDir != 0.0f) {
                in.wheelNotches += padZoomDir * dpadGain * (cfg.fovRate / 3.0f) * safeDt;
            }
            const WORD chordMask = static_cast<WORD>((ctrl.padChordMod1 & 0xFFFFu) | (ctrl.padChordMod2 & 0xFFFFu));
            const bool chordHeld = (chordMask != 0) && ((buttons & chordMask) == chordMask);
            // Bare A (not LB + RB + A teleport chord) triggers ShutterSix capture while FreeCam is active.
            const bool aShutter = (pressed & XINPUT_GAMEPAD_A) && !chordHeld;
            in.shutter = in.shutter || aShutter;
            // LB + RB + Y is the drawer chord, not a reset.
            const bool yReset = (pressed & XINPUT_GAMEPAD_Y) && (buttons & kChordMods) != kChordMods;
            in.reset = in.reset || yReset || (pressed & XINPUT_GAMEPAD_RIGHT_THUMB);
        }
    }

    for (float& m : in.move) {
        m = std::clamp(m, -1.0f, 1.0f);
    }
    return in;
}

MenuInput PollMenu(float dt, bool textInputActive) {
    // Unconditional hardware polling: immune to ImGui focus, WndProc suppression, and hkGetAsyncKeyState.
    MenuRawHardware hw{};
    hw.keyUp = RealKeyDown(VK_UP);
    hw.keyDown = RealKeyDown(VK_DOWN);
    hw.keyLeft = RealKeyDown(VK_LEFT);
    hw.keyRight = RealKeyDown(VK_RIGHT);
    hw.keyEnter = RealKeyDown(VK_RETURN);
    hw.keyBack = RealKeyDown(VK_BACK);
    hw.keyDelete = RealKeyDown(VK_DELETE);
    hw.padButtons = ReadAllPadButtons();
    return g_menuTracker.Update(hw, dt, textInputActive);
}

void ResetMenuState() {
    g_menuTracker.Reset();
}

GlobalChords PollGlobalChords(const ControlsConfig& ctrl, bool focused) {
    GlobalChords out{};
    if (!focused) {
        g_prevChordButtons = 0;
        return out;
    }
    const ULONGLONG now = GetTickCount64();
    XINPUT_STATE pad{};
    const bool hasPad = ReadPad(pad, now);
    const WORD buttons = hasPad ? pad.Gamepad.wButtons : 0;
    const WORD pressed = static_cast<WORD>(buttons & ~g_prevChordButtons);
    g_prevChordButtons = buttons;

    const WORD modMask = static_cast<WORD>((ctrl.padChordMod1 & 0xFFFFu) | (ctrl.padChordMod2 & 0xFFFFu));
    if (modMask != 0 && (buttons & modMask) == modMask) {
        out.toggleCam = (pressed & static_cast<WORD>(ctrl.padToggleFreecam & 0xFFFFu)) != 0;
        // Outside FreeCam the game owns the pad, so the drawer chord stays off.
        const bool ours = g_captured.load(std::memory_order_relaxed) || g_uiOpen.load(std::memory_order_relaxed);
        out.toggleMenu = ours && (pressed & static_cast<WORD>(ctrl.padToggleMenu & 0xFFFFu)) != 0;
        out.teleport = (pressed & static_cast<WORD>(ctrl.padTeleport & 0xFFFFu)) != 0;
    }
    return out;
}

} // namespace vc::Input
