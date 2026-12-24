// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The walls of a Real Box (stage.h) as objects of the game. They block the light of the world, unlike the rest of the
// stage, which the ReShade module draws. They live as the cast does: while FreeCam or native Photo Mode is open, plus
// StudioCast::kLingerSec. Only objects created here are ever moved or deleted.

#include "stage.h"
#include "studio_cast.h"

#include <cstdint>
#include <vector>

namespace vc {

class RealBox {
public:
    static constexpr uint64_t kWallModel = 0x77CAC227B9F81819ull; // prop_am_wall_concrete_backdrop_01a

    struct Env {
        bool open = false; // FreeCam or native Photo Mode
        bool cutscene = false;
        float dt = 0.0f;
        vise::Vec3 park{}; // free place in the sky, near the character: a new wall appears there
    };

    // Object creation, replaced by the tests.
    struct Spawner {
        bool (*request)(uint64_t, const vise::Vec3&) noexcept = &rage::ped_spawn::RequestObject;
        rage::ped_spawn::State (*poll)() noexcept = &rage::ped_spawn::PollObject;
    };

    // One script tick. true = a change needs the world to run for a moment, even while time is held.
    bool Step(const vise_host_api_v1* host, const Env& env, const std::vector<s6::stage::Panel>& wanted);

    int Standing() const noexcept { return static_cast<int>(walls_.size()); }
    const char* TakeNotice() noexcept; // one message for a toast, or nullptr

    Spawner spawner{};

private:
    struct Wall {
        vise::NativeHandle object{};
        s6::stage::Panel at{};
        bool placed = false;
    };

    bool StepCreation(const vise_host_api_v1* host, const Env& env, std::size_t wanted);
    void Fail(const char* why) noexcept;

    std::vector<Wall> walls_;
    bool creating_ = false;
    bool made_ = false;       // the game says that the wall exists, we look for it
    float creationSec_ = 0.0f;
    vise::Vec3 parkedAt_{};
    int parkPlace_ = 0;       // another place for each wall: one that we lost must not be found again
    bool modelHeld_ = false;
    bool gaveUp_ = false;     // until no wall is wanted any more
    float closedSec_ = StudioCast::kLingerSec + 1.0f;
    const char* notice_ = nullptr;
};

} // namespace vc
