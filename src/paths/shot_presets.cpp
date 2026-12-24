// SPDX-License-Identifier: GPL-3.0-or-later
#include "shot_presets.h"

#include "../optics/focal_math.h"

#include <algorithm>
#include <cmath>

namespace s6::paths {

namespace {

constexpr int kNodes = 17;               // 22.5 deg per node on a full orbit
constexpr float kMinSubjectDistM = 0.5f; // a move toward the subject stops here

struct Aim {
    float yaw = 0.0f;
    float pitch = 0.0f;
};

// Yaw 0 looks at +Y, a positive yaw turns toward -X. Straight above or below the target the yaw has no meaning.
Aim AimAt(const float from[3], const float target[3], float fallbackYaw) noexcept {
    const float dx = target[0] - from[0];
    const float dy = target[1] - from[1];
    const float dz = target[2] - from[2];
    const float flat = std::hypot(dx, dy);
    Aim aim{};
    aim.yaw = flat > 0.05f ? optics::RadToDeg(std::atan2(-dx, dy)) : fallbackYaw;
    aim.pitch = optics::RadToDeg(std::atan2(dz, flat));
    return aim;
}

} // namespace

void SetShotStart(Shot& shot, const PathNode& camera, const float* subject) noexcept {
    shot.start = camera;
    shot.hasStart = true;
    const float yaw = optics::DegToRad(camera.yaw);
    const float pitch = optics::DegToRad(camera.pitch);
    const float forward[3]{ -std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch) };
    if (subject != nullptr) {
        const float d[3]{ subject[0] - camera.x, subject[1] - camera.y, subject[2] - camera.z };
        const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float ahead = d[0] * forward[0] + d[1] * forward[1] + d[2] * forward[2];
        if (dist > kMinSubjectDistM && dist < 30.0f && ahead > dist * 0.7071f) {
            std::copy(subject, subject + 3, shot.target);
            return;
        }
    }
    shot.target[0] = camera.x + forward[0] * 5.0f;
    shot.target[1] = camera.y + forward[1] * 5.0f;
    shot.target[2] = camera.z + forward[2] * 5.0f;
}

CameraPath BuildShot(const Shot& shot) {
    CameraPath path{};
    path.name = kShotTypes[static_cast<std::size_t>(shot.type)].uiLabel;
    path.singleMove = true;
    const float duration = std::clamp(shot.durationSec, kMinShotSec, kMaxShotSec);

    if (shot.type == ShotType::Free) {
        path.nodes = { shot.start, shot.end };
        for (PathNode& n : path.nodes) {
            n.durationSec = duration;
            n.easeInOut = shot.ease;
        }
        return path;
    }

    const PathNode& s = shot.start;
    const float start[3]{ s.x, s.y, s.z };
    const float back[3]{ s.x - shot.target[0], s.y - shot.target[1], s.z - shot.target[2] }; // target to camera
    const float dist = (std::max)(std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]), 0.001f);
    const Aim aim0 = AimAt(start, shot.target, s.yaw);
    const float yawOffset = ShortestAngleDeltaDeg(aim0.yaw, s.yaw);
    const float pitchOffset = s.pitch - aim0.pitch;
    const float yaw0 = optics::DegToRad(s.yaw);

    // Distance to the subject at the end of a move toward or away from it.
    const bool toward = shot.type == ShotType::PushIn || shot.type == ShotType::DollyZoomIn;
    float endDist = toward ? (std::max)(dist - shot.distanceM, (std::min)(dist, kMinSubjectDistM)) : dist + shot.distanceM;
    // Size of the subject on screen: 1 / (distance * tan(fov / 2)).
    const bool dollyZoom = shot.type == ShotType::DollyZoomIn || shot.type == ShotType::DollyZoomOut;
    const float size = dist * std::tan(optics::DegToRad(s.vFovDeg) * 0.5f);
    if (dollyZoom) { // stay inside the range of the lens
        endDist = std::clamp(endDist, size / std::tan(optics::DegToRad(optics::kMaxVFovDeg) * 0.5f),
                             size / std::tan(optics::DegToRad(optics::kMinVFovDeg) * 0.5f));
    }

    for (int i = 0; i < kNodes; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(kNodes - 1);
        PathNode n = s;
        n.durationSec = duration / static_cast<float>(kNodes - 1);
        n.easeInOut = shot.ease;
        float side = 0.0f;
        float up = 0.0f;
        switch (shot.type) {
            case ShotType::TruckLeft: side = -shot.distanceM * u; break;
            case ShotType::TruckRight: side = shot.distanceM * u; break;
            case ShotType::CraneUp: up = shot.distanceM * u; break;
            case ShotType::CraneDown: up = -shot.distanceM * u; break;
            case ShotType::OrbitLeft:
            case ShotType::OrbitRight: {
                const float a = optics::DegToRad(shot.type == ShotType::OrbitRight ? shot.angleDeg : -shot.angleDeg) * u;
                n.x = shot.target[0] + back[0] * std::cos(a) - back[1] * std::sin(a);
                n.y = shot.target[1] + back[0] * std::sin(a) + back[1] * std::cos(a);
                break;
            }
            case ShotType::PushIn:
            case ShotType::PullOut:
            case ShotType::DollyZoomIn:
            case ShotType::DollyZoomOut: {
                // A dolly zoom uses a constant ratio per step: the background then changes at an even pace.
                const float d = dollyZoom ? dist * std::pow(endDist / dist, u) : dist + (endDist - dist) * u;
                n.x = shot.target[0] + back[0] * (d / dist);
                n.y = shot.target[1] + back[1] * (d / dist);
                n.z = shot.target[2] + back[2] * (d / dist);
                if (dollyZoom) {
                    n.vFovDeg = optics::ClampVFovDeg(optics::RadToDeg(2.0f * std::atan(size / d)));
                }
                break;
            }
            case ShotType::Free: break;
        }
        n.x += std::cos(yaw0) * side;
        n.y += std::sin(yaw0) * side;
        n.z += up;
        if (i > 0) { // the first node is the camera of the user, untouched
            const float pos[3]{ n.x, n.y, n.z };
            const Aim aim = AimAt(pos, shot.target, path.nodes.back().yaw - yawOffset);
            n.yaw = WrapAngleDeg(aim.yaw + yawOffset);
            n.pitch = std::clamp(aim.pitch + pitchOffset, -89.0f, 89.0f);
        } else {
            n.x = s.x;
            n.y = s.y;
            n.z = s.z;
            n.vFovDeg = s.vFovDeg;
        }
        path.nodes.push_back(n);
    }
    return path;
}

} // namespace s6::paths
