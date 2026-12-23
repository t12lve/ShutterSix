// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shared pure-ImGui Precision Rangefinder UI for ShutterSix.
// Zero DX12 / Win32 / VISE coupling so BOTH:
//   - ShutterSix.asi (Standalone DX12 fallback: PIPE: STANDALONE)
//   - ShutterSix_Pipe.addon64 (ReShade 6.8+ overlay: PIPE: RESHADE)
// render the exact same 320px Right Drawer and 28px Minimal Telemetry Strip.

#include "../ipc/shuttersix_ipc.h"
#include "../keybinds.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct ImFont;

namespace s6::ui {

enum class DrawerTab : uint8_t {
    Optics  = 0,
    Color   = 1,
    Capture = 2,
    Rig     = 3,
    Keys    = 4,
};

struct CameraSlotUi {
    bool valid = false;
    float focalMm = 35.0f;
    float vFovDeg = 50.0f;
};

struct RangefinderViewModel {
    // Pipeline & display context
    bool isReshadePipe = false;
    bool freecamActive = false;
    bool drawerOpen = true;
    bool telemetryVisible = true;
    int hudCorner = 3;                      // telemetry strip: vc::HudCorner (3 = bottom left)
    bool keyCapture = false;                // Keys tab is waiting for a key (UI-owned, sent to the ASI)
    std::filesystem::path dataDir;          // folder of ShutterSix.ini
    float uiScale = 1.0f;
    uint32_t viewportW = 1920u;
    uint32_t viewportH = 1080u;
    uint32_t nativeW = 1920u;
    uint32_t nativeH = 1080u;
    uint32_t hotsampleW = 0u;
    uint32_t hotsampleH = 0u;
    float frametimeMs = 0.0f;

    // Camera telemetry & optics
    float pos[3]{};
    float rot[3]{}; // pitch, yaw, roll (deg)
    float vFovDeg = 50.0f;
    float focalMm = 25.73f;
    float nearClip = 0.05f;
    float speed = 1.0f;
    float damping = 8.0f;
    float padLookRate = 120.0f;  // gamepad right-stick look speed (deg/s)
    float responseExpo = 0.6f;   // gamepad stick and trigger curve (0=linear .. 1=cubic)
    float padStickSens = 0.35f;  // multipliers on the gamepad only
    float padTriggerSens = 0.35f;
    float padDpadSens = 0.35f;
    bool padDji = false;         // DJI remote layout (Mode 2)
    float mouseSens = 0.08f;     // mouse look sensitivity (deg/count)
    bool freezePlayer = true;
    bool foliageLodPersist = false;
    bool nativeDofDisabled = false;
    bool gameHudHidden = false;
    bool letterboxRemoved = false;
    bool focusLossGuard = false;
    bool mcpEnabled = false;
    bool mcpBridgeActive = false;
    bool mcpClientConnected = false;
    bool timePaused = false;
    bool useHardPause = true;
    bool cutscenePlaying = false;
    bool cutsceneAutoPause = true;
    float timeScale = 1.0f;
    int frameSkipCount = 1;

    // GTA VI Native Photo Mode Filters (timecycle modifiers)
    int photoFilterIndex = 0;         // 0=Off, 1..12 = s6::optics::kPhotoFilters
    float photoFilterStrength = 1.0f; // 0.0..1.0

    // Non-destructive Composition Framing Guides (overlay only, never baked into captures)
    int frameGuidePreset = 0;         // 0=Off, 1..5 = s6::optics::kFrameGuides
    bool guideRuleOfThirds = false;
    bool guideCenterMark = false;

    // Atmosphere & world
    float timeOfDayHours = 12.0f; // held by the user when timeOverride, else the clock of the game
    bool timeOverride = false;
    float timeCycleSpeed = 0.0f;  // game hours per real second, 0 = the time holds
    float sunriseHours = 7.0f;
    float sunsetHours = 18.25f;
    int weatherIndex = -1; // -1=game, else s6::world::kWeathers
    float wetness = 0.0f;
    float puddles = 0.0f;

    // Shader / optics uniforms
    int fisheyeMode = 0; // 0=Off, 1=Stereographic, 2=Equidistant, 3=Equisolid
    float fisheyeStrength = 0.0f;
    bool fisheyeCircular = false;
    float fisheyeChromatic = 0.0f;
    bool opticalDofEnabled = false;
    float dofFocusDist = 0.1f;
    float dofApertureFStop = 2.8f;
    float dofFocusUv[2]{ 0.5f, 0.5f };
    bool clickToFocusActive = false;
    float grainIntensity = 0.0f;
    float vignetteIntensity = 0.0f;
    bool bypassAllShaders = false;

    // DLSS 5 Neural Rendering
    bool nrDetected = false;       // Neural Rendering available (VODKA live, ReShade tech, or Standalone ready)
    bool nrModuleLoaded = false;   // the DLSS 5 file is loaded, but the game does not run it
    bool nrStandaloneMode = false; // true when running Standalone ReShade NR (VODKA NR is off)
    int nrMode = 0; // 0=Off, 1=Live, 2=CaptureOnly
    int nrWarmupFrames = 8;
    float nrIntensity = 1.0f;
    int nrFilterPreset = 0;           // s6::optics::NrFilterPreset (0=Standard .. 6=Custom)
    int nrPasses = 1;                 // 1..3 user-selected passes
    int nrStyle = 0;                  // 0=Standard, 1=Natural, 2=Cinematic
    float nrLocalStructure = 1.0f;    // 0.0..2.0
    float nrLocalTone = 1.0f;         // 0.0..2.0
    float nrSkinStructure = -1.0f;    // -1.0 = auto, or 0.0..2.0
    bool nrUseAutoMask = true;
    bool nrMultipassCaptureOnly = false;
    bool nrOverrideTuning = false;
    bool nrAllowStandalone = true;
    int nrActivePasses = 0;           // live feedback from pipe (0..3)
    uint8_t nrHookState = 0u;         // live capability bits from pipe

    // 3D LUT library
    std::vector<std::string> lutNames;
    std::vector<std::string> lutCategories;
    int selectedLutIndex = -1;
    std::string activeLutName;
    float lutIntensity = 1.0f;
    bool lutLoaded = false;

    // Capture settings & state
    bool captureExr = true;
    bool captureTiff = false;
    bool capturePng = true;
    bool captureDepth = true;
    bool captureMask = false;
    bool captureDualNr = false;
    bool captureMetadataJson = true;
    int maskTarget = 0; // 0=None,1=Player,2=Vehicle,3=NPCs
    bool captureBusy = false;
    std::string captureStatusText = "Ready";
    std::string captureDir;

    // Save slots 1..5
    CameraSlotUi slots[5]{};

    // Otis_Inf Catmull-Rom Camera Paths
    std::vector<std::string> pathNames;
    int activePathIndex = -1;
    int nodeCount = 0;
    bool pathPlaying = false;
    bool pathLoop = false;
    bool pathPlayerRelative = false;
    float pathScrubT = 0.0f;
    float pathTotalDuration = 0.0f;
    float shakeAmplitude = 0.0f;
    float shakeFrequency = 1.0f;
    float nodeDurationSec = 3.0f;
    bool nodeEaseInOut = true;

    // Custom Studio Lights
    std::vector<std::string> lightNames;
    int selectedLightIndex = -1;
    bool dimAmbient = false;
    float ambientDimAmount = 0.5f;
    bool lightEnabled = true;
    int lightType = 0;       // 0=Point, 1=Spot
    int lightAttachMode = 0; // 0=World, 1=CameraRelative, 2=SubjectRelative
    bool lightUseKelvin = true;
    float lightKelvin = 5600.0f;
    float lightRgb[3]{ 1.0f, 1.0f, 1.0f };
    float lightIntensity = 1.0f;
    float lightRange = 10.0f;
    float lightInnerConeDeg = 18.0f;
    float lightOuterConeDeg = 35.0f;
    bool lightCastShadows = false;

    // Actor basics
    bool playerVisible = true;
    bool playerInvincible = false;
    bool freezeNpcs = false;
    bool p3BonePoseStubEnabled = false;

    // Optional hotkey labels shown in footer/header hints
    std::string runtimeLabel = "STANDALONE";

    // Sync helpers for ShutterSixIpcBlock
    void SyncFromIpc(const s6::ipc::ShutterSixIpcBlock& ipc) noexcept;
    void WriteToIpc(s6::ipc::ShutterSixIpcBlock& ipc) const noexcept;
};

struct RangefinderCallbacks {
    // Optics / Camera
    std::function<void()> onToggleFreecam;
    std::function<void()> onResetCamera;
    std::function<void()> onTeleportPlayer;
    std::function<void(float focalMm)> onFocalChanged;
    std::function<void(float vFovDeg)> onVFovChanged;
    std::function<void(float rollDeg)> onRollChanged;
    std::function<void(float speed)> onSpeedChanged;
    std::function<void(float damping)> onDampingChanged;
    std::function<void(float nearClip)> onNearClipChanged;
    std::function<void(int slotIndex)> onSaveSlot;
    std::function<void(int slotIndex)> onRecallSlot;

    // Color / LUT / DLSS 5
    std::function<void()> onReloadLuts;
    std::function<void()> onNrFilterChanged;

    // Capture / Hotsampling / Time
    std::function<void()> onCaptureShutter;
    std::function<void()> onOpenCaptureFolder;
    std::function<void(uint32_t w, uint32_t h)> onApplyHotsample;
    std::function<void()> onRestoreNativeRes;
    std::function<void(int frames)> onFrameSkip;
    std::function<void()> onToggleTelemetry;
    // ShutterSix.asi owns these two states, the drawer asks it to flip them.
    std::function<void()> onToggleTimestop;
    std::function<void()> onToggleGameHud;
    // Gives time of day, weather, wetness and puddles back to the game.
    std::function<void()> onReleaseWorld;

    // Paths / Dolly Cam
    std::function<void(const std::string& name)> onPathCreate;
    std::function<void(int pathIndex)> onPathDelete;
    std::function<void()> onPathAppendNode;
    std::function<void()> onPathInsertNode;
    std::function<void()> onPathReplaceNode;
    std::function<void()> onPathDeleteNode;
    std::function<void()> onPathTogglePlay;
    std::function<void(float t)> onPathScrub;
    std::function<void()> onPathSaveJson;
    std::function<void()> onPathLoadJson;

    // Studio Lights
    std::function<void(int lightType)> onLightAdd;
    std::function<void(int lightIndex)> onLightDelete;
    std::function<void()> onLightSaveRig;
    std::function<void()> onLightLoadRig;

    // Actor reposition
    std::function<void(float dx, float dy, float dz, float dHeadingDeg)> onActorNudge;

    // Lifecycle / IPC flush
    std::function<void()> onStateDirty;
    std::function<void()> onCloseDrawer;
};

struct RangefinderUiState {
    DrawerTab activeTab = DrawerTab::Optics;
    int selectedHotsamplePreset = 4; // 4 = 4K
    int customW = 3840;
    int customH = 2160;
    char newPathName[64] = "Path 1";
    std::vector<s6::keys::Row> keyRows;
    bool keysLoaded = false;
    int keyListening = -1;                  // row waiting for a key, -1 = none
    bool keyArmed = false;                  // true once all keys were released after the click
    bool keyHold = false;                   // a key was just bound: keep hotkeys blocked until it is released
    bool nrTuningExpanded = false;          // DLSS 5 Fine Tuning & Custom Filter section
};

enum class ToastTone : uint8_t {
    Neutral = 0, // muted slate #5E6570 (toggle off / neutral info)
    Active  = 1, // Leica red #C2412D (toggle on / action / capture)
    Success = 2, // sage #6E9E75 (saved / captured)
};

// Thread-safe discreet Rangefinder toast notification (deduped by key, max 4 visible, auto-hidden on capture).
void PushToast(const char* label,
               const char* value,
               ToastTone tone = ToastTone::Active,
               const char* dedupeKey = nullptr);

// Render stacked top-right toasts (shifts left of the 320px Right Drawer when open; deduplicates per frame).
void RenderToasts(bool drawerOpen,
                  bool captureBusy,
                  float uiScale = 1.0f,
                  uint32_t viewportW = 0u,
                  ImFont* monoFont = nullptr);

// Render the 320px docked Right Drawer.
void RenderRangefinderDrawer(RangefinderViewModel& vm,
                             const RangefinderCallbacks& cb,
                             RangefinderUiState& state);

// Render non-destructive composition framing guides (aspect matte, rule of thirds, center mark) behind UI.
void RenderFramingGuides(const RangefinderViewModel& vm);

// Render the 28px Minimal Telemetry Strip.
void RenderTelemetryStrip(const RangefinderViewModel& vm,
                          ImFont* monoFont = nullptr);

// Convenience entry point for hosts driven directly by ShutterSixIpcBlock (e.g. ShutterSix_Pipe.addon64).
void RenderRangefinderFromIpc(s6::ipc::ShutterSixIpcBlock& ipc,
                              const RangefinderCallbacks& cb,
                              RangefinderUiState& state,
                              bool renderDrawer,
                              bool renderTelemetry,
                              uint32_t viewportW,
                              uint32_t viewportH);

} // namespace s6::ui
