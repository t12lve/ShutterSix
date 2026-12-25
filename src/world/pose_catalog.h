// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Poses, facial expressions and marks on the face, all from the game's own files. Each entry was tried in game.
// The ids go into scene files and MCP commands: never rename or reuse one.
// Scenario names: shyncf-source/gta6-runtime-hashes. Facial clip names: Florinida Research Library.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace s6::world {

struct Pose {
    const char* label;
    const char* id;
    const char* scenario; // nullptr = no pose
};

inline constexpr std::array<Pose, 29> kPoses = {{
    { "None",                    "none",             nullptr },
    { "Arms Crossed",            "arms_crossed",     "stand_armscrossed" },
    { "Look at Phone",           "phone",            "stand_cellphone" },
    { "Phone Selfie",            "selfie",           "stand_cellphone_camera_selfie" },
    { "Mirror Selfie",           "mirror_selfie",    "stand_mirror_selfie" },
    { "Take a Photo",            "take_photo",       "stand_camera_takephoto" },
    { "Smoke",                   "smoke",            "stand_smoke" },
    { "Drink",                   "drink",            "stand_drink" },
    { "Raise a Drink",           "raise_drink",      "stand_cheer_drink" },
    { "Cheer",                   "cheer",            "stand_cheer" },
    { "Stretch",                 "stretch",          "stand_stretch" },
    { "Stretch Arms",            "stretch_arms",     "stand_stretch_arms" },
    { "Dance: Hip Hop",          "dance_hiphop",     "stand_dance_hiphop_high" },
    { "Dance: Latin",            "dance_latin",      "stand_dance_latin_high" },
    { "Dance: Rock",             "dance_rock",       "stand_dance_rock_high" },
    { "Dance: Techno",           "dance_techno",     "stand_dance_techno_high" },
    { "Kneel: Photographer",     "kneel_photo",      "kneel_photograph" },
    { "Kneel: Selfie",           "kneel_selfie",     "kneel_cellphone_camera_selfie" },
    { "Sit on the Ground",       "sit",              "sit_ground" },
    { "Sit with Phone",          "sit_phone",        "sit_ground_cellphone" },
    { "Sit and Smoke",           "sit_smoke",        "sit_ground_smoke" },
    { "Yoga",                    "yoga",             "sit_ground_yoga" },
    { "Lie on the Back",         "lie_back",         "lying_ground_sunbathe_faceup" },
    { "Lie on the Front",        "lie_front",        "lying_ground_sunbathe_facedown" },
    { "Lie with Phone",          "lie_phone",        "lying_ground_onback_cellphone" },
    { "Lean Back (needs a wall)",       "lean_back",  "lean_wall_back" },
    { "Lean and Smoke (needs a wall)",  "lean_smoke", "lean_wall_back_smoke" },
    { "Lean with Phone (needs a wall)", "lean_phone", "lean_wall_back_cellphone" },
    { "Lean Left (needs a wall)",       "lean_left",  "lean_wall_onleft" },
}};

struct FaceClip {
    const char* dict;
    const char* name;
    float seconds;
};

struct Face {
    const char* label;
    const char* id;
    FaceClip male;
    FaceClip female;
};

inline constexpr const char* kJasonSelfies = "face@face_human@jason@selfies@loop";
inline constexpr const char* kLuciaSelfies = "face@face_human@lucia@selfies@loop";
inline constexpr const char* kMaleMoods = "face@face_human@gen_male@moods@base";
inline constexpr const char* kFemaleMoods = "face@face_human@gen_female@moods@base";

// "None" plays a short neutral clip: a mood clip can last 20 s and would stay on the face.
inline constexpr std::array<Face, 14> kFaces = {{
    { "None",          "none",       { kMaleMoods, "gm_zero_base_01", 1.6f },           { kMaleMoods, "gm_zero_base_01", 1.6f } },
    { "Smile",         "smile",      { kJasonSelfies, "ja_smile_02_loop", 5.0f },       { kLuciaSelfies, "lu_smile_02_loop", 5.0f } },
    { "Big Smile",     "big_smile",  { kJasonSelfies, "ja_smile_open_02_loop", 5.0f },  { kLuciaSelfies, "lu_smile_open_02_loop", 5.0f } },
    { "Smirk",         "smirk",      { kJasonSelfies, "ja_smirk_open_01_loop", 5.8f },  { kLuciaSelfies, "lu_smirk_open_01_loop", 5.0f } },
    { "Wink",          "wink",       { kJasonSelfies, "ja_wink_01_loop", 5.0f },        { kLuciaSelfies, "lu_wink_01_loop", 5.0f } },
    { "Kiss",          "kiss",       { kJasonSelfies, "ja_pucker_kiss_01_loop", 5.0f }, { kLuciaSelfies, "lu_pucker_kiss_01_loop", 5.0f } },
    { "Tongue Out",    "tongue_out", { kJasonSelfies, "ja_tongue_out_02_loop", 5.0f },  { kLuciaSelfies, "lu_tongue_out_02_loop", 5.0f } },
    { "Excited",       "excited",    { kJasonSelfies, "ja_excited_01_loop", 5.0f },     { kLuciaSelfies, "lu_excited_01_loop", 5.0f } },
    { "Angry",         "angry",      { kJasonSelfies, "ja_fake_angry_02_loop", 5.0f },  { kLuciaSelfies, "lu_fake_angry_02_loop", 5.0f } },
    { "Sad",           "sad",        { kMaleMoods, "gm_sad_base_01", 12.0f },           { kFemaleMoods, "gf_sad_base", 21.4f } },
    { "Scared",        "scared",     { kMaleMoods, "gm_scared_base_01", 20.6f },        { kFemaleMoods, "gf_scared_base_01", 20.6f } },
    { "Shocked",       "shocked",    { kMaleMoods, "gm_shocked_base_01", 8.3f },        { kMaleMoods, "gm_shocked_base_01", 8.3f } },
    { "Disgusted",     "disgusted",  { kMaleMoods, "gm_disgust_base_01", 3.3f },        { kMaleMoods, "gm_disgust_base_01", 3.3f } },
    { "Eyes Closed",   "eyes_closed", { kMaleMoods, "gm_sleeping_base_01", 12.5f },     { kMaleMoods, "gm_sleeping_base_01", 12.5f } },
}};

// Wounds and dirt of the game, by the code of its damage pack. Several can be on at once.
struct Mark {
    const char* label;
    const char* id;
    std::uint32_t pack;
};

inline constexpr std::array<Mark, 10> kMarks = {{ // a set of marks is one bit for each
    { "Black Eye",        "black_eye",      0xB297C3A6u },
    { "Beaten Up",        "beaten",         0x2222B503u },
    { "Nosebleed",        "nosebleed",      0x8D3EDA83u },
    { "Blood: Forehead",  "forehead_blood", 0x4085675Fu },
    { "Scratches",        "scratches",      0xC151A17Eu },
    { "Cut: Brow",        "brow_cut",       0xD3ED6CB2u },
    { "Cut: Nose",        "nose_cut",       0x9CBAFDCCu },
    { "Covered in Blood", "blood_heavy",    0x854DA60Eu },
    { "Mud",              "mud",            0x3FA888ECu },
    { "Soot",             "soot",           0x44FEF28Fu },
}};
inline constexpr std::uint32_t kAllMarks = (1u << kMarks.size()) - 1u;

inline constexpr int kPoseCount = static_cast<int>(kPoses.size());
inline constexpr int kFaceCount = static_cast<int>(kFaces.size());

template <class Table>
constexpr int FindById(const Table& table, std::string_view id) noexcept { // -1 = unknown
    for (std::size_t i = 0; i < table.size(); ++i) {
        if (id == table[i].id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}
inline constexpr int FindPose(std::string_view id) noexcept { return FindById(kPoses, id); }
inline constexpr int FindFace(std::string_view id) noexcept { return FindById(kFaces, id); }

inline std::vector<std::string> MarkIds(std::uint32_t marks) {
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < kMarks.size(); ++i) {
        if (marks & (1u << i)) ids.push_back(kMarks[i].id);
    }
    return ids;
}

// false: an id is unknown, and is left out.
inline bool FindMarks(const std::vector<std::string>& ids, std::uint32_t& marks) noexcept {
    marks = 0u;
    bool known = true;
    for (const std::string& id : ids) {
        const int i = FindById(kMarks, id);
        known = known && i >= 0;
        marks |= i >= 0 ? 1u << i : 0u;
    }
    return known;
}

} // namespace s6::world
