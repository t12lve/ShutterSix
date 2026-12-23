// SPDX-License-Identifier: GPL-3.0-or-later
#include "freecam.h"

#include "backend.h"
#include "hotsample.h"
#include "input.h"
#include "ipc/ipc_channel.h"
#include "optics/focal_math.h"
#include "optics/photo_studio_presets.h"
#include "rage/photo_cam.h"
#include "rage/time_fold.h"
#include "ui/rangefinder_ui.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace vc::FreeCam {

namespace {

enum class CmdType : uint8_t {
    Toggle,
    SetActive,
    ResetToPlayer,
    TeleportPlayerHere,
    JumpToWaypoint,
    TeleportToWaypoint,
    RecallSlot,
    RepositionPlayer,
    SetSpeed,
    SetFov,
    SetRoll,
    SetNearClip,
    SetCameraPose,
    ApplyFreeze,
};

struct Command {
    CmdType type = CmdType::Toggle;
    bool flag = false;
    float value = 0.0f;
    float vec[4]{};
    Waypoint wp{};
    CameraSlot slot{};
};

std::filesystem::path g_moduleDir;
std::filesystem::path g_waypointsPath;
std::vector<Waypoint> g_waypoints;
int g_activeWaypointIdx = -1;
bool g_autoCycle = false;
float g_autoCycleIntervalSec = 5.0f;
float g_autoCycleElapsedSec = 0.0f;
bool g_hideMenuDuringTour = true;

std::mutex g_mailboxMutex;
Config g_sharedCfg{};
SessionControls g_controls{};
bool g_cutsceneAutoPauseOwned = false;
std::array<CameraSlot, kNumCameraSlots> g_slots{};
float g_heldMove[3]{};
bool g_heldLevelFlight = false;
float g_heldSpeedMul = 1.0f;
CamInput g_pendingDeltas{};
CamInput g_lastInput{};
std::vector<Command> g_pendingCmds;
SessionSnapshot g_snapshot{};

s6::paths::PathManager g_paths;
bool g_pathPlaying = false;
size_t g_activePathIdx = 0;
double g_pathTimeSec = 0.0;
bool g_pathScrubbed = false; // one scrubbed pose waits for the script thread

s6::lights::LightRig g_activeRig{};

s6::ipc::IpcChannel g_ipc;
s6::ipc::ShutterSixIpcBlock g_localIpc{};
std::mutex g_ipcPatchMutex;
std::vector<std::function<void(s6::ipc::ShutterSixIpcBlock&)>> g_pendingIpcPatches;
s6::ipc::ShutterSixIpcBlock g_cachedIpcSnapshot{};
std::atomic<bool> g_mcpBridgeActive{ false };
std::atomic<bool> g_mcpClientActiveNow{ false };
std::atomic<uint64_t> g_mcpLastClientTickMs{ 0u };
constexpr uint64_t kMcpClientHoldMs = 45000u;
uint64_t g_asiHeartbeat = 0;
uint64_t g_lastSeenPipeHeartbeat = 0;
ULONGLONG g_lastPipeBeatTick = 0;
std::atomic<uint64_t> g_lastScriptTickMs{ 0 };
std::atomic<bool> g_shutterRequested{ false };
std::atomic<bool> g_pipeClosedDrawer{ false };
std::atomic<bool> g_pipeToggledTelemetry{ false };
std::atomic<bool> g_keyCaptureLocal{ false };
std::atomic<bool> g_keyCapturePipe{ false };
std::atomic<bool> g_loggedFirstTick{ false };
std::atomic<uint64_t> g_pipeGameHwnd{ 0u };
bool g_lastSentDrawerOpen = false;
bool g_haveSentDrawerOpen = false;

std::mutex g_logMutex;
std::filesystem::path g_logPath;

struct PendingToast {
    bool valid = false;
    uint8_t tone = 1u;
    char label[24]{};
    char value[40]{};
};
PendingToast g_pendingToast{};
uint32_t g_localToastSeq = 0u;

void InitLogFile(const std::filesystem::path& dataDir) noexcept {
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::error_code ec;
    std::filesystem::create_directories(dataDir, ec);
    g_logPath = dataDir / L"ShutterSix.log";
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, g_logPath.c_str(), L"w") == 0 && fp) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(fp, "[%02u:%02u:%02u.%03u] ShutterSix log initialized\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        std::fflush(fp);
        std::fclose(fp);
    }
}

RageCamSession g_scriptSession;
IGameBackend* g_backend = nullptr;

void MergeLiveOverrides(Config& dst, const Config& incoming) {
    dst = incoming;
}

void PushCommand(Command cmd) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_pendingCmds.push_back(std::move(cmd));
}

void VISE_CALL OnScriptTick(const vise_host_api_v1* host, float dtSeconds) {
    g_lastScriptTickMs.store(GetTickCount64(), std::memory_order_release);
    if (!g_loggedFirstTick.exchange(true, std::memory_order_acq_rel)) {
        LogEvent("First script tick received (dt=%.4f) photoCamHook=%d runtime=%s status=\"%s\"",
                 static_cast<double>(dtSeconds), rage::photo_cam::Installed() ? 1 : 0,
                 g_backend->Name(), g_backend->Status().statusText.c_str());
    }
    // Under VISE the first tick can come from VISE, before our own hook is in: log the first change of source too.
    static const vise_host_api_v1* const firstHost = host;
    static bool loggedSourceChange = false;
    if (host != firstHost && !loggedSourceChange) {
        loggedSourceChange = true;
        LogEvent("Script tick source changed photoCamHook=%d status=\"%s\"",
                 rage::photo_cam::Installed() ? 1 : 0, g_backend->Status().statusText.c_str());
    }
    Config cfg{};
    CamInput in{};
    SessionControls ctrls{};
    std::vector<Command> cmds;
    const SessionSnapshot snapBefore = g_scriptSession.Snapshot();
    const bool activeBefore = snapBefore.active;
    // Read before this tick writes anything: this is what the game used since the previous tick.
    const bool greatestWinsBefore = rage::time_fold::GreatestWins();
    const float appliedBefore = rage::time_fold::AppliedScale();
    const bool cutsceneBefore = snapBefore.cutscenePlaying;
    bool toggled = false;
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        cfg = g_sharedCfg;
        ctrls = g_controls;
        g_controls.pendingFrameSkips = 0;
        g_pathScrubbed = false;
        in = g_pendingDeltas;
        g_pendingDeltas = {};
        in.move[0] = g_heldMove[0];
        in.move[1] = g_heldMove[1];
        in.move[2] = g_heldMove[2];
        in.speedMul = g_heldSpeedMul;
        in.levelFlight = g_heldLevelFlight;
        cmds.swap(g_pendingCmds);
    }

    for (const Command& cmd : cmds) {
        switch (cmd.type) {
            case CmdType::Toggle: {
                toggled = true;
                const bool wasActive = g_scriptSession.Snapshot().active;
                g_scriptSession.Toggle(host, cfg);
                const SessionSnapshot after = g_scriptSession.Snapshot();
                const rage::photo_cam::Stats ps = rage::photo_cam::GetStats();
                LogEvent("Cmd Toggle: %d->%d cam=%d exists=%d active=%d render=%d type=%s cutscene=%d autoPause=%d pauseFlags=0x%X photoLive=%d photoSlotOk=%d photoCalls=%llu/%llu camHash=0x%08X status=\"%s\"",
                         wasActive ? 1 : 0, after.active ? 1 : 0,
                         after.camHandle, after.camExists ? 1 : 0,
                         after.camIsActive ? 1 : 0, after.camIsRendering ? 1 : 0,
                         after.camType.c_str(), after.cutscenePlaying ? 1 : 0,
                         after.cutsceneAutoPaused ? 1 : 0, after.pauseStateFlags,
                         ps.live ? 1 : 0, ps.slotIntact ? 1 : 0,
                         static_cast<unsigned long long>(ps.liveCalls),
                         static_cast<unsigned long long>(ps.totalCalls),
                         ps.lastCamClassHash, after.lastStatus.c_str());
                break;
            }
            case CmdType::SetActive:
                if (cmd.flag) {
                    (void)g_scriptSession.Activate(host, cfg);
                } else {
                    g_scriptSession.Deactivate(host, cfg);
                }
                break;
            case CmdType::ResetToPlayer:
                g_scriptSession.ResetToPlayer(host, cfg);
                break;
            case CmdType::TeleportPlayerHere: {
                const SessionSnapshot cur = g_scriptSession.Snapshot();
                g_scriptSession.BeginTeleport(
                    host, cfg, cur.cam.pos[0], cur.cam.pos[1], cur.cam.pos[2], cur.cam.yaw, cmd.flag);
                break;
            }
            case CmdType::JumpToWaypoint:
                g_scriptSession.JumpToWaypoint(host, cfg, cmd.wp);
                break;
            case CmdType::TeleportToWaypoint:
                g_scriptSession.BeginTeleport(
                    host, cfg, cmd.wp.x, cmd.wp.y, cmd.wp.z, cmd.wp.yaw, cmd.flag);
                break;
            case CmdType::RecallSlot:
                g_scriptSession.RecallSlot(host, cfg, cmd.slot);
                break;
            case CmdType::RepositionPlayer:
                g_scriptSession.RepositionPlayer(host, cmd.vec[0], cmd.vec[1], cmd.vec[2], cmd.vec[3]);
                break;
            case CmdType::SetSpeed:
                g_scriptSession.SetSpeed(cmd.value);
                break;
            case CmdType::SetFov:
                g_scriptSession.SetFov(host, cfg, cmd.value);
                break;
            case CmdType::SetRoll:
                g_scriptSession.SetRoll(host, cmd.value);
                break;
            case CmdType::SetNearClip:
                g_scriptSession.SetNearClip(host, cmd.value);
                break;
            case CmdType::SetCameraPose:
                (void)g_scriptSession.SetPose(
                    host, cfg,
                    cmd.slot.pos[0], cmd.slot.pos[1], cmd.slot.pos[2],
                    cmd.slot.pitch, cmd.slot.yaw, cmd.slot.roll,
                    cmd.slot.vFovDeg, cmd.slot.nearClip, cmd.flag);
                break;
            case CmdType::ApplyFreeze:
                g_scriptSession.ApplyFreezeSetting(host, cmd.flag);
                break;
        }
    }

    // Sync cutscene auto-pause & cleanup between RageCamSession and g_controls before ticking.
    {
        const SessionSnapshot afterCmd = g_scriptSession.Snapshot();
        if (!activeBefore && afterCmd.active && afterCmd.cutsceneAutoPaused && !ctrls.timePaused) {
            ctrls.timePaused = true;
            std::lock_guard<std::mutex> lock(g_mailboxMutex);
            g_controls.timePaused = true;
            g_cutsceneAutoPauseOwned = true;
        } else if (activeBefore && !afterCmd.active) {
            std::lock_guard<std::mutex> lock(g_mailboxMutex);
            if (g_cutsceneAutoPauseOwned) {
                g_cutsceneAutoPauseOwned = false;
                g_controls.timePaused = false;
                ctrls.timePaused = false;
            }
            if (cutsceneBefore && g_controls.photoFilterIndex != 0) {
                g_controls.photoFilterIndex = 0;
                ctrls.photoFilterIndex = 0;
            }
        }
    }

    g_scriptSession.Tick(host, in, cfg, ctrls, dtSeconds);
    const SessionSnapshot updated = g_scriptSession.Snapshot();
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        // Also handle auto-release inside Tick() (e.g. cutscene refused scripted cam or native Photo Mode closed).
        if (activeBefore && !updated.active) {
            if (g_cutsceneAutoPauseOwned) {
                g_cutsceneAutoPauseOwned = false;
                g_controls.timePaused = false;
            }
            if (cutsceneBefore && g_controls.photoFilterIndex != 0) {
                g_controls.photoFilterIndex = 0;
            }
        }
        g_snapshot = updated;
    }

    if (updated.timePaused != snapBefore.timePaused) {
        LogEvent("Time %s cutscene=%d foldKnown=%d before: greatestWins=%d appliedScale=%.4f",
                 updated.timePaused ? "HELD" : "RELEASED", updated.cutscenePlaying ? 1 : 0,
                 rage::time_fold::Installed() ? 1 : 0, greatestWinsBefore ? 1 : 0, appliedBefore);
    }
    // In a cutscene the hold is a time scale: check after a few ticks that the game really keeps it.
    static int cutsceneHoldTicks = 0;
    cutsceneHoldTicks = (snapBefore.timePaused && cutsceneBefore) ? cutsceneHoldTicks + 1 : 0;
    if (cutsceneHoldTicks == 10) {
        LogEvent("Cutscene hold check: foldKnown=%d greatestWins=%d appliedScale=%.4f",
                 rage::time_fold::Installed() ? 1 : 0, greatestWinsBefore ? 1 : 0, appliedBefore);
        if (appliedBefore > 0.01f) {
            PushIpcToast("PAUSE", "REFUSED BY GAME", 0u);
        }
    }

    // Same for the sky: a few ticks after a change, log what the game shows (native Photo Mode included).
    const std::array<float, 4> skyAsked = {
        static_cast<float>(ctrls.weatherIndex), ctrls.overrideTimeOfDay ? 1.0f : 0.0f, ctrls.timeCycleSpeed,
        ctrls.timeCycleSpeed > 0.0f ? 0.0f : ctrls.timeOfDayHours,
    };
    static std::array<float, 4> skyBefore = skyAsked;
    static int skyTicks = -1;
    if (skyAsked != skyBefore) {
        skyBefore = skyAsked;
        skyTicks = 0;
    }
    if (skyTicks >= 0 && ++skyTicks > 10) {
        skyTicks = -1;
        const SkyReadback sky = ReadSky(host);
        LogEvent("Sky check: asked time=%.2f held=%d cycle=%.2f weather=%s, game clock=%.2f sky=%.3f type=0x%08X "
                 "sunrise=%.2f sunset=%.2f photoLive=%d pauseFlags=0x%X",
                 ctrls.timeOfDayHours, ctrls.overrideTimeOfDay ? 1 : 0, ctrls.timeCycleSpeed,
                 s6::world::WeatherId(ctrls.weatherIndex), updated.clockHours, sky.skyFraction, sky.weatherType,
                 updated.sunriseHours, updated.sunsetHours, updated.photoModeLive ? 1 : 0, updated.pauseStateFlags);
    }

    // Announce what the camera really did, not what the key asked for.
    if (updated.active != activeBefore) {
        const bool refused = !updated.active && !toggled && (updated.nativePaused || updated.cutscenePlaying);
        LogEvent("FreeCam %s type=%s render=%d cutscene=%d autoPause=%d pauseFlags=0x%X status=\"%s\"",
                 updated.active ? "ON" : "OFF", updated.camType.c_str(), updated.camIsRendering ? 1 : 0,
                 updated.cutscenePlaying ? 1 : 0, updated.cutsceneAutoPaused ? 1 : 0,
                 updated.pauseStateFlags, updated.lastStatus.c_str());
        const char* onLabel = (updated.camType == "PHOTO_MODE")
            ? "PHOTO MODE"
            : (updated.cutscenePlaying
                   ? (updated.cutsceneAutoPaused ? "CUTSCENE PAUSED" : "CUTSCENE")
                   : "ON");
        const char* offLabel = refused
            ? (updated.cutscenePlaying ? "CUTSCENE LOCKED" : "NO CAMERA ACCESS")
            : "OFF";
        PushIpcToast("FREECAM", updated.active ? onLabel : offLabel, updated.active ? 1u : 0u);
    } else if (toggled && !updated.active) {
        PushIpcToast("FREECAM", "UNAVAILABLE", 0u);
    }
}

} // namespace

void Initialize(const std::filesystem::path& moduleDir, const Config& cfg) {
    g_moduleDir = moduleDir;
    InitLogFile(moduleDir);
    g_waypointsPath = GetWaypointsPath(moduleDir);
    g_waypoints = LoadWaypoints(g_waypointsPath);
    g_activeWaypointIdx = g_waypoints.empty() ? -1 : 0;

    // Load persisted ShutterSix paths and light rigs if present.
    std::vector<s6::paths::CameraPath> loadedPaths;
    if (s6::paths::LoadPathsJson(s6::paths::GetDefaultPathsJsonPath(), loadedPaths) && !loadedPaths.empty()) {
        g_paths.GetPathsMutable() = std::move(loadedPaths);
    }
    std::vector<s6::lights::LightRig> loadedRigs;
    if (s6::lights::LoadRigsJson(s6::lights::GetDefaultRigsJsonPath(), loadedRigs) && !loadedRigs.empty()) {
        g_activeRig = std::move(loadedRigs[0]);
    }

    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_sharedCfg = cfg;
        g_slots = cfg.cameraSlots;
        g_controls.nearClip = cfg.nearClipDefault;
        g_controls.foliageLodPersist = cfg.foliageLodPersist;
        g_controls.nativeDofDisabled = cfg.disableNativeDof;
        g_controls.removeLetterbox = cfg.removeLetterbox;
        g_controls.cutsceneAutoPause = cfg.cutsceneAutoPause;
        g_controls.activeRig = g_activeRig;
        g_snapshot.cam = MakeInitialCamState(cfg);
    }

    (void)g_ipc.Open(true);

    g_backend = &DetectRuntime();
    g_backend->Start(&OnScriptTick);
    const auto rt = g_backend->Status();
    LogEvent("FreeCam::Initialize runtime=%s state=%d natives=%u status=\"%s\"",
             g_backend->Name(), static_cast<int>(rt.state), rt.nativeCount, rt.statusText.c_str());
}

void OnConfigReloaded(const Config& cfg) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    MergeLiveOverrides(g_sharedCfg, cfg);
    g_controls.nearClip = cfg.nearClipDefault;
    g_controls.foliageLodPersist = cfg.foliageLodPersist;
    g_controls.nativeDofDisabled = cfg.disableNativeDof;
    g_controls.removeLetterbox = cfg.removeLetterbox;
    g_controls.cutsceneAutoPause = cfg.cutsceneAutoPause;
}

void TickRender(const Config& cfg, float dt, bool focused, bool textInputActive) {
    const CamInput in = Input::Poll(cfg, dt, focused, textInputActive);

    bool snapActive = false;
    bool snapTeleportHere = false;
    bool snapGround = true;

    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_lastInput = in;
        g_heldMove[0] = in.move[0];
        g_heldMove[1] = in.move[1];
        g_heldMove[2] = in.move[2];
        g_heldSpeedMul = in.speedMul;
        g_heldLevelFlight = in.levelFlight;

        g_pendingDeltas.lookDeg[0] += in.lookDeg[0];
        g_pendingDeltas.lookDeg[1] += in.lookDeg[1];
        g_pendingDeltas.lookDeg[2] += in.lookDeg[2];
        g_pendingDeltas.fovDeltaDeg += in.fovDeltaDeg;
        g_pendingDeltas.wheelNotches += in.wheelNotches;
        g_pendingDeltas.speedSteps += in.speedSteps;
        g_pendingDeltas.reset = g_pendingDeltas.reset || in.reset;
        g_pendingDeltas.toggleCam = g_pendingDeltas.toggleCam || in.toggleCam;

        // Runs in real time, so the sun also moves while the world is frozen. A path with its own time wins below.
        AdvanceTimeCycle(g_controls, dt);

        // Advance spline path playback if running.
        if (g_pathPlaying) {
            const auto* path = g_paths.GetPath(g_activePathIdx);
            if (path && !path->nodes.empty()) {
                g_pathTimeSec += static_cast<double>(std::clamp(dt, 0.0f, 0.25f));
                const auto sample = s6::paths::PathManager::Evaluate(
                    *path, g_pathTimeSec, true, g_snapshot.playerPos, g_snapshot.playerHeadingRad);
                g_controls.pathPlaying = true;
                g_controls.pathSample = sample;
                if (sample.overrideTimeOfDay) {
                    g_controls.overrideTimeOfDay = true;
                    g_controls.timeOfDayHours = sample.timeOfDayHours;
                }
                const float total = s6::paths::PathManager::TotalDuration(*path);
                if (!path->loop && g_pathTimeSec >= static_cast<double>(total)) {
                    g_pathPlaying = false;
                    g_controls.pathPlaying = false;
                }
            } else {
                g_pathPlaying = false;
                g_controls.pathPlaying = false;
            }
        } else if (!g_pathScrubbed) {
            g_controls.pathPlaying = false;
        }

        snapActive = g_snapshot.active;
        snapGround = g_sharedCfg.teleportGroundSnap;
        snapTeleportHere = in.teleportHere && snapActive;
    }

    if (snapTeleportHere) {
        Command cmd{};
        cmd.type = CmdType::TeleportPlayerHere;
        cmd.flag = snapGround;
        PushCommand(std::move(cmd));
    }

    if (in.shutter && snapActive) {
        TriggerShutter();
        LogEvent("Gamepad A Shutter triggered");
        PushIpcToast("SHUTTER", "CAPTURING", 2u);
    }

    if (g_autoCycle && !g_waypoints.empty()) {
        g_autoCycleElapsedSec += std::clamp(dt, 0.0f, 0.25f);
        if (g_autoCycleElapsedSec >= g_autoCycleIntervalSec) {
            g_autoCycleElapsedSec = 0.0f;
            StepWaypoint(1);
        }
    } else {
        g_autoCycleElapsedSec = 0.0f;
    }

    // Dead-man input watchdog: only swallow game input while the script thread is actively ticking.
    const bool tickFresh = IsScriptTickFresh(350u);
    Input::SetCaptured(snapActive && tickFresh);
}

bool IsScriptTickFresh(uint64_t maxAgeMs) noexcept {
    return IsTickTimestampFresh(GetTickCount64(), g_lastScriptTickMs.load(std::memory_order_acquire), maxAgeMs);
}

void ForceReleaseInput() noexcept {
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_snapshot.active = false;
    }
    Input::SetCaptured(false);
}

bool ConsumePipeDrawerCloseRequest() noexcept {
    return g_pipeClosedDrawer.exchange(false, std::memory_order_acq_rel);
}

bool IsKeyCaptureActive() noexcept {
    return g_keyCaptureLocal.load(std::memory_order_relaxed) || g_keyCapturePipe.load(std::memory_order_relaxed);
}

void SetKeyCapture(bool active) noexcept {
    g_keyCaptureLocal.store(active, std::memory_order_relaxed);
}

bool ConsumePipeTelemetryToggleRequest() noexcept {
    return g_pipeToggledTelemetry.exchange(false, std::memory_order_acq_rel);
}

void SyncIpc(const Config& cfg, HWND gameHwnd, bool drawerOpen) {
    if (!g_ipc.IsOpen()) {
        (void)g_ipc.Open(true);
        if (!g_ipc.IsOpen()) {
            return;
        }
    }

    s6::ipc::ShutterSixIpcBlock peer{};
    const bool readOk = g_ipc.Read(peer);
    if (readOk) {
        if (peer.pipeHeartbeat != g_lastSeenPipeHeartbeat) {
            g_lastSeenPipeHeartbeat = peer.pipeHeartbeat;
            g_lastPipeBeatTick = GetTickCount64();
        }
        // Preserve ALL pipe-owned fields so ASI telemetry updates never clobber ReShade UI/optics/NR state.
        g_localIpc.pipeHeartbeat = peer.pipeHeartbeat;
        g_localIpc.pipeFlags = peer.pipeFlags;
        g_localIpc.captureFlags = peer.captureFlags;
        g_localIpc.fisheyeMode = peer.fisheyeMode;
        g_localIpc.fisheyeStrength = peer.fisheyeStrength;
        g_localIpc.fisheyeCircular = peer.fisheyeCircular;
        g_localIpc.fisheyeChromatic = peer.fisheyeChromatic;
        g_localIpc.opticalDofEnabled = peer.opticalDofEnabled;
        g_localIpc.dofFocusDist = peer.dofFocusDist;
        g_localIpc.dofApertureFStop = peer.dofApertureFStop;
        g_localIpc.dofFocusUv[0] = peer.dofFocusUv[0];
        g_localIpc.dofFocusUv[1] = peer.dofFocusUv[1];
        g_localIpc.lutIndex = peer.lutIndex;
        g_localIpc.lutIntensity = peer.lutIntensity;
        g_localIpc.grainIntensity = peer.grainIntensity;
        g_localIpc.vignetteIntensity = peer.vignetteIntensity;
        g_localIpc.nrMode = peer.nrMode;
        g_localIpc.nrWarmupFrames = peer.nrWarmupFrames;
        g_localIpc.nrIntensity = peer.nrIntensity;
        g_localIpc.nrDetected = peer.nrDetected;
        g_localIpc.nrFilterPreset = peer.nrFilterPreset;
        g_localIpc.nrPasses = peer.nrPasses;
        g_localIpc.nrStyle = peer.nrStyle;
        g_localIpc.nrFilterFlags = peer.nrFilterFlags;
        g_localIpc.nrLocalStructure = peer.nrLocalStructure;
        g_localIpc.nrLocalTone = peer.nrLocalTone;
        g_localIpc.nrSkinStructure = peer.nrSkinStructure;
        g_localIpc.nrActivePasses = peer.nrActivePasses;
        g_localIpc.nrHookState = peer.nrHookState;
        g_localIpc.captureAckSeq = peer.captureAckSeq;
        g_localIpc.captureErrorCode = peer.captureErrorCode;
        g_localIpc.previewAckSeq = peer.previewAckSeq;
        g_localIpc.lutReloadSeq = peer.lutReloadSeq;
        g_localIpc.maskTarget = peer.maskTarget;
        g_localIpc.maskPhase = peer.maskPhase;
        g_localIpc.gameHwnd = peer.gameHwnd;
        if (peer.gameHwnd != 0u) {
            g_pipeGameHwnd.store(peer.gameHwnd, std::memory_order_release);
        }
        std::memcpy(g_localIpc.activeLutName, peer.activeLutName, sizeof(g_localIpc.activeLutName));
        if (s6::ipc::AcceptRequest(g_localIpc.telemetryToggleSeq, peer.telemetryToggleSeq)) {
            g_pipeToggledTelemetry.store(true, std::memory_order_release);
        }
        // If ReShade pipe cleared kDrawerOpen via its close button while we thought it was open, honor it.
        const bool peerDrawerOpen = (peer.uiFlags & s6::ipc::UiFlags::kDrawerOpen) != 0u;
        if (g_haveSentDrawerOpen && g_lastSentDrawerOpen && drawerOpen && !peerDrawerOpen) {
            g_pipeClosedDrawer.store(true, std::memory_order_release);
        }
        // Preserve pipe-initiated captureReqSeq & previewReqSeq bumps.
        if (peer.captureReqSeq > g_localIpc.captureReqSeq) {
            g_localIpc.captureReqSeq = peer.captureReqSeq;
        }
        if (peer.previewReqSeq > g_localIpc.previewReqSeq) {
            g_localIpc.previewReqSeq = peer.previewReqSeq;
        }
    }

    // The pipe asks for it, but only while its drawer is open and it is alive: it can never lock the hotkeys.
    g_keyCapturePipe.store(
        readOk && drawerOpen && (peer.uiFlags & s6::ipc::UiFlags::kKeyCaptureActive) != 0u && IsPipeActive(),
        std::memory_order_relaxed);

    SessionSnapshot snap{};
    SessionControls ctrls{};
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        if (readOk) {
            // Forward 2-frame differential cutout mask phase requests into the script thread.
            g_controls.maskTarget = peer.maskTarget;
            g_controls.maskPhase = peer.maskPhase;
            // The pipe asks for a toggle with a counter. Copying its state flags back could never clear them:
            // the ASI would read its own last write and set the state again.
            if (s6::ipc::AcceptRequest(g_localIpc.timeToggleSeq, peer.timeToggleSeq)) {
                g_controls.timePaused = !g_controls.timePaused;
                g_cutsceneAutoPauseOwned = false;
            }
            if (s6::ipc::AcceptRequest(g_localIpc.hudToggleSeq, peer.hudToggleSeq)) {
                g_controls.gameHudHidden = !g_controls.gameHudHidden;
            }
        }
        snap = g_snapshot;
        ctrls = g_controls;
    }

    g_localIpc.asiHeartbeat = ++g_asiHeartbeat;

    // Preserve pipe-owned kBypassAllShaders bit while updating ASI-owned uiFlags.
    uint32_t uiFlags = readOk
        ? (peer.uiFlags & (s6::ipc::UiFlags::kBypassAllShaders | s6::ipc::UiFlags::kKeyCaptureActive))
        : 0u;
    if (snap.active) uiFlags |= s6::ipc::UiFlags::kFreecamActive;
    const bool effectiveDrawerOpen = drawerOpen && !g_pipeClosedDrawer.load(std::memory_order_relaxed);
    if (effectiveDrawerOpen) uiFlags |= s6::ipc::UiFlags::kDrawerOpen;
    g_lastSentDrawerOpen = effectiveDrawerOpen;
    g_haveSentDrawerOpen = true;
    if (cfg.hudMode != HudMode::Hidden) uiFlags |= s6::ipc::UiFlags::kTelemetryVisible;
    if (ctrls.gameHudHidden) uiFlags |= s6::ipc::UiFlags::kGameHudHidden;
    if (ctrls.nativeDofDisabled) uiFlags |= s6::ipc::UiFlags::kNativeDofDisabled;
    if (ctrls.removeLetterbox) uiFlags |= s6::ipc::UiFlags::kLetterboxRemoved;
    if (cfg.focusLossGuard) uiFlags |= s6::ipc::UiFlags::kFocusLossGuard;
    if (ctrls.timePaused) uiFlags |= s6::ipc::UiFlags::kTimePaused;
    if (snap.cutscenePlaying) uiFlags |= s6::ipc::UiFlags::kCutscenePlaying;
    if (ctrls.cutsceneAutoPause) uiFlags |= s6::ipc::UiFlags::kCutsceneAutoPause;
    if (g_mcpBridgeActive.load(std::memory_order_relaxed)) {
        uiFlags |= s6::ipc::UiFlags::kMcpBridgeActive;
        if (IsMcpClientConnected()) {
            uiFlags |= s6::ipc::UiFlags::kMcpClientConnected;
        }
    }
    g_localIpc.uiFlags = uiFlags;

    g_localIpc.pos[0] = snap.cam.pos[0];
    g_localIpc.pos[1] = snap.cam.pos[1];
    g_localIpc.pos[2] = snap.cam.pos[2];
    g_localIpc.rot[0] = snap.cam.pitch;
    g_localIpc.rot[1] = snap.cam.yaw;
    g_localIpc.rot[2] = snap.cam.roll;
    g_localIpc.vFovDeg = snap.cam.fov;
    g_localIpc.focalMm = s6::optics::VFovDegToFocalMm(snap.cam.fov);
    g_localIpc.nearClip = snap.cam.nearClip;
    g_localIpc.timeScale = ctrls.timeScale;
    g_localIpc.timeOfDayHours = ShownTimeOfDay(ctrls, snap);
    g_localIpc.frameGuidePreset = static_cast<uint8_t>(s6::optics::ClampFrameGuideIndex(ctrls.frameGuidePreset));
    g_localIpc.frameGuideFlags =
        (ctrls.guideRuleOfThirds ? s6::ipc::FrameGuideFlags::kRuleOfThirds : 0u) |
        (ctrls.guideCenterMark ? s6::ipc::FrameGuideFlags::kCenterMark : 0u);
    g_localIpc.photoFilterIndex = static_cast<uint8_t>(s6::optics::ClampPhotoFilterIndex(ctrls.photoFilterIndex));
    g_localIpc.photoFilterStrengthPct =
        static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(ctrls.photoFilterStrength * 100.0f)), 0, 100));

    const auto hs = s6::hotsample::GetState();
    g_localIpc.nativeW = hs.nativeW;
    g_localIpc.nativeH = hs.nativeH;
    g_localIpc.hotsampleW = hs.active ? hs.targetW : 0u;
    g_localIpc.hotsampleH = hs.active ? hs.targetH : 0u;
    if (g_localIpc.nativeW == 0u && gameHwnd) {
        s6::hotsample::GetCurrentClientSize(gameHwnd, g_localIpc.nativeW, g_localIpc.nativeH);
    }

    if (g_shutterRequested.exchange(false, std::memory_order_acq_rel)) {
        g_localIpc.captureReqSeq = peer.captureReqSeq + 1u;
    }

    // Flush queued toast to IPC mailbox (ASI -> ShutterSix_Pipe).
    {
        PendingToast toast{};
        {
            std::lock_guard<std::mutex> lock(g_mailboxMutex);
            if (g_pendingToast.valid) {
                toast = g_pendingToast;
                g_pendingToast.valid = false;
            }
        }
        if (toast.valid) {
            g_localIpc.toastSeq = (readOk && peer.toastSeq > g_localToastSeq) ? (peer.toastSeq + 1u) : (g_localToastSeq + 1u);
            g_localToastSeq = g_localIpc.toastSeq;
            g_localIpc.toastTone = toast.tone;
            s6::ipc::SetFixedString(g_localIpc.toastLabel, sizeof(g_localIpc.toastLabel), toast.label);
            s6::ipc::SetFixedString(g_localIpc.toastValue, sizeof(g_localIpc.toastValue), toast.value);
        } else if (readOk && peer.toastSeq >= g_localToastSeq) {
            // An older peer value means the pipe wrote back a stale block over our toast: keep ours, it is resent.
            g_localIpc.toastSeq = peer.toastSeq;
            g_localIpc.toastTone = peer.toastTone;
            std::memcpy(g_localIpc.toastLabel, peer.toastLabel, sizeof(g_localIpc.toastLabel));
            std::memcpy(g_localIpc.toastValue, peer.toastValue, sizeof(g_localIpc.toastValue));
        }
    }

    if (!cfg.captureDir.empty()) {
        s6::ipc::SetFixedString(g_localIpc.captureDir, sizeof(g_localIpc.captureDir), cfg.captureDir.c_str());
    }

    // Apply queued MCP/runtime patches directly onto the outgoing IPC snapshot right before commit.
    {
        std::vector<std::function<void(s6::ipc::ShutterSixIpcBlock&)>> patches;
        {
            std::lock_guard<std::mutex> lock(g_ipcPatchMutex);
            patches.swap(g_pendingIpcPatches);
        }
        for (const auto& fn : patches) {
            if (fn) {
                fn(g_localIpc);
            }
        }
    }

    g_ipc.Write(g_localIpc);
    {
        std::lock_guard<std::mutex> lock(g_ipcPatchMutex);
        g_cachedIpcSnapshot = g_localIpc;
    }
}

bool IsPipeActive() noexcept {
    if (GetModuleHandleW(L"ShutterSix_Pipe.addon64") != nullptr) {
        return true;
    }
    const ULONGLONG now = GetTickCount64();
    return g_lastPipeBeatTick != 0 && (now - g_lastPipeBeatTick) < 3000;
}

uint64_t GetPipeGameHwnd() noexcept {
    return g_pipeGameHwnd.load(std::memory_order_acquire);
}

void PushIpcToast(const char* label, const char* value, uint8_t tone) noexcept {
    const auto uiTone = (tone == 2u)
        ? s6::ui::ToastTone::Success
        : ((tone == 1u) ? s6::ui::ToastTone::Active : s6::ui::ToastTone::Neutral);
    s6::ui::PushToast(label, value, uiTone, label);

    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_pendingToast.valid = true;
    g_pendingToast.tone = tone;
    s6::ipc::SetFixedString(g_pendingToast.label, sizeof(g_pendingToast.label), label);
    s6::ipc::SetFixedString(g_pendingToast.value, sizeof(g_pendingToast.value), value);
}

void LogEvent(const char* fmt, ...) noexcept {
    if (!fmt) {
        return;
    }
    char msg[512]{};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logPath.empty()) {
        return;
    }
    FILE* fp = nullptr;
    if (_wfopen_s(&fp, g_logPath.c_str(), L"a") == 0 && fp) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(fp, "[%02u:%02u:%02u.%03u] %s\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
        std::fflush(fp);
        std::fclose(fp);
    }
}

void Toggle() { PushCommand(Command{ CmdType::Toggle }); }

void SetActive(bool active) {
    Command cmd{};
    cmd.type = CmdType::SetActive;
    cmd.flag = active;
    PushCommand(std::move(cmd));
}

void ResetToPlayer() { PushCommand(Command{ CmdType::ResetToPlayer }); }

void TeleportPlayerHere(bool snapGround) {
    Command cmd{};
    cmd.type = CmdType::TeleportPlayerHere;
    cmd.flag = snapGround;
    PushCommand(std::move(cmd));
}

void JumpToWaypoint(const Waypoint& wp) {
    Command cmd{};
    cmd.type = CmdType::JumpToWaypoint;
    cmd.wp = wp;
    PushCommand(std::move(cmd));
}

void TeleportToWaypoint(const Waypoint& wp, bool snapGround) {
    Command cmd{};
    cmd.type = CmdType::TeleportToWaypoint;
    cmd.flag = snapGround;
    cmd.wp = wp;
    PushCommand(std::move(cmd));
}

void SetSpeed(float speed) {
    Command cmd{};
    cmd.type = CmdType::SetSpeed;
    cmd.value = speed;
    PushCommand(std::move(cmd));
}

void SetFov(float fovDeg) {
    Command cmd{};
    cmd.type = CmdType::SetFov;
    cmd.value = fovDeg;
    PushCommand(std::move(cmd));
}

void SetRoll(float rollDeg) {
    Command cmd{};
    cmd.type = CmdType::SetRoll;
    cmd.value = rollDeg;
    PushCommand(std::move(cmd));
}

void SetNearClip(float nearClip) {
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_controls.nearClip = std::clamp(nearClip, 0.01f, 5.0f);
    }
    Command cmd{};
    cmd.type = CmdType::SetNearClip;
    cmd.value = std::clamp(nearClip, 0.01f, 5.0f);
    PushCommand(std::move(cmd));
}

void SetCameraPose(float x,
                   float y,
                   float z,
                   float pitchDeg,
                   float yawDeg,
                   float rollDeg,
                   float fovDeg,
                   float nearClip,
                   bool activateIfNeeded) {
    if (std::isfinite(nearClip) && nearClip > 0.0f) {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_controls.nearClip = std::clamp(nearClip, 0.01f, 5.0f);
    }
    Command cmd{};
    cmd.type = CmdType::SetCameraPose;
    cmd.flag = activateIfNeeded;
    cmd.slot.valid = true;
    cmd.slot.pos[0] = x;
    cmd.slot.pos[1] = y;
    cmd.slot.pos[2] = z;
    cmd.slot.pitch = pitchDeg;
    cmd.slot.yaw = yawDeg;
    cmd.slot.roll = rollDeg;
    cmd.slot.vFovDeg = fovDeg;
    cmd.slot.nearClip = nearClip;
    PushCommand(std::move(cmd));
}

void PatchPipeIpc(std::function<void(s6::ipc::ShutterSixIpcBlock&)> patchFn) {
    if (!patchFn) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_ipcPatchMutex);
    g_pendingIpcPatches.push_back(std::move(patchFn));
}

s6::ipc::ShutterSixIpcBlock GetIpcSnapshot() {
    std::lock_guard<std::mutex> lock(g_ipcPatchMutex);
    return g_cachedIpcSnapshot;
}

void SetMcpBridgeActive(bool active) noexcept {
    g_mcpBridgeActive.store(active, std::memory_order_release);
    if (!active) {
        ClearMcpClientActivity();
    }
}

void SetMcpClientActivity(bool activeNow) noexcept {
    g_mcpClientActiveNow.store(activeNow, std::memory_order_release);
    g_mcpLastClientTickMs.store(GetTickCount64(), std::memory_order_release);
}

void ClearMcpClientActivity() noexcept {
    g_mcpClientActiveNow.store(false, std::memory_order_release);
    g_mcpLastClientTickMs.store(0u, std::memory_order_release);
}

bool IsMcpClientConnected() noexcept {
    if (!g_mcpBridgeActive.load(std::memory_order_acquire)) {
        return false;
    }
    if (g_mcpClientActiveNow.load(std::memory_order_acquire)) {
        return true;
    }
    const uint64_t lastMs = g_mcpLastClientTickMs.load(std::memory_order_acquire);
    if (lastMs == 0u) {
        return false;
    }
    const uint64_t nowMs = GetTickCount64();
    return nowMs >= lastMs && (nowMs - lastMs) <= kMcpClientHoldMs;
}

std::filesystem::path GetDataDir() {
    return g_moduleDir;
}

void SetDamping(float damping) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_sharedCfg.moveDamping = std::clamp(damping, 0.0f, 60.0f);
}

float Damping() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_sharedCfg.moveDamping;
}

void SetFreezePlayer(bool freeze) {
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_sharedCfg.freezePlayer = freeze;
    }
    Command cmd{};
    cmd.type = CmdType::ApplyFreeze;
    cmd.flag = freeze;
    PushCommand(std::move(cmd));
}

bool FreezePlayer() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_sharedCfg.freezePlayer;
}

void SetUpdateStreamingFocus(bool enabled) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_sharedCfg.updateStreamingFocus = enabled;
}

bool UpdateStreamingFocus() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_sharedCfg.updateStreamingFocus;
}

void SetTeleportGroundSnap(bool enabled) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_sharedCfg.teleportGroundSnap = enabled;
}

bool TeleportGroundSnap() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_sharedCfg.teleportGroundSnap;
}

void SetFoliageLodPersist(bool enabled) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.foliageLodPersist = enabled;
}

void SetNativeDofDisabled(bool disabled) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.nativeDofDisabled = disabled;
}

void SetRemoveLetterbox(bool removed) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.removeLetterbox = removed;
}

void ToggleTimestop() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.timePaused = !g_controls.timePaused;
    g_cutsceneAutoPauseOwned = false;
}

void SetTimestop(bool paused, bool hardPause) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.timePaused = paused;
    g_controls.hardPause = hardPause;
    g_cutsceneAutoPauseOwned = false;
}

void SetCutsceneAutoPause(bool enabled) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_sharedCfg.cutsceneAutoPause = enabled;
    g_controls.cutsceneAutoPause = enabled;
}

void SetPhotoFilter(int index, float strength) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.photoFilterIndex = s6::optics::ClampPhotoFilterIndex(index);
    g_controls.photoFilterStrength = std::clamp(strength, 0.0f, 1.0f);
}

void SetFrameGuides(int presetIndex, bool ruleOfThirds, bool centerMark) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.frameGuidePreset = s6::optics::ClampFrameGuideIndex(presetIndex);
    g_controls.guideRuleOfThirds = ruleOfThirds;
    g_controls.guideCenterMark = centerMark;
}

void SetTimeScale(float scale) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.timeScale = std::clamp(scale, 0.01f, 4.0f);
}

void QueueFrameSkip(int count) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.pendingFrameSkips += std::clamp(count, 1, 10);
}

void ToggleGameHud() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.gameHudHidden = !g_controls.gameHudHidden;
}

void SetGameHudHidden(bool hidden) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.gameHudHidden = hidden;
}

void SetTimeOfDay(bool overrideEnabled, float hours) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.overrideTimeOfDay = overrideEnabled;
    g_controls.timeOfDayHours = hours;
    if (!overrideEnabled) {
        g_controls.timeCycleSpeed = 0.0f;
    }
}

void SetTimeCycleSpeed(float hoursPerSecond) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    SetCycleSpeed(g_controls, g_snapshot, hoursPerSecond);
}

void SetClockPaused(bool paused) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.pauseClock = paused;
}

void SetWeatherIndex(int index) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.weatherIndex = s6::world::ClampWeatherIndex(index);
}

void SetWetnessOverride(float wetness) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.wetnessOverride = (wetness < 0.0f) ? -1.0f : std::clamp(wetness, 0.0f, 1.0f);
}

void SetPuddleOverride(float level) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.puddleOverride = (level < 0.0f) ? -1.0f : std::clamp(level, 0.0f, 1.0f);
}

void SetPlayerVisible(bool visible) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.playerVisible = visible;
}

void SetPlayerInvincible(bool invincible) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.playerInvincible = invincible;
}

void SetFreezeNpcs(bool freeze) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.freezeNpcs = freeze;
}

void RepositionPlayer(float x, float y, float z, float headingDeg) {
    Command cmd{};
    cmd.type = CmdType::RepositionPlayer;
    cmd.vec[0] = x;
    cmd.vec[1] = y;
    cmd.vec[2] = z;
    cmd.vec[3] = headingDeg;
    PushCommand(std::move(cmd));
}

void TriggerShutter() {
    g_shutterRequested.store(true, std::memory_order_release);
}

bool SaveSlot(size_t slotIndex) {
    if (slotIndex >= kNumCameraSlots) {
        return false;
    }
    const SessionSnapshot snap = GetSnapshot();
    CameraSlot sl{};
    sl.valid = true;
    sl.pos[0] = snap.cam.pos[0];
    sl.pos[1] = snap.cam.pos[1];
    sl.pos[2] = snap.cam.pos[2];
    sl.pitch = snap.cam.pitch;
    sl.yaw = snap.cam.yaw;
    sl.roll = snap.cam.roll;
    sl.vFovDeg = snap.cam.fov;
    sl.nearClip = snap.cam.nearClip;

    std::array<CameraSlot, kNumCameraSlots> copy{};
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_slots[slotIndex] = sl;
        copy = g_slots;
    }
    SaveCameraSlots(g_moduleDir, copy);
    return true;
}

bool RecallSlot(size_t slotIndex) {
    if (slotIndex >= kNumCameraSlots) {
        return false;
    }
    CameraSlot sl{};
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        sl = g_slots[slotIndex];
    }
    if (!sl.valid) {
        return false;
    }
    Command cmd{};
    cmd.type = CmdType::RecallSlot;
    cmd.slot = sl;
    PushCommand(std::move(cmd));
    return true;
}

std::array<CameraSlot, kNumCameraSlots> GetSlots() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_slots;
}

s6::paths::PathManager& Paths() { return g_paths; }

void SetPathPlaying(bool playing, size_t pathIndex, bool loop) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_activePathIdx = pathIndex;
    if (auto* p = g_paths.GetPathMutable(pathIndex)) {
        p->loop = loop;
    }
    g_pathPlaying = playing;
    if (playing) {
        g_pathTimeSec = 0.0;
    } else {
        g_controls.pathPlaying = false;
    }
}

void ScrubPath(size_t pathIndex, double timeSec) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_activePathIdx = pathIndex;
    g_pathTimeSec = (std::max)(timeSec, 0.0);
    if (const auto* p = g_paths.GetPath(pathIndex)) {
        g_controls.pathSample = s6::paths::PathManager::Evaluate(
            *p, g_pathTimeSec, true, g_snapshot.playerPos, g_snapshot.playerHeadingRad);
        g_controls.pathPlaying = true;
        g_pathScrubbed = true;
    }
}

bool IsPathPlaying() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_pathPlaying;
}

s6::lights::LightRig& ActiveRig() { return g_activeRig; }

void SetActiveRig(const s6::lights::LightRig& rig) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_activeRig = rig;
    g_controls.activeRig = rig;
}

const std::vector<Waypoint>& Waypoints() { return g_waypoints; }

bool SaveCurrentAsWaypoint(const std::string& name) {
    const SessionSnapshot snap = GetSnapshot();
    Waypoint wp{};
    wp.name = name.empty() ? ("Benchmark " + std::to_string(g_waypoints.size() + 1)) : name;
    wp.x = snap.cam.pos[0];
    wp.y = snap.cam.pos[1];
    wp.z = snap.cam.pos[2];
    wp.pitch = snap.cam.pitch;
    wp.yaw = snap.cam.yaw;
    wp.roll = snap.cam.roll;
    wp.fov = snap.cam.fov;
    g_waypoints.push_back(std::move(wp));
    g_activeWaypointIdx = static_cast<int>(g_waypoints.size()) - 1;
    return SaveWaypoints(g_waypointsPath, g_waypoints);
}

bool OverwriteWaypoint(size_t index) {
    if (index >= g_waypoints.size()) {
        return false;
    }
    const SessionSnapshot snap = GetSnapshot();
    Waypoint& wp = g_waypoints[index];
    wp.x = snap.cam.pos[0];
    wp.y = snap.cam.pos[1];
    wp.z = snap.cam.pos[2];
    wp.pitch = snap.cam.pitch;
    wp.yaw = snap.cam.yaw;
    wp.roll = snap.cam.roll;
    wp.fov = snap.cam.fov;
    return SaveWaypoints(g_waypointsPath, g_waypoints);
}

bool DeleteWaypoint(size_t index) {
    if (index >= g_waypoints.size()) {
        return false;
    }
    g_waypoints.erase(g_waypoints.begin() + static_cast<std::ptrdiff_t>(index));
    if (g_waypoints.empty()) {
        g_activeWaypointIdx = -1;
        g_autoCycle = false;
    } else if (g_activeWaypointIdx >= static_cast<int>(g_waypoints.size())) {
        g_activeWaypointIdx = static_cast<int>(g_waypoints.size()) - 1;
    }
    return SaveWaypoints(g_waypointsPath, g_waypoints);
}

void StepWaypoint(int delta) {
    if (g_waypoints.empty()) {
        return;
    }
    const int n = static_cast<int>(g_waypoints.size());
    if (g_activeWaypointIdx < 0) {
        g_activeWaypointIdx = 0;
    } else {
        g_activeWaypointIdx = ((g_activeWaypointIdx + delta) % n + n) % n;
    }
    JumpToWaypoint(g_waypoints[static_cast<size_t>(g_activeWaypointIdx)]);
}

void SetAutoCycle(bool enabled, float intervalSec) {
    g_autoCycle = enabled && !g_waypoints.empty();
    g_autoCycleIntervalSec = std::clamp(intervalSec, 1.0f, 120.0f);
    if (!g_autoCycle) {
        g_autoCycleElapsedSec = 0.0f;
    } else if (g_activeWaypointIdx < 0 && !g_waypoints.empty()) {
        g_activeWaypointIdx = 0;
        JumpToWaypoint(g_waypoints[0]);
    }
}

bool IsAutoCycleEnabled() { return g_autoCycle; }
float AutoCycleInterval() { return g_autoCycleIntervalSec; }
int ActiveWaypointIndex() { return g_activeWaypointIdx; }
void SetHideMenuDuringTour(bool hide) { g_hideMenuDuringTour = hide; }
bool HideMenuDuringTour() { return g_hideMenuDuringTour; }

SessionSnapshot GetSnapshot() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_snapshot;
}

SessionControls GetControls() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_controls;
}

CamInput GetLastInput() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_lastInput;
}

rage::RuntimeStatus GetRuntimeStatus() {
    return g_backend ? g_backend->Status() : rage::RuntimeStatus{};
}

const char* RuntimeName() {
    return g_backend ? g_backend->Name() : "Starting";
}

bool IsActive() {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    return g_snapshot.active;
}

void RestoreForProcessExit() {
    g_ipc.Close();
    if (g_backend) {
        g_backend->ShutdownForProcessExit();
    }
}

} // namespace vc::FreeCam
