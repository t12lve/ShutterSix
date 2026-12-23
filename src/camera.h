// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RAGE Z-up 6-DoF flight & camera math.
// Camera basis & damped flight integration adapted from CaullenOmdahl/vi-spectator-cam
// (Copyright (c) 2026 CaullenOmdahl - MIT License).

#include "config.h"
#include "optics/focal_math.h"

namespace vc {

inline constexpr float kPi = s6::optics::kPi;
inline constexpr float kMaxPitchDeg = 89.0f;

// One frame of combined KBM + gamepad input, already scaled by sensitivity.
struct CamInput {
    float move[3]{};          // x = strafe right, y = world up, z = forward; each axis in [-1, 1]
    float lookDeg[3]{};       // yaw (+ = turn right), pitch (+ = look down), roll deltas in degrees
    float fovDeltaDeg = 0.0f;
    float wheelNotches = 0.0f; // smooth logarithmic focal-length wheel notches (+ = zoom in / longer mm)
    int speedSteps = 0;       // speed *= speed_step ^ speedSteps
    float speedMul = 1.0f;    // boost / slow (held)
    bool levelFlight = false; // forward ignores the camera tilt, like a drone
    bool reset = false;       // roll -> 0, FOV -> baseline
    bool toggleCam = false;
    bool teleportHere = false;
    bool shutter = false;     // gamepad A shutter trigger (freecam only)
    bool padConnected = false;
};

// RAGE Z-up camera state (rotation order 2: pitch X, roll Y, yaw Z).
// Angles stored in degrees for HUD/UI display and converted to radians when calling RAGE natives.
//   yaw = 0 faces +Y (North), +yaw rotates counter-clockwise toward -X (West).
//   +pitch tilts nose up toward +Z.
struct CamState {
    float pos[3]{};
    float vel[3]{};
    float yaw = 0.0f;             // wrapped (-180, 180]
    float pitch = 0.0f;           // clamped [-89, 89]
    float roll = 0.0f;            // wrapped (-180, 180]
    float fov = 50.0f;            // vertical FOV degrees [s6::optics::kMinVFovDeg..kMaxVFovDeg]
    float baseFov = 50.0f;        // reset target: gameplay FOV at activation
    float nearClip = 0.05f;       // [0.01..5.0] meters
    bool foliageLodPersist = true;
    float speed = 1.0f;           // multiplier [kSpeedMin..kSpeedMax]
};

constexpr float DegToRad(float deg) noexcept {
    return deg * (kPi / 180.0f);
}

constexpr float RadToDeg(float rad) noexcept {
    return rad * (180.0f / kPi);
}

float WrapDeg(float deg) noexcept;
float ClampPitchDeg(float deg) noexcept;

CamState MakeInitialCamState(const Config& cfg) noexcept;

// RAGE Z-up basis vectors (right, world up, forward) for cam.pitch / cam.yaw.
void CameraBasis(const CamState& cam, float right[3], float up[3], float forward[3]) noexcept;

void DampVec3(float current[3], const float target[3], float rate, float dt) noexcept;

// dt is clamped to [0.0001, 0.1] s so a hitch never teleports the camera.
void Integrate(CamState& cam, const CamInput& in, const Config& cfg, float dt) noexcept;

} // namespace vc
