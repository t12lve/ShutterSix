// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Poses, facial expressions, marks on the face and things to hold, all from the game's own files. Each entry was tried in game.
// The ids go into scene files and MCP commands: never rename or reuse one.
// Scenario names: shyncf-source/gta6-runtime-hashes. Facial clip names: Florinida Research Library.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace s6::world {

// One picture of a movement of the game. The ped holds it, in the air too.
struct PoseClip {
    const char* dict = nullptr;
    const char* name = nullptr;
    float phase = 0.0f; // 0 to 1 in the movement
    const char* filter = nullptr; // the part of the body that it moves, nullptr = all of it
};

// A calm pose is a scenario of the game, which keeps the fingers for itself. This is the file of its movement, to play as a clip.
inline std::string ScenarioDict(std::string_view scenario, bool male) {
    std::string dict = "ambient@scenarios@" + std::string(scenario) + (male ? "@male_a@average@base" : "@female_a@average@base");
    std::replace(dict.begin(), dict.begin() + static_cast<std::ptrdiff_t>(18 + scenario.size()), '_', '@');
    return dict;
}
inline constexpr const char* kScenarioClip = "base";

struct Pose {
    const char* label;
    const char* id;
    const char* scenario; // nullptr = a clip, or no pose
    PoseClip clip{};
    bool grips = false; // the hands are on a weapon already
    PoseClip longGun{}; // the same pose for a weapon that takes both hands
    bool aims = false;  // a gun points along the arm, this way: degrees from the front of the person, + = left and up
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float longYawDeg = 0.0f; // a long gun: the other hand must reach the front of the longest
    bool leftShoulder = false;
};

inline constexpr std::array<Pose, 41> kPoses = {{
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
    // Movements held still, seen on a woman and on a man. The names of the clips are those of the game.
    { "Action: Side Dive",       "dive_side",        nullptr,
      { "gameplay@locomotion@female_generic@evasion@dive@idle@right", "start_fwd_45", 0.38f }, false, {}, true, -90.0f, 0.0f, -65.0f },
    { "Action: Wide Dive",       "dive_wide",        nullptr,
      { "gameplay@locomotion@female_generic@evasion@dive@idle@left", "start_fwd_-45", 0.35f }, false, {}, true, 110.0f, 0.0f, 85.0f, true },
    { "Action: Forward Dive",    "dive_forward",     nullptr,
      { "gameplay@traversal@generic@jump@skydive@normal@stand@dive_a@run", "jump_rf", 0.45f }, false, {}, true,
      0.0f, 0.0f, 45.0f },
    { "Action: Aim",             "aim",              nullptr,
      { "gameplay@ai_combat@cop_f@shortarm@base@standing@aim@idle@stance_lw", "aim_def_front", 0.2f }, true,
      { "gameplay@ai_combat@cop_f@longarm@base@standing@aim@idle@stance_lw", "aim_def_front", 0.2f }, true },
    { "Action: Aim, One Hand",   "aim_one_hand",     nullptr,
      { "gameplay@ai_combat@gang_m@shortarm@base@standing@aim@idle@stance_lw", "aim_def_front_rh", 0.2f }, true,
      { "gameplay@ai_combat@cop_f@longarm@base@standing@aim@idle@stance_lw", "aim_def_front", 0.2f }, true },
    { "Action: Aim, Kneeling",   "aim_kneel",        nullptr,
      { "gameplay@ai_combat@cop_m@shortarm@base@crouch_knee@aim@idle@stance_lw", "aim_def_front", 0.2f }, true,
      { "gameplay@ai_combat@cop_m@longarm@base@crouch_knee@aim@idle@stance_lw", "aim_def_front", 0.2f }, true },
    { "Action: Slide",           "slide",            nullptr,
      { "gameplay@locomotion@male_generic@terrain@sliding@normal@var_a@high_intensity", "slide_high", 0.4f }, false, {}, true, 0.0f,
      5.0f, 10.0f },
    { "Action: Fall",            "fall",             nullptr,
      { "gameplay@traversal@generic@fall@ground@normal@feet_first", "fall_casual", 0.3f }, false, {}, true, 0.0f, -10.0f, 50.0f },
    { "Action: Jump",            "jump",             nullptr,
      { "gameplay@traversal@generic@jump@ground@normal@stand@run@flat@casual@long@var_a", "jump_rf", 0.4f }, false, {}, true, 0.0f,
      0.0f, 45.0f },
    { "Action: Startled",        "startled",         nullptr,
      { "gameplay@ai_combat@amb_m@shortarm@timid@standing@aim_outro@surrender@idle_turn@stance_lw@rh_2h@set_a", "fwd_0",
        0.5f } },
    { "Action: Open Arms",       "open_arms",        nullptr,
      { "gameplay@gestures@amb@female@common@standing", "f_mock_wave_fronthigh_lr_001", 0.5f } },
    { "Action: Point",           "point",            nullptr,
      { "gameplay@gestures@amb@male@common@standing", "m_pos_point_frontmid_r_001", 0.5f } },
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
    { "Burnt",            "burnt",          0x44FEF28Fu },
}};
inline constexpr std::uint32_t kAllMarks = (1u << kMarks.size()) - 1u;

// Weapons of the game, by the name of a preset that its scripts use. Each was seen in a hand.
enum class ItemKind : std::uint8_t { Melee, Handgun, LongGun }; // a long gun takes both hands
struct HandItem {
    const char* label;
    const char* id;
    const char* preset; // nullptr = an empty hand
    ItemKind kind = ItemKind::Melee;
    std::array<float, 3> trigger{}; // its place on the weapon, or where the fist closes on the handle, metres: weapon_hold.h
    std::array<float, 3> support{}; // long gun: the wrist of the other hand, from the trigger
};

inline constexpr std::array<HandItem, 11> kHandItems = {{
    { "None",                    "none",           nullptr },
    { "Pistol",                  "pistol",         "weaponpreset_pistol_polymer_standard", ItemKind::Handgun,
      { -0.007f, -0.002f, 0.031f } },
    { "Service Pistol",          "pistol_service", "weaponpreset_pistol_service_standard", ItemKind::Handgun,
      { -0.015f, -0.001f, 0.018f } },
    { "Revolver",                "revolver",       "weaponpreset_revolver_civilian_standard", ItemKind::Handgun,
      { 0.008f, -0.003f, -0.009f } },
    { "Micro SMG",               "smg_micro",      "weaponpreset_smg_micro_standard", ItemKind::Handgun,
      { 0.010f, -0.008f, 0.019f } },
    { "Pump Shotgun",            "shotgun_pump",   "weaponpreset_shotgun_pumpaction_short", ItemKind::LongGun,
      { -0.073f, -0.001f, -0.028f }, { 0.235f, 0.067f, -0.023f } },
    { "Double-Barrel Shotgun",   "shotgun_double", "weaponpreset_shotgun_double_standard", ItemKind::LongGun,
      { -0.220f, 0.000f, 0.030f }, { 0.200f, 0.060f, -0.015f } },
    { "Carbine",                 "carbine",        "weaponpreset_autorifle_carbine_standard", ItemKind::LongGun,
      { -0.028f, -0.001f, -0.016f }, { 0.180f, 0.058f, 0.022f } },
    { "Short Assault Rifle",     "rifle_short",    "weaponpreset_autorifle_assault_short", ItemKind::LongGun,
      { -0.120f, -0.002f, 0.040f }, { 0.170f, 0.058f, -0.015f } },
    { "Baseball Bat",            "bat",            "weaponpreset_melee_bat_wood" },
    { "Knife",                   "knife",          "weaponpreset_melee_knife_combat", ItemKind::Melee, { 0.000f, 0.000f, 0.030f } },
}};

inline constexpr int kPoseCount = static_cast<int>(kPoses.size());
inline constexpr int kFaceCount = static_cast<int>(kFaces.size());
inline constexpr int kHandItemCount = static_cast<int>(kHandItems.size());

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
inline constexpr int FindHandItem(std::string_view id) noexcept { return FindById(kHandItems, id); }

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
