// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// DirectX 12 Native Bridge scripted spectator camera, studio lighting, atmosphere,
// timestop, actor basics, and 2-frame differential cutout mask session.
// Camera lifecycle, gameplay seeding, and player freeze/streaming focus adapted from
// CaullenOmdahl/vi-spectator-cam (Copyright (c) 2026 CaullenOmdahl - MIT License) and
// letilav0/VISE SDK helpers (Copyright (c) 2026 letilav0 - MIT License).

#include "camera.h"
#include "config.h"
#include "ipc/shuttersix_ipc.h"
#include "lights/light_rig.h"
#include "paths/spline_path.h"
#include "rage/vise_sdk.h"
#include "waypoints.h"
#include "world/real_box.h"
#include "world/stage.h"
#include "world/studio_cast.h"
#include "world/time_weather.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace vc {

struct SessionControls {
    // Optics
    float nearClip = 0.05f;
    bool foliageLodPersist = true;
    bool nativeDofDisabled = false;
    bool removeLetterbox = false;

    // Timestop / Slow-Mo / Frame-Skip
    bool timePaused = false;
    bool hardPause = false;        // false = script-safe 0.0001x (keeps Esc+R Photo Mode reachable); true = SET_GAME_PAUSED
    bool cutsceneAutoPause = true; // auto-enable safe 0.0001x slow-time when opening FreeCam in a cutscene
    float timeScale = 1.0f;        // [0.01..4.0]
    int pendingFrameSkips = 0;     // +1..+10 frames

    // GTA VI Native Photo Mode Filters (timecycle modifiers)
    int photoFilterIndex = 0;         // 0 = Off, 1..12 = s6::optics::kPhotoFilters
    float photoFilterStrength = 1.0f; // [0.0..1.0]

    // Non-destructive Composition Framing Guides (overlay only, never baked into captures)
    int frameGuidePreset = 0;         // 0 = Off, 1..5 = s6::optics::kFrameGuides
    bool guideRuleOfThirds = false;
    bool guideCenterMark = false;

    // Atmosphere & World
    bool overrideTimeOfDay = false;
    float timeOfDayHours = 12.0f;
    bool pauseClock = false;
    float timeCycleSpeed = 0.0f;   // game hours per real second while overrideTimeOfDay, 0 = the time holds
    int weatherIndex = s6::world::kGameWeather; // -1 = untouched, else s6::world::kWeathers
    float wetnessOverride = -1.0f; // < 0 clears override
    float puddleOverride = -1.0f;  // < 0 clears override
    bool gameHudHidden = false;

    // Actor Basics
    bool playerVisible = true;
    bool playerInvincible = false;
    bool freezeNpcs = false;

    // Headlights of one vehicle: 0 = as the game wants, 1 = on, 2 = off. See StepHeadlights for which one
    int headlights = 0;

    // Cutout mask request from IPC
    uint32_t maskTarget = static_cast<uint32_t>(s6::ipc::MaskTarget::None);
    uint32_t maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);

    // Path playback override
    bool pathPlaying = false;
    s6::paths::EvaluatedCameraSample pathSample{};

    // Active studio light rig
    s6::lights::LightRig activeRig{};

    // ShutterSix Stage
    s6::stage::Stage stage{};
};

struct SessionSnapshot {
    bool active = false;
    bool playerValid = false;
    bool inVehicle = false;
    bool teleportPending = false;
    bool timePaused = false;
    bool nativePaused = false;
    uint32_t pauseStateFlags = 0u;
    bool gameHudHidden = false;
    bool maskEntityHidden = false;
    uint32_t lastAckedMaskPhase = 0u;
    int32_t camHandle = 0;
    bool camExists = false;
    bool camIsActive = false;
    bool camIsRendering = false;
    bool photoModeLive = false;
    bool cutscenePlaying = false;
    bool cutsceneAutoPaused = false;
    int32_t lastCreateStatus = VISE_OK;
    int32_t lastRenderStatus = VISE_OK;
    std::string camType = "NONE";
    CamState cam{};
    float playerPos[3]{};
    float playerHeadingRad = 0.0f;
    float clockHours = 12.0f; // clock of the game
    float sunriseHours = s6::world::kDefaultSunrise;
    float sunsetHours = s6::world::kDefaultSunset;
    StudioCast::Actor character{};       // pose and expression of the player character
    std::vector<StudioCast::Actor> cast; // peds that ShutterSix added
    int realWalls = 0;                   // objects of the game that stand for the Real Boxes
    std::string lastStatus = "Standby";
};

// Time of day to show: what the user holds, else the real clock of the game.
inline float ShownTimeOfDay(const SessionControls& controls, const SessionSnapshot& snap) noexcept {
    return controls.overrideTimeOfDay ? controls.timeOfDayHours : snap.clockHours;
}

// Runs the day from the time on screen. 0 holds the time that the cycle reached.
inline void SetCycleSpeed(SessionControls& controls, const SessionSnapshot& snap, float hoursPerSecond) noexcept {
    const float speed = std::clamp(hoursPerSecond, 0.0f, s6::world::kMaxCycleSpeed);
    if (speed > 0.0f && !controls.overrideTimeOfDay) {
        controls.timeOfDayHours = snap.clockHours;
        controls.overrideTimeOfDay = true;
    }
    controls.timeCycleSpeed = speed;
}

inline void AdvanceTimeCycle(SessionControls& controls, float dtSeconds) noexcept {
    if (controls.overrideTimeOfDay && controls.timeCycleSpeed > 0.0f) {
        controls.timeOfDayHours = s6::world::WrapHours(
            controls.timeOfDayHours + controls.timeCycleSpeed * std::clamp(dtSeconds, 0.0f, 0.25f));
    }
}

// What the game really shows, to check that it took the time and the weather.
struct SkyReadback {
    float skyFraction = 0.0f; // 0.25 = sunrise, 0.5 = noon, 0.75 = sunset
    uint32_t weatherType = 0u;
};
SkyReadback ReadSky(const vise_host_api_v1* host) noexcept;

// Executes strictly on the hooked script thread (or a mock host in unit tests).
class RageCamSession {
public:
    static constexpr uint32_t kCamDefaultScripted = vise::game::joaat32("DEFAULT_SCRIPTED_CAMERA");
    static constexpr uint32_t kCamDefaultAnimated = vise::game::Camera::kCamDefaultAnimated;

    // Counted in ticks, not in time: a long hitch stalls the ticks too and never releases by mistake.
    static constexpr int kMaxLostTicks = 15;

    void InitFromConfig(const Config& cfg) noexcept;

    bool Activate(const vise_host_api_v1* host, const Config& cfg) noexcept;
    void Deactivate(const vise_host_api_v1* host, const Config& cfg) noexcept;
    void Toggle(const vise_host_api_v1* host, const Config& cfg) noexcept;
    void ResetToPlayer(const vise_host_api_v1* host, const Config& cfg) noexcept;

    void JumpToWaypoint(const vise_host_api_v1* host, const Config& cfg, const Waypoint& wp) noexcept;
    void RecallSlot(const vise_host_api_v1* host, const Config& cfg, const CameraSlot& slot) noexcept;
    bool SetPose(const vise_host_api_v1* host,
                 const Config& cfg,
                 float x,
                 float y,
                 float z,
                 float pitchDeg,
                 float yawDeg,
                 float rollDeg,
                 float fovDeg,
                 float nearClip,
                 bool activateIfNeeded = true) noexcept;
    void RepositionPlayer(const vise_host_api_v1* host, float x, float y, float z, float headingDeg) noexcept;
    void BeginTeleport(const vise_host_api_v1* host,
                       const Config& cfg,
                       float x,
                       float y,
                       float z,
                       float yawDeg,
                       bool snapGround) noexcept;

    void SetSpeed(float speed) noexcept;
    void SetFov(const vise_host_api_v1* host, const Config& cfg, float fovDeg) noexcept;
    void SetRoll(const vise_host_api_v1* host, float rollDeg) noexcept;
    void SetNearClip(const vise_host_api_v1* host, float nearClip) noexcept;
    void ApplyFreezeSetting(const vise_host_api_v1* host, bool freeze) noexcept;
    void ApplyControls(const vise_host_api_v1* host, const SessionControls& controls) noexcept;

    void Tick(const vise_host_api_v1* host,
              const CamInput& in,
              const Config& cfg,
              const SessionControls& controls,
              float dt) noexcept;

    // Backwards-compatible overload without SessionControls.
    void Tick(const vise_host_api_v1* host, const CamInput& in, const Config& cfg, float dt) noexcept;

    SessionSnapshot Snapshot() const noexcept;

    StudioCast& Studio() noexcept { return studio_; }
    RealBox& Walls() noexcept { return realBox_; }

    // Who a stage element goes around (s6::stage::Request::around). false = not there.
    bool StageSubject(const vise_host_api_v1* host, int around, s6::stage::Subject& out) const noexcept;

    // Live world position of the active camera (FreeCam when active, else rendered / gameplay camera).
    vise::Vec3 ActiveCameraPos(const vise_host_api_v1* host) const noexcept;

private:
    struct PendingTeleport {
        bool active = false;
        bool isVehicle = false;
        bool snapGround = true;
        bool loadSceneActive = false;
        vise::NativeHandle target{};
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float yawDeg = 0.0f;
        float elapsedSec = 0.0f;
    };

    void SeedFromPlayer(const vise_host_api_v1* host, const Config& cfg) noexcept;
    bool CreateAndActivateCam(const vise_host_api_v1* host) noexcept;
    void AssertCamActiveAndRendering(const vise_host_api_v1* host) noexcept;
    void QueryCamState(const vise_host_api_v1* host) noexcept;
    void ApplyPoseToCam(const vise_host_api_v1* host) noexcept;
    void ApplyOpticsNatives(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void ApplyTimeScale(const vise_host_api_v1* host, float scale, bool force) noexcept;
    void StepTimeAndPause(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void StepPhotoLocks(bool release) noexcept;
    void StepPhotoFilter(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void ClearPhotoFilter(const vise_host_api_v1* host) noexcept;
    void StepAtmosphere(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void StepActors(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void StepHeadlights(const vise_host_api_v1* host, int wanted, bool open) noexcept;
    void RenderStudioLights(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void StepStage(const vise_host_api_v1* host, const SessionControls& controls, float dt) noexcept;
    void StepMaskResponder(const vise_host_api_v1* host, const SessionControls& controls) noexcept;
    void RestoreHiddenMaskEntities(const vise_host_api_v1* host) noexcept;
    void StepTeleport(const vise_host_api_v1* host, const Config& cfg, float dt) noexcept;
    void FinishTeleport(const vise_host_api_v1* host, const Config& cfg) noexcept;
    void CancelTeleport(const vise_host_api_v1* host, const Config& cfg) noexcept;

    CamState cam_{};
    bool defaultsInitialized_ = false;
    bool active_ = false;
    int32_t camHandle_ = 0;
    bool camExists_ = false;
    bool camIsActive_ = false;
    bool camIsRendering_ = false;
    int32_t lastCreateStatus_ = VISE_OK;
    int32_t lastRenderStatus_ = VISE_OK;
    std::string camType_ = "NONE";
    vise::NativeHandle frozenPed_{};
    PendingTeleport teleport_{};

    // Cached runtime tracking so natives are only toggled on change (except per-frame natives).
    uint32_t pauseStateFlags_ = 0u;
    uint32_t enteredPauseFlags_ = 0u;
    bool scriptPauseImmuneApplied_ = false;
    bool nativeCam_ = false;  // driving the game's Photo Mode camera instead of a scripted one
    bool cutscenePlaying_ = false;
    bool enteredInCutscene_ = false;
    bool cutsceneAutoPaused_ = false;
    int lostTicks_ = 0;       // consecutive ticks where the camera we must own is not on screen
    bool appliedPaused_ = false;
    bool appliedHardPause_ = true;
    int frameSkipRemaining_ = 0;
    float settleSec_ = 0.0f;  // held time runs this long after a pose changed, else nobody would see it
    bool photoReleased_ = false;       // the same in the native Photo Mode: we opened the locks of the game
    StudioCast studio_{};
    RealBox realBox_{};
    bool darkWorld_ = false; // the stage holds midnight
    float darkSec_ = 0.0f;   // it holds this long after the view closed: FreeCam closes before Photo Mode opens
    float appliedTimeScale_ = 1.0f;
    bool foldHeld_ = false;           // we switched the game's time fold to "least wins" (time_fold.h)
    bool foldHeldInCutscene_ = false;
    int appliedPhotoFilterIndex_ = 0;
    float appliedPhotoFilterStrength_ = 1.0f;
    bool appliedHudHidden_ = false;
    bool appliedPlayerVisible_ = true;
    bool appliedPlayerInvincible_ = false;
    bool appliedClockPaused_ = false;
    int appliedWeatherIndex_ = s6::world::kGameWeather;
    uint32_t gameWeatherType_ = 0u;   // shown by the game before our first weather, 0 = unknown
    bool timeHeld_ = false;
    float gameClockHours_ = 12.0f;    // clock of the game before our first change
    float clockHours_ = 12.0f;
    float sunriseHours_ = s6::world::kDefaultSunrise;
    float sunsetHours_ = s6::world::kDefaultSunset;
    float appliedWetness_ = -1.0f;
    float appliedPuddle_ = -1.0f;
    bool appliedFreezeNpcs_ = false;
    int npcProbe_ = 0;
    std::vector<vise::NativeHandle> frozenNpcs_;

    vise::NativeHandle headlightCar_{}; // kept while the view is closed: Photo Mode opens after FreeCam closed
    int headlightsAsked_ = 0;
    int headlightsBefore_ = 0;          // state that the game had, given back
    bool headlightsHeld_ = false;

    // 2-frame differential cutout mask state & safety auto-restore counter.
    std::vector<vise::NativeHandle> hiddenMaskEntities_;
    int maskHiddenTicks_ = 0;
    uint32_t lastAckedMaskPhase_ = 0u;
    std::vector<s6::lights::SpotCascadeNode> cascadeScratch_;

    bool playerValid_ = false;
    bool inVehicle_ = false;
    float playerPos_[3]{};
    float playerHeadingRad_ = 0.0f;
    std::string lastStatus_ = "Standby";
};

} // namespace vc
