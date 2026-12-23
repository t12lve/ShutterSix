// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from CaullenOmdahl/vi-spectator-cam (src/math.hpp)
// Copyright (c) 2026 CaullenOmdahl - Licensed under the MIT License.

#include "camera.h"

#include <algorithm>
#include <cmath>

namespace vc {

float WrapDeg(float deg) noexcept {
    float a = std::fmod(deg + 180.0f, 360.0f);
    if (a <= 0.0f) {
        a += 360.0f;
    }
    return a - 180.0f;
}

float ClampPitchDeg(float deg) noexcept {
    return std::clamp(deg, -kMaxPitchDeg, kMaxPitchDeg);
}

CamState MakeInitialCamState(const Config& cfg) noexcept {
    CamState cam{};
    cam.fov = std::clamp(cfg.fovDefault, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg);
    cam.baseFov = cam.fov;
    cam.nearClip = std::clamp(cfg.nearClipDefault, 0.01f, 5.0f);
    cam.foliageLodPersist = cfg.foliageLodPersist;
    cam.speed = cfg.speedDefault;
    return cam;
}

void CameraBasis(const CamState& cam, float right[3], float up[3], float forward[3]) noexcept {
    const float pitchRad = DegToRad(cam.pitch);
    const float yawRad = DegToRad(cam.yaw);
    const float cp = std::cos(pitchRad);
    const float sp = std::sin(pitchRad);
    const float cy = std::cos(yawRad);
    const float sy = std::sin(yawRad);

    // RAGE Z-up (yaw=0 -> +Y North, +yaw -> -X West, +pitch -> +Z Up)
    forward[0] = -sy * cp;
    forward[1] = cy * cp;
    forward[2] = sp;

    right[0] = cy;
    right[1] = sy;
    right[2] = 0.0f;

    up[0] = 0.0f;
    up[1] = 0.0f;
    up[2] = 1.0f;
}

void DampVec3(float current[3], const float target[3], float rate, float dt) noexcept {
    if (dt <= 0.0f || rate <= 0.0f) {
        current[0] = target[0];
        current[1] = target[1];
        current[2] = target[2];
        return;
    }
    const float alpha = 1.0f - std::exp(-rate * dt);
    current[0] += (target[0] - current[0]) * alpha;
    current[1] += (target[1] - current[1]) * alpha;
    current[2] += (target[2] - current[2]) * alpha;
}

void Integrate(CamState& cam, const CamInput& in, const Config& cfg, float dt) noexcept {
    dt = std::clamp(dt, 0.0001f, 0.1f);

    cam.speed = std::clamp(
        cam.speed * std::pow(cfg.speedStep, static_cast<float>(in.speedSteps)),
        kSpeedMin,
        kSpeedMax);

    // lookDeg[0] > 0 = turn right (CW, decreasing RAGE yaw)
    // lookDeg[1] > 0 = look down (decreasing RAGE pitch)
    cam.yaw = WrapDeg(cam.yaw - in.lookDeg[0]);
    cam.pitch = ClampPitchDeg(cam.pitch - in.lookDeg[1]);

    const float minFov = (std::max)(s6::optics::kMinVFovDeg, cfg.fovMin);
    const float maxFov = (std::min)(s6::optics::kMaxVFovDeg, cfg.fovMax);

    if (in.reset) {
        cam.roll = 0.0f;
        cam.fov = std::clamp(cam.baseFov, minFov, maxFov);
    } else {
        cam.roll = WrapDeg(cam.roll + in.lookDeg[2]);
        if (in.wheelNotches != 0.0f) {
            const float curMm = s6::optics::VFovDegToFocalMm(cam.fov);
            const float nextMm = s6::optics::SmoothWheelFocalMm(curMm, in.wheelNotches, 0.08f);
            cam.fov = s6::optics::FocalMmToVFovDeg(nextMm);
        }
        cam.fov = std::clamp(cam.fov + in.fovDeltaDeg, minFov, maxFov);
    }

    float right[3]{}, up[3]{}, forward[3]{};
    CamState heading = cam;
    if (in.levelFlight) {
        heading.pitch = 0.0f;
    }
    CameraBasis(heading, right, up, forward);

    float wish[3] = {
        forward[0] * in.move[2] + right[0] * in.move[0] + up[0] * in.move[1],
        forward[1] * in.move[2] + right[1] * in.move[0] + up[1] * in.move[1],
        forward[2] * in.move[2] + right[2] * in.move[0] + up[2] * in.move[1],
    };
    const float lenSq = wish[0] * wish[0] + wish[1] * wish[1] + wish[2] * wish[2];
    if (lenSq > 1.0f) {
        const float inv = 1.0f / std::sqrt(lenSq);
        wish[0] *= inv;
        wish[1] *= inv;
        wish[2] *= inv;
    }

    const float speedMps = cfg.baseSpeed * cam.speed * in.speedMul;
    const float targetVel[3] = {
        wish[0] * speedMps,
        wish[1] * speedMps,
        wish[2] * speedMps,
    };

    DampVec3(cam.vel, targetVel, cfg.moveDamping, dt);
    cam.pos[0] += cam.vel[0] * dt;
    cam.pos[1] += cam.vel[1] * dt;
    cam.pos[2] += cam.vel[2] * dt;
}

} // namespace vc
