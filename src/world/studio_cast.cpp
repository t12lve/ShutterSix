// SPDX-License-Identifier: GPL-3.0-or-later
#include "studio_cast.h"

#include "../optics/photo_studio_presets.h"
#include "vise_game.hpp"
#include "vise_natives.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>

namespace vc {
namespace {

namespace N = vise::natives;
using vise::game::NativeInvoker;
using s6::optics::PhotoJoaat32;
using s6::world::kFaces;
using s6::world::kHandItems;
using s6::world::kPoses;

constexpr uint64_t kStartScenarioInPlace = 0xEDD6EAB0ADB4ABC9ull; // 8 cells. The 9-cell variant crashes the game.
constexpr uint64_t kApplyDamagePack = 0x7734F6C0B9206E78ull;
constexpr uint64_t kClearDamagePack = 0xD34A375954DCB0DAull;
constexpr uint64_t kPlayScriptedAnim = 0xB818030E885E113Aull;
constexpr float kFileTimeoutSec = 5.0f;
constexpr float kCreateTimeoutSec = 10.0f;
constexpr float kShowSec = 2.0f;       // a change shows after that. A new ped can come out invisible: shown again as long
constexpr float kLookSettleSec = 1.0f; // wake window for head/eyes to turn toward the camera
constexpr float kLookClearSettleSec = 0.4f; // wake window for gaze to relax back to neutral
constexpr float kPoseStartSec = 12.0f; // the longest wait for a new pose
constexpr float kFaceOverlapSec = 0.4f; // start the clip again before it fades out
constexpr float kMaxStepM = 2.0f;       // more is an edge: a pier, a roof, a bridge
constexpr float kPedMiddleM = 1.0f;     // the position of a ped is its middle
constexpr float kFrozenLingerSec = 3.0f; // the character of the player must not hang in the air for long
constexpr float kMakeAboveM = 6.0f;     // a weapon comes to the hand one moment after it was made: nobody sees it there
constexpr std::array<const char*, 2> kHandBones = { "PH_R_HAND", "PH_L_HAND" };
constexpr s6::world::PoseClip kGrip{ "gameplay@behaviors@hands@_legacy@base", "fist", 0.5f };
constexpr const char* kStuck = "IN A VEHICLE: DO THIS BEFORE PHOTO MODE";

uint32_t ScenarioHash(int pose) noexcept { return PhotoJoaat32(kPoses[static_cast<std::size_t>(pose)].scenario); }

bool Same(const vise::NativeHandle& a, const vise::NativeHandle& b) noexcept { return a.lo == b.lo && a.hi == b.hi; }

// Holds one moment of a clip. over: on top of what the rest of the body does.
void PlayStill(NativeInvoker inv, vise::NativeHandle ped, const s6::world::PoseClip& clip, bool over) noexcept {
    alignas(16) static std::array<uint8_t, 0x90> desc; // static: when the game reads it is not known
    desc.fill(0u);
    const auto put = [](std::size_t at, auto value) { std::memcpy(desc.data() + at, &value, sizeof(value)); };
    put(0x08, PhotoJoaat32(clip.dict));
    put(0x0C, PhotoJoaat32(clip.name));
    put(0x10, clip.phase);
    put(0x14, 0.0f); // speed
    put(0x18, 1.0f);
    put(0x28, int32_t{ -1 }); // no end
    put(0x38, uint64_t{ over ? 34u : 2u });
    put(0x40, uint64_t{ over ? 1u : 0u });
    put(0x50, -1.0f);
    (void)inv.invoke_void(kPlayScriptedAnim, ped, static_cast<const void*>(desc.data()));
}

bool PlaysClip(NativeInvoker inv, vise::NativeHandle ped, const s6::world::PoseClip& clip) noexcept {
    return inv.call<bool>(N::ENTITY::IS_ENTITY_PLAYING_ANIM, ped, PhotoJoaat32(clip.dict), PhotoJoaat32(clip.name), int32_t{ 1 });
}

const s6::world::PoseClip& ClipOf(int pose) noexcept { return kPoses[static_cast<std::size_t>(pose)].clip; } // dict nullptr = none

void StartPose(NativeInvoker inv, vise::NativeHandle ped, int pose) noexcept {
    if (ClipOf(pose).dict) {
        PlayStill(inv, ped, ClipOf(pose), false);
        return;
    }
    // No CLEAR_PED_TASKS first: in the same tick it cancels the new pose too.
    (void)inv.invoke_void(kStartScenarioInPlace, ped, ScenarioHash(pose), int32_t{ -1 }, false, uint32_t{ 0 }, -1.0f,
                          false);
}

// Only when the ped still plays our pose: the game or the player may have given it something else to do.
// `starting`: a held clip that the game does not report yet. It would start later and never end, so clear it too.
// Returns true when tasks were actually cleared.
bool StopPose(NativeInvoker inv, vise::NativeHandle ped, int pose, bool starting) noexcept {
    if (pose != 0 && (ClipOf(pose).dict ? starting || PlaysClip(inv, ped, ClipOf(pose))
                                        : inv.call<bool>(N::PED::IS_PED_USING_SCENARIO_HASH, ped, ScenarioHash(pose)))) {
        // CLEAR_PED_TASKS would first finish the movement, up to 5 s for a dance.
        (void)vise::game::Task(inv).clear_ped_tasks_immediately(ped, true);
        return true;
    }
    return false;
}

std::optional<float> GroundBelow(const vise_host_api_v1* host, const vise::Vec3& pos) noexcept {
    const vise::game::World world(host);
    // Low first, to stay under a ceiling. Higher when the ground rises.
    const auto low = world.get_ground_z_and_normal({ pos.x, pos.y, pos.z + 1.0f });
    const auto hit = low ? low : world.get_ground_z_and_normal({ pos.x, pos.y, pos.z + 4.0f });
    return hit && std::isfinite(hit->z) ? std::optional<float>(hit->z) : std::nullopt;
}

bool PlaysPose(NativeInvoker inv, vise::NativeHandle ped, int pose) noexcept {
    if (ClipOf(pose).dict) {
        return PlaysClip(inv, ped, ClipOf(pose));
    }
    // Both TASK::IS_PED_ACTIVE_IN_SCENARIO and TASK::IS_PED_EXITING_SCENARIO read a 2nd bool arg at cell 2.
    return inv.call<bool>(N::PED::IS_PED_USING_SCENARIO_HASH, ped, ScenarioHash(pose)) &&
           inv.call<bool>(N::TASK::IS_PED_ACTIVE_IN_SCENARIO, ped, false) &&
           !inv.call<bool>(N::TASK::IS_PED_EXITING_SCENARIO, ped, false);
}

void DeletePed(const vise_host_api_v1* host, vise::NativeHandle ped) noexcept {
    (void)vise::game::Ped(host, ped).delete_ped(ped, true);
}

void DeleteItem(const vise_host_api_v1* host, vise::NativeHandle object) noexcept {
    // The game deletes an object only for the script that owns it, and our tick does not always run in the same script.
    (void)NativeInvoker(host).invoke_void(N::ENTITY::SET_ENTITY_AS_MISSION_ENTITY, object, true, true);
    (void)vise::game::Object(host).delete_object(object);
}

void ReleaseModel(const vise_host_api_v1* host, uint64_t model) noexcept {
    (void)NativeInvoker(host).invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, model);
}

} // namespace

StudioCast::Slot* StudioCast::Find(int actor) noexcept {
    if (actor == kCharacter) {
        return &character_;
    }
    for (Slot& slot : cast_) { // the numbers of Cast()
        if (slot.phase != Phase::Leaving && actor-- == 0) {
            return &slot;
        }
    }
    return nullptr;
}

const char* StudioCast::Refusal(int actor) noexcept {
    if (!Find(actor)) {
        return "UNKNOWN";
    }
    if (last_.cutscene) {
        return "NOT IN A CUTSCENE";
    }
    if (last_.stuck) {
        return kStuck;
    }
    return actor == kCharacter && !last_.character.valid() ? "NO CHARACTER" : nullptr;
}

const char* StudioCast::SetPose(int actor, int pose) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (pose < 0 || pose >= s6::world::kPoseCount) {
        return "UNKNOWN";
    }
    if (actor == kCharacter && last_.inVehicle && pose != 0) {
        return "LEAVE THE VEHICLE";
    }
    Slot* slot = Find(actor);
    slot->poseDirty = (pose != 0 || slot->view.pose != 0);
    slot->view.pose = pose;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::SetFace(int actor, int face) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (face < 0 || face >= s6::world::kFaceCount) {
        return "UNKNOWN";
    }
    Slot* slot = Find(actor);
    slot->faceDirty = (face != 0 || slot->view.face != 0);
    slot->view.face = face;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::SetMarks(int actor, uint32_t marks) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if ((marks & ~s6::world::kAllMarks) != 0u) {
        return "UNKNOWN";
    }
    Find(actor)->view.marks = marks;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::SetHand(int actor, int hand, int item) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (hand < kRight || hand > kLeft || item < 0 || item >= s6::world::kHandItemCount) {
        return "UNKNOWN";
    }
    if (actor == kCharacter && last_.inVehicle && item != 0) {
        return "LEAVE THE VEHICLE";
    }
    Find(actor)->view.hands[static_cast<std::size_t>(hand)] = item;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::CopyToEveryone(int actor) noexcept {
    const Slot* from = Find(actor);
    if (!from) {
        return "UNKNOWN";
    }
    const int pose = from->view.pose;
    const int face = from->view.face;
    const uint32_t marks = from->view.marks;
    const std::array<int, 2> hands = from->view.hands;
    const int count = static_cast<int>(std::count_if(cast_.begin(), cast_.end(),
                                                     [](const Slot& s) { return s.phase != Phase::Leaving; }));
    const char* refused = nullptr; // one refusal, as the character in a vehicle, must not stop the others
    for (int i = kCharacter; i < count; ++i) {
        if (i == actor) {
            continue;
        }
        if (const char* why = SetPose(i, pose)) refused = why;
        if (const char* why = SetFace(i, face)) refused = why;
        if (const char* why = SetMarks(i, marks)) refused = why;
        for (const int hand : { kRight, kLeft }) {
            if (const char* why = SetHand(i, hand, hands[static_cast<std::size_t>(hand)])) refused = why;
        }
    }
    return refused;
}

const char* StudioCast::TurnTo(int actor, float headingRad) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (actor == kCharacter && last_.inVehicle) {
        return "LEAVE THE VEHICLE";
    }
    Slot* slot = Find(actor);
    slot->turnTo = headingRad;
    slot->turnDirty = true;
    return nullptr;
}

const char* StudioCast::SetLookAtCamera(int actor, const vise::Vec3& target) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (!vise::game::is_finite(target)) {
        return "NO CAMERA";
    }
    Slot* slot = Find(actor);
    slot->lookAtActive = true;
    slot->lookDirty = true;
    slot->lookTarget = target;
    slot->lookSettleSec = kLookSettleSec;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::ClearLookAt(int actor) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    Slot* slot = Find(actor);
    const bool wasActive = slot->lookAtActive;
    slot->lookAtActive = false;
    slot->lookDirty = true;
    slot->lookSettleSec = wasActive ? kLookClearSettleSec : 0.0f;
    closedSec_ = 0.0f;
    return nullptr;
}

const char* StudioCast::Move(int actor, const vise::Vec3& by, float turnRad) noexcept {
    if (const char* why = Refusal(actor)) {
        return why;
    }
    if (actor == kCharacter && last_.inVehicle) {
        return "LEAVE THE VEHICLE";
    }
    Slot* slot = Find(actor);
    slot->moveBy = { slot->moveBy.x + by.x, slot->moveBy.y + by.y, slot->moveBy.z + by.z };
    slot->turnBy += turnRad;
    slot->moveDirty = true;
    return nullptr;
}

const char* StudioCast::Add(const Actor& wanted, bool fromAbove) {
    if (last_.cutscene) {
        return "NOT IN A CUTSCENE";
    }
    if (last_.stuck) {
        return kStuck;
    }
    if (std::count_if(cast_.begin(), cast_.end(), [](const Slot& s) { return s.phase != Phase::Leaving; }) >= kMaxCast) {
        return "CAST FULL";
    }
    Slot slot{};
    slot.phase = Phase::Loading;
    slot.view = wanted;
    slot.view.ped = {};
    slot.fromAbove = fromAbove;
    slot.poseDirty = wanted.pose != 0;
    slot.faceDirty = wanted.face != 0;
    cast_.push_back(slot);
    closedSec_ = 0.0f;
    return nullptr;
}

void StudioCast::Clear() noexcept {
    while (!Remove(0)) {
    }
}

void StudioCast::RepeatPose() noexcept {
    character_.poseDirty = character_.poseDirty || character_.posePlaying != 0;
}

const char* StudioCast::Remove(int actor) noexcept {
    Slot* slot = Find(actor);
    if (!slot || actor == kCharacter) {
        return "UNKNOWN";
    }
    Abandon(*slot);
    slot->phase = Phase::Leaving;
    return nullptr;
}

void StudioCast::Abandon(Slot& slot) noexcept {
    if (slot.phase == Phase::Creating) {
        orphan_ = true;
        orphanModel_ = slot.view.model;
        slot.modelHeld = false; // the creation still needs it
    }
}

void StudioCast::Drop(const vise_host_api_v1* host, Slot& slot) {
    EmptyHands(host, slot);
    if (slot.view.ped.valid()) {
        DeletePed(host, slot.view.ped);
    }
    if (slot.modelHeld) {
        ReleaseModel(host, slot.view.model);
    }
}

std::vector<StudioCast::Actor> StudioCast::Cast() const {
    std::vector<Actor> out;
    for (const Slot& slot : cast_) {
        if (slot.phase != Phase::Leaving) {
            out.push_back(slot.view);
        }
    }
    return out;
}

const char* StudioCast::TakeNotice() noexcept {
    const char* n = notice_;
    notice_ = nullptr;
    return n;
}

float StudioCast::Step(const vise_host_api_v1* host, const Env& env) {
    last_ = env;
    StepOrphan(host);
    const float made = StepMaking(host, env);
    if (!Same(env.character, character_.view.ped)) { // the player switched character, or it is loading
        const NativeInvoker inv(host);
        if (character_.view.ped.valid() && character_.lookAtActive) {
            (void)inv.invoke_void(N::TASK::TASK_CLEAR_LOOK_AT, character_.view.ped);
        }
        StopPose(inv, character_.view.ped, character_.posePlaying, character_.poseWaitSec > 0.0f);
        StepMarks(host, character_, 0u);
        EmptyHands(host, character_);
        character_ = {};
        character_.view.ped = env.character;
        if (env.character.valid()) {
            character_.view.model = NativeInvoker(host).call<uint64_t>(N::ENTITY::GET_ENTITY_MODEL, env.character);
        }
    }
    closedSec_ = env.open ? 0.0f : closedSec_ + (env.running ? env.dt : 0.0f); // the way to Photo Mode goes through a menu
    if (env.cutscene || closedSec_ > kLingerSec) {
        Release(host);
        return 0.0f;
    }
    if (closedSec_ > kFrozenLingerSec && character_.view.pose != 0 && ClipOf(character_.view.pose).dict) {
        character_.view.pose = 0;
        character_.poseDirty = true;
    }
    const float own = character_.view.ped.valid() ? StepSlot(host, env, character_) : 0.0f;
    return (std::max)({ made, own, StepCast(host, env) });
}

float StudioCast::StepSlot(const vise_host_api_v1* host, const Env& env, Slot& slot) {
    const NativeInvoker inv(host);
    const vise::NativeHandle ped = slot.view.ped;
    float seconds = 0.0f;
    if (slot.turnDirty || slot.moveDirty) {
        const vise::game::Entity entity(host, ped);
        const float heading = (slot.turnDirty ? slot.turnTo : entity.heading_rad()) + slot.turnBy;
        const vise::Vec3 from = entity.coords(true);
        vise::Vec3 to{ from.x + slot.moveBy.x, from.y + slot.moveBy.y, from.z + slot.moveBy.z };
        if (slot.moveDirty && (slot.moveBy.x != 0.0f || slot.moveBy.y != 0.0f)) {
            const auto before = GroundBelow(host, from);
            const auto after = GroundBelow(host, to);
            if (after && before && std::fabs(*after - *before) <= kMaxStepM) {
                to.z += *after - *before;
            } else { // an edge, or nothing to stand on: turn only
                to = from;
                notice_ = "NO GROUND HERE";
            }
        }
        (void)entity.set_coords_and_heading(to, heading); // SET_ENTITY_HEADING does nothing during a pose
        slot.turnDirty = false;
        slot.moveDirty = false;
        slot.turnBy = 0.0f;
        slot.moveBy = {};
        slot.poseDirty = slot.poseDirty || slot.posePlaying != 0; // the pose holds the old place until it starts again
        seconds = kShowSec;
    }
    seconds = (std::max)(seconds, StepPose(host, env, slot));
    seconds = (std::max)(seconds, StepHands(host, slot));
    if (StepGrip(host, env, slot)) seconds = kShowSec;
    seconds = (std::max)(seconds, StepLookAt(host, env, slot));
    StepMarks(host, slot, slot.view.marks);
    return StepFace(host, env, slot) ? (std::max)(seconds, kShowSec) : seconds;
}

float StudioCast::StepPose(const vise_host_api_v1* host, const Env& env, Slot& slot) {
    const NativeInvoker inv(host);
    const vise::NativeHandle ped = slot.view.ped;
    if (slot.poseDirty) {
        const s6::world::PoseClip& next = ClipOf(slot.view.pose);
        if (next.dict && !FileReady(host, PhotoJoaat32(next.dict))) { // the old pose stays on until then
            slot.poseFileSec += env.dt;
            if (slot.poseFileSec <= kFileTimeoutSec) {
                return 0.0f;
            }
            notice_ = "POSE NOT LOADED";
            slot.view.pose = 0;
        }
        slot.poseFileSec = 0.0f;
        if (slot.view.pose == 0) {
            slot.poseDirty = false;
            slot.poseClearing = false;
            (void)StopPose(inv, ped, slot.posePlaying, slot.poseWaitSec > 0.0f);
            slot.poseWaitSec = 0.0f;
            slot.posePlaying = 0;
        } else if (slot.posePlaying != 0) {
            // Clearing and starting in the same tick cancels the new pose too, and clearing on a paused frame
            // would coalesce with StartPose. Clear on a running tick, then start the new pose on the next one.
            if (env.running) {
                const bool cleared = StopPose(inv, ped, slot.posePlaying, slot.poseWaitSec > 0.0f);
                slot.posePlaying = 0;
                slot.poseWaitSec = 0.0f;
                if (cleared) {
                    slot.poseClearing = true;
                } else {
                    slot.poseDirty = false;
                    slot.poseClearing = false;
                    slot.poseWaitSec = kPoseStartSec;
                    StartPose(inv, ped, slot.view.pose);
                    slot.posePlaying = slot.view.pose;
                    if (slot.lookAtActive) slot.lookDirty = true;
                }
            }
        } else if (!slot.poseClearing || env.running) {
            slot.poseClearing = false;
            slot.poseDirty = false;
            slot.poseWaitSec = kPoseStartSec;
            StartPose(inv, ped, slot.view.pose);
            slot.posePlaying = slot.view.pose;
            if (slot.lookAtActive) slot.lookDirty = true;
        }
        return kShowSec;
    }
    if (slot.poseWaitSec > 0.0f) {
        const bool plays = PlaysPose(inv, ped, slot.posePlaying);
        slot.poseWaitSec = plays ? 0.0f : slot.poseWaitSec - (env.running ? env.dt : 0.0f);
        return kShowSec;
    }
    return 0.0f;
}

bool StudioCast::FileReady(const vise_host_api_v1* host, uint32_t dict) {
    const NativeInvoker inv(host);
    if (inv.call<bool>(N::STREAMING::HAS_ANIM_DICT_LOADED, dict)) {
        return true;
    }
    if (std::find(dicts_.begin(), dicts_.end(), dict) == dicts_.end()) {
        dicts_.push_back(dict);
    }
    (void)inv.invoke_void(N::STREAMING::REQUEST_ANIM_DICT, dict);
    return false;
}

// The weapon goes to the hand that asked for it. Nobody wants it any more: it goes away.
float StudioCast::StepMaking(const vise_host_api_v1* host, const Env& env) {
    if (making_.item == 0) {
        return 0.0f;
    }
    const auto hand = static_cast<std::size_t>(making_.hand);
    const auto waits = [&](const Slot& s) {
        return making_.ped.valid() && Same(s.view.ped, making_.ped) && s.phase == Phase::Live &&
               s.view.hands[hand] == making_.item;
    };
    Slot* slot = waits(character_) ? &character_ : nullptr;
    for (Slot& s : cast_) {
        slot = waits(s) ? &s : slot;
    }
    vise::NativeHandle object{};
    const auto state = spawner.pollWeapon(object);
    if (state == rage::ped_spawn::State::Waiting) {
        making_.sec += env.dt;
        if (slot && making_.sec > kCreateTimeoutSec) {
            slot->view.hands[hand] = 0;
            making_.ped = {};
            notice_ = "NO ANSWER FROM THE GAME";
        }
        return 0.0f;
    }
    const NativeInvoker inv(host);
    const int item = making_.item;
    making_ = {};
    const int32_t bone = slot ? inv.call<int32_t>(N::ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME, slot->view.ped, PhotoJoaat32(kHandBones[hand]))
                              : -1;
    if (state == rage::ped_spawn::State::Ready && bone >= 0) {
        (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COLLISION, object, false, false, false);
        (void)inv.invoke_void(N::ENTITY::ATTACH_ENTITY_TO_ENTITY, object, slot->view.ped, bone, vise::Vec3{ 0.07f, 0.0f, 0.0f },
                              vise::Vec3{ -1.5708f, 0.0f, 0.0f }, false, false, false, true, int32_t{ 2 });
        slot->held[hand] = { item, object };
        return kShowSec;
    }
    if (state == rage::ped_spawn::State::Ready) {
        DeleteItem(host, object);
    }
    if (slot) {
        slot->view.hands[hand] = 0;
        notice_ = "THE GAME REFUSED THE ITEM";
    }
    return 0.0f;
}

float StudioCast::StepHands(const vise_host_api_v1* host, Slot& slot) {
    float seconds = 0.0f;
    for (const int hand : { kRight, kLeft }) {
        const auto h = static_cast<std::size_t>(hand);
        Held& held = slot.held[h];
        const int wanted = slot.view.hands[h];
        if (held.item != wanted && held.item != 0) {
            DeleteItem(host, held.object);
            held = {};
            seconds = kShowSec;
        }
        if (wanted == 0 || held.item != 0 || making_.item != 0) {
            continue;
        }
        const vise::Vec3 at = vise::game::Entity(host, slot.view.ped).coords(true);
        if (spawner.requestWeapon(PhotoJoaat32(kHandItems[static_cast<std::size_t>(wanted)].preset), { at.x, at.y, at.z + kMakeAboveM })) {
            making_.item = wanted;
            making_.hand = hand;
            making_.ped = slot.view.ped;
        } else {
            slot.view.hands[h] = 0;
            notice_ = "ITEMS NOT AVAILABLE";
        }
    }
    return seconds;
}

bool StudioCast::OpenFingers(const vise_host_api_v1* host, Slot& slot) noexcept {
    const bool was = slot.gripping && slot.view.ped.valid();
    slot.gripping = false;
    if (was) {
        (void)NativeInvoker(host).invoke_void(N::ENTITY::STOP_ENTITY_ANIM, slot.view.ped, PhotoJoaat32(kGrip.dict),
                                              PhotoJoaat32(kGrip.name), 0.0f);
    }
    return was;
}

// Closes the fingers on what the hands hold, except in a pose that does it already.
bool StudioCast::StepGrip(const vise_host_api_v1* host, const Env& env, Slot& slot) {
    const NativeInvoker inv(host);
    const bool holds = slot.held[kRight].item != 0 || slot.held[kLeft].item != 0;
    if (!holds || kPoses[static_cast<std::size_t>(slot.posePlaying)].grips) {
        return OpenFingers(host, slot);
    }
    // A change of the pose also opens the hands: close them again after it.
    if (slot.poseDirty || slot.poseWaitSec > 0.0f || (slot.gripping && !env.running) || PlaysClip(inv, slot.view.ped, kGrip) ||
        !FileReady(host, PhotoJoaat32(kGrip.dict))) {
        return false;
    }
    PlayStill(inv, slot.view.ped, kGrip, true);
    const bool first = !slot.gripping;
    slot.gripping = true;
    return first;
}

void StudioCast::EmptyHands(const vise_host_api_v1* host, Slot& slot) noexcept {
    (void)OpenFingers(host, slot);
    for (Held& held : slot.held) {
        if (held.item != 0) {
            DeleteItem(host, held.object);
        }
        held = {};
    }
}

float StudioCast::StepLookAt(const vise_host_api_v1* host, const Env& env, Slot& slot) noexcept {
    const NativeInvoker inv(host);
    const vise::NativeHandle ped = slot.view.ped;
    const bool dirty = slot.lookDirty;
    if (dirty) {
        slot.lookDirty = false;
        if (slot.lookAtActive) {
            const LookAtDesc desc = MakeLookAtDesc(slot.lookTarget);
            (void)inv.invoke_void(N::TASK::TASK_LOOK_AT_ENTITY, ped, &desc, uint64_t{ 0 }, kLookAtPriority, false,
                                  int32_t{ 0 }, uint64_t{ 0 });
        } else {
            (void)inv.invoke_void(N::TASK::TASK_CLEAR_LOOK_AT, ped);
        }
    }
    // IK::_INVERSE_KINEMATICS_REQUEST_LOOK_AT is per-frame (solver clears +0x17E every frame when flags & 0x100 == 0),
    // so re-issuing on running ticks keeps gaze active even while a scenario pose blocks the secondary AI task.
    if (slot.lookAtActive && env.running) {
        const LookAtDesc desc = MakeLookAtDesc(slot.lookTarget);
        (void)inv.invoke_void(N::IK::_INVERSE_KINEMATICS_REQUEST_LOOK_AT, ped, &desc);
    }
    if (dirty) {
        return slot.lookSettleSec;
    }
    if (slot.lookSettleSec > 0.0f) {
        slot.lookSettleSec = (std::max)(slot.lookSettleSec - env.dt, 0.0f);
        return slot.lookSettleSec;
    }
    return 0.0f;
}

// A mark shows and goes at once, also while time is held or in native Photo Mode.
void StudioCast::StepMarks(const vise_host_api_v1* host, Slot& slot, uint32_t wanted) noexcept {
    const NativeInvoker inv(host);
    for (std::size_t i = 0; i < s6::world::kMarks.size(); ++i) {
        const uint32_t bit = 1u << i;
        if (((slot.marksOn ^ wanted) & bit) == 0u) {
            continue;
        }
        if (wanted & bit) {
            (void)inv.invoke_void(kApplyDamagePack, slot.view.ped, s6::world::kMarks[i].pack, 1.0f, 1.0f);
        } else {
            (void)inv.invoke_void(kClearDamagePack, slot.view.ped, s6::world::kMarks[i].pack, false);
        }
    }
    slot.marksOn = wanted;
}

bool StudioCast::StepFace(const vise_host_api_v1* host, const Env& env, Slot& slot) {
    const NativeInvoker inv(host);
    if (slot.faceDirty) {
        const s6::world::Face& face = kFaces[static_cast<std::size_t>(slot.view.face)];
        slot.clip = inv.call<bool>(N::PED::IS_PED_MALE, slot.view.ped) ? &face.male : &face.female;
        slot.faceDirty = false;
        slot.clipPlaying = false;
        slot.clipSec = 0.0f;
    }
    if (!slot.clip) {
        return false;
    }
    const uint32_t dict = PhotoJoaat32(slot.clip->dict);
    if (slot.clipPlaying) {
        slot.clipSec += env.running ? env.dt : 0.0f;
        if (slot.clipSec < slot.clip->seconds - kFaceOverlapSec) {
            return false;
        }
        if (slot.view.face == 0) {
            slot.clip = nullptr; // the neutral clip ran: the game has its face back
            return false;
        }
    } else if (!FileReady(host, dict)) {
        slot.clipSec += env.dt;
        if (slot.clipSec > kFileTimeoutSec) {
            slot.clip = nullptr;
            slot.view.face = 0;
            notice_ = "EXPRESSION NOT LOADED";
        }
        return false;
    }
    const bool first = !slot.clipPlaying;
    (void)inv.invoke_void(N::PED::PLAY_FACIAL_ANIM, slot.view.ped, PhotoJoaat32(slot.clip->name), dict);
    slot.clipPlaying = true;
    slot.clipSec = 0.0f;
    return first;
}

void StudioCast::StepOrphan(const vise_host_api_v1* host) {
    if (!orphan_) {
        return;
    }
    vise::NativeHandle ped{};
    const auto state = spawner.poll(ped);
    if (state == rage::ped_spawn::State::Ready) {
        DeletePed(host, ped);
    }
    orphan_ = (state == rage::ped_spawn::State::Waiting);
    if (!orphan_) {
        ReleaseModel(host, orphanModel_);
    }
}

float StudioCast::StepCast(const vise_host_api_v1* host, const Env& env) {
    const NativeInvoker inv(host);
    float seconds = 0.0f;
    bool creating = orphan_ || std::any_of(cast_.begin(), cast_.end(),
                                           [](const Slot& s) { return s.phase == Phase::Creating; });
    for (Slot& slot : cast_) {
        slot.phaseSec += env.dt;
        const auto fail = [&](const char* why) {
            notice_ = why;
            slot.view.ped = {};
            slot.phase = Phase::Leaving;
        };
        const auto enter = [&](Phase phase) {
            slot.phase = phase;
            slot.phaseSec = 0.0f;
        };
        if (slot.phase == Phase::Loading) {
            if (!slot.view.modelName.empty() && !inv.call<bool>(N::STREAMING::IS_MODEL_A_PED, slot.view.model)) {
                fail("NO SUCH PERSON");
                continue;
            }
            slot.modelHeld = true;
            if (inv.call<bool>(N::STREAMING::HAS_MODEL_LOADED, slot.view.model)) {
                enter(Phase::Queued);
            } else if (slot.phaseSec > kCreateTimeoutSec) {
                fail("MODEL NOT LOADED");
            } else {
                (void)inv.invoke_void(N::STREAMING::REQUEST_MODEL, slot.view.model);
            }
        }
        if (slot.phase == Phase::Queued && !creating) {
            const auto ground = GroundBelow(host, slot.view.pos);
            if (!ground || (!slot.fromAbove && std::fabs(*ground + kPedMiddleM - slot.view.pos.z) > kMaxStepM)) {
                fail("NO GROUND HERE");
                continue;
            }
            slot.view.pos.z = *ground + kPedMiddleM;
            // The game takes the place of the feet.
            if (spawner.request(slot.view.model, { slot.view.pos.x, slot.view.pos.y, *ground }, slot.view.headingRad)) {
                creating = true;
                enter(Phase::Creating);
            } else {
                fail("PEDS NOT AVAILABLE");
            }
        } else if (slot.phase == Phase::Queued && slot.phaseSec > 3.0f * kCreateTimeoutSec) {
            fail("NO ANSWER FROM THE GAME");
        } else if (slot.phase == Phase::Creating) {
            seconds = (std::max)(seconds, kShowSec);
            vise::NativeHandle ped{};
            const auto state = spawner.poll(ped);
            if (state == rage::ped_spawn::State::Ready) {
                slot.view.ped = ped;
                (void)inv.invoke_void(N::ENTITY::SET_ENTITY_AS_MISSION_ENTITY, ped, true, true);
                (void)inv.invoke_void(N::PED::SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, ped, true);
                ReleaseModel(host, slot.view.model);
                slot.modelHeld = false;
                enter(Phase::Live);
            } else if (state != rage::ped_spawn::State::Waiting) {
                fail("THE GAME REFUSED THE PED");
            } else if (slot.phaseSec > kCreateTimeoutSec) {
                Abandon(slot);
                fail("NO ANSWER FROM THE GAME");
            }
        } else if (slot.phase == Phase::Live) {
            const vise::game::Ped ped(host, slot.view.ped);
            if (!ped.exists()) {
                slot.view.ped = {};
                slot.phase = Phase::Leaving; // the game removed it
                continue;
            }
            if (slot.phaseSec < kShowSec) {
                (void)ped.set_visible(true);
            }
            seconds = (std::max)(seconds, StepSlot(host, env, slot));
            slot.view.pos = ped.coords(true);
            slot.view.headingRad = ped.heading_rad();
        }
    }
    for (Slot& slot : cast_) {
        if (slot.phase == Phase::Leaving) {
            seconds = slot.view.ped.valid() ? (std::max)(seconds, kShowSec) : seconds;
            Drop(host, slot);
        }
    }
    std::erase_if(cast_, [](const Slot& s) { return s.phase == Phase::Leaving; });
    return seconds;
}

void StudioCast::Release(const vise_host_api_v1* host) {
    const NativeInvoker inv(host);
    if (character_.view.ped.valid()) {
        if (character_.lookAtActive) {
            (void)inv.invoke_void(N::TASK::TASK_CLEAR_LOOK_AT, character_.view.ped);
        }
        StopPose(inv, character_.view.ped, character_.posePlaying, character_.poseWaitSec > 0.0f);
        StepMarks(host, character_, 0u);
        EmptyHands(host, character_);
        const s6::world::FaceClip& neutral = kFaces[0].male;
        if (character_.clip && inv.call<bool>(N::STREAMING::HAS_ANIM_DICT_LOADED, PhotoJoaat32(neutral.dict))) {
            (void)inv.invoke_void(N::PED::PLAY_FACIAL_ANIM, character_.view.ped, PhotoJoaat32(neutral.name),
                                  PhotoJoaat32(neutral.dict));
        }
    }
    Actor same{};
    same.ped = character_.view.ped;
    same.model = character_.view.model;
    character_ = {};
    character_.view = same;
    for (Slot& slot : cast_) {
        Abandon(slot);
        Drop(host, slot);
    }
    cast_.clear();
    making_.ped = {};
    for (const uint32_t dict : dicts_) {
        (void)inv.invoke_void(N::STREAMING::REMOVE_ANIM_DICT, dict);
    }
    dicts_.clear();
}

} // namespace vc
