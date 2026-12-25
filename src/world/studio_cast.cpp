// SPDX-License-Identifier: GPL-3.0-or-later
#include "studio_cast.h"

#include "../optics/photo_studio_presets.h"
#include "vise_game.hpp"
#include "vise_natives.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace vc {
namespace {

namespace N = vise::natives;
using vise::game::NativeInvoker;
using s6::optics::PhotoJoaat32;
using s6::world::kFaces;
using s6::world::kPoses;

constexpr uint64_t kStartScenarioInPlace = 0xEDD6EAB0ADB4ABC9ull; // 8 cells. The 9-cell variant crashes the game.
constexpr uint64_t kApplyDamagePack = 0x7734F6C0B9206E78ull;
constexpr uint64_t kClearDamagePack = 0xD34A375954DCB0DAull;
constexpr float kFileTimeoutSec = 5.0f;
constexpr float kCreateTimeoutSec = 10.0f;
constexpr float kShowSec = 2.0f;       // a change shows after that. A new ped can come out invisible: shown again as long
constexpr float kLookSettleSec = 1.0f; // wake window for head/eyes to turn toward the camera
constexpr float kLookClearSettleSec = 0.4f; // wake window for gaze to relax back to neutral
constexpr float kPoseStartSec = 12.0f; // the longest wait for a new pose
constexpr float kFaceOverlapSec = 0.4f; // start the clip again before it fades out
constexpr float kMaxStepM = 2.0f;       // more is an edge: a pier, a roof, a bridge
constexpr float kPedMiddleM = 1.0f;     // the position of a ped is its middle
constexpr const char* kStuck = "IN A VEHICLE: DO THIS BEFORE PHOTO MODE";

uint32_t ScenarioHash(int pose) noexcept { return PhotoJoaat32(kPoses[static_cast<std::size_t>(pose)].scenario); }

bool Same(const vise::NativeHandle& a, const vise::NativeHandle& b) noexcept { return a.lo == b.lo && a.hi == b.hi; }

void StartPose(NativeInvoker inv, vise::NativeHandle ped, int pose) noexcept {
    // No CLEAR_PED_TASKS first: in the same tick it cancels the new pose too.
    (void)inv.invoke_void(kStartScenarioInPlace, ped, ScenarioHash(pose), int32_t{ -1 }, false, uint32_t{ 0 }, -1.0f,
                          false);
}

// Only when the ped still plays our pose: the game or the player may have given it something else to do.
// Returns true when tasks were actually cleared.
bool StopPose(NativeInvoker inv, vise::NativeHandle ped, int pose) noexcept {
    if (pose != 0 && inv.call<bool>(N::PED::IS_PED_USING_SCENARIO_HASH, ped, ScenarioHash(pose))) {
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
    // Both TASK::IS_PED_ACTIVE_IN_SCENARIO and TASK::IS_PED_EXITING_SCENARIO read a 2nd bool arg at cell 2.
    return inv.call<bool>(N::PED::IS_PED_USING_SCENARIO_HASH, ped, ScenarioHash(pose)) &&
           inv.call<bool>(N::TASK::IS_PED_ACTIVE_IN_SCENARIO, ped, false) &&
           !inv.call<bool>(N::TASK::IS_PED_EXITING_SCENARIO, ped, false);
}

void DeletePed(const vise_host_api_v1* host, vise::NativeHandle ped) noexcept {
    (void)vise::game::Ped(host, ped).delete_ped(ped, true);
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

const char* StudioCast::CopyToEveryone(int actor) noexcept {
    const Slot* from = Find(actor);
    if (!from) {
        return "UNKNOWN";
    }
    const int pose = from->view.pose;
    const int face = from->view.face;
    const uint32_t marks = from->view.marks;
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
    if (!Same(env.character, character_.view.ped)) { // the player switched character, or it is loading
        const NativeInvoker inv(host);
        if (character_.view.ped.valid() && character_.lookAtActive) {
            (void)inv.invoke_void(N::TASK::TASK_CLEAR_LOOK_AT, character_.view.ped);
        }
        StopPose(inv, character_.view.ped, character_.posePlaying);
        StepMarks(host, character_, 0u);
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
    const float own = character_.view.ped.valid() ? StepSlot(host, env, character_) : 0.0f;
    return (std::max)(own, StepCast(host, env));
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
    if (slot.poseDirty) {
        seconds = kShowSec;
        if (slot.view.pose == 0) {
            slot.poseDirty = false;
            slot.poseClearing = false;
            slot.poseWaitSec = 0.0f;
            (void)StopPose(inv, ped, slot.posePlaying);
            slot.posePlaying = 0;
        } else if (slot.posePlaying != 0) {
            // Clearing and starting in the same tick cancels the new pose too, and clearing on a paused frame
            // would coalesce with StartPose. Clear on a running tick, then start the new pose on the next one.
            if (env.running) {
                const bool cleared = StopPose(inv, ped, slot.posePlaying);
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
    } else if (slot.poseWaitSec > 0.0f) {
        const bool plays = PlaysPose(inv, ped, slot.posePlaying);
        slot.poseWaitSec = plays ? 0.0f : slot.poseWaitSec - (env.running ? env.dt : 0.0f);
        seconds = kShowSec;
    }
    seconds = (std::max)(seconds, StepLookAt(host, env, slot));
    StepMarks(host, slot, slot.view.marks);
    return StepFace(host, env, slot) ? (std::max)(seconds, kShowSec) : seconds;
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
    } else if (!inv.call<bool>(N::STREAMING::HAS_ANIM_DICT_LOADED, dict)) {
        if (std::find(dicts_.begin(), dicts_.end(), dict) == dicts_.end()) {
            dicts_.push_back(dict);
        }
        (void)inv.invoke_void(N::STREAMING::REQUEST_ANIM_DICT, dict);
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
        StopPose(inv, character_.view.ped, character_.posePlaying);
        StepMarks(host, character_, 0u);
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
    for (const uint32_t dict : dicts_) {
        (void)inv.invoke_void(N::STREAMING::REMOVE_ANIM_DICT, dict);
    }
    dicts_.clear();
}

} // namespace vc
