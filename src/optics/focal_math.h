// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure C++20 35mm full-frame (36x24mm) optics math for ShutterSix.
// Converts between vertical field-of-view (degrees) and focal length (mm),
// handles quick photographic focal stops, smooth logarithmic wheel zoom,
// and optical fisheye vFOV boosting.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace s6::optics {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kMinVFovDeg = 1.0f;
inline constexpr float kMaxVFovDeg = 145.0f;
inline constexpr float kSensorHeightMm = 24.0f; // 35mm full-frame height (36x24mm)
inline constexpr float kSensorWidthMm = 36.0f;

// Photographic quick focal-length stops (mm, 35mm full-frame equivalent).
inline constexpr std::array<float, 9> kFocalStops = {
    12.0f, 16.0f, 24.0f, 35.0f, 50.0f, 85.0f, 135.0f, 300.0f, 600.0f
};

// Approximate focal-length bounds corresponding to [kMaxVFovDeg, kMinVFovDeg].
// Exact values are computed at runtime via VFovDegToFocalMm.
inline constexpr float kApproxMinFocalMm = 3.78f;
inline constexpr float kApproxMaxFocalMm = 1375.0f;

constexpr float DegToRad(float deg) noexcept {
    return deg * (kPi / 180.0f);
}

constexpr float RadToDeg(float rad) noexcept {
    return rad * (180.0f / kPi);
}

constexpr float ClampVFovDeg(float vFovDeg) noexcept {
    if (!(vFovDeg == vFovDeg)) { // NaN guard
        return 50.0f;
    }
    return std::clamp(vFovDeg, kMinVFovDeg, kMaxVFovDeg);
}

// Convert vertical FOV (degrees) to 35mm full-frame equivalent focal length (mm).
// Formula: f = sensorHeight / (2 * tan(vFovRad / 2)).
inline float VFovDegToFocalMm(float vFovDeg) noexcept {
    const float clamped = ClampVFovDeg(vFovDeg);
    const float halfRad = DegToRad(clamped) * 0.5f;
    const float denom = 2.0f * std::tan(halfRad);
    if (denom <= 1e-6f) {
        return kApproxMaxFocalMm;
    }
    return kSensorHeightMm / denom;
}

// Convert 35mm full-frame equivalent focal length (mm) to vertical FOV (degrees),
// clamped strictly to [kMinVFovDeg, kMaxVFovDeg].
inline float FocalMmToVFovDeg(float focalMm) noexcept {
    if (!(focalMm == focalMm) || focalMm <= 1e-4f) {
        return kMaxVFovDeg;
    }
    if (!std::isfinite(focalMm)) {
        return kMinVFovDeg;
    }
    const float vFovRad = 2.0f * std::atan(kSensorHeightMm / (2.0f * focalMm));
    return std::clamp(RadToDeg(vFovRad), kMinVFovDeg, kMaxVFovDeg);
}

// Convert vertical FOV (degrees) and aspect ratio (width / height) to horizontal FOV (degrees).
inline float VFovDegToHFovDeg(float vFovDeg, float aspect) noexcept {
    if (!(aspect == aspect) || aspect <= 1e-4f) {
        aspect = 16.0f / 9.0f;
    }
    const float halfV = DegToRad(ClampVFovDeg(vFovDeg)) * 0.5f;
    return RadToDeg(2.0f * std::atan(std::tan(halfV) * aspect));
}

// Step from current focal length (mm) by `deltaSteps` along kFocalStops.
// When between stops, stepping forward moves to the next higher stop and
// stepping backward moves to the next lower stop.
constexpr float StepFocalStop(float currentMm, int deltaSteps) noexcept {
    if (!(currentMm == currentMm) || currentMm <= 0.0f) {
        return 50.0f;
    }
    const float clamped = std::clamp(currentMm, kFocalStops.front(), kFocalStops.back());
    if (deltaSteps == 0) {
        return clamped;
    }

    constexpr std::size_t kCount = kFocalStops.size();
    constexpr float kEps = 0.25f;

    // Check if already snapped to an existing stop.
    std::size_t exactIdx = kCount;
    for (std::size_t i = 0; i < kCount; ++i) {
        const float diff = clamped - kFocalStops[i];
        if (diff >= -kEps && diff <= kEps) {
            exactIdx = i;
            break;
        }
    }

    int targetIdx = 0;
    if (exactIdx < kCount) {
        targetIdx = static_cast<int>(exactIdx) + deltaSteps;
    } else if (deltaSteps > 0) {
        std::size_t nextIdx = kCount - 1;
        for (std::size_t i = 0; i < kCount; ++i) {
            if (kFocalStops[i] > clamped) {
                nextIdx = i;
                break;
            }
        }
        targetIdx = static_cast<int>(nextIdx) + (deltaSteps - 1);
    } else {
        std::size_t prevIdx = 0;
        for (std::size_t i = kCount; i-- > 0;) {
            if (kFocalStops[i] < clamped) {
                prevIdx = i;
                break;
            }
        }
        targetIdx = static_cast<int>(prevIdx) + (deltaSteps + 1);
    }

    if (targetIdx < 0) {
        targetIdx = 0;
    } else if (targetIdx >= static_cast<int>(kCount)) {
        targetIdx = static_cast<int>(kCount - 1);
    }
    return kFocalStops[static_cast<std::size_t>(targetIdx)];
}

// Logarithmic/percentage mouse-wheel zoom so 12mm and 600mm both feel smooth.
// Positive wheelDelta zooms IN (longer focal length); negative zooms OUT (wider).
inline float SmoothWheelFocalMm(float currentMm, float wheelDelta, float stepFraction = 0.08f) noexcept {
    const float minMm = VFovDegToFocalMm(kMaxVFovDeg);
    const float maxMm = VFovDegToFocalMm(kMinVFovDeg);
    if (!(currentMm == currentMm) || currentMm <= 0.0f) {
        currentMm = 50.0f;
    }
    if (!(wheelDelta == wheelDelta) || wheelDelta == 0.0f) {
        return std::clamp(currentMm, minMm, maxMm);
    }
    const float safeStep = std::clamp(stepFraction, 0.005f, 0.5f);
    const float multiplier = std::pow(1.0f + safeStep, wheelDelta);
    return std::clamp(currentMm * multiplier, minMm, maxMm);
}

// Automatically boosts vFOV into [130.0f, 145.0f] when optical fisheye mode is active.
// fisheyeMode: 0=Off, 1=Stereographic, 2=Equidistant, 3=Equisolid.
constexpr float ComputeFisheyeTargetVFov(float baseVFovDeg, int fisheyeMode, float fisheyeStrength) noexcept {
    const float clampedBase = ClampVFovDeg(baseVFovDeg);
    if (fisheyeMode <= 0 || !(fisheyeStrength == fisheyeStrength) || fisheyeStrength <= 0.0f) {
        return clampedBase;
    }
    const float s = std::clamp(fisheyeStrength, 0.0f, 1.5f);
    constexpr float kFisheyeFloor = 130.0f;
    const float boostTarget = kFisheyeFloor + (kMaxVFovDeg - kFisheyeFloor) * (s / 1.5f);
    const float result = (clampedBase > boostTarget) ? clampedBase : boostTarget;
    return std::clamp(result, kFisheyeFloor, kMaxVFovDeg);
}

// CPU mirror of ShutterSix_Optics.fx::S6_ComputeCoC for regression unit testing.
// Computes thin-lens bounded Circle of Confusion radius in pixels on linear depth [0..1].
inline float ComputeOpticalDofCoC(float depth,
                                  float focusDist,
                                  float apertureFStop,
                                  float maxBlurPx) noexcept {
    if (!(depth == depth) || !(focusDist == focusDist) || !(apertureFStop == apertureFStop) ||
        !(maxBlurPx == maxBlurPx) || maxBlurPx <= 1e-4f) {
        return 0.0f;
    }
    const float safeDepth = (std::max)(depth, 0.001f);
    const float safeFocus = (std::max)(focusDist, 0.001f);
    const float distFactor = std::clamp(std::fabs(safeDepth - safeFocus) / (safeDepth + safeFocus * 0.20f), 0.0f, 1.0f);
    const float focusGain = 1.0f - 0.65f * std::clamp(safeFocus * 1.5f, 0.0f, 1.0f);
    const float fScale = 1.2f / (std::max)(apertureFStop, 1.2f);
    return std::clamp(distFactor * focusGain * fScale * maxBlurPx, 0.0f, maxBlurPx);
}

} // namespace s6::optics
