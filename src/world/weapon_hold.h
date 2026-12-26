// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// How a person holds a weapon. The numbers were measured in game on the weapons that the character draws herself:
// the palm on the grip, the barrel along the forearm, two hands on a long gun.
// Frames: a weapon has x along the barrel, y to its left, z up. A right hand has x to the fingers, and the left hand is
// its mirror image across z. A person has y in front and x to the right. Metres.

#include "pose_catalog.h"
#include "../rage/vise_sdk.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace s6::hold {

using vise::Vec3;

struct Frame { // the axes of one thing, seen from another
    Vec3 x, y, z;
};
struct Placing { // for ATTACH_ENTITY_TO_ENTITY, rotation order 2
    Vec3 pos;
    Vec3 rot;
};

inline constexpr float kRad = 0.01745329252f;

inline Vec3 Plus(const Vec3& a, const Vec3& b, float k = 1.0f) noexcept { return { a.x + k * b.x, a.y + k * b.y, a.z + k * b.z }; }
inline float Dot(const Vec3& a, const Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Length(const Vec3& a) noexcept { return std::sqrt(Dot(a, a)); }
inline Vec3 Cross(const Vec3& a, const Vec3& b) noexcept {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
inline Vec3 Turn(const Frame& f, const Vec3& v) noexcept { return Plus(Plus({ f.x.x * v.x, f.x.y * v.x, f.x.z * v.x }, f.y, v.y), f.z, v.z); }
inline Frame Turn(const Frame& a, const Frame& b) noexcept { return { Turn(a, b.x), Turn(a, b.y), Turn(a, b.z) }; }
inline Frame Inverse(const Frame& f) noexcept {
    return { { f.x.x, f.y.x, f.z.x }, { f.x.y, f.y.y, f.z.y }, { f.x.z, f.y.z, f.z.z } };
}
// x as given, z as near to the given one as it can be.
inline Frame Along(const Vec3& x, const Vec3& z) noexcept {
    const Vec3 a = Plus({}, x, 1.0f / Length(x));
    const Vec3 up = Plus(z, a, -Dot(z, a));
    const Vec3 c = Plus({}, up, 1.0f / Length(up));
    return { a, Cross(c, a), c };
}
inline Vec3 Angles(const Frame& f) noexcept { // radians, for rotation order 2: about z, then x, then y
    return { std::asin(std::fmin(std::fmax(f.y.z, -1.0f), 1.0f)), std::atan2(-f.x.z, f.z.z), std::atan2(-f.y.x, f.y.y) };
}

// The right hand on a weapon: the place of the trigger and the axes of the weapon, in the frame of the hand.
struct Grip {
    Vec3 trigger, x, z;
};
inline constexpr Grip kHandgun{ { 0.125f, 0.042f, -0.034f }, { 0.97f, -0.05f, -0.22f }, { 0.10f, 0.97f, 0.25f } };
inline constexpr Grip kLongGun{ { 0.129f, 0.0f, -0.057f }, { 0.95f, -0.24f, -0.17f }, { 0.27f, 0.96f, 0.12f } };
inline constexpr Grip kMelee{ { 0.083f, 0.010f, -0.034f }, { 0.86f, -0.455f, -0.22f }, { 0.50f, 0.84f, 0.25f } }; // the handle, in the hollow of the fist
// The left hand that helps: its wrist from the trigger and its axes, in the frame of the weapon. A long gun has its own wrist.
struct Help {
    Vec3 wrist, x, z;
};
inline constexpr Help kLongHelp{ {}, { 0.68f, -0.72f, -0.10f }, { -0.48f, -0.54f, 0.69f } };
inline constexpr Help kHandgunHelp{ { -0.094f, 0.046f, -0.069f }, { 0.95f, -0.29f, 0.08f }, { -0.30f, -0.90f, 0.31f } };
// The point that the game moves when it guides an arm, in the frame of the right hand. The fist of our clip turns it.
struct Point {
    Vec3 at, x, z;
};
inline constexpr Point kFistPoint{ { 0.050f, 0.010f, -0.008f }, { 0.98f, 0.10f, -0.19f }, { 0.19f, 0.02f, 0.98f } };
inline constexpr Point kOpenPoint{ { 0.071f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } };
// A long gun in a calm pose: the place of the trigger and the axes of the weapon, in the frame of the bone SKEL_SPINE3.
inline constexpr Grip kCarried{ { 0.020f, 0.258f, 0.076f }, { -0.34f, 0.51f, 0.79f }, { 0.87f, -0.14f, 0.47f } };
inline constexpr Vec3 kTriggerFromShoulder{ 0.355f, 0.023f, -0.032f }; // frame of a long gun with its stock at the right shoulder
inline constexpr float kMeasuredArmM = 0.51f;                          // of the person who was measured
inline constexpr float kStretch = 1.05f;                               // as far as the game lets an arm go

inline const s6::world::HandItem& Item(int item) noexcept { return s6::world::kHandItems[static_cast<std::size_t>(item)]; }
inline bool IsLong(int item) noexcept { return Item(item).kind == s6::world::ItemKind::LongGun; }
inline Vec3 Trigger(int item) noexcept { return { Item(item).trigger[0], Item(item).trigger[1], Item(item).trigger[2] }; }
inline const Grip& GripOf(int item) noexcept {
    return IsLong(item) ? kLongGun : Item(item).kind == s6::world::ItemKind::Handgun ? kHandgun : kMelee;
}

// The same for the left hand. Something seen from the hand is mirrored across z, something seen from the weapon across y.
inline Vec3 FromHand(const Vec3& v, bool left) noexcept { return { v.x, v.y, left ? -v.z : v.z }; }
inline Vec3 FromWeapon(const Vec3& v, bool mirrored) noexcept { return { v.x, mirrored ? -v.y : v.y, v.z }; }
inline Frame InHand(int item, bool left) noexcept { return Along(FromHand(GripOf(item).x, left), FromHand(GripOf(item).z, left)); }
inline Frame PointInHand(const Point& p, bool left) noexcept {
    return Along(FromHand(p.x, left), left ? Vec3{ -p.z.x, -p.z.y, p.z.z } : p.z);
}

// The weapon on the bone SKEL_R_HAND or SKEL_L_HAND.
inline Placing InPalm(int item, bool left) noexcept {
    const Frame weapon = InHand(item, left);
    return { Plus(FromHand(GripOf(item).trigger, left), Turn(weapon, Trigger(item)), -1.0f), Angles(weapon) };
}

inline Vec3 Direction(const s6::world::Pose& pose, int item) noexcept { // where the gun points, in the frame of the person
    const float yaw = (IsLong(item) ? pose.longYawDeg : pose.yawDeg) * kRad;
    const float pitch = pose.pitchDeg * kRad;
    return { -std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch) };
}

// The guide of the hand that has the grip, for a weapon turned so with its trigger there.
inline Placing Gripping(int item, bool left, const Point& point, const Vec3& trigger, const Frame& weapon) noexcept {
    const Frame hand = Turn(weapon, Inverse(InHand(item, left)));
    const Vec3 fromTrigger = Turn(hand, FromHand(Plus(point.at, GripOf(item).trigger, -1.0f), left));
    return { Plus(trigger, fromTrigger), Angles(Turn(hand, PointInHand(point, left))) };
}

// The guide of an arm that aims, in the frame of the person. shoulder: the same frame. armM: shoulder to wrist.
inline Placing Aimed(int item, bool left, const Point& point, const Vec3& shoulder, float armM, const Vec3& direction) noexcept {
    const Frame weapon = Along(direction, { 0.0f, 0.0f, 1.0f });
    if (IsLong(item)) {
        const Vec3 fromShoulder = Turn(weapon, FromWeapon(kTriggerFromShoulder, left));
        return Gripping(item, left, point, Plus(shoulder, fromShoulder, armM / kMeasuredArmM), weapon);
    }
    return { Plus(shoulder, direction, (armM + point.at.x) * kStretch), Gripping(item, left, point, {}, weapon).rot };
}

// The guide of the hand that helps the other one, in the frame of the weapon.
inline Placing Helping(int item, bool left, const Point& point) noexcept {
    const Help& h = IsLong(item) ? kLongHelp : kHandgunHelp;
    const auto& s = Item(item).support;
    const Vec3 wrist = IsLong(item) ? Vec3{ s[0], s[1], s[2] } : h.wrist;
    const Vec3 z = FromWeapon(h.z, !left);
    const Frame hand = Along(FromWeapon(h.x, !left), Plus({}, z, left ? 1.0f : -1.0f));
    return { Plus(Plus(Trigger(item), FromWeapon(wrist, !left)), Turn(hand, FromHand(point.at, left))),
             Angles(Turn(hand, PointInHand(point, left))) };
}

enum class Arm : unsigned char { Free, Aims, Carries, Helps }; // Free: the clip has it
struct Plan {
    const s6::world::PoseClip* layer = nullptr; // on top of the pose, for the hands
    std::array<Arm, 2> arms{};                  // right, left
};

inline constexpr s6::world::PoseClip kFist{ "gameplay@behaviors@hands@_legacy@base", "fist", 0.5f };
inline constexpr s6::world::PoseClip kCarry{ "gameplay@ai_combat@cop_f@longarm@base@standing@hold@idle@stance_lw@rh_2h", "hb_idle_def",
                                             0.2f, "BothArms_filter" };
inline constexpr s6::world::PoseClip kShoulder{ "gameplay@ai_combat@cop_f@longarm@base@standing@aim@idle@stance_lw", "aim_def_front",
                                                0.2f, "BothArms_filter" };

// One rule for every pose, person and weapon. items: right, left. A long gun is always the right item, alone.
inline Plan PlanFor(int pose, const std::array<int, 2>& items) noexcept {
    const s6::world::Pose& p = s6::world::kPoses[static_cast<std::size_t>(pose)];
    const auto isGun = [](int item) { return Item(item).kind == s6::world::ItemKind::Handgun; };
    if (IsLong(items[0])) {
        if (p.leftShoulder) {
            return { &kFist, { Arm::Helps, Arm::Aims } };
        }
        if (p.grips) {
            return { nullptr, { Arm::Free, Arm::Helps } };
        }
        return { p.aims ? &kShoulder : &kCarry, { p.aims ? Arm::Aims : Arm::Carries, Arm::Helps } };
    }
    if ((items[0] == 0 && items[1] == 0) || (p.grips && items[1] == 0)) {
        return {};
    }
    if (p.grips && items[0] == 0 && isGun(items[1])) {
        return { &kFist, { Arm::Helps, Arm::Aims } }; // the clip aims with the right hand: it goes to the left one
    }
    return { &kFist, { p.aims && isGun(items[0]) ? Arm::Aims : Arm::Free, p.aims && isGun(items[1]) ? Arm::Aims : Arm::Free } };
}

} // namespace s6::hold
