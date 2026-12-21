// SPDX-License-Identifier: GPL-3.0-or-later
#include "hotsample.h"

#include <algorithm>
#include <array>
#include <mutex>

namespace s6::hotsample {

namespace {

constexpr std::array<PresetInfo, 7> kPresets = {{
    { PresetId::IG_4x5,     "4:5 IG",      1728u, 2160u },
    { PresetId::Poster_2x3, "2:3 Poster",  1440u, 2160u },
    { PresetId::Square_1x1, "1:1 Square",  2160u, 2160u },
    { PresetId::Scope_21x9, "21:9 Scope",  3840u, 1646u },
    { PresetId::UHD_4K,     "4K UHD",      3840u, 2160u },
    { PresetId::UHD_6K,     "6K",          5760u, 3240u },
    { PresetId::UHD_8K,     "8K",          7680u, 4320u },
}};

std::mutex g_mutex;
HotsampleState g_state{};

} // namespace

const PresetInfo* GetPresets(size_t& outCount) noexcept {
    outCount = kPresets.size();
    return kPresets.data();
}

void GetCurrentClientSize(HWND hwnd, uint32_t& outW, uint32_t& outH) noexcept {
    outW = 0;
    outH = 0;
    if (!hwnd || !IsWindow(hwnd)) {
        return;
    }
    RECT rc{};
    if (GetClientRect(hwnd, &rc)) {
        outW = static_cast<uint32_t>((std::max)(0L, rc.right - rc.left));
        outH = static_cast<uint32_t>((std::max)(0L, rc.bottom - rc.top));
    }
}

bool Apply(HWND hwnd, uint32_t width, uint32_t height, std::string* errorOut) {
    if (!hwnd || !IsWindow(hwnd)) {
        if (errorOut) *errorOut = "Game window handle is invalid.";
        return false;
    }
    const uint32_t clampedW = std::clamp(width, 320u, 16384u);
    const uint32_t clampedH = std::clamp(height, 200u, 16384u);

    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.saved) {
        g_state.origStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
        g_state.origExStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        GetWindowRect(hwnd, &g_state.origRect);
        GetCurrentClientSize(hwnd, g_state.nativeW, g_state.nativeH);
        g_state.saved = true;
    }

    // Switch to clean borderless popup so Windows does not clamp to monitor borders.
    constexpr LONG_PTR kStripMask = WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU;
    LONG_PTR borderless = (g_state.origStyle & ~kStripMask) | WS_POPUP;
    LONG_PTR borderlessEx = g_state.origExStyle & ~(WS_EX_DLGMODALFRAME | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);

    SetWindowLongPtrW(hwnd, GWL_STYLE, borderless);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, borderlessEx);

    const BOOL ok = SetWindowPos(
        hwnd,
        HWND_TOP,
        0,
        0,
        static_cast<int>(clampedW),
        static_cast<int>(clampedH),
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);

    if (!ok) {
        if (errorOut) *errorOut = "SetWindowPos failed during hotsampling.";
        return false;
    }

    g_state.active = true;
    g_state.targetW = clampedW;
    g_state.targetH = clampedH;
    return true;
}

bool ApplyPreset(HWND hwnd, PresetId preset, std::string* errorOut) {
    for (const PresetInfo& p : kPresets) {
        if (p.id == preset) {
            return Apply(hwnd, p.width, p.height, errorOut);
        }
    }
    if (errorOut) *errorOut = "Unknown hotsample preset.";
    return false;
}

bool RestoreNative(HWND hwnd, std::string* errorOut) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_state.saved) {
        return true;
    }
    if (!hwnd || !IsWindow(hwnd)) {
        if (errorOut) *errorOut = "Game window handle is invalid.";
        return false;
    }

    SetWindowLongPtrW(hwnd, GWL_STYLE, g_state.origStyle);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, g_state.origExStyle);

    const int w = static_cast<int>(g_state.origRect.right - g_state.origRect.left);
    const int h = static_cast<int>(g_state.origRect.bottom - g_state.origRect.top);
    const BOOL ok = SetWindowPos(
        hwnd,
        HWND_TOP,
        g_state.origRect.left,
        g_state.origRect.top,
        (std::max)(320, w),
        (std::max)(200, h),
        SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);

    if (!ok) {
        if (errorOut) *errorOut = "SetWindowPos failed while restoring native resolution.";
        return false;
    }

    g_state.active = false;
    g_state.targetW = g_state.nativeW;
    g_state.targetH = g_state.nativeH;
    return true;
}

HotsampleState GetState() noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_state;
}

} // namespace s6::hotsample
