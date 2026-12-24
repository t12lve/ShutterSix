// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A saved scene: camera, sky, look and lights, with the place and heading of the character when it was saved.

#include "../lights/light_rig.h"
#include "../paths/spline_path.h"
#include "stage.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace s6::world {

inline constexpr std::size_t kMaxScenes = 32; // size of a list in the drawer (s6::drawer::kMaxNames)

// A ped of the studio. The names are those of the MCP commands (kPedModels, kPoses, kFaces).
struct SceneActor {
    std::string model;
    float pos[3]{};
    float headingRad = 0.0f;
    std::string pose = "none";
    std::string face = "none";
};

struct Scene {
    std::string name = "Scene";

    // Where the character stood. Without it a scene can only load at its origin.
    bool hasPlayer = false;
    float playerPos[3]{};
    float playerHeadingRad = 0.0f;
    std::string playerPose = "none";
    std::string playerFace = "none";
    std::vector<SceneActor> cast;

    s6::paths::PathNode camera{}; // position, angles and FOV only

    // Sky. The names are those of the MCP commands, never list positions.
    float timeOfDayHours = 12.0f;
    float timeCycleSpeed = 0.0f;
    std::string weather = "game";
    float wetness = -1.0f; // < 0 = the game decides
    float puddles = -1.0f;

    // Look
    std::string photoFilter = "off";
    float photoFilterStrength = 1.0f;
    int fisheyeMode = 0;
    float fisheyeStrength = 0.0f;
    bool fisheyeCircular = false;
    float fisheyeChromatic = 0.0f;
    bool dofEnabled = false;
    float dofFocusDist = 0.1f;
    float dofAperture = 2.8f;
    float dofFocusUv[2]{ 0.5f, 0.5f };
    std::string lut;
    float lutIntensity = 1.0f;
    float grain = 0.0f;
    float vignette = 0.0f;

    s6::lights::LightRig rig{};
    s6::stage::Stage stage{}; // walls and volumes of ShutterSix Stage
};

// The same scene around a character that stands elsewhere: moves and turns the camera, the cast, the
// world lights and the stage.
Scene MoveSceneTo(const Scene& scene, const float playerPos[3], float playerHeadingRad);

// `wanted`, or "wanted 2", "wanted 3"... when a scene has that name already.
std::string UniqueSceneName(const std::vector<Scene>& scenes, const std::string& wanted);

// %LOCALAPPDATA%\ShutterSix\ShutterSixScenes.json
std::filesystem::path GetDefaultScenesJsonPath();

// A missing file gives an empty list. On a file that cannot be read it returns false: do not save over it.
bool LoadScenesJson(const std::filesystem::path& path, std::vector<Scene>& outScenes, std::string* errorOut = nullptr);
bool SaveScenesJson(const std::filesystem::path& path, const std::vector<Scene>& scenes, std::string* errorOut = nullptr);

} // namespace s6::world
