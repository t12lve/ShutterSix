// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Peds for the studio. Each entry was tried in game. Model names: Kerosene (MIT).
// The ids go into scene files and MCP commands: never rename or reuse one.

#include "pose_catalog.h"
#include "../rage/vise_sdk.h"
#include "vise_game.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace s6::world {

struct PedModel {
    const char* label;
    const char* id;
    uint64_t model;
};

constexpr uint64_t Model(std::string_view name) noexcept { return vise::game::model_hash64(name); }
static_assert(Model("player_story000_00") == 0x6B13B6B43F959856ull);

inline constexpr std::array<PedModel, 37> kPedModels = {{
    { "Lucia",                "lucia",          Model("player_story000_00") },
    { "Jason",                "jason",          Model("player_story000_01") },
    { "Casual Woman",         "woman_casual",   Model("a_f_y_aa_genpop_casual_mixed_mid_00") },
    { "Casual Man",           "man_casual",     Model("a_m_y_aa_genpop_casual_mixed_mid_00") },
    { "Elegant Woman",        "woman_elegant",  Model("a_f_x_aa_daywearelegant_mixed_mixed_high_00") },
    { "Elegant Man",          "man_elegant",    Model("a_m_x_aa_daywearelegant_mixed_mixed_high_00") },
    { "Business Woman",       "woman_business", Model("a_f_m_aa_corporate_formal_mixed_high_00") },
    { "Business Man",         "man_business",   Model("a_m_m_aa_corporate_formal_mixed_high_00") },
    { "Streetwear Woman",     "woman_street",   Model("a_f_y_aa_streetwear_casual_mixed_mid_00") },
    { "Streetwear Man",       "man_street",     Model("a_m_y_aa_streetwear_casual_mixed_mid_00") },
    { "Hip Hop Woman",        "woman_hiphop",   Model("a_f_y_aa_hiphop_casual_mixed_mid_00") },
    { "Hip Hop Man",          "man_hiphop",     Model("a_m_y_aa_hiphop_casual_mixed_mid_00") },
    { "Skater Woman",         "woman_skater",   Model("a_f_y_aa_skatewear_casual_mixed_mid_00") },
    { "Skater Man",           "man_skater",     Model("a_m_y_aa_skatewear_casual_mixed_mid_00") },
    { "Clubber Woman",        "woman_club",     Model("a_f_y_aa_nightlife_casual_mixed_mid_00") },
    { "Clubber Man",          "man_club",       Model("a_m_y_aa_nightlife_casual_mixed_mid_00") },
    { "Raver Woman",          "woman_raver",    Model("a_f_y_aa_raver_nightlife_mixed_mid_00") },
    { "Raver Man",            "man_raver",      Model("a_m_y_aa_raver_nightlife_mixed_mid_00") },
    { "Beach Woman",          "woman_beach",    Model("a_f_x_aa_localbeachpop_mixed_mixed_mid_00") },
    { "Beach Man",            "man_beach",      Model("a_m_x_aa_localbeachpop_mixed_mixed_mid_00") },
    { "Tourist Woman",        "woman_tourist",  Model("a_f_x_aa_touristdaywear_casual_mixed_mid_00") },
    { "Tourist Man",          "man_tourist",    Model("a_m_x_aa_touristdaywear_casual_mixed_mid_00") },
    { "Retired Woman",        "woman_retired",  Model("a_f_o_aa_genpopretireecasual_mixed_mixed_mid_00") },
    { "Retired Man",          "man_retired",    Model("a_m_o_aa_genpopretireecasual_mixed_mixed_mid_00") },
    { "Yoga Woman",           "woman_yoga",     Model("a_f_x_aa_yoga_sport_mixed_mid_00") },
    { "Basketball Man",       "man_basketball", Model("a_m_y_aa_basketball_sport_mixed_mid_00") },
    { "Biker Woman",          "woman_biker",    Model("a_f_x_aa_motorcycleclassic_casual_mixed_mid_00") },
    { "Biker Man",            "man_biker",      Model("a_m_x_aa_motorcycleclassic_casual_mixed_mid_00") },
    { "Police Woman",         "police_woman",   Model("s_f_x_vb_policeambient_00") },
    { "Police Man",           "police_man",     Model("s_m_x_vb_policeambient_00") },
    { "Paramedic",            "paramedic",      Model("s_f_x_aa_emt_00") },
    { "Firefighter",          "firefighter",    Model("s_f_x_lc_firefighteruniform_00") },
    { "Photographer",         "photographer",   Model("s_m_x_aa_photographer_00") },
    { "DJ",                   "dj",             Model("s_m_x_aa_clubdj_00") },
    { "Bouncer",              "bouncer",        Model("s_m_m_aa_bouncerhigh_00") },
    { "Airline Pilot",        "pilot",          Model("s_m_x_aa_airplanepilot_00") },
    { "Park Ranger",          "ranger",         Model("s_f_x_aa_parkranger_00") },
}};

inline constexpr int kPedModelCount = static_cast<int>(kPedModels.size());
inline constexpr int FindPedModel(std::string_view id) noexcept { return FindById(kPedModels, id); }

// A person of the game that is not in the list, by the name of the model.
inline constexpr bool IsModelName(std::string_view name) noexcept {
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return !name.empty() && name.size() < 64u;
}

} // namespace s6::world
