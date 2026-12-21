// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// vodka.exe is DPI-unaware: on a scaled desktop its client rect is smaller than the back buffer
// (3072x1728 against 3840x2160 at 125%). The overlay lays out and draws in back-buffer pixels.

#include <algorithm>
#include <cstdint>

namespace s6::pipe {

constexpr int ClientToBackBuffer(int client, int clientSize, uint32_t backBufferSize) noexcept {
    return (clientSize > 0 && backBufferSize > 0u)
        ? static_cast<int>(static_cast<int64_t>(client) * backBufferSize / clientSize)
        : client;
}

// Same rule as the standalone overlay (overlay.cpp) at menuScale = 1.
// Gives 4K+ (2160p) a subtle +8% legibility boost so drawer text, telemetry, and toasts read comfortably.
constexpr float UiScaleForHeight(uint32_t backBufferHeight) noexcept {
    const float base = static_cast<float>(backBufferHeight) / 1080.0f;
    const float boosted = (backBufferHeight >= 2160u) ? (base * 1.08f) : base;
    return std::clamp(boosted, 0.75f, 2.25f);
}

} // namespace s6::pipe
