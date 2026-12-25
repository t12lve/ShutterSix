// SPDX-License-Identifier: GPL-3.0-or-later
#include "material.h"

#include "fault_guard.h"

#include <Windows.h>

#include <atomic>
#include <cstddef>
#include <cstring>

namespace vc::rage::material {
namespace {

constexpr uint8_t kFloat = 9u;
constexpr uint8_t kFloat3 = 11u;

using FindEntityFn = uintptr_t (*)(const vise::NativeHandle*);
using SetVarFn = void (*)(uintptr_t shader, uint8_t variable, const void* from, std::size_t bytes);

std::atomic<uintptr_t> g_base{ 0u };

struct Entry { // one variable in the layout of a shader
    uint32_t meaning;
    uint32_t name;
    uint16_t buffer;
    uint16_t index;
    uint8_t kind; // 3 = number
    uint8_t pad[3];
};
static_assert(sizeof(Entry) == 16u);

template <typename T>
T At(uintptr_t address) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return value;
}

// Calls fn(number of the shader, shader, entry, number of the variable, type, address of the value) for each number of
// the object.
// Runs inside InvokeGuarded: a layout that is not the expected one ends there.
template <typename Fn>
void EachVariable(uintptr_t base, const vise::NativeHandle& object, Fn&& fn) {
    const uintptr_t entity = reinterpret_cast<FindEntityFn>(base + kFindEntityRva)(&object);
    const uintptr_t drawn = entity ? At<uintptr_t>(entity + 0x28u) : 0u;
    const uintptr_t drawable = drawn ? At<uintptr_t>(drawn + 0x08u) : 0u;
    const uintptr_t group = drawable ? At<uintptr_t>(drawable + 0x10u) : 0u;
    if (group == 0u || At<uintptr_t>(group) != base + kShaderGroupVtableRva) {
        return;
    }
    const uintptr_t shaders = At<uintptr_t>(group + 0x10u);
    const int count = At<uint16_t>(group + 0x18u);
    for (int i = 0; i < count && i < kMaxShaders; ++i) {
        const uintptr_t shader = At<uintptr_t>(shaders + static_cast<uintptr_t>(i) * 8u);
        const uintptr_t effect = At<uintptr_t>(shader);
        const uintptr_t layout = At<uintptr_t>(effect);
        const uintptr_t facts = At<uintptr_t>(effect + 0xC88u);
        const uintptr_t textures = At<uint16_t>(facts);
        const uintptr_t entries = At<uintptr_t>(layout + 0x50u);
        const int variables = At<uint8_t>(layout + 4u);
        for (int v = 0; v < variables; ++v) {
            const Entry e = At<Entry>(entries + static_cast<uintptr_t>(v) * sizeof(Entry));
            if (e.kind != 3u) {
                continue;
            }
            const uintptr_t fact = facts + (textures + e.index) * 24u;
            const uintptr_t value = At<uintptr_t>(At<uintptr_t>(shader + 8u) + e.buffer * 8u) + At<uint16_t>(fact + 0xCu);
            fn(i, shader, e, static_cast<uint8_t>(v), At<uint8_t>(fact + 8u), value);
        }
    }
}

struct Context {
    uintptr_t base;
    const vise::NativeHandle* object;
    Look* look;
    bool write;
    bool done;
};

float* NumberOf(Glow& glow, uint32_t name) noexcept {
    switch (name) {
    case kPower: return &glow.power;
    case kGloss: return &glow.gloss;
    case kFacing: return &glow.facing;
    case kMarks: return &glow.marks;
    default: return nullptr;
    }
}

void Thunk(void* user) {
    auto& ctx = *static_cast<Context*>(user);
    const auto set = reinterpret_cast<SetVarFn>(ctx.base + kSetVarRva);
    EachVariable(ctx.base, *ctx.object, [&](int i, uintptr_t shader, const Entry& e, uint8_t v, uint8_t type, uintptr_t value) {
        Glow& glow = (*ctx.look)[static_cast<std::size_t>(i)];
        void* ours = nullptr;
        std::size_t bytes = 0u;
        if (e.name == kColour && type == kFloat3) {
            ours = glow.rgb;
            bytes = sizeof(glow.rgb);
        } else if (type == kFloat && NumberOf(glow, e.name) != nullptr) {
            ours = NumberOf(glow, e.name);
            bytes = sizeof(float);
        } else {
            return;
        }
        if (ctx.write) {
            set(shader, static_cast<uint8_t>(v + 1u), ours, bytes);
        } else {
            std::memcpy(ours, reinterpret_cast<const void*>(value), bytes);
        }
        ctx.done = ctx.done || e.name == kColour || e.name == kPower;
    });
}

struct BoundsContext {
    uintptr_t base;
    const vise::NativeHandle* object;
    float scale;
    bool done;
};

void BoundsThunk(void* user) {
    auto& ctx = *static_cast<BoundsContext*>(user);
    const uintptr_t entity = reinterpret_cast<FindEntityFn>(ctx.base + kFindEntityRva)(ctx.object);
    const uintptr_t model = entity ? At<uintptr_t>(entity + 0x20u) : 0u;
    const uintptr_t pool = At<uintptr_t>(ctx.base + kBoundsPoolRva);
    if (model == 0u || pool == 0u || At<uint32_t>(pool + 8u) != kBoundsStride) {
        return;
    }
    const uintptr_t records = At<uintptr_t>(pool);
    const uint32_t count = At<uint32_t>(pool + 0xCu); // about 6 000
    for (uint32_t i = 0u; i < count && i < 0x10000u; ++i) {
        const uintptr_t record = records + static_cast<uintptr_t>(i) * kBoundsStride;
        if (At<uintptr_t>(record + 8u) != entity || At<uintptr_t>(record) != ctx.base + kBoundsVtableRva) {
            continue;
        }
        const auto put = [&](uintptr_t to, uintptr_t from, int numbers) {
            for (int n = 0; n < numbers; ++n) {
                const float value = At<float>(model + from + static_cast<uintptr_t>(n) * 4u) * ctx.scale;
                std::memcpy(reinterpret_cast<void*>(record + to + static_cast<uintptr_t>(n) * 4u), &value, sizeof(value));
            }
        };
        put(0x20u, 0x30u, 3); // lowest corner; the fourth number is a distance
        put(0x30u, 0x40u, 3); // highest corner
        put(0x40u, 0x20u, 4); // middle and radius
        ctx.done = true;
        return;
    }
}

bool Run(const vise::NativeHandle& object, Look& look, bool write) noexcept {
    Context ctx{ g_base.load(std::memory_order_acquire), &object, &look, write, false };
    if (ctx.base == 0u) {
        return false;
    }
    if (InvokeGuarded(Thunk, &ctx).faulted) {
        g_base.store(0u, std::memory_order_release); // never again in this session
        return false;
    }
    return ctx.done;
}

} // namespace

bool Install(uint64_t imageBase) noexcept {
    struct Check {
        const uint8_t* base;
        bool known;
    } check{ reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(imageBase)), false };
    (void)InvokeGuarded( // another build may not even have memory there
        [](void* user) {
            auto& c = *static_cast<Check*>(user);
            c.known = c.base != nullptr &&
                      std::memcmp(c.base + kFindEntityRva, kFindEntityBytes.data(), kFindEntityBytes.size()) == 0 &&
                      std::memcmp(c.base + kSetVarRva + kSetVarBody, kSetVarBytes.data(), kSetVarBytes.size()) == 0;
        },
        &check);
    g_base.store(check.known ? static_cast<uintptr_t>(imageBase) : 0u, std::memory_order_release);
    return check.known;
}

bool Read(const vise::NativeHandle& object, Look& out) noexcept {
    return Run(object, out, false);
}

bool Write(const vise::NativeHandle& object, const Look& look) noexcept {
    Look copy = look;
    return Run(object, copy, true);
}

bool ScaleBounds(const vise::NativeHandle& object, float scale) noexcept {
    BoundsContext ctx{ g_base.load(std::memory_order_acquire), &object, scale, false };
    if (ctx.base == 0u) {
        return false;
    }
    if (InvokeGuarded(BoundsThunk, &ctx).faulted) {
        g_base.store(0u, std::memory_order_release); // never again in this session
        return false;
    }
    return ctx.done;
}

} // namespace vc::rage::material
