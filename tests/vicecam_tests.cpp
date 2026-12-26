// SPDX-License-Identifier: GPL-3.0-or-later
// Self-checks for ViceCam's standalone Native Bridge runtime, camera math, session logic,
// waypoints persistence, config, input curves, and runtime detection. Exit code = failures.

#include "backend.h"
#include "camera.h"
#include "config.h"
#include "keybinds.h"
#include "freecam.h"
#include "input.h"
#include "optics/photo_studio_presets.h"
#include "vicesuite.h"
#include "rage/fault_guard.h"
#include "pipe/pipe_viewport.h"
#include "rage/inline_hook.h"
#include "rage/photo_cam.h"
#include "rage/rage_runtime.h"
#include "rage/script_scheduler.h"
#include "rage/shadow_light.h"
#include "rage/photo_pause.h"
#include "rage/time_fold.h"
#include "rage/vise_sdk.h"
#include "rage_cam_session.h"
#include "shuttersix_unit_tests.h"
#include "tick_arbiter.h"
#include "ui/drawer_state.h"
#include "waypoints.h"
#include "world/ped_catalog.h"
#include "world/scene_preset.h"

#include <intrin.h>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info);
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host);

extern "C" unsigned long _tls_index;  // this module's TLS slot (CRT)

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
    CHECK(vc::PadRollDir(0x0008u, false) == 1.0f);           // D-pad Right tilts like RB
    CHECK(vc::PadRollDir(0x0004u, false) == -1.0f);          // D-pad Left tilts like LB
    CHECK(vc::PadRollDir(0x0200u | 0x0008u, false) == 1.0f); // both together do not double the rate
    CHECK(vc::PadRollDir(0x0008u, true) == 0.0f);            // the open drawer owns the D-pad
    CHECK(vc::PadRollDir(0x0200u, true) == 1.0f);            // RB / LB still tilt with the drawer open
    CHECK(vc::ApplyTriggerCurve(30, 30) == 0.0f);
    CHECK(Near(vc::ApplyTriggerCurve(255, 30), 1.0f));
}

void TestPadFeelAndDjiLayout() {
    // Triggers follow the pressure, and the curve keeps a light press slow without losing the full press.
    float previous = 0.0f;
    for (int raw = 40; raw <= 255; raw += 43) {
        const float v = vc::ApplyTriggerCurve(raw, 30, 0.6f);
        CHECK(v > previous && v <= 1.0f);
        previous = v;
    }
    CHECK(vc::ApplyTriggerCurve(90, 30, 0.6f) < vc::ApplyTriggerCurve(90, 30));
    CHECK(Near(vc::ApplyTriggerCurve(255, 30, 0.6f), 1.0f));

    // The D-pad has no pressure: a tap is fine, a long press reaches full speed and stays there.
    CHECK(Near(vc::DpadRamp(0.0f), 0.2f) && Near(vc::DpadRamp(0.6f), 0.6f));
    CHECK(Near(vc::DpadRamp(1.2f), 1.0f) && Near(vc::DpadRamp(9.0f), 1.0f));

    const vc::PadFlight classic = vc::MapPadFlight(false, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f);
    CHECK(Near(classic.strafe, 0.1f) && Near(classic.forward, 0.2f) && Near(classic.climb, 0.5f));
    CHECK(Near(classic.yaw, 0.3f) && Near(classic.tilt, 0.4f) && !classic.level);

    const vc::PadFlight dji = vc::MapPadFlight(true, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f);
    CHECK(Near(dji.yaw, 0.1f) && Near(dji.climb, 0.2f));                       // left stick
    CHECK(Near(dji.strafe, 0.3f) && Near(dji.forward, 0.4f) && dji.level);     // right stick
    CHECK(Near(dji.tilt, 0.5f));                                               // triggers = gimbal
    CHECK(!vc::MapPadFlight(true, 0.1f, 0.2f, 0.0f, 0.0f, 0.5f).level);        // keyboard flight keeps its direction

    // Camera tilted 60 degrees down: a drone goes forward at the same height and full speed, the classic flight dives.
    vc::Config cfg{};
    cfg.baseSpeed = 10.0f;
    cfg.moveDamping = 0.0f;
    vc::CamInput in{};
    in.move[2] = 1.0f;
    vc::CamState drone = vc::MakeInitialCamState(cfg);
    drone.pitch = -60.0f;
    vc::CamState diver = drone;
    vc::Integrate(diver, in, cfg, 0.1f);
    CHECK(diver.pos[2] < -0.5f);
    in.levelFlight = true;
    vc::Integrate(drone, in, cfg, 0.1f);
    CHECK(Near(drone.pos[2], 0.0f) && Near(drone.pos[1], 1.0f) && Near(drone.pitch, -60.0f));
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
        CHECK(vc::rage::IsCompatibleGamePe(*id));
    }

    // Native-mode runners (e.g. Tequila Native: 0x0B073000 = 185020416) append a small bootstrap section.
    CHECK(vc::rage::IsCompatibleGamePe({ 0x8664u, 185020416u, vc::rage::kExpectedCoffTimestamp }));
    CHECK(!vc::rage::IsCompatibleGamePe({ 0x8664u, vc::rage::kExpectedImageSize - 0x1000u, vc::rage::kExpectedCoffTimestamp }));
    CHECK(!vc::rage::IsCompatibleGamePe({ 0x8664u, vc::rage::kExpectedImageSize + vc::rage::kMaxNativeImageSizeSlack + 1u, vc::rage::kExpectedCoffTimestamp }));
    CHECK(!vc::rage::IsCompatibleGamePe({ 0x8664u, 185020416u, vc::rage::kExpectedCoffTimestamp + 1u }));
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

    // One tick per frame, the short frame after a slow one too: without a tick, our lamps go out for that frame, and
    // two may draw them twice. The script passes once per frame while time is held, more often otherwise.
    for (const int passes : { 1, 3 }) {
        vc::rage::ScriptTickScheduler frames;
        frames.Reset(vc::rage::ScriptTickScheduler::kRuntimeInterval);
        int ticks = 0;
        const auto call = [&](int ms, uintptr_t thread) { // same order as ScriptTickDetour
            const Clock::time_point now = t0 + std::chrono::milliseconds(ms);
            const bool due = !frames.initializedClock || now >= frames.nextTick;
            if (frames.richPin.Observe(now, frames.tickInterval, thread, due) == vc::rage::RichThreadPin::Gate::Proceed && due) {
                const auto decision = frames.Evaluate(now, true, true, true, true);
                frames.richPin.NoteProbed(now, thread, true);
                if (vc::rage::IsDispatchDecision(decision)) {
                    (void)frames.CommitDispatch(now);
                    ++ticks;
                }
            }
        };
        for (const int start : { 0, 16, 41, 49, 65 }) { // 25 ms, then 8 ms
            for (int pass = 0; pass < passes; ++pass) {
                call(start + pass, 0x1234u);
            }
            call(start + 5, 0x5678u); // another script of the same frame
        }
        CHECK(ticks == 5);
    }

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

#if defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable : 4324) // MockWorld embeds alignas(16) LookAtDesc for ABI capture
#endif
struct MockWorld {
    bool playerValid = true;
    bool inVehicle = false;
    bool switching = false;
    bool frozen = false;
    bool scriptCamActive = false;
    bool renderScriptCams = false;
    bool refuseScriptCams = false; // engine keeps its own camera on screen
    bool camExists = false;
    bool rejectScriptedHash = false;
    int32_t nextCamId = 100;
    int32_t activeCamId = 0;
    int32_t destroyedCamId = 0;
    uint32_t lastCreateHash = 0;
    vise::NativeHandle pedHandle{ 0xAAA111ULL, 0xBBB222ULL };
    vise::NativeHandle vehHandle{ 0xCCC333ULL, 0xDDD444ULL };
    vise::NativeHandle parkedHandle{ 0xCCC555ULL, 0xDDD666ULL };
    vise::NativeHandle inView{}; // what a ray from the camera meets
    int32_t headlights[2]{};     // of the vehicle, of the parked one
    int headlightCalls = 0;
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
    float edgeX = 1e9f; // past this x the ground is 10 m lower
    int modelsReleased = 0;
    float teleportedHeadingRad = 0.0f;
    vise::NativeHandle teleportedEntity{};
    int groundProbes = 0;
    int vehicleGroundCalls = 0;
    int loadSceneStops = 0;
    vise::NativeHandle npcHandle{ 0xEEE555ULL, 0xFFF666ULL };
    bool npcExists = false;
    std::optional<vise::Vec3> npcPos; // else with the player
    bool npcFrozen = false;
    bool npcVisible = true;
    int closestPedCalls = 0;
    int closestPedBadAbiCalls = 0;
    int drawLightCalls = 0;
    int managedLightShadowCalls = 0;
    bool cutscenePlaying = false;
    bool screenFadedIn = true;
    int unlockTimeScaleCalls = 0;
    int setTimeScaleCalls = 0;
    bool zeroTimeScaleCalled = false;
    float lastTimeScale = 1.0f;
    bool greatestWinsAtLastScale = false; // time_fold mode when SET_TIME_SCALE ran
    uint32_t lastTimecycleHash = 0u;
    float lastTimecycleStrength = 0.0f;
    int setTimecycleCalls = 0;
    int setTimecycleStrengthCalls = 0;
    int clearTimecycleCalls = 0;
    // Weather as game build 1.0.2.1 keeps it: a script type stays until its "persist" slot is cleared.
    uint32_t gameWeather = 0xCF3A0F21u;
    uint32_t shownWeather = 0xCF3A0F21u;
    bool weatherPersist = false;
    bool weatherLock = false;
    int clock[3] = { 9, 30, 0 };
    int setClockCalls = 0;
    float sunriseHours = 7.0f;
    float sunsetHours = 18.25f;
    // Studio: poses, expressions and created peds
    std::vector<vise::NativeHandle> spawned;
    std::vector<vise::NativeHandle> deleted;
    uint32_t scenario = 0u; // what the character plays
    uint32_t scenarioNext = 0u; // what it plays once it has ended the old one
    int scenarioLeaving = 0;    // ticks of that end
    int scenarioLeavingTicks = 0; // > 0: a new pose waits that long for the end of the old one
    bool scenarioActive = true;
    int scenarioCalls = 0;
    uint32_t scenarioCells = 0u;
    std::vector<uint32_t> damagePacks; // on any ped
    int damageCalls = 0;
    uint32_t still = 0u; // clip that the last ped holds, and the one on top of it for the hands
    uint32_t grip = 0u;
    int stillCalls = 0;
    int gripCalls = 0;
    bool clipReported = true; // the game reports a clip only some frames after the call
    float stillSpeed = -1.0f;
    uint32_t stillFilter = 0u; // the part of the body that the clip for the hands moves
    uint32_t stillDict = 0u;
    uint32_t missingDict = 0u; // a file that the game does not have
    struct Attached {
        uint64_t to = 0u;
        int32_t bone = 0;
        vise::Vec3 pos{}, rot{};
    };
    std::map<uint64_t, Attached> attached; // by object
    std::map<int32_t, uint64_t> armGoesTo; // SET_IK_TARGET of this tick, by arm: 4 = right, 3 = left
    std::set<int32_t> ownWeaponsHidden;
    int clearTasksCalls = 0;
    bool filesLoaded = true; // models and animation files
    int faceCalls = 0;
    uint32_t lastFaceClip = 0u;
    int dictsRemoved = 0;
    int lookAtTaskCalls = 0;
    int lookAtIkCalls = 0;
    int clearLookAtCalls = 0;
    uint32_t lastLookAtTaskCells = 0u;
    uint32_t lastLookAtIkCells = 0u;
    int32_t lastLookAtPriority = 0;
    bool lastLookAtAligned = false;
    bool lastLookAtIkAligned = false;
    vc::LookAtDesc lastLookAtTaskDesc{};
    vc::LookAtDesc lastLookAtIkDesc{};
    vise::NativeHandle lastClearLookAtPed{};
    struct Prop {
        vise::NativeHandle handle{};
        vise::Vec3 pos{};
        vise::Vec3 rot{};
        float scale = 1.0f;
        float seenAtScale = 1.0f; // when it last moved: a paused game looks at the size only then
        bool solid = true;
        int owner = 0;
        uint64_t model = 0u; // 0 = any
        int32_t lamp[3]{ -1, -1, -1 };
        float lampPower = -1.0f;
        bool visible = true;
        int visibilityCalls = 0;
    };
    std::vector<Prop> props; // objects, ours and those of the game
    int script = 0;          // our tick runs in one script of the game, then in another
};
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif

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
        const bool isNpc = (h.lo == m->npcHandle.lo && h.hi == m->npcHandle.hi && m->npcExists);
        const bool isCast = std::any_of(m->spawned.begin(), m->spawned.end(),
                                        [&](const vise::NativeHandle& s) { return s.lo == h.lo && s.hi == h.hi; });
        const bool isProp = std::any_of(m->props.begin(), m->props.end(),
                                        [&](const MockWorld::Prop& p) { return p.handle.lo == h.lo && p.handle.hi == h.hi; });
        const bool isParked = h.lo == m->parkedHandle.lo && h.hi == m->parkedHandle.hi;
        ctx->returns[0] = (isPed || isVeh || isParked || isNpc || isCast || isProp) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::ENTITY::IS_ENTITY_A_VEHICLE) {
        ctx->return_count = 1u;
        ctx->returns[0] = ctx->args[0] == m->vehHandle.lo || ctx->args[0] == m->parkedHandle.lo ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::VEHICLE::_GET_HEADLIGHT_STATE || hash == N::VEHICLE::_SET_HEADLIGHT_STATE_OF_VEHICLE) {
        int32_t& state = m->headlights[ctx->args[0] == m->parkedHandle.lo ? 1 : 0];
        if (hash == N::VEHICLE::_GET_HEADLIGHT_STATE) {
            ctx->return_count = 1u;
            ctx->returns[0] = static_cast<uint64_t>(state);
        } else {
            state = static_cast<int32_t>(ctx->args[2]);
            ++m->headlightCalls;
        }
        return VISE_OK;
    }
    if (hash == N::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE && m->inView.valid()) {
        ctx->return_count = 1u;
        ctx->returns[0] = 1u;
        return VISE_OK;
    }
    if (hash == N::SHAPETEST::GET_SHAPE_TEST_RESULT && m->inView.valid()) {
        *reinterpret_cast<int32_t*>(ctx->args[1]) = 1;
        *reinterpret_cast<vise::NativeHandle*>(ctx->args[4]) = m->inView;
        ctx->return_count = 1u;
        ctx->returns[0] = 2u;
        return VISE_OK;
    }
    if (hash == N::OBJECT::GET_CLOSEST_OBJECT_OF_TYPE) {
        const vise::Vec3 at = UnpackVec3Args(ctx->args);
        const float radius = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[2]));
        ctx->return_count = 2u;
        for (const MockWorld::Prop& p : m->props) {
            if (std::hypot(p.pos.x - at.x, p.pos.y - at.y, p.pos.z - at.z) <= radius &&
                (p.model == 0u || p.model == ctx->args[3])) {
                ctx->returns[0] = p.handle.lo;
                ctx->returns[1] = p.handle.hi;
            }
        }
        return VISE_OK;
    }
    if (hash == N::ENTITY::SET_ENTITY_AS_MISSION_ENTITY) {
        for (MockWorld::Prop& p : m->props) {
            if (p.handle.lo == ctx->args[0] && p.handle.hi == ctx->args[1]) p.owner = m->script;
        }
        return VISE_OK;
    }
    if (hash == N::OBJECT::DELETE_OBJECT) {
        auto* h = reinterpret_cast<vise::NativeHandle*>(static_cast<uintptr_t>(ctx->args[0]));
        std::erase_if(m->props, [&](const MockWorld::Prop& p) { // as the game: only for the script that owns it
            return p.handle.lo == h->lo && p.handle.hi == h->hi && p.owner == m->script;
        });
        *h = {};
        return VISE_OK;
    }
    if (hash == N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET || hash == N::ENTITY::SET_ENTITY_ROTATION ||
        hash == N::OBJECT::_SET_OBJECT_SCALE || hash == N::ENTITY::SET_ENTITY_COLLISION ||
        hash == N::GRAPHICS::_SET_LIGHTS_COLOR_FOR_ENTITY || hash == N::GRAPHICS::_SET_LIGHTS_INTENSITY_FOR_ENTITY) {
        for (MockWorld::Prop& p : m->props) {
            if (p.handle.lo != ctx->args[0] || p.handle.hi != ctx->args[1]) continue;
            if (hash == N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET && ctx->arg_count == 8u) {
                const vise::Vec3 to = UnpackVec3Args(ctx->args + 2);
                if (to.x != p.pos.x || to.y != p.pos.y || to.z != p.pos.z) p.seenAtScale = p.scale;
                p.pos = to;
            }
            if (hash == N::ENTITY::SET_ENTITY_ROTATION && ctx->args[4] == 2u) p.rot = UnpackVec3Args(ctx->args + 2);
            if (hash == N::OBJECT::_SET_OBJECT_SCALE) p.scale = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[2]));
            if (hash == N::ENTITY::SET_ENTITY_COLLISION) p.solid = ctx->args[2] != 0u;
            for (int i = 0; hash == N::GRAPHICS::_SET_LIGHTS_COLOR_FOR_ENTITY && i < 3; ++i) {
                p.lamp[i] = static_cast<int32_t>(ctx->args[2 + i]);
            }
            if (hash == N::GRAPHICS::_SET_LIGHTS_INTENSITY_FOR_ENTITY) {
                p.lampPower = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[2]));
            }
        }
        return VISE_OK;
    }
    if (hash == 0x7734F6C0B9206E78ull || hash == 0xD34A375954DCB0DAull) { // APPLY_PED_DAMAGE_PACK, and the one that clears it
        ++m->damageCalls;
        const uint32_t pack = static_cast<uint32_t>(ctx->args[2]);
        if (hash == 0x7734F6C0B9206E78ull) m->damagePacks.push_back(pack);
        else std::erase(m->damagePacks, pack);
        return VISE_OK;
    }
    if (hash == 0xB818030E885E113Aull) { // PLAY_ENTITY_SCRIPTED_ANIM
        const auto* desc = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(ctx->args[2]));
        uint32_t clip = 0u;
        uint64_t flags = 0u;
        std::memcpy(&clip, desc + 0x0C, sizeof(clip));
        std::memcpy(&flags, desc + 0x38, sizeof(flags));
        const bool over = (flags & 32u) != 0u;
        if (!over) {
            std::memcpy(&m->stillDict, desc + 0x08, sizeof(m->stillDict));
            std::memcpy(&m->stillSpeed, desc + 0x14, sizeof(m->stillSpeed));
        }
        (over ? m->grip : m->still) = clip;
        if (over) std::memcpy(&m->stillFilter, desc + 0x1C, sizeof(m->stillFilter));
        ++(over ? m->gripCalls : m->stillCalls);
        return VISE_OK;
    }
    if (hash == N::ENTITY::IS_ENTITY_PLAYING_ANIM) {
        const uint32_t clip = static_cast<uint32_t>(ctx->args[3]);
        ctx->return_count = 1u;
        ctx->returns[0] = m->clipReported && clip != 0u && (clip == m->still || clip == m->grip) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::ENTITY::STOP_ENTITY_ANIM) {
        m->grip = 0u;
        return VISE_OK;
    }
    if (hash == N::ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME) {
        ctx->return_count = 1u;
        const auto named = [&](const char* name) { return static_cast<uint32_t>(ctx->args[2]) == s6::optics::PhotoJoaat32(name); };
        ctx->returns[0] = named("SKEL_R_HAND") ? 386u : named("SKEL_L_HAND") ? 161u : named("SKEL_R_UPPERARM") ? 1u :
                          named("SKEL_L_UPPERARM") ? 2u : 3u;
        return VISE_OK;
    }
    if (hash == N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE) { // arms of 0.5 m, held to the sides
        const auto bone = static_cast<int32_t>(ctx->args[2]);
        const float x = bone == 1 ? 0.2f : bone == 2 ? -0.2f : bone == 386 ? 0.7f : bone == 161 ? -0.7f : 0.0f;
        const vise::Vec3 at{ x, 0.0f, 0.5f };
        ctx->return_count = 2u;
        std::memcpy(&ctx->returns[0], &at, sizeof(at));
        return VISE_OK;
    }
    if (hash == N::ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS || hash == N::ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS) {
        ctx->return_count = 2u; // the person stands at the origin of the world
        const vise::Vec3 at = UnpackVec3Args(ctx->args + 2);
        std::memcpy(&ctx->returns[0], &at, sizeof(at));
        return VISE_OK;
    }
    if (hash == N::ENTITY::ATTACH_ENTITY_TO_ENTITY) {
        m->attached[ctx->args[0]] = { ctx->args[2], static_cast<int32_t>(ctx->args[4]), UnpackVec3Args(ctx->args + 5),
                                      UnpackVec3Args(ctx->args + 7) };
        return VISE_OK;
    }
    if (hash == N::PED::SET_IK_TARGET) {
        m->armGoesTo[static_cast<int32_t>(ctx->args[2])] = ctx->args[3];
        return VISE_OK;
    }
    if (hash == N::WEAPON::_SET_PED_WEAPON_ATTACH_POINT_VISIBILITY) {
        const auto place = static_cast<int32_t>(ctx->args[2]);
        if (ctx->args[3] != 0u) m->ownWeaponsHidden.erase(place);
        else m->ownWeaponsHidden.insert(place);
        return VISE_OK;
    }
    if (hash == N::STREAMING::IS_MODEL_A_PED) {
        ctx->return_count = 1u;
        ctx->returns[0] = ctx->args[0] == vise::game::model_hash64("a_ped_00") ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == 0xEDD6EAB0ADB4ABC9ull) { // TASK_START_SCENARIO_IN_PLACE_HASH
        ++m->scenarioCalls;
        m->scenarioCells = ctx->arg_count;
        m->scenarioNext = static_cast<uint32_t>(ctx->args[2]);
        m->scenarioLeaving = m->scenario != 0u ? m->scenarioLeavingTicks : 0;
        if (m->scenarioLeaving == 0) m->scenario = m->scenarioNext;
        return VISE_OK;
    }
    if (hash == N::TASK::IS_PED_ACTIVE_IN_SCENARIO || hash == N::TASK::IS_PED_EXITING_SCENARIO) {
        // Binary-verified ABI: 2 cells for ped handle + 1 bool cell (false).
        if (ctx->arg_count != 3u || ctx->args[2] != 0u) {
            return VISE_ERR_INTERNAL;
        }
        ctx->return_count = 1u;
        ctx->returns[0] =
            (hash == N::TASK::IS_PED_ACTIVE_IN_SCENARIO ? (m->scenario != 0u && m->scenarioActive) : m->scenarioLeaving > 0) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::PED::IS_PED_USING_SCENARIO_HASH) {
        ctx->return_count = 1u;
        ctx->returns[0] = (m->scenario == static_cast<uint32_t>(ctx->args[2])) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::TASK::CLEAR_PED_TASKS_IMMEDIATELY) {
        ++m->clearTasksCalls;
        m->scenario = 0u;
        m->still = m->grip = 0u;
        return VISE_OK;
    }
    if (hash == N::TASK::TASK_LOOK_AT_ENTITY) {
        if (ctx->arg_count != 8u || ctx->args[2] == 0u || ctx->args[3] != 0u) {
            return VISE_ERR_INVALID_ARG;
        }
        m->lastLookAtTaskCells = ctx->arg_count;
        m->lastLookAtAligned = (ctx->args[2] & 0xFu) == 0u;
        m->lastLookAtPriority = static_cast<int32_t>(ctx->args[4]);
        std::memcpy(&m->lastLookAtTaskDesc,
                    reinterpret_cast<const void*>(static_cast<uintptr_t>(ctx->args[2])),
                    sizeof(vc::LookAtDesc));
        ++m->lookAtTaskCalls;
        return VISE_OK;
    }
    if (hash == N::IK::_INVERSE_KINEMATICS_REQUEST_LOOK_AT) {
        if (ctx->arg_count != 3u || ctx->args[2] == 0u) {
            return VISE_ERR_INVALID_ARG;
        }
        m->lastLookAtIkCells = ctx->arg_count;
        m->lastLookAtIkAligned = (ctx->args[2] & 0xFu) == 0u;
        std::memcpy(&m->lastLookAtIkDesc,
                    reinterpret_cast<const void*>(static_cast<uintptr_t>(ctx->args[2])),
                    sizeof(vc::LookAtDesc));
        ++m->lookAtIkCalls;
        return VISE_OK;
    }
    if (hash == N::TASK::TASK_CLEAR_LOOK_AT) {
        if (ctx->arg_count != 2u) {
            return VISE_ERR_INVALID_ARG;
        }
        m->lastClearLookAtPed = { ctx->args[0], ctx->args[1] };
        ++m->clearLookAtCalls;
        return VISE_OK;
    }
    if (hash == N::ENTITY::SET_ENTITY_HEADING) {
        return VISE_OK; // as in the game: no effect on a ped that plays a pose
    }
    if (hash == N::PED::IS_PED_MALE || hash == N::STREAMING::HAS_ANIM_DICT_LOADED ||
        hash == N::STREAMING::HAS_MODEL_LOADED) {
        ctx->return_count = 1u;
        ctx->returns[0] = (hash == N::PED::IS_PED_MALE || m->filesLoaded) ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::STREAMING::DOES_ANIM_DICT_EXIST) {
        ctx->return_count = 1u;
        ctx->returns[0] = static_cast<uint32_t>(ctx->args[0]) != m->missingDict ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED) {
        ++m->modelsReleased;
        return VISE_OK;
    }
    if (hash == N::PED::PLAY_FACIAL_ANIM) {
        ++m->faceCalls;
        m->lastFaceClip = static_cast<uint32_t>(ctx->args[2]);
        return VISE_OK;
    }
    if (hash == N::STREAMING::REMOVE_ANIM_DICT) {
        ++m->dictsRemoved;
        return VISE_OK;
    }
    if (hash == N::PED::DELETE_PED) {
        auto* h = reinterpret_cast<vise::NativeHandle*>(static_cast<uintptr_t>(ctx->args[0]));
        m->deleted.push_back(*h);
        std::erase_if(m->spawned, [&](const vise::NativeHandle& s) { return s.lo == h->lo && s.hi == h->hi; });
        *h = {};
        return VISE_OK;
    }
    if (hash == N::ENTITY::GET_ENTITY_COORDS) {
        const vise::NativeHandle h{ ctx->args[0], ctx->args[1] };
        const bool isVeh = (h.lo == m->vehHandle.lo && h.hi == m->vehHandle.hi);
        const bool isNpc = (h.lo == m->npcHandle.lo && h.hi == m->npcHandle.hi);
        PackVec3Returns(ctx, isVeh ? m->vehPos : isNpc ? m->npcPos.value_or(m->pedPos) : m->pedPos);
        return VISE_OK;
    }
    if (hash == N::ENTITY::FREEZE_ENTITY_POSITION) {
        const vise::NativeHandle h{ ctx->args[0], ctx->args[1] };
        if (h.lo == m->npcHandle.lo && h.hi == m->npcHandle.hi) {
            m->npcFrozen = (ctx->args[2] != 0u);
        } else {
            m->frozen = (ctx->args[2] != 0u);
        }
        return VISE_OK;
    }
    if (hash == N::ENTITY::SET_ENTITY_VISIBLE) {
        const vise::NativeHandle h{ ctx->args[0], ctx->args[1] };
        if (h.lo == m->npcHandle.lo && h.hi == m->npcHandle.hi) {
            m->npcVisible = (ctx->args[2] != 0u);
        }
        for (MockWorld::Prop& p : m->props) {
            if (p.handle.lo != h.lo || p.handle.hi != h.hi) continue;
            p.visible = (ctx->args[2] != 0u);
            ++p.visibilityCalls;
        }
        return VISE_OK;
    }
    if (hash == N::PED::GET_CLOSEST_PED) {
        ++m->closestPedCalls;
        auto* outPed = reinterpret_cast<vise::NativeHandle*>(static_cast<uintptr_t>(ctx->args[5]));
        if (ctx->arg_count != 10u || outPed == nullptr) {
            ++m->closestPedBadAbiCalls;
            return VISE_ERR_INTERNAL;
        }
        ctx->return_count = 1u;
        if (m->npcExists) {
            *outPed = m->npcHandle;
            ctx->returns[0] = 1u;
        } else {
            *outPed = {};
            ctx->returns[0] = 0u;
        }
        return VISE_OK;
    }
    if (hash == N::GRAPHICS::DRAW_LIGHT_WITH_RANGE) {
        ++m->drawLightCalls;
        return VISE_OK;
    }
    if (hash == N::GRAPHICS::_SET_LIGHT_SHADOWS_ENABLED) {
        ++m->managedLightShadowCalls;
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
        ctx->returns[0] = (m->camExists && m->renderScriptCams && !m->refuseScriptCams) ? 1u : 0u;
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
    if (hash == N::ANIMSCENE::_IS_CUTSCENE_PLAYING) {
        ctx->return_count = 1u;
        ctx->returns[0] = m->cutscenePlaying ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::CAMERA::IS_SCREEN_FADED_IN) {
        ctx->return_count = 1u;
        ctx->returns[0] = m->screenFadedIn ? 1u : 0u;
        return VISE_OK;
    }
    if (hash == N::MISC::_UNLOCK_TIME_SCALE) {
        ++m->unlockTimeScaleCalls;
        return VISE_OK;
    }
    if (hash == N::MISC::SET_TIME_SCALE) {
        ++m->setTimeScaleCalls;
        const float scale = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[0]));
        if (scale == 0.0f) {
            m->zeroTimeScaleCalled = true;
        }
        m->lastTimeScale = scale;
        m->greatestWinsAtLastScale = vc::rage::time_fold::GreatestWins();
        return VISE_OK;
    }
    if (hash == N::GRAPHICS::_SET_TIMECYCLE_MODIFIER_BY_HASH) {
        ++m->setTimecycleCalls;
        m->lastTimecycleHash = static_cast<uint32_t>(ctx->args[0]);
        return VISE_OK;
    }
    if (hash == N::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH) {
        ++m->setTimecycleStrengthCalls;
        m->lastTimecycleStrength = std::bit_cast<float>(static_cast<uint32_t>(ctx->args[0]));
        return VISE_OK;
    }
    if (hash == N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER) {
        ++m->clearTimecycleCalls;
        m->lastTimecycleHash = 0u;
        return VISE_OK;
    }
    if (hash == N::MISC::SET_WEATHER_TYPE) {
        // The only script names that the game resolves (read in its weather table), plus its own seasonal type.
        static constexpr uint32_t kResolved[] = {
            0xF5A87B65u, 0x614A1F91u, 0x36A83D84u, 0x5974E8E5u, 0xD61BDE01u, 0x30FDAF5Cu, 0xBB898D2Du, 0x19D4F1D9u,
            0x995C7F44u, 0x54A69840u, 0xE72679D5u, 0xB677829Fu, 0x7C1C4A13u, 0x320D0951u, 0xCF3A0F21u,
        };
        const uint32_t type = static_cast<uint32_t>(ctx->args[0]);
        if (std::find(std::begin(kResolved), std::end(kResolved), type) != std::end(kResolved)) {
            m->shownWeather = type;
            m->weatherPersist = ctx->args[2] != 0u;
            m->weatherLock = ctx->args[5] != 0u;
        }
        return VISE_OK;
    }
    if (hash == N::MISC::CLEAR_WEATHER_TYPE_PERSIST) {
        m->weatherPersist = false;
        return VISE_OK;
    }
    if (hash == N::MISC::CLEAR_OVERRIDE_WEATHER) {
        return VISE_OK; // clears another slot: it never releases a persisted type
    }
    if (hash == N::MISC::GET_CURR_WEATHER_STATE) {
        *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[0])) = m->shownWeather;
        *reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[1])) = m->shownWeather;
        *reinterpret_cast<float*>(static_cast<uintptr_t>(ctx->args[2])) = 0.0f;
        return VISE_OK;
    }
    if (hash == N::CLOCK::SET_CLOCK_TIME) {
        ++m->setClockCalls;
        for (int i = 0; i < 3; ++i) {
            m->clock[i] = static_cast<int32_t>(ctx->args[i]);
        }
        return VISE_OK;
    }
    if (hash == N::CLOCK::GET_CLOCK_HOURS || hash == N::CLOCK::GET_CLOCK_MINUTES || hash == N::CLOCK::GET_CLOCK_SECONDS) {
        ctx->return_count = 1u;
        ctx->returns[0] = static_cast<uint64_t>(
            m->clock[hash == N::CLOCK::GET_CLOCK_HOURS ? 0 : (hash == N::CLOCK::GET_CLOCK_MINUTES ? 1 : 2)]);
        return VISE_OK;
    }
    if (hash == N::CLOCK::_GET_SUNRISE_TIME || hash == N::CLOCK::_GET_SUNSET_TIME) {
        ctx->return_count = 1u;
        ctx->returns[0] = std::bit_cast<uint32_t>(
            hash == N::CLOCK::_GET_SUNRISE_TIME ? m->sunriseHours : m->sunsetHours);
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
            *gz = m->groundZResult - (UnpackVec3Args(ctx->args).x > m->edgeX ? 10.0f : 0.0f);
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

// Frame advance under both kinds of held time: the world runs for exactly N ticks, then holds again.
void TestFrameSkip() {
    MockWorld world{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    vc::Config cfg{};
    vc::RageCamSession session;

    vc::SessionControls held{};
    held.timePaused = true;
    held.hardPause = true;
    vc::SessionControls skip = held;
    skip.pendingFrameSkips = 3;

    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(world.gamePausedTrueCalls == 1 && world.gamePausedFalseCalls == 0);
    session.Tick(&host, vc::CamInput{}, cfg, skip, 0.016f);
    CHECK(world.gamePausedFalseCalls == 1);
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(world.gamePausedTrueCalls == 1 && world.gamePausedFalseCalls == 1);
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(world.gamePausedTrueCalls == 2 && world.gamePausedFalseCalls == 1);

    CHECK(session.Activate(&host, cfg));
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(Near(world.lastTimeScale, 0.0001f));
    const int unlocks = world.unlockTimeScaleCalls;
    session.Tick(&host, vc::CamInput{}, cfg, skip, 0.016f);
    CHECK(Near(world.lastTimeScale, 1.0f) && world.unlockTimeScaleCalls == unlocks + 1);
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(Near(world.lastTimeScale, 1.0f));
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.016f);
    CHECK(Near(world.lastTimeScale, 0.0001f));
}

// The game's side of a weapon creation.
struct FakeArmory {
    static inline MockWorld* world = nullptr;
    static inline uint32_t preset = 0u; // 0 = nothing asked
    static inline int requests = 0;
    static inline bool answers = true;
    static inline int answersLeft = -1; // -1 = no limit

    static bool Request(uint32_t wanted, const vise::Vec3&) noexcept {
        if (preset != 0u) {
            return false;
        }
        preset = wanted;
        ++requests;
        return true;
    }
    static vc::rage::ped_spawn::State Poll(vise::NativeHandle& out) noexcept {
        using vc::rage::ped_spawn::State;
        if (preset == 0u || !answers || answersLeft == 0) {
            return preset == 0u ? State::Idle : State::Waiting;
        }
        answersLeft -= answersLeft > 0 ? 1 : 0;
        MockWorld::Prop weapon{};
        weapon.handle = out = { 0x900u + static_cast<uint64_t>(requests), 9u };
        weapon.model = preset;
        world->props.push_back(weapon);
        preset = 0u;
        return State::Ready;
    }
    static void Reset(MockWorld& w) {
        world = &w;
        preset = 0u;
        requests = 0;
        answers = true;
        answersLeft = -1;
    }
};

// The game's side of a ped creation.
struct FakeSpawner {
    static inline MockWorld* world = nullptr;
    static inline int requests = 0;
    static inline int ticksLeft = 0; // -1 = the game never answers
    static inline bool pending = false;
    static inline vise::Vec3 lastPos{};

    static bool Request(uint64_t, const vise::Vec3& pos, float) noexcept {
        if (pending) {
            return false;
        }
        lastPos = pos;
        pending = true;
        ++requests;
        return true;
    }
    static vc::rage::ped_spawn::State Poll(vise::NativeHandle& out) noexcept {
        using vc::rage::ped_spawn::State;
        if (!pending) {
            return State::Idle;
        }
        if (ticksLeft != 0) {
            ticksLeft -= (ticksLeft > 0) ? 1 : 0;
            return State::Waiting;
        }
        pending = false;
        out = { 0x100u + static_cast<uint64_t>(requests), 1u };
        world->spawned.push_back(out);
        return State::Ready;
    }
    static vc::StudioCast::Spawner Reset(MockWorld& w) {
        world = &w;
        requests = 0;
        ticksLeft = 0;
        pending = false;
        FakeArmory::Reset(w);
        return { &Request, &Poll, &FakeArmory::Request, &FakeArmory::Poll };
    }
};

void TestStudioCast() {
    namespace W = s6::world;
    using s6::optics::PhotoJoaat32;
    CHECK(W::FindPose("none") == 0 && W::FindFace("none") == 0 && W::FindPose("nope") == -1);
    for (int i = 0; i < W::kPoseCount; ++i) {
        CHECK(W::FindPose(W::kPoses[static_cast<size_t>(i)].id) == i); // no id twice
    }
    for (int i = 0; i < W::kFaceCount; ++i) {
        CHECK(W::FindFace(W::kFaces[static_cast<size_t>(i)].id) == i);
    }

    MockWorld world{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;

    vc::StudioCast studio;
    studio.spawner = FakeSpawner::Reset(world);
    constexpr int kMe = vc::StudioCast::kCharacter;
    vc::StudioCast::Env env{};
    env.dt = 0.1f;
    env.open = true;

    // Refusals say why, and call nothing.
    (void)studio.Step(&host, env);
    CHECK(studio.SetPose(kMe, 1) != nullptr && studio.SetFace(kMe, 1) != nullptr);
    env.character = world.pedHandle;
    env.inVehicle = true;
    (void)studio.Step(&host, env);
    CHECK(studio.SetPose(kMe, 1) != nullptr);
    env.inVehicle = false;
    (void)studio.Step(&host, env);
    CHECK(studio.SetPose(kMe, W::kPoseCount) != nullptr && studio.SetPose(0, 1) != nullptr);
    CHECK(world.scenarioCalls == 0 && world.faceCalls == 0);

    // A pose is one 8-cell call. It stays while FreeCam or Photo Mode is open, and 10 s more.
    const int crossed = W::FindPose("arms_crossed");
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    CHECK(studio.Step(&host, env) && studio.Step(&host, env) && !studio.Step(&host, env)); // asked, begun, nothing more
    CHECK(world.scenarioCalls == 1 && world.scenarioCells == 8u);
    CHECK(world.scenario == PhotoJoaat32("stand_armscrossed"));
    env.open = false;
    for (int i = 0; i < 95; ++i) (void)studio.Step(&host, env);
    CHECK(world.clearTasksCalls == 0);
    env.open = true; // Photo Mode took over from FreeCam
    (void)studio.Step(&host, env);
    env.open = false;
    for (int i = 0; i < 105; ++i) (void)studio.Step(&host, env);
    CHECK(world.clearTasksCalls == 1 && studio.Character().pose == 0);

    // The game gave the character something else to do: leave it alone.
    env.open = true;
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    (void)studio.Step(&host, env);
    world.scenario = 42u;
    CHECK(studio.SetPose(kMe, 0) == nullptr);
    (void)studio.Step(&host, env);
    CHECK(world.clearTasksCalls == 1);

    // An expression waits for its file, plays, and plays again before it ends. Held time stops its clock.
    world.filesLoaded = false;
    const int smile = W::FindFace("smile");
    CHECK(studio.SetFace(kMe, smile) == nullptr);
    CHECK(!studio.Step(&host, env) && world.faceCalls == 0);
    world.filesLoaded = true;
    CHECK(studio.Step(&host, env) && world.faceCalls == 1);
    CHECK(world.lastFaceClip == PhotoJoaat32("ja_smile_02_loop"));
    env.running = false;
    for (int i = 0; i < 100; ++i) (void)studio.Step(&host, env);
    CHECK(world.faceCalls == 1);
    env.running = true;
    for (int i = 0; i < 50; ++i) (void)studio.Step(&host, env);
    CHECK(world.faceCalls == 2);
    CHECK(studio.SetFace(kMe, 0) == nullptr);
    for (int i = 0; i < 100; ++i) (void)studio.Step(&host, env);
    CHECK(world.faceCalls == 3 && world.lastFaceClip == PhotoJoaat32("gm_zero_base_01"));
    world.filesLoaded = false;
    CHECK(studio.SetFace(kMe, smile) == nullptr);
    for (int i = 0; i < 60; ++i) (void)studio.Step(&host, env);
    CHECK(studio.TakeNotice() != nullptr && studio.TakeNotice() == nullptr && studio.Character().face == 0);
    world.filesLoaded = true;

    // Marks on the face: each goes on once, also while time is held, and only what we put there is cleaned.
    uint32_t marks = 0u;
    CHECK(W::FindMarks({ "black_eye", "mud" }, marks) && W::MarkIds(marks) == (std::vector<std::string>{ "black_eye", "mud" }));
    uint32_t some = 0u;
    CHECK(!W::FindMarks({ "mud", "nope" }, some) && W::MarkIds(some) == std::vector<std::string>{ "mud" });
    const uint32_t mud = some;
    CHECK(studio.SetMarks(kMe, W::kAllMarks + 1u) != nullptr && studio.SetMarks(0, mud) != nullptr);
    env.running = false;
    CHECK(studio.SetMarks(kMe, marks) == nullptr);
    (void)studio.Step(&host, env);
    (void)studio.Step(&host, env);
    CHECK(world.damageCalls == 2 && world.damagePacks == (std::vector<uint32_t>{ 0xB297C3A6u, 0x3FA888ECu }));
    CHECK(studio.SetMarks(kMe, mud) == nullptr);
    (void)studio.Step(&host, env);
    CHECK(world.damageCalls == 3 && world.damagePacks == std::vector<uint32_t>{ 0x3FA888ECu });
    env.running = true;
    env.open = false;
    for (int i = 0; i < 105; ++i) (void)studio.Step(&host, env);
    CHECK(world.damagePacks.empty() && studio.Character().marks == 0u); // closed for 10 s
    env.open = true;
    CHECK(studio.SetMarks(kMe, mud) == nullptr);
    (void)studio.Step(&host, env);
    env.character.lo += 1u; // the player switched to the other character
    (void)studio.Step(&host, env);
    CHECK(world.damagePacks.empty() && studio.Character().marks == 0u);
    env.character = world.pedHandle;
    (void)studio.Step(&host, env);

    // Peds: at most 8, one creation at a time, and nothing but ours is ever deleted.
    world.npcExists = true;
    vc::StudioCast::Actor ped{};
    ped.model = 0x1234u;
    ped.pos = { 1.0f, 2.0f, world.groundZResult + 1.0f };
    for (int i = 0; i < vc::kMaxCast; ++i) {
        CHECK(studio.Add(ped) == nullptr);
    }
    CHECK(studio.Add(ped) != nullptr);
    (void)studio.Step(&host, env);
    CHECK(FakeSpawner::requests == 1);
    for (int i = 0; i < 40; ++i) (void)studio.Step(&host, env);
    CHECK(world.spawned.size() == 8u && studio.Cast().size() == 8u);
    CHECK(studio.SetPose(3, crossed) == nullptr);
    (void)studio.Step(&host, env);
    CHECK(studio.Cast()[3].pose == crossed && world.scenario == PhotoJoaat32("stand_armscrossed"));
    const vise::NativeHandle third = studio.Cast()[2].ped;
    CHECK(studio.Remove(2) == nullptr && studio.Remove(kMe) != nullptr);
    (void)studio.Step(&host, env);
    CHECK(world.deleted.size() == 1u && world.deleted[0].lo == third.lo && studio.Cast().size() == 7u);
    env.cutscene = true;
    (void)studio.Step(&host, env);
    CHECK(world.deleted.size() == 8u && world.spawned.empty() && studio.Cast().empty() && world.dictsRemoved > 0);
    CHECK(studio.Add(ped) != nullptr);
    env.cutscene = false;
    (void)studio.Step(&host, env);

    // The game never answers: say so, and delete the ped if it comes later.
    FakeSpawner::ticksLeft = -1;
    CHECK(studio.Add(ped) == nullptr);
    for (int i = 0; i < 110; ++i) (void)studio.Step(&host, env);
    CHECK(studio.TakeNotice() != nullptr && studio.Cast().empty());
    FakeSpawner::ticksLeft = 0;
    (void)studio.Step(&host, env);
    CHECK(world.deleted.size() == 9u && world.spawned.empty());

    // The game puts a posed character back in place: each turn or move clears and starts the pose again on the next running tick.
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    (void)studio.Step(&host, env);
    int poses = world.scenarioCalls;
    const vise::Vec3 before = world.pedPos;
    CHECK(studio.TurnTo(kMe, 1.0f) == nullptr);
    (void)studio.Step(&host, env);
    CHECK(Near(world.teleportedHeadingRad, 1.0f) && Near(world.pedPos.x, before.x) && Near(world.pedPos.z, before.z));
    CHECK(world.scenarioCalls == poses); // tick 1 cleared old pose
    (void)studio.Step(&host, env);
    CHECK(world.scenarioCalls == poses + 1); // tick 2 started it again
    CHECK(studio.Move(kMe, { 0.25f, 0.0f, 0.0f }, 0.0f) == nullptr && studio.Move(kMe, { 0.0f, -0.5f, 0.0f }, 0.5f) == nullptr);
    (void)studio.Step(&host, env);
    (void)studio.Step(&host, env);
    CHECK(world.scenarioCalls == poses + 2 && Near(world.pedPos.x, before.x + 0.25f) && Near(world.pedPos.y, before.y - 0.5f));
    world.edgeX = world.pedPos.x + 0.1f; // the end of a pier: turn, but do not fall
    CHECK(studio.Move(kMe, { 0.25f, 0.0f, 0.0f }, 0.5f) == nullptr);
    (void)studio.Step(&host, env);
    (void)studio.Step(&host, env);
    CHECK(Near(world.pedPos.x, before.x + 0.25f) && Near(world.pedPos.z, before.z) && studio.TakeNotice() != nullptr);
    poses = world.scenarioCalls - 2;
    studio.RepeatPose(); // the session teleported the character
    (void)studio.Step(&host, env);
    (void)studio.Step(&host, env);
    CHECK(world.scenarioCalls == poses + 3);

    // A scene asks for model, place, pose and expression at once. The new cast fits although the old one still leaves.
    ped.pose = crossed;
    ped.face = smile;
    ped.marks = mud;
    ped.pos.z = world.groundZResult + 0.4f;
    for (int round = 0; round < 2; ++round) {
        studio.Clear();
        CHECK(studio.Cast().empty());
        for (int i = 0; i < vc::kMaxCast; ++i) CHECK(studio.Add(ped) == nullptr);
        CHECK(studio.SetPose(0, crossed) == nullptr); // the first of the new cast, not of the old one
        CHECK(Near(studio.Cast()[0].pos.z, ped.pos.z));
        poses = world.scenarioCalls;
        for (int i = 0; i < 40; ++i) (void)studio.Step(&host, env);
        CHECK(studio.Cast().size() == 8u && world.spawned.size() == 8u && world.scenarioCalls == poses + 8);
        CHECK(studio.Cast()[7].pose == crossed && studio.Cast()[7].face == smile && studio.Cast()[7].marks == mud);
        CHECK(world.damagePacks.size() == 8u * static_cast<size_t>(round + 1)); // a deleted ped takes its marks along
    }
    CHECK(Near(FakeSpawner::lastPos.z, world.groundZResult)); // the feet on the ground, not where the camera was
    studio.Clear();
    (void)studio.Step(&host, env);
    CHECK(world.spawned.empty() && studio.SetPose(kMe, 0) == nullptr);

    // Past the edge a scene leaves the ped out. In front of the camera it goes down to the ground.
    ped.pos.x = world.edgeX + 1.0f;
    CHECK(studio.Add(ped) == nullptr);
    for (int i = 0; i < 5; ++i) (void)studio.Step(&host, env);
    CHECK(studio.Cast().empty() && world.spawned.empty() && studio.TakeNotice() != nullptr);
    CHECK(studio.Add(ped, true) == nullptr);
    for (int i = 0; i < 5; ++i) (void)studio.Step(&host, env);
    CHECK(studio.Cast().size() == 1u && Near(FakeSpawner::lastPos.z, world.groundZResult - 10.0f));
    studio.Clear();
    (void)studio.Step(&host, env);
    world.edgeX = 1e9f;

    // A ped that leaves early gives its model back: at once while the file loads, after the creation once it started.
    ped.pos.x = 1.0f;
    world.filesLoaded = false;
    int released = world.modelsReleased;
    CHECK(studio.Add(ped) == nullptr);
    (void)studio.Step(&host, env);
    studio.Clear();
    (void)studio.Step(&host, env);
    CHECK(world.modelsReleased == released + 1);
    world.filesLoaded = true;
    FakeSpawner::ticksLeft = -1;
    released = world.modelsReleased;
    CHECK(studio.Add(ped) == nullptr);
    for (int i = 0; i < 3; ++i) (void)studio.Step(&host, env);
    studio.Clear();
    (void)studio.Step(&host, env);
    CHECK(FakeSpawner::pending && world.modelsReleased == released);
    FakeSpawner::ticksLeft = 0;
    (void)studio.Step(&host, env);
    CHECK(!FakeSpawner::pending && world.modelsReleased == released + 1 && world.spawned.empty());
    (void)studio.Step(&host, env);

    // CopyToEveryone sends the source's pose and expression to the others without restarting the source itself.
    CHECK(studio.SetPose(kMe, crossed) == nullptr && studio.SetFace(kMe, smile) == nullptr);
    ped.pose = 0;
    ped.face = 0;
    CHECK(studio.Add(ped) == nullptr);
    for (int i = 0; i < 10; ++i) (void)studio.Step(&host, env);
    CHECK(studio.Cast().size() == 1u && studio.Cast()[0].pose == 0 && studio.Cast()[0].face == 0);
    poses = world.scenarioCalls;
    CHECK(studio.CopyToEveryone(kMe) == nullptr);
    (void)studio.Step(&host, env);
    CHECK(studio.Cast()[0].pose == crossed && studio.Cast()[0].face == smile && world.scenarioCalls == poses + 1);
    studio.Clear();
    CHECK(studio.SetPose(kMe, 0) == nullptr);
    (void)studio.Step(&host, env);

    // Another character: our pose must not stay on the first one.
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    (void)studio.Step(&host, env);
    const int clears = world.clearTasksCalls;
    env.character = { 7u, 7u };
    (void)studio.Step(&host, env);
    CHECK(world.clearTasksCalls == clears + 1 && studio.Character().pose == 0);
}

// The game's side of the creation of a wall.
struct FakeWalls {
    static inline MockWorld* world = nullptr;
    static inline bool pending = false;
    static inline bool answers = true;
    static inline int requests = 0;
    static inline vise::Vec3 at{};
    static inline uint64_t model = 0u;
    // The material of the LED model: every object shares it. The game drops it with the last object.
    static inline vc::rage::material::Look material{};
    static inline int writes = 0;
    static inline bool drawn = true;

    static bool Read(const vise::NativeHandle&, vc::rage::material::Look& out) noexcept {
        if (drawn) out = material;
        return drawn;
    }
    static bool Write(const vise::NativeHandle&, const vc::rage::material::Look& look) noexcept {
        ++writes;
        material = look;
        return true;
    }

    static bool Request(uint64_t wanted, const vise::Vec3& pos) noexcept {
        if (pending || wanted == 0u) return false;
        pending = true;
        model = wanted;
        ++requests;
        at = pos;
        return true;
    }
    static vc::rage::ped_spawn::State Poll() noexcept {
        using vc::rage::ped_spawn::State;
        if (!pending) return State::Idle;
        if (!answers) return State::Waiting;
        pending = false;
        world->props.push_back({ { 0x5000u + static_cast<uint64_t>(requests), 2u }, at });
        world->props.back().owner = world->script;
        world->props.back().model = model;
        return State::Ready;
    }
};

void TestRealBoxWalls() {
    MockWorld world{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    FakeWalls::world = &world;
    world.props.push_back({ { 9u, 9u }, { 500.0f, 0.0f, 0.0f } }); // an object of the game

    s6::stage::Stage stage{};
    const auto add = [&] {
        s6::stage::Request r{};
        r.value = s6::stage::PresetFromId("real_box");
        return s6::stage::Apply(stage, r, {}, {});
    };
    CHECK(add());
    vc::RealBox box;
    box.spawner = { &FakeWalls::Request, &FakeWalls::Poll };
    vc::RealBox::Env env{};
    env.dt = 0.1f;
    env.park = { 0.0f, 40.0f, 70.0f };
    const auto run = [&](int ticks) {
        bool changed = false;
        for (int i = 0; i < ticks; ++i) changed = box.Step(&host, env, s6::stage::GamePanels(stage));
        return changed;
    };

    // Nothing before FreeCam or Photo Mode opens. Then six walls at their places, that let the character walk out.
    (void)run(5);
    CHECK(FakeWalls::requests == 0);
    env.open = true;
    CHECK(!run(20) && box.Standing() == 6 && world.props.size() == 7u);
    const auto inPlace = [&] {
        const auto wanted = s6::stage::GamePanels(stage);
        bool same = world.props.size() == wanted.size() + 1u;
        for (size_t i = 0; same && i < wanted.size(); ++i) {
            const MockWorld::Prop& p = world.props[i + 1u];
            same = Near(p.pos.x, wanted[i].pos[0]) && Near(p.pos.y, wanted[i].pos[1]) && Near(p.pos.z, wanted[i].pos[2]) &&
                   Near(p.rot.x, wanted[i].pitchRad) && Near(p.rot.y, wanted[i].rollRad) && Near(p.rot.z, wanted[i].yawRad) && Near(p.scale, wanted[i].scale) &&
                   Near(p.seenAtScale, p.scale) && p.model == wanted[i].model && p.solid == wanted[i].solid;
        }
        return same;
    };
    CHECK(inPlace());

    // The camera goes behind a face: that wall disappears, once. Nothing moved, so the world stays held.
    auto behind = s6::stage::GamePanels(stage);
    behind[1].hidden = true;
    const auto calls = [&] {
        int n = 0;
        for (const MockWorld::Prop& p : world.props) n += p.visibilityCalls;
        return n;
    };
    CHECK(calls() == 0 && !box.Step(&host, env, behind) && !box.Step(&host, env, behind));
    CHECK(calls() == 1 && !world.props[2].visible);
    CHECK(!run(1) && calls() == 2 && world.props[2].visible);

    // The sliders move the same walls.
    stage.elements[0].size[0] = 9.0f;
    stage.elements[0].headingDeg = 40.0f;
    CHECK(run(1) && inPlace() && !run(1) && FakeWalls::requests == 6);
    stage.elements[0].size[2] = 13.0f; // the four sides get a new scale and stay where they are
    CHECK(run(1) && inPlace());

    // The game removes a wall: it comes back.
    world.props.erase(world.props.begin() + 3);
    (void)run(5);
    CHECK(box.Standing() == 6 && inPlace() && FakeWalls::requests == 7);

    // FreeCam closes before Photo Mode opens: the walls stay 10 s. Then only ours go.
    env.open = false;
    (void)run(95);
    CHECK(box.Standing() == 6);
    world.script = 1; // seen in game: the walls stayed when another script of the game ran our tick
    (void)run(10);
    CHECK(box.Standing() == 0 && world.props.size() == 1u && world.props[0].handle.lo == 9u);

    // Hidden during a creation: the wall that comes late is deleted.
    env.open = true;
    (void)run(1);
    CHECK(FakeWalls::pending);
    stage.visible = false;
    (void)run(3);
    CHECK(!FakeWalls::pending && box.Standing() == 0 && world.props.size() == 1u);
    CHECK(box.TakeNotice() == nullptr);

    // The game never answers: say so once and stop asking the world to run.
    stage.visible = true;
    FakeWalls::answers = false;
    CHECK(run(50));
    CHECK(!run(60) && box.TakeNotice() != nullptr);
    CHECK(!run(50) && box.TakeNotice() == nullptr);
    FakeWalls::answers = true;
    stage.visible = false;
    (void)run(2);
    CHECK(world.props.size() == 1u);
    stage.visible = true;
    (void)run(20);
    CHECK(box.Standing() == 6);

    // Concrete becomes obsidian: no wall of the old model stays.
    stage.elements[0].preset = static_cast<std::uint8_t>(s6::stage::PresetFromId("obsidian_box"));
    (void)run(30);
    CHECK(box.Standing() == 6 && inPlace());

    // An LED wall next to it. Its colour is written once for all its panels, and moves nothing.
    FakeWalls::material.fill({ { 1.0f, 1.0f, 1.0f }, 1.0f });
    FakeWalls::material[1].power = 628.0f;
    FakeWalls::material[0].gloss = 0.2f;
    FakeWalls::material[0].facing = 1.5f;
    FakeWalls::material[0].marks = 0.3f;
    const vc::rage::material::Look before = FakeWalls::material;
    box.painter = { &FakeWalls::Read, &FakeWalls::Write };
    const auto addLed = [&] {
        s6::stage::Request r{};
        r.value = s6::stage::PresetFromId("led_wall");
        return s6::stage::Apply(stage, r, {}, {});
    };
    CHECK(addLed());
    FakeWalls::writes = 0;
    (void)run(200);
    const size_t panels = s6::stage::GamePanels(stage).size();
    CHECK(panels > 7u && static_cast<size_t>(box.Standing()) == panels && inPlace() && FakeWalls::writes == 1);
    s6::stage::Element& led = stage.elements[1];
    CHECK(Near(FakeWalls::material[0].power, s6::stage::PanelPower(led.brightness)));
    led.hue = 120.0f;
    led.saturation = 1.0f;
    CHECK(!run(1) && FakeWalls::writes == 2 && Near(FakeWalls::material[0].rgb[1], 1.0f) && Near(FakeWalls::material[0].rgb[0], 0.0f));

    // Two colours for one model: the first one stays, nothing blinks.
    CHECK(addLed());
    stage.elements[2].hue = 0.0f;
    (void)run(200);
    CHECK(FakeWalls::writes == 2 && Near(FakeWalls::material[0].rgb[1], 1.0f));

    // Only the plain sheet of light becomes matt, and as bright from every side.
    CHECK(Near(FakeWalls::material[0].gloss, 0.2f) && Near(FakeWalls::material[0].facing, 1.5f) &&
          Near(FakeWalls::material[0].marks, 0.3f));
    s6::stage::Request sheet{};
    sheet.value = s6::stage::PresetFromId("light_wall");
    CHECK(s6::stage::Apply(stage, sheet, {}, {}));
    (void)run(50);
    CHECK(FakeWalls::writes == 3 && Near(FakeWalls::material[0].gloss, -1.0f) && Near(FakeWalls::material[0].facing, 0.0f) &&
          Near(FakeWalls::material[0].marks, -1.0f));
    CHECK(s6::stage::Apply(stage, { s6::stage::Op::Remove, 3 }, {}, {}));
    (void)run(5);
    CHECK(Near(FakeWalls::material[0].gloss, 0.2f) && Near(FakeWalls::material[0].facing, 1.5f) &&
          Near(FakeWalls::material[0].marks, 0.3f));
    FakeWalls::writes = 2;

    // A ring is another model: it gets a colour of its own, once.
    s6::stage::Request ring{};
    ring.value = s6::stage::PresetFromId("led_ring");
    CHECK(s6::stage::Apply(stage, ring, {}, {}));
    (void)run(50);
    CHECK(FakeWalls::writes == 3 && Near(FakeWalls::material[0].rgb[1], 1.0f) && Near(FakeWalls::material[0].rgb[0], 1.0f));
    CHECK(s6::stage::Apply(stage, { s6::stage::Op::Remove, 3 }, {}, {}));
    (void)run(5);

    // Two frames of tubes: each has its own colour, in whole numbers, and no material is touched.
    s6::stage::Request tubes{};
    tubes.value = s6::stage::PresetFromId("light_tubes");
    CHECK(s6::stage::Apply(stage, tubes, {}, {}) && s6::stage::Apply(stage, tubes, {}, {}));
    const size_t lit = static_cast<size_t>(stage.count) - 1u;
    const int painted = FakeWalls::writes;
    stage.elements[lit].hue = 30.0f; // orange = 255, 128, 0
    stage.elements[lit].saturation = 1.0f;
    stage.elements[lit].intensity = 5000.0f;
    stage.elements[lit - 1u].lightOn = false;
    (void)run(50);
    const MockWorld::Prop& orange = world.props.back();
    const MockWorld::Prop& off = world.props[world.props.size() - 2u];
    CHECK(orange.lamp[0] == 255 && std::abs(orange.lamp[1] - 128) <= 3 && orange.lamp[2] == 0 && Near(orange.lampPower, 5.0f));
    CHECK(off.lamp[0] == 255 && off.lamp[2] == 255 && off.lampPower == 0.0f && FakeWalls::writes == painted && inPlace());
    CHECK(s6::stage::Apply(stage, { s6::stage::Op::Remove, static_cast<int>(lit) }, {}, {}));
    CHECK(s6::stage::Apply(stage, { s6::stage::Op::Remove, static_cast<int>(lit) - 1 }, {}, {}));
    (void)run(5);

    // The black box goes: the LEDs stay where they are. Then they go too, and the game gets its material back.
    CHECK(s6::stage::Apply(stage, { s6::stage::Op::Remove, 0 }, {}, {}));
    const int requests = FakeWalls::requests;
    (void)run(5);
    CHECK(inPlace() && FakeWalls::requests == requests);
    stage.visible = false;
    (void)run(2);
    CHECK(box.Standing() == 0 && FakeWalls::material == before);

    // No colour to be had: one message, and the wall stands.
    vc::RealBox other;
    other.spawner = box.spawner;
    other.painter = box.painter;
    FakeWalls::drawn = false;
    stage.visible = true;
    int notices = 0;
    for (int i = 0; i < 300; ++i) {
        (void)other.Step(&host, env, s6::stage::GamePanels(stage));
        notices += other.TakeNotice() != nullptr ? 1 : 0;
    }
    CHECK(notices == 1 && static_cast<size_t>(other.Standing()) == s6::stage::GamePanels(stage).size());
    FakeWalls::drawn = true;
}

// The memory of an object as build 1.0.2.1 lays it out, in a fake image of the game.
struct FakeMaterial {
    uint8_t* base = static_cast<uint8_t*>(VirtualAlloc(nullptr, vc::rage::kExpectedImageSize, MEM_RESERVE, PAGE_READWRITE));
    // object, drawData, drawable, group, shader list, shader, effect, layout, entries, facts, buffers, numbers
    uintptr_t vtable[2]{}, shaders[1]{}, buffers[2]{};
    uint8_t object[0x100]{}, drawData[0x40]{}, drawable[0x40]{}, group[0x40]{}, shader[0x40]{}, effect[0xD20]{},
        layout[0x80]{}, entries[0x50]{}, facts[0x100]{}, numbers[0x50]{}, model[0x60]{}, pool[0x10]{}, records[3 * 0x50]{};

    template <typename T>
    static void Put(uint8_t* at, T value) { std::memcpy(at, &value, sizeof(value)); }
    static uintptr_t Addr(const void* p) { return reinterpret_cast<uintptr_t>(p); }
    static uintptr_t Find(const vise::NativeHandle* h) { return h->lo == 7u ? Addr(self->object) : 0u; }
    static bool IsKind(uintptr_t, uint32_t) { return true; }
    static void SetVar(uintptr_t to, uint8_t handle, const void* from, size_t bytes) {
        CHECK(to == Addr(self->shader) && handle >= 1u);
        std::memcpy(self->numbers + 16 * (handle - 1), from, bytes);
    }
    static inline FakeMaterial* self = nullptr;

    static void Jump(uint8_t* at, uintptr_t target) { // jmp [rip+n], which leaves the bytes that follow alone
        const uint8_t code[] = { 0xFFu, 0x25u, 0x7Au, 0u, 0u, 0u };
        std::memcpy(at, code, sizeof(code));
        Put(at + 0x80, target);
    }
    FakeMaterial() {
        namespace mt = vc::rage::material;
        self = this;
        for (const uint32_t rva : { mt::kFindEntityRva, mt::kSetVarRva, 0x004372D0u, mt::kBoundsPoolRva }) {
            (void)VirtualAlloc(base + rva, 0x100u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        }
        // As in the game: calls 0x4372D0, then asks the object for its kind, and gives it back.
        const uint8_t rest[] = { 0x89u, 0xC6u, 0x48u, 0x8Bu, 0x00u, 0xBAu, 0x14u, 0x96u, 0x38u, 0xB1u, 0x48u, 0x89u, 0xF1u, 0xFFu,
                                 0x50u, 0x08u, 0x84u, 0xC0u, 0x74u, 0x09u, 0x48u, 0x89u, 0xF0u, 0x48u, 0x83u, 0xC4u, 0x20u, 0x5Eu,
                                 0xC3u, 0x31u, 0xC0u, 0x48u, 0x83u, 0xC4u, 0x20u, 0x5Eu, 0xC3u };
        std::memcpy(base + mt::kFindEntityRva, mt::kFindEntityBytes.data(), mt::kFindEntityBytes.size());
        std::memcpy(base + mt::kFindEntityRva + mt::kFindEntityBytes.size(), rest, sizeof(rest));
        Jump(base + 0x004372D0u, reinterpret_cast<uintptr_t>(&Find));
        Jump(base + mt::kSetVarRva, reinterpret_cast<uintptr_t>(&SetVar));
        std::memcpy(base + mt::kSetVarRva + mt::kSetVarBody, mt::kSetVarBytes.data(), mt::kSetVarBytes.size());

        vtable[1] = reinterpret_cast<uintptr_t>(&IsKind);
        shaders[0] = Addr(shader);
        buffers[1] = Addr(numbers);
        Put(object, Addr(vtable));
        Put(object + 0x28, Addr(drawData));
        Put(drawData + 0x08, Addr(drawable));
        Put(drawable + 0x10, Addr(group));
        Put(group, Addr(base) + mt::kShaderGroupVtableRva);
        Put(group + 0x10, Addr(shaders));
        Put(group + 0x18, uint16_t{ 1 });
        Put(shader, Addr(effect));
        Put(shader + 0x08, Addr(buffers));
        Put(effect, Addr(layout));
        Put(effect + 0xC88, Addr(facts));
        layout[4] = 5u;
        Put(layout + 0x50, Addr(entries));
        // The colour, the power, a texture that must be left alone, the gloss, the marks. Two textures come first in the facts.
        Put(facts, uint16_t{ 2 });
        const uint32_t names[] = { mt::kColour, mt::kPower, mt::kPower, mt::kGloss, mt::kMarks };
        const uint8_t types[] = { 11u, 9u, 9u, 9u, 9u };
        for (int i = 0; i < 5; ++i) {
            uint8_t* e = entries + i * 16;
            Put(e + 4, names[i]);
            Put(e + 8, uint16_t{ 1 });
            Put(e + 10, static_cast<uint16_t>(i));
            e[12] = i == 2 ? 0u : 3u;
            uint8_t* f = facts + (2 + i) * 24;
            f[8] = types[i];
            Put(f + 12, static_cast<uint16_t>(16 * i));
        }
        const float was[17] = { 0.25f, 0.5f, 0.75f, 0.0f, 628.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.4f,
                                0.0f,  0.0f, 0.0f,  0.6f };
        std::memcpy(numbers, was, sizeof(was));

        // The model: middle and radius, then the two corners, each with a distance. The second record is the object's.
        Put(object + 0x20, Addr(model));
        const float box[] = { 0.5f, 0.0f, 1.0f, 3.0f, -1.0f, -2.0f, 0.0f, 100.0f, 2.0f, 2.0f, 2.0f, 5.0f };
        std::memcpy(model + 0x20, box, sizeof(box));
        Put(base + mt::kBoundsPoolRva, Addr(pool));
        Put(pool, Addr(records));
        Put(pool + 0x08, mt::kBoundsStride);
        Put(pool + 0x0C, uint32_t{ 3 });
        for (int i = 0; i < 3; ++i) {
            uint8_t* r = records + i * 0x50;
            Put(r, Addr(base) + mt::kBoundsVtableRva);
            Put(r + 0x08, i == 1 ? Addr(object) : Addr(drawable));
            for (int n = 0; n < 12; ++n) Put(r + 0x20 + n * 4, 7.0f);
        }
    }
    float Bound(int record, int i) const {
        float v = 0.0f;
        std::memcpy(&v, records + record * 0x50 + 0x20 + i * 4, sizeof(v));
        return v;
    }
    ~FakeMaterial() {
        (void)vc::rage::material::Install(0u);
        VirtualFree(base, 0, MEM_RELEASE);
    }
    FakeMaterial(const FakeMaterial&) = delete;
    FakeMaterial& operator=(const FakeMaterial&) = delete;
    float Number(int i) const {
        float v = 0.0f;
        std::memcpy(&v, numbers + i * 4, sizeof(v));
        return v;
    }
};

void TestShadowLight() {
    namespace sl = vc::rage::shadow_light;
    auto* base = static_cast<uint8_t*>(VirtualAlloc(nullptr, vc::rage::kExpectedImageSize, MEM_RESERVE, PAGE_READWRITE));
    const auto install = [base] { return sl::Install(reinterpret_cast<uint64_t>(base)); };
    CHECK(base != nullptr && !sl::Install(0u) && !install()); // no memory there: refused, no crash
    const std::pair<uint32_t, sl::Bytes> functions[] = { { sl::kMakeRva, sl::kMakeBytes }, { sl::kAimRva, sl::kAimBytes },
                                                         { sl::kConeRva, sl::kConeBytes }, { sl::kKeyRva, sl::kKeyBytes },
                                                         { sl::kSubmitRva, sl::kSubmitBytes } };
    for (const auto& [rva, bytes] : functions) {
        (void)VirtualAlloc(base + rva, bytes.size(), MEM_COMMIT, PAGE_READWRITE);
        std::memcpy(base + rva, bytes.data(), bytes.size());
    }
    CHECK(install());
    for (const auto& function : functions) { // one other byte in one function = another build
        base[function.first + 15] ^= 1u;
        CHECK(!install() && !sl::Draw({}));
        base[function.first + 15] ^= 1u;
    }
    (void)sl::Install(0u);
    VirtualFree(base, 0, MEM_RELEASE);

    // A direction square to the beam, one metre long, also when the beam goes straight down.
    const float beams[][3] = { { 0.6f, 0.8f, 0.0f }, { 0.0f, 0.0f, -1.0f }, { 0.48f, -0.64f, -0.6f } };
    for (const auto& dir : beams) {
        float t[3]{};
        sl::Tangent(dir, t);
        CHECK(Near(t[0] * dir[0] + t[1] * dir[1] + t[2] * dir[2], 0.0f) && Near(t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1.0f));
    }
    float inner = 0.0f, outer = 0.0f;
    sl::Cone(18.0f, 35.0f, inner, outer);
    CHECK(inner == 18.0f && outer == 35.0f);
    sl::Cone(50.0f, 20.0f, inner, outer);
    CHECK(inner == 19.0f && outer == 20.0f);
    sl::Cone(0.0f, 180.0f, inner, outer);
    CHECK(inner == 1.0f && outer == 89.0f);
}

void TestMaterial() {
    namespace mt = vc::rage::material;
    FakeMaterial game;
    const vise::NativeHandle object{ 7u, 1u };
    mt::Look look{};
    CHECK(!mt::Read(object, look)); // not installed
    CHECK(mt::Install(reinterpret_cast<uint64_t>(game.base)));
    CHECK(mt::Read(object, look) && Near(look[0].rgb[2], 0.75f) && Near(look[0].power, 628.0f));
    mt::Look red{};
    red.fill({ { 1.0f, 0.0f, 0.1f }, 90.0f, -1.0f, 0.0f, -2.0f });
    CHECK(mt::Write(object, red) && Near(game.Number(0), 1.0f) && Near(game.Number(2), 0.1f) && Near(game.Number(4), 90.0f));
    CHECK(Near(look[0].gloss, 0.4f) && Near(game.Number(12), -1.0f) && Near(look[0].marks, 0.6f) && Near(game.Number(16), -2.0f));
    CHECK(mt::Write(object, look) && Near(game.Number(0), 0.25f) && Near(game.Number(4), 628.0f) && Near(game.Number(12), 0.4f));
    CHECK(!mt::Read({ 8u, 1u }, look)); // gone

    // The box of this object gets the scale, from the model each time. The distances and the other objects stay.
    CHECK(mt::ScaleBounds(object, 10.0f) && mt::ScaleBounds(object, 4.0f) && !mt::ScaleBounds({ 8u, 1u }, 4.0f));
    const float want[] = { -4.0f, -8.0f, 0.0f, 7.0f, 8.0f, 8.0f, 8.0f, 7.0f, 2.0f, 0.0f, 4.0f, 12.0f };
    for (int i = 0; i < 12; ++i) {
        CHECK(Near(game.Bound(1, i), want[i]) && Near(game.Bound(0, i), 7.0f) && Near(game.Bound(2, i), 7.0f));
    }
    FakeMaterial::Put(game.pool + 0x08, uint32_t{ 0x60 }); // another layout
    CHECK(!mt::ScaleBounds(object, 2.0f) && Near(game.Bound(1, 0), -4.0f));

    // Another kind of drawing, then a broken pointer: refused, no crash, and nothing more in this session.
    FakeMaterial::Put(game.group, uint64_t{ 5 });
    CHECK(!mt::Write(object, red) && Near(game.Number(4), 628.0f));
    FakeMaterial::Put(game.group, FakeMaterial::Addr(game.base) + mt::kShaderGroupVtableRva);
    CHECK(mt::Read(object, look));
    FakeMaterial::Put(game.object + 0x28, uint64_t{ 0x10 });
    CHECK(!mt::Read(object, look));
    FakeMaterial::Put(game.object + 0x28, FakeMaterial::Addr(game.drawData));
    CHECK(!mt::Read(object, look));

    // Another build of the game
    game.base[mt::kSetVarRva + 9u] ^= 1u;
    CHECK(!mt::Install(reinterpret_cast<uint64_t>(game.base)) && !mt::Read(object, look) && !mt::ScaleBounds(object, 1.0f));
}

void TestPoseInHeldTime() {
    MockWorld world{};
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    vc::Config cfg{};
    vc::RageCamSession session;
    CHECK(session.Activate(&host, cfg));
    vc::SessionControls held{};
    held.timePaused = true;
    held.hardPause = true;
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(world.gamePausedTrueCalls == 0 && Near(world.lastTimeScale, 0.0001f)); // else the picture does not follow the camera

    // The world runs for about two seconds so that the pose shows, then time is held again.
    CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 1) == nullptr);
    for (int i = 0; i < 15; ++i) session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(world.scenarioCalls == 1 && Near(world.lastTimeScale, 1.0f));
    for (int i = 0; i < 10; ++i) session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(Near(world.lastTimeScale, 0.0001f) && session.Snapshot().character.pose == 1);

    // From one pose to the next (or repeating the same pose), tasks are cleared on a running tick and the new pose starts
    // on the next running tick: no 7-11 s wait for a dance exit, and the world settles in ~2.5 s. A pose that never
    // becomes active still hits the 12 s safety cap and freezes time again.
    const auto run = [&](int ticks) {
        for (int i = 0; i < ticks; ++i) {
            if (world.scenarioLeaving > 0 && Near(world.lastTimeScale, 1.0f) && --world.scenarioLeaving == 0) {
                world.scenario = world.scenarioNext;
            }
            session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
        }
    };
    world.scenarioLeavingTicks = 69; // would stall 7 s if StartPose ran without clearing first
    for (const int calls : { 2, 3 }) {
        const int clearsBefore = world.clearTasksCalls;
        CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 2) == nullptr);
        run(15);
        CHECK(world.clearTasksCalls == clearsBefore + 1 && world.scenarioCalls == calls && world.scenarioLeaving == 0 &&
              Near(world.lastTimeScale, 1.0f));
        run(15);
        CHECK(Near(world.lastTimeScale, 0.0001f) && session.Snapshot().character.pose == 2);
    }
    world.scenarioActive = false;
    CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 3) == nullptr);
    run(110);
    CHECK(Near(world.lastTimeScale, 1.0f));
    run(40);
    CHECK(Near(world.lastTimeScale, 0.0001f));
    world.scenarioActive = true;
    CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 0) == nullptr); // stop it there
    world.scenarioLeaving = world.scenarioLeavingTicks = 0;
    world.scenario = s6::optics::PhotoJoaat32("stand_cellphone");
    run(30);
    CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 2) == nullptr);
    run(30);
    world.clearTasksCalls = 0;
    CHECK(Near(world.lastTimeScale, 0.0001f));

    // FreeCam closes: the pose stays for native Photo Mode.
    session.Deactivate(&host, cfg);
    CHECK(world.clearTasksCalls == 0 && session.Snapshot().character.pose == 2);

    // Time held before FreeCam opens: the lock of the game goes, the slow hold takes over.
    world.gamePausedTrueCalls = 0;
    world.gamePausedFalseCalls = 0;
    vc::RageCamSession other;
    other.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(world.gamePausedTrueCalls == 1 && world.gamePausedFalseCalls == 0);
    world.pauseStateFlags = 0x02u;
    CHECK(other.Activate(&host, cfg));
    world.pauseStateFlags = 0u;
    other.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(world.gamePausedTrueCalls == 1 && world.gamePausedFalseCalls == 1 && Near(world.lastTimeScale, 0.0001f));
    held.timePaused = false;
    other.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(Near(world.lastTimeScale, 1.0f));
}

// The two locks of the native Photo Mode, CPhotoModeManager::m_State, and the clothes instruction.
struct FakePauseImage {
    uint8_t* base = nullptr;
    uint32_t photoMgr[4]{ vc::rage::photo_pause::kPhotoStateOpen };

    FakePauseImage() {
        namespace pp = vc::rage::photo_pause;
        base = static_cast<uint8_t*>(VirtualAlloc(nullptr, vc::rage::kExpectedImageSize, MEM_RESERVE, PAGE_READWRITE));
        for (const uint32_t rva : { pp::kMenuLockRva, pp::kMenuCountRva, pp::kUserPauseRva, pp::kPhotoMgrPtrRva,
                                    pp::kSetterRva, pp::kUserPauseSetRva, pp::kClothesCheckRva }) {
            (void)VirtualAlloc(base + rva, 32u, MEM_COMMIT, PAGE_READWRITE);
        }
        std::memcpy(base + pp::kSetterRva, pp::kSetterCode.data(), pp::kSetterCode.size());
        std::memcpy(base + pp::kUserPauseSetRva, pp::kUserPauseSetCode.data(), pp::kUserPauseSetCode.size());
        std::memcpy(base + pp::kClothesCheckRva, pp::kClothesCheckCode.data(), pp::kClothesCheckCode.size());
        *reinterpret_cast<uint32_t**>(base + pp::kPhotoMgrPtrRva) = photoMgr;
    }
    ~FakePauseImage() {
        vc::rage::photo_pause::Uninstall();
        VirtualFree(base, 0, MEM_RELEASE);
    }
    FakePauseImage(const FakePauseImage&) = delete;
    FakePauseImage& operator=(const FakePauseImage&) = delete;

    uint8_t& Lock() { return base[vc::rage::photo_pause::kMenuLockRva]; }
    int32_t& Menus() { return *reinterpret_cast<int32_t*>(base + vc::rage::photo_pause::kMenuCountRva); }
    uint8_t& UserPause() { return base[vc::rage::photo_pause::kUserPauseRva]; }
    uint8_t& UserPauseOn() { return base[vc::rage::photo_pause::kUserPauseOnRva]; }
    uint8_t& UserPauseOff() { return base[vc::rage::photo_pause::kUserPauseOffRva]; }
    uint32_t& PhotoState() { return photoMgr[0]; }
    // Mirrors engine pause update 0x22264D0: drains the 0x744627A/B latches into 0xABBE2E0.
    void ApplyLatches() {
        if (UserPauseOn() != 0u) {
            UserPause() = 1u;
            UserPauseOn() = 0u;
        }
        if (UserPauseOff() != 0u) {
            UserPause() = 0u;
            UserPauseOff() = 0u;
        }
    }
    // The code is the game's own again but for the one instruction, which gives the clothes time or not.
    bool Clothes(bool move) const {
        namespace pp = vc::rage::photo_pause;
        auto code = pp::kClothesCheckCode;
        code[pp::kClothesCheckSwitch] = move ? 0x0Cu : 0x34u;
        return std::memcmp(base + pp::kClothesCheckRva, code.data(), code.size()) == 0;
    }
    bool Install() { return vc::rage::photo_pause::Install(reinterpret_cast<uint64_t>(base)); }
};

void TestPedTaskMemory() {
    namespace ps = vc::rage::ped_spawn;
    alignas(16) uint8_t task[0x40]{};
    task[0x12] = 5u;
    const vise::NativeHandle ped{ 0xAAu, 0xBBu };
    std::memcpy(task + 0x28, &ped, sizeof(ped));
    uint64_t records[8]{};
    records[3 * 2] = (0x7Full << 56u) | reinterpret_cast<uint64_t>(task); // stride 16, record 3
    std::vector<uint8_t> owner(0x1620u);
    const uint64_t table = reinterpret_cast<uint64_t>(records);
    const uint32_t shape[2] = { 4u, 16u };
    std::memcpy(owner.data() + 0x1610, &table, sizeof(table));
    std::memcpy(owner.data() + 0x1618, shape, sizeof(shape));
    const auto heap = reinterpret_cast<uintptr_t>(owner.data());

    const uintptr_t found = ps::StrongTarget(heap, 0x80000002u | (3u << 4u));
    CHECK(found == reinterpret_cast<uintptr_t>(task));
    uint8_t status = 0u;
    vise::NativeHandle out{};
    CHECK(ps::ReadTask(found, status, out) && status == 5u && out.lo == ped.lo && out.hi == ped.hi);
    CHECK(ps::StrongTarget(heap, 0x80000002u | (4u << 4u)) == 0u); // out of the table
    CHECK(ps::StrongTarget(heap, 0x80000002u) == 0u);              // empty record
    CHECK(ps::StrongTarget(heap, 3u << 4u) == 0u);                 // not a strong handle
    CHECK(ps::StrongTarget(0x20u, 0x80000002u) == 0u && !ps::ReadTask(0u, status, out));
}

void TestClosestPedAndStudioLightAbis() {
    MockWorld world{};
    world.npcExists = true;
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    vc::Config cfg{};
    vc::RageCamSession session;

    // 1. freezeNpcs=true must call PED::GET_CLOSEST_PED with 10 cells and a non-null outPed pointer at args[5].
    vc::SessionControls ctrls{};
    ctrls.freezeNpcs = true;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.closestPedCalls == 1 && world.closestPedBadAbiCalls == 0);
    CHECK(world.npcFrozen);

    // Turning freezeNpcs off unfreezes the cached NPC cleanly.
    ctrls.freezeNpcs = false;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(!world.npcFrozen);

    // 2. MaskTarget::Npcs hides & restores nearby NPCs through the same verified GET_CLOSEST_PED ABI.
    ctrls.maskTarget = static_cast<uint32_t>(s6::ipc::MaskTarget::Npcs);
    ctrls.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::HideEntity);
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.closestPedBadAbiCalls == 0 && !world.npcVisible);

    ctrls.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::RestoreEntity);
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.npcVisible);

    // 3. Studio lights with castShadows=true use immediate DRAW_LIGHT_WITH_RANGE and never touch
    //    managed script light pool index via _SET_LIGHT_SHADOWS_ENABLED.
    ctrls.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
    s6::lights::StudioLight key{};
    key.enabled = true;
    key.castShadows = true;
    key.intensity = 4.0f;
    key.range = 10.0f;
    ctrls.activeRig.lights.push_back(key);
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.drawLightCalls >= 1 && world.managedLightShadowCalls == 0);
}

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

    // 6. IPC v0.3.0 toast mailbox + gameHwnd framing check.
    s6::ipc::ShutterSixIpcBlock src{}, dst{};
    src.gameHwnd = 0x12345678ULL;
    src.toastSeq = 7u;
    src.toastTone = 2u;
    src.telemetryToggleSeq = 3u;
    s6::ipc::SetFixedString(src.toastLabel, sizeof(src.toastLabel), "FREECAM");
    s6::ipc::SetFixedString(src.toastValue, sizeof(src.toastValue), "PHOTO MODE");
    s6::ipc::SeqlockWrite(&dst, src);
    s6::ipc::ShutterSixIpcBlock out{};
    CHECK(s6::ipc::SeqlockRead(&dst, out));
    CHECK(out.gameHwnd == 0x12345678ULL && out.toastSeq == 7u && out.toastTone == 2u);
    CHECK(std::string(out.toastLabel) == "FREECAM" && std::string(out.toastValue) == "PHOTO MODE");

    // Telemetry Strip checkbox: one click is one request, and a stale peer block never toggles again.
    uint32_t seen = 0u;
    CHECK(s6::ipc::AcceptRequest(seen, out.telemetryToggleSeq) && seen == 3u);
    CHECK(!s6::ipc::AcceptRequest(seen, 3u));
    CHECK(!s6::ipc::AcceptRequest(seen, 2u) && seen == 3u);
}

vise_host_api_v1 MakeMockHost(MockWorld& world) {
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    return host;
}

// Sparse stand-in for the game image: camPhotoModeDirector::PostUpdateFrame (slot 13), its base
// copy helper (0x53AF7F0), its vtable slot, and the rendered director / class-hash globals sit at
// their real RVAs, so the real hook code runs unchanged.
struct FakePhotoImage {
    static constexpr uint32_t kCopyPostFrameRva = 0x053AF7F0u;
    uint8_t* base = nullptr;
    uint8_t dir[0x440]{};

    FakePhotoImage() {
        namespace pc = vc::rage::photo_cam;
        base = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, vc::rage::kExpectedImageSize, MEM_RESERVE, PAGE_READWRITE));
        for (const uint32_t rva : { pc::kUpdateSlotRva, pc::kRenderedDirRva, pc::kRenderedClassHashRva }) {
            (void)VirtualAlloc(base + rva, 8u, MEM_COMMIT, PAGE_READWRITE);
        }
        (void)VirtualAlloc(base + pc::kUpdateRva, 64u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        (void)VirtualAlloc(base + kCopyPostFrameRva, 64u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);

        // Stub 0x53AF7F0: copy 0x60 bytes from [rcx + 0x20] (m_Frame) to [rcx + 0x180] (m_PostEffectFrame).
        const uint8_t copyCode[] = {
            0x31u, 0xC0u,                                                 // xor eax, eax
            0x48u, 0x8Bu, 0x54u, 0x01u, 0x20u,                            // mov rdx, [rcx+rax+0x20]
            0x48u, 0x89u, 0x94u, 0x01u, 0x80u, 0x01u, 0x00u, 0x00u,       // mov [rcx+rax+0x180], rdx
            0x83u, 0xC0u, 0x08u,                                          // add eax, 8
            0x83u, 0xF8u, 0x60u,                                          // cmp eax, 0x60
            0x72u, 0xEBu,                                                 // jb -21
            0xC3u,                                                        // ret
        };
        std::memcpy(base + kCopyPostFrameRva, copyCode, sizeof(copyCode));
        FlushInstructionCache(GetCurrentProcess(), base + kCopyPostFrameRva, sizeof(copyCode));

        // Stub 0x007379F0: real 19-byte prologue (ending in call 0x53AF7F0) + matching epilogue.
        std::vector<uint8_t> code(pc::kUpdatePrologue.begin(), pc::kUpdatePrologue.end());
        const uint8_t epilogue[] = {
            0xC5u, 0xF8u, 0x28u, 0x74u, 0x24u, 0x20u,
            0x48u, 0x83u, 0xC4u, 0x30u, 0x5Eu, 0xC3u,
        };
        code.insert(code.end(), std::begin(epilogue), std::end(epilogue));
        std::memcpy(base + pc::kUpdateRva, code.data(), code.size());
        FlushInstructionCache(GetCurrentProcess(), base + pc::kUpdateRva, code.size());
        Slot() = base + pc::kUpdateRva;

        // Seed native m_Frame (+0x20) with native FOV 42.0 and active Photo Mode director flags/state.
        SetNativeFov(42.0f);
        SetDirActive(true);
    }
    ~FakePhotoImage() {
        vc::rage::photo_cam::Uninstall();
        VirtualFree(base, 0, MEM_RELEASE);
    }
    FakePhotoImage(const FakePhotoImage&) = delete;
    FakePhotoImage& operator=(const FakePhotoImage&) = delete;

    void*& Slot() { return *reinterpret_cast<void**>(base + vc::rage::photo_cam::kUpdateSlotRva); }
    void SetRenderedDir(uint8_t* obj) {
        *reinterpret_cast<uint8_t**>(base + vc::rage::photo_cam::kRenderedDirRva) = obj;
    }
    void SetCamClassHash(uint32_t hash) {
        *reinterpret_cast<uint32_t*>(base + vc::rage::photo_cam::kRenderedClassHashRva) = hash;
    }
    void SetDirActive(bool active) {
        namespace pc = vc::rage::photo_cam;
        dir[pc::kOffDirFlags] = active ? pc::kDirFlagActive : 0u;
        const uint32_t state = active ? 1u : pc::kDirStateInactive;
        std::memcpy(dir + pc::kOffDirState, &state, sizeof(state));
    }
    void SetNativeFov(float fov) {
        namespace pc = vc::rage::photo_cam;
        std::memcpy(dir + pc::kOffDirFrame + pc::kFrameOffFov, &fov, sizeof(fov));
    }
    bool Install() { return vc::rage::photo_cam::Install(reinterpret_cast<uint64_t>(base)); }
    void EngineFrame() { reinterpret_cast<void (*)(uint8_t*)>(Slot())(dir); }
    float NativeF(std::size_t frameOff) const {
        float v = 0.0f;
        std::memcpy(&v, dir + vc::rage::photo_cam::kOffDirFrame + frameOff, sizeof(v));
        return v;
    }
    float PostF(std::size_t frameOff) const {
        float v = 0.0f;
        std::memcpy(&v, dir + vc::rage::photo_cam::kOffDirPostFrame + frameOff, sizeof(v));
        return v;
    }
    int16_t PostTile(std::size_t axis) const {
        int16_t v = 0;
        std::memcpy(&v, dir + vc::rage::photo_cam::kOffDirPostFrame + vc::rage::photo_cam::kFrameOffPos + 12u + axis * 2u, sizeof(v));
        return v;
    }
};

// Reference values read from the running game (GET_FINAL_RENDERED_CAM_* against the camera object).
void TestPhotoCamPoseEncoding() {
    namespace pc = vc::rage::photo_cam;
    vc::CamState cam{};
    cam.pos[0] = -2343.223877f;
    cam.pos[1] = -5540.061035f;
    cam.pos[2] = 7.470511f;
    cam.pitch = 3.5072973f;
    cam.yaw = 59.4309235f;
    cam.fov = 49.55027f;

    alignas(16) uint8_t obj[0x80]{};
    std::memset(obj, 0xAB, sizeof(obj));
    pc::WritePose(obj, pc::MakePose(cam));
    float m[4][4]{};
    std::memcpy(m, obj + pc::kOffRight, sizeof(m));
    CHECK(Near3(m[0], 0.5085768f, 0.8610166f, 0.0f, 1e-6f));
    CHECK(Near3(m[1], -0.8594039f, 0.5076242f, 0.0611757f, 1e-6f));
    CHECK(Near3(m[2], 0.0526733f, -0.0311125f, 0.9981270f, 1e-6f));
    CHECK(Near3(m[3], -7.2239f, -4.0610f, 7.4705f, 1e-3f));
    int16_t tiles[2]{};
    std::memcpy(tiles, obj + pc::kOffPos + 12u, sizeof(tiles));
    CHECK(tiles[0] == -73 && tiles[1] == -173);
    // Engine-owned w lanes and the bytes around the frame stay untouched.
    CHECK(obj[0x2C] == 0xAB && obj[0x3C] == 0xAB && obj[0x4C] == 0xAB && obj[0x1F] == 0xAB && obj[0x78] == 0xAB);

    // Roll 90 deg to the right at yaw 0: right points down, up points right.
    vc::CamState rolled{};
    rolled.roll = 90.0f;
    const pc::Pose p = pc::MakePose(rolled);
    CHECK(Near3(p.right, 0.0f, 0.0f, -1.0f) && Near3(p.up, 1.0f, 0.0f, 0.0f) && Near3(p.forward, 0.0f, 1.0f, 0.0f));
}

void TestPhotoCamHook() {
    namespace pc = vc::rage::photo_cam;
    FakePhotoImage img;
    void* const original = img.Slot();

    // Another game build: nothing is patched.
    img.base[pc::kUpdateRva] ^= 0xFFu;
    CHECK(!img.Install() && !pc::Installed() && img.Slot() == original);
    img.base[pc::kUpdateRva] ^= 0xFFu;

    CHECK(img.Install() && img.Slot() != original);
    pc::Pose pose{};
    pose.fovDeg = 20.0f;

    // Another director is rendered: m_PostEffectFrame stays native, not live.
    pc::Publish(pose);
    img.EngineFrame();
    CHECK(!pc::IsLive() && Near(img.PostF(pc::kFrameOffFov), 42.0f));

    // Director rendered, but inactive flag (exiting Photo Mode): still not live and untouched.
    img.SetRenderedDir(img.dir);
    img.SetDirActive(false);
    img.EngineFrame();
    CHECK(!pc::IsLive() && Near(img.PostF(pc::kFrameOffFov), 42.0f));

    // Active & rendered with scripted-scene alternate camera class (photoB, hash 0x7FCBDB51):
    // drives m_PostEffectFrame (+0x180) while leaving m_Frame (+0x20) untouched so static cameras restore cleanly.
    img.SetDirActive(true);
    img.SetCamClassHash(0x7FCBDB51u);
    img.EngineFrame();
    CHECK(pc::IsLive() && Near(img.PostF(pc::kFrameOffFov), 20.0f) && Near(img.NativeF(pc::kFrameOffFov), 42.0f));
    const pc::Stats st = pc::GetStats();
    CHECK(st.installed && st.slotIntact && st.live && st.totalCalls == 3u && st.liveCalls == 1u &&
          st.lastCamClassHash == 0x7FCBDB51u);

    // Release restores native framing from untouched m_Frame (+0x20) on the very next frame.
    pc::Release();
    img.EngineFrame();
    CHECK(pc::IsLive() && Near(img.PostF(pc::kFrameOffFov), 42.0f));

    pc::Uninstall();
    CHECK(img.Slot() == original && !pc::IsLive());
}

// Opening native Photo Mode closes FreeCam. The pose and the cast must still be there in Photo Mode.
void TestHeadlights() {
    constexpr int32_t kOff = 1, kOn = 2; // for the game, 0 = as it wants
    MockWorld world{};
    world.inVehicle = true;
    const vise_host_api_v1 host = MakeMockHost(world);
    vc::Config cfg{};
    vc::RageCamSession session;
    vc::SessionControls ctrls{};
    const auto tick = [&](int wanted) {
        ctrls.headlights = wanted;
        session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.1f);
    };
    tick(1);
    CHECK(world.headlightCalls == 0); // FreeCam is closed
    CHECK(session.Activate(&host, cfg));
    tick(0);
    CHECK(world.headlightCalls == 0);

    // Nothing in the middle of the picture: the vehicle of the character. One call, and again when the game undoes it.
    tick(1);
    tick(1);
    CHECK(world.headlights[0] == kOn && world.headlightCalls == 1);
    world.headlights[0] = 0;
    tick(1);
    CHECK(world.headlights[0] == kOn && world.headlightCalls == 2);

    // Something else in view later changes nothing, until the user asks again.
    world.inView = world.parkedHandle;
    world.headlights[1] = kOff;
    tick(1);
    CHECK(world.headlights[0] == kOn && world.headlights[1] == kOff);
    tick(2);
    tick(1);
    CHECK(world.headlights[0] == 0 && world.headlights[1] == kOn);

    // A person or a wall in the middle: the same vehicle as before. FreeCam closes and opens: the same again.
    world.inView = world.npcHandle;
    tick(2);
    CHECK(world.headlights[0] == 0 && world.headlights[1] == kOff);
    tick(1);
    session.Deactivate(&host, cfg);
    tick(1);
    CHECK(world.headlights[1] == kOff);
    world.headlights[1] = 0;
    CHECK(session.Activate(&host, cfg));
    tick(1);
    CHECK(world.headlights[1] == kOn && world.headlights[0] == 0);
    tick(0);
    CHECK(world.headlights[1] == 0);
    const int calls = world.headlightCalls;
    tick(0);
    CHECK(world.headlightCalls == calls);
}

void TestSceneHeadlightsPersistence() {
    using namespace s6::world;
    CHECK(std::string_view(HeadlightsId(0)) == "game");
    CHECK(std::string_view(HeadlightsId(1)) == "on");
    CHECK(std::string_view(HeadlightsId(2)) == "off");
    CHECK(std::string_view(HeadlightsId(-5)) == "game" && std::string_view(HeadlightsId(99)) == "off");
    CHECK(FindHeadlights("game") == 0 && FindHeadlights("on") == 1 && FindHeadlights("off") == 2);
    CHECK(!FindHeadlights("high_beam").has_value());

    const std::filesystem::path dir = TempDir(L"vicecam_scene_headlights_tests");
    const std::filesystem::path file = dir / "ShutterSixScenes.json";

    Scene sOn{};
    sOn.name = "Headlights On";
    sOn.headlights = "on";
    sOn.hasPlayer = true;
    Scene sOff{};
    sOff.name = "Headlights Off";
    sOff.headlights = "off";
    Scene sGame{};
    sGame.name = "Headlights Game";
    sGame.headlights = "game";

    std::string err;
    CHECK(SaveScenesJson(file, { sOn, sOff, sGame }, &err));
    std::vector<Scene> loaded;
    CHECK(LoadScenesJson(file, loaded, &err) && loaded.size() == 3u);
    CHECK(loaded[0].headlights == "on" && loaded[1].headlights == "off" && loaded[2].headlights == "game");

    const float dst[3]{ 50.0f, 60.0f, 10.0f };
    CHECK(MoveSceneTo(loaded[0], dst, 1.0f).headlights == "on");

    // Legacy scene JSON without "headlights" (and one without "sky" at all) must load cleanly with default "game".
    const std::filesystem::path legacyFile = dir / "legacy_scenes.json";
    WriteText(legacyFile,
              R"({
  "schemaVersion": 1,
  "scenes": [
    {
      "name": "Legacy With Sky",
      "camera": { "pos": [1.0, 2.0, 3.0], "pitch": 0.0, "yaw": 90.0, "roll": 0.0, "vFovDeg": 45.0 },
      "sky": { "timeOfDayHours": 22.0, "timeCycleSpeed": 0.0, "weather": "rain", "wetness": 0.5, "puddles": 0.3 }
    },
    {
      "name": "Legacy Minimal",
      "camera": { "pos": [4.0, 5.0, 6.0], "pitch": 0.0, "yaw": 0.0, "roll": 0.0, "vFovDeg": 50.0 }
    }
  ]
})");
    loaded.clear();
    CHECK(LoadScenesJson(legacyFile, loaded, &err) && loaded.size() == 2u);
    CHECK(loaded[0].name == "Legacy With Sky" && loaded[0].weather == "rain" &&
          Near(loaded[0].wetness, 0.5f) && loaded[0].headlights == "game");
    CHECK(loaded[1].name == "Legacy Minimal" && loaded[1].headlights == "game");
}

void TestCastLivesInPhotoMode() {
    FakePhotoImage img;
    CHECK(img.Install());
    MockWorld world{};
    world.npcExists = true;
    const vise_host_api_v1 host = MakeMockHost(world);
    vc::Config cfg{};
    vc::RageCamSession session;
    session.Studio().spawner = FakeSpawner::Reset(world);
    CHECK(session.Activate(&host, cfg));
    session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    vc::StudioCast::Actor ped{};
    ped.model = 0x1234u;
    ped.pos = { 1.0f, 2.0f, world.groundZResult + 1.0f };
    CHECK(session.Studio().SetPose(vc::StudioCast::kCharacter, 1) == nullptr && session.Studio().Add(ped) == nullptr);
    for (int i = 0; i < 10; ++i) session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(session.Snapshot().cast.size() == 1u && world.spawned.size() == 1u);

    session.Deactivate(&host, cfg);
    img.SetRenderedDir(img.dir); // the game shows its Photo Mode, FreeCam is off
    for (int i = 0; i < 300; ++i) {
        img.EngineFrame();
        session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    }
    CHECK(!session.Snapshot().active && world.spawned.size() == 1u && world.clearTasksCalls == 0);
    CHECK(session.Snapshot().cast.size() == 1u && session.Snapshot().character.pose == 1);

    // A pose also starts while Photo Mode is open, without FreeCam. The world runs via direct menu/user-pause latches
    // (NEVER calling SET_GAME_PAUSED, which would freeze other script threads permanently after Photo Mode exits).
    FakePauseImage pause;
    pause.Lock() = 0x05u;
    pause.Menus() = 1;
    pause.UserPause() = 1u;
    pause.PhotoState() = vc::rage::photo_pause::kPhotoStateOpen;
    for (const uint32_t rva : { vc::rage::photo_pause::kSetterRva, vc::rage::photo_pause::kUserPauseSetRva,
                                vc::rage::photo_pause::kClothesCheckRva }) {
        pause.base[rva] ^= 0xFFu; // another build of the game
        CHECK(!pause.Install() && !vc::rage::photo_pause::OpenMenuLock() && pause.Lock() == 0x05u);
        pause.base[rva] ^= 0xFFu;
    }
    CHECK(pause.Install());
    const auto syncPauseFlags = [&] {
        pause.ApplyLatches();
        world.pauseStateFlags = (pause.Menus() != 0 ? 0x80u : 0u) | ((pause.Lock() & 1u) != 0u ? 0x01u : 0u) |
                                (pause.UserPause() != 0u ? 0x02u : 0u);
    };
    syncPauseFlags();
    CHECK(session.Studio().SetPose(0, 1) == nullptr);
    const int poses = world.scenarioCalls;
    img.EngineFrame();
    session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(world.scenarioCalls == poses + 1 && pause.Lock() == 0x05u);
    const auto photo = [&](int ticks) {
        for (int i = 0; i < ticks; ++i) {
            img.EngineFrame();
            session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
            syncPauseFlags();
        }
    };
    photo(1);
    CHECK(pause.Lock() == 0x04u && pause.UserPause() == 0u && world.gamePausedFalseCalls == 0 &&
          world.gamePausedTrueCalls == 0 && pause.Clothes(true));
    photo(25);
    CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && world.gamePausedFalseCalls == 0 &&
          world.gamePausedTrueCalls == 0 && pause.Clothes(false));

    // Pose-to-pose switch in Photo Mode clears the previous pose on a running tick and starts the next on the following
    // running tick (avoiding 10-14 s dance-exit stalls), still with zero SET_GAME_PAUSED calls.
    world.scenarioLeavingTicks = 69;
    const int clearsBeforeSwitch = world.clearTasksCalls;
    const int posesBeforeSwitch = world.scenarioCalls;
    CHECK(session.Studio().SetPose(0, 2) == nullptr);
    photo(30);
    CHECK(world.clearTasksCalls == clearsBeforeSwitch + 1 && world.scenarioCalls == posesBeforeSwitch + 1 &&
          world.scenarioLeaving == 0 && pause.Lock() == 0x05u && pause.UserPause() == 1u &&
          world.gamePausedTrueCalls == 0 && world.gamePausedFalseCalls == 0 && pause.Clothes(false));
    world.scenarioLeavingTicks = 0;

    // Even with Timestop + hardPause ON while Photo Mode is live, never call SET_GAME_PAUSED(true).
    {
        vc::SessionControls held{};
        held.timePaused = true;
        held.hardPause = true;
        img.EngineFrame();
        session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
        CHECK(world.gamePausedTrueCalls == 0);
    }

    // The character in a vehicle: the world must not run there, so nothing changes and the user learns why.
    world.inVehicle = true;
    photo(1);
    const char* why = session.Studio().SetPose(0, 2);
    CHECK(why && std::string_view(why) == "IN A VEHICLE: DO THIS BEFORE PHOTO MODE");
    CHECK(session.Studio().SetFace(vc::StudioCast::kCharacter, 1) && session.Studio().Add(ped));
    CHECK(session.Studio().Remove(0) == nullptr); // a change that is accepted does not open the locks either
    photo(5);
    CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && world.gamePausedFalseCalls == 0 && session.Snapshot().cast.empty());
    world.inVehicle = false;
    photo(1);
    CHECK(session.Studio().Add(ped) == nullptr);
    photo(40);
    world.spawned = { world.spawned.back() };
    world.deleted.clear();

    // Single Ctrl mid-pose returns from Photo Mode to Pause Menu: m_State drops to 0 immediately while Menus() stays 1
    // and IsLive() stays true for 350 ms. CloseMenuLock must restore clothes & menu lock WITHOUT re-arming UserPause!
    CHECK(session.Studio().SetPose(0, 1) == nullptr);
    photo(2);
    CHECK(pause.Lock() == 0x04u && pause.UserPause() == 0u && pause.Clothes(true));
    pause.PhotoState() = 0u; // Pause Menu still open (Menus() == 1), Photo Mode exited
    img.SetDirActive(false);
    session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(vc::rage::photo_cam::IsLive() && pause.Lock() == 0x05u && pause.UserPauseOn() == 0u &&
          pause.UserPause() == 0u && pause.Clothes(false) && world.gamePausedTrueCalls == 0);
    // OpenMenuLock also refuses when PhotoState != 2 even if Menus() == 1.
    CHECK(!vc::rage::photo_pause::OpenMenuLock() && pause.Clothes(false));

    // Photo Mode closes completely to gameplay (Menus() == 0): 10 s later all of it is gone.
    pause.Menus() = 0;
    pause.Lock() = 0x04u;
    world.pauseStateFlags = 0u;
    Sleep(400); // the last Photo Mode frame gets old
    for (int i = 0; i < 90; ++i) session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(world.spawned.size() == 1u && pause.Lock() == 0x04u && world.gamePausedTrueCalls == 0 && pause.Clothes(false));
    world.pauseStateFlags = 0x01u; // the menu on the way to Photo Mode: this time does not count
    for (int i = 0; i < 300; ++i) session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(world.spawned.size() == 1u);
    world.pauseStateFlags = 0u;
    const int clearsBeforeRelease = world.clearTasksCalls;
    for (int i = 0; i < 20; ++i) session.Tick(&host, vc::CamInput{}, cfg, 0.1f);
    CHECK(world.spawned.empty() && world.deleted.size() == 1u && world.clearTasksCalls == clearsBeforeRelease + 1);

    // Uninstall while open restores clothes (0x34), menu lock (if Menus != 0), and user-pause latch (only if PhotoState == 2).
    pause.Lock() = 0x05u;
    pause.Menus() = 1;
    pause.UserPause() = 1u;
    pause.UserPauseOn() = 0u;
    pause.UserPauseOff() = 0u;
    pause.PhotoState() = vc::rage::photo_pause::kPhotoStateOpen;
    CHECK(vc::rage::photo_pause::OpenMenuLock() && pause.Lock() == 0x04u && pause.UserPauseOff() == 1u && pause.Clothes(true));
    vc::rage::photo_pause::Uninstall();
    CHECK(pause.Clothes(false) && pause.Lock() == 0x05u && pause.UserPauseOn() == 1u && pause.UserPauseOff() == 0u &&
          !vc::rage::photo_pause::OpenMenuLock());
    CHECK(pause.Install());
    pause.ApplyLatches();
    pause.Lock() = 0x05u;
    pause.Menus() = 1;
    CHECK(vc::rage::photo_pause::OpenMenuLock() && pause.Lock() == 0x04u && pause.Clothes(true));
    pause.ApplyLatches();
    pause.PhotoState() = 0u;
    pause.Menus() = 0;
    vc::rage::photo_pause::Uninstall();
    CHECK(pause.Clothes(false) && pause.Lock() == 0x04u && pause.UserPauseOn() == 0u);

    // Native Photo Mode + FreeCam + Timestop (0.0001x): releasing Photo Mode locks for a pose must also restore
    // timescale 1.0f while settling (even though enteredPauseFlags_ != 0), then re-engage 0.0001x without SET_GAME_PAUSED.
    {
        CHECK(pause.Install());
        pause.Lock() = 0x05u;
        pause.Menus() = 1;
        pause.UserPause() = 1u;
        pause.UserPauseOn() = 0u;
        pause.UserPauseOff() = 0u;
        pause.PhotoState() = vc::rage::photo_pause::kPhotoStateOpen;
        syncPauseFlags();
        img.SetDirActive(true);
        img.SetRenderedDir(img.dir);
        img.EngineFrame();

        vc::RageCamSession heldSession;
        heldSession.Studio().spawner = FakeSpawner::Reset(world);
        CHECK(heldSession.Activate(&host, cfg));
        CHECK(heldSession.Snapshot().photoModeLive && heldSession.Snapshot().nativePaused);

        vc::SessionControls held{};
        held.timePaused = true;
        held.hardPause = true;
        const int gpTrueBefore = world.gamePausedTrueCalls;
        const int gpFalseBefore = world.gamePausedFalseCalls;
        const auto tickHeld = [&](int ticks) {
            for (int i = 0; i < ticks; ++i) {
                img.EngineFrame();
                heldSession.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
                syncPauseFlags();
            }
        };
        tickHeld(2);
        CHECK(Near(world.lastTimeScale, 0.0001f));
        CHECK(world.gamePausedTrueCalls == gpTrueBefore && world.gamePausedFalseCalls == gpFalseBefore);

        CHECK(heldSession.Studio().SetPose(vc::StudioCast::kCharacter, 1) == nullptr);
        tickHeld(1); // StudioCast requests settle window
        tickHeld(1); // StepPhotoLocks opens locks and StepTimeAndPause restores 1.0x timescale
        CHECK(pause.Lock() == 0x04u && pause.UserPause() == 0u && pause.Clothes(true));
        CHECK(Near(world.lastTimeScale, 1.0f)); // fails with enteredPauseFlags_ == 0u alone
        CHECK(world.gamePausedTrueCalls == gpTrueBefore && world.gamePausedFalseCalls == gpFalseBefore);

        tickHeld(30); // pose settles -> Photo Mode locks close and 0.0001x Timestop resumes
        CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && pause.Clothes(false));
        CHECK(Near(world.lastTimeScale, 0.0001f));
        CHECK(world.gamePausedTrueCalls == gpTrueBefore && world.gamePausedFalseCalls == gpFalseBefore);

        heldSession.Deactivate(&host, cfg);
    }
}

void TestLookAtCamera() {
    // 1. Binary-verified 1.0.2.1 LookAtDesc layout, alignment, and engine default table.
    static_assert(alignof(vc::LookAtDesc) == 16u && sizeof(vc::LookAtDesc) == 0x80u);
    static_assert(offsetof(vc::LookAtDesc, entity) == 0x10u && offsetof(vc::LookAtDesc, boneTag) == 0x20u &&
                  offsetof(vc::LookAtDesc, flags) == 0x24u && offsetof(vc::LookAtDesc, durationMs) == 0x2Cu &&
                  offsetof(vc::LookAtDesc, ikPriority) == 0x30u && offsetof(vc::LookAtDesc, defaults) == 0x34u);
    const vc::LookAtDesc sample = vc::MakeLookAtDesc({ 1.5f, -2.5f, 3.25f });
    constexpr uint32_t kExpectedDefaults[16] = { 1u, 1u, 1u, 0u, 3u, 2u, 2u, 0u, 0u, 0u, 3u, 2u, 3u, 3u, 0u, 0u };
    CHECK(Near3(sample.pos, 1.5f, -2.5f, 3.25f) && sample.pos[3] == 0.0f &&
          sample.entity.lo == 0u && sample.entity.hi == 0u && sample.boneTag == -1 && sample.flags == 0u &&
          sample.durationMs == -1 && sample.ikPriority == 3u &&
          std::memcmp(sample.defaults, kExpectedDefaults, sizeof(kExpectedDefaults)) == 0);

    // 2. ActiveCameraPos resolves rendered cam when FreeCam is off (e.g. Native Photo Mode), gameplay cam fallback,
    //    and FreeCam pose when active.
    FakePhotoImage img;
    CHECK(img.Install());
    FakePauseImage pause;
    CHECK(pause.Install());
    MockWorld world{};
    world.hasFinalRenderedCam = true; // finalCamPos = {80, 90, 12}
    const vise_host_api_v1 host = MakeMockHost(world);
    const vc::Config cfg{};
    vc::RageCamSession session;
    session.Studio().spawner = FakeSpawner::Reset(world);

    const vise::Vec3 renderedPos = session.ActiveCameraPos(&host);
    CHECK(Near(renderedPos.x, 80.0f) && Near(renderedPos.y, 90.0f) && Near(renderedPos.z, 12.0f));
    world.hasFinalRenderedCam = false;
    const vise::Vec3 gameplayPos = session.ActiveCameraPos(&host); // gameplayCamPos = {12, 18, 32}
    CHECK(Near(gameplayPos.x, 12.0f) && Near(gameplayPos.y, 18.0f) && Near(gameplayPos.z, 32.0f));
    world.hasFinalRenderedCam = true;

    // 3. Native Photo Mode + FreeCam + Timestop (0.0001x):
    //    refused in vehicle, binary-verified ABI + settle wake/re-freeze on foot, no wake on camera move,
    //    and TASK_CLEAR_LOOK_AT + brief clear settle on ClearLookAt.
    const auto syncPauseFlags = [&] {
        pause.ApplyLatches();
        world.pauseStateFlags = (pause.Menus() != 0 ? 0x80u : 0u) | ((pause.Lock() & 1u) != 0u ? 0x01u : 0u) |
                                (pause.UserPause() != 0u ? 0x02u : 0u);
    };
    pause.Lock() = 0x05u;
    pause.Menus() = 1;
    pause.UserPause() = 1u;
    pause.PhotoState() = vc::rage::photo_pause::kPhotoStateOpen;
    syncPauseFlags();
    img.SetDirActive(true);
    img.SetRenderedDir(img.dir);
    img.EngineFrame();

    CHECK(session.Activate(&host, cfg));
    CHECK(session.SetPose(&host, cfg, 14.0f, 22.0f, 31.5f, 0.0f, 180.0f, 0.0f, 50.0f, 0.05f, false));
    const vise::Vec3 activePos = session.ActiveCameraPos(&host);
    CHECK(Near(activePos.x, 14.0f) && Near(activePos.y, 22.0f) && Near(activePos.z, 31.5f));

    vc::SessionControls held{};
    held.timePaused = true;
    held.hardPause = true;
    const auto tickHeld = [&](int ticks) {
        for (int i = 0; i < ticks; ++i) {
            img.EngineFrame();
            session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
            syncPauseFlags();
        }
    };
    tickHeld(2);
    CHECK(Near(world.lastTimeScale, 0.0001f));

    world.inVehicle = true;
    tickHeld(1);
    const char* whyVeh = session.Studio().SetLookAtCamera(vc::StudioCast::kCharacter, activePos);
    CHECK(whyVeh && std::string_view(whyVeh) == "IN A VEHICLE: DO THIS BEFORE PHOTO MODE");
    const char* whyVehClear = session.Studio().ClearLookAt(vc::StudioCast::kCharacter);
    CHECK(whyVehClear && std::string_view(whyVehClear) == "IN A VEHICLE: DO THIS BEFORE PHOTO MODE");
    tickHeld(2);
    CHECK(pause.Lock() == 0x05u && world.lookAtTaskCalls == 0 && world.clearLookAtCalls == 0);
    world.inVehicle = false;
    tickHeld(1);

    CHECK(session.Studio().SetLookAtCamera(vc::StudioCast::kCharacter, activePos) == nullptr);
    tickHeld(1);
    CHECK(world.lookAtTaskCalls == 1 && world.lastLookAtTaskCells == 8u && world.lastLookAtAligned &&
          world.lastLookAtPriority == vc::StudioCast::kLookAtPriority &&
          Near3(world.lastLookAtTaskDesc.pos, 14.0f, 22.0f, 31.5f) &&
          world.lastLookAtTaskDesc.entity.lo == 0u && world.lastLookAtTaskDesc.entity.hi == 0u &&
          world.lastLookAtTaskDesc.boneTag == -1 && world.lastLookAtTaskDesc.flags == 0u &&
          world.lastLookAtTaskDesc.durationMs == -1 && world.lastLookAtTaskDesc.ikPriority == 3u &&
          std::memcmp(world.lastLookAtTaskDesc.defaults, kExpectedDefaults, sizeof(kExpectedDefaults)) == 0);

    tickHeld(3); // locks open, timescale 1.0x, running tick submits IK look-at
    CHECK(pause.Lock() == 0x04u && pause.UserPause() == 0u && Near(world.lastTimeScale, 1.0f));
    CHECK(world.lookAtIkCalls >= 1 && world.lastLookAtIkCells == 3u && world.lastLookAtIkAligned &&
          Near3(world.lastLookAtIkDesc.pos, 14.0f, 22.0f, 31.5f) && world.lastLookAtIkDesc.ikPriority == 3u);
    CHECK(world.gamePausedTrueCalls == 0 && world.gamePausedFalseCalls == 0);

    tickHeld(15); // 1.0 s settle window ends -> locks close and 0.0001x resumes
    CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && Near(world.lastTimeScale, 0.0001f));
    CHECK(world.gamePausedTrueCalls == 0 && world.gamePausedFalseCalls == 0);

    // Moving the camera alone must NOT re-wake the frozen world.
    CHECK(session.SetPose(&host, cfg, 18.0f, 25.0f, 33.0f, 0.0f, 160.0f, 0.0f, 50.0f, 0.05f, false));
    const int ikBeforeMove = world.lookAtIkCalls;
    tickHeld(5);
    CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && Near(world.lastTimeScale, 0.0001f) &&
          world.lookAtIkCalls == ikBeforeMove);

    // Clear Look: invokes TASK_CLEAR_LOOK_AT, stops IK calls, wakes briefly (~0.4 s), then re-freezes.
    CHECK(session.Studio().ClearLookAt(vc::StudioCast::kCharacter) == nullptr);
    tickHeld(1);
    CHECK(world.clearLookAtCalls == 1 && world.lastClearLookAtPed.lo == world.pedHandle.lo &&
          world.lastClearLookAtPed.hi == world.pedHandle.hi);
    tickHeld(1);
    CHECK(pause.Lock() == 0x04u && pause.UserPause() == 0u && Near(world.lastTimeScale, 1.0f));
    tickHeld(8);
    CHECK(pause.Lock() == 0x05u && pause.UserPause() == 1u && Near(world.lastTimeScale, 0.0001f) &&
          world.lookAtIkCalls == ikBeforeMove && world.gamePausedTrueCalls == 0 && world.gamePausedFalseCalls == 0);

    // 4. Release() (cutscene or session teardown) calls TASK_CLEAR_LOOK_AT.
    CHECK(session.Studio().SetLookAtCamera(vc::StudioCast::kCharacter, activePos) == nullptr);
    tickHeld(1);
    CHECK(world.lookAtTaskCalls == 2);
    const int clearsBeforeRelease = world.clearLookAtCalls;
    world.cutscenePlaying = true;
    session.Tick(&host, vc::CamInput{}, cfg, held, 0.1f);
    CHECK(world.clearLookAtCalls == clearsBeforeRelease + 1 &&
          world.lastClearLookAtPed.lo == world.pedHandle.lo && world.lastClearLookAtPed.hi == world.pedHandle.hi);
    world.cutscenePlaying = false;
    session.Deactivate(&host, cfg);
}

void TestStageInCutscene() {
    MockWorld world{};
    world.hasFinalRenderedCam = true; // (80, 90, 12), fov 34
    world.clock[0] = 14;
    const vise_host_api_v1 host = MakeMockHost(world);
    const vc::Config cfg{};
    vc::RageCamSession session;
    FakeWalls::world = &world;
    FakeWalls::pending = false;
    session.Walls().spawner = { &FakeWalls::Request, &FakeWalls::Poll };
    session.Walls().painter = { &FakeWalls::Read, &FakeWalls::Write };
    vc::SessionControls ctrls{};
    ctrls.timePaused = true;
    const auto tick = [&](int n = 1) {
        for (int i = 0; i < n; ++i) session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.1f);
    };
    world.cutscenePlaying = true;
    CHECK(session.Activate(&host, cfg));
    tick(2);

    // The player is far from the set. Somebody else stands 3 m in front of the camera.
    const vc::CamState cam = session.Snapshot().cam;
    const float yaw = vc::DegToRad(cam.yaw);
    world.npcExists = true;
    world.npcPos = vise::Vec3{ cam.pos[0] - 3.0f * std::sin(yaw), cam.pos[1] + 3.0f * std::cos(yaw), cam.pos[2] - 0.5f };
    world.pedPos = { cam.pos[0] + 60.0f * std::sin(yaw), cam.pos[1] - 60.0f * std::cos(yaw), cam.pos[2] };
    tick();
    s6::stage::Subject subject{};
    CHECK(session.StageSubject(&host, s6::stage::kAroundCharacter, subject));
    CHECK(Near(subject.pos[0], world.npcPos->x) && Near(subject.pos[1], world.npcPos->y));

    // A black room and two lamps, without ReShade: they come while the scene is held, at midnight.
    s6::stage::Request add{};
    for (const char* id : { "obsidian_box", "backlight" }) {
        add.value = s6::stage::PresetFromId(id);
        CHECK(s6::stage::Apply(ctrls.stage, add, {}, subject));
    }
    const int lights = world.drawLightCalls;
    tick(20);
    CHECK(session.Walls().Standing() == 6 && world.drawLightCalls >= lights + 40);
    CHECK(world.clock[0] == 0);

    // Played, not filmed: the character is the player again.
    world.cutscenePlaying = false;
    tick();
    CHECK(session.StageSubject(&host, s6::stage::kAroundCharacter, subject) && Near(subject.pos[0], world.pedPos.x));
}

void TestStageInSession() {
    FakePhotoImage img;
    CHECK(img.Install());
    MockWorld world{};
    world.hasFinalRenderedCam = true; // (80, 90, 12), fov 34
    world.clock[0] = 14;
    world.clock[1] = 30;
    const vise_host_api_v1 host = MakeMockHost(world);
    const vc::Config cfg{};
    vc::RageCamSession session;
    FakeWalls::world = &world;
    FakeWalls::pending = false;
    session.Walls().spawner = { &FakeWalls::Request, &FakeWalls::Poll };
    session.Walls().painter = { &FakeWalls::Read, &FakeWalls::Write };
    vc::SessionControls ctrls{};
    const auto tick = [&](int n = 1) {
        for (int i = 0; i < n; ++i) session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.1f);
    };
    const auto dark = [&] { return world.clock[0] == 0 && world.clock[1] == 0; };
    tick();
    s6::stage::Subject subject{};
    CHECK(session.StageSubject(&host, s6::stage::kAroundCharacter, subject));
    CHECK(!session.StageSubject(&host, 0, subject)); // no cast
    ctrls.stage.darkWorld = true;
    s6::stage::Request add{};
    add.value = s6::stage::PresetFromId("colour_box");
    CHECK(s6::stage::Apply(ctrls.stage, add, {}, subject));
    ctrls.stage.elements[0].pos[0] = 100.0f; // away from the camera, which then sees the box from outside
    ctrls.stage.elements[0].pos[1] = 90.0f;

    // Nothing while the game is played.
    tick(3);
    CHECK(session.Walls().Standing() == 0 && world.drawLightCalls == 0 && !dark());
    CHECK(session.Activate(&host, cfg));

    // FreeCam: walls, lit, at midnight. The hour to show and to save stays the real one.
    tick(20);
    CHECK(session.Walls().Standing() == 6 && world.drawLightCalls > 0 && dark());
    CHECK(Near(vc::ShownTimeOfDay(ctrls, session.Snapshot()), 14.5f));
    // The faces that the camera is behind are not shown.
    const auto wanted = s6::stage::GamePanels(ctrls.stage, session.Snapshot().cam.pos);
    const auto away = std::count_if(wanted.begin(), wanted.end(), [](const s6::stage::Panel& p) { return p.hidden; });
    CHECK(away > 0 && std::count_if(world.props.begin(), world.props.end(), [](const MockWorld::Prop& p) { return !p.visible; }) == away);

    // Hidden: no wall, no light, and the day is back at once.
    ctrls.stage.visible = false;
    int lights = world.drawLightCalls;
    tick();
    CHECK(session.Walls().Standing() == 0 && world.drawLightCalls == lights && world.clock[0] == 14 && world.clock[1] == 30);
    ctrls.stage.visible = true;
    tick(20);
    CHECK(session.Walls().Standing() == 6 && dark());

    // FreeCam closes: no light for the one who plays. The walls and midnight wait 10 s for Photo Mode, which lights again.
    session.Deactivate(&host, cfg);
    lights = world.drawLightCalls;
    tick(30);
    CHECK(session.Walls().Standing() == 6 && world.drawLightCalls == lights && dark());
    img.SetRenderedDir(img.dir);
    img.EngineFrame();
    tick();
    CHECK(world.drawLightCalls > lights && dark());
    img.SetDirActive(false);
    Sleep(400); // the last Photo Mode frame gets old
    tick();
    lights = world.drawLightCalls;
    tick(89);
    CHECK(world.drawLightCalls == lights && dark());
    tick(20);
    CHECK(session.Walls().Standing() == 0 && world.clock[0] == 14 && world.clock[1] == 30);

    // Deleting the last closed volume while a non-closed wall remains turns Dark World off and restores the clock.
    CHECK(session.Activate(&host, cfg));
    add.value = s6::stage::PresetFromId("led_wall");
    CHECK(s6::stage::Apply(ctrls.stage, add, {}, subject));
    tick(20);
    CHECK(ctrls.stage.darkWorld && dark());
    CHECK(s6::stage::Apply(ctrls.stage, { s6::stage::Op::Remove, 0 }, {}, subject) && !ctrls.stage.darkWorld);
    tick(2);
    CHECK(!dark() && world.clock[0] == 14 && world.clock[1] == 30);
}

void TestSessionDrivesNativePhotoCam() {
    namespace pc = vc::rage::photo_cam;
    FakePhotoImage img;
    img.SetRenderedDir(img.dir);
    img.SetCamClassHash(0x7FCBDB51u); // Scripted/bed-scene Photo Mode camera class
    CHECK(img.Install());
    img.EngineFrame();

    MockWorld world{};
    world.hasFinalRenderedCam = true; // (80, 90, 12), fov 34
    world.pauseStateFlags = 0x83u;    // observed in native Photo Mode
    world.refuseScriptCams = true;
    const vise_host_api_v1 host = MakeMockHost(world);
    vc::Config cfg{};
    cfg.moveDamping = 0.0f;
    cfg.freezePlayer = true;
    vc::RageCamSession session;

    CHECK(session.Activate(&host, cfg));
    CHECK(session.Snapshot().camType == "PHOTO_MODE" && session.Snapshot().camIsRendering);
    CHECK(!world.frozen); // Native Photo Mode never freezes ped (protects scripted/synced scenes)
    CHECK(world.nextCamId == 100 && !world.renderScriptCams); // no scripted camera at all
    img.EngineFrame();
    CHECK(Near(img.PostF(pc::kFrameOffPos), 16.0f) && img.PostTile(0) == 2);
    CHECK(Near(img.PostF(pc::kFrameOffPos + 4u), 26.0f) && img.PostTile(1) == 2);
    CHECK(Near(img.PostF(pc::kFrameOffFov), 34.0f));
    CHECK(Near(img.NativeF(pc::kFrameOffFov), 42.0f)); // m_Frame stays pristine

    // Immediate optics setters publish directly to native Photo Mode without waiting for Tick().
    session.SetFov(&host, cfg, 28.0f);
    session.SetNearClip(&host, 0.25f);
    img.EngineFrame();
    CHECK(Near(img.PostF(pc::kFrameOffFov), 28.0f) && Near(img.PostF(pc::kFrameOffNear), 0.25f));

    vc::CamInput up{};
    up.move[1] = 1.0f;
    session.Tick(&host, up, cfg, 0.05f);
    img.EngineFrame();
    CHECK(img.PostF(pc::kFrameOffPos + 8u) > 12.0f);

    // Switching camera class mid-session (e.g. photoB -> photoA 0x12FB39D9) stays live seamlessly.
    img.SetCamClassHash(0x12FB39D9u);
    img.EngineFrame();
    CHECK(pc::IsLive() && pc::GetStats().lastCamClassHash == 0x12FB39D9u);

    // END again: the native framing is back and the engine's camera is neither destroyed nor deactivated.
    session.Deactivate(&host, cfg);
    img.EngineFrame();
    CHECK(Near(img.PostF(pc::kFrameOffFov), 42.0f) && world.destroyedCamId == 0);

    // Photo Mode closed while driving: the session lets go of the user's input by itself.
    CHECK(session.Activate(&host, cfg));
    pc::Uninstall();
    for (int i = 0; i < vc::RageCamSession::kMaxLostTicks - 1; ++i) {
        session.Tick(&host, vc::CamInput{}, cfg, 0.03f);
    }
    CHECK(session.Snapshot().active); // a short gap is not an exit
    session.Tick(&host, vc::CamInput{}, cfg, 0.03f);
    CHECK(!session.Snapshot().active && !world.frozen);
}

void TestSessionReleasesWhenGameRefusesScriptedCam() {
    MockWorld world{};
    world.pauseStateFlags = 0x83u;
    world.refuseScriptCams = true;
    const vise_host_api_v1 host = MakeMockHost(world);
    const vc::Config cfg{};
    vc::RageCamSession session;
    CHECK(session.Activate(&host, cfg));
    for (int i = 0; i < vc::RageCamSession::kMaxLostTicks; ++i) {
        session.Tick(&host, vc::CamInput{}, cfg, 0.03f);
    }
    CHECK(!session.Snapshot().active && !world.camExists && !world.frozen);
}

void TestCutscenePhotoModeAndFilters() {
    // 1. Cutscene FreeCam activation, fade-in guard, no-ped tolerance, safe 0.0001x slow-time, and filter lifecycle.
    MockWorld world{};
    world.cutscenePlaying = true;
    world.playerValid = false; // Cutscene without valid player ped
    world.hasFinalRenderedCam = true;
    world.finalCamPos = { 120.0f, -45.0f, 18.0f };
    world.finalCamFov = 38.0f;
    world.screenFadedIn = false;
    const vise_host_api_v1 host = MakeMockHost(world);
    vc::Config cfg{};
    cfg.cutsceneAutoPause = true;
    cfg.freezePlayer = true;
    vc::RageCamSession session;

    // Faded-out screen must refuse activation cleanly.
    CHECK(!session.Activate(&host, cfg));
    CHECK(!session.Snapshot().active);

    // Once faded in, activation succeeds even without a valid player ped, never freezes ped,
    // and auto-engages script-safe 0.0001x slow-time (never 0.0f and never SET_GAME_PAUSED).
    world.screenFadedIn = true;
    CHECK(session.Activate(&host, cfg));
    {
        const vc::SessionSnapshot snap = session.Snapshot();
        CHECK(snap.active && snap.cutscenePlaying && snap.cutsceneAutoPaused);
        CHECK(!world.frozen);
        CHECK(Near(world.camPos.x, 120.0f) && Near(world.camFov, 38.0f));
        CHECK(world.gamePausedTrueCalls == 0 && !world.zeroTimeScaleCalled);
        CHECK(world.unlockTimeScaleCalls >= 1 && Near(world.lastTimeScale, 0.0001f));
    }

    // Even when hardPause=true, pausing during a cutscene stays on script-safe 0.0001x and applies native Photo Mode filters.
    vc::SessionControls ctrls{};
    ctrls.timePaused = true;
    ctrls.hardPause = true;
    ctrls.photoFilterIndex = 1; // PhotoMode_FilterSpecial05
    ctrls.photoFilterStrength = 0.75f;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.gamePausedTrueCalls == 0 && !world.zeroTimeScaleCalled && Near(world.lastTimeScale, 0.0001f));
    CHECK(world.setTimecycleCalls == 1 &&
          world.lastTimecycleHash == s6::optics::PhotoJoaat32("PhotoMode_FilterSpecial05") &&
          Near(world.lastTimecycleStrength, 0.75f));

    // Strength update does not re-set the modifier hash.
    ctrls.photoFilterStrength = 0.40f;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(world.setTimecycleCalls == 1 && Near(world.lastTimecycleStrength, 0.40f));

    // Deactivate from cutscene restores 1.0x time scale and clears the timecycle modifier.
    session.Deactivate(&host, cfg);
    CHECK(!session.Snapshot().active && !session.Snapshot().cutsceneAutoPaused);
    CHECK(Near(world.lastTimeScale, 1.0f) && world.clearTimecycleCalls == 1);

    // 2. If a cutscene refuses scripted cameras, session releases automatically after kMaxLostTicks.
    world.refuseScriptCams = true;
    CHECK(session.Activate(&host, cfg));
    for (int i = 0; i < vc::RageCamSession::kMaxLostTicks; ++i) {
        session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    }
    CHECK(!session.Snapshot().active && Near(world.lastTimeScale, 1.0f));

    // 3. Framing guide aspect math & photo filter lookup.
    CHECK(s6::optics::FindPhotoFilterById("photo_05") == 1);
    CHECK(s6::optics::FindPhotoFilterById("EquipmentNightVision") == 12);
    const auto scope = s6::optics::ComputeFrameGuideRect(1920.0f, 1080.0f, 2); // 2.39:1 on 16:9
    CHECK(scope.letterboxed && !scope.pillarboxed && scope.y0 > 130.0f && scope.y1 < 950.0f);
    const auto square = s6::optics::ComputeFrameGuideRect(1920.0f, 1080.0f, 4); // 1:1 on 16:9
    CHECK(square.pillarboxed && !square.letterboxed && Near(square.x0, 420.0f) && Near(square.x1, 1500.0f));
    const auto portrait = s6::optics::ComputeFrameGuideRect(1920.0f, 1080.0f, 5); // 9:16 on 16:9
    CHECK(portrait.pillarboxed && Near(portrait.x1 - portrait.x0, 607.5f));

    // 4. Drawer state + 512-byte IPC seqlock round-trip + INI persistence for cutscene_auto_pause.
    s6::ui::RangefinderViewModel vm{};
    vm.cutscenePlaying = true;
    vm.cutsceneAutoPause = false;
    vm.photoFilterIndex = 6;
    vm.photoFilterStrength = 0.65f;
    vm.frameGuidePreset = 2;
    vm.guideRuleOfThirds = true;
    vm.guideCenterMark = true;
    const s6::drawer::State dState = s6::drawer::FromViewModel(vm);
    s6::ui::RangefinderViewModel vm2{};
    s6::drawer::ToViewModel(dState, vm2);
    CHECK(vm2.cutscenePlaying && !vm2.cutsceneAutoPause);
    CHECK(vm2.photoFilterIndex == 6 && Near(vm2.photoFilterStrength, 0.65f));
    CHECK(vm2.frameGuidePreset == 2 && vm2.guideRuleOfThirds && vm2.guideCenterMark);

    s6::ipc::ShutterSixIpcBlock srcBlk{}, dstBlk{}, outBlk{};
    srcBlk.uiFlags = s6::ipc::UiFlags::kCutscenePlaying | s6::ipc::UiFlags::kCutsceneAutoPause;
    srcBlk.frameGuidePreset = 2u;
    srcBlk.frameGuideFlags = s6::ipc::FrameGuideFlags::kRuleOfThirds | s6::ipc::FrameGuideFlags::kCenterMark;
    srcBlk.photoFilterIndex = 6u;
    srcBlk.photoFilterStrengthPct = 65u;
    s6::ipc::SeqlockWrite(&dstBlk, srcBlk);
    CHECK(s6::ipc::SeqlockRead(&dstBlk, outBlk));
    CHECK((outBlk.uiFlags & s6::ipc::UiFlags::kCutscenePlaying) != 0u);
    CHECK((outBlk.uiFlags & s6::ipc::UiFlags::kCutsceneAutoPause) != 0u);
    CHECK(outBlk.frameGuidePreset == 2u && outBlk.photoFilterIndex == 6u && outBlk.photoFilterStrengthPct == 65u);

    const std::filesystem::path dir = TempDir(L"vicecam_cutscene_cfg_tests");
    vc::Config loaded = vc::LoadOrCreateConfig(dir);
    CHECK(loaded.cutsceneAutoPause); // default ON
    vc::SaveCutsceneAutoPause(dir, false);
    loaded = vc::LoadOrCreateConfig(dir);
    CHECK(!loaded.cutsceneAutoPause);
    std::filesystem::remove_all(dir);
}

// Address space of the game with the three spots that time_fold reads or writes.
struct FakeFoldImage {
    uint8_t* base = nullptr;

    FakeFoldImage() {
        namespace fold = vc::rage::time_fold;
        base = static_cast<uint8_t*>(VirtualAlloc(nullptr, vc::rage::kExpectedImageSize, MEM_RESERVE, PAGE_READWRITE));
        for (const uint32_t rva : { fold::kGreatestWinsRva, fold::kAppliedScaleRva, fold::kSetterRva }) {
            (void)VirtualAlloc(base + rva, 8u, MEM_COMMIT, PAGE_READWRITE);
        }
        std::memcpy(base + fold::kSetterRva, fold::kSetterCode.data(), fold::kSetterCode.size());
    }
    ~FakeFoldImage() {
        vc::rage::time_fold::Uninstall();
        VirtualFree(base, 0, MEM_RELEASE);
    }
    FakeFoldImage(const FakeFoldImage&) = delete;
    FakeFoldImage& operator=(const FakeFoldImage&) = delete;

    uint32_t& Flag() { return *reinterpret_cast<uint32_t*>(base + vc::rage::time_fold::kGreatestWinsRva); }
    bool Install() { return vc::rage::time_fold::Install(reinterpret_cast<uint64_t>(base)); }
};

void TestWeatherAndTimeOfDay() {
    MockWorld world{};
    const vise_host_api_v1 host = MakeMockHost(world);
    const vc::Config cfg{};
    vc::RageCamSession session;
    vc::SessionControls ctrls{};
    const auto tick = [&] { session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f); };

    tick();
    CHECK(world.shownWeather == world.gameWeather && !world.weatherPersist && world.setClockCalls == 0);

    // Every weather of the drawer reaches the game. "Sun" did nothing before: the game has no type of that name.
    uint32_t last = world.gameWeather;
    for (int i = 0; i < s6::world::kWeatherCount; ++i) {
        ctrls.weatherIndex = i;
        tick();
        CHECK(world.shownWeather != last && world.weatherPersist);
        CHECK(s6::world::FindWeather(s6::world::WeatherId(i)) == i);
        last = world.shownWeather;
    }

    // Giving the weather back restores what the game showed and leaves nothing held.
    ctrls.weatherIndex = -1;
    tick();
    CHECK(world.shownWeather == world.gameWeather && !world.weatherPersist && !world.weatherLock);

    // A weather that the game does not have is an error, not a silent return to the game.
    CHECK(s6::world::FindWeather("game") == s6::world::kGameWeather);
    CHECK(!s6::world::FindWeather("snow") && !s6::world::FindWeather("hail") && !s6::world::FindWeather("wind"));

    // Until the user holds the time, the real clock is shown and never written.
    CHECK(world.setClockCalls == 0 && Near(vc::ShownTimeOfDay(ctrls, session.Snapshot()), 9.5f));

    // The cycle starts from the time on screen, passes midnight, and holds where it stops.
    world.clock[0] = 23;
    world.clock[1] = 45;
    tick();
    vc::SetCycleSpeed(ctrls, session.Snapshot(), 1.0f);
    CHECK(ctrls.overrideTimeOfDay && Near(ctrls.timeOfDayHours, 23.75f));
    for (int i = 0; i < 5; ++i) {
        vc::AdvanceTimeCycle(ctrls, 0.2f);
    }
    CHECK(Near(ctrls.timeOfDayHours, 0.75f));
    vc::SetCycleSpeed(ctrls, session.Snapshot(), 0.0f);
    vc::AdvanceTimeCycle(ctrls, 0.2f);
    tick();
    CHECK(Near(ctrls.timeOfDayHours, 0.75f) && world.clock[0] == 0 && world.clock[1] == 45);

    // Reset returns to the clock from before the first change, once: then the game runs its own clock.
    ctrls.overrideTimeOfDay = false;
    tick();
    CHECK(world.clock[0] == 23 && world.clock[1] == 45);
    world.clock[1] = 50;
    tick();
    CHECK(world.clock[1] == 50);

    // The moments follow the sun of the season. An answer that makes no sense falls back to the usual hours.
    world.sunriseHours = 6.0f;
    world.sunsetHours = 20.0f;
    tick();
    {
        const vc::SessionSnapshot snap = session.Snapshot();
        const auto moments = s6::world::DayMoments(snap.sunriseHours, snap.sunsetHours);
        CHECK(std::string(moments[1].uiLabel) == "Noon" && Near(moments[1].hours, 13.0f));
        CHECK(std::string(moments[2].uiLabel) == "Golden Hour" && Near(moments[2].hours, 19.25f));
    }
    world.sunsetHours = 0.0f;
    tick();
    CHECK(Near(session.Snapshot().sunriseHours, 7.0f) && Near(session.Snapshot().sunsetHours, 18.25f));
}

// In a cutscene the game applies the greatest time channel, so 0.0001x alone never froze anything.
void TestCutscenePauseBeatsGreatestWins() {
    namespace fold = vc::rage::time_fold;
    FakeFoldImage img;

    // Another game build: nothing is read or written.
    img.Flag() = 1u;
    img.base[fold::kSetterRva] ^= 0xFFu;
    CHECK(!img.Install() && !fold::Installed() && !fold::GreatestWins() && fold::AppliedScale() < 0.0f);
    fold::SetGreatestWins(false);
    CHECK(img.Flag() == 1u);
    img.base[fold::kSetterRva] ^= 0xFFu;
    CHECK(!fold::Install(0u) && img.Install() && fold::GreatestWins());

    MockWorld world{};
    world.cutscenePlaying = true;
    const vise_host_api_v1 host = MakeMockHost(world);
    vc::Config cfg{};
    vc::RageCamSession session;
    vc::SessionControls ctrls{};

    // Numpad 0 without FreeCam: the mode changes before the scale is folded.
    ctrls.timePaused = true;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(Near(world.lastTimeScale, 0.0001f) && !world.greatestWinsAtLastScale && img.Flag() == 0u);
    // The game asks for its mode again: the hold wins on the next tick.
    img.Flag() = 1u;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(!world.greatestWinsAtLastScale && img.Flag() == 0u);
    // Second press: the cutscene gets its own mode back.
    ctrls.timePaused = false;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(Near(world.lastTimeScale, 1.0f) && img.Flag() == 1u);

    // Slow motion has the same cause and the same fix, also when the cutscene starts later.
    ctrls.timeScale = 0.25f;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(Near(world.lastTimeScale, 0.25f) && img.Flag() == 0u);
    img.Flag() = 1u;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(!world.greatestWinsAtLastScale && img.Flag() == 0u);
    ctrls.timeScale = 1.0f;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(img.Flag() == 1u);

    // FreeCam auto-pause, then FreeCam off.
    world.hasFinalRenderedCam = true;
    CHECK(session.Activate(&host, cfg));
    CHECK(!world.greatestWinsAtLastScale && img.Flag() == 0u);
    session.Deactivate(&host, cfg);
    CHECK(Near(world.lastTimeScale, 1.0f) && img.Flag() == 1u);

    // The cutscene ends while time is held: its mode must not leak into gameplay.
    ctrls.timePaused = true;
    ctrls.hardPause = false;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(img.Flag() == 0u);
    world.cutscenePlaying = false;
    ctrls.timePaused = false;
    session.Tick(&host, vc::CamInput{}, cfg, ctrls, 0.016f);
    CHECK(Near(world.lastTimeScale, 1.0f) && img.Flag() == 0u);
}

void TestPipeViewportOnScaledDesktop() {
    // 4K back buffer, 125% desktop, DPI-unaware process: client rect is 3072x1728.
    CHECK(s6::pipe::ClientToBackBuffer(3071, 3072, 3840u) == 3838);
    CHECK(s6::pipe::ClientToBackBuffer(864, 1728, 2160u) == 1080);
    CHECK(s6::pipe::ClientToBackBuffer(-8, 3072, 3840u) == -10); // cursor left of the window
    CHECK(s6::pipe::ClientToBackBuffer(500, 0, 3840u) == 500);   // minimized window
    CHECK(Near(s6::pipe::UiScaleForHeight(1080u), 1.0f) && Near(s6::pipe::UiScaleForHeight(2160u), 2.16f));
}

size_t KeyRowIndex(const std::vector<s6::keys::Row>& rows, const char* label) {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (std::string(rows[i].label) == label) {
            return i;
        }
    }
    return rows.size();
}

void TestKeybinds() {
    const std::filesystem::path dir = TempDir(L"vicecam_keybinds_tests");
    (void)vc::LoadOrCreateConfig(dir); // writes the default ShutterSix.ini

    std::vector<s6::keys::Row> rows = s6::keys::LoadRows(dir);
    CHECK(rows.size() == s6::keys::BindingCount() && rows.size() > 20);
    const size_t zoomIn = KeyRowIndex(rows, "Zoom in");
    const size_t fast = KeyRowIndex(rows, "Fast");
    const size_t shutter = KeyRowIndex(rows, "Shutter");
    const size_t up = KeyRowIndex(rows, "Up");
    CHECK(zoomIn < rows.size() && fast < rows.size() && shutter < rows.size() && up < rows.size());
    for (const s6::keys::Row& row : rows) {
        CHECK(!row.conflict); // no default shares a key
    }
    CHECK(rows[KeyRowIndex(rows, "FreeCam on / off (alt)")].prefix == "Ctrl+Shift+");
    // A key that is already the shutter must be flagged on both rows.
    CHECK(s6::keys::SetBinding(dir, up, VK_F12));
    rows = s6::keys::LoadRows(dir);
    CHECK(rows[shutter].conflict && rows[up].conflict && !rows[fast].conflict);

    CHECK(s6::keys::SetBinding(dir, zoomIn, 'W'));
    CHECK(s6::keys::SetBinding(dir, fast, 0xA1u)); // right Shift, written as hex
    CHECK(s6::keys::SetBinding(dir, up, 'U'));
    vc::Config cfg = vc::LoadOrCreateConfig(dir);
    CHECK(cfg.keys.fovIn == 'W' && cfg.controls.keySpeedFast == 0xA1u && cfg.controls.keyMoveUp == 'U');
    rows = s6::keys::LoadRows(dir);
    CHECK(rows[zoomIn].name == "W" && !rows[shutter].conflict && !rows[up].conflict);

    CHECK(!s6::keys::SetBinding(dir, zoomIn, VK_ESCAPE));
    CHECK(!s6::keys::SetBinding(dir, zoomIn, VK_SHIFT));
    CHECK(!s6::keys::SetBinding(dir, zoomIn, VK_LBUTTON));
    CHECK(!s6::keys::SetBinding(dir, rows.size(), 'A'));
    CHECK(vc::LoadOrCreateConfig(dir).keys.fovIn == 'W'); // refused binds changed nothing

    s6::keys::ResetAll(dir);
    cfg = vc::LoadOrCreateConfig(dir);
    CHECK(cfg.keys.fovIn == '3' && cfg.controls.keySpeedFast == VK_LSHIFT && cfg.controls.keyMoveUp == '6');
}

void TestGameKeyMigration() {
    const auto writeIni = [](const std::filesystem::path& dir, const wchar_t* section, const wchar_t* key,
                             const wchar_t* value) {
        WritePrivateProfileStringW(section, key, value, vc::GetIniPath(dir).wstring().c_str());
    };

    // v0.3.0 defaults, including AZERTY aliases: migrated only when unchanged.
    {
        const std::filesystem::path dir = TempDir(L"vicecam_migration_qwerty_tests");
        (void)vc::LoadOrCreateConfig(dir);
        const std::wstring ini = vc::GetIniPath(dir).wstring();
        WritePrivateProfileStringW(L"meta", L"keys_version", nullptr, ini.c_str());
        writeIni(dir, L"layout", L"keyboard", L"QWERTY");
        writeIni(dir, L"hotkeys", L"toggle_hud", L"H");
        writeIni(dir, L"hotkeys", L"corner", L"F4");
        writeIni(dir, L"keys", L"up", L"Space");
        writeIni(dir, L"keys", L"down", L"C");
        writeIni(dir, L"keys", L"roll_left", L"A");
        writeIni(dir, L"keys", L"roll_right", L"E");
        writeIni(dir, L"keys", L"fov_in", L"Z");
        writeIni(dir, L"keys", L"fov_out", L"X");
        writeIni(dir, L"keys", L"reset", L"R");
        writeIni(dir, L"controls", L"key_toggle_menu", L"Tab");
        writeIni(dir, L"controls", L"key_shutter", L"M"); // chosen by the user
        writeIni(dir, L"controls", L"key_shutter_alt", L"F11");
        writeIni(dir, L"controls", L"key_move_up", L"Space");
        writeIni(dir, L"controls", L"key_move_down", L"C");
        writeIni(dir, L"controls", L"key_teleport", L"G"); // chosen by the user
        writeIni(dir, L"hud", L"corner", L"top_right");

        vc::Config c = vc::LoadOrCreateConfig(dir);
        CHECK(c.keyboardLayout == "QWERTY");
        CHECK(c.toggleHudVk == VK_PRIOR && c.cornerVk == VK_PRIOR);
        CHECK(c.keys.up == '6' && c.keys.down == '5' && c.keys.rollLeft == '1' && c.keys.rollRight == '2' &&
              c.keys.fovIn == '3' && c.keys.fovOut == '4' && c.keys.reset == 'B');
        CHECK(c.controls.keyToggleMenu == VK_INSERT && c.controls.keyShutter == 'M' &&
              c.controls.keyShutterAlt == VK_NUMPAD1 && c.controls.keyMoveUp == '6' &&
              c.controls.keyMoveDown == '5' && c.controls.keyTeleport == 'G');
        CHECK(c.hudCorner == vc::HudCorner::BottomLeft);
        CHECK(vc::ReadIniString(ini, L"meta", L"keys_version") == L"2");

        // It runs once: a later choice of Tab (or R) stays.
        writeIni(dir, L"controls", L"key_toggle_menu", L"Tab");
        writeIni(dir, L"keys", L"reset", L"R");
        c = vc::LoadOrCreateConfig(dir);
        CHECK(c.controls.keyToggleMenu == VK_TAB && c.keys.reset == 'R');
        std::filesystem::remove_all(dir);
    }

    // AZERTY old defaults migrate too; layout keys that only happen to match old aliases stay intact.
    {
        const std::filesystem::path dir = TempDir(L"vicecam_migration_azerty_tests");
        (void)vc::LoadOrCreateConfig(dir);
        const std::wstring ini = vc::GetIniPath(dir).wstring();
        WritePrivateProfileStringW(L"meta", L"keys_version", nullptr, ini.c_str());
        writeIni(dir, L"layout", L"keyboard", L"AZERTY");
        writeIni(dir, L"keys", L"forward", L"Z");
        writeIni(dir, L"keys", L"left", L"Q");
        writeIni(dir, L"keys", L"roll_left", L"Q");
        writeIni(dir, L"keys", L"roll_right", L"E");
        writeIni(dir, L"keys", L"fov_in", L"Z");
        writeIni(dir, L"keys", L"fov_out", L"X");
        writeIni(dir, L"controls", L"key_move_forward", L"Z");
        writeIni(dir, L"controls", L"key_move_left", L"Q");
        writeIni(dir, L"controls", L"key_shutter", L"Space");
        writeIni(dir, L"controls", L"key_shutter_alt", L"F11");
        writeIni(dir, L"hud", L"corner", L"top_right");

        const vc::Config c = vc::LoadOrCreateConfig(dir);
        CHECK(c.keyboardLayout == "AZERTY");
        CHECK(c.keys.forward == 'Z' && c.keys.left == 'Q' && c.keys.rollLeft == '1' &&
              c.keys.rollRight == '2' && c.keys.fovIn == '3' && c.keys.fovOut == '4');
        CHECK(c.controls.keyMoveForward == 'Z' && c.controls.keyMoveLeft == 'Q' &&
              c.controls.keyShutter == VK_F12 && c.controls.keyShutterAlt == VK_NUMPAD1);
        CHECK(c.hudCorner == vc::HudCorner::BottomLeft);
        CHECK(vc::ReadIniString(ini, L"meta", L"keys_version") == L"2");
        std::filesystem::remove_all(dir);
    }
}

void TestDrawerState() {
    s6::drawer::State empty{};
    CHECK(empty.size == sizeof(s6::drawer::State));

    s6::ui::RangefinderViewModel vm{};
    vm.vFovDeg = 42.5f;
    vm.rot[2] = -12.0f;
    vm.speed = 2.25f;
    vm.damping = 9.5f;
    vm.nearClip = 0.12f;
    vm.foliageLodPersist = true;
    vm.nativeDofDisabled = true;
    vm.focusLossGuard = true;
    vm.useHardPause = false;
    vm.timeScale = 0.35f;
    vm.timeOfDayHours = 7.25f;
    vm.sunriseHours = 6.5f;
    vm.sunsetHours = 19.5f;
    vm.weatherIndex = 3;
    vm.wetness = 0.4f;
    vm.puddles = 0.6f;
    vm.playerVisible = false;
    vm.playerInvincible = true;
    vm.freezeNpcs = true;
    vm.headlights = 2;
    vm.activePathIndex = 1;
    vm.pathLoop = true;
    vm.pathPlayerRelative = true;
    vm.shakeAmplitude = 0.3f;
    vm.shakeFrequency = 2.5f;
    vm.selectedLightIndex = 2;
    vm.lightType = 1;
    vm.lightAttachMode = 2;
    vm.lightUseKelvin = false;
    vm.lightKelvin = 4300.0f;
    vm.lightRgb[0] = 0.1f;
    vm.lightRgb[1] = 0.2f;
    vm.lightRgb[2] = 0.3f;
    vm.lightIntensity = 1.75f;
    vm.lightRange = 18.0f;
    vm.lightInnerConeDeg = 20.0f;
    vm.lightOuterConeDeg = 40.0f;
    vm.lightCastShadows = true;
    vm.hudCorner = 3;
    vm.pathPlaying = true;
    vm.nodeCount = 4;
    vm.pathTotalDuration = 12.5f;
    for (int i = 0; i < 5; ++i) {
        vm.slots[i].valid = (i == 1 || i == 4);
        vm.slots[i].vFovDeg = 35.0f + static_cast<float>(i);
    }
    vm.nodeDurationSec = 4.5f;
    vm.shotType = 7;
    vm.shotDistanceM = 3.5f;
    vm.shotAngleDeg = 120.0f;
    vm.shotDurationSec = 9.0f;
    vm.shotEase = false;
    vm.shotHasStart = true;
    vm.shotPlaying = true;
    vm.sceneNames = { "Pier", "Club" };
    vm.characterPose = 3;
    vm.stage.count = 2;
    vm.stage.darkWorld = true;
    vm.stage.elements[1].hue = 120.0f;
    vm.characterFace = 2;
    vm.cast = { { "1. Lucia", 4, 0 }, { "2. DJ (loading)", 0, 5 } };
    vm.pathNames = { "Path A", "Path B" };
    vm.lightNames = { "Key Light", "Fill Light" };
    vm.lightOn = { 1, 0 };

    const s6::drawer::State s = s6::drawer::FromViewModel(vm);
    CHECK(s.size == sizeof(s6::drawer::State));
    CHECK(Near(s.vFovDeg, 42.5f) && Near(s.rollDeg, -12.0f) && Near(s.speed, 2.25f) &&
          Near(s.damping, 9.5f) && Near(s.nearClip, 0.12f));
    CHECK(s.foliageLodPersist == 1 && s.nativeDofDisabled == 1 && s.focusLossGuard == 1 &&
          s.useHardPause == 0 && s.playerVisible == 0 && s.lightCastShadows == 1);
    CHECK(Near(s.timeScale, 0.35f) && Near(s.timeOfDayHours, 7.25f) && s.weatherIndex == 3 &&
          Near(s.wetness, 0.4f) && Near(s.puddles, 0.6f));
    CHECK(s.pathPlaying == 1 && s.nodeCount == 4 && Near(s.pathTotalDuration, 12.5f));
    CHECK(s.pathCount == 2 && std::string(s.pathNames[0]) == "Path A" &&
          std::string(s.pathNames[1]) == "Path B");
    CHECK(s.slotValid[1] == 1 && s.slotValid[0] == 0 && Near(s.slotFovDeg[4], 39.0f));
    CHECK(s.lightCount == 2 && std::string(s.lightNames[0]) == "Key Light" && s.lightOn[0] == 1 && s.lightOn[1] == 0 &&
          s.headlights == 2 && Near(s.lightG, 0.2f) && Near(s.lightOuterConeDeg, 40.0f));

    s6::ui::RangefinderViewModel out{};
    s6::drawer::ToViewModel(s, out);
    CHECK(Near(out.vFovDeg, vm.vFovDeg) && Near(out.rot[2], vm.rot[2]) && Near(out.speed, vm.speed) &&
          Near(out.damping, vm.damping) && Near(out.nearClip, vm.nearClip));
    CHECK(Near(out.focalMm, s6::optics::VFovDegToFocalMm(vm.vFovDeg)));
    CHECK(out.foliageLodPersist && out.nativeDofDisabled && out.focusLossGuard && !out.useHardPause);
    CHECK(!out.playerVisible && out.playerInvincible && out.freezeNpcs && out.pathLoop &&
          out.pathPlayerRelative);
    CHECK(Near(out.timeScale, vm.timeScale) && Near(out.timeOfDayHours, vm.timeOfDayHours) &&
          out.weatherIndex == vm.weatherIndex && Near(out.wetness, vm.wetness) &&
          Near(out.puddles, vm.puddles));
    CHECK(out.activePathIndex == vm.activePathIndex && Near(out.shakeAmplitude, vm.shakeAmplitude) &&
          Near(out.shakeFrequency, vm.shakeFrequency));
    CHECK(out.selectedLightIndex == vm.selectedLightIndex && out.lightOn == vm.lightOn && out.headlights == vm.headlights &&
          out.lightType == vm.lightType && out.lightAttachMode == vm.lightAttachMode &&
          out.lightUseKelvin == vm.lightUseKelvin && Near(out.lightKelvin, vm.lightKelvin));
    CHECK(Near(out.lightRgb[0], vm.lightRgb[0]) && Near(out.lightRgb[1], vm.lightRgb[1]) &&
          Near(out.lightRgb[2], vm.lightRgb[2]) && Near(out.lightIntensity, vm.lightIntensity) &&
          Near(out.lightRange, vm.lightRange) && Near(out.lightInnerConeDeg, vm.lightInnerConeDeg) &&
          Near(out.lightOuterConeDeg, vm.lightOuterConeDeg) &&
          out.lightCastShadows == vm.lightCastShadows);
    CHECK(out.hudCorner == vm.hudCorner && out.pathPlaying && out.nodeCount == vm.nodeCount &&
          Near(out.pathTotalDuration, vm.pathTotalDuration));
    CHECK(Near(out.sunriseHours, 6.5f) && Near(out.sunsetHours, 19.5f));
    CHECK(out.stage == vm.stage);
    CHECK(out.characterPose == 3 && out.characterFace == 2 && out.cast.size() == 2u && out.cast[0].name == "1. Lucia" &&
          out.cast[0].pose == 4 && out.cast[1].name == "2. DJ (loading)" && out.cast[1].face == 5);
    CHECK(out.pathNames == vm.pathNames && out.lightNames == vm.lightNames && out.sceneNames == vm.sceneNames);
    CHECK(Near(out.nodeDurationSec, 4.5f) && out.shotType == 7 && Near(out.shotDistanceM, 3.5f) &&
          Near(out.shotAngleDeg, 120.0f) && Near(out.shotDurationSec, 9.0f) && !out.shotEase && out.shotHasStart &&
          !out.shotHasEnd && out.shotPlaying);
    CHECK(out.slots[1].valid && !out.slots[0].valid && out.slots[4].valid &&
          Near(out.slots[4].vFovDeg, vm.slots[4].vFovDeg) &&
          Near(out.slots[4].focalMm, s6::optics::VFovDegToFocalMm(vm.slots[4].vFovDeg)));

    const s6::drawer::State roundTrip = s6::drawer::FromViewModel(out);
    CHECK(!s6::drawer::HasEdits(s, roundTrip));
    CHECK(roundTrip.hudCorner == s.hudCorner && roundTrip.pathPlaying == s.pathPlaying &&
          roundTrip.nodeCount == s.nodeCount && roundTrip.pathCount == s.pathCount &&
          std::string(roundTrip.pathNames[1]) == "Path B" && std::string(roundTrip.lightNames[0]) == "Key Light");

    // Read-only fields and names do not count as user edits.
    s6::drawer::State readOnly = s;
    readOnly.hudCorner = 0;
    readOnly.pathPlaying = 0;
    readOnly.nodeCount = 99;
    readOnly.pathTotalDuration = 99.0f;
    readOnly.slotValid[0] = 1;
    readOnly.maskAck = 42u;
    readOnly.pathCount = 1;
    readOnly.lightCount = 0;
    readOnly.pathNames[0][0] = 'X';
    CHECK(!s6::drawer::HasEdits(s, readOnly));

    s6::drawer::State edited = s;
    edited.speed += 0.5f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.lightG += 0.1f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.timeOverride = 1; // the time on screen can already be the one that the user picks
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.timeCycleSpeed = 0.5f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.stage.elements[1].brightness = 0.9f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.rollDeg = 5.0f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.padLookRate = 210.0f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.responseExpo = 0.25f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.mouseSens = 0.14f;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.headlights = 1;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.lightOn[1] = 1;
    CHECK(s6::drawer::HasEdits(s, edited));
    edited = s;
    edited.padDji = 1;
    edited.padDpadSens = 0.8f;
    CHECK(s6::drawer::HasEdits(s, edited));
    s6::ui::RangefinderViewModel padVm{};
    s6::drawer::ToViewModel(edited, padVm);
    CHECK(padVm.padDji && Near(padVm.padDpadSens, 0.8f) && Near(padVm.padStickSens, s.padStickSens));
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
    CHECK(c.toggleHudVk == VK_PRIOR && c.cornerVk == VK_PRIOR && !c.requireCtrl && !c.requireShift && !c.requireAlt);
    CHECK(vc::Input::HotkeyMods(c) == 0u);
    CHECK(c.keys.down == '5' && c.keys.slow == VK_CONTROL && c.keys.up == '6' && c.keys.reset == 'B' &&
          c.keys.teleport == 'T' && c.keys.fovIn == '3' && c.keys.fovOut == '4' && c.keys.speedUp == VK_OEM_PLUS);
    CHECK(c.keys.rollLeft == '1' && c.keys.rollRight == '2' && vc::kSlotKeys[4] == VK_NUMPAD5);
    CHECK(Near(c.mouseSens, d.mouseSens) && c.dzLeft == d.dzLeft && c.dzRight == d.dzRight);
    CHECK(Near(c.baseSpeed, 18.0f) && Near(c.speedDefault, 1.0f) && Near(c.fovDefault, 50.0f) &&
          Near(c.fovMax, 145.0f) && Near(c.moveDamping, 8.0f));
    vc::SaveControlTuning(dir, 225.0f, 0.35f, 0.125f);
    const vc::Config tuned = vc::LoadOrCreateConfig(dir);
    CHECK(Near(tuned.padLookRate, 225.0f) && Near(tuned.responseExpo, 0.35f) && Near(tuned.mouseSens, 0.125f));

    // An INI from an older version has none of the new keys: it gets the soft pad and the classic layout.
    const std::wstring padIni = vc::GetIniPath(dir).wstring();
    for (const wchar_t* key : { L"stick_sens", L"trigger_sens", L"dpad_sens", L"control_mode" }) {
        WritePrivateProfileStringW(L"gamepad", key, nullptr, padIni.c_str());
    }
    vc::Config pad = vc::LoadOrCreateConfig(dir);
    CHECK(Near(pad.padLookRate, 225.0f) && Near(pad.padStickSens, 0.35f) && Near(pad.padTriggerSens, 0.35f) &&
          Near(pad.padDpadSens, 0.35f) && !pad.padDji);
    pad.padStickSens = 0.8f;
    pad.padTriggerSens = 0.5f;
    pad.padDpadSens = 1.25f;
    pad.padDji = true;
    vc::SavePadTuning(dir, pad);
    pad = vc::LoadOrCreateConfig(dir);
    CHECK(Near(pad.padStickSens, 0.8f) && Near(pad.padTriggerSens, 0.5f) && Near(pad.padDpadSens, 1.25f) && pad.padDji);
    CHECK(c.freezePlayer && c.updateStreamingFocus && c.teleportGroundSnap);
    CHECK(c.wheelAdjustsFov && c.hudMode == vc::HudMode::Minimal && c.hudCorner == vc::HudCorner::BottomLeft);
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
    CHECK(c.controls.keyToggleFreecam == VK_END && c.controls.keyToggleMenu == VK_INSERT &&
          c.controls.keyTeleport == 'T' && c.controls.keyTeleportMods == 1 && c.controls.keyMoveUp == '6' &&
          c.controls.keyMoveDown == '5' && c.controls.keySpeedFast == VK_LSHIFT &&
          c.controls.keySpeedSlow == VK_LCONTROL && c.controls.keyShutter == VK_F12 &&
          c.controls.keyShutterAlt == VK_NUMPAD1);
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

void TestTickArbiter() {
    constexpr uint64_t kFresh = vc::TickArbiter::kOwnFreshMs;
    vc::TickArbiter arb;
    int ran = 0;
    const auto tick = [&ran] { ++ran; };

    CHECK(!arb.OwnFresh(0u));                 // never ticked is not "ticked at 0"
    CHECK(arb.Deliver(false, 0u, tick));      // VISE alone
    CHECK(arb.Deliver(true, 1000u, tick));
    CHECK(!arb.Deliver(false, 1000u, tick));  // ours is alive
    CHECK(!arb.Deliver(false, 1000u + kFresh - 1u, tick));
    CHECK(!arb.Deliver(false, 999u, tick));   // VISE read the clock just before our stamp
    CHECK(arb.Deliver(false, 1000u + kFresh, tick));
    CHECK(ran == 3);

    // A tick in progress refuses both sources, and a refused own tick leaves no stamp.
    CHECK(arb.Deliver(false, 5000u, [&] {
        CHECK(!arb.Deliver(false, 5000u, tick));
        CHECK(!arb.Deliver(true, 5000u, tick));
        CHECK(!arb.OwnFresh(5000u));
    }));
    CHECK(ran == 3);

    bool threw = false;
    bool fail = true; // a variable, so the code after the throw is not "unreachable" to MSVC
    try {
        arb.Deliver(true, 6000u, [&fail] {
            if (fail) {
                throw 1;
            }
        });
    } catch (int) {
        threw = true;
    }
    CHECK(threw);
    CHECK(arb.Deliver(true, 6001u, tick));

    vc::TickArbiter atZero;
    CHECK(atZero.Deliver(true, 0u, tick));
    CHECK(atZero.OwnFresh(0u));
    CHECK(!atZero.Deliver(false, 0u, tick));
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

// The game's script thread keeps its id at TLS slot 0 + 0x1454. Slot 0 is this exe's TLS block, so a
// large thread_local makes that offset exist.
thread_local volatile uint8_t g_fakeTitleTls[0x2000];

// What a creation reads of the game: the thread block, the script that runs, its heap, and the two helpers of a pin.
struct FakeScriptGame {
    alignas(16) uint8_t task[0x40]{};
    uint64_t record = (0x7Full << 56u) | reinterpret_cast<uint64_t>(task);
    std::vector<uint8_t> heap = std::vector<uint8_t>(0x1620u);
    std::vector<uint8_t> script = std::vector<uint8_t>(0x350u);
    uintptr_t thread[2] = { 0u, reinterpret_cast<uintptr_t>(script.data()) };
    uint8_t* image = nullptr;
    vise_host_api_v1 host{};
    int asked = 0;
    vise_native_ctx_v1 last{}; // the last call

    static vise_status_t VISE_CALL Invoke(void* ctx, uint64_t, vise_native_ctx_v1* call) {
        auto& game = *static_cast<FakeScriptGame*>(ctx);
        ++game.asked;
        game.last = *call;
        game.task[0x12] = 0u;
        call->returns[0] = reinterpret_cast<uint64_t>(game.task);
        call->return_count = 1u;
        return VISE_OK;
    }

    FakeScriptGame() {
        host.size = sizeof(host);
        host.ctx = this;
        host.invoke_native = &Invoke;
        const uint64_t table = reinterpret_cast<uint64_t>(&record);
        const uint32_t shape[2] = { 1u, 8u };
        std::memcpy(heap.data() + 0x1610, &table, sizeof(table));
        std::memcpy(heap.data() + 0x1618, shape, sizeof(shape));
        // The first bytes are the game's own; then: handle = record 0 (pin) or 0 (unpin), and back.
        const uint8_t pin[] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0xD7,
                                0xC7, 0x01, 0x02, 0x00, 0x00, 0x80, 0x48, 0x83, 0xC4, 0x38, 0x5B, 0x5F, 0x5E, 0x41, 0x5C, 0x41,
                                0x5E, 0x41, 0x5F, 0xC3 };
        const uint8_t unpin[] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x39, 0x00,
                                  0x48, 0x89, 0xCE, 0xC7, 0x01, 0x00, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5F, 0x5E,
                                  0x41, 0x5C, 0x41, 0x5E, 0x41, 0x5F, 0xC3 };
        image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x04000000u, MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        for (const uint32_t rva : { 0x0381A110u, 0x0205D410u }) {
            (void)VirtualAlloc(image + rva, 0x40u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        }
        std::memcpy(image + 0x0381A110u, pin, sizeof(pin));
        std::memcpy(image + 0x0205D410u, unpin, sizeof(unpin));
    }
    ~FakeScriptGame() {
        Block()[0] = Block()[1] = 0u;
        VirtualFree(image, 0, MEM_RELEASE);
    }
    FakeScriptGame(const FakeScriptGame&) = delete;
    FakeScriptGame& operator=(const FakeScriptGame&) = delete;

    static uintptr_t* Block() {
        return reinterpret_cast<uintptr_t*>(reinterpret_cast<uint8_t**>(__readgsqword(0x58u))[_tls_index] + 0x1470u);
    }
    static bool BlockIsOurs() {
        const auto* at = reinterpret_cast<const volatile uint8_t*>(Block());
        return at >= g_fakeTitleTls && at + 16 <= g_fakeTitleTls + sizeof(g_fakeTitleTls);
    }

    // The game runs a script. Every script has the same heap address here: the game gives the place of a dead one again.
    void Run(uint32_t id, double nowSec, bool hasPed = true, bool hasObject = true) {
        std::memcpy(script.data() + 0x348, &id, sizeof(id));
        Block()[0] = reinterpret_cast<uintptr_t>(heap.data());
        Block()[1] = reinterpret_cast<uintptr_t>(thread);
        vc::rage::ped_spawn::Step(&host, { Block()[1], hasPed ? 11u : 0u, reinterpret_cast<uintptr_t>(image),
                                           hasObject ? 12u : 0u, nowSec, hasPed, hasObject });
    }
};

void TestCreationOutlivesScripts() {
    namespace ps = vc::rage::ped_spawn;
    FakeScriptGame game;
    CHECK(FakeScriptGame::BlockIsOurs());
    if (!FakeScriptGame::BlockIsOurs()) {
        return;
    }
    // Only the main script of the game asks, and only it takes the answer.
    game.Run(7u, 0.0);
    CHECK(ps::RequestObject(1u, { 1.0f, 2.0f, 3.0f }));
    game.Run(33u, 0.1);
    CHECK(game.asked == 0 && ps::PollObject() == ps::State::Waiting);
    game.Run(7u, 0.12);
    CHECK(game.asked == 1);
    game.task[0x12] = 5u;
    game.Run(33u, 0.13);
    CHECK(ps::PollObject() == ps::State::Waiting);
    game.Run(7u, 0.14);
    CHECK(ps::PollObject() == ps::State::Ready && ps::PollObject() == ps::State::Idle);

    // Without it another script asks. When that one ends, the next one must not take the answer: it asks again.
    CHECK(ps::RequestObject(1u, {}));
    game.Run(40u, 10.0);
    CHECK(game.asked == 2);
    game.task[0x12] = 5u;
    game.Run(41u, 10.1);
    game.Run(41u, 12.0);
    CHECK(game.asked == 2 && ps::PollObject() == ps::State::Waiting);
    game.Run(41u, 13.2);
    game.Run(41u, 13.3);
    CHECK(game.asked == 3 && ps::PollObject() == ps::State::Waiting);
    game.task[0x12] = 5u;
    game.Run(41u, 13.4);
    CHECK(ps::PollObject() == ps::State::Ready && !ps::Waiting());

    // A lower-ID ped-only script must not starve object creation on a higher-ID script that supports objects.
    game.Run(2u, 13.5, true, false);
    CHECK(ps::RequestObject(1u, {}));
    game.Run(2u, 13.6, true, false);
    CHECK(game.asked == 3 && ps::PollObject() == ps::State::Waiting);
    game.Run(41u, 13.7, true, true);
    CHECK(game.asked == 4);
    game.task[0x12] = 5u;
    game.Run(41u, 13.8, true, true);
    CHECK(ps::PollObject() == ps::State::Ready && !ps::Waiting());

    // A weapon does not wait for an object of the Stage. The preset is in the description, the token is last.
    CHECK(ps::RequestObject(1u, {}) && ps::RequestWeapon(0xABCD1234u, { 1.0f, 2.0f, 3.0f }) && !ps::RequestWeapon(1u, {}));
    game.Run(41u, 13.9);
    CHECK(game.asked == 6 && game.last.arg_count == 20u && game.last.args[2] == 0xABCD123400000000ull && game.last.args[19] == 12u);
    game.task[0x12] = 5u;
    const vise::NativeHandle made{ 0x55u, 0x66u };
    std::memcpy(game.task + 0x28, &made, sizeof(made));
    game.Run(41u, 14.0);
    vise::NativeHandle weapon{};
    CHECK(ps::PollWeapon(weapon) == ps::State::Ready && weapon.lo == made.lo && weapon.hi == made.hi);
    CHECK(ps::PollObject() == ps::State::Ready && !ps::Waiting());
}

// Where a weapon sits in a hand and where an arm goes, against numbers read in game.
void TestWeaponHold() {
    namespace H = s6::hold;
    namespace W = s6::world;
    const auto frameOf = [](const vise::Vec3& r) { // rotation order 2: about z, then x, then y
        const float cx = std::cos(r.x), sx = std::sin(r.x), cy = std::cos(r.y), sy = std::sin(r.y), cz = std::cos(r.z), sz = std::sin(r.z);
        return H::Frame{ { cz * cy - sz * sx * sy, sz * cy + cz * sx * sy, -cx * sy }, { -sz * cx, cz * cx, sx },
                         { cz * sy + sz * sx * cy, sz * sy - cz * sx * cy, cx * cy } };
    };
    const auto near3 = [](const vise::Vec3& a, const vise::Vec3& b, float by) { return H::Length(H::Plus(a, b, -1.0f)) <= by; };
    const int pistol = W::FindHandItem("pistol");
    const int carbine = W::FindHandItem("carbine");
    CHECK(near3(H::InPalm(pistol, false).pos, { 0.1281f, 0.0123f, -0.0451f }, 0.002f));
    CHECK(near3(H::InPalm(pistol, false).rot, { -1.2331f, 0.7299f, 0.6496f }, 0.02f));
    CHECK(near3(H::InPalm(pistol, true).pos, { 0.1281f, 0.0123f, 0.0451f }, 0.006f));
    CHECK(near3(H::InPalm(pistol, true).rot, { -1.2331f, -2.4117f, -2.4920f }, 0.02f));
    CHECK(near3(H::InPalm(carbine, false).pos, { 0.1598f, 0.0087f, -0.0608f }, 0.002f));
    CHECK(near3(H::InPalm(carbine, false).rot, { -1.3601f, 0.9570f, 0.6990f }, 0.02f));

    // Whatever the pose and the hand: the barrel points where the pose aims, upright, and the hand is an arm away.
    const vise::Vec3 shoulder{ 0.2f, 0.1f, 0.4f };
    for (int item = 1; item < W::kHandItemCount; ++item) {
        const bool longGun = H::IsLong(item);
        for (const bool left : { false, true }) {
            const H::Frame palm = frameOf(H::InPalm(item, left).rot);
            CHECK(std::fabs(palm.y.z) > 0.9f); // its side against the palm
            if (H::Item(item).kind == W::ItemKind::Melee) continue;
            CHECK(palm.x.x > 0.94f); // along the forearm
            for (const W::Pose& pose : W::kPoses) {
                if (!pose.aims) continue;
                if (longGun && left != pose.leftShoulder) continue;
                const vise::Vec3 to = H::Direction(pose, item);
                const H::Point& point = longGun && !left ? H::kOpenPoint : H::kFistPoint;
                const H::Placing guide = H::Aimed(item, left, point, shoulder, 0.5f, to);
                const H::Frame weapon = H::Turn(H::Turn(frameOf(guide.rot), H::Inverse(H::PointInHand(point, left))), palm);
                CHECK(near3(weapon.x, to, 0.01f) && weapon.z.z > 0.97f);
                CHECK(H::Length(H::Plus(guide.pos, shoulder, -1.0f)) < 0.58f);
                CHECK(longGun || H::Dot(H::Plus(guide.pos, shoulder, -1.0f), to) > 0.5f);
            }
        }
    }
    // Left is the mirror image of right: the helping hand is as far from the trigger, on the other side.
    const vise::Vec3 trigger = H::Trigger(carbine);
    const vise::Vec3 byLeft = H::Plus(H::Helping(carbine, true, H::kOpenPoint).pos, trigger, -1.0f);
    const vise::Vec3 byRight = H::Plus(H::Helping(carbine, false, H::kOpenPoint).pos, trigger, -1.0f);
    CHECK(byLeft.x > 0.2f && near3(byRight, { byLeft.x, -byLeft.y, byLeft.z }, 0.001f));
    // Against the chest: the hand with the grip and the hand that helps are where the weapon wants them.
    const H::Frame carried = H::Along(H::kCarried.x, H::kCarried.z);
    const H::Placing grip = H::Gripping(carbine, false, H::kOpenPoint, H::kCarried.trigger, carried);
    const H::Frame carries = H::Turn(H::Turn(frameOf(grip.rot), H::Inverse(H::PointInHand(H::kOpenPoint, false))),
                                     frameOf(H::InPalm(carbine, false).rot));
    CHECK(near3(carries.x, carried.x, 0.01f) && near3(carries.z, carried.z, 0.01f));
    CHECK(std::fabs(H::Length(H::Plus(grip.pos, H::kCarried.trigger, -1.0f)) - 0.081f) < 0.01f);
    // Both hands are on every long gun, in every pose. A pistol of the left hand gets help where the clip aims with the right one.
    const int aim = W::FindPose("aim");
    for (int pose = 0; pose < W::kPoseCount; ++pose) {
        const W::Pose& p = W::kPoses[static_cast<size_t>(pose)];
        for (int item = 0; item < W::kHandItemCount; ++item) {
            const H::Plan plan = H::PlanFor(pose, { item, 0 });
            CHECK((plan.arms[p.leftShoulder ? 0 : 1] == H::Arm::Helps) == H::IsLong(item));
            CHECK(plan.layer != nullptr || item == 0 || p.grips);
        }
    }
    CHECK(H::PlanFor(aim, { 0, pistol }).arms == (std::array<H::Arm, 2>{ H::Arm::Helps, H::Arm::Aims }));
    CHECK(H::PlanFor(aim, { pistol, pistol }).arms == (std::array<H::Arm, 2>{ H::Arm::Aims, H::Arm::Aims }));
}

// A movement held still, and things in the hands.
void TestActionsAndHandItems() {
    namespace W = s6::world;
    using s6::optics::PhotoJoaat32;
    MockWorld world{};
    world.npcExists = true;
    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.ctx = &world;
    host.query_capability = &MockQueryCap;
    host.invoke_native = &MockInvokeNative;
    vc::StudioCast studio;
    studio.spawner = FakeSpawner::Reset(world);
    using Cast = vc::StudioCast;
    constexpr int kMe = Cast::kCharacter;
    Cast::Env env{};
    env.dt = 0.1f;
    env.open = true;
    env.character = world.pedHandle;
    const auto run = [&](int ticks) {
        float seconds = 0.0f;
        for (int i = 0; i < ticks; ++i) seconds = (std::max)(seconds, studio.Step(&host, env));
        return seconds;
    };
    (void)run(1);
    const int dive = W::FindPose("dive_side");
    const int aim = W::FindPose("aim");
    const int crossed = W::FindPose("arms_crossed");
    const int pistol = W::FindHandItem("pistol");
    const int bat = W::FindHandItem("bat");
    CHECK(dive > 0 && aim > 0 && pistol > 0 && bat > 0 && W::FindHandItem("none") == 0 && W::FindHandItem("nope") == -1);
    for (const W::Pose& p : W::kPoses) CHECK(p.scenario == nullptr || p.clip.dict == nullptr); // one or the other

    // An action waits for its file while the old pose stays, then holds still.
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    (void)run(3);
    world.filesLoaded = false;
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    CHECK(run(3) == 0.0f && world.stillCalls == 0 && world.scenario == PhotoJoaat32("stand_armscrossed"));
    world.filesLoaded = true;
    CHECK(run(3) > 0.0f && world.stillCalls == 1 && world.scenario == 0u);
    CHECK(world.still == PhotoJoaat32("start_fwd_45") && world.stillSpeed == 0.0f);
    CHECK(run(20) == 0.0f && world.stillCalls == 1);
    CHECK(studio.SetPose(kMe, crossed) == nullptr); // and back to an ordinary pose
    (void)run(3);
    CHECK(world.still == 0u && world.scenario == PhotoJoaat32("stand_armscrossed"));
    // A file that never comes ends the wait.
    world.filesLoaded = false;
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    (void)run(60);
    CHECK(studio.TakeNotice() != nullptr && studio.Character().pose == 0 && world.scenario == 0u);
    world.filesLoaded = true;
    // The character does not hang in the air for 10 s after FreeCam. An ordinary pose stays as long as before.
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    (void)run(3);
    env.open = false;
    (void)run(28);
    CHECK(world.still != 0u);
    (void)run(5);
    CHECK(world.still == 0u && studio.Character().pose == 0);
    env.open = true;
    (void)run(1);

    // Stopped before the game reports it: it must not start later and hold the character for ever.
    world.clipReported = false;
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    (void)run(2);
    CHECK(world.still != 0u && studio.SetPose(kMe, 0) == nullptr);
    (void)run(2);
    CHECK(world.still == 0u);
    world.clipReported = true;

    // Two weapons, one creation at a time, each on its own hand. The fingers close.
    CHECK(studio.SetHand(kMe, 2, pistol) != nullptr && studio.SetHand(kMe, Cast::kRight, W::kHandItemCount) != nullptr);
    CHECK(studio.SetHand(kMe, Cast::kRight, pistol) == nullptr && studio.SetHand(kMe, Cast::kLeft, pistol) == nullptr);
    (void)run(1);
    CHECK(FakeArmory::requests == 1);
    (void)run(5);
    CHECK(world.props.size() == 2u && world.attached[world.props[0].handle.lo].bone == 386 &&
          world.attached[world.props[1].handle.lo].bone == 161);
    CHECK(world.armGoesTo.empty() && world.ownWeaponsHidden == (std::set<int32_t>{ 0, 9, 10 })); // arms down, own weapons away
    CHECK(world.props[0].model == PhotoJoaat32("weaponpreset_pistol_polymer_standard") && !world.props[0].solid);
    CHECK(world.grip == PhotoJoaat32("fist") && world.gripCalls == 1);
    CHECK(run(10) == 0.0f && FakeArmory::requests == 2);
    // A new pose opens the hands: closed again. A pose that grips needs no help.
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    (void)run(5);
    CHECK(world.still == PhotoJoaat32("start_fwd_45") && world.grip != 0u);
    // In a dive each arm goes to a guide of its own that nobody sees, and the eyes follow the guns. Also while time is held.
    const auto guideOf = [&](int32_t arm) {
        const auto it = std::find_if(world.props.begin(), world.props.end(),
                                     [&](const MockWorld::Prop& p) { return p.handle.lo == world.armGoesTo[arm]; });
        return it != world.props.end() && !it->visible && !it->solid ? it->handle.lo : 0u;
    };
    (void)run(5);
    CHECK(world.props.size() == 4u && guideOf(4) != 0u && guideOf(3) != 0u && guideOf(4) != guideOf(3));
    CHECK(world.attached[guideOf(4)].to == world.pedHandle.lo && world.attached[guideOf(4)].bone == -1);
    CHECK(world.lastLookAtTaskDesc.pos[0] > 19.0f && std::fabs(world.lastLookAtTaskDesc.pos[1]) < 0.1f); // to the right
    env.running = false;
    world.armGoesTo.clear();
    (void)run(1);
    CHECK(world.armGoesTo.size() == 2u);
    env.running = true;
    // Two pistols, two arms. With one, the clip has both hands on it and needs no help.
    CHECK(studio.SetPose(kMe, aim) == nullptr);
    (void)run(5);
    CHECK(world.still == PhotoJoaat32("aim_def_front") && world.grip == PhotoJoaat32("fist") && guideOf(4) != 0u && guideOf(3) != 0u);
    CHECK(studio.SetHand(kMe, Cast::kLeft, 0) == nullptr);
    (void)run(5);
    world.armGoesTo.clear();
    (void)run(1);
    CHECK(world.grip == 0u && world.props.size() == 1u && world.armGoesTo.empty());
    // Another item takes the place of the first, and nothing stays behind.
    CHECK(studio.SetHand(kMe, Cast::kRight, bat) == nullptr);
    (void)run(5);
    CHECK(world.props.size() == 1u && world.props[0].model == PhotoJoaat32("weaponpreset_melee_bat_wood"));

    // A long gun takes both hands, from any side and in any pose.
    const int carbine = W::FindHandItem("carbine");
    CHECK(studio.SetHand(kMe, Cast::kLeft, carbine) == nullptr);
    CHECK((studio.Character().hands == std::array<int, 2>{ carbine, 0 }));
    CHECK(studio.SetHand(kMe, Cast::kLeft, pistol) != nullptr && studio.Character().hands[1] == 0);
    const int stills = world.stillCalls;
    (void)run(8);
    CHECK(world.stillCalls == stills + 1 && world.grip == 0u); // the same pose starts again, with the clip for a long gun
    CHECK(world.props.size() == 2u && world.attached[guideOf(3)].to == world.props[0].handle.lo && !world.armGoesTo.contains(4));
    CHECK(studio.SetPose(kMe, crossed) == nullptr);
    (void)run(8);
    CHECK(world.grip == PhotoJoaat32("hb_idle_def") && world.stillFilter == PhotoJoaat32("BothArms_filter") && guideOf(3) != 0u && guideOf(4) != 0u);
    CHECK(world.attached[guideOf(4)].to == world.pedHandle.lo && world.attached[guideOf(4)].bone == 3); // the chest
    // The scenario would open the fingers: its movement plays as a clip, for the body that has one.
    CHECK(world.scenario == 0u && world.still == PhotoJoaat32("base") && world.stillSpeed == 1.0f &&
          world.stillDict == PhotoJoaat32("ambient@scenarios@stand@armscrossed@male_a@average@base"));
    world.missingDict = PhotoJoaat32("ambient@scenarios@stand@stretch@male_a@average@base");
    CHECK(studio.SetPose(kMe, W::FindPose("stretch")) == nullptr);
    (void)run(8);
    CHECK(world.stillDict == PhotoJoaat32("ambient@scenarios@stand@stretch@female_a@average@base") && world.grip != 0u);
    CHECK(studio.SetHand(kMe, Cast::kRight, 0) == nullptr); // empty hands: the scenario again
    (void)run(5);
    CHECK(world.still == 0u && world.grip == 0u && world.scenario == PhotoJoaat32("stand_stretch"));
    CHECK(studio.SetHand(kMe, Cast::kRight, carbine) == nullptr); // and the clip as soon as they hold something
    (void)run(8);
    CHECK(world.still == PhotoJoaat32("base") && world.scenario == 0u && world.grip != 0u);
    CHECK(studio.SetPose(kMe, dive) == nullptr);
    (void)run(12);
    CHECK(world.grip == PhotoJoaat32("aim_def_front") && world.props.size() == 3u && guideOf(4) != 0u && guideOf(3) != 0u);
    CHECK(world.attached[world.props[0].handle.lo].bone == 386);
    CHECK(studio.SetPose(kMe, W::FindPose("dive_wide")) == nullptr); // there she shoots from the left shoulder
    (void)run(12);
    CHECK(world.attached[world.props[0].handle.lo].bone == 161 && world.attached[guideOf(4)].to == world.props[0].handle.lo &&
          world.attached[guideOf(3)].to == world.pedHandle.lo && world.props.size() == 3u);
    CHECK(studio.SetHand(kMe, Cast::kRight, pistol) == nullptr); // and one hand is free again
    (void)run(8);
    CHECK(world.grip == PhotoJoaat32("fist") && world.stillFilter == 0u && world.props.size() == 2u);
    CHECK(studio.SetHand(kMe, Cast::kRight, 0) == nullptr && studio.SetPose(kMe, 0) == nullptr);
    (void)run(3);
    CHECK(world.props.empty() && world.grip == 0u && world.ownWeaponsHidden.empty());
    // No guide, no weapon: an arm that is not guided would hold it wrong.
    CHECK(studio.SetPose(kMe, dive) == nullptr && studio.SetHand(kMe, Cast::kRight, pistol) == nullptr);
    (void)run(1);
    FakeArmory::answersLeft = 1;
    (void)run(120);
    CHECK(studio.TakeNotice() != nullptr && studio.Character().hands[0] == 0);
    FakeArmory::answersLeft = -1;
    CHECK(studio.SetPose(kMe, 0) == nullptr);
    (void)run(3);
    CHECK(world.props.empty());

    // Someone who leaves takes the weapon along, also one that the game still makes.
    Cast::Actor ped{};
    ped.model = vise::game::model_hash64("a_ped_00");
    ped.modelName = "a_ped_00";
    ped.pos = { 1.0f, 2.0f, world.groundZResult + 1.0f };
    ped.hands = { pistol, 0 };
    CHECK(studio.Add(ped) == nullptr);
    (void)run(6);
    CHECK(studio.Cast().size() == 1u && world.props.size() == 1u && studio.Cast()[0].modelName == "a_ped_00");
    CHECK(studio.CopyToEveryone(0) == nullptr && studio.Character().hands == ped.hands);
    (void)run(4);
    CHECK(world.props.size() == 2u);
    CHECK(studio.Remove(0) == nullptr);
    (void)run(1);
    CHECK(world.props.size() == 1u);
    CHECK(studio.Add(ped) == nullptr);
    FakeArmory::answers = false;
    (void)run(5);
    CHECK(FakeArmory::preset != 0u && studio.Remove(0) == nullptr);
    (void)run(2);
    FakeArmory::answers = true;
    (void)run(2);
    CHECK(world.props.size() == 1u && FakeArmory::preset == 0u);
    CHECK(world.grip != 0u && world.still == 0u);
    env.cutscene = true;
    (void)run(1);
    CHECK(world.props.empty() && studio.Character().hands[0] == 0);
    CHECK(world.grip == 0u); // the fingers do not stay closed on nothing
    env.cutscene = false;
    (void)run(1);
    // No answer: the hand is empty again and says why. The late weapon goes away.
    FakeArmory::answers = false;
    CHECK(studio.SetHand(kMe, Cast::kRight, bat) == nullptr);
    (void)run(110);
    CHECK(studio.TakeNotice() != nullptr && studio.Character().hands[0] == 0);
    FakeArmory::answers = true;
    (void)run(2);
    CHECK(world.props.empty());
    // A name that is not a person is refused before the game loads it.
    ped.model = 0x77u;
    ped.modelName = "a_car";
    CHECK(studio.Add(ped) == nullptr);
    (void)run(1);
    CHECK(studio.Cast().empty() && studio.TakeNotice() != nullptr);
    CHECK(W::IsModelName("s_m_x_aa_clubdj_00") && !W::IsModelName("") && !W::IsModelName("A b") && !W::IsModelName("../x"));
}

int g_fakeViseCalls = 0;
int g_photoTicks = 0;
const vise_host_api_v1* g_photoTickHost = nullptr;

void FakeViseDetour(void* /*scriptThread*/) { ++g_fakeViseCalls; }

// Under VISE, native Photo Mode freezes the frame number, so VISE stops ticking while the interpreter
// keeps running. Ends with ShutdownForProcessExit, which is final: keep this test last.
void TestNativePhotoModeUnderVise() {
    namespace pc = vc::rage::photo_cam;
    namespace fold = vc::rage::time_fold;

    const auto* const slot0 = reinterpret_cast<const uint8_t*>(
        reinterpret_cast<const uintptr_t*>(__readgsqword(0x58u))[0]);
    const uint8_t* const tlsEnd = const_cast<const uint8_t*>(g_fakeTitleTls) + sizeof(g_fakeTitleTls);
    CHECK(_tls_index == 0u);
    CHECK(slot0 + 0x1454u + sizeof(uint32_t) <= tlsEnd);
    uint32_t titleTid = 0u;
    std::memcpy(&titleTid, slot0 + 0x1454u, sizeof(titleTid));
    CHECK(titleTid != 0xFFFFFFFFu);

    // Never freed: the runtime's static InlineHook reads the entry again when the process exits.
    FakePhotoImage& img = *new FakePhotoImage;
    void* const originalSlot = img.Slot();
    img.SetRenderedDir(img.dir);

    for (const uint32_t rva : { fold::kGreatestWinsRva, fold::kAppliedScaleRva }) {
        (void)VirtualAlloc(img.base + rva, 8u, MEM_COMMIT, PAGE_READWRITE);
    }
    (void)VirtualAlloc(img.base + fold::kSetterRva, 8u, MEM_COMMIT, PAGE_READWRITE);
    std::memcpy(img.base + fold::kSetterRva, fold::kSetterCode.data(), fold::kSetterCode.size());

    // The interpreter entry as VISE leaves it: jmp [rip+0] to its own detour, then NOPs.
    uint8_t* const entry = img.base + vc::rage::kScriptTickRva;
    (void)VirtualAlloc(entry, vc::rage::kScriptTickPatchLen, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    const uint8_t jmp[6] = { 0xFFu, 0x25u, 0u, 0u, 0u, 0u };
    const auto viseDetour = reinterpret_cast<uint64_t>(&FakeViseDetour);
    std::memset(entry, 0x90, vc::rage::kScriptTickPatchLen);
    std::memcpy(entry, jmp, sizeof(jmp));
    std::memcpy(entry + sizeof(jmp), &viseDetour, sizeof(viseDetour));
    FlushInstructionCache(GetCurrentProcess(), entry, vc::rage::kScriptTickPatchLen);
    const auto jumpTarget = [entry] {
        uint64_t target = 0u;
        std::memcpy(&target, entry + 6u, sizeof(target));
        return target;
    };

    // PE header page: one RUNTIME_FUNCTION naming one native stub (see TestPdataStubExtractor).
    constexpr uint32_t kPdataRva = 0x800u;
    constexpr uint32_t kStubRva = 0x900u;
    (void)VirtualAlloc(img.base, 4096u, MEM_COMMIT, PAGE_READWRITE);
    const uint8_t stub[] = { 0x83u, 0x79u, 0x10u, 0x00u, 0x78u, 0x08u };
    std::memcpy(img.base + kStubRva, stub, sizeof(stub));
    img.base[kStubRva + 14u] = 0x48u;
    img.base[kStubRva + 15u] = 0xB9u;
    const uint64_t nativeHash = 0x99BABF1DDA091077ULL;
    std::memcpy(img.base + kStubRva + 16u, &nativeHash, sizeof(nativeHash));
    const IMAGE_RUNTIME_FUNCTION_ENTRY pdata{ kStubRva, kStubRva + 32u, 0u };
    std::memcpy(img.base + kPdataRva, &pdata, sizeof(pdata));

    IMAGE_NT_HEADERS64 nt{};
    nt.Signature = IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.TimeDateStamp = vc::rage::kExpectedCoffTimestamp;
    nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
    nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt.OptionalHeader.SizeOfImage = vc::rage::kExpectedImageSize;
    nt.OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
    nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION] = { kPdataRva, sizeof(pdata) };
    IMAGE_DOS_HEADER dos{};
    dos.e_lfanew = 0x80;
    std::memcpy(img.base + dos.e_lfanew, &nt, sizeof(nt));
    std::memcpy(img.base, &dos, sizeof(dos));
    MemoryBarrier();
    // "MZ" goes in last: a scan thread may already be polling, and nothing matches without it.
    *reinterpret_cast<volatile uint16_t*>(img.base) = IMAGE_DOS_SIGNATURE;

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.register_tick = [](void*, vise_tick_fn, void*, vise_handle_t* out) -> vise_status_t {
        *out = { 1u, 1u };
        return VISE_OK;
    };
    host.unregister_tick = [](void*, vise_handle_t) -> vise_status_t { return VISE_OK; };
    host.invoke_native = [](void*, uint64_t, vise_native_ctx_v1*) -> vise_status_t { return VISE_ERR_NOT_FOUND; };
    vise_plugin_info_v1 info{};
    CHECK(vise_plugin_init(&host, &info) == VISE_OK);
    vc::IGameBackend& backend = vc::DetectRuntime();
    CHECK(std::string(backend.Name()) == "VISE");
    backend.Start([](const vise_host_api_v1* h, float) {
        g_photoTickHost = h;
        ++g_photoTicks;
    });

    const ULONGLONG attachDeadline = GetTickCount64() + 10000u;
    vc::rage::RuntimeStatus st = vc::rage::GetStatus();
    while (st.state != vc::rage::RuntimeStatus::State::Attached &&
           st.state != vc::rage::RuntimeStatus::State::Failed && GetTickCount64() < attachDeadline) {
        Sleep(10);
        st = vc::rage::GetStatus();
    }
    CHECK(st.hookInstalled);
    CHECK(st.statusText.find("chained") != std::string::npos);
    CHECK(pc::Installed());
    CHECK(jumpTarget() != viseDetour);

    // Frozen frame: the interpreter keeps being called, VISE sends nothing.
    uint8_t scriptThread[0x58]{};
    int entryCalls = 0;
    const auto runFrames = [&](DWORD ms, int stopAtTicks) {
        const ULONGLONG deadline = GetTickCount64() + ms;
        while (GetTickCount64() < deadline && g_photoTicks < stopAtTicks) {
            reinterpret_cast<void (*)(void*)>(entry)(scriptThread);
            ++entryCalls;
            Sleep(1);
        }
    };
    runFrames(500u, 3);
    CHECK(g_photoTicks >= 3);
    CHECK(g_photoTickHost != nullptr && g_photoTickHost != &host);
    st = backend.Status();
    CHECK(st.hookInstalled && st.statusText.starts_with("VISE + own script hook (") &&
          st.statusText.find("(0 own ticks)") == std::string::npos);
    CHECK(entryCalls > 0 && g_fakeViseCalls == entryCalls);

    img.EngineFrame();
    CHECK(pc::IsLive());
    pc::Pose pose{};
    pose.fovDeg = 23.0f;
    pc::Publish(pose);
    img.EngineFrame();
    CHECK(Near(img.PostF(pc::kFrameOffFov), 23.0f) && Near(img.NativeF(pc::kFrameOffFov), 42.0f));

    vise_plugin_shutdown(&host);
    const int ticksAtShutdown = g_photoTicks;
    runFrames(100u, ticksAtShutdown + 1);
    CHECK(g_photoTicks == ticksAtShutdown);
    CHECK(g_fakeViseCalls == entryCalls);
    img.EngineFrame();
    CHECK(Near(img.PostF(pc::kFrameOffFov), 42.0f));

    // Also stops the bootstrap thread if it never attached.
    vc::rage::ShutdownForProcessExit();
    CHECK(jumpTarget() == viseDetour);
    CHECK(img.Slot() == originalSlot);
    fold::Uninstall();
}

} // namespace

int main() {
    TestRuntimeDetection();
    TestTickArbiter();
    TestKeyNames();
    TestMenuNavTracker();
    TestStickCurve();
    TestPadFeelAndDjiLayout();
    TestRageBasisAndFlight();
    TestPeHeaderInspector();
    TestPdataStubExtractor();
    TestScriptTickSchedulerAndPin();
    TestFaultGuard();
    TestInlineHookChaining();
    TestRageCamSession();
    TestFrameSkip();
    TestStudioCast();
    TestWeaponHold();
    TestActionsAndHandItems();
    TestRealBoxWalls();
    TestMaterial();
    TestShadowLight();
    TestStageInCutscene();
    TestPoseInHeldTime();
    TestHeadlights();
    TestSceneHeadlightsPersistence();
    TestPedTaskMemory();
    TestCreationOutlivesScripts();
    TestClosestPedAndStudioLightAbis();
    TestNativePhotoModeSupport();
    TestPhotoCamPoseEncoding();
    TestPhotoCamHook();
    TestSessionDrivesNativePhotoCam();
    TestCastLivesInPhotoMode();
    TestLookAtCamera();
    TestStageInSession();
    TestSessionReleasesWhenGameRefusesScriptedCam();
    TestCutscenePhotoModeAndFilters();
    TestWeatherAndTimeOfDay();
    TestCutscenePauseBeatsGreatestWins();
    TestPipeViewportOnScaledDesktop();
    TestKeybinds();
    TestGameKeyMigration();
    TestDrawerState();
    TestWaypointsPersistence();
    TestConfig();
    TestNativePhotoModeUnderVise();  // last: ends with the process-exit teardown
    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    const int s6Failures = shuttersix::tests::RunShutterSixUnitTests();
    return g_failures + s6Failures + shuttersix::tests::RunStageTests();
}
