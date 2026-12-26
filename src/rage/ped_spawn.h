// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Creates one ped at a time with PED::_CREATE_PED_OUTFIT_VARIANT, the call that the game's own scripts make, and one
// object at a time with OBJECT::CREATE_OBJECT_NO_OFFSET, and one weapon at a time as an object without an owner.
// The three do not wait for each other.
// The game answers with an asynchronous task. The task lives on the heap of the running script: it must be pinned
// there, else the game frees it under the creation and crashes.
//
// Adapted from letilav0/VISE (core/src/ped_spawn.cpp, core/src/object_spawn.cpp, core/src/core_dll.cpp)
// Copyright (c) 2026 letilav0 - Licensed under the MIT License.

#include "vise_sdk.h"

#include <cstddef>
#include <cstdint>

namespace vc::rage::ped_spawn {

enum class State : uint8_t { Idle, Waiting, Ready, Failed };

// The scripts of the game come and go, and a creation is lost with the script that asked for it. The one with the
// lowest number is the main script of the game: it runs as long as the game, also in the menu and in Photo Mode.
struct OldestScript {
    static constexpr double kGoneSec = 1.0; // it runs in every frame
    uint32_t id = 0u;
    double seenSec = 0.0;

    bool Is(uint32_t script, double nowSec) noexcept {
        if (id == 0u || script < id || nowSec - seenSec > kGoneSec) {
            id = script;
        }
        if (script == id) {
            seenSec = nowSec;
        }
        return script == id;
    }
};

// The script that runs now, known only inside our own script hook.
struct Script {
    uintptr_t thread = 0u;
    uint32_t pedTaskToken = 0u; // 0 = this script cannot create a ped
    uintptr_t imageBase = 0u;
    uint32_t objectTaskToken = 0u; // 0 = this script cannot create an object
    double nowSec = 0.0;           // of a clock that never goes back
    bool hasPed = true;            // whether this script's program supports ped creation tasks
    bool hasObject = true;         // whether this script's program supports object creation tasks
};

// false: a creation runs already, or a fault turned creation off for this session.
bool Request(uint64_t model, const vise::Vec3& pos, float headingRad) noexcept;

// Ready (with the ped) and Failed are given once, then the state is Idle again.
State Poll(vise::NativeHandle& outPed) noexcept;

// The same for an object. Ready does not say which object it is: look for the model at the place that was asked.
bool RequestObject(uint64_t model, const vise::Vec3& pos) noexcept;
State PollObject() noexcept;

// A weapon with all its parts, from one of the presets of the game (JOAAT). Ready comes with the object.
bool RequestWeapon(uint32_t preset, const vise::Vec3& pos) noexcept;
State PollWeapon(vise::NativeHandle& outWeapon) noexcept;

// Does the work. Called by the script hook, on the script thread, also while nothing waits: it learns which script stays.
void Step(const vise_host_api_v1* host, const Script& script) noexcept;

bool Waiting() noexcept;     // Step has something to do
const char* LastError() noexcept;

// Memory layout of build 1.0.2.1, separate for the tests.
uintptr_t StrongTarget(uintptr_t heapOwner, uint32_t handle) noexcept;             // 0 = not found
bool ReadTask(uintptr_t task, uint8_t& outStatus, vise::NativeHandle& outPed) noexcept;

} // namespace vc::rage::ped_spawn
