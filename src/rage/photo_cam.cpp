// SPDX-License-Identifier: GPL-3.0-or-later
#include "photo_cam.h"

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace vc::rage::photo_cam {
namespace {

using UpdateFn = uint64_t (*)(uint8_t* camObject);

constexpr float kTileMeters = 32.0f;
constexpr uint64_t kLiveMaxAgeMs = 350u;

std::atomic<UpdateFn> g_original{ nullptr };
std::atomic<void**> g_slot{ nullptr };
std::atomic<uint8_t* const*> g_renderedCam{ nullptr };
std::atomic<uint64_t> g_lastLiveMs{ 0u };

// The update and the script tick may run on different threads.
SRWLOCK g_poseLock = SRWLOCK_INIT;
Pose g_pose{};
bool g_driving = false;

uint64_t UpdateDetour(uint8_t* camObject) {
    const uint64_t result = g_original.load(std::memory_order_acquire)(camObject);
    uint8_t* const* rendered = g_renderedCam.load(std::memory_order_acquire);
    if (rendered && *rendered == camObject) {
        g_lastLiveMs.store(GetTickCount64(), std::memory_order_release);
        AcquireSRWLockShared(&g_poseLock);
        if (g_driving) {
            WritePose(camObject, g_pose);
        }
        ReleaseSRWLockShared(&g_poseLock);
    }
    return result;
}

bool SwapSlot(void** slot, void* expected, void* replacement) noexcept {
    DWORD oldProt = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        return false;
    }
    const bool swapped = InterlockedCompareExchangePointer(slot, replacement, expected) == expected;
    DWORD ignored = 0;
    (void)VirtualProtect(slot, sizeof(void*), oldProt, &ignored);
    return swapped;
}

} // namespace

Pose MakePose(const CamState& cam) noexcept {
    const float cp = std::cos(DegToRad(cam.pitch));
    const float sp = std::sin(DegToRad(cam.pitch));
    const float cy = std::cos(DegToRad(cam.yaw));
    const float sy = std::sin(DegToRad(cam.yaw));
    const float cr = std::cos(DegToRad(cam.roll));
    const float sr = std::sin(DegToRad(cam.roll));

    // Rotation order 2: roll about Y, then pitch about X, then yaw about Z.
    Pose p{};
    p.right[0] = cy * cr - sy * sp * sr;
    p.right[1] = sy * cr + cy * sp * sr;
    p.right[2] = -cp * sr;
    p.forward[0] = -sy * cp;
    p.forward[1] = cy * cp;
    p.forward[2] = sp;
    p.up[0] = cy * sr + sy * sp * cr;
    p.up[1] = sy * sr - cy * sp * cr;
    p.up[2] = cp * cr;
    std::copy_n(cam.pos, 3, p.pos);
    // Same 130 deg engine cap as SET_CAM_FOV; wider views come from the ReShade fisheye.
    p.fovDeg = std::clamp(cam.fov, 1.0f, 130.0f);
    p.nearClip = std::clamp(cam.nearClip, 0.01f, 5.0f);
    return p;
}

void WritePose(uint8_t* camObject, const Pose& pose) noexcept {
    // The w lanes of the axis rows belong to the engine: write xyz only.
    std::memcpy(camObject + kOffRight, pose.right, sizeof(pose.right));
    std::memcpy(camObject + kOffForward, pose.forward, sizeof(pose.forward));
    std::memcpy(camObject + kOffUp, pose.up, sizeof(pose.up));

    const float tileX = std::trunc(pose.pos[0] / kTileMeters);
    const float tileY = std::trunc(pose.pos[1] / kTileMeters);
    const float local[3] = { pose.pos[0] - tileX * kTileMeters, pose.pos[1] - tileY * kTileMeters, pose.pos[2] };
    const int16_t tiles[2] = { static_cast<int16_t>(tileX), static_cast<int16_t>(tileY) };
    std::memcpy(camObject + kOffPos, local, sizeof(local));
    std::memcpy(camObject + kOffPos + sizeof(local), tiles, sizeof(tiles));

    std::memcpy(camObject + kOffFov, &pose.fovDeg, sizeof(float));
    std::memcpy(camObject + kOffNear, &pose.nearClip, sizeof(float));
}

bool Install(uint64_t imageBase) noexcept {
    if (Installed()) {
        return true;
    }
    if (imageBase == 0u) {
        return false;
    }
    auto* base = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(imageBase));
    void* update = base + kUpdateRva;
    void** slot = reinterpret_cast<void**>(base + kUpdateSlotRva);
    if (*slot != update || std::memcmp(update, kUpdatePrologue.data(), kUpdatePrologue.size()) != 0) {
        return false;
    }

    g_original.store(reinterpret_cast<UpdateFn>(update), std::memory_order_release);
    g_renderedCam.store(reinterpret_cast<uint8_t* const*>(base + kRenderedCamRva), std::memory_order_release);
    if (!SwapSlot(slot, update, reinterpret_cast<void*>(&UpdateDetour))) {
        return false;
    }
    g_slot.store(slot, std::memory_order_release);
    return true;
}

bool Installed() noexcept {
    return g_slot.load(std::memory_order_acquire) != nullptr;
}

void Uninstall() noexcept {
    if (void** slot = g_slot.exchange(nullptr, std::memory_order_acq_rel)) {
        (void)SwapSlot(slot, reinterpret_cast<void*>(&UpdateDetour),
                       reinterpret_cast<void*>(g_original.load(std::memory_order_acquire)));
    }
    g_lastLiveMs.store(0u, std::memory_order_release);
}

bool IsLive() noexcept {
    const uint64_t last = g_lastLiveMs.load(std::memory_order_acquire);
    return last != 0u && GetTickCount64() - last <= kLiveMaxAgeMs;
}

void Publish(const Pose& pose) noexcept {
    AcquireSRWLockExclusive(&g_poseLock);
    g_pose = pose;
    g_driving = true;
    ReleaseSRWLockExclusive(&g_poseLock);
}

void Release() noexcept {
    AcquireSRWLockExclusive(&g_poseLock);
    g_driving = false;
    ReleaseSRWLockExclusive(&g_poseLock);
}

} // namespace vc::rage::photo_cam
