// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A lamp with real shadows, for one frame.
//
// DRAW_LIGHT_WITH_RANGE fills a light of the renderer and hands it over, but it only knows a round lamp without shadows.
// We fill the same light with the same functions of the game, and ask for the cone and the shadows too. No Photo Mode
// is needed, and the five lamps of its menu stay free. Addresses and layout of build 1.0.2.1, read in the executable.

#include <array>
#include <cstddef>
#include <cstdint>

namespace vc::rage::shadow_light {

struct Lamp {
    float pos[3]{};
    float dir[3]{ 0.0f, 1.0f, 0.0f }; // unit length
    float rgb[3]{ 1.0f, 1.0f, 1.0f }; // linear
    float intensity = 1.0f;           // same scale as DRAW_LIGHT_WITH_RANGE
    float range = 10.0f;              // metres
    bool spot = true;
    float innerDeg = 18.0f;           // from the axis to the edge
    float outerDeg = 35.0f;
    uint32_t number = 1u;             // the same at each frame for the same lamp: the game finds its shadows by it
};

// Checks the bytes of the functions. false = another build of the game: Draw then does nothing.
bool Install(uint64_t imageBase) noexcept;

// From the script tick, at each frame. false = nothing was drawn: draw the lamp without shadows instead.
bool Draw(const Lamp& lamp) noexcept;

// What the game wants: a direction square to the beam, and a cone that it accepts.
void Tangent(const float dir[3], float out[3]) noexcept;
void Cone(float innerDeg, float outerDeg, float& inner, float& outer) noexcept;

// Addresses, for the tests.
using Bytes = std::array<uint8_t, 16>;
inline constexpr uint32_t kMakeRva = 0x035CAB70u;   // light* (light*, flags, const vec* pos, const vec* rgb, float intensity)
inline constexpr uint32_t kAimRva = 0x04E50CC0u;    // void (light*, const vec* direction, const vec* tangent)
inline constexpr uint32_t kConeRva = 0x05523E70u;   // void (light*, float inner, float outer, float, float, float, float)
inline constexpr uint32_t kKeyRva = 0x051D1EB0u;    // void (light*, uint64_t key); no key = no shadows
inline constexpr uint32_t kSubmitRva = 0x002264D0u; // int (light*, entity*, bool, void*); copies the light
inline constexpr Bytes kMakeBytes = { 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x68, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x50, 0xC5 };
inline constexpr Bytes kAimBytes = { 0xC5, 0xF8, 0x28, 0x02, 0xC5, 0xE8, 0x57, 0xD2, 0xC4, 0xE2, 0x79, 0x18, 0x2D, 0x37, 0x62, 0x17 };
inline constexpr Bytes kConeBytes = { 0x56, 0x48, 0x83, 0xEC, 0x50, 0xC5, 0x78, 0x29, 0x44, 0x24, 0x40, 0xC5, 0xF8, 0x29, 0x7C, 0x24 };
inline constexpr Bytes kKeyBytes = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 0x89, 0x91 };
inline constexpr Bytes kSubmitBytes = { 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x78, 0xC5, 0xF8, 0x29, 0x7C };
inline constexpr std::size_t kLightBytes = 0x3D0u;
inline constexpr std::size_t kRange = 0x40u;
inline constexpr std::size_t kType = 0x84u; // 1 = point, 2 = spot
inline constexpr uint64_t kKey = 0x5336000000000000u; // "S6": neither an address nor an object of the game
inline constexpr uint32_t kFlags = 0x1D0u;  // from a script, shadows: on, of what does not move, of what moves

} // namespace vc::rage::shadow_light
