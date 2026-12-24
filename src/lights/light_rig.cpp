// SPDX-License-Identifier: GPL-3.0-or-later
#include "light_rig.h"

#include "../optics/focal_math.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <fstream>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::lights {

namespace {

using json = nlohmann::json;

float SrgbChannelToLinear(float c) noexcept {
    const float v = std::clamp(c, 0.0f, 1.0f);
    if (v <= 0.04045f) {
        return v / 12.92f;
    }
    return std::pow((v + 0.055f) / 1.055f, 2.4f);
}

void DirFromPitchYawDeg(float pitchDeg, float yawDeg, float outDir[3]) noexcept {
    const float p = optics::DegToRad(std::clamp(pitchDeg, -89.9f, 89.9f));
    const float y = optics::DegToRad(yawDeg);
    const float cp = std::cos(p);
    // RAGE Z-up: yaw=0 faces +Y, +yaw rotates CCW toward -X, +pitch tilts up toward +Z.
    outDir[0] = -std::sin(y) * cp;
    outDir[1] = std::cos(y) * cp;
    outDir[2] = std::sin(p);
}

void RotateOffsetByYawPitch(const float offset[3], float pitchDeg, float yawDeg, float out[3]) noexcept {
    const float p = optics::DegToRad(pitchDeg);
    const float y = optics::DegToRad(yawDeg);
    const float cp = std::cos(p);
    const float sp = std::sin(p);
    const float cy = std::cos(y);
    const float sy = std::sin(y);

    // Local X = right, Y = forward, Z = up.
    const float right[3] = {cy, sy, 0.0f};
    const float fwd[3] = {-sy * cp, cy * cp, sp};
    const float up[3] = {sy * sp, -cy * sp, cp};

    for (int i = 0; i < 3; ++i) {
        out[i] = offset[0] * right[i] + offset[1] * fwd[i] + offset[2] * up[i];
    }
}

StudioLight LightFromJson(const json& j) {
    StudioLight l{};
    l.name = j.value("name", "Light");
    l.enabled = j.value("enabled", true);
    l.type = (j.value("type", 0) == 1) ? LightType::Spot : LightType::Point;
    const int attach = j.value("attachMode", 0);
    if (attach == 1) {
        l.attachMode = LightAttachMode::CameraRelative;
    } else if (attach == 2) {
        l.attachMode = LightAttachMode::SubjectRelative;
    } else {
        l.attachMode = LightAttachMode::World;
    }
    if (j.contains("pos") && j["pos"].is_array() && j["pos"].size() >= 3) {
        l.pos[0] = j["pos"][0].get<float>();
        l.pos[1] = j["pos"][1].get<float>();
        l.pos[2] = j["pos"][2].get<float>();
    }
    l.dirPitchDeg = j.value("dirPitchDeg", -25.0f);
    l.dirYawDeg = j.value("dirYawDeg", 0.0f);
    l.useKelvin = j.value("useKelvin", true);
    l.kelvin = std::clamp(j.value("kelvin", 5600.0f), 1800.0f, 12000.0f);
    if (j.contains("rgb") && j["rgb"].is_array() && j["rgb"].size() >= 3) {
        l.rgb[0] = std::clamp(j["rgb"][0].get<float>(), 0.0f, 1.0f);
        l.rgb[1] = std::clamp(j["rgb"][1].get<float>(), 0.0f, 1.0f);
        l.rgb[2] = std::clamp(j["rgb"][2].get<float>(), 0.0f, 1.0f);
    }
    l.intensity = (std::max)(j.value("intensity", 1.0f), 0.0f);
    l.range = (std::max)(j.value("range", 10.0f), 0.1f);
    l.innerConeDeg = std::clamp(j.value("innerConeDeg", 18.0f), 1.0f, 89.0f);
    l.outerConeDeg = std::clamp(j.value("outerConeDeg", 35.0f), l.innerConeDeg, 89.5f);
    l.castShadows = j.value("castShadows", false);
    return l;
}

json LightToJson(const StudioLight& l) {
    return json{
        {"name", l.name},
        {"enabled", l.enabled},
        {"type", static_cast<int>(l.type)},
        {"attachMode", static_cast<int>(l.attachMode)},
        {"pos", {l.pos[0], l.pos[1], l.pos[2]}},
        {"dirPitchDeg", l.dirPitchDeg},
        {"dirYawDeg", l.dirYawDeg},
        {"useKelvin", l.useKelvin},
        {"kelvin", std::clamp(l.kelvin, 1800.0f, 12000.0f)},
        {"rgb", {l.rgb[0], l.rgb[1], l.rgb[2]}},
        {"intensity", l.intensity},
        {"range", l.range},
        {"innerConeDeg", l.innerConeDeg},
        {"outerConeDeg", l.outerConeDeg},
        {"castShadows", l.castShadows}
    };
}

json RigToJson(const LightRig& rig) {
    json lightsJson = json::array();
    for (const auto& l : rig.lights) {
        lightsJson.push_back(LightToJson(l));
    }
    return json{
        {"name", rig.name},
        {"dimAmbient", rig.dimAmbient},
        {"ambientDimAmount", rig.ambientDimAmount},
        {"lights", std::move(lightsJson)}
    };
}

LightRig RigFromJson(const json& rj) {
    LightRig rig{};
    rig.name = rj.value("name", "Rig");
    rig.dimAmbient = rj.value("dimAmbient", false);
    rig.ambientDimAmount = std::clamp(rj.value("ambientDimAmount", 0.5f), 0.0f, 1.0f);
    if (rj.contains("lights") && rj["lights"].is_array()) {
        for (const auto& lj : rj["lights"]) {
            if (lj.is_object()) {
                rig.lights.push_back(LightFromJson(lj));
            }
        }
    }
    return rig;
}

} // namespace

LinearRgb KelvinToLinearRGB(float kelvin) noexcept {
    const float k = std::clamp(std::isfinite(kelvin) ? kelvin : 5600.0f, 1800.0f, 12000.0f);
    const double temp = static_cast<double>(k) / 100.0;

    double r = 255.0;
    double g = 255.0;
    double b = 255.0;

    if (temp <= 66.0) {
        r = 255.0;
        g = 99.4708025861 * std::log(temp) - 161.1195681661;
        if (temp <= 19.0) {
            b = 0.0;
        } else {
            b = 138.5177312231 * std::log(temp - 10.0) - 305.0447927307;
        }
    } else {
        r = 329.698727446 * std::pow(temp - 60.0, -0.1332047592);
        g = 288.1221695283 * std::pow(temp - 60.0, -0.0755148492);
        b = 255.0;
    }

    const float sr = std::clamp(static_cast<float>(r / 255.0), 0.0f, 1.0f);
    const float sg = std::clamp(static_cast<float>(g / 255.0), 0.0f, 1.0f);
    const float sb = std::clamp(static_cast<float>(b / 255.0), 0.0f, 1.0f);

    return {
        SrgbChannelToLinear(sr),
        SrgbChannelToLinear(sg),
        SrgbChannelToLinear(sb)
    };
}

void ResolveLightRGB(const StudioLight& light, float outRgb[3]) noexcept {
    if (light.useKelvin) {
        const LinearRgb c = KelvinToLinearRGB(light.kelvin);
        outRgb[0] = c.r;
        outRgb[1] = c.g;
        outRgb[2] = c.b;
    } else {
        outRgb[0] = std::clamp(light.rgb[0], 0.0f, 1.0f);
        outRgb[1] = std::clamp(light.rgb[1], 0.0f, 1.0f);
        outRgb[2] = std::clamp(light.rgb[2], 0.0f, 1.0f);
    }
}

ResolvedLightTransform ResolveLightTransform(const StudioLight& light,
                                             const float cameraPos[3],
                                             const float cameraRotDeg[3],
                                             const float subjectPos[3],
                                             float subjectHeadingRad) noexcept {
    ResolvedLightTransform out{};
    if (light.attachMode == LightAttachMode::CameraRelative && cameraPos && cameraRotDeg) {
        float worldOff[3]{};
        RotateOffsetByYawPitch(light.pos, cameraRotDeg[0], cameraRotDeg[1], worldOff);
        for (int i = 0; i < 3; ++i) {
            out.pos[i] = cameraPos[i] + worldOff[i];
        }
        DirFromPitchYawDeg(cameraRotDeg[0] + light.dirPitchDeg,
                           cameraRotDeg[1] + light.dirYawDeg,
                           out.dir);
    } else if (light.attachMode == LightAttachMode::SubjectRelative && subjectPos) {
        const float headingDeg = optics::RadToDeg(subjectHeadingRad);
        float worldOff[3]{};
        RotateOffsetByYawPitch(light.pos, 0.0f, headingDeg, worldOff);
        for (int i = 0; i < 3; ++i) {
            out.pos[i] = subjectPos[i] + worldOff[i];
        }
        DirFromPitchYawDeg(light.dirPitchDeg, headingDeg + light.dirYawDeg, out.dir);
    } else {
        out.pos[0] = light.pos[0];
        out.pos[1] = light.pos[1];
        out.pos[2] = light.pos[2];
        DirFromPitchYawDeg(light.dirPitchDeg, light.dirYawDeg, out.dir);
    }
    return out;
}

void ComputeSpotCascade(const StudioLight& light,
                        const float origin[3],
                        const float dirUnit[3],
                        std::vector<SpotCascadeNode>& outNodes,
                        std::size_t maxNodes) {
    outNodes.clear();
    if (!light.enabled || light.intensity <= 0.0f || light.range <= 0.0f || maxNodes == 0) {
        return;
    }

    float rgb[3]{};
    ResolveLightRGB(light, rgb);

    if (light.type == LightType::Point || maxNodes == 1) {
        SpotCascadeNode node{};
        node.pos[0] = origin[0];
        node.pos[1] = origin[1];
        node.pos[2] = origin[2];
        node.rgb[0] = rgb[0];
        node.rgb[1] = rgb[1];
        node.rgb[2] = rgb[2];
        node.intensity = light.intensity;
        node.range = light.range;
        outNodes.push_back(node);
        return;
    }

    // Normalize direction safely.
    const float lenSq = dirUnit[0] * dirUnit[0] + dirUnit[1] * dirUnit[1] + dirUnit[2] * dirUnit[2];
    float d[3]{0.0f, 1.0f, 0.0f};
    if (lenSq > 1e-8f) {
        const float invLen = 1.0f / std::sqrt(lenSq);
        d[0] = dirUnit[0] * invLen;
        d[1] = dirUnit[1] * invLen;
        d[2] = dirUnit[2] * invLen;
    }

    const float outerRad = optics::DegToRad(std::clamp(light.outerConeDeg, 2.0f, 89.0f));
    const float innerRad = optics::DegToRad(std::clamp(light.innerConeDeg, 1.0f, light.outerConeDeg));
    const float tanOuter = std::tan(outerRad);
    const float softness = std::clamp(1.0f - (innerRad / outerRad), 0.1f, 1.0f);

    const std::size_t nodeCount = std::clamp<std::size_t>(maxNodes, 2, 16);
    outNodes.reserve(nodeCount);

    for (std::size_t i = 0; i < nodeCount; ++i) {
        // Place stepped nodes slightly ahead of origin so the cone projects forward cleanly.
        const float u = static_cast<float>(i + 1) / static_cast<float>(nodeCount + 1);
        const float dist = light.range * (0.10f + 0.80f * u);
        const float coneRadius = (std::max)(dist * tanOuter, 0.35f);

        // Energy tapers smoothly down the beam; tighter cones stay punchier on-axis.
        const float falloff = 1.0f / (1.0f + 2.2f * u * u);
        const float nodeRange = coneRadius * (1.10f + 0.35f * softness);
        const float nodeIntensity = (light.intensity * falloff) * (1.45f / static_cast<float>(nodeCount));

        SpotCascadeNode node{};
        node.pos[0] = origin[0] + d[0] * dist;
        node.pos[1] = origin[1] + d[1] * dist;
        node.pos[2] = origin[2] + d[2] * dist;
        node.rgb[0] = rgb[0];
        node.rgb[1] = rgb[1];
        node.rgb[2] = rgb[2];
        node.intensity = nodeIntensity;
        node.range = nodeRange;
        outNodes.push_back(node);
    }
}

std::string RigToJsonText(const LightRig& rig) {
    return RigToJson(rig).dump();
}

LightRig RigFromJsonText(const std::string& text) {
    return RigFromJson(json::parse(text));
}

std::filesystem::path GetDefaultRigsJsonPath() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::filesystem::path base = (len > 0 && len < MAX_PATH) ? std::filesystem::path(buf) : std::filesystem::current_path();
    return base / L"ShutterSix" / L"ShutterSixRigs.json";
}

bool LoadRigsJson(const std::filesystem::path& path,
                  std::vector<LightRig>& outRigs,
                  std::string* errorOut) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        outRigs.clear();
        return true;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (errorOut) *errorOut = "Failed to open light rigs JSON for reading.";
        return false;
    }

    try {
        json root;
        f >> root;
        std::vector<LightRig> loaded;
        if (root.is_object() && root.contains("rigs") && root["rigs"].is_array()) {
            for (const auto& rj : root["rigs"]) {
                if (!rj.is_object()) continue;
                loaded.push_back(RigFromJson(rj));
            }
        }
        outRigs = std::move(loaded);
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

bool SaveRigsJson(const std::filesystem::path& path,
                  const std::vector<LightRig>& rigs,
                  std::string* errorOut) {
    try {
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        json root;
        root["schemaVersion"] = 1;
        json arr = json::array();
        for (const auto& rig : rigs) {
            arr.push_back(RigToJson(rig));
        }
        root["rigs"] = std::move(arr);

        const std::string body = root.dump(2);
        const std::filesystem::path tmp = path.wstring() + L".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) {
                if (errorOut) *errorOut = "Failed to open temporary light rigs JSON for writing.";
                return false;
            }
            f.write(body.data(), static_cast<std::streamsize>(body.size()));
            if (!f) {
                if (errorOut) *errorOut = "Failed to write temporary light rigs JSON.";
                return false;
            }
        }
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
            if (errorOut) *errorOut = "Failed to atomically replace light rigs JSON.";
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

} // namespace s6::lights
