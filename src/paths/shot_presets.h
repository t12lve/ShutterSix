// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Ready-made camera shots: the user frames the start (and the end for a free move), ShutterSix builds the path.

#include "spline_path.h"

#include <array>
#include <optional>
#include <string_view>

namespace s6::paths {

enum class ShotType : int {
    Free = 0,
    PushIn,
    PullOut,
    TruckLeft,
    TruckRight,
    CraneUp,
    CraneDown,
    OrbitLeft,
    OrbitRight,
    DollyZoomIn,
    DollyZoomOut,
};

struct ShotTypeInfo {
    const char* uiLabel;
    const char* id; // MCP name
};

// Same order as ShotType.
inline constexpr std::array<ShotTypeInfo, 11> kShotTypes = {{
    { "Free A > B",     "free" },
    { "Push In",        "push_in" },
    { "Pull Out",       "pull_out" },
    { "Truck Left",     "truck_left" },
    { "Truck Right",    "truck_right" },
    { "Crane Up",       "crane_up" },
    { "Crane Down",     "crane_down" },
    { "Orbit Left",     "orbit_left" },
    { "Orbit Right",    "orbit_right" },
    { "Dolly Zoom In",  "dolly_zoom_in" },
    { "Dolly Zoom Out", "dolly_zoom_out" },
}};
inline constexpr int kShotTypeCount = static_cast<int>(kShotTypes.size());

inline std::optional<ShotType> FindShotType(std::string_view id) noexcept {
    for (int i = 0; i < kShotTypeCount; ++i) {
        if (id == kShotTypes[static_cast<std::size_t>(i)].id) return static_cast<ShotType>(i);
    }
    return std::nullopt;
}

inline constexpr bool IsOrbit(ShotType type) noexcept {
    return type == ShotType::OrbitLeft || type == ShotType::OrbitRight;
}

inline constexpr float kMinShotSec = 1.0f;
inline constexpr float kMaxShotSec = 60.0f;
inline constexpr float kMaxShotDistanceM = 20.0f;

struct Shot {
    ShotType type = ShotType::PushIn;
    float distanceM = 2.0f;  // every type but Free and the orbits
    float angleDeg = 60.0f;  // orbits
    float durationSec = 6.0f;
    bool ease = true;        // soft start and stop of the whole shot
    bool hasStart = false;
    bool hasEnd = false;     // Free only
    PathNode start{};
    PathNode end{};
    float target[3]{};       // what the camera turns around or moves toward
};

inline bool ShotReady(const Shot& shot) noexcept {
    return shot.hasStart && (shot.type != ShotType::Free || shot.hasEnd);
}

// Stores the start camera and picks the target: `subject` when the camera looks at it from less than 30 m, else a
// point 5 m ahead. Pass nullptr when there is no subject.
void SetShotStart(Shot& shot, const PathNode& camera, const float* subject) noexcept;

// Needs ShotReady(shot). The first node is always exactly shot.start.
CameraPath BuildShot(const Shot& shot);

} // namespace s6::paths
