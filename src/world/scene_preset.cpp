// SPDX-License-Identifier: GPL-3.0-or-later
#include "scene_preset.h"

#include "../optics/focal_math.h"
#include "situations.h"

#include <Windows.h>

#include <algorithm>
#include <fstream>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::world {

namespace {

using json = nlohmann::json;

template <size_t N>
void ReadFloats(const json& j, const char* key, float (&out)[N]) {
    if (j.contains(key)) {
        for (size_t i = 0; i < N; ++i) {
            out[i] = j.at(key).at(i).get<float>();
        }
    }
}

json SceneToJson(const Scene& s) {
    json j{
        { "name", s.name },
        { "camera", {
            { "pos", { s.camera.x, s.camera.y, s.camera.z } },
            { "pitch", s.camera.pitch },
            { "yaw", s.camera.yaw },
            { "roll", s.camera.roll },
            { "vFovDeg", s.camera.vFovDeg },
        } },
        { "sky", {
            { "timeOfDayHours", s.timeOfDayHours },
            { "timeCycleSpeed", s.timeCycleSpeed },
            { "weather", s.weather },
            { "wetness", s.wetness },
            { "puddles", s.puddles },
            { "headlights", s.headlights },
        } },
        { "look", {
            { "photoFilter", s.photoFilter },
            { "photoFilterStrength", s.photoFilterStrength },
            { "fisheyeMode", s.fisheyeMode },
            { "fisheyeStrength", s.fisheyeStrength },
            { "fisheyeCircular", s.fisheyeCircular },
            { "fisheyeChromatic", s.fisheyeChromatic },
            { "dofEnabled", s.dofEnabled },
            { "dofFocusDist", s.dofFocusDist },
            { "dofAperture", s.dofAperture },
            { "dofFocusUv", { s.dofFocusUv[0], s.dofFocusUv[1] } },
            { "lut", s.lut },
            { "lutIntensity", s.lutIntensity },
            { "grain", s.grain },
            { "vignette", s.vignette },
        } },
        { "lightRig", json::parse(s6::lights::RigToJsonText(s.rig)) },
        { "stage", json::parse(s6::stage::ToJsonText(s.stage)) },
    };
    if (s.hasPlayer) {
        j["player"] = { { "pos", { s.playerPos[0], s.playerPos[1], s.playerPos[2] } }, { "headingRad", s.playerHeadingRad },
                        { "pose", s.playerPose }, { "face", s.playerFace }, { "marks", s.playerMarks },
                        { "right_hand", s.playerRightHand }, { "left_hand", s.playerLeftHand } };
        j["cast"] = json::array();
        for (const SceneActor& a : s.cast) {
            j["cast"].push_back({ { "model", a.model }, { "pos", { a.pos[0], a.pos[1], a.pos[2] } },
                                  { "headingRad", a.headingRad }, { "pose", a.pose }, { "face", a.face },
                                  { "marks", a.marks }, { "right_hand", a.rightHand }, { "left_hand", a.leftHand } });
        }
    }
    return j;
}

Scene SceneFromJson(const json& j) {
    Scene s{};
    s.name = j.value("name", s.name);

    const json& cam = j.at("camera"); // a scene without a camera is not a scene
    float pos[3]{};
    ReadFloats(cam, "pos", pos);
    s.camera.x = pos[0];
    s.camera.y = pos[1];
    s.camera.z = pos[2];
    s.camera.pitch = cam.value("pitch", 0.0f);
    s.camera.yaw = cam.value("yaw", 0.0f);
    s.camera.roll = cam.value("roll", 0.0f);
    s.camera.vFovDeg = s6::optics::ClampVFovDeg(cam.value("vFovDeg", 50.0f));

    const json none = json::object();
    const json& sky = j.contains("sky") ? j.at("sky") : none;
    s.timeOfDayHours = sky.value("timeOfDayHours", s.timeOfDayHours);
    s.timeCycleSpeed = sky.value("timeCycleSpeed", s.timeCycleSpeed);
    s.weather = sky.value("weather", s.weather);
    s.wetness = sky.value("wetness", s.wetness);
    s.puddles = sky.value("puddles", s.puddles);
    s.headlights = sky.value("headlights", s.headlights);

    const json& look = j.contains("look") ? j.at("look") : none;
    s.photoFilter = look.value("photoFilter", s.photoFilter);
    s.photoFilterStrength = look.value("photoFilterStrength", s.photoFilterStrength);
    s.fisheyeMode = std::clamp(look.value("fisheyeMode", s.fisheyeMode), 0, 3);
    s.fisheyeStrength = look.value("fisheyeStrength", s.fisheyeStrength);
    s.fisheyeCircular = look.value("fisheyeCircular", s.fisheyeCircular);
    s.fisheyeChromatic = look.value("fisheyeChromatic", s.fisheyeChromatic);
    s.dofEnabled = look.value("dofEnabled", s.dofEnabled);
    s.dofFocusDist = look.value("dofFocusDist", s.dofFocusDist);
    s.dofAperture = look.value("dofAperture", s.dofAperture);
    ReadFloats(look, "dofFocusUv", s.dofFocusUv);
    s.lut = look.value("lut", s.lut);
    s.lutIntensity = look.value("lutIntensity", s.lutIntensity);
    s.grain = look.value("grain", s.grain);
    s.vignette = look.value("vignette", s.vignette);

    if (j.contains("lightRig")) {
        s.rig = s6::lights::RigFromJsonText(j.at("lightRig").dump());
    }
    if (j.contains("stage")) {
        s.stage = s6::stage::FromJsonText(j.at("stage").dump());
    }
    if (j.contains("player")) {
        s.hasPlayer = true;
        ReadFloats(j.at("player"), "pos", s.playerPos);
        s.playerHeadingRad = j.at("player").value("headingRad", 0.0f);
        s.playerPose = j.at("player").value("pose", s.playerPose);
        s.playerFace = j.at("player").value("face", s.playerFace);
        s.playerMarks = j.at("player").value("marks", s.playerMarks);
        s.playerRightHand = j.at("player").value("right_hand", s.playerRightHand);
        s.playerLeftHand = j.at("player").value("left_hand", s.playerLeftHand);
        for (const json& ja : j.value("cast", json::array())) {
            SceneActor a{};
            a.model = ja.value("model", a.model);
            ReadFloats(ja, "pos", a.pos);
            a.headingRad = ja.value("headingRad", a.headingRad);
            a.pose = ja.value("pose", a.pose);
            a.face = ja.value("face", a.face);
            a.marks = ja.value("marks", a.marks);
            a.rightHand = ja.value("right_hand", a.rightHand);
            a.leftHand = ja.value("left_hand", a.leftHand);
            s.cast.push_back(std::move(a));
        }
    }
    return s;
}

} // namespace

Scene MoveSceneTo(const Scene& scene, const float playerPos[3], float playerHeadingRad) {
    using namespace s6::paths;
    Scene out = scene;
    if (!scene.hasPlayer) {
        return out;
    }
    const auto move = [&](const PathNode& node) {
        return PlayerLocalToWorld(WorldToPlayerLocal(node, scene.playerPos, scene.playerHeadingRad), playerPos, playerHeadingRad);
    };
    const auto movePos = [&](float (&pos)[3], float yawDeg) { // returns the new yaw
        PathNode node{};
        node.x = pos[0];
        node.y = pos[1];
        node.z = pos[2];
        node.yaw = yawDeg;
        node = move(node);
        pos[0] = node.x;
        pos[1] = node.y;
        pos[2] = node.z;
        return node.yaw;
    };
    out.camera = move(scene.camera);
    for (s6::lights::StudioLight& light : out.rig.lights) {
        if (light.attachMode != s6::lights::LightAttachMode::World) {
            continue; // follows the camera or the character already
        }
        light.dirYawDeg = movePos(light.pos, light.dirYawDeg);
    }
    for (SceneActor& actor : out.cast) {
        actor.headingRad = s6::optics::DegToRad(movePos(actor.pos, s6::optics::RadToDeg(actor.headingRad)));
    }
    s6::stage::MoveStage(out.stage, scene.playerPos, scene.playerHeadingRad, playerPos, playerHeadingRad);
    std::copy(playerPos, playerPos + 3, out.playerPos);
    out.playerHeadingRad = playerHeadingRad;
    return out;
}

void ApplySituation(const Situation& situation, Scene& scene) {
    scene.hasPlayer = true;
    scene.playerPos[0] = scene.playerPos[1] = scene.playerPos[2] = 0.0f;
    scene.playerHeadingRad = 0.0f;
    scene.playerPose = situation.pose;
    scene.playerFace = situation.face;
    scene.camera = {};
    scene.camera.x = situation.camera[0];
    scene.camera.y = situation.camera[1];
    scene.camera.z = situation.camera[2];
    scene.camera.pitch = situation.pitch;
    scene.camera.yaw = situation.yaw;
    scene.camera.vFovDeg = situation.vFovDeg;
    scene.timeOfDayHours = situation.hour;
    scene.timeCycleSpeed = 0.0f;
    scene.weather = situation.weather;
    scene.cast.clear();
    for (const SituationActor& a : situation.cast) {
        if (a.model) {
            scene.cast.push_back({ a.model, { a.x, a.y, 0.0f }, s6::optics::DegToRad(a.headingDeg), a.pose, a.face, {}, "none", "none" });
        }
    }
    scene.rig = {};
    for (const SituationLight& l : situation.lights) {
        if (l.intensity <= 0.0f) {
            continue;
        }
        s6::lights::StudioLight light{};
        light.name = "Stage " + std::to_string(scene.rig.lights.size() + 1);
        light.pos[0] = l.x;
        light.pos[1] = l.y;
        light.pos[2] = l.z;
        light.useKelvin = false;
        light.rgb[0] = l.r;
        light.rgb[1] = l.g;
        light.rgb[2] = l.b;
        light.intensity = l.intensity;
        light.range = l.range;
        scene.rig.lights.push_back(std::move(light));
    }
}

std::string UniqueSceneName(const std::vector<Scene>& scenes, const std::string& wanted) {
    const std::string base = wanted.empty() ? "Scene" : wanted;
    std::string name = base;
    const auto taken = [&] {
        return std::any_of(scenes.begin(), scenes.end(), [&](const Scene& s) { return s.name == name; });
    };
    for (int i = 2; taken(); ++i) {
        name = base + " " + std::to_string(i);
    }
    return name;
}

std::filesystem::path GetDefaultScenesJsonPath() {
    return s6::paths::GetDefaultPathsJsonPath().parent_path() / L"ShutterSixScenes.json";
}

bool LoadScenesJson(const std::filesystem::path& path, std::vector<Scene>& outScenes, std::string* errorOut) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && !ec) {
        outScenes.clear();
        return true;
    }
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            if (errorOut) *errorOut = "Failed to open the scenes file.";
            return false;
        }
        std::vector<Scene> loaded;
        const json root = json::parse(f);
        for (const json& j : root.at("scenes")) {
            loaded.push_back(SceneFromJson(j));
        }
        outScenes = std::move(loaded);
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

bool SaveScenesJson(const std::filesystem::path& path, const std::vector<Scene>& scenes, std::string* errorOut) {
    try {
        json root;
        root["schemaVersion"] = 1;
        root["scenes"] = json::array();
        for (const Scene& s : scenes) {
            root["scenes"].push_back(SceneToJson(s));
        }
        const std::string body = root.dump(2);

        std::filesystem::create_directories(path.parent_path());
        const std::filesystem::path tmp = path.wstring() + L".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f.write(body.data(), static_cast<std::streamsize>(body.size()));
            f.close();
            if (!f) {
                if (errorOut) *errorOut = "Failed to write the temporary scenes file.";
                return false;
            }
        }
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
            if (errorOut) *errorOut = "Failed to replace the scenes file.";
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

} // namespace s6::world
