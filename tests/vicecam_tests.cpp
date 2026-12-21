// SPDX-License-Identifier: GPL-3.0-or-later
// Self-checks for ViceCam's standalone Native Bridge runtime, camera math, session logic,
// waypoints persistence, config, input curves, and runtime detection. Exit code = failures.

#include "backend.h"
#include "camera.h"
#include "config.h"
#include "freecam.h"
#include "input.h"
#include "vicesuite.h"
#include "rage/fault_guard.h"
#include "rage/inline_hook.h"
#include "rage/rage_runtime.h"
#include "rage/script_scheduler.h"
#include "rage/vise_sdk.h"
#include "rage_cam_session.h"
#include "shuttersix_unit_tests.h"
#include "waypoints.h"

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info);
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host);

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                               \
        }                                                               \
    } while (0)

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

bool Near3(const float* v, float x, float y, float z, float eps = 1e-4f) {
    return Near(v[0], x, eps) && Near(v[1], y, eps) && Near(v[2], z, eps);
}

std::filesystem::path TempDir(const wchar_t* name) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
}

void WriteText(const std::filesystem::path& path, const char* text) {
    std::ofstream(path, std::ios::binary) << text;
}

// ------------------------------------------------------------------ input curves

void TestStickCurve() {
    float x = 1.0f, y = 1.0f;
    vc::ApplyStickCurve(5000, 0, 7849, 0.6f, x, y);
    CHECK(x == 0.0f && y == 0.0f);
    vc::ApplyStickCurve(32767, 0, 7849, 0.6f, x, y);
    CHECK(Near(x, 1.0f) && Near(y, 0.0f));
    vc::ApplyStickCurve(-32768, 0, 7849, 0.6f, x, y);
    CHECK(Near(x, -1.0f));
    vc::ApplyStickCurve(0, 7849 + (32767 - 7849) / 2, 7849, 0.0f, x, y);
    CHECK(Near(y, 0.5f));
    vc::ApplyStickCurve(0, 7849 + (32767 - 7849) / 2, 7849, 1.0f, x, y);
    CHECK(Near(y, 0.125f));
    vc::ApplyStickCurve(23170, 23170, 0, 0.0f, x, y);
    CHECK(Near(std::sqrt(x * x + y * y), 1.0f, 2e-3f));
    CHECK(vc::ApplyTriggerCurve(30, 30) == 0.0f);
    CHECK(Near(vc::ApplyTriggerCurve(255, 30), 1.0f));
}

// ------------------------------------------------------------------ RAGE Z-up camera math

void TestRageBasisAndFlight() {
    float r[3]{}, u[3]{}, f[3]{};
    vc::CamState cam{};
    vc::CameraBasis(cam, r, u, f);
    // yaw=0 faces +Y North, right = +X East, up = +Z Up.
    CHECK(Near3(f, 0, 1, 0) && Near3(r, 1, 0, 0) && Near3(u, 0, 0, 1));

    // +90 deg CCW yaw faces -X West.
    cam.yaw = 90.0f;
    vc::CameraBasis(cam, r, u, f);
    CHECK(Near3(f, -1, 0, 0) && Near3(r, 0, 1, 0) && Near3(u, 0, 0, 1));

    // Zero damping moves instantaneously in RAGE world units.
    vc::Config cfg{};
    cfg.baseSpeed = 10.0f;
    cfg.moveDamping = 0.0f;
    cam = vc::MakeInitialCamState(cfg);
    CHECK(Near(cam.fov, 50.0f) && Near(cam.speed, 1.0f));

    // Turn right 90 deg (in.lookDeg[0] > 0 -> yaw = -90 -> facing +X East) and move forward.
    vc::CamInput in{};
    in.lookDeg[0] = 90.0f;
    in.move[2] = 1.0f;
    vc::Integrate(cam, in, cfg, 1.0f); // dt clamped to 0.1 -> 1.0 m along +X
    CHECK(Near(cam.yaw, -90.0f) && Near(cam.pos[0], 1.0f) && Near(cam.pos[1], 0.0f) && Near(cam.pos[2], 0.0f));

    // World +Z ascent is independent of pitch.
    vc::CamState c2 = vc::MakeInitialCamState(cfg);
    vc::CamInput up{};
    up.lookDeg[1] = 45.0f; // look down
    up.move[1] = 1.0f;
    vc::Integrate(c2, up, cfg, 0.1f);
    CHECK(Near(c2.pitch, -45.0f) && Near(c2.pos[2], 1.0f) && Near(c2.pos[0], 0.0f) && Near(c2.pos[1], 0.0f));

    // Exponential damping glides velocity smoothly rather than jumping full speed on frame 1.
    cfg.moveDamping = 14.0f;
    vc::CamState c3 = vc::MakeInitialCamState(cfg);
    vc::CamInput fwd{};
    fwd.move[2] = 1.0f;
    vc::Integrate(c3, fwd, cfg, 0.016f);
    CHECK(c3.vel[1] > 0.0f && c3.vel[1] < cfg.baseSpeed);

    // Speed step, pitch clamp, roll wrap, FOV clamp, and reset.
    vc::CamInput big{};
    big.speedSteps = 1;
    big.lookDeg[1] = -500.0f; // look up -> clamped +89
    big.lookDeg[2] = 190.0f;  // wrapped to -170
    big.fovDeltaDeg = 1000.0f;
    vc::Integrate(cam, big, cfg, 0.0f);
    CHECK(Near(cam.speed, 1.25f) && Near(cam.pitch, 89.0f) && Near(cam.roll, -170.0f) && Near(cam.fov, cfg.fovMax));

    cam.baseFov = 75.0f;
    vc::CamInput rst{};
    rst.reset = true;
    vc::Integrate(cam, rst, cfg, 0.0f);
    CHECK(cam.roll == 0.0f && Near(cam.fov, 75.0f));
}

// ------------------------------------------------------------------ standalone VISE runtime checks

void TestPeHeaderInspector() {
    std::vector<std::byte> buf(4096, std::byte{ 0 });
    CHECK(!vc::rage::InspectPeHeader(buf).has_value());

    // Build minimal valid PE32+ image header with expected Native Bridge stamp & size.
    buf[0] = std::byte{ 'M' };
    buf[1] = std::byte{ 'Z' };
    const uint32_t lfanew = 0x80u;
    std::memcpy(buf.data() + 0x3Cu, &lfanew, 4);
    buf[lfanew + 0] = std::byte{ 'P' };
    buf[lfanew + 1] = std::byte{ 'E' };
    const uint16_t machine = 0x8664u;
    const uint32_t stamp = vc::rage::kExpectedCoffTimestamp;
    const uint16_t optSize = 0xF0u;
    std::memcpy(buf.data() + lfanew + 4u, &machine, 2);
    std::memcpy(buf.data() + lfanew + 8u, &stamp, 4);
    std::memcpy(buf.data() + lfanew + 20u, &optSize, 2);
    const size_t optOff = lfanew + 24u;
    const uint16_t magic = 0x020Bu;
    const uint32_t imgSize = vc::rage::kExpectedImageSize;
    std::memcpy(buf.data() + optOff, &magic, 2);
    std::memcpy(buf.data() + optOff + 56u, &imgSize, 4);

    const auto id = vc::rage::InspectPeHeader(buf);
    CHECK(id.has_value());
    if (id.has_value()) {
        CHECK(id->machine == 0x8664u);
        CHECK(id->imageSize == vc::rage::kExpectedImageSize);
        CHECK(id->coffTimestamp == vc::rage::kExpectedCoffTimestamp);
    }
}

void TestPdataStubExtractor() {
    uint8_t img[128]{};
    // Case 1: js short (`78 rel8`) + `mov rcx, imm64` (`48 B9 <u64>`)
    // Offset 0: cmp dword ptr [rcx+10h], 0  (83 79 10 00)
    // Offset 4: js +8                        (78 08)  -> target = 6 + 8 = 14
    // Offset 14: mov rcx, 0x99BABF1DDA091077 (48 B9 ...)
    img[0] = 0x83u; img[1] = 0x79u; img[2] = 0x10u; img[3] = 0x00u;
    img[4] = 0x78u; img[5] = 0x08u;
    img[14] = 0x48u; img[15] = 0xB9u;
    const uint64_t hash1 = 0x99BABF1DDA091077ULL;
    std::memcpy(img + 16, &hash1, sizeof(hash1));

    uint64_t outHash = 0u;
    CHECK(vc::rage::ExtractNativeHashFromStub(img, img, img + sizeof(img), 0u, outHash));
    CHECK(outHash == hash1);
    CHECK(vc::rage::ExtractNativeHashFromStub(img, img, img + sizeof(img), hash1, outHash));
    CHECK(!vc::rage::ExtractNativeHashFromStub(img, img, img + sizeof(img), 0x1234ULL, outHash));

    // Case 2: js near (`0F 88 rel32`) + `mov r8, imm64` (`49 B8 <u64>`)
    uint8_t img2[128]{};
    img2[0] = 0x48u; img2[1] = 0x83u; img2[2] = 0xECu; img2[3] = 0x28u; // sub rsp, 28h
    img2[4] = 0x83u; img2[5] = 0x79u; img2[6] = 0x10u; img2[7] = 0x00u; // cmp dword ptr [rcx+10h], 0
    img2[8] = 0x0Fu; img2[9] = 0x88u;
    const int32_t rel32 = 20; // target = 14 + 20 = 34
    std::memcpy(img2 + 10, &rel32, sizeof(rel32));
    img2[34] = 0x49u; img2[35] = 0xB8u;
    const uint64_t hash2 = 0x15B993B9A8320786ULL;
    std::memcpy(img2 + 36, &hash2, sizeof(hash2));

    outHash = 0u;
    CHECK(vc::rage::ExtractNativeHashFromStub(img2, img2, img2 + sizeof(img2), 0u, outHash));
    CHECK(outHash == hash2);

    // Malformed stub without cmp [rcx+10h],0 must be rejected.
    uint8_t bad[32]{};
    CHECK(!vc::rage::ExtractNativeHashFromStub(bad, bad, bad + sizeof(bad), 0u, outHash));
}

void TestScriptTickSchedulerAndPin() {
    using Clock = vc::rage::ScriptTickScheduler::Clock;
    vc::rage::ScriptTickScheduler sched;
    const auto interval = std::chrono::milliseconds(16);
    sched.Reset(interval);

    const Clock::time_point t0 = Clock::now();
    // Ambient script defers inside fallback window.
    CHECK(sched.Evaluate(t0, true, false, false, false) == vc::rage::ScriptTickDecision::Defer);
    // Rich gameplay script dispatches immediately.
    CHECK(sched.Evaluate(t0 + std::chrono::milliseconds(1), true, true, true, true) ==
          vc::rage::ScriptTickDecision::DispatchRich);
    const double dt = sched.CommitDispatch(t0 + std::chrono::milliseconds(1));
    CHECK(dt >= 0.001 && dt <= 0.25);

    // RichThreadPin locks onto rich thread and skips other threads while due within fallback window.
    sched.richPin.NoteProbed(t0, 0x1234u, true);
    CHECK(sched.richPin.Observe(t0 + std::chrono::milliseconds(5), interval, 0x5678u, true) ==
          vc::rage::RichThreadPin::Gate::Skip);
    CHECK(sched.richPin.Observe(t0 + std::chrono::milliseconds(5), interval, 0x1234u, true) ==
          vc::rage::RichThreadPin::Gate::Proceed);

    // ProgramTaskFlagsCache maps (program, rangeCount) accurately and invalidates when rangeCount changes.
    vc::rage::ProgramTaskFlagsCache<4> cache;
    int scans = 0;
    auto scan = [&](uintptr_t, uint32_t rc) -> std::optional<uint8_t> {
        ++scans;
        return static_cast<uint8_t>(rc == 3 ? 0x07u : 0x01u);
    };
    CHECK(cache.LookupOrScan(0x1000u, 3u, scan) == 0x07u && scans == 1);
    CHECK(cache.LookupOrScan(0x1000u, 3u, scan) == 0x07u && scans == 1); // cached hit
    CHECK(cache.LookupOrScan(0x1000u, 4u, scan) == 0x01u && scans == 2); // range count changed -> rescan
}

void NullDerefThunk(void*) {
    volatile int* p = nullptr;
    *p = 42;
}

void GoodThunk(void* user) {
    *static_cast<int*>(user) = 123;
}

void TestFaultGuard() {
    int okVal = 0;
    const auto rOk = vc::rage::InvokeGuarded(&GoodThunk, &okVal);
    CHECK(!rOk.faulted && okVal == 123);

    const auto rBad = vc::rage::InvokeGuarded(&NullDerefThunk, nullptr);
    CHECK(rBad.faulted && rBad.exception_code == EXCEPTION_ACCESS_VIOLATION);
}

using StubFn = int (*)(int);
std::atomic<void*> g_chainOrigA{ nullptr };
std::atomic<void*> g_chainOrigB{ nullptr };
int g_chainHitsA = 0;
int g_chainHitsB = 0;

int ChainDetourA(int x) {
    ++g_chainHitsA;
    auto* orig = reinterpret_cast<StubFn>(g_chainOrigA.load(std::memory_order_acquire));
    return orig ? orig(x + 10) : -1;
}

int ChainDetourB(int x) {
    ++g_chainHitsB;
    auto* orig = reinterpret_cast<StubFn>(g_chainOrigB.load(std::memory_order_acquire));
    return orig ? orig(x + 100) : -1;
}

void TestInlineHookChaining() {
    // Allocate a synthetic x64 function: 19 NOPs (matching kScriptTickPatchLen) + `lea eax, [rcx+1]; ret`.
    auto* code = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(code != nullptr);
    if (!code) {
        return;
    }

    std::array<uint8_t, 19> expectedPrologue{};
    expectedPrologue.fill(0x90u);
    std::memcpy(code, expectedPrologue.data(), expectedPrologue.size());
    code[19] = 0x8Du; code[20] = 0x41u; code[21] = 0x01u; // lea eax, [rcx + 1]
    code[22] = 0xC3u;                                     // ret
    FlushInstructionCache(GetCurrentProcess(), code, 32);

    auto fn = reinterpret_cast<StubFn>(code);
    CHECK(fn(10) == 11);

    // 1. Install first hook (simulating external VISE patching FF 25 00 00 00 00 <detourA> + NOPs).
    g_chainOrigA.store(nullptr, std::memory_order_relaxed);
    g_chainOrigB.store(nullptr, std::memory_order_relaxed);
    g_chainHitsA = 0;
    g_chainHitsB = 0;

    vc::rage::InlineHook hookA;
    std::string err;
    CHECK(hookA.Install(code, reinterpret_cast<void*>(&ChainDetourA), expectedPrologue, expectedPrologue.size(),
                        &err, &g_chainOrigA));
    CHECK(hookA.Installed() && !hookA.IsChained());
    CHECK(code[0] == 0xFFu && code[1] == 0x25u);
    CHECK(fn(10) == 21 && g_chainHitsA == 1);

    // 2. Chain second hook (simulating ViceCam attaching after external VISE).
    vc::rage::InlineHook hookB;
    CHECK(hookB.Install(code, reinterpret_cast<void*>(&ChainDetourB), expectedPrologue, expectedPrologue.size(),
                        &err, &g_chainOrigB));
    CHECK(hookB.Installed() && hookB.IsChained());
    CHECK(g_chainOrigB.load(std::memory_order_acquire) == reinterpret_cast<void*>(&ChainDetourA));
    CHECK(fn(10) == 121 && g_chainHitsB == 1 && g_chainHitsA == 2);

    // 3. Exit restore on hookA while hookB is still at head must NOT clobber hookB's jump target.
    hookA.RestoreBytesForProcessExit();
    uint64_t headTarget = 0u;
    std::memcpy(&headTarget, code + 6, sizeof(headTarget));
    CHECK(headTarget == reinterpret_cast<uint64_t>(&ChainDetourB));
    CHECK(fn(10) == 121 && g_chainHitsB == 2 && g_chainHitsA == 3);

    // 4. Uninstalling hookB restores hookA cleanly without freeing hookA's detour.
    CHECK(hookB.Uninstall());
    std::memcpy(&headTarget, code + 6, sizeof(headTarget));
    CHECK(headTarget == reinterpret_cast<uint64_t>(&ChainDetourA));
    CHECK(fn(10) == 21 && g_chainHitsB == 2 && g_chainHitsA == 4);

    // 5. Now that hookA is back at head, exit restore & uninstall restore the original prologue.
    hookA.RestoreBytesForProcessExit();
    CHECK(std::memcmp(code, expectedPrologue.data(), expectedPrologue.size()) == 0);
    CHECK(fn(10) == 11);
    CHECK(hookA.Uninstall());

    VirtualFree(code, 0, MEM_RELEASE);
}

// ------------------------------------------------------------------ RageCamSession mock native tests

struct MockWorld {
    bool playerValid = true;
    bool inVehicle = false;
    bool switching = false;
    bool frozen = false;
    bool scriptCamActive = false;
    bool renderScriptCams = false;
    bool camExists = false;
    bool rejectScriptedHash = false;
    int32_t nextCamId = 100;
    int32_t activeCamId = 0;
    int32_t destroyedCamId = 0;
    uint32_t lastCreateHash = 0;
    vise::NativeHandle pedHandle{ 0xAAA111ULL, 0xBBB222ULL };
    vise::NativeHandle vehHandle{ 0xCCC333ULL, 0xDDD444ULL };
    vise::Vec3 pedPos{ 10.0f, 20.0f, 30.0f };
    vise::Vec3 vehPos{ 15.0f, 25.0f, 30.0f };
    vise::Vec3 gameplayCamPos{ 12.0f, 18.0f, 32.0f };
    vise::Vec3 gameplayCamRotRad{ 0.1f, 0.0f, 0.2f };
    float gameplayFov = 58.0f;
    bool hasFinalRenderedCam = false;
    vise::Vec3 finalCamPos{ 80.0f, 90.0f, 12.0f };
    vise::Vec3 finalCamRotRad{ -0.15f, 0.08f, 1.2f };
    float finalCamFov = 34.0f;
    float finalCamNearClip = 0.25f;
    uint32_t pauseStateFlags = 0u;
    bool scriptCanBePaused = true;
    int scriptPauseSetCalls = 0;
    int gamePausedTrueCalls = 0;
    int gamePausedFalseCalls = 0;
    bool lastForceRelativeIfPaused = true;
    vise::Vec3 camPos{};
    vise::Vec3 camRotRad{};
    float camFov = 0.0f;
    vise::Vec3 focusPos{};
    bool focusActive = false;
    float groundZResult = 44.0f;
    float teleportedHeadingRad = 0.0f;
    vise::NativeHandle teleportedEntity{};
    int groundProbes = 0;
    int vehicleGroundCalls = 0;
    int loadSceneStops = 0;
};

vise::Vec3 UnpackVec3Args(const uint64_t* args) {
    return {
        std::bit_cast<float>(static_cast<uint32_t>(args[0] & 0xFFFFFFFFu)),
        std::bit_cast<float>(static_cast<uint32_t>(args[0] >> 32u)),
        std::bit_cast<float>(static_cast<uint32_t>(args[1] & 0xFFFFFFFFu)),
    };
}

void PackVec3Returns(vise_native_ctx_v1* ctx, vise::Vec3 v) {
    ctx->return_count = 2u;
    ctx->returns[0] = static_cast<uint64_t>(std::bit_cast<uint32_t>(v.x)) |
                      (static_cast<uint64_t>(std::bit_cast<uint32_t>(v.y)) << 32u);
    ctx->returns[1] = static_cast<uint64_t>(std::bit_cast<uint32_t>(v.z));
}

vise_status_t VISE_CALL MockInvokeNative(void* user, uint64_t hash, vise_native_ctx_v1* ctx) {
    auto* m = static_cast<MockWorld*>(user);
    if (!m || !ctx) {
        return VISE_ERR_INVALID_ARG;
    }
    ctx->return_count = 0u;

    namespace N = vise::natives;
    if (hash == N::PLAYER::GET_PLAYER_PED || hash == N::PLAYER::PLAYER_PED_ID) {
        ctx->return_count = 2u;
        if (m->playerValid) {
            ctx->returns[0] = m->pedHandle.lo;
            ctx->returns[1] = m->pedHandle.hi;
        }
        return VISE_OK;
    }
    if (hash == N::PED::GET_VEHICLE_PED_IS_USING) {
        ctx->return_count = 2u;
        if (m->inVehicle) {
            ctx->returns[0] = m->vehHandle.lo;
            ctx->returns[1] = m->vehHandle.hi;
        }
        return VISE_OK;
    }
    if (hash == N::ENTITY::DOES_ENTITY_EXIST) {
        const vise::NativeHandle h{ ctx->args[0], ctx->args[1] };
        ctx->return_count = 1u;
        const bool isPed = (h.lo == m->pedHandle.lo && h.hi == m->pedHandle.hi && m->playerValid);
        const bool isVeh = (h.lo == m->vehHandle.lo && h.hi == m->vehHandle.hi && m->inVehicle);
        ctx->returns[0] = (isPed || isVeh) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::ENTITY::GET_ENTITY_COORDS) {
        const vise::NativeHandle h{ ctx->args[0], ctx->args[1] };
        const bool isVeh = (h.lo == m->vehHandle.lo && h.hi == m->vehHandle.hi);
        PackVec3Returns(ctx, isVeh ? m->vehPos : m->pedPos);
        return VISE_OK;
    }
    if (hash == N::ENTITY::FREEZE_ENTITY_POSITION) {
        m->frozen = (ctx->args[2] != 0u);
        return VISE_OK;
    }
    if (hash == N::ENTITY::_SET_ENTITY_COORDS_AND_HEADING_NO_OFFSET) {
        m->teleportedEntity = { ctx->args[0], ctx->args[1] };
        const vise::Vec3 pos = UnpackVec3Args(ctx->args + 2);
        const float hdg = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[4]));
        m->teleportedHeadingRad = hdg;
        if (m->teleportedEntity.lo == m->vehHandle.lo) {
            m->vehPos = pos;
        } else {
            m->pedPos = pos;
        }
        return VISE_OK;
    }
    if (hash == N::VEHICLE::SET_VEHICLE_ON_GROUND_PROPERLY) {
        ++m->vehicleGroundCalls;
        ctx->return_count = 1u;
        ctx->returns[0] = 1u;
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_GAMEPLAY_CAM_COORD) {
        PackVec3Returns(ctx, m->gameplayCamPos);
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_GAMEPLAY_CAM_ROT) {
        PackVec3Returns(ctx, m->gameplayCamRotRad);
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_GAMEPLAY_CAM_FOV) {
        ctx->return_count = 1u;
        ctx->returns[0] = std::bit_cast<uint32_t>(m->gameplayFov);
        return VISE_OK;
    }
    if (hash == N::CAMERA::CREATE_CAMERA_WITH_PARAMS) {
        const uint32_t camHash = static_cast<uint32_t>(ctx->args[0]);
        m->lastCreateHash = camHash;
        ctx->return_count = 1u;
        if (m->rejectScriptedHash && camHash == vc::RageCamSession::kCamDefaultScripted) {
            ctx->returns[0] = 0u;
            return VISE_OK;
        }
        m->camPos = UnpackVec3Args(ctx->args + 1);
        m->camRotRad = UnpackVec3Args(ctx->args + 3);
        m->camFov = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[5]));
        m->activeCamId = m->nextCamId++;
        m->camExists = true;
        m->scriptCamActive = (ctx->args[6] != 0u);
        ctx->returns[0] = static_cast<uint64_t>(m->activeCamId);
        return VISE_OK;
    }
    if (hash == N::CAMERA::CREATE_CAMERA) {
        const uint32_t camHash = static_cast<uint32_t>(ctx->args[0]);
        m->lastCreateHash = camHash;
        ctx->return_count = 1u;
        if (m->rejectScriptedHash && camHash == vc::RageCamSession::kCamDefaultScripted) {
            ctx->returns[0] = 0u;
            return VISE_OK;
        }
        m->activeCamId = m->nextCamId++;
        m->camExists = true;
        m->scriptCamActive = (ctx->args[1] != 0u);
        ctx->returns[0] = static_cast<uint64_t>(m->activeCamId);
        return VISE_OK;
    }
    if (hash == N::CAMERA::DOES_CAM_EXIST) {
        const int32_t h = static_cast<int32_t>(ctx->args[0]);
        ctx->return_count = 1u;
        ctx->returns[0] = (m->camExists && h != 0 && h == m->activeCamId) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::CAMERA::IS_CAM_ACTIVE) {
        const int32_t h = static_cast<int32_t>(ctx->args[0]);
        ctx->return_count = 1u;
        ctx->returns[0] = (m->camExists && m->scriptCamActive && h == m->activeCamId) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::CAMERA::IS_CAM_RENDERING) {
        ctx->return_count = 1u;
        ctx->returns[0] = (m->camExists && m->renderScriptCams) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::CAMERA::SET_CAM_COORD) {
        m->camPos = UnpackVec3Args(ctx->args + 1);
        return VISE_OK;
    }
    if (hash == N::CAMERA::SET_CAM_ROT) {
        m->camRotRad = UnpackVec3Args(ctx->args + 1);
        return VISE_OK;
    }
    if (hash == N::CAMERA::SET_CAM_FOV) {
        m->camFov = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[1]));
        return VISE_OK;
    }
    if (hash == N::CAMERA::SET_CAM_ACTIVE) {
        m->scriptCamActive = (ctx->args[1] != 0u);
        return VISE_OK;
    }
    if (hash == N::CAMERA::RENDER_SCRIPT_CAMS) {
        m->renderScriptCams = (ctx->args[0] != 0u);
        m->lastForceRelativeIfPaused = (ctx->args[3] != 0u);
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_FINAL_RENDERED_CAM_COORD && m->hasFinalRenderedCam) {
        PackVec3Returns(ctx, m->finalCamPos);
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_FINAL_RENDERED_CAM_ROT && m->hasFinalRenderedCam) {
        PackVec3Returns(ctx, m->finalCamRotRad);
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_FINAL_RENDERED_CAM_FOV && m->hasFinalRenderedCam) {
        ctx->return_count = 1u;
        ctx->returns[0] = static_cast<uint64_t>(std::bit_cast<uint32_t>(m->finalCamFov));
        return VISE_OK;
    }
    if (hash == N::CAMERA::GET_FINAL_RENDERED_CAM_NEAR_CLIP && m->hasFinalRenderedCam) {
        ctx->return_count = 1u;
        ctx->returns[0] = static_cast<uint64_t>(std::bit_cast<uint32_t>(m->finalCamNearClip));
        return VISE_OK;
    }
    if (hash == N::MISC::_GET_PAUSE_STATE_FLAGS) {
        ctx->return_count = 1u;
        ctx->returns[0] = static_cast<uint64_t>(m->pauseStateFlags);
        return VISE_OK;
    }
    if (hash == N::MISC::SET_THIS_SCRIPT_CAN_BE_PAUSED) {
        m->scriptCanBePaused = (ctx->args[0] != 0u);
        ++m->scriptPauseSetCalls;
        return VISE_OK;
    }
    if (hash == N::MISC::SET_GAME_PAUSED) {
        if (ctx->args[0] != 0u) {
            ++m->gamePausedTrueCalls;
        } else {
            ++m->gamePausedFalseCalls;
        }
        return VISE_OK;
    }
    if (hash == N::CAMERA::DESTROY_CAM) {
        m->destroyedCamId = static_cast<int32_t>(ctx->args[0]);
        m->scriptCamActive = false;
        m->camExists = false;
        m->activeCamId = 0;
        return VISE_OK;
    }
    if (hash == N::STREAMING::SET_FOCUS_POS_AND_VEL) {
        m->focusPos = UnpackVec3Args(ctx->args);
        m->focusActive = true;
        return VISE_OK;
    }
    if (hash == N::STREAMING::CLEAR_FOCUS) {
        m->focusActive = false;
        return VISE_OK;
    }
    if (hash == N::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS ||
        hash == N::STREAMING::IS_LOAD_SCENE_ACTIVE) {
        ctx->return_count = 1u;
        ctx->returns[0] = m->switching ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::STREAMING::IS_LOAD_SCENE_LOADED ||
        hash == N::STREAMING::LOAD_SCENE_START_SPHERE) {
        ctx->return_count = 1u;
        ctx->returns[0] = 1u;
        return VISE_OK;
    }
    if (hash == N::STREAMING::LOAD_SCENE_STOP) {
        ++m->loadSceneStops;
        return VISE_OK;
    }
    if (hash == N::STREAMING::REQUEST_COLLISION_AT_COORD) {
        return VISE_OK;
    }
    if (hash == N::MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD) {
        ++m->groundProbes;
        if (auto* gz = reinterpret_cast<float*>(static_cast<uintptr_t>(ctx->args[2]))) {
            *gz = m->groundZResult;
        }
        if (auto* n = reinterpret_cast<vise::game::AlignedVec3*>(static_cast<uintptr_t>(ctx->args[3]))) {
            n->x = 0.0f;
            n->y = 0.0f;
            n->z = 1.0f;
        }
        ctx->return_count = 1u;
        ctx->returns[0] = 1u;
        return VISE_OK;
    }
    return VISE_ERR_NOT_FOUND;
}

vise_status_t VISE_CALL MockQueryCap(void*, vise_str_view_t name, int32_t* out) {
    if (!out) return VISE_ERR_INVALID_ARG;
    const std::string_view sv(name.data ? name.data : "", name.len);
    *out = (sv == "natives") ? 1 : 0;
    return VISE_OK;
}

void TestRageCamSession() {
    MockWorld world{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;

    vc::Config cfg{};
    cfg.moveDamping = 0.0f;
    vc::RageCamSession session;

    // Unavailable ped refuses activation cleanly.
    world.playerValid = false;
    CHECK(!session.Activate(&host, cfg));
    CHECK(!session.Snapshot().active);

    // Activate seeds pose & FOV from gameplay cam, creates DEFAULT_SCRIPTED_CAMERA, freezes ped, sets focus.
    world.playerValid = true;
    CHECK(session.Activate(&host, cfg));
    {
        const vc::SessionSnapshot snap = session.Snapshot();
        CHECK(snap.active && world.frozen && world.scriptCamActive && world.renderScriptCams);
        CHECK(snap.camHandle == 100 && snap.camType == "SCRIPTED");
        CHECK(snap.camExists && snap.camIsActive && snap.camIsRendering);
        CHECK(snap.lastCreateStatus == VISE_OK && snap.lastRenderStatus == VISE_OK);
        CHECK(world.lastCreateHash == vc::RageCamSession::kCamDefaultScripted);
    }
    CHECK(Near(world.camPos.x, 12.0f) && Near(world.camPos.y, 18.0f) && Near(world.camPos.z, 32.0f));
    CHECK(Near(world.camFov, 58.0f));
    CHECK(world.focusActive && Near(world.focusPos.x, 12.0f));

    // Tick moves camera and updates native SET_CAM_* + streaming focus.
    vc::CamInput fly{};
    fly.move[2] = 1.0f;
    session.Tick(&host, fly, cfg, 0.05f);
    CHECK(world.camPos.y > 18.0f && Near(world.focusPos.y, world.camPos.y));

    // If game destroys the scripted cam mid-session, Tick recreates it automatically.
    world.camExists = false;
    session.Tick(&host, fly, cfg, 0.05f);
    CHECK(session.Snapshot().camHandle == 101 && session.Snapshot().camExists && world.renderScriptCams);

    // Teleport player ped with ground-Z snap (ped offset +1.0 m -> 45.0 m).
    session.BeginTeleport(&host, cfg, 25.0f, 35.0f, 60.0f, 90.0f, true);
    CHECK(world.groundProbes >= 1);
    CHECK(Near(world.pedPos.x, 25.0f) && Near(world.pedPos.y, 35.0f) && Near(world.pedPos.z, 45.0f));
    CHECK(Near(world.teleportedHeadingRad, vc::DegToRad(90.0f)));
    CHECK(world.frozen); // ped stays frozen while freecam active!

    // Waypoint jump moves freecam immediately.
    vc::Waypoint wp{ "Beach", -200.0f, 400.0f, 80.0f, -10.0f, 45.0f, 5.0f, 75.0f };
    session.JumpToWaypoint(&host, cfg, wp);
    CHECK(Near(world.camPos.x, -200.0f) && Near(world.camPos.y, 400.0f) && Near(world.camPos.z, 80.0f));
    CHECK(Near(world.camFov, 75.0f));
    CHECK(Near(world.camRotRad.y, vc::DegToRad(5.0f)));

    // Far vehicle teleport enters streaming phase then finishes when load scene is ready.
    world.inVehicle = true;
    world.groundZResult = 22.0f;
    session.BeginTeleport(&host, cfg, 500.0f, 500.0f, 40.0f, 0.0f, true);
    CHECK(session.Snapshot().teleportPending);
    session.Tick(&host, vc::CamInput{}, cfg, 0.06f);
    CHECK(!session.Snapshot().teleportPending);
    CHECK(world.loadSceneStops >= 1 && world.vehicleGroundCalls >= 1);
    CHECK(Near(world.vehPos.x, 500.0f) && Near(world.vehPos.y, 500.0f) && Near(world.vehPos.z, 22.5f));

    // Deactivate destroys script cam, restores focus & unfreezes ped.
    session.Deactivate(&host, cfg);
    CHECK(!session.Snapshot().active && !world.renderScriptCams && world.destroyedCamId == 101);
    CHECK(session.Snapshot().camHandle == 0);
    CHECK(!world.focusActive && !world.frozen);

    // Fallback to DEFAULT_ANIMATED_CAMERA if DEFAULT_SCRIPTED_CAMERA returns 0.
    world.rejectScriptedHash = true;
    CHECK(session.Activate(&host, cfg));
    CHECK(session.Snapshot().camType == "ANIMATED" && session.Snapshot().camHandle == 102);
    CHECK(world.lastCreateHash == vc::RageCamSession::kCamDefaultAnimated);
    session.Deactivate(&host, cfg);
}

// ------------------------------------------------------------------ config / waypoints / runtime

void TestNativePhotoModeSupport() {
    MockWorld world{};
    world.hasFinalRenderedCam = true;
    world.pauseStateFlags = 0x04u; // Simulate native Photo Mode pause ownership

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;

    vc::Config cfg{};
    cfg.moveDamping = 0.0f;
    vc::RageCamSession session;

    // 1. Passive telemetry polling mirrors GET_FINAL_RENDERED_CAM_* while FreeCam is OFF.
    session.Tick(&host, vc::CamInput{}, cfg, 0.016f);
    {
        const vc::SessionSnapshot passive = session.Snapshot();
        CHECK(!passive.active);
        CHECK(passive.nativePaused && passive.pauseStateFlags == 0x04u);
        CHECK(Near(passive.cam.pos[0], 80.0f) && Near(passive.cam.pos[1], 90.0f) && Near(passive.cam.pos[2], 12.0f));
        CHECK(Near(passive.cam.fov, 34.0f));
        CHECK(Near(passive.cam.nearClip, 0.25f));
    }

    // 2. Activating inside native Photo Mode seeds from GET_FINAL_RENDERED_CAM_*,
    //    sets script pause immunity, and passes force_relative_if_paused = false.
    CHECK(session.Activate(&host, cfg));
    CHECK(!world.scriptCanBePaused && world.scriptPauseSetCalls >= 1);
    CHECK(!world.lastForceRelativeIfPaused);
    CHECK(Near(world.camPos.x, 80.0f) && Near(world.camPos.y, 90.0f) && Near(world.camPos.z, 12.0f));
    CHECK(Near(world.camFov, 34.0f));
    CHECK(Near(world.camRotRad.y, 0.08f));

    // 3. Frame-skip / Deactivate must NOT call SET_GAME_PAUSED(false) when Photo Mode owns the pause.
    vc::SessionControls ctrls{};
    ctrls.timePaused = true;
    ctrls.hardPause = true;
    ctrls.pendingFrameSkips = 1;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.gamePausedFalseCalls == 0);

    session.Deactivate(&host, cfg);
    CHECK(world.gamePausedFalseCalls == 0);
    CHECK(world.scriptCanBePaused); // restored cleanly on exit

    // 4. Fallback check: scheduler default defer wait is <= 16ms for paused responsiveness.
    CHECK(vc::rage::ScriptTickScheduler::kDefaultFallbackDeferWait <= std::chrono::milliseconds(16));

    // 5. Dead-man input-capture watchdog check (never lock user out when script ticks stall).
    CHECK(!vc::FreeCam::IsTickTimestampFresh(1000u, 0u, 350u));
    CHECK(vc::FreeCam::IsTickTimestampFresh(1000u, 800u, 350u));
    CHECK(vc::FreeCam::IsTickTimestampFresh(1000u, 650u, 350u));
    CHECK(!vc::FreeCam::IsTickTimestampFresh(1000u, 649u, 350u));
    CHECK(!vc::FreeCam::IsTickTimestampFresh(500u, 600u, 350u));
}

void TestWaypointsPersistence() {
    const std::filesystem::path dir = TempDir(L"vicecam_wp_tests");
    const std::filesystem::path path = vc::GetWaypointsPath(dir);
    CHECK(vc::LoadWaypoints(path).empty());

    std::vector<vc::Waypoint> wps = {
        { "Ocean Drive Sunset", 123.45f, -678.9f, 25.5f, -12.0f, 45.0f, 3.5f, 55.0f },
        { "Downtown Skyline", -500.0f, 900.25f, 180.0f, 5.0f, -135.0f, 0.0f, 75.0f },
    };
    CHECK(vc::SaveWaypoints(path, wps));
    CHECK(!std::filesystem::exists(path.wstring() + L".tmp"));

    const std::vector<vc::Waypoint> loaded = vc::LoadWaypoints(path);
    CHECK(loaded.size() == 2);
    if (loaded.size() == 2) {
        CHECK(loaded[0].name == wps[0].name && Near(loaded[0].x, wps[0].x) && Near(loaded[0].fov, 55.0f));
        CHECK(loaded[1].name == wps[1].name && Near(loaded[1].z, wps[1].z) && Near(loaded[1].yaw, -135.0f));
    }
    std::filesystem::remove_all(dir);
}

void TestConfig() {
    CHECK(vc::ParseKey(L"w") == 'W');
    CHECK(vc::ParseKey(L"F2") == VK_F2);
    CHECK(vc::ParseKey(L"f24") == VK_F24);
    CHECK(vc::ParseKey(L"F25") == 0);
    CHECK(vc::ParseKey(L"space") == VK_SPACE);
    CHECK(vc::ParseKey(L"Alt") == VK_MENU);
    CHECK(vc::ParseKey(L"Insert") == VK_INSERT);
    CHECK(vc::ParseKey(L"+") == VK_OEM_PLUS && vc::ParseKey(L"Minus") == VK_OEM_MINUS);
    CHECK(vc::ParseKey(L"[") == VK_OEM_4 && vc::ParseKey(L"RBracket") == VK_OEM_6);
    CHECK(vc::ParseKey(L"0x41") == 'A');
    CHECK(vc::ParseKey(L"bogus") == 0);
    CHECK(vc::ParseKey(L"") == 0);

    const std::filesystem::path dir = TempDir(L"vicecam_tests");
    const vc::Config c = vc::LoadOrCreateConfig(dir);
    const vc::Config d{};
    CHECK(std::filesystem::exists(vc::GetIniPath(dir)));
    CHECK(c.toggleHudVk == 'H' && c.cornerVk == VK_F4 && !c.requireCtrl && !c.requireShift && !c.requireAlt);
    CHECK(vc::Input::HotkeyMods(c) == 0u);
    CHECK(c.keys.down == 'C' && c.keys.slow == VK_CONTROL && c.keys.up == VK_SPACE && c.keys.reset == 'R' &&
          c.keys.teleport == 'T' && c.keys.fovIn == 'Z' && c.keys.fovOut == 'X' && c.keys.speedUp == VK_OEM_PLUS);
    CHECK(Near(c.mouseSens, d.mouseSens) && c.dzLeft == d.dzLeft && c.dzRight == d.dzRight);
    CHECK(Near(c.baseSpeed, 18.0f) && Near(c.speedDefault, 1.0f) && Near(c.fovDefault, 50.0f) &&
          Near(c.fovMax, 145.0f) && Near(c.moveDamping, 8.0f));
    CHECK(c.freezePlayer && c.updateStreamingFocus && c.teleportGroundSnap);
    CHECK(c.wheelAdjustsFov && c.hudMode == vc::HudMode::Minimal && c.hudCorner == vc::HudCorner::TopRight);
    CHECK(Near(c.menuScale, 1.00f));

    vc::SaveHudMode(dir, vc::HudMode::Hidden);
    vc::SaveHudCorner(dir, vc::HudCorner::BottomRight);
    vc::SaveMenuScale(dir, 1.45f);
    WritePrivateProfileStringW(L"keys", L"teleport", L"G", vc::GetIniPath(dir).c_str());
    const vc::Config r = vc::LoadOrCreateConfig(dir);
    CHECK(r.hudMode == vc::HudMode::Hidden && r.hudCorner == vc::HudCorner::BottomRight);
    CHECK(Near(r.menuScale, 1.45f));
    CHECK(r.keys.teleport == 'G');

    // [controls] default values & user overrides
    CHECK(c.controls.keyToggleFreecam == VK_END && c.controls.keyToggleMenu == VK_TAB &&
          c.controls.keyTeleport == 'T' && c.controls.keyTeleportMods == 1 && c.controls.keyMoveUp == 0x20 &&
          c.controls.keyMoveDown == 0x43 && c.controls.keySpeedFast == VK_LSHIFT &&
          c.controls.keySpeedSlow == VK_LCONTROL);
    CHECK(c.controls.padChordMod1 == 0x0100 && c.controls.padChordMod2 == 0x0200 &&
          c.controls.padToggleFreecam == 0 && c.controls.padToggleMenu == 0x8000 &&
          c.controls.padTeleport == 0x1000 && c.controls.padMoveUp == vc::kPadTriggerRT &&
          c.controls.padMoveDown == vc::kPadTriggerLT && c.controls.padSpeedBoost == 0x0040);

    const auto setControl = [&dir](const wchar_t* key, const wchar_t* value) {
        WritePrivateProfileStringW(L"controls", key, value, vc::GetIniPath(dir).c_str());
    };
    setControl(L"key_toggle_freecam", L"0x75");  // F6
    setControl(L"key_move_down", L"0xA2");       // Left Ctrl
    setControl(L"pad_toggle_freecam", L"0x2000");  // B
    setControl(L"pad_move_up", L"0x0200");         // RB
    const vc::Config reloaded = vc::LoadOrCreateConfig(dir);
    CHECK(reloaded.controls.keyToggleFreecam == VK_F6 &&
          reloaded.controls.keyMoveDown == VK_LCONTROL &&
          reloaded.controls.padToggleFreecam == 0x2000 &&
          reloaded.controls.padMoveUp == 0x0200);

    // Friendly VK / XInput display names
    CHECK(vc::FriendlyKeyName(VK_SPACE) == L"Space" &&
          vc::FriendlyKeyName(VK_LCONTROL) == L"Left Ctrl" &&
          vc::FriendlyKeyName(VK_LSHIFT) == L"LShift" &&
          vc::FriendlyKeyName(VK_F2) == L"F2");
    CHECK(vc::FriendlyPadName(vc::kPadTriggerRT) == L"RT" &&
          vc::FriendlyPadName(vc::kPadTriggerLT) == L"LT" &&
          vc::FriendlyPadName(0x0100) == L"LB" &&
          vc::FriendlyPadName(0x8000) == L"Y" &&
          vc::FriendlyPadName(0x0040) == L"LS");

    std::filesystem::remove_all(dir);
}

// A mock VISE host: records the tick it is handed so the test can fire it.
vise_tick_fn g_mockTick = nullptr;
bool g_mockUnregistered = false;
float g_mockDt = 0.0f;
const vise_host_api_v1* g_mockSeenHost = nullptr;

void TestRuntimeDetection() {
    CHECK(std::string(vc::DetectRuntime().Name()) == "Standalone ASI");

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.register_tick = [](void*, vise_tick_fn fn, void*, vise_handle_t* out) -> vise_status_t {
        g_mockTick = fn;
        *out = { 1u, 1u };
        return VISE_OK;
    };
    host.unregister_tick = [](void*, vise_handle_t h) -> vise_status_t {
        g_mockUnregistered = h.id == 1u;
        return VISE_OK;
    };
    vise_plugin_info_v1 info{};

    // A host without natives is accepted but leaves us standalone.
    CHECK(vise_plugin_init(&host, &info) == VISE_OK);
    CHECK(std::string(vc::DetectRuntime().Name()) == "Standalone ASI");

    host.invoke_native = [](void*, uint64_t, vise_native_ctx_v1*) -> vise_status_t { return VISE_ERR_NOT_FOUND; };
    host.abi_major = VISE_ABI_MAJOR + 1;
    CHECK(vise_plugin_init(&host, &info) == VISE_ERR_ABI_MISMATCH);
    host.abi_major = VISE_ABI_MAJOR;
    CHECK(vise_plugin_init(&host, nullptr) == VISE_ERR_INVALID_ARG);

    CHECK(vise_plugin_init(&host, &info) == VISE_OK);
    CHECK(std::string(info.name.data, info.name.len) == "ViceCam");
    vc::IGameBackend& backend = vc::DetectRuntime();
    CHECK(std::string(backend.Name()) == "VISE");

    g_mockTick(nullptr, 0.5);  // before Start: dropped
    CHECK(g_mockSeenHost == nullptr);
    backend.Start([](const vise_host_api_v1* h, float dt) {
        g_mockSeenHost = h;
        g_mockDt = dt;
    });
    CHECK(backend.Status().state == vc::rage::RuntimeStatus::State::Attached);
    g_mockTick(nullptr, 0.5);
    CHECK(g_mockSeenHost == &host && Near(g_mockDt, 0.5f));
    CHECK(backend.Status().scriptTicks == 1u);

    vise_plugin_shutdown(&host);
    CHECK(g_mockUnregistered);
    CHECK(std::string(vc::DetectRuntime().Name()) == "Standalone ASI");
}

void TestMenuNavTracker() {
    vc::MenuNavTracker tr;

    // Keyboard Down rising edge fires immediately, then waits for initial delay (0.32s) before repeating.
    vc::MenuRawHardware hw{};
    hw.keyDown = true;
    vc::MenuInput m = tr.Update(hw, 0.016f);
    CHECK(m.navY == 1 && m.adjustX == 0);

    // Still held during initial delay: no repeat yet.
    int firesDuringDelay = 0;
    for (int i = 0; i < 15; ++i) { // 15 * 0.016 = 0.24s < 0.32s
        firesDuringDelay += tr.Update(hw, 0.016f).navY;
    }
    CHECK(firesDuringDelay == 0);

    // Continuing to hold past 0.32s triggers hold-to-repeat.
    int repeatFires = 0;
    for (int i = 0; i < 20; ++i) { // +0.32s more
        repeatFires += tr.Update(hw, 0.016f).navY;
    }
    CHECK(repeatFires >= 2);

    // Release resets state; next D-Pad Up press fires immediately on rising edge.
    hw = {};
    CHECK(tr.Update(hw, 0.016f).navY == 0);
    hw.padButtons = 0x0001u; // XINPUT_GAMEPAD_DPAD_UP
    CHECK(tr.Update(hw, 0.016f).navY == -1);

    // D-Pad Right fires immediately and accelerates adjustAccel while held.
    hw = {};
    hw.padButtons = 0x0008u; // XINPUT_GAMEPAD_DPAD_RIGHT
    m = tr.Update(hw, 0.016f);
    CHECK(m.adjustX == 1 && Near(m.adjustAccel, 1.0f));
    for (int i = 0; i < 30; ++i) {
        m = tr.Update(hw, 0.016f);
    }
    CHECK(m.adjustAccel > 1.5f);

    // Edge-triggered A / B / X / Y and Enter / Backspace / Delete fire once per press.
    tr.Reset();
    hw = {};
    hw.keyEnter = true;
    CHECK(tr.Update(hw, 0.016f).select);
    CHECK(!tr.Update(hw, 0.016f).select);

    hw = {};
    hw.padButtons = 0x2000u; // B
    CHECK(tr.Update(hw, 0.016f).back);
    CHECK(!tr.Update(hw, 0.016f).back);

    // LB + RB chord suppresses Pad A/B/X/Y menu actions.
    hw = {};
    hw.padButtons = 0x0300u | 0x4000u; // LB + RB + X
    m = tr.Update(hw, 0.016f);
    CHECK(!m.resetOrDelete && !m.select && !m.back && !m.quickTeleport);

    // textInputActive blocks keyboard arrows/Enter but still allows controller D-Pad & A.
    tr.Reset();
    hw = {};
    hw.keyDown = true;
    hw.keyEnter = true;
    m = tr.Update(hw, 0.016f, true);
    CHECK(m.navY == 0 && !m.select);
    hw.padButtons = 0x0002u | 0x1000u; // D-Pad Down + A
    m = tr.Update(hw, 0.016f, true);
    CHECK(m.navY == 1 && m.select);
}

void TestKeyNames() {
    const uint32_t keys[] = { 'A', 'Z', '0', VK_F1, VK_F12, VK_F24, VK_SPACE, VK_INSERT, VK_OEM_PLUS, VK_OEM_MINUS,
                              VK_OEM_4, VK_OEM_6, VK_UP, VK_TAB, VK_SHIFT, VK_CONTROL, VK_MENU, VK_OEM_COMMA, VK_NUMPAD5 };
    for (const uint32_t vk : keys) {
        CHECK(vc::ParseKey(vc::KeyName(vk)) == vk);
    }
    CHECK(vc::KeyName(VK_F2) == L"F2" && vc::KeyName(VK_INSERT) == L"Insert" && vc::KeyName(VK_CONTROL) == L"Ctrl");
}

} // namespace

int main() {
    TestRuntimeDetection();
    TestKeyNames();
    TestMenuNavTracker();
    TestStickCurve();
    TestRageBasisAndFlight();
    TestPeHeaderInspector();
    TestPdataStubExtractor();
    TestScriptTickSchedulerAndPin();
    TestFaultGuard();
    TestInlineHookChaining();
    TestRageCamSession();
    TestNativePhotoModeSupport();
    TestWaypointsPersistence();
    TestConfig();
    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    const int s6Failures = shuttersix::tests::RunShutterSixUnitTests();
    return g_failures + s6Failures;
}
