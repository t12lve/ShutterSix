// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Drives the game's own Photo Mode camera.
// The engine renders that camera instead of any scripted one, and its per-frame update recomputes the pose
// from private fields, so SET_CAM_* natives cannot move it. We redirect its virtual update slot, let the
// original run, then write our pose over the frame it produced. When we stop, the native pose returns.

#include "../camera.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace vc::rage::photo_cam {

// Offsets for the image checked by kExpectedImageSize / kExpectedCoffTimestamp (rage_runtime.h).
inline constexpr uint32_t kUpdateRva = 0x03222D50u;
inline constexpr uint32_t kUpdateSlotRva = 0x063D97D0u;   // entry 32 of the Photo Mode camera vtable
inline constexpr uint32_t kRenderedCamRva = 0x098C1580u;  // camera object the engine currently renders
inline constexpr std::array<uint8_t, 17> kUpdatePrologue = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x54u, 0x56u, 0x57u, 0x55u,
    0x53u, 0x48u, 0x81u, 0xECu, 0x30u, 0x01u, 0x00u, 0x00u,
};

// Camera object frame fields.
inline constexpr std::size_t kOffRight = 0x20u;
inline constexpr std::size_t kOffForward = 0x30u;
inline constexpr std::size_t kOffUp = 0x40u;
inline constexpr std::size_t kOffPos = 0x50u;   // x,y inside a 32 m tile, z in meters, w = int16 tile x,y
inline constexpr std::size_t kOffFov = 0x70u;
inline constexpr std::size_t kOffNear = 0x74u;
inline constexpr std::size_t kFrameBytes = 0x78u;

struct Pose {
    float right[3]{};
    float forward[3]{};
    float up[3]{};
    float pos[3]{};
    float fovDeg = 50.0f;
    float nearClip = 0.05f;
};

Pose MakePose(const CamState& cam) noexcept;
void WritePose(uint8_t* camObject, const Pose& pose) noexcept;

// Redirects the update slot. Changes nothing unless both the slot and the function match exactly.
bool Install(uint64_t imageBase) noexcept;
bool Installed() noexcept;
void Uninstall() noexcept;

// True while the engine updates and renders its Photo Mode camera.
bool IsLive() noexcept;

void Publish(const Pose& pose) noexcept;  // starts or continues driving
void Release() noexcept;                  // hands the camera back to the game

} // namespace vc::rage::photo_cam
