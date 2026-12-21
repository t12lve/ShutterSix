// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure C++20 RAGE Z-up camera framing and polar-orbit geometry helpers for ShutterSix MCP.
// Zero Win32/RAGE runtime dependencies so all math is exhaustively unit-tested via ctest.
//
// RAGE Z-up coordinate convention (matches src/camera.cpp & src/rage/photo_cam.cpp):
//   yaw = 0 deg   -> forward = ( 0, +1,  0)  [+Y North], right = (+1,  0, 0) [+X East]
//   yaw = +90 deg -> forward = (-1,  0,  0)  [-X West],  right = ( 0, +1, 0) [+Y North]
//   pitch > 0 deg -> tilts nose upward toward +Z.

#include "../camera.h"
#include "../optics/focal_math.h"

#include <algorithm>
#include <cmath>

namespace s6::mcp {

struct CameraPoseResult {
    float pos[3]{};
    float pitchDeg = 0.0f;
    float yawDeg = 0.0f;
    float rollDeg = 0.0f;
    float vFovDeg = 50.0f;
    float focalMm = 25.73f;
    float nearClip = 0.05f;
};

struct OrbitFrameRequest {
    float subjectPos[3]{};
    float subjectHeadingRad = 0.0f; // Subject forward heading in radians (RAGE ped heading)
    float azimuthDeg = 0.0f;        // 0 = in front of subject, +90 = subject's right, -90 = left, 180 = behind
    float elevationDeg = 0.0f;      // [-85..+85] + = camera higher looking down, - = low angle looking up
    float distanceM = 3.0f;         // Distance from target point in meters [0.25..500]
    float heightOffsetM = 0.55f;    // Vertical aim offset added to subjectPos.z (e.g. +0.55m chest/eye for ped)
    float vFovDeg = 27.0f;          // Vertical FOV degrees (e.g. 27.0 ~ 50mm full-frame)
    float aspectRatio = 16.0f / 9.0f;
    float ruleOfThirdsX = 0.0f;     // [-0.8..+0.8] -0.333 places subject on left third, +0.333 on right third
    float ruleOfThirdsY = 0.0f;     // [-0.8..+0.8] +0.20 places subject higher in frame, -0.20 leaves more sky
    float rollDeg = 0.0f;           // Dutch angle degrees
    float nearClip = 0.05f;
};

// Computes RAGE pitch and yaw (degrees) to look directly from camPos to targetPos.
inline void ComputeLookAt(const float camPos[3],
                          const float targetPos[3],
                          float& outPitchDeg,
                          float& outYawDeg) noexcept {
    const float dx = targetPos[0] - camPos[0];
    const float dy = targetPos[1] - camPos[1];
    const float dz = targetPos[2] - camPos[2];
    const float horiz = std::hypot(dx, dy);
    if (horiz < 1e-6f && std::fabs(dz) < 1e-6f) {
        outPitchDeg = 0.0f;
        outYawDeg = 0.0f;
        return;
    }
    outPitchDeg = vc::ClampPitchDeg(vc::RadToDeg(std::atan2(dz, horiz)));
    outYawDeg = (horiz >= 1e-6f) ? vc::WrapDeg(vc::RadToDeg(std::atan2(-dx, dy))) : 0.0f;
}

// Computes a complete camera pose orbiting a subject with optional rule-of-thirds framing offsets.
inline CameraPoseResult ComputeOrbitPose(const OrbitFrameRequest& req) noexcept {
    CameraPoseResult out{};
    const float dist = std::clamp(std::isfinite(req.distanceM) ? req.distanceM : 3.0f, 0.25f, 500.0f);
    const float elevDeg = std::clamp(std::isfinite(req.elevationDeg) ? req.elevationDeg : 0.0f, -85.0f, 85.0f);
    const float azDeg = std::isfinite(req.azimuthDeg) ? req.azimuthDeg : 0.0f;
    const float vFov = std::clamp(
        std::isfinite(req.vFovDeg) ? req.vFovDeg : 27.0f,
        s6::optics::kMinVFovDeg,
        s6::optics::kMaxVFovDeg);
    const float aspect = std::clamp(std::isfinite(req.aspectRatio) ? req.aspectRatio : (16.0f / 9.0f), 0.35f, 4.0f);
    const float heading = std::isfinite(req.subjectHeadingRad) ? req.subjectHeadingRad : 0.0f;

    // Subject's horizontal basis in RAGE Z-up (matches light_rig.cpp ResolveLightTransform).
    const float sh = std::sin(heading);
    const float ch = std::cos(heading);
    const float subjFwd[2] = { -sh, ch };
    const float subjRight[2] = { ch, sh };

    const float azRad = vc::DegToRad(azDeg);
    const float elRad = vc::DegToRad(elevDeg);
    const float cosAz = std::cos(azRad);
    const float sinAz = std::sin(azRad);
    const float horizDist = dist * std::cos(elRad);

    // Direction from target toward camera in XY plane.
    const float dirX = subjFwd[0] * cosAz + subjRight[0] * sinAz;
    const float dirY = subjFwd[1] * cosAz + subjRight[1] * sinAz;

    const float target[3] = {
        req.subjectPos[0],
        req.subjectPos[1],
        req.subjectPos[2] + (std::isfinite(req.heightOffsetM) ? req.heightOffsetM : 0.0f),
    };

    out.pos[0] = target[0] + dirX * horizDist;
    out.pos[1] = target[1] + dirY * horizDist;
    out.pos[2] = target[2] + dist * std::sin(elRad);

    float pitch = 0.0f;
    float yaw = 0.0f;
    ComputeLookAt(out.pos, target, pitch, yaw);

    // Apply rule-of-thirds angular aim shift so the subject lands at (ruleOfThirdsX, ruleOfThirdsY).
    const float rx = std::clamp(std::isfinite(req.ruleOfThirdsX) ? req.ruleOfThirdsX : 0.0f, -0.8f, 0.8f);
    const float ry = std::clamp(std::isfinite(req.ruleOfThirdsY) ? req.ruleOfThirdsY : 0.0f, -0.8f, 0.8f);
    if (std::fabs(rx) > 1e-5f || std::fabs(ry) > 1e-5f) {
        const float halfVFovRad = vc::DegToRad(vFov * 0.5f);
        const float tanHalfV = std::tan(halfVFovRad);
        const float tanHalfH = tanHalfV * aspect;
        // Positive rx -> subject on RIGHT of frame -> aim camera slightly LEFT (+yaw).
        const float yawShiftDeg = vc::RadToDeg(std::atan(rx * tanHalfH));
        // Positive ry -> subject HIGHER in frame -> aim camera slightly DOWN (-pitch).
        const float pitchShiftDeg = -vc::RadToDeg(std::atan(ry * tanHalfV));
        yaw = vc::WrapDeg(yaw + yawShiftDeg);
        pitch = vc::ClampPitchDeg(pitch + pitchShiftDeg);
    }

    out.pitchDeg = pitch;
    out.yawDeg = yaw;
    out.rollDeg = vc::WrapDeg(std::isfinite(req.rollDeg) ? req.rollDeg : 0.0f);
    out.vFovDeg = vFov;
    out.focalMm = s6::optics::VFovDegToFocalMm(vFov);
    out.nearClip = std::clamp(std::isfinite(req.nearClip) ? req.nearClip : 0.05f, 0.01f, 5.0f);
    return out;
}

// Moves an existing camera pose in camera-relative meters (forward, right, world up) + angle/focal deltas.
inline CameraPoseResult ComputeRelativeMove(const vc::CamState& cur,
                                            float forwardM,
                                            float rightM,
                                            float upM,
                                            float deltaPitchDeg,
                                            float deltaYawDeg,
                                            float deltaRollDeg,
                                            float deltaFocalMm) noexcept {
    float right[3]{}, up[3]{}, fwd[3]{};
    vc::CameraBasis(cur, right, up, fwd);

    CameraPoseResult out{};
    out.pos[0] = cur.pos[0] + fwd[0] * forwardM + right[0] * rightM + up[0] * upM;
    out.pos[1] = cur.pos[1] + fwd[1] * forwardM + right[1] * rightM + up[1] * upM;
    out.pos[2] = cur.pos[2] + fwd[2] * forwardM + right[2] * rightM + up[2] * upM;
    out.pitchDeg = vc::ClampPitchDeg(cur.pitch + deltaPitchDeg);
    out.yawDeg = vc::WrapDeg(cur.yaw + deltaYawDeg);
    out.rollDeg = vc::WrapDeg(cur.roll + deltaRollDeg);

    if (std::fabs(deltaFocalMm) > 1e-4f) {
        const float nextMm = std::clamp(
            s6::optics::VFovDegToFocalMm(cur.fov) + deltaFocalMm,
            s6::optics::kApproxMinFocalMm,
            s6::optics::kApproxMaxFocalMm);
        out.vFovDeg = s6::optics::FocalMmToVFovDeg(nextMm);
    } else {
        out.vFovDeg = cur.fov;
    }
    out.focalMm = s6::optics::VFovDegToFocalMm(out.vFovDeg);
    out.nearClip = cur.nearClip;
    return out;
}

} // namespace s6::mcp
