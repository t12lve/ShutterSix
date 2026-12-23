// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Drives the game's own Photo Mode director.
// The engine renders Photo Mode through camPhotoModeDirector (vtable 0x63D97E0, hash 0x71B8D27B),
// which can instantiate multiple camera classes depending on the scene (e.g. 0x63D96D0 in normal
// gameplay, 0x63D95C0 with a no-op slot 32 in scripted/interactive scenes). Hooking the director's
// post-effect frame slot (entry 13) covers every Photo Mode camera class, runs after camera/director
// shakers and FOV clamps, and writes only to m_PostEffectFrame (+0x180) without touching m_Frame
// (+0x20), so native framing always returns cleanly on Release()—even for static cameras.

#include "../camera.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace vc::rage::photo_cam {

// Offsets for the image checked by kExpectedImageSize / kExpectedCoffTimestamp (rage_runtime.h).
inline constexpr uint32_t kUpdateRva = 0x007379F0u;           // camPhotoModeDirector::PostUpdateFrame (slot 13)
inline constexpr uint32_t kUpdateSlotRva = 0x063D9848u;       // entry 13 of camPhotoModeDirector vtable (0x63D97E0)
inline constexpr uint32_t kRenderedDirRva = 0x098C14E8u;      // dominant camBaseDirector* currently rendered
inline constexpr uint32_t kRenderedCamRva = 0x098C1580u;      // dominant camBaseCamera* currently rendered
inline constexpr uint32_t kRenderedClassHashRva = 0x098C1590u;// class hash of the rendered camera (diagnostics)
inline constexpr std::array<uint8_t, 19> kUpdatePrologue = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x30u, 0xC5u, 0xF8u, 0x29u, 0x74u, 0x24u,
    0x20u, 0x48u, 0x89u, 0xCEu, 0xE8u, 0xEDu, 0x7Du, 0xC7u, 0x04u,
};

// camPhotoModeDirector fields.
inline constexpr std::size_t kOffDirFrame = 0x20u;            // camFrame m_Frame (engine-owned)
inline constexpr std::size_t kOffDirPostFrame = 0x180u;       // camFrame m_PostEffectFrame (copied to blendedFrame)
inline constexpr std::size_t kOffDirState = 0x258u;           // uint32_t: 1 = active, 3 = inactive
inline constexpr std::size_t kOffDirFlags = 0x434u;           // uint8_t: bit 1 (0x02) = Photo Mode active
inline constexpr uint8_t kDirFlagActive = 0x02u;
inline constexpr uint32_t kDirStateInactive = 3u;

// camFrame layout (shared by camObject + 0x20 and camBaseDirector + 0x20 / + 0x180).
inline constexpr std::size_t kFrameOffRight = 0x00u;
inline constexpr std::size_t kFrameOffForward = 0x10u;
inline constexpr std::size_t kFrameOffUp = 0x20u;
inline constexpr std::size_t kFrameOffPos = 0x30u;            // x,y inside a 32 m tile, z in meters, w = int16 tile x,y
inline constexpr std::size_t kFrameOffFov = 0x50u;
inline constexpr std::size_t kFrameOffNear = 0x54u;

// Camera object frame fields (camObject + 0x20 + camFrame offset).
inline constexpr std::size_t kOffRight = kOffDirFrame + kFrameOffRight;
inline constexpr std::size_t kOffForward = kOffDirFrame + kFrameOffForward;
inline constexpr std::size_t kOffUp = kOffDirFrame + kFrameOffUp;
inline constexpr std::size_t kOffPos = kOffDirFrame + kFrameOffPos;
inline constexpr std::size_t kOffFov = kOffDirFrame + kFrameOffFov;
inline constexpr std::size_t kOffNear = kOffDirFrame + kFrameOffNear;
inline constexpr std::size_t kFrameBytes = 0x78u;

struct Pose {
    float right[3]{};
    float forward[3]{};
    float up[3]{};
    float pos[3]{};
    float fovDeg = 50.0f;
    float nearClip = 0.05f;
};

struct Stats {
    bool installed = false;
    bool slotIntact = false;
    bool live = false;
    uint64_t totalCalls = 0u;
    uint64_t liveCalls = 0u;
    uint32_t lastCamClassHash = 0u;
};

Pose MakePose(const CamState& cam) noexcept;
void WriteFrame(uint8_t* frame, const Pose& pose) noexcept;
void WritePose(uint8_t* camObject, const Pose& pose) noexcept;

// Redirects the director update slot. Changes nothing unless both the slot and the function match exactly.
bool Install(uint64_t imageBase) noexcept;
bool Installed() noexcept;
void Uninstall() noexcept;

// True while the engine updates and renders its Photo Mode director (any Photo Mode camera class).
bool IsLive() noexcept;
Stats GetStats() noexcept;

void Publish(const Pose& pose) noexcept;  // starts or continues driving
void Release() noexcept;                  // hands the camera back to the game

} // namespace vc::rage::photo_cam
