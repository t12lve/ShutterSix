// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Custom Studio Lights & Unlimited Light Rigs for ShutterSix.
// Supports 32+ point and spot studio lights, accurate Kelvin -> linear RGB
// (Tanner Helland / Planckian approximation), World/Camera/Subject attachment,
// spotlight cone decomposition into stepped point-light cascades for RAGE9's
// DRAW_LIGHT_WITH_RANGE native, and JSON persistence.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace s6::lights {

// DRAW_LIGHT_WITH_RANGE at midnight, tried in the game: 500 = dim, 5 000 = a well exposed key, 50 000 = a hard backlight.
inline constexpr float kMaxIntensity = 50000.0f;

enum class LightType : std::uint8_t {
    Point = 0,
    Spot = 1
};

enum class LightAttachMode : std::uint8_t {
    World = 0,
    CameraRelative = 1,
    SubjectRelative = 2
};

struct LinearRgb {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

struct StudioLight {
    std::string name = "Light";
    bool enabled = true;
    LightType type = LightType::Point;
    LightAttachMode attachMode = LightAttachMode::World;
    float pos[3]{ 0.0f, 0.0f, 2.0f };
    float dirPitchDeg = -25.0f;
    float dirYawDeg = 0.0f;
    bool useKelvin = true;
    float kelvin = 5600.0f; // [1800..12000]
    float rgb[3]{ 1.0f, 1.0f, 1.0f };
    float intensity = 1.0f;
    float range = 10.0f;
    float innerConeDeg = 18.0f;
    float outerConeDeg = 35.0f;
    bool castShadows = false;
};

struct LightRig {
    std::string name = "Default Rig";
    bool dimAmbient = false;
    float ambientDimAmount = 0.5f; // [0..1]
    std::vector<StudioLight> lights; // Unlimited (supports 32+ studio lights)
};

struct ResolvedLightTransform {
    float pos[3]{};
    float dir[3]{ 0.0f, 1.0f, 0.0f }; // normalized RAGE Z-up direction
};

struct SpotCascadeNode {
    float pos[3]{};
    float rgb[3]{}; // linear RGB [0..1]
    float intensity = 0.0f;
    float range = 0.0f;
};

// Accurate Tanner Helland / Planckian locus approximation, clamped to [1800..12000]K,
// converted from sRGB to linear RGB in [0..1].
LinearRgb KelvinToLinearRGB(float kelvin) noexcept;

// Resolves effective linear RGB for a StudioLight (either Kelvin or manual rgb[]).
void ResolveLightRGB(const StudioLight& light, float outRgb[3]) noexcept;

// Resolves effective world-space position & direction for a StudioLight given camera
// and optional subject transforms (RAGE Z-up: yaw=0 faces +Y, +yaw CCW toward -X).
ResolvedLightTransform ResolveLightTransform(const StudioLight& light,
                                             const float cameraPos[3],
                                             const float cameraRotDeg[3],
                                             const float subjectPos[3],
                                             float subjectHeadingRad) noexcept;

// Decomposes a Spot light into stepped point-light nodes along the cone axis so
// unlimited studio spotlights render cleanly with real cone falloff via DRAW_LIGHT_WITH_RANGE.
// Point lights emit a single node at `origin`.
void ComputeSpotCascade(const StudioLight& light,
                        const float origin[3],
                        const float dirUnit[3],
                        std::vector<SpotCascadeNode>& outNodes,
                        std::size_t maxNodes = 6);

// One rig as JSON text, for a saved scene. RigFromJsonText throws on a value of the wrong type.
std::string RigToJsonText(const LightRig& rig);
LightRig RigFromJsonText(const std::string& text);

// Default persistence path: %LOCALAPPDATA%\ShutterSix\ShutterSixRigs.json
std::filesystem::path GetDefaultRigsJsonPath();

bool LoadRigsJson(const std::filesystem::path& path,
                  std::vector<LightRig>& outRigs,
                  std::string* errorOut = nullptr);

bool SaveRigsJson(const std::filesystem::path& path,
                  const std::vector<LightRig>& rigs,
                  std::string* errorOut = nullptr);

} // namespace s6::lights
