// SPDX-License-Identifier: GPL-3.0-or-later
#include "real_box.h"

#include "vise_game.hpp"
#include "vise_natives.hpp"

namespace vc {
namespace {

namespace N = vise::natives;
using vise::game::NativeInvoker;
using SpawnState = rage::ped_spawn::State;

constexpr float kTimeoutSec = 10.0f;
constexpr float kFindRadiusM = 1.0f;
constexpr float kParkStepM = 8.0f; // more than a wall
constexpr int kParkPlaces = 8;

void Delete(const vise_host_api_v1* host, vise::NativeHandle object) noexcept {
    // The game deletes an object only for the script that owns it, and our tick does not always run in the same script.
    (void)NativeInvoker(host).invoke_void(N::ENTITY::SET_ENTITY_AS_MISSION_ENTITY, object, true, true);
    (void)vise::game::Object(host).delete_object(object);
}

void Place(NativeInvoker inv, vise::NativeHandle object, const s6::stage::Panel& at) noexcept {
    (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET, object, vise::Vec3{ at.pos[0], at.pos[1], at.pos[2] },
                          false, false, false, 0.0f);
    (void)inv.invoke_void(N::ENTITY::SET_ENTITY_ROTATION, object, vise::Vec3{ at.pitchRad, 0.0f, at.yawRad }, int32_t{ 2 },
                          true);
    (void)inv.invoke_void(N::OBJECT::_SET_OBJECT_SCALE, object, at.scale);
}

} // namespace

const char* RealBox::TakeNotice() noexcept {
    const char* n = notice_;
    notice_ = nullptr;
    return n;
}

void RealBox::Fail(const char* why) noexcept {
    notice_ = why;
    gaveUp_ = true;
}

bool RealBox::Step(const vise_host_api_v1* host, const Env& env, const std::vector<s6::stage::Panel>& wanted) {
    const NativeInvoker inv(host);
    closedSec_ = env.open ? 0.0f : closedSec_ + env.dt;
    const std::size_t count = env.cutscene || closedSec_ > StudioCast::kLingerSec ? 0u : wanted.size();
    gaveUp_ = gaveUp_ && count != 0u;

    bool changed = false;
    std::erase_if(walls_, [&](const Wall& w) {
        return !inv.try_call<bool>(N::ENTITY::DOES_ENTITY_EXIST, w.object).value_or(true); // the game removed it
    });
    while (walls_.size() > count) {
        Delete(host, walls_.back().object);
        walls_.pop_back();
        changed = true;
    }
    changed = StepCreation(host, env, count) || changed;
    for (std::size_t i = 0; i < walls_.size(); ++i) {
        Wall& wall = walls_[i];
        if (!wall.placed || !(wall.at == wanted[i])) {
            Place(inv, wall.object, wanted[i]);
            wall.at = wanted[i];
            wall.placed = true;
            changed = true;
        }
    }
    return changed;
}

bool RealBox::StepCreation(const vise_host_api_v1* host, const Env& env, std::size_t wanted) {
    const NativeInvoker inv(host);
    creationSec_ += env.dt;
    if (creating_) {
        // Even when no wall is wanted any more: the one that comes must be deleted.
        if (!made_) {
            const SpawnState state = spawner.poll();
            made_ = state == SpawnState::Ready;
            if (state == SpawnState::Waiting) {
                if (creationSec_ > kTimeoutSec && !gaveUp_ && wanted != 0u) {
                    Fail("NO ANSWER FROM THE GAME");
                }
                return creationSec_ <= kTimeoutSec;
            }
            if (!made_) {
                creating_ = false;
                Fail("WALLS NOT AVAILABLE");
                return false;
            }
            creationSec_ = 0.0f;
        }
        const auto object = inv.call<vise::NativeHandle>(N::OBJECT::GET_CLOSEST_OBJECT_OF_TYPE, parkedAt_, kFindRadiusM,
                                                         kWallModel, uint64_t{ 0 }, false);
        if (!object.valid()) {
            if (creationSec_ > kTimeoutSec) {
                creating_ = false;
                Fail("WALL NOT FOUND");
            }
            return creating_;
        }
        creating_ = false;
        if (walls_.size() >= wanted) {
            vise::NativeHandle late = object;
            Delete(host, late);
            return true;
        }
        (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COLLISION, object, false, false, false); // the character walks out
        (void)inv.invoke_void(N::ENTITY::FREEZE_ENTITY_POSITION, object, true);
        walls_.push_back({ object, {}, false });
    }
    if (walls_.size() >= wanted || gaveUp_) {
        if (modelHeld_) {
            (void)inv.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, kWallModel);
            modelHeld_ = false;
        }
        return false;
    }
    if (!modelHeld_) {
        modelHeld_ = true;
        creationSec_ = 0.0f;
    }
    if (!inv.call<bool>(N::STREAMING::HAS_MODEL_LOADED, kWallModel)) {
        (void)inv.invoke_void(N::STREAMING::REQUEST_MODEL, kWallModel);
        if (creationSec_ > kTimeoutSec) {
            Fail("WALLS NOT LOADED");
        }
        return false;
    }
    parkedAt_ = { env.park.x + kParkStepM * static_cast<float>(parkPlace_), env.park.y, env.park.z };
    parkPlace_ = (parkPlace_ + 1) % kParkPlaces;
    if (!spawner.request(kWallModel, parkedAt_)) {
        Fail("WALLS NOT AVAILABLE");
        return false;
    }
    creating_ = true;
    made_ = false;
    creationSec_ = 0.0f;
    return true;
}

} // namespace vc
