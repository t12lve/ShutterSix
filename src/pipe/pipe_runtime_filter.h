// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure runtime/swapchain selection rules for ShutterSix_Pipe.
// Zero Windows / D3D12 / ReShade dependencies so shuttersix_tests.exe can test every case directly.
// Keeps ShutterSix locked onto the primary DX12 game viewport when other mods (such as
// 1World-SpeedHUD's D3D11 DirectComposition overlay or auxiliary UI surfaces) create secondary
// swapchains inside the same process.

#include <cstdint>

namespace s6::pipe {

struct RuntimeCandidate {
    bool isD3D12 = false;
    bool hasValidHwnd = false;
    uint32_t width = 0u;
    uint32_t height = 0u;
};

inline constexpr uint32_t kMinGameRuntimeWidth = 320u;
inline constexpr uint32_t kMinGameRuntimeHeight = 200u;

constexpr uint64_t RuntimePixelArea(uint32_t width, uint32_t height) noexcept {
    return static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
}

constexpr bool IsEligibleGameRuntime(const RuntimeCandidate& c) noexcept {
    return c.isD3D12 && c.hasValidHwnd &&
           c.width >= kMinGameRuntimeWidth && c.height >= kMinGameRuntimeHeight;
}

// Decides whether an incoming ReShade effect_runtime should become activeRuntime.
// Rejects non-DX12 runtimes, offscreen/DirectComposition swapchains (hwnd == nullptr),
// and tiny helper windows. An already-active primary runtime is only superseded if a
// strictly larger eligible DX12 game viewport appears (e.g. splash -> main viewport).
constexpr bool ShouldAdoptEffectRuntime(bool hasActiveRuntime,
                                        uint32_t activeWidth,
                                        uint32_t activeHeight,
                                        const RuntimeCandidate& candidate) noexcept {
    if (!IsEligibleGameRuntime(candidate)) {
        return false;
    }
    if (!hasActiveRuntime) {
        return true;
    }
    return RuntimePixelArea(candidate.width, candidate.height) >
           RuntimePixelArea(activeWidth, activeHeight);
}

// Decides whether a ReShade swapchain lifecycle event (init/destroy/resize) belongs to activeRuntime.
constexpr bool SwapchainMatchesActiveRuntime(const void* activeDevice,
                                             const void* activeHwnd,
                                             uint64_t activeNative,
                                             const void* scDevice,
                                             const void* scHwnd,
                                             uint64_t scNative) noexcept {
    if (activeDevice == nullptr || scDevice == nullptr) {
        return false;
    }
    if (scDevice != activeDevice) {
        return false;
    }
    if (activeHwnd != nullptr && scHwnd != activeHwnd) {
        return false;
    }
    if (activeNative != 0u && scNative != 0u && scNative != activeNative) {
        return false;
    }
    return true;
}

} // namespace s6::pipe
