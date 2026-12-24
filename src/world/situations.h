// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Staged situations: a cast, a sky, lights and a camera around the character, in one click.
// Positions are in metres from the character: x to their right, y in front. Headings: 0 = looks the same way,
// positive = turns to their left. The ids go into MCP commands: never rename or reuse one.

#include "scene_preset.h"

#include <array>

namespace s6::world {

struct SituationActor {
    const char* model; // kPedModels id, nullptr = no more actors
    float x, y, headingDeg;
    const char* pose;
    const char* face;
};

struct SituationLight {
    float x, y, z; // z from the middle of the character
    float r, g, b;
    float intensity; // 0 = no light
    float range;
};

struct Situation {
    const char* label;
    const char* id;
    float hour;
    const char* weather;
    const char* pose; // the character
    const char* face;
    float camera[3];
    float pitch, yaw, vFovDeg;
    std::array<SituationActor, 5> cast;
    std::array<SituationLight, 2> lights;
};

inline constexpr std::array<Situation, 6> kSituations = {{
    { "Duo Selfie", "duo_selfie", 17.6f, "sun", "selfie", "big_smile",
      { -0.35f, 2.1f, 0.55f }, -3.0f, 180.0f, 40.0f,
      {{ { "lucia", -0.62f, -0.12f, -10.0f, "none", "big_smile" } }},
      {{ { 0.8f, 2.4f, 1.0f, 1.0f, 0.78f, 0.55f, 9.0f, 8.0f } }} },
    { "Photo Shoot", "photo_shoot", 17.5f, "clouds", "arms_crossed", "smirk",
      { 2.3f, 3.9f, 0.5f }, -4.0f, 148.0f, 42.0f,
      {{ { "photographer", 0.2f, 2.6f, 180.0f, "kneel_photo", "none" },
         { "woman_business", -1.9f, 1.2f, -120.0f, "phone", "none" } }},
      {{ { -1.6f, 1.8f, 1.5f, 1.0f, 0.95f, 0.88f, 12.0f, 8.0f } }} },
    { "Beach Day", "beach_day", 14.0f, "sun", "drink", "smile",
      { 0.6f, 4.6f, 0.7f }, -8.0f, 176.0f, 48.0f,
      {{ { "woman_beach", -1.3f, 0.3f, -20.0f, "dance_latin", "big_smile" },
         { "man_beach", 1.4f, 0.1f, 25.0f, "raise_drink", "excited" },
         { "woman_tourist", 2.4f, 0.9f, 60.0f, "sit_phone", "smile" } }},
      {{}} },
    { "Street Crew", "street_crew", 19.6f, "clouds", "arms_crossed", "angry",
      { 0.0f, 4.3f, -0.45f }, 5.0f, 180.0f, 52.0f,
      {{ { "man_street", -1.05f, -0.5f, -8.0f, "smoke", "angry" },
         { "woman_street", 1.05f, -0.5f, 8.0f, "arms_crossed", "smirk" },
         { "man_hiphop", -2.0f, -1.1f, -14.0f, "arms_crossed", "none" },
         { "woman_hiphop", 2.0f, -1.1f, 14.0f, "phone", "none" } }},
      {{ { -2.6f, 2.2f, 1.8f, 1.0f, 0.5f, 0.15f, 19.0f, 10.0f }, { 2.8f, 1.6f, 1.6f, 0.25f, 0.45f, 1.0f, 17.0f, 10.0f } }} },
    { "Club Night", "club_night", 23.0f, "game", "dance_techno", "excited",
      { 0.7f, 4.4f, 0.8f }, -8.0f, 172.0f, 50.0f,
      {{ { "woman_club", -1.3f, 0.5f, -60.0f, "dance_latin", "big_smile" },
         { "man_club", 1.4f, 0.2f, 70.0f, "dance_hiphop", "excited" },
         { "woman_raver", -0.8f, -1.3f, -15.0f, "dance_techno", "tongue_out" },
         { "man_raver", 1.0f, -1.4f, 20.0f, "cheer", "excited" } }},
      {{ { -2.4f, 1.8f, 1.6f, 1.0f, 0.1f, 0.65f, 13.0f, 9.0f }, { 2.4f, 1.4f, 1.6f, 0.1f, 0.5f, 1.0f, 13.0f, 9.0f } }} },
    { "Police Stop", "police_stop", 22.0f, "drizzle", "none", "shocked",
      { 2.6f, 3.2f, 0.5f }, -5.0f, 142.0f, 48.0f,
      {{ { "police_man", 0.45f, 1.6f, 170.0f, "arms_crossed", "angry" },
         { "police_woman", -1.5f, 1.0f, -125.0f, "phone", "none" } }},
      {{ { -2.4f, 2.6f, 1.2f, 1.0f, 0.05f, 0.05f, 16.0f, 10.0f }, { 2.6f, -0.6f, 1.2f, 0.05f, 0.15f, 1.0f, 16.0f, 10.0f } }} },
}};

inline constexpr int kSituationCount = static_cast<int>(kSituations.size());

// Puts the situation in `scene`, around a character at (0, 0, 0) that looks north. The look (filter, LUT, lens) stays.
void ApplySituation(const Situation& situation, Scene& scene);

} // namespace s6::world
