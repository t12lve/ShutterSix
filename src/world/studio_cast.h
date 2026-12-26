// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Poses, expressions, face marks and hand items of the character, and the peds that ShutterSix adds for a picture.
// They live while FreeCam or native Photo Mode is open, plus kLingerSec: opening Photo Mode closes FreeCam.
// Only peds created here are ever deleted.

#include "../rage/ped_spawn.h"
#include "pose_catalog.h"
#include "weapon_hold.h"
#include "../rage/vise_sdk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vc {

inline constexpr int kMaxCast = 8;

// Binary-verified RAGE9 (1.0.2.1) look-at target descriptor shared by
// TASK::TASK_LOOK_AT_ENTITY (0x044C7530) and IK::_INVERSE_KINEMATICS_REQUEST_LOOK_AT (0x03E93450).
// MUST be 16-byte aligned (both implementations use aligned vmovaps/vmovdqa reads).
struct alignas(16) LookAtDesc {
    float pos[4]{};              // +0x00: world coord {x,y,z,0} when entity is null, else local offset
    vise::NativeHandle entity{}; // +0x10: {0,0} = look at world coord at +0x00
    int32_t boneTag = -1;        // +0x20: -1 = none
    uint32_t flags = 0u;         // +0x24: bit 14 requires entity; bit 8 keeps IK latched across frames
    uint32_t flagsHi = 0u;       // +0x28: high 32 bits of IK flags (copied as qword from +0x24)
    int32_t durationMs = -1;     // +0x2C: < 0 = indefinite (-1)
    uint16_t ikPriority = 3u;    // +0x30: IK solver priority (> default 2); unread by TASK_LOOK_AT_ENTITY
    uint16_t pad32 = 0u;         // +0x32
    // +0x34..+0x73: engine default table (0x44E1E10 vs .rdata 0x615F8E0 / 0x617D6E0)
    uint32_t defaults[16] = { 1u, 1u, 1u, 0u, 3u, 2u, 2u, 0u, 0u, 0u, 3u, 2u, 3u, 3u, 0u, 0u };
    uint32_t pad74[3]{};         // +0x74..+0x7F: pad to 0x80 bytes
};

static_assert(alignof(LookAtDesc) == 16u);
static_assert(sizeof(LookAtDesc) == 0x80u);
static_assert(offsetof(LookAtDesc, entity) == 0x10u);
static_assert(offsetof(LookAtDesc, boneTag) == 0x20u);
static_assert(offsetof(LookAtDesc, flags) == 0x24u);
static_assert(offsetof(LookAtDesc, durationMs) == 0x2Cu);
static_assert(offsetof(LookAtDesc, ikPriority) == 0x30u);
static_assert(offsetof(LookAtDesc, defaults) == 0x34u);

inline LookAtDesc MakeLookAtDesc(const vise::Vec3& target) noexcept {
    LookAtDesc d{};
    d.pos[0] = target.x;
    d.pos[1] = target.y;
    d.pos[2] = target.z;
    d.pos[3] = 0.0f;
    return d;
}

class StudioCast {
public:
    static constexpr float kLingerSec = 10.0f;
    static constexpr int kCharacter = -1; // actor number of the player character, 0.. = the cast
    static constexpr int32_t kLookAtPriority = 71; // highest accepted priority in 0x2D719F0 ({1,11,21,31,41,51,61,71})

    struct Env {
        vise::NativeHandle character{};
        bool inVehicle = false;
        bool cutscene = false;
        bool stuck = false;    // the world cannot run for a change: native Photo Mode with the character in a vehicle
        bool open = false;     // FreeCam or native Photo Mode
        bool running = true;   // the world moves, so animations advance
        float dt = 0.0f;
    };

    struct Clip { // one that a ped plays
        uint32_t dict = 0u; // 0 = none: the pose is a scenario
        uint32_t name = 0u;
        float phase = 0.0f;
        bool moves = false; // again and again, else it holds one moment
        bool operator==(const Clip&) const = default;
    };

    // Creation of peds and of weapons, replaced by the tests.
    struct Spawner {
        bool (*request)(uint64_t, const vise::Vec3&, float) noexcept = &rage::ped_spawn::Request;
        rage::ped_spawn::State (*poll)(vise::NativeHandle&) noexcept = &rage::ped_spawn::Poll;
        bool (*requestWeapon)(uint32_t, const vise::Vec3&) noexcept = &rage::ped_spawn::RequestWeapon;
        rage::ped_spawn::State (*pollWeapon)(vise::NativeHandle&) noexcept = &rage::ped_spawn::PollWeapon;
    };

    enum Hand : int { kRight, kLeft };

    struct Actor {
        vise::NativeHandle ped{};
        uint64_t model = 0u;
        std::string modelName; // only for a model that is not in s6::world::kPedModels
        int pose = 0; // s6::world::kPoses
        int face = 0; // s6::world::kFaces
        uint32_t marks = 0u; // s6::world::kMarks, one bit for each
        std::array<int, 2> hands{}; // by Hand, s6::world::kHandItems
        vise::Vec3 pos{};         // cast only: the session knows where the character stands
        float headingRad = 0.0f;
    };

    // Each returns nullptr when accepted, else the reason in a few words for a toast.
    const char* SetPose(int actor, int pose) noexcept;
    const char* SetFace(int actor, int face) noexcept;
    const char* SetMarks(int actor, uint32_t marks) noexcept; // the whole set, 0 = clean
    const char* SetHand(int actor, int hand, int item) noexcept; // a long gun takes both hands, and is in the right one
    const char* CopyToEveryone(int actor) noexcept;
    const char* TurnTo(int actor, float headingRad) noexcept;
    const char* SetLookAtCamera(int actor, const vise::Vec3& target) noexcept;
    const char* ClearLookAt(int actor) noexcept;
    const char* Move(int actor, const vise::Vec3& by, float turnRad) noexcept;
    // Model, place, pose, face, marks and hand items. The ped stands on the ground there, at most 2 m higher or lower.
    // fromAbove: whatever the height, for a place in front of the camera.
    const char* Add(const Actor& wanted, bool fromAbove = false);
    const char* Remove(int actor) noexcept;
    void Clear() noexcept;
    void RepeatPose() noexcept; // something moved the character, which stopped its pose

    // One script tick. Seconds that the world must run for a change to show, also while time is held. 0 = no change.
    float Step(const vise_host_api_v1* host, const Env& env);

    const Actor& Character() const noexcept { return character_.view; }
    std::vector<Actor> Cast() const;
    const char* TakeNotice() noexcept; // one message for a toast, or nullptr

    Spawner spawner{};

private:
    enum class Phase : uint8_t { Loading, Queued, Creating, Live, Leaving };

    struct Held {
        int item = 0; // s6::world::kHandItems
        vise::NativeHandle object{};
    };

    struct Slot {
        Actor view{};
        Phase phase = Phase::Live;
        bool poseDirty = false;
        bool turnDirty = false;
        bool moveDirty = false;
        float turnTo = 0.0f;
        float turnBy = 0.0f;
        vise::Vec3 moveBy{};
        bool fromAbove = false;
        bool modelHeld = false; // we asked the game to keep the model in memory
        int posePlaying = 0; // what the ped does, view.pose is what the user wants
        Clip poseClip{};     // with this clip
        float poseWaitSec = 0.0f; // > 0: that pose has not begun yet
        bool poseClearing = false; // cleared the old pose on a running tick; start the new one on the next running tick
        float poseFileSec = 0.0f;  // since we asked for the file of a frozen pose
        std::array<Held, 2> held{}; // by Hand
        std::array<vise::NativeHandle, 2> guides{}; // by Hand: an unseen object, the arm goes to it
        const s6::world::PoseClip* layer = nullptr;  // what the hands play on top of the pose
        bool ownHidden = false;
        float phaseSec = 0.0f;
        const s6::world::FaceClip* clip = nullptr; // nullptr = we leave the face alone
        bool faceDirty = false;
        bool clipPlaying = false;
        float clipSec = 0.0f; // since the clip started, or since we asked for its file
        uint32_t marksOn = 0u; // on the ped now: what the game itself put there is not ours to clean
        bool lookAtActive = false;
        bool lookDirty = false;
        bool aimLook = false; // the eyes are on what the gun points at
        vise::Vec3 lookTarget{};
        float lookSettleSec = 0.0f;
    };

    Slot* Find(int actor) noexcept;
    const char* Refusal(int actor) noexcept;
    float StepSlot(const vise_host_api_v1* host, const Env& env, Slot& slot);
    float StepLookAt(const vise_host_api_v1* host, const Env& env, Slot& slot) noexcept;
    float StepPose(const vise_host_api_v1* host, const Env& env, Slot& slot);
    bool FileReady(const vise_host_api_v1* host, uint32_t dict); // asks for it, and gives it back at the end
    float StepMaking(const vise_host_api_v1* host, const Env& env);
    float StepHands(const vise_host_api_v1* host, Slot& slot);
    bool StepGrip(const vise_host_api_v1* host, const Env& env, Slot& slot);
    static s6::hold::Plan PlanOf(const Slot& slot) noexcept;
    static void StepArms(const vise_host_api_v1* host, Slot& slot) noexcept;
    static void ShowOwnWeapons(const vise_host_api_v1* host, Slot& slot, bool show) noexcept;
    static bool OpenFingers(const vise_host_api_v1* host, Slot& slot) noexcept;
    static void EmptyHands(const vise_host_api_v1* host, Slot& slot) noexcept;
    static void StepMarks(const vise_host_api_v1* host, Slot& slot, uint32_t wanted) noexcept;
    bool StepFace(const vise_host_api_v1* host, const Env& env, Slot& slot);
    float StepCast(const vise_host_api_v1* host, const Env& env);
    void StepOrphan(const vise_host_api_v1* host);
    void Abandon(Slot& slot) noexcept;                        // the creation goes on without us
    void Drop(const vise_host_api_v1* host, Slot& slot);      // deletes the ped, lets the model go
    void Release(const vise_host_api_v1* host);

    Env last_{};
    Slot character_{};
    std::vector<Slot> cast_;
    std::vector<uint32_t> dicts_; // files of animations that we asked the game for
    struct {                      // the weapon that the game makes now, for this hand of this ped
        int item = 0;             // 0 = none, -1 = a guide
        bool guide = false;       // not an item: what an arm goes to
        int hand = kRight;
        vise::NativeHandle ped{}; // not valid: nobody waits for it any more
        float sec = 0.0f;
    } making_;
    bool orphan_ = false;         // a creation we gave up on: delete its ped if it comes
    uint64_t orphanModel_ = 0u;
    float closedSec_ = 0.0f;
    const char* notice_ = nullptr;
};

} // namespace vc
