// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// SET_TIME_SCALE writes one of seven time channels, and the game folds the seven into the scale it applies: the
// least of them in normal play, the greatest while kGreatestWinsRva is set (measured in a cutscene: script channel
// 0.0001, applied scale 1.0). In that mode a slow script scale has no effect. This module switches the mode.
// The flag's meaning comes from the game code and from letilav0/VISE docs/re-deep/world-time-density-1.0.2.1.md.

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace vc::rage::time_fold {

// Offsets for the image checked by kExpectedImageSize / kExpectedCoffTimestamp (rage_runtime.h).
inline constexpr uint32_t kGreatestWinsRva = 0x0AB778B0u;  // uint32_t: 0 = the least channel wins
inline constexpr uint32_t kAppliedScaleRva = 0x06DF5B80u;  // float: result of the fold
inline constexpr uint32_t kSetterRva = 0x02226A90u;        // mov [kGreatestWinsRva], ecx ; ret
inline constexpr std::array<uint8_t, 7> kSetterCode = { 0x89u, 0x0Du, 0x1Au, 0x0Eu, 0x95u, 0x08u, 0xC3u };

inline std::atomic<uint8_t*> g_imageBase{ nullptr };

// Does nothing unless the setter is the known one: another game build keeps its own offsets.
inline bool Install(uint64_t imageBase) noexcept {
    auto* base = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(imageBase));
    if (!base || std::memcmp(base + kSetterRva, kSetterCode.data(), kSetterCode.size()) != 0) {
        return false;
    }
    g_imageBase.store(base, std::memory_order_release);
    return true;
}

inline void Uninstall() noexcept { g_imageBase.store(nullptr, std::memory_order_release); }
inline bool Installed() noexcept { return g_imageBase.load(std::memory_order_acquire) != nullptr; }

inline bool GreatestWins() noexcept {
    const uint8_t* base = g_imageBase.load(std::memory_order_acquire);
    return base && *reinterpret_cast<const volatile uint32_t*>(base + kGreatestWinsRva) != 0u;
}

// Script thread only. The next SET_TIME_SCALE folds again with the new mode.
inline void SetGreatestWins(bool greatest) noexcept {
    if (uint8_t* base = g_imageBase.load(std::memory_order_acquire)) {
        *reinterpret_cast<volatile uint32_t*>(base + kGreatestWinsRva) = greatest ? 1u : 0u;
    }
}

// The scale the game really uses, or -1 when the offsets are unknown.
inline float AppliedScale() noexcept {
    const uint8_t* base = g_imageBase.load(std::memory_order_acquire);
    return base ? *reinterpret_cast<const volatile float*>(base + kAppliedScaleRva) : -1.0f;
}

} // namespace vc::rage::time_fold
