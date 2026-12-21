// SPDX-License-Identifier: GPL-3.0-or-later
#include "freecam.h"

#include "backend.h"
#include "hotsample.h"
#include "input.h"
#include "ipc/ipc_channel.h"
#include "optics/focal_math.h"

#include <algorithm>
#include <atomic>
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
std::array<CameraSlot, kNumCameraSlots> g_slots{};
float g_heldMove[3]{};
float g_heldSpeedMul = 1.0f;
CamInput g_pendingDeltas{};
CamInput g_lastInput{};
std::vector<Command> g_pendingCmds;
SessionSnapshot g_snapshot{};

s6::paths::PathManager g_paths;
bool g_pathPlaying = false;
size_t g_activePathIdx = 0;
double g_pathTimeSec = 0.0;

s6::lights::LightRig g_activeRig{};

s6::ipc::IpcChannel g_ipc;
s6::ipc::ShutterSixIpcBlock g_localIpc{};
uint64_t g_asiHeartbeat = 0;
uint64_t g_lastSeenPipeHeartbeat = 0;
ULONGLONG g_lastPipeBeatTick = 0;
std::atomic<uint64_t> g_lastScriptTickMs{ 0 };
std::atomic<bool> g_shutterRequested{ false };
std::atomic<bool> g_pipeClosedDrawer{ false };
bool g_lastSentDrawerOpen = false;
bool g_haveSentDrawerOpen = false;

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
    Config cfg{};
    CamInput in{};
    SessionControls ctrls{};
    std::vector<Command> cmds;
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        cfg = g_sharedCfg;
        ctrls = g_controls;
        g_controls.pendingFrameSkips = 0;
        in = g_pendingDeltas;
        g_pendingDeltas = {};
        in.move[0] = g_heldMove[0];
        in.move[1] = g_heldMove[1];
        in.move[2] = g_heldMove[2];
        in.speedMul = g_heldSpeedMul;
        cmds.swap(g_pendingCmds);
    }

    for (const Command& cmd : cmds) {
        switch (cmd.type) {
            case CmdType::Toggle:
                g_scriptSession.Toggle(host, cfg);
                break;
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
            case CmdType::ApplyFreeze:
                g_scriptSession.ApplyFreezeSetting(host, cmd.flag);
                break;
        }
    }

    g_scriptSession.Tick(host, in, cfg, ctrls, dtSeconds);
    const SessionSnapshot updated = g_scriptSession.Snapshot();
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        g_snapshot = updated;
    }
}

} // namespace

void Initialize(const std::filesystem::path& moduleDir, const Config& cfg) {
    g_moduleDir = moduleDir;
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
        g_controls.activeRig = g_activeRig;
        g_snapshot.cam = MakeInitialCamState(cfg);
    }

    (void)g_ipc.Open(true);

    g_backend = &DetectRuntime();
    g_backend->Start(&OnScriptTick);
}

void OnConfigReloaded(const Config& cfg) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    MergeLiveOverrides(g_sharedCfg, cfg);
    g_controls.nearClip = cfg.nearClipDefault;
    g_controls.foliageLodPersist = cfg.foliageLodPersist;
    g_controls.nativeDofDisabled = cfg.disableNativeDof;
    g_controls.removeLetterbox = cfg.removeLetterbox;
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

        g_pendingDeltas.lookDeg[0] += in.lookDeg[0];
        g_pendingDeltas.lookDeg[1] += in.lookDeg[1];
        g_pendingDeltas.lookDeg[2] += in.lookDeg[2];
        g_pendingDeltas.fovDeltaDeg += in.fovDeltaDeg;
        g_pendingDeltas.wheelNotches += in.wheelNotches;
        g_pendingDeltas.speedSteps += in.speedSteps;
        g_pendingDeltas.reset = g_pendingDeltas.reset || in.reset;
        g_pendingDeltas.toggleCam = g_pendingDeltas.toggleCam || in.toggleCam;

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
        } else {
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
        g_localIpc.captureAckSeq = peer.captureAckSeq;
        g_localIpc.captureErrorCode = peer.captureErrorCode;
        g_localIpc.lutReloadSeq = peer.lutReloadSeq;
        g_localIpc.maskTarget = peer.maskTarget;
        g_localIpc.maskPhase = peer.maskPhase;
        std::memcpy(g_localIpc.activeLutName, peer.activeLutName, sizeof(g_localIpc.activeLutName));
        // If ReShade pipe cleared kDrawerOpen via its close button while we thought it was open, honor it.
        const bool peerDrawerOpen = (peer.uiFlags & s6::ipc::UiFlags::kDrawerOpen) != 0u;
        if (g_haveSentDrawerOpen && g_lastSentDrawerOpen && drawerOpen && !peerDrawerOpen) {
            g_pipeClosedDrawer.store(true, std::memory_order_release);
        }
        // Preserve pipe-initiated captureReqSeq bumps.
        if (peer.captureReqSeq > g_localIpc.captureReqSeq) {
            g_localIpc.captureReqSeq = peer.captureReqSeq;
        }
    }

    SessionSnapshot snap{};
    SessionControls ctrls{};
    {
        std::lock_guard<std::mutex> lock(g_mailboxMutex);
        if (readOk) {
            // Forward 2-frame differential cutout mask phase requests into the script thread.
            g_controls.maskTarget = peer.maskTarget;
            g_controls.maskPhase = peer.maskPhase;
            if ((peer.uiFlags & s6::ipc::UiFlags::kTimePaused) != 0u) {
                g_controls.timePaused = true;
            }
            if ((peer.uiFlags & s6::ipc::UiFlags::kGameHudHidden) != 0u) {
                g_controls.gameHudHidden = true;
            }
        }
        snap = g_snapshot;
        ctrls = g_controls;
    }

    g_localIpc.asiHeartbeat = ++g_asiHeartbeat;

    // Preserve pipe-owned kBypassAllShaders bit while updating ASI-owned uiFlags.
    uint32_t uiFlags = readOk ? (peer.uiFlags & s6::ipc::UiFlags::kBypassAllShaders) : 0u;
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
    g_localIpc.timeOfDayHours = ctrls.timeOfDayHours;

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

    if (!cfg.captureDir.empty()) {
        s6::ipc::SetFixedString(g_localIpc.captureDir, sizeof(g_localIpc.captureDir), cfg.captureDir.c_str());
    }

    g_ipc.Write(g_localIpc);
}

bool IsPipeActive() noexcept {
    if (GetModuleHandleW(L"ShutterSix_Pipe.addon64") != nullptr) {
        return true;
    }
    const ULONGLONG now = GetTickCount64();
    return g_lastPipeBeatTick != 0 && (now - g_lastPipeBeatTick) < 3000;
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
}

void SetTimestop(bool paused, bool hardPause) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.timePaused = paused;
    g_controls.hardPause = hardPause;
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
}

void SetClockPaused(bool paused) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.pauseClock = paused;
}

void SetWeatherIndex(int index) {
    std::lock_guard<std::mutex> lock(g_mailboxMutex);
    g_controls.weatherIndex = std::clamp(index, -1, 6);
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
