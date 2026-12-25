// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// In the native Photo Mode two locks hold the world: the user pause (0xABBE2E0, latched via 0x744627A / 0x744627B by
// CPhotoModeManager::Open/Close at 0x2226A50 / 0x2226A60) and the menu lock (0x7446278 bit 0, driven by the open menu
// count at 0x74462F0). A pose or an expression cannot start behind them.
// We MUST NOT call MISC::SET_GAME_PAUSED(true) inside Photo Mode: that also sets scrThread[+0x39D] = 1 on every other
// script thread, and CPhotoModeManager::ClosePhotoMode only clears 0xABBE2E0 via 0x2226A60 without unpausing scripts,
// leaving game scripts permanently frozen (breaking 2nd Photo Mode opens and exhausting the VM async callback pool).
// Instead, this module toggles the menu lock and user-pause latches directly (matching 0x2226A50 / 0x2226A60) while
// gating on CPhotoModeManager::m_State == 2 (0xA02D000) so exiting to the Pause Menu never leaks a pause.
// Photo Mode also gives no time to loose clothes: a person who sits or lies down would leave the shirt in the air. So
// clothes get their time (0x4F7B5D5: 0x34 -> 0x0C) while the locks are open, and 0x34 is always restored on close or
// uninstall.
// Never with the character in a vehicle: the main thread then waits for ever for work that nobody starts.

#include <Windows.h>
#include <intrin.h>

#include <array>
#include <cstdint>
#include <cstring>

namespace vc::rage::photo_pause {

// Offsets for the image checked by kExpectedImageSize / kExpectedCoffTimestamp (rage_runtime.h).
inline constexpr uint32_t kMenuLockRva = 0x07446278u;     // uint8_t: bit 0 = menu holds the world
inline constexpr uint32_t kUserPauseOnRva = 0x0744627Au;  // uint8_t: latch to set 0xABBE2E0 = 1 (0x2226A50)
inline constexpr uint32_t kUserPauseOffRva = 0x0744627Bu; // uint8_t: latch to clear 0xABBE2E0 = 0 (0x2226A60)
inline constexpr uint32_t kMenuCountRva = 0x074462F0u;    // int32_t: open menus that hold it
inline constexpr uint32_t kUserPauseRva = 0x0ABBE2E0u;    // uint8_t: live user pause flag (bit 1 of pause flags)
inline constexpr uint32_t kPhotoMgrPtrRva = 0x0A02D000u;  // CPhotoModeManager*: +0x00 uint32_t m_State (2 = open)
inline constexpr uint32_t kPhotoStateOpen = 2u;

inline constexpr uint32_t kSetterRva = 0x02226990u;       // or [kMenuLockRva], cl ; ret
inline constexpr std::array<uint8_t, 7> kSetterCode = { 0x08u, 0x0Du, 0xE2u, 0xF8u, 0x21u, 0x05u, 0xC3u };
inline constexpr uint32_t kUserPauseSetRva = 0x02226A50u; // mov [kUserPauseOnRva], 1 ; mov [kUserPauseOffRva], 0 ; ret
inline constexpr std::array<uint8_t, 15> kUserPauseSetCode = {
    0xC6u, 0x05u, 0x23u, 0xF8u, 0x21u, 0x05u, 0x01u, 0xC6u, 0x05u, 0x1Du, 0xF8u, 0x21u, 0x05u, 0x00u, 0xC3u,
};
// mov rax, [kPhotoMgrPtrRva] ; mov ecx, [rax] ; call "is Photo Mode open" ; xor al, 1 ; or bl, al
inline constexpr uint32_t kClothesCheckRva = 0x04F7B5C7u;
inline constexpr std::array<uint8_t, 18> kClothesCheckCode = {
    0x48u, 0x8Bu, 0x05u, 0x32u, 0x1Au, 0x0Bu, 0x05u, 0x8Bu, 0x08u,
    0xE8u, 0x0Bu, 0x0Cu, 0xF7u, 0xFFu, 0x34u, 0x01u, 0x08u, 0xC3u,
};
inline constexpr uint32_t kClothesRva = 0x04F7B5D0u;      // call "is Photo Mode open" ; xor al, 1 ; or bl, al
inline constexpr uint32_t kClothesSwitch = 5u;            // 0x4F7B5D5: 0x34 (xor) = game default, 0x0C (or) = always time
inline constexpr uint32_t kClothesCheckSwitch = 14u;      // offset of 0x4F7B5D5 within kClothesCheckCode

inline SRWLOCK g_lock = SRWLOCK_INIT;
inline uint8_t* g_imageBase = nullptr;
inline bool g_open = false;
inline bool g_hadUserPause = false;

inline bool IsPhotoStateOpen(const uint8_t* base) noexcept {
    if (!base) {
        return false;
    }
    const auto* pm = *reinterpret_cast<const uint32_t* const volatile*>(base + kPhotoMgrPtrRva);
    return pm != nullptr && *reinterpret_cast<const volatile uint32_t*>(pm) == kPhotoStateOpen;
}

// One byte, so another thread sees the old instruction or the new one. Caller holds g_lock.
inline void SetClothesMove(uint8_t* base, bool on) noexcept {
    uint8_t* at = base + kClothesRva + kClothesSwitch;
    const uint8_t target = on ? 0x0Cu : kClothesCheckCode[kClothesCheckSwitch];
    if (*reinterpret_cast<const volatile uint8_t*>(at) == target) {
        return;
    }
    DWORD was = 0u;
    if (VirtualProtect(at, 1u, PAGE_EXECUTE_READWRITE, &was)) {
        *reinterpret_cast<volatile uint8_t*>(at) = target;
        (void)VirtualProtect(at, 1u, was, &was);
        (void)FlushInstructionCache(GetCurrentProcess(), at, 1u);
    }
}

// Restores clothes byte, menu lock (if menus still open), and user-pause latch (only if Photo Mode is still open).
// Caller holds g_lock.
inline void RestoreLocked(uint8_t* base, bool wasOpen, bool hadUserPause) noexcept {
    SetClothesMove(base, false);
    if (wasOpen && *reinterpret_cast<const volatile int32_t*>(base + kMenuCountRva) != 0) {
        (void)_InterlockedOr8(reinterpret_cast<volatile char*>(base + kMenuLockRva), 1);
    }
    if (wasOpen && hadUserPause && IsPhotoStateOpen(base)) {
        *reinterpret_cast<volatile uint8_t*>(base + kUserPauseOffRva) = 0u;
        *reinterpret_cast<volatile uint8_t*>(base + kUserPauseOnRva) = 1u;
    }
}

// Does nothing unless the code is the known one: another game build keeps its own offsets.
inline bool Install(uint64_t imageBase) noexcept {
    auto* base = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(imageBase));
    AcquireSRWLockExclusive(&g_lock);
    if (!base ||
        std::memcmp(base + kSetterRva, kSetterCode.data(), kSetterCode.size()) != 0 ||
        std::memcmp(base + kUserPauseSetRva, kUserPauseSetCode.data(), kUserPauseSetCode.size()) != 0 ||
        std::memcmp(base + kClothesCheckRva, kClothesCheckCode.data(), kClothesCheckCode.size()) != 0) {
        ReleaseSRWLockExclusive(&g_lock);
        return false;
    }
    g_imageBase = base;
    g_open = false;
    g_hadUserPause = false;
    ReleaseSRWLockExclusive(&g_lock);
    return true;
}

inline void Uninstall() noexcept {
    AcquireSRWLockExclusive(&g_lock);
    uint8_t* base = g_imageBase;
    const bool wasOpen = g_open;
    const bool hadUserPause = g_hadUserPause;
    g_imageBase = nullptr;
    g_open = false;
    g_hadUserPause = false;
    if (base) {
        RestoreLocked(base, wasOpen, hadUserPause);
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// True while CPhotoModeManager::m_State == 2 (drops immediately on Ctrl to Pause Menu, before IsLive()'s 350 ms tail).
inline bool IsPhotoModeOpen() noexcept {
    AcquireSRWLockShared(&g_lock);
    const bool open = IsPhotoStateOpen(g_imageBase);
    ReleaseSRWLockShared(&g_lock);
    return open;
}

// Script thread only. false = offsets unknown, no menu holds the world, or Photo Mode is not open.
inline bool OpenMenuLock() noexcept {
    AcquireSRWLockExclusive(&g_lock);
    if (!g_imageBase || *reinterpret_cast<const volatile int32_t*>(g_imageBase + kMenuCountRva) == 0 ||
        !IsPhotoStateOpen(g_imageBase)) {
        ReleaseSRWLockExclusive(&g_lock);
        return false;
    }
    (void)_InterlockedAnd8(reinterpret_cast<volatile char*>(g_imageBase + kMenuLockRva), static_cast<char>(~1));
    if (!g_open) {
        g_hadUserPause = *reinterpret_cast<const volatile uint8_t*>(g_imageBase + kUserPauseRva) != 0u ||
                         *reinterpret_cast<const volatile uint8_t*>(g_imageBase + kUserPauseOnRva) != 0u;
    }
    if (g_hadUserPause) {
        *reinterpret_cast<volatile uint8_t*>(g_imageBase + kUserPauseOnRva) = 0u;
        *reinterpret_cast<volatile uint8_t*>(g_imageBase + kUserPauseOffRva) = 1u;
    }
    SetClothesMove(g_imageBase, true);
    g_open = true;
    ReleaseSRWLockExclusive(&g_lock);
    return true;
}

// The game clears the lock once when the last menu closes, and clears user pause when Photo Mode leaves state 2.
inline void CloseMenuLock() noexcept {
    AcquireSRWLockExclusive(&g_lock);
    if (!g_imageBase) {
        ReleaseSRWLockExclusive(&g_lock);
        return;
    }
    const bool hadUserPause = g_hadUserPause;
    g_open = false;
    g_hadUserPause = false;
    RestoreLocked(g_imageBase, true, hadUserPause);
    ReleaseSRWLockExclusive(&g_lock);
}

} // namespace vc::rage::photo_pause
