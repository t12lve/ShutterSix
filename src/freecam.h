// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Thread-safe FreeCam, Optics, Path, Light Rig, Capture Handshake, and IPC orchestration
// bridging render/input thread and script thread.

#include "config.h"
#include "lights/light_rig.h"
#include "paths/shot_presets.h"
#include "paths/spline_path.h"
#include "rage/rage_runtime.h"
#include "rage_cam_session.h"
#include "waypoints.h"

#include <Windows.h>

#include <array>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vc::FreeCam {

void Initialize(const std::filesystem::path& moduleDir, const Config& cfg);
void OnConfigReloaded(const Config& cfg);

// Called each frame on the render thread (or background pump thread in ReShade Pipe mode).
void TickRender(const Config& cfg, float dt, bool focused, bool textInputActive = false);

// Synchronizes Local\ShutterSix_IPC_v1 (asiHeartbeat, telemetry, capture handshake, mask phase).
void SyncIpc(const Config& cfg, HWND gameHwnd, bool drawerOpen);

// Pure watchdog helper (testable without linking freecam.cpp).
inline constexpr bool IsTickTimestampFresh(uint64_t nowMs, uint64_t lastTickMs, uint64_t maxAgeMs = 350u) noexcept {
    if (lastTickMs == 0u || nowMs < lastTickMs) {
        return false;
    }
    return (nowMs - lastTickMs) <= maxAgeMs;
}

// Returns true when the script thread ticked within maxAgeMs (dead-man safety watchdog).
bool IsScriptTickFresh(uint64_t maxAgeMs = 350u) noexcept;

// Force-releases input capture immediately if the script thread stalled (never lock user out).
void ForceReleaseInput() noexcept;

// Returns true once when ShutterSix_Pipe cleared kDrawerOpen via its Close button.
bool ConsumePipeDrawerCloseRequest() noexcept;

// Returns true once when the Telemetry Strip checkbox was clicked in ShutterSix_Pipe.
bool ConsumePipeTelemetryToggleRequest() noexcept;

// True while the Keys tab waits for a key: hotkeys and camera keys pause so the key only gets bound.
bool IsKeyCaptureActive() noexcept;
// Standalone drawer (same process): sets the capture state directly.
void SetKeyCapture(bool active) noexcept;

// Returns true when ShutterSix_Pipe.addon64 is loaded or actively heartbeating via IPC.
bool IsPipeActive() noexcept;

// Returns the exact swapchain HWND published by ShutterSix_Pipe via IPC (0 if unavailable).
uint64_t GetPipeGameHwnd() noexcept;

// Sends a discreet toast through IPC to ShutterSix_Pipe (and local Rangefinder UI in Standalone mode).
// tone: 0 = Neutral, 1 = Active, 2 = Success.
void PushIpcToast(const char* label, const char* value, uint8_t tone = 1u) noexcept;

// Appends a concise timestamped diagnostic line to %LOCALAPPDATA%\ShutterSix\ShutterSix.log.
void LogEvent(const char* fmt, ...) noexcept;

// Last sampled input snapshot for live HUD telemetry diagnostics.
CamInput GetLastInput();

// Async commands queued for execution on the active RAGE script thread.
void Toggle();
void SetActive(bool active);
void ResetToPlayer();
void TeleportPlayerHere(bool snapGround);
void JumpToWaypoint(const Waypoint& wp);
void TeleportToWaypoint(const Waypoint& wp, bool snapGround);

void SetSpeed(float speed);
void SetFov(float fovDeg);
void SetRoll(float rollDeg);
void SetNearClip(float nearClip);
void SetCameraPose(float x,
                   float y,
                   float z,
                   float pitchDeg,
                   float yawDeg,
                   float rollDeg,
                   float fovDeg,
                   float nearClip,
                   bool activateIfNeeded = true);

// Thread-safe IPC patch queue (applied inside SyncIpc right before committing to shared memory).
void PatchPipeIpc(std::function<void(s6::ipc::ShutterSixIpcBlock&)> patchFn);
s6::ipc::ShutterSixIpcBlock GetIpcSnapshot();
void SetMcpBridgeActive(bool active) noexcept;
void SetMcpClientActivity(bool activeNow) noexcept;
void ClearMcpClientActivity() noexcept;
bool IsMcpClientConnected() noexcept;
std::filesystem::path GetDataDir();

// Live runtime toggles (initialized from Config, editable in UI and preserved across ticks).
void SetDamping(float damping);
float Damping();
void SetFreezePlayer(bool freeze);
bool FreezePlayer();
void SetUpdateStreamingFocus(bool enabled);
bool UpdateStreamingFocus();
void SetTeleportGroundSnap(bool enabled);
bool TeleportGroundSnap();

// ShutterSix extended controls (optics, timestop, atmosphere, actor basics).
void SetFoliageLodPersist(bool enabled);
void SetNativeDofDisabled(bool disabled);
void SetRemoveLetterbox(bool removed);
void ToggleTimestop();
void SetTimestop(bool paused, bool hardPause = false);
void SetCutsceneAutoPause(bool enabled);
void SetPhotoFilter(int index, float strength);
void SetFrameGuides(int presetIndex, bool ruleOfThirds, bool centerMark);
void SetTimeScale(float scale);
void QueueFrameSkip(int count = 1);
void ToggleGameHud();
void SetGameHudHidden(bool hidden);
void SetTimeOfDay(bool overrideEnabled, float hours);
void SetTimeCycleSpeed(float hoursPerSecond); // > 0 runs the day from the time on screen, 0 holds it
void SetClockPaused(bool paused);
void SetWeatherIndex(int index);
void SetWetnessOverride(float wetness);
void SetPuddleOverride(float level);
void SetPlayerVisible(bool visible);
void SetPlayerInvincible(bool invincible);
void SetFreezeNpcs(bool freeze);
void SetHeadlights(int state); // of the vehicle of the player or the last one: 0 = the game, 1 = on, 2 = off
void RepositionPlayer(float x, float y, float z, float headingDeg);

// Poses and expressions. actor: StudioCast::kCharacter, or the number of a ped in SessionSnapshot::cast.
void PlayPose(int actor, int pose); // s6::world::kPoses, 0 stops it
void SetFaceMarks(int actor, uint32_t marks); // s6::world::kMarks, one bit for each, 0 = clean
void PlayFace(int actor, int face); // s6::world::kFaces, 0 gives the face back to the game
void CopyPoseToEveryone(int actor); // the pose and the expression of that actor, for the character and the whole cast
void TurnToCamera(int actor);
void LookAtCamera(int actor, bool enable);
void MoveActor(int actor, float right, float forward, float turnDeg); // metres, as the camera sees them
void SetHandItem(int actor, int hand, int item); // StudioCast::Hand, s6::world::kHandItems, 0 = empty
void AddPed(int model, bool atCamera); // s6::world::kPedModels. In front of the camera, or beside the character
void AddPedModel(const std::string& name, bool atCamera); // any person of the game, see s6::world::IsModelName
void RemovePed(int actor);
void ClearCast();
bool StageSituation(int index); // s6::world::kSituations

// Capture shutter trigger (bumps IPC captureReqSeq).
void TriggerShutter();

// Camera slots 1..5 (0-based index).
bool SaveSlot(size_t slotIndex);
bool RecallSlot(size_t slotIndex);
std::array<CameraSlot, kNumCameraSlots> GetSlots();

// Saved scenes.
std::vector<std::string> SceneNames();
bool SaveScene(const std::string& name);  // the current camera, sky, look and lights
bool LoadScene(size_t index, bool here);  // here: around the character, else at the saved place
bool LoadStudio(size_t index);            // only the walls and the lights of the scene, around the character
bool DeleteScene(size_t index);

// Current video shot. It stays outside Paths() until KeepShot; play and scrub it with kShotPath as the index.
inline constexpr size_t kShotPath = static_cast<size_t>(-1);
s6::paths::Shot GetShot();
void UpdateShot(const std::function<void(s6::paths::Shot&)>& edit);
void MarkShot(bool end);  // stores the camera on screen as start or end
bool ToggleShot();        // starts or stops the shot. False when it is not framed yet
bool IsShotPlaying();
int KeepShot();           // copies the shot into Paths() and returns its index, -1 when it is not framed yet

// ShutterSix Stage: walls, volumes and lamps around a subject.
s6::stage::Stage GetStage();
void EditStage(const std::function<void(s6::stage::Stage&)>& edit);
void SetStage(const s6::stage::Stage& stage);
void PushStageRequest(const s6::stage::Request& request); // a toast tells when it is refused
bool ToggleStage(); // hides or shows it all. false = there is nothing on screen to hide or show

// Camera paths & studio lights accessors.
s6::paths::PathManager& Paths();
void SetPathPlaying(bool playing, size_t pathIndex = 0, bool loop = false);
void ScrubPath(size_t pathIndex, double timeSec);
bool IsPathPlaying();

s6::lights::LightRig& ActiveRig();
void SetActiveRig(const s6::lights::LightRig& rig);

// Benchmark waypoints management (legacy ViceCam compatibility).
const std::vector<Waypoint>& Waypoints();
bool SaveCurrentAsWaypoint(const std::string& name);
bool OverwriteWaypoint(size_t index);
bool DeleteWaypoint(size_t index);
void StepWaypoint(int delta);
void SetAutoCycle(bool enabled, float intervalSec);
bool IsAutoCycleEnabled();
float AutoCycleInterval();
int ActiveWaypointIndex();
void SetHideMenuDuringTour(bool hide);
bool HideMenuDuringTour();

SessionSnapshot GetSnapshot();
SessionControls GetControls();
rage::RuntimeStatus GetRuntimeStatus();
const char* RuntimeName(); // "VISE" or "Standalone ASI"
bool IsActive();

// DLL_PROCESS_DETACH: loader-lock safe teardown.
void RestoreForProcessExit();

} // namespace vc::FreeCam
