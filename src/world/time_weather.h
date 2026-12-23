// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Weather types and moments of the day that ShutterSix can ask the game for.

#include "../optics/photo_studio_presets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace s6::world {

struct WeatherPreset {
    const char* uiLabel;
    const char* id;     // MCP name and capture metadata
    uint32_t typeHash;
};

// Only names that the weather table of the game holds: SET_WEATHER_TYPE ignores any other name in silence.
// It holds no snow, hail or wind type that a script can reach ("SUN", "SNOW", "HAIL" and "WIND" did nothing).
// Keep the order: the index is part of the MCP contract.
inline constexpr std::array<WeatherPreset, 9> kWeathers = {{
    { "Sun",       "sun",       s6::optics::PhotoJoaat32("SUNNY") },
    { "Rain",      "rain",      s6::optics::PhotoJoaat32("RAIN") },
    { "Thunder",   "thunder",   s6::optics::PhotoJoaat32("THUNDER") },
    { "Fog",       "fog",       s6::optics::PhotoJoaat32("FOG") },
    { "Clouds",    "clouds",    s6::optics::PhotoJoaat32("CLOUDS") },
    { "Overcast",  "overcast",  s6::optics::PhotoJoaat32("OVERCAST") },
    { "Mist",      "mist",      s6::optics::PhotoJoaat32("MISTY") },
    { "Drizzle",   "drizzle",   s6::optics::PhotoJoaat32("DRIZZLE") },
    { "Hurricane", "hurricane", s6::optics::PhotoJoaat32("HURRICANE") },
}};

inline constexpr int kGameWeather = -1; // the game decides
inline constexpr int kWeatherCount = static_cast<int>(kWeathers.size());

inline int ClampWeatherIndex(int index) noexcept {
    return std::clamp(index, kGameWeather, kWeatherCount - 1);
}

inline const char* WeatherId(int index) noexcept {
    const int i = ClampWeatherIndex(index);
    return i < 0 ? "game" : kWeathers[static_cast<std::size_t>(i)].id;
}

// Lower-case name -> index, kGameWeather for "game", nothing for a weather that this game does not have.
inline std::optional<int> FindWeather(std::string_view name) noexcept {
    if (name == "game" || name == "auto" || name == "default" || name == "clear_override") return kGameWeather;
    if (name == "sunny" || name == "clear") return 0;
    if (name == "rainy") return 1;
    if (name == "storm") return 2;
    if (name == "foggy") return 3;
    for (int i = 0; i < kWeatherCount; ++i) {
        if (name == kWeathers[static_cast<std::size_t>(i)].id) return i;
    }
    return std::nullopt;
}

inline float WrapHours(float hours) noexcept {
    return std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
}

// Game hours per real second. The game itself runs near 0.008, the maximum shows a full day in 12 s.
inline constexpr float kMaxCycleSpeed = 2.0f;

// Sunrise and sunset in the game when it does not answer.
inline constexpr float kDefaultSunrise = 7.0f;
inline constexpr float kDefaultSunset = 18.25f;

struct DayMoment {
    const char* uiLabel;
    float hours;
};

// The sun of the game follows the season, so the moments follow its sunrise and sunset. The offsets come from captures:
// warm low light 0.5 to 1 h before sunset, purple sky at sunset, night 0.35 h after it.
inline std::array<DayMoment, 6> DayMoments(float sunrise, float sunset) noexcept {
    return {{
        { "Sunrise",     sunrise + 0.25f },
        { "Noon",        (sunrise + sunset) * 0.5f },
        { "Golden Hour", sunset - 0.75f },
        { "Sunset",      sunset - 0.25f },
        { "Blue Hour",   sunset + 0.15f },
        { "Night",       23.0f },
    }};
}

} // namespace s6::world
