// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Poses and expressions of the character, and the peds that ShutterSix adds for a picture.
// They live while FreeCam or native Photo Mode is open, plus kLingerSec: opening Photo Mode closes FreeCam.
// Only peds created here are ever deleted.

#include "../rage/ped_spawn.h"
#include "pose_catalog.h"
#include "../rage/vise_sdk.h"

#include <cstdint>
#include <vector>

namespace vc {

inline constexpr int kMaxCast = 8;

class StudioCast {
public:
    static constexpr float kLingerSec = 10.0f;
    static constexpr int kCharacter = -1; // actor number of the player character, 0.. = the cast

    struct Env {
        vise::NativeHandle character{};
        bool inVehicle = false;
        bool cutscene = false;
        bool stuck = false;    // the world cannot run for a change: native Photo Mode with the character in a vehicle
        bool open = false;     // FreeCam or native Photo Mode
        bool running = true;   // the world moves, so animations advance
        float dt = 0.0f;
    };

    // Ped creation, replaced by the tests.
    struct Spawner {
        bool (*request)(uint64_t, const vise::Vec3&, float) noexcept = &rage::ped_spawn::Request;
        rage::ped_spawn::State (*poll)(vise::NativeHandle&) noexcept = &rage::ped_spawn::Poll;
    };

    struct Actor {
        vise::NativeHandle ped{};
        uint64_t model = 0u;
        int pose = 0; // s6::world::kPoses
        int face = 0; // s6::world::kFaces
        vise::Vec3 pos{};         // cast only: the session knows where the character stands
        float headingRad = 0.0f;
    };

    // Each returns nullptr when accepted, else the reason in a few words for a toast.
    const char* SetPose(int actor, int pose) noexcept;
    const char* SetFace(int actor, int face) noexcept;
    const char* CopyToEveryone(int actor) noexcept;
    const char* TurnTo(int actor, float headingRad) noexcept;
    const char* Move(int actor, const vise::Vec3& by, float turnRad) noexcept;
    // Model, place, pose and face. The ped stands on the ground there, at most 2 m higher or lower.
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
        float poseWaitSec = 0.0f; // > 0: that pose has not begun yet
        bool poseClearing = false; // cleared the old pose on a running tick; start the new one on the next running tick
        float phaseSec = 0.0f;
        const s6::world::FaceClip* clip = nullptr; // nullptr = we leave the face alone
        bool faceDirty = false;
        bool clipPlaying = false;
        float clipSec = 0.0f; // since the clip started, or since we asked for its file
    };

    Slot* Find(int actor) noexcept;
    const char* Refusal(int actor) noexcept;
    float StepSlot(const vise_host_api_v1* host, const Env& env, Slot& slot);
    bool StepFace(const vise_host_api_v1* host, const Env& env, Slot& slot);
    float StepCast(const vise_host_api_v1* host, const Env& env);
    void StepOrphan(const vise_host_api_v1* host);
    void Abandon(Slot& slot) noexcept;                        // the creation goes on without us
    void Drop(const vise_host_api_v1* host, Slot& slot);      // deletes the ped, lets the model go
    void Release(const vise_host_api_v1* host);

    Env last_{};
    Slot character_{};
    std::vector<Slot> cast_;
    std::vector<uint32_t> dicts_; // facial files that we asked the game for
    bool orphan_ = false;         // a creation we gave up on: delete its ped if it comes
    uint64_t orphanModel_ = 0u;
    float closedSec_ = 0.0f;
    const char* notice_ = nullptr;
};

} // namespace vc
