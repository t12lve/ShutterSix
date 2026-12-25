// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The walls of the stage that are objects of the game (GamePanels in stage.h). They block the light of the world, unlike
// what the ReShade module draws. They live as the cast does: while FreeCam or native Photo Mode is open, plus
// StudioCast::kLingerSec. Only objects created here are ever moved or deleted.

#include "stage.h"
#include "studio_cast.h"

#include "../rage/material.h"

#include <cstdint>
#include <vector>

namespace vc {

class RealBox {
public:
    struct Env {
        bool open = false; // FreeCam or native Photo Mode
        bool running = true; // no menu holds the world
        float dt = 0.0f;
        vise::Vec3 park{}; // free place in the sky, near the character: a new wall appears there
    };

    // Object creation, replaced by the tests.
    struct Spawner {
        bool (*request)(uint64_t, const vise::Vec3&) noexcept = &rage::ped_spawn::RequestObject;
        rage::ped_spawn::State (*poll)() noexcept = &rage::ped_spawn::PollObject;
    };

    // The colour of a wall of light, replaced by the tests.
    struct Painter {
        bool (*read)(const vise::NativeHandle&, rage::material::Look&) noexcept = &rage::material::Read;
        bool (*write)(const vise::NativeHandle&, const rage::material::Look&) noexcept = &rage::material::Write;
    };

    // One script tick. true = a change needs the world to run for a moment, even while time is held.
    bool Step(const vise_host_api_v1* host, const Env& env, const std::vector<s6::stage::Panel>& wanted);

    int Standing() const noexcept { return static_cast<int>(walls_.size()); }
    const char* TakeNotice() noexcept; // one message for a toast, or nullptr

    Spawner spawner{};
    Painter painter{};

private:
    struct Wall {
        vise::NativeHandle object{};
        s6::stage::Panel at{};
        bool placed = false;
    };
    // What the game had before us, for each model that we coloured: all its objects share it.
    struct Paint {
        uint64_t model = 0u;
        rage::material::Look was{};
        rage::material::Look now{};
        bool ours = false;
        uint32_t tick = 0u; // of the last wall that asked for it
    };

    bool StepCreation(const vise_host_api_v1* host, const Env& env, const std::vector<s6::stage::Panel>& wanted,
                      std::size_t count);
    void Remove(const vise_host_api_v1* host, std::size_t index);
    void StepPaint(const s6::stage::Panel& wanted, const Wall& wall, float dt);
    void Fail(const char* why) noexcept;

    std::vector<Wall> walls_;   // the first ones of the list that is wanted, in the same order
    std::vector<Paint> paints_;
    float unpaintedSec_ = 0.0f;
    bool paintRefused_ = false; // until FreeCam opens again
    uint32_t tick_ = 0u;
    bool creating_ = false;
    bool made_ = false;       // the game says that the wall exists, we look for it
    float creationSec_ = 0.0f;
    vise::Vec3 parkedAt_{};
    int parkPlace_ = 0;       // another place for each wall: one that we lost must not be found again
    uint64_t making_ = 0u;    // the model of the creation that runs
    uint64_t modelHeld_ = 0u; // 0 = none
    bool gaveUp_ = false;     // until no wall is wanted any more
    float closedSec_ = StudioCast::kLingerSec + 1.0f;
    const char* notice_ = nullptr;
};

} // namespace vc
