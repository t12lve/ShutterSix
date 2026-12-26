// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from letilav0/VISE (core/src/ped_spawn.cpp, core/src/object_spawn.cpp, core/src/core_dll.cpp)
// Copyright (c) 2026 letilav0 - Licensed under the MIT License.
#include "ped_spawn.h"

#include "fault_guard.h"
#include "vise_game.hpp"

#include <Windows.h>
#include <intrin.h>

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

namespace vc::rage::ped_spawn {
namespace {

constexpr uint64_t kCreatePedOutfitVariant = 0x84FAC91ED5FE7B56ull;
constexpr uint64_t kCreateObjectNoOffset = 0xB5D931480F975EE7ull;
constexpr uint64_t kCreateWeaponObject = 0x369B62E9F091CA37ull;
constexpr int32_t kNoOutfit = -15793149; // the value that the game's scripts pass
constexpr uint8_t kTaskFinished = 5u;
constexpr double kScriptGoneSec = 3.0;
constexpr int kTlsSlots = 128;

// Task pin helpers of build 1.0.2.1, with the bytes they start with.
constexpr uintptr_t kPinRva = 0x0381A110u;
constexpr uintptr_t kUnpinRva = 0x0205D410u;
constexpr std::array<uint8_t, 16> kPinBytes = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57,
                                                0x53, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0xD7 };
constexpr std::array<uint8_t, 19> kUnpinBytes = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48,
                                                  0x83, 0xEC, 0x28, 0x83, 0x39, 0x00, 0x48, 0x89, 0xCE };
using PinFn = void (*)(void* holder, void* task);

enum class Phase : uint8_t { Idle, Queued, Creating, Done };
enum class Kind : uint8_t { Ped, Object, Weapon };

struct Creation {
    Phase phase = Phase::Idle;
    Kind kind = Kind::Ped;
    bool made = false;
    uint64_t model = 0u; // of a weapon: its preset
    vise::Vec3 pos{};
    float headingRad = 0.0f;
    alignas(16) std::array<uint32_t, 4> pin{}; // the game's holder: word 0 is the strong handle
    uintptr_t heapOwner = 0u;                  // heap that holds the pin
    uint32_t scriptId = 0u;                    // script of that heap: the game gives the place of a dead one to the next
    double scriptSeenSec = 0.0;
    vise::NativeHandle entity{};
};

std::mutex g_mutex;
Creation g_ped;
Creation g_object;
Creation g_weapon;
OldestScript g_oldestPed;
OldestScript g_oldestObject;
bool g_off = false; // after a fault
std::atomic<bool> g_waiting{ false };
std::atomic<const char*> g_error{ "" };

bool Readable(uintptr_t addr, std::size_t size) noexcept {
    if (addr < 0x10000u || addr > 0x00007FFFFFFFFFFFull - size) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0u) {
        return false;
    }
    return addr + size <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

template <typename T>
bool Read(uintptr_t addr, T& out) noexcept {
    if (!Readable(addr, sizeof(T))) {
        return false;
    }
    std::memcpy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
    return true;
}

// The title keeps its script state in a thread block. Its TLS slot depends on the launcher, so we look for the block
// that names the script that runs now.
uintptr_t HeapOwnerOf(uintptr_t scriptThread) noexcept {
    const uintptr_t slots = static_cast<uintptr_t>(__readgsqword(0x58u));
    for (int i = 0; scriptThread != 0u && i < kTlsSlots; ++i) {
        uintptr_t block = 0u;
        struct { uintptr_t owner; uintptr_t thread; } context{};
        if (Read(slots + static_cast<uintptr_t>(i) * sizeof(uintptr_t), block) && Read(block + 0x1470u, context) &&
            context.thread == scriptThread) {
            return context.owner;
        }
    }
    return 0u;
}

uint32_t ScriptIdOf(uintptr_t scriptThread) noexcept {
    uintptr_t script = 0u;
    uint32_t id = 0u;
    return Read(scriptThread + 8u, script) && Read(script + 0x348u, id) ? id : 0u;
}

template <std::size_t N>
bool StartsWith(uintptr_t addr, const std::array<uint8_t, N>& bytes) noexcept {
    return Readable(addr, N) && std::memcmp(reinterpret_cast<const void*>(addr), bytes.data(), N) == 0;
}

struct StepContext {
    const vise_host_api_v1* host;
    const Script* script;
    Creation* creation;
    uint32_t scriptId;
    bool scriptStays;
    bool started = false; // the game was asked: a fault from here on turns creation off
};

void Finish(Creation& c, const char* error) noexcept {
    c.phase = Phase::Done;
    c.made = (error == nullptr);
    if (error) {
        c.entity = {};
        g_error.store(error, std::memory_order_release);
    }
}

void PushPed(vise::NativeCall& nc, const Creation& c, uint32_t token) noexcept {
    (void)nc.push_u64(c.model);
    (void)nc.push_vec3(c.pos);
    (void)nc.push_f32(c.headingRad);
    (void)nc.push_bool(true);
    (void)nc.push_bool(false);
    (void)nc.push_bool(true);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(static_cast<uint32_t>(kNoOutfit));
    (void)nc.push_bool(true);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(token);
}

void PushObject(vise::NativeCall& nc, const Creation& c, uint32_t token) noexcept {
    (void)nc.push_u64(c.model);
    (void)nc.push_vec3(c.pos);
    (void)nc.push_bool(false); // network
    (void)nc.push_bool(true);  // belongs to the script
    (void)nc.push_u64(0u);     // not read by the game
    (void)nc.push_bool(false); // dynamic
    (void)nc.push_bool(false);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(0u);
    (void)nc.push_u64(token);
}

void PushWeapon(vise::NativeCall& nc, const Creation& c, uint32_t token) noexcept {
    std::array<uint8_t, 144> desc{}; // the game takes this description by value
    const uint32_t preset = static_cast<uint32_t>(c.model);
    std::memcpy(desc.data() + 20, &preset, sizeof(preset));
    std::memcpy(desc.data() + 64, &c.pos.x, sizeof(float));
    std::memcpy(desc.data() + 68, &c.pos.y, sizeof(float));
    std::memcpy(desc.data() + 72, &c.pos.z, sizeof(float));
    desc[102] = 1u; // both as in the scripts of the game
    desc[120] = 1u;
    for (std::size_t at = 0; at < desc.size(); at += sizeof(uint64_t)) {
        uint64_t cell = 0u;
        std::memcpy(&cell, desc.data() + at, sizeof(cell));
        (void)nc.push_u64(cell);
    }
    (void)nc.push_u64(0u);
    (void)nc.push_u64(token);
}

struct Recipe {
    uint64_t native;
    void (*push)(vise::NativeCall&, const Creation&, uint32_t) noexcept;
};
constexpr std::array<Recipe, 3> kRecipes = {{ // in the order of Kind
    { kCreatePedOutfitVariant, &PushPed }, { kCreateObjectNoOffset, &PushObject }, { kCreateWeaponObject, &PushWeapon },
}};

void StepThunk(void* user) {
    auto& ctx = *static_cast<StepContext*>(user);
    Creation& c = *ctx.creation;
    const uintptr_t owner = HeapOwnerOf(ctx.script->thread);
    if (owner == 0u) {
        return; // another script may answer on a later tick
    }

    if (c.phase == Phase::Queued) {
        const uint32_t token = c.kind == Kind::Ped ? ctx.script->pedTaskToken : ctx.script->objectTaskToken;
        if (token == 0u || !ctx.scriptStays) {
            return;
        }
        const uintptr_t pin = ctx.script->imageBase + kPinRva;
        if (!StartsWith(pin, kPinBytes) || !StartsWith(ctx.script->imageBase + kUnpinRva, kUnpinBytes)) {
            Finish(c, "unknown game build");
            return;
        }
        vise::NativeCall nc{};
        const Recipe& recipe = kRecipes[static_cast<std::size_t>(c.kind)];
        recipe.push(nc, c, token);
        ctx.started = true;
        const vise_status_t status = ctx.host->invoke_native(ctx.host->ctx, recipe.native, &nc.ctx);
        const uint64_t task = nc.return_u64();
        g_off = g_off || status == VISE_ERR_INTERNAL; // the call faulted
        if (status != VISE_OK || task < 0x10000u) {
            Finish(c, "the game refused it");
            return;
        }
        reinterpret_cast<PinFn>(pin)(c.pin.data(), reinterpret_cast<void*>(static_cast<uintptr_t>(task)));
        if (c.pin[0] == 0u) {
            g_off = true;
            Finish(c, "the task was not pinned");
            return;
        }
        c.heapOwner = owner;
        c.scriptId = ctx.scriptId;
        c.scriptSeenSec = ctx.script->nowSec;
        c.phase = Phase::Creating;
        return;
    }

    if (owner != c.heapOwner || ctx.scriptId != c.scriptId) { // the pin belongs to another script heap
        if (ctx.script->nowSec - c.scriptSeenSec > kScriptGoneSec) { // that is gone, with the answer
            c.pin = {};
            c.phase = Phase::Queued;
        }
        return;
    }
    c.scriptSeenSec = ctx.script->nowSec;
    uint8_t taskStatus = 0u;
    vise::NativeHandle entity{};
    if (!ReadTask(StrongTarget(owner, c.pin[0]), taskStatus, entity) || taskStatus < kTaskFinished) {
        return;
    }
    ctx.started = true;
    reinterpret_cast<PinFn>(ctx.script->imageBase + kUnpinRva)(c.pin.data(), nullptr);
    c.entity = entity;
    Finish(c, c.kind == Kind::Object || entity.valid() ? nullptr : "the game made nothing");
}

bool Busy(const Creation& c) noexcept { return c.phase == Phase::Queued || c.phase == Phase::Creating; }

bool Queue(Creation& c, Kind kind, uint64_t model, const vise::Vec3& pos, float headingRad) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_off || c.phase != Phase::Idle || model == 0u) {
        return false;
    }
    c = {};
    c.phase = Phase::Queued;
    c.kind = kind;
    c.model = model;
    c.pos = pos;
    c.headingRad = headingRad;
    g_waiting.store(true, std::memory_order_release);
    return true;
}

State Take(Creation& c, vise::NativeHandle& outEntity) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (c.phase == Phase::Idle) {
        return State::Idle;
    }
    if (c.phase != Phase::Done) {
        return State::Waiting;
    }
    outEntity = c.entity;
    const bool made = c.made;
    c = {};
    return made ? State::Ready : State::Failed;
}

} // namespace

uintptr_t StrongTarget(uintptr_t heapOwner, uint32_t handle) noexcept {
    struct { uintptr_t records; uint32_t count; uint32_t stride; } table{};
    const uint32_t index = (handle >> 4u) & 0xFFFFFFu;
    uint64_t tagged = 0u;
    if ((handle & 0x8000000Fu) != 0x80000002u || !Read(heapOwner + 0x1610u, table) || table.count > 65536u ||
        index >= table.count || table.stride < sizeof(tagged) || table.stride > 4096u ||
        !Read(table.records + static_cast<uintptr_t>(index) * table.stride, tagged) || (tagged >> 56u) == 0u) {
        return 0u;
    }
    return static_cast<uintptr_t>(tagged & 0x00FFFFFFFFFFFFFFull);
}

bool ReadTask(uintptr_t task, uint8_t& outStatus, vise::NativeHandle& outPed) noexcept {
    return task != 0u && Read(task + 0x12u, outStatus) && Read(task + 0x28u, outPed);
}

bool Request(uint64_t model, const vise::Vec3& pos, float headingRad) noexcept {
    return Queue(g_ped, Kind::Ped, model, pos, headingRad);
}

State Poll(vise::NativeHandle& outPed) noexcept { return Take(g_ped, outPed); }

bool RequestObject(uint64_t model, const vise::Vec3& pos) noexcept { return Queue(g_object, Kind::Object, model, pos, 0.0f); }

State PollObject() noexcept {
    vise::NativeHandle unused{};
    return Take(g_object, unused);
}

bool RequestWeapon(uint32_t preset, const vise::Vec3& pos) noexcept { return Queue(g_weapon, Kind::Weapon, preset, pos, 0.0f); }

State PollWeapon(vise::NativeHandle& outWeapon) noexcept { return Take(g_weapon, outWeapon); }

void Step(const vise_host_api_v1* host, const Script& script) noexcept {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!host) {
        return;
    }
    const uint32_t id = ScriptIdOf(script.thread);
    const bool pedStays = id != 0u && script.hasPed && g_oldestPed.Is(id, script.nowSec);
    const bool objStays = id != 0u && script.hasObject && g_oldestObject.Is(id, script.nowSec);
    for (Creation* c : { &g_ped, &g_object, &g_weapon }) {
        if (!Busy(*c)) {
            continue;
        }
        if (g_off && c->phase == Phase::Queued) { // the other creation failed badly
            Finish(*c, "creation is off until restart");
            continue;
        }
        StepContext ctx{ host, &script, c, id, c->kind == Kind::Ped ? pedStays : objStays };
        if (InvokeGuarded(StepThunk, &ctx).faulted && ctx.started) {
            // The game's own state is unknown now: never ask again in this session.
            g_off = true;
            Finish(*c, "creation failed, off until restart");
        }
    }
    g_waiting.store(Busy(g_ped) || Busy(g_object) || Busy(g_weapon), std::memory_order_release);
}

bool Waiting() noexcept { return g_waiting.load(std::memory_order_acquire); }
const char* LastError() noexcept { return g_error.load(std::memory_order_acquire); }

} // namespace vc::rage::ped_spawn
