// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Otis_Inf-style Camera Paths ("Dolly Cam") for ShutterSix.
// Supports centripetal Catmull-Rom position splines (alpha = 0.5),
// smooth shortest-arc angular interpolation, per-node optics/grade uniforms,
// player-relative coordinate transforms, deterministic handheld camera shake,
// JSON persistence, and legacy ViceCam waypoint INI import.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace s6::paths {

struct PathNode {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float pitch = 0.0f; // degrees
    float yaw = 0.0f;   // degrees
    float roll = 0.0f;  // degrees
    float vFovDeg = 50.0f;
    bool overrideTimeOfDay = false;
    float timeOfDayHours = 12.0f; // [0, 24)
    float lutIntensity = 1.0f;
    float dofFocusDist = 10.0f;
    float dofAperture = 4.0f;
    float fisheyeStrength = 0.0f;
    float durationSec = 3.0f; // segment duration from this node to the next
    bool easeInOut = true;
};

struct CameraPath {
    std::string name = "Path 1";
    std::vector<PathNode> nodes;
    bool loop = false;
    bool playerRelative = false;
    // The nodes sample one continuous move (see shot_presets.h): it eases as a whole, not node by node, and angles and
    // FOV keep their slope at both ends. Ignored on a loop.
    bool singleMove = false;
    float shakeAmplitude = 0.0f; // meters (rotations scale proportionally)
    float shakeFrequency = 1.0f; // Hz base frequency
};

struct HandheldShakeOffset {
    float posOffset[3]{};
    float rotOffsetDeg[3]{}; // pitch, yaw, roll in degrees
};

struct EvaluatedCameraSample {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float pitch = 0.0f; // degrees
    float yaw = 0.0f;   // degrees
    float roll = 0.0f;  // degrees
    float vFovDeg = 50.0f;
    float focalMm = 25.73f;
    bool overrideTimeOfDay = false;
    float timeOfDayHours = 12.0f;
    float lutIntensity = 1.0f;
    float dofFocusDist = 10.0f;
    float dofAperture = 4.0f;
    float fisheyeStrength = 0.0f;
    float shakePos[3]{};
    float shakeRotDeg[3]{};
    std::size_t segmentIndex = 0;
    float segmentT = 0.0f;
};

// Angle helpers (degrees).
float WrapAngleDeg(float deg) noexcept;
float ShortestAngleDeltaDeg(float fromDeg, float toDeg) noexcept;

// Player-relative transform helpers using RAGE Z-up heading convention:
// yaw/heading = 0 faces +Y (North); +heading rotates CCW toward -X (West).
PathNode WorldToPlayerLocal(const PathNode& worldNode, const float playerPos[3], float playerHeadingRad) noexcept;
PathNode PlayerLocalToWorld(const PathNode& localNode, const float playerPos[3], float playerHeadingRad) noexcept;

// Deterministic multi-octave smooth value-noise handheld camera shake.
HandheldShakeOffset EvaluateHandheldShake(double elapsedSec, float amplitude, float frequency) noexcept;

class PathManager {
public:
    PathManager() = default;

    std::size_t CreatePath(const std::string& name);
    bool DeletePath(std::size_t pathIndex);
    bool RenamePath(std::size_t pathIndex, const std::string& newName);

    const std::vector<CameraPath>& GetPaths() const noexcept { return paths_; }
    std::vector<CameraPath>& GetPathsMutable() noexcept { return paths_; }
    const CameraPath* GetPath(std::size_t pathIndex) const noexcept;
    CameraPath* GetPathMutable(std::size_t pathIndex) noexcept;

    bool AppendNode(std::size_t pathIndex, const PathNode& node);
    bool InsertNode(std::size_t pathIndex, std::size_t nodeIndex, const PathNode& node);
    bool ReplaceNode(std::size_t pathIndex, std::size_t nodeIndex, const PathNode& node);
    bool DeleteNode(std::size_t pathIndex, std::size_t nodeIndex);

    // Import legacy ViceCam INI waypoints ([wp0], [wp1], ...) as a new CameraPath.
    bool ImportLegacyWaypoints(const std::filesystem::path& viceCamWaypointsIni,
                               const std::string& pathName = "Imported Waypoints",
                               float defaultSegmentSec = 3.0f);

    static float TotalDuration(const CameraPath& path) noexcept;

    // Evaluate a path at timeSec using centripetal Catmull-Rom (alpha = 0.5)
    // for position and smooth shortest-arc interpolation for orientation/FOV/uniforms.
    // If path.playerRelative && playerPos != nullptr, transforms the result to world space.
    static EvaluatedCameraSample Evaluate(const CameraPath& path,
                                          double timeSec,
                                          bool applyShake = true,
                                          const float* playerPos = nullptr,
                                          float playerHeadingRad = 0.0f) noexcept;

private:
    std::vector<CameraPath> paths_;
};

// Default persistence path: %LOCALAPPDATA%\ShutterSix\ShutterSixPaths.json
std::filesystem::path GetDefaultPathsJsonPath();

bool LoadPathsJson(const std::filesystem::path& path,
                   std::vector<CameraPath>& outPaths,
                   std::string* errorOut = nullptr);

bool SavePathsJson(const std::filesystem::path& path,
                   const std::vector<CameraPath>& paths,
                   std::string* errorOut = nullptr);

} // namespace s6::paths
