// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// What the natives do not reach in an object: the light of its surface, and the box that the game sees it by.
//
// The colour and the power that the surface of an object gives out (its emissive material).
// No native does it: _SET_MATERIAL_VECTOR_FOR_ENTITY has no effect on a prop. We call the function that the game itself
// uses to write a shader variable. Layout and addresses of build 1.0.2.1, read in the executable; the names of the
// fields come from public notes (LitaeHQ/auteur, materials-notes.md).

#include "vise_sdk.h"

#include <array>
#include <cstdint>

namespace vc::rage::material {

struct Glow {
    float rgb[3]{ 1.0f, 1.0f, 1.0f }; // linear
    float power = 1.0f;               // 100 = vivid at night, 3 000 = nearly white
    float gloss = 0.0f;               // -1 = matt
    float facing = 0.0f;              // how fast the light fades to the side, 0 = as bright from everywhere
    float marks = 0.0f;               // -1 = a lamp leaves no bright point, needs the matt surface too

    bool operator==(const Glow&) const = default;
};
// One for each shader of the model. The LEDs and the frame of a panel can have different ones.
inline constexpr int kMaxShaders = 8;
using Look = std::array<Glow, kMaxShaders>;

// Checks the bytes of the functions. false = another build of the game: the calls below then do nothing.
bool Install(uint64_t imageBase) noexcept;

// false = nothing was read or changed: no such material, or the object is not drawn yet.
// ponytail: every object of the same model shares the material, those of the map included, so give back what Read found
// when the last object goes. A copy for each object exists in the game (0x953A00), but it needs a hook in the renderer.
bool Read(const vise::NativeHandle& object, Look& out) noexcept;
bool Write(const vise::NativeHandle& object, const Look& look) noexcept;

// The game skips the objects whose box the camera does not see. It takes the box of the model, and puts the scale of the
// object in only while the world runs. While the game is paused (native Photo Mode) a large panel then disappears when its
// small middle leaves the picture or goes behind somebody. This puts the scale in. Call it after _SET_OBJECT_SCALE and
// before a move: the move takes the box into account. false = nothing was changed.
bool ScaleBounds(const vise::NativeHandle& object, float scale) noexcept;

// Addresses, for the tests.
inline constexpr uint32_t kFindEntityRva = 0x00350170u;  // object* (const NativeHandle*), nullptr = gone
inline constexpr uint32_t kSetVarRva = 0x04F96890u;      // void (shader*, uint8_t variable + 1, const void*, size_t bytes)
inline constexpr uint32_t kShaderGroupVtableRva = 0x065F6D88u;
inline constexpr uint32_t kBoundsPoolRva = 0x099AAE78u;  // -> { records*, uint32_t stride, uint32_t count }
inline constexpr uint32_t kBoundsVtableRva = 0x065613D0u; // of a record; its object comes next
inline constexpr uint32_t kBoundsStride = 0x50u;
inline constexpr std::array<uint8_t, 16> kFindEntityBytes = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x56, 0x71,
                                                              0x0E, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48 };
// The launcher puts a jump over the first bytes of SetVar: only what follows is ours to check.
inline constexpr uint32_t kSetVarBody = 6u;
inline constexpr std::array<uint8_t, 22> kSetVarBytes = { 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC,
                                                          0x40, 0x84, 0xD2, 0x0F, 0x84, 0x85, 0x00, 0x00,
                                                          0x00, 0x48, 0x8B, 0x01, 0x48, 0x89 };
inline constexpr uint32_t kColour = 0x7AB0FD74u; // name unknown
inline constexpr uint32_t kPower = 0x5EEBED48u;  // joaat("emissiveMultiplier")
inline constexpr uint32_t kGloss = 0xBEF7962Du;  // name unknown, 2 in le_screen_blank_16x9
inline constexpr uint32_t kFacing = 0x7FBC292Cu; // name unknown, 1.5 in le_screen_blank_16x9
inline constexpr uint32_t kMarks = 0xB5FE3ACBu;  // name unknown, 0 in le_screen_blank_16x9

} // namespace vc::rage::material
