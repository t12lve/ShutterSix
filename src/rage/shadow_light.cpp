// SPDX-License-Identifier: GPL-3.0-or-later
#include "shadow_light.h"

#include "fault_guard.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace vc::rage::shadow_light {
namespace {

struct alignas(16) Vec {
    float v[4]{};
};

using MakeFn = void* (*)(void* light, uint32_t flags, const Vec* pos, const Vec* rgb, float intensity);
using AimFn = void (*)(void* light, const Vec* dir, const Vec* tangent);
using ConeFn = void (*)(void* light, float inner, float outer, float, float, float, float);
using KeyFn = void (*)(void* light, uint64_t key);
using SubmitFn = int (*)(void* light, void* entity, bool, void*);

std::atomic<uintptr_t> g_base{ 0u };

struct Context {
    uintptr_t base;
    const Lamp* lamp;
};

Vec ToVec(const float from[3]) {
    return { { from[0], from[1], from[2], 0.0f } };
}

void Thunk(void* user) {
    const auto& ctx = *static_cast<const Context*>(user);
    const Lamp& lamp = *ctx.lamp;
    alignas(32) uint8_t light[kLightBytes]{};
    const Vec pos = ToVec(lamp.pos), rgb = ToVec(lamp.rgb), dir = ToVec(lamp.dir);
    Vec tangent{};
    Tangent(lamp.dir, tangent.v);
    const auto put = [&light](std::size_t at, auto value) { std::memcpy(light + at, &value, sizeof(value)); };

    reinterpret_cast<MakeFn>(ctx.base + kMakeRva)(light, kFlags, &pos, &rgb, lamp.intensity);
    reinterpret_cast<AimFn>(ctx.base + kAimRva)(light, &dir, &tangent);
    put(kRange, lamp.range);
    if (lamp.spot) {
        float inner = 0.0f, outer = 0.0f;
        Cone(lamp.innerDeg, lamp.outerDeg, inner, outer);
        put(kType, uint32_t{ 2u });
        reinterpret_cast<ConeFn>(ctx.base + kConeRva)(light, inner, outer, 1.0f, 0.0f, 0.0f, 0.0f);
    }
    reinterpret_cast<KeyFn>(ctx.base + kKeyRva)(light, kKey | lamp.number); // after the type: the function reads it
    reinterpret_cast<SubmitFn>(ctx.base + kSubmitRva)(light, nullptr, false, nullptr);
}

} // namespace

void Tangent(const float dir[3], float out[3]) noexcept {
    const float flat = std::hypot(dir[0], dir[1]);
    const bool vertical = flat < 1e-3f;
    out[0] = vertical ? 1.0f : dir[1] / flat;
    out[1] = vertical ? 0.0f : -dir[0] / flat;
    out[2] = 0.0f;
}

void Cone(float innerDeg, float outerDeg, float& inner, float& outer) noexcept {
    outer = std::clamp(outerDeg, 2.0f, 89.0f);
    inner = std::clamp(innerDeg, 1.0f, outer - 1.0f);
}

bool Install(uint64_t imageBase) noexcept {
    struct Check {
        const uint8_t* base;
        bool known;
    } check{ reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(imageBase)), false };
    (void)InvokeGuarded( // another build may not even have memory there
        [](void* user) {
            auto& c = *static_cast<Check*>(user);
            const auto same = [&c](uint32_t rva, const Bytes& bytes) {
                return std::memcmp(c.base + rva, bytes.data(), bytes.size()) == 0;
            };
            c.known = c.base != nullptr && same(kMakeRva, kMakeBytes) && same(kAimRva, kAimBytes) &&
                      same(kConeRva, kConeBytes) && same(kKeyRva, kKeyBytes) && same(kSubmitRva, kSubmitBytes);
        },
        &check);
    g_base.store(check.known ? static_cast<uintptr_t>(imageBase) : 0u, std::memory_order_release);
    return check.known;
}

bool Draw(const Lamp& lamp) noexcept {
    Context ctx{ g_base.load(std::memory_order_acquire), &lamp };
    if (ctx.base == 0u) {
        return false;
    }
    if (InvokeGuarded(&Thunk, &ctx).faulted) {
        g_base.store(0u, std::memory_order_release); // not the layout that we know: never again in this session
        return false;
    }
    return true;
}

} // namespace vc::rage::shadow_light
