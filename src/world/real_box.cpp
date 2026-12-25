// SPDX-License-Identifier: GPL-3.0-or-later
#include "real_box.h"

#include "vise_game.hpp"
#include "vise_natives.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace vc {
namespace {

namespace N = vise::natives;
using vise::game::NativeInvoker;
using SpawnState = rage::ped_spawn::State;

constexpr float kTimeoutSec = 10.0f;
constexpr float kLoadSec = 60.0f; // seen in the game: over 10 s on a busy computer, just after the start
constexpr float kFindRadiusM = 2.5f; // the game puts the foot of a model on the spot, its origin can be higher
constexpr float kParkStepM = 8.0f; // more than a wall
constexpr int kParkPlaces = 8;

void Delete(const vise_host_api_v1* host, vise::NativeHandle object) noexcept {
    // The game deletes an object only for the script that owns it, and our tick does not always run in the same script.
    (void)NativeInvoker(host).invoke_void(N::ENTITY::SET_ENTITY_AS_MISSION_ENTITY, object, true, true);
    (void)vise::game::Object(host).delete_object(object);
}

void Place(NativeInvoker inv, vise::NativeHandle object, const s6::stage::Panel& at) noexcept {
    (void)inv.invoke_void(N::OBJECT::_SET_OBJECT_SCALE, object, at.scale);
    (void)rage::material::ScaleBounds(object, at.scale);
    (void)inv.invoke_void(N::ENTITY::SET_ENTITY_ROTATION, object, vise::Vec3{ at.pitchRad, at.rollRad, at.yawRad }, int32_t{ 2 },
                          true);
    // Twice: a new scale can leave the position as it was, and only a real move makes the game look at the box.
    for (const float up : { 0.01f, 0.0f }) {
        (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET, object,
                              vise::Vec3{ at.pos[0], at.pos[1], at.pos[2] + up }, false, false, false, 0.0f);
    }
    (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COLLISION, object, at.solid, false, false); // the character walks out
}

// Each object has its own colour. The game takes whole numbers: a fraction opens the channel in full.
void SetLamps(NativeInvoker inv, vise::NativeHandle object, const s6::stage::Panel& at) noexcept {
    const auto byte = [](float linear) {
        return static_cast<int32_t>(std::lround(255.0f * std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f)));
    };
    (void)inv.invoke_void(N::GRAPHICS::_SET_LIGHTS_COLOR_FOR_ENTITY, object, byte(at.glow[0]), byte(at.glow[1]), byte(at.glow[2]));
    (void)inv.invoke_void(N::GRAPHICS::_SET_LIGHTS_INTENSITY_FOR_ENTITY, object, at.power);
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
    ++tick_;
    paintRefused_ = paintRefused_ && env.open;
    closedSec_ = env.open ? 0.0f : closedSec_ + (env.running ? env.dt : 0.0f); // the way to Photo Mode goes through a menu
    const std::size_t count = closedSec_ > StudioCast::kLingerSec ? 0u : wanted.size();
    gaveUp_ = gaveUp_ && count != 0u;

    bool changed = false;
    std::erase_if(walls_, [&](const Wall& w) {
        return !inv.try_call<bool>(N::ENTITY::DOES_ENTITY_EXIST, w.object).value_or(true); // the game removed it
    });
    for (Paint& paint : paints_) {
        // Without an object left, the game can drop the model and load it again with its own colour.
        paint.ours = paint.ours && std::any_of(walls_.begin(), walls_.end(), [&](const Wall& w) { return w.at.model == paint.model; });
    }
    // A wall serves any place of the list that wants its model: only what no place wants goes.
    for (std::size_t i = 0; i < walls_.size();) {
        std::size_t fit = i;
        while (i < count && fit < walls_.size() && walls_[fit].at.model != wanted[i].model) ++fit;
        if (i < count && fit < walls_.size()) {
            std::swap(walls_[i], walls_[fit]);
            ++i;
        } else {
            Remove(host, i);
            changed = true;
        }
    }
    changed = StepCreation(host, env, wanted, count) || changed;
    for (std::size_t i = 0; i < walls_.size(); ++i) {
        Wall& wall = walls_[i];
        s6::stage::Panel at = wanted[i];
        std::copy(std::begin(wall.at.glow), std::end(wall.at.glow), at.glow); // a colour is not a move
        at.power = wall.at.power;
        at.hidden = wall.at.hidden;
        if (!wall.placed || !(wall.at == at)) {
            Place(inv, wall.object, at);
            wall.at = at;
            wall.placed = true;
            changed = true;
        }
        if (wall.at.hidden != wanted[i].hidden) { // seen at once, even while time is held
            (void)inv.invoke_void(N::ENTITY::SET_ENTITY_VISIBLE, wall.object, !wanted[i].hidden);
            wall.at.hidden = wanted[i].hidden;
        }
        if (wanted[i].lamps) {
            SetLamps(inv, wall.object, wanted[i]);
        } else {
            StepPaint(wanted[i], wall, env.dt);
        }
    }
    return changed;
}

void RealBox::Remove(const vise_host_api_v1* host, std::size_t index) {
    const uint64_t model = walls_[index].at.model;
    const auto same = std::count_if(walls_.begin(), walls_.end(), [&](const Wall& w) { return w.at.model == model; });
    for (Paint& paint : paints_) {
        if (paint.model == model && paint.ours && same == 1) {
            paint.ours = !painter.write(walls_[index].object, paint.was);
        }
    }
    Delete(host, walls_[index].object);
    walls_.erase(walls_.begin() + static_cast<std::ptrdiff_t>(index));
}

void RealBox::StepPaint(const s6::stage::Panel& wanted, const Wall& wall, float dt) {
    constexpr float kPaintTimeoutSec = 3.0f; // an object is drawn a few ticks after its creation
    if (wanted.power <= 0.0f || paintRefused_) {
        return;
    }
    auto paint = std::find_if(paints_.begin(), paints_.end(), [&](const Paint& p) { return p.model == wanted.model; });
    if (paint == paints_.end()) {
        Paint fresh{ wanted.model };
        if (!painter.read(wall.object, fresh.was)) {
            unpaintedSec_ += dt;
            if (unpaintedSec_ > kPaintTimeoutSec) {
                paintRefused_ = true;
                unpaintedSec_ = 0.0f;
                notice_ = "LED COLOUR NOT AVAILABLE";
            }
            return;
        }
        paints_.push_back(fresh);
        paint = paints_.end() - 1;
    }
    unpaintedSec_ = 0.0f;
    rage::material::Look look = paint->was;
    for (rage::material::Glow& glow : look) {
        std::copy(std::begin(wanted.glow), std::end(wanted.glow), glow.rgb);
        glow.power = wanted.power;
        if (wanted.model == s6::stage::kLightModel) { // else the lamps show as points on it, and its sides are darker
            glow.gloss = -1.0f;
            glow.marks = -1.0f;
            glow.facing = 0.0f;
        }
    }
    // One write serves every wall of the model. With two colours for one model, the first of the list wins.
    if (paint->ours && (paint->now == look || paint->tick == tick_)) {
        paint->tick = tick_;
        return;
    }
    if (painter.write(wall.object, look)) {
        paint->ours = true;
        paint->now = look;
        paint->tick = tick_;
    }
}

bool RealBox::StepCreation(const vise_host_api_v1* host, const Env& env, const std::vector<s6::stage::Panel>& wanted,
                           std::size_t count) {
    const NativeInvoker inv(host);
    creationSec_ += env.dt;
    if (creating_) {
        // Even when no wall is wanted any more: the one that comes must be deleted.
        if (!made_) {
            const SpawnState state = spawner.poll();
            made_ = state == SpawnState::Ready;
            if (state == SpawnState::Waiting) {
                if (creationSec_ > kTimeoutSec && !gaveUp_ && count != 0u) {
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
                                                         making_, uint64_t{ 0 }, false);
        if (!object.valid()) {
            if (creationSec_ > kTimeoutSec) {
                creating_ = false;
                Fail("WALL NOT FOUND");
            }
            return creating_;
        }
        creating_ = false;
        if (walls_.size() >= count || wanted[walls_.size()].model != making_) {
            vise::NativeHandle late = object;
            Delete(host, late);
            return true;
        }
        (void)inv.invoke_void(N::ENTITY::SET_ENTITY_COLLISION, object, false, false, false); // until it is in place
        (void)inv.invoke_void(N::ENTITY::FREEZE_ENTITY_POSITION, object, true);
        Wall wall{ object, {}, false };
        wall.at.model = making_;
        walls_.push_back(wall);
    }
    const uint64_t next = walls_.size() >= count || gaveUp_ ? 0u : wanted[walls_.size()].model;
    if (modelHeld_ != next) {
        if (modelHeld_ != 0u) {
            (void)inv.invoke_void(N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED, modelHeld_);
        }
        modelHeld_ = next;
        creationSec_ = 0.0f;
    }
    if (next == 0u) {
        return false;
    }
    if (!inv.call<bool>(N::STREAMING::HAS_MODEL_LOADED, next)) {
        (void)inv.invoke_void(N::STREAMING::REQUEST_MODEL, next);
        if (creationSec_ > kLoadSec) {
            Fail("WALLS NOT LOADED");
        }
        return false;
    }
    parkedAt_ = { env.park.x + kParkStepM * static_cast<float>(parkPlace_), env.park.y, env.park.z };
    parkPlace_ = (parkPlace_ + 1) % kParkPlaces;
    if (!spawner.request(next, parkedAt_)) {
        Fail("WALLS NOT AVAILABLE");
        return false;
    }
    creating_ = true;
    making_ = next;
    made_ = false;
    creationSec_ = 0.0f;
    return true;
}

} // namespace vc
