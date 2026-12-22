// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Native GTA VI Photo Mode timecycle filter presets and non-destructive composition framing guides.
// Timecycle modifier names from the ViceHook time-cycle catalog / PhotoModeAnywhere.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace s6::optics {

constexpr uint32_t PhotoJoaat32(const char* text) noexcept {
    if (!text) {
        return 0u;
    }
    uint32_t hash = 0u;
    while (*text) {
        unsigned char c = static_cast<unsigned char>(*text++);
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<unsigned char>(c + ('a' - 'A'));
        }
        hash += c;
        hash += (hash << 10u);
        hash ^= (hash >> 6u);
    }
    hash += (hash << 3u);
    hash ^= (hash >> 11u);
    hash += (hash << 15u);
    return hash;
}

struct PhotoFilterPreset {
    const char* uiLabel;
    const char* shortId;
    const char* modifierName;
    uint32_t modifierHash;
};

inline constexpr std::array<PhotoFilterPreset, 13> kPhotoFilters = {{
    { "Off (Game Default)", "off",           nullptr,                    0u },
    { "Photo 05",           "photo_05",      "PhotoMode_FilterSpecial05", PhotoJoaat32("PhotoMode_FilterSpecial05") },
    { "Photo 06",           "photo_06",      "PhotoMode_FilterSpecial06", PhotoJoaat32("PhotoMode_FilterSpecial06") },
    { "Photo 07",           "photo_07",      "PhotoMode_FilterSpecial07", PhotoJoaat32("PhotoMode_FilterSpecial07") },
    { "Photo 08",           "photo_08",      "PhotoMode_FilterSpecial08", PhotoJoaat32("PhotoMode_FilterSpecial08") },
    { "Photo 09",           "photo_09",      "PhotoMode_FilterSpecial09", PhotoJoaat32("PhotoMode_FilterSpecial09") },
    { "Photo 10",           "photo_10",      "PhotoMode_FilterSpecial10", PhotoJoaat32("PhotoMode_FilterSpecial10") },
    { "Color Temp +",       "color_temp_hi", "PhotoMode_ColorTempMax",    PhotoJoaat32("PhotoMode_ColorTempMax") },
    { "Color Temp -",       "color_temp_lo", "PhotoMode_ColorTempMin",    PhotoJoaat32("PhotoMode_ColorTempMin") },
    { "Vibrancy +",         "vibrancy_hi",   "PhotoMode_VibrancyMax",     PhotoJoaat32("PhotoMode_VibrancyMax") },
    { "Vibrancy -",         "vibrancy_lo",   "PhotoMode_VibrancyMin",     PhotoJoaat32("PhotoMode_VibrancyMin") },
    { "Flashback",          "flashback",     "MissionFlashback",          PhotoJoaat32("MissionFlashback") },
    { "Night Vision",       "night_vision",  "EquipmentNightVision",      PhotoJoaat32("EquipmentNightVision") },
}};

inline constexpr int kPhotoFilterCount = static_cast<int>(kPhotoFilters.size());

inline int ClampPhotoFilterIndex(int index) noexcept {
    return std::clamp(index, 0, kPhotoFilterCount - 1);
}

inline const PhotoFilterPreset& GetPhotoFilterPreset(int index) noexcept {
    return kPhotoFilters[static_cast<std::size_t>(ClampPhotoFilterIndex(index))];
}

inline int FindPhotoFilterById(std::string_view id) noexcept {
    for (int i = 0; i < kPhotoFilterCount; ++i) {
        const auto& p = kPhotoFilters[static_cast<std::size_t>(i)];
        if (id == p.shortId || id == p.uiLabel || (p.modifierName && id == p.modifierName)) {
            return i;
        }
    }
    return -1;
}

struct FrameGuidePreset {
    const char* uiLabel;
    const char* shortId;
    float aspect; // 0 = off
};

inline constexpr std::array<FrameGuidePreset, 6> kFrameGuides = {{
    { "Off",             "off",   0.0f },
    { "16:9 Widescreen", "16:9",  16.0f / 9.0f },
    { "2.39:1 Scope",    "2.39",  2.39f },
    { "4:3 Classic",     "4:3",   4.0f / 3.0f },
    { "1:1 Square",      "1:1",   1.0f },
    { "9:16 Vertical",   "9:16",  9.0f / 16.0f },
}};

inline constexpr int kFrameGuideCount = static_cast<int>(kFrameGuides.size());

inline int ClampFrameGuideIndex(int index) noexcept {
    return std::clamp(index, 0, kFrameGuideCount - 1);
}

inline const FrameGuidePreset& GetFrameGuidePreset(int index) noexcept {
    return kFrameGuides[static_cast<std::size_t>(ClampFrameGuideIndex(index))];
}

struct FrameGuideRect {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    bool letterboxed = false;
    bool pillarboxed = false;
};

// Computes the centered crop/guide rectangle in viewport pixels for the requested aspect preset.
inline FrameGuideRect ComputeFrameGuideRect(float vpW, float vpH, int presetIndex) noexcept {
    FrameGuideRect r{};
    if (vpW <= 0.0f || vpH <= 0.0f) {
        return r;
    }
    r.x1 = vpW;
    r.y1 = vpH;
    const int idx = ClampFrameGuideIndex(presetIndex);
    const float targetAspect = kFrameGuides[static_cast<std::size_t>(idx)].aspect;
    if (targetAspect <= 0.0f) {
        return r;
    }
    const float vpAspect = vpW / vpH;
    constexpr float kEps = 0.005f;
    if (vpAspect > targetAspect + kEps) {
        const float activeW = vpH * targetAspect;
        const float padX = (vpW - activeW) * 0.5f;
        r.x0 = padX;
        r.x1 = vpW - padX;
        r.pillarboxed = true;
    } else if (vpAspect + kEps < targetAspect) {
        const float activeH = vpW / targetAspect;
        const float padY = (vpH - activeH) * 0.5f;
        r.y0 = padY;
        r.y1 = vpH - padY;
        r.letterboxed = true;
    }
    return r;
}

} // namespace s6::optics
