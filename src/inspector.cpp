// SPDX-License-Identifier: GPL-3.0-or-later
#include "inspector.h"

#include "dxgi_hook.h"
#include "freecam.h"
#include "hotsample.h"
#include "lights/light_rig.h"
#include "mcp/mcp_bridge.h"
#include "pipe/pipe_viewport.h"
#include "optics/focal_math.h"
#include "paths/spline_path.h"
#include "ui/drawer_state.h"
#include "ui/rangefinder_ui.h"
#include "update_check.h"
#include "world/ped_catalog.h"

#include <imgui.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace vc::Inspector {

namespace {

bool g_isOpen = false;
s6::ui::RangefinderUiState g_uiState{};
s6::ui::RangefinderViewModel g_vm{};

s6::paths::PathNode MakeNodeFromCamera(const CamState& cam, const s6::ui::RangefinderViewModel& vm) {
    s6::paths::PathNode n{};
    n.x = cam.pos[0];
    n.y = cam.pos[1];
    n.z = cam.pos[2];
    n.pitch = cam.pitch;
    n.yaw = cam.yaw;
    n.roll = cam.roll;
    n.vFovDeg = cam.fov;
    n.overrideTimeOfDay = false;
    n.timeOfDayHours = vm.timeOfDayHours;
    n.lutIntensity = vm.lutIntensity;
    n.dofFocusDist = vm.dofFocusDist;
    n.dofAperture = vm.dofApertureFStop;
    n.fisheyeStrength = vm.fisheyeStrength;
    n.durationSec = vm.nodeDurationSec;
    n.easeInOut = vm.nodeEaseInOut;
    return n;
}

void SyncVmFromRuntime(const Config& config) {
    const SessionSnapshot snap = FreeCam::GetSnapshot();
    const SessionControls ctrl = FreeCam::GetControls();
    const auto slots = FreeCam::GetSlots();
    const s6::hotsample::HotsampleState hs = s6::hotsample::GetState();

    g_vm.isReshadePipe = FreeCam::IsPipeActive();
    g_vm.runtimeLabel = FreeCam::RuntimeName();
    const auto upd = s6::update::GetAvailableUpdate();
    g_vm.updateMajor = upd.major;
    g_vm.updateMinor = upd.minor;
    g_vm.updatePatch = upd.patch;
    g_vm.freecamActive = snap.active;
    g_vm.drawerOpen = true;
    g_vm.telemetryVisible = (config.hudMode != HudMode::Hidden);
    g_vm.nativeW = hs.nativeW > 0u ? hs.nativeW : g_vm.viewportW;
    g_vm.nativeH = hs.nativeH > 0u ? hs.nativeH : g_vm.viewportH;
    g_vm.hotsampleW = hs.active ? hs.targetW : 0u;
    g_vm.hotsampleH = hs.active ? hs.targetH : 0u;
    g_vm.hudCorner = static_cast<int>(config.hudCorner);

    g_vm.pos[0] = snap.cam.pos[0];
    g_vm.pos[1] = snap.cam.pos[1];
    g_vm.pos[2] = snap.cam.pos[2];
    g_vm.rot[0] = snap.cam.pitch;
    g_vm.rot[1] = snap.cam.yaw;
    g_vm.rot[2] = snap.cam.roll;
    g_vm.vFovDeg = snap.cam.fov;
    g_vm.focalMm = s6::optics::VFovDegToFocalMm(snap.cam.fov);
    g_vm.nearClip = ctrl.nearClip;
    g_vm.speed = snap.cam.speed;
    g_vm.damping = FreeCam::Damping();
    g_vm.padLookRate = config.padLookRate;
    g_vm.responseExpo = config.responseExpo;
    g_vm.mouseSens = config.mouseSens;
    g_vm.padStickSens = config.padStickSens;
    g_vm.padTriggerSens = config.padTriggerSens;
    g_vm.padDpadSens = config.padDpadSens;
    g_vm.padDji = config.padDji;
    g_vm.freezePlayer = FreeCam::FreezePlayer();
    g_vm.foliageLodPersist = ctrl.foliageLodPersist;
    g_vm.nativeDofDisabled = ctrl.nativeDofDisabled;
    g_vm.letterboxRemoved = ctrl.removeLetterbox;
    g_vm.gameHudHidden = ctrl.gameHudHidden;
    g_vm.focusLossGuard = Input::IsFocusLossGuardEnabled();
    g_vm.mcpEnabled = config.mcpEnabled;
    g_vm.mcpBridgeActive = s6::mcp::IsRunning();
    g_vm.mcpClientConnected = s6::mcp::IsClientConnected();
    g_vm.timePaused = ctrl.timePaused;
    g_vm.useHardPause = ctrl.hardPause;
    g_vm.cutscenePlaying = snap.cutscenePlaying;
    g_vm.cutsceneAutoPause = ctrl.cutsceneAutoPause;
    g_vm.photoFilterIndex = ctrl.photoFilterIndex;
    g_vm.photoFilterStrength = ctrl.photoFilterStrength;
    g_vm.frameGuidePreset = ctrl.frameGuidePreset;
    g_vm.guideRuleOfThirds = ctrl.guideRuleOfThirds;
    g_vm.guideCenterMark = ctrl.guideCenterMark;
    g_vm.timeScale = ctrl.timeScale;
    g_vm.timeOfDayHours = ShownTimeOfDay(ctrl, snap);
    g_vm.timeOverride = ctrl.overrideTimeOfDay;
    g_vm.timeCycleSpeed = ctrl.timeCycleSpeed;
    g_vm.stage = ctrl.stage;
    g_vm.sunriseHours = snap.sunriseHours;
    g_vm.sunsetHours = snap.sunsetHours;
    g_vm.weatherIndex = ctrl.weatherIndex;
    g_vm.wetness = ctrl.wetnessOverride >= 0.0f ? ctrl.wetnessOverride : 0.0f;
    g_vm.puddles = ctrl.puddleOverride >= 0.0f ? ctrl.puddleOverride : 0.0f;
    g_vm.playerVisible = ctrl.playerVisible;
    g_vm.playerInvincible = ctrl.playerInvincible;
    g_vm.freezeNpcs = ctrl.freezeNpcs;
    g_vm.headlights = ctrl.headlights;
    if (g_vm.captureDir.empty()) {
        g_vm.captureDir = config.captureDir;
    }

    for (size_t i = 0; i < 5 && i < slots.size(); ++i) {
        g_vm.slots[i].valid = slots[i].valid;
        g_vm.slots[i].vFovDeg = slots[i].vFovDeg;
        g_vm.slots[i].focalMm = s6::optics::VFovDegToFocalMm(slots[i].vFovDeg);
    }

    // Paths
    const auto& paths = FreeCam::Paths().GetPaths();
    g_vm.pathNames.clear();
    g_vm.pathNames.reserve(paths.size());
    for (const auto& p : paths) {
        g_vm.pathNames.push_back(p.name);
    }
    if (paths.empty()) {
        g_vm.activePathIndex = -1;
        g_vm.nodeCount = 0;
        g_vm.pathTotalDuration = 0.0f;
    } else {
        g_vm.activePathIndex = std::clamp(g_vm.activePathIndex < 0 ? 0 : g_vm.activePathIndex,
                                          0, static_cast<int>(paths.size()) - 1);
        const auto& activePath = paths[static_cast<size_t>(g_vm.activePathIndex)];
        g_vm.nodeCount = static_cast<int>(activePath.nodes.size());
        g_vm.pathTotalDuration = s6::paths::PathManager::TotalDuration(activePath);
        g_vm.pathLoop = activePath.loop;
        g_vm.pathPlayerRelative = activePath.playerRelative;
        g_vm.shakeAmplitude = activePath.shakeAmplitude;
        g_vm.shakeFrequency = activePath.shakeFrequency;
    }
    g_vm.shotPlaying = FreeCam::IsShotPlaying();
    g_vm.pathPlaying = FreeCam::IsPathPlaying() && !g_vm.shotPlaying;

    g_vm.sceneNames = FreeCam::SceneNames();
    g_vm.characterPose = snap.character.pose;
    g_vm.characterFace = snap.character.face;
    g_vm.characterMarks = snap.character.marks;
    g_vm.characterRightHand = snap.character.hands[StudioCast::kRight];
    g_vm.characterLeftHand = snap.character.hands[StudioCast::kLeft];
    g_vm.cast.clear();
    for (const StudioCast::Actor& a : snap.cast) {
        s6::ui::CastMemberUi member{ std::to_string(g_vm.cast.size() + 1), a.pose, a.face, a.marks,
                                         a.hands[StudioCast::kRight], a.hands[StudioCast::kLeft] };
        if (!a.modelName.empty()) member.name += ". " + a.modelName;
        for (const s6::world::PedModel& m : s6::world::kPedModels) {
            if (m.model == a.model) {
                member.name += std::string(". ") + m.label;
            }
        }
        member.name += a.ped.valid() ? "" : " (loading)";
        g_vm.cast.push_back(std::move(member));
    }

    const s6::paths::Shot shot = FreeCam::GetShot();
    g_vm.shotType = static_cast<int>(shot.type);
    g_vm.shotDistanceM = shot.distanceM;
    g_vm.shotAngleDeg = shot.angleDeg;
    g_vm.shotDurationSec = shot.durationSec;
    g_vm.shotEase = shot.ease;
    g_vm.shotHasStart = shot.hasStart;
    g_vm.shotHasEnd = shot.hasEnd;

    // Active studio light rig
    const s6::lights::LightRig& rig = FreeCam::ActiveRig();
    g_vm.dimAmbient = rig.dimAmbient;
    g_vm.ambientDimAmount = rig.ambientDimAmount;
    g_vm.lightNames.clear();
    g_vm.lightNames.reserve(rig.lights.size());
    g_vm.lightOn.clear();
    for (const auto& l : rig.lights) {
        g_vm.lightNames.push_back(l.name);
        g_vm.lightOn.push_back(l.enabled ? 1 : 0);
    }
    if (rig.lights.empty()) {
        g_vm.selectedLightIndex = -1;
    } else {
        g_vm.selectedLightIndex = std::clamp(g_vm.selectedLightIndex < 0 ? 0 : g_vm.selectedLightIndex,
                                             0, static_cast<int>(rig.lights.size()) - 1);
        const auto& l = rig.lights[static_cast<size_t>(g_vm.selectedLightIndex)];
        g_vm.lightType = static_cast<int>(l.type);
        g_vm.lightAttachMode = static_cast<int>(l.attachMode);
        g_vm.lightUseKelvin = l.useKelvin;
        g_vm.lightKelvin = l.kelvin;
        g_vm.lightRgb[0] = l.rgb[0];
        g_vm.lightRgb[1] = l.rgb[1];
        g_vm.lightRgb[2] = l.rgb[2];
        g_vm.lightIntensity = l.intensity;
        g_vm.lightRange = l.range;
        g_vm.lightInnerConeDeg = l.innerConeDeg;
        g_vm.lightOuterConeDeg = l.outerConeDeg;
        g_vm.lightCastShadows = l.castShadows;
    }
}

// Sends to the runtime only what the user changed: a control that nobody touched never overrides the game.
void ApplyEdits(const s6::drawer::State& a, const s6::drawer::State& b) {
    if (a.vFovDeg != b.vFovDeg) FreeCam::SetFov(b.vFovDeg);
    if (a.rollDeg != b.rollDeg) FreeCam::SetRoll(b.rollDeg);
    if (a.speed != b.speed) FreeCam::SetSpeed(b.speed);
    if (a.damping != b.damping) FreeCam::SetDamping(b.damping);
    if (a.padLookRate != b.padLookRate || a.responseExpo != b.responseExpo || a.mouseSens != b.mouseSens) {
        DxgiHook::SetControlTuning(b.padLookRate, b.responseExpo, b.mouseSens);
    }
    if (a.padStickSens != b.padStickSens || a.padTriggerSens != b.padTriggerSens || a.padDpadSens != b.padDpadSens ||
        a.padDji != b.padDji) {
        DxgiHook::SetPadTuning(b.padStickSens, b.padTriggerSens, b.padDpadSens, b.padDji != 0);
    }
    if (a.nearClip != b.nearClip) FreeCam::SetNearClip(b.nearClip);
    if (a.foliageLodPersist != b.foliageLodPersist) FreeCam::SetFoliageLodPersist(b.foliageLodPersist != 0);
    if (a.nativeDofDisabled != b.nativeDofDisabled) FreeCam::SetNativeDofDisabled(b.nativeDofDisabled != 0);
    if (a.focusLossGuard != b.focusLossGuard) Input::SetFocusLossGuard(b.focusLossGuard != 0);
    if (a.mcpEnabled != b.mcpEnabled) DxgiHook::SetMcpEnabled(b.mcpEnabled != 0);
    if (a.useHardPause != b.useHardPause) FreeCam::SetTimestop(FreeCam::GetControls().timePaused, b.useHardPause != 0);
    if (a.cutsceneAutoPause != b.cutsceneAutoPause) DxgiHook::SetCutsceneAutoPause(b.cutsceneAutoPause != 0);
    if (a.photoFilterIndex != b.photoFilterIndex || a.photoFilterStrength != b.photoFilterStrength) {
        FreeCam::SetPhotoFilter(b.photoFilterIndex, b.photoFilterStrength);
    }
    if (a.frameGuidePreset != b.frameGuidePreset || a.guideRuleOfThirds != b.guideRuleOfThirds ||
        a.guideCenterMark != b.guideCenterMark) {
        FreeCam::SetFrameGuides(b.frameGuidePreset, b.guideRuleOfThirds != 0, b.guideCenterMark != 0);
    }
    if (a.timeScale != b.timeScale) FreeCam::SetTimeScale(b.timeScale);
    if (a.timeOfDayHours != b.timeOfDayHours || a.timeOverride != b.timeOverride) {
        FreeCam::SetTimeOfDay(b.timeOverride != 0, b.timeOfDayHours);
    }
    if (a.timeCycleSpeed != b.timeCycleSpeed) FreeCam::SetTimeCycleSpeed(b.timeCycleSpeed);
    if (a.weatherIndex != b.weatherIndex) FreeCam::SetWeatherIndex(b.weatherIndex);
    if (a.wetness != b.wetness) FreeCam::SetWetnessOverride(b.wetness);
    if (a.puddles != b.puddles) FreeCam::SetPuddleOverride(b.puddles);
    if (a.playerVisible != b.playerVisible) FreeCam::SetPlayerVisible(b.playerVisible != 0);
    if (a.playerInvincible != b.playerInvincible) FreeCam::SetPlayerInvincible(b.playerInvincible != 0);
    if (a.freezeNpcs != b.freezeNpcs) FreeCam::SetFreezeNpcs(b.freezeNpcs != 0);
    if (a.headlights != b.headlights) FreeCam::SetHeadlights(b.headlights);

    if (!(a.stage == b.stage)) {
        FreeCam::EditStage([&](s6::stage::Stage& stage) {
            if (a.stage.visible != b.stage.visible) stage.visible = b.stage.visible;
            if (a.stage.darkWorld != b.stage.darkWorld) stage.darkWorld = b.stage.darkWorld;
            for (int i = 0; i < stage.count && stage.count == a.stage.count; ++i) { // else the numbers moved
                const size_t n = static_cast<size_t>(i);
                if (!(a.stage.elements[n] == b.stage.elements[n])) {
                    stage.elements[n] = s6::stage::Sanitize(b.stage.elements[n]);
                }
            }
        });
    }

    if (a.nodeDurationSec != b.nodeDurationSec) g_vm.nodeDurationSec = b.nodeDurationSec;
    if (a.shotType != b.shotType || a.shotDistanceM != b.shotDistanceM || a.shotAngleDeg != b.shotAngleDeg ||
        a.shotDurationSec != b.shotDurationSec || a.shotEase != b.shotEase) {
        FreeCam::UpdateShot([&b](s6::paths::Shot& shot) {
            shot.type = static_cast<s6::paths::ShotType>(std::clamp(b.shotType, 0, s6::paths::kShotTypeCount - 1));
            shot.distanceM = b.shotDistanceM;
            shot.angleDeg = b.shotAngleDeg;
            shot.durationSec = b.shotDurationSec;
            shot.ease = b.shotEase != 0;
        });
    }

    // After a new selection the other fields still describe the previous path or light: do not copy them over.
    if (a.activePathIndex != b.activePathIndex) {
        g_vm.activePathIndex = b.activePathIndex;
    } else if (b.activePathIndex >= 0) {
        if (auto* p = FreeCam::Paths().GetPathMutable(static_cast<size_t>(b.activePathIndex))) {
            if (a.pathLoop != b.pathLoop) p->loop = b.pathLoop != 0;
            if (a.pathPlayerRelative != b.pathPlayerRelative) p->playerRelative = b.pathPlayerRelative != 0;
            if (a.shakeAmplitude != b.shakeAmplitude) p->shakeAmplitude = b.shakeAmplitude;
            if (a.shakeFrequency != b.shakeFrequency) p->shakeFrequency = b.shakeFrequency;
        }
    }

    // The switches of the light list, also of lights that are not selected. A count that changed means that the numbers
    // moved since the drawer read them: nothing about a light is applied then.
    s6::lights::LightRig rig = FreeCam::ActiveRig();
    const bool numbersKept = a.lightCount == static_cast<int>((std::min)(rig.lights.size(), static_cast<size_t>(s6::drawer::kMaxNames)));
    bool switched = false;
    for (int i = 0; numbersKept && i < a.lightCount; ++i) {
        if (a.lightOn[i] != b.lightOn[i]) {
            rig.lights[static_cast<size_t>(i)].enabled = b.lightOn[i] != 0;
            switched = true;
        }
    }
    if (switched) FreeCam::SetActiveRig(rig);

    if (a.selectedLightIndex != b.selectedLightIndex) {
        g_vm.selectedLightIndex = b.selectedLightIndex;
        return;
    }
    if (!numbersKept || b.selectedLightIndex < 0 || static_cast<size_t>(b.selectedLightIndex) >= rig.lights.size()) {
        return;
    }
    auto& l = rig.lights[static_cast<size_t>(b.selectedLightIndex)];
    if (a.lightType != b.lightType) l.type = static_cast<s6::lights::LightType>(b.lightType);
    if (a.lightAttachMode != b.lightAttachMode) l.attachMode = static_cast<s6::lights::LightAttachMode>(b.lightAttachMode);
    if (a.lightUseKelvin != b.lightUseKelvin) l.useKelvin = b.lightUseKelvin != 0;
    if (a.lightKelvin != b.lightKelvin) l.kelvin = b.lightKelvin;
    if (a.lightR != b.lightR) l.rgb[0] = b.lightR;
    if (a.lightG != b.lightG) l.rgb[1] = b.lightG;
    if (a.lightB != b.lightB) l.rgb[2] = b.lightB;
    if (a.lightIntensity != b.lightIntensity) l.intensity = b.lightIntensity;
    if (a.lightRange != b.lightRange) l.range = b.lightRange;
    if (a.lightInnerConeDeg != b.lightInnerConeDeg) l.innerConeDeg = b.lightInnerConeDeg;
    if (a.lightOuterConeDeg != b.lightOuterConeDeg) l.outerConeDeg = b.lightOuterConeDeg;
    if (a.lightCastShadows != b.lightCastShadows) l.castShadows = b.lightCastShadows != 0;
    FreeCam::SetActiveRig(rig);
}

// What the buttons do. Used by the standalone drawer and, through commands, by the ReShade drawer.
s6::ui::RangefinderCallbacks MakeCallbacks() {
    s6::ui::RangefinderCallbacks cb;
    cb.onToggleFreecam = []() { FreeCam::Toggle(); };
    cb.onResetCamera = []() { FreeCam::ResetToPlayer(); };
    cb.onTeleportPlayer = []() { FreeCam::TeleportPlayerHere(FreeCam::TeleportGroundSnap()); };
    cb.onSaveSlot = [](int slotIdx) {
        if (FreeCam::SaveSlot(static_cast<size_t>(slotIdx))) {
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "SLOT %d", slotIdx + 1);
            FreeCam::PushIpcToast(lbl, "SAVED", 2u);
        }
    };
    cb.onRecallSlot = [](int slotIdx) {
        if (FreeCam::RecallSlot(static_cast<size_t>(slotIdx))) {
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "SLOT %d", slotIdx + 1);
            FreeCam::PushIpcToast(lbl, "RECALLED", 0u);
        }
    };

    cb.onCaptureShutter = []() {
        FreeCam::TriggerShutter();
        FreeCam::PushIpcToast("SHUTTER", "CAPTURING", 2u);
    };
    cb.onOpenCaptureFolder = []() {
        if (!g_vm.captureDir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(g_vm.captureDir, ec);
            ShellExecuteA(nullptr, "open", g_vm.captureDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    };
    cb.onOpenUpdateUrl = []() {
        ShellExecuteW(nullptr, L"open", s6::update::kReleasesUrlW, nullptr, nullptr, SW_SHOWNORMAL);
    };
    cb.onApplyHotsample = [](uint32_t w, uint32_t h) {
        if (DxgiHook::ApplyHotsample(w, h)) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%ux%u", w, h);
            FreeCam::PushIpcToast("HOTSAMPLE", buf, 1u);
        }
    };
    cb.onRestoreNativeRes = []() {
        if (DxgiHook::RestoreNativeResolution()) {
            FreeCam::PushIpcToast("HOTSAMPLE", "NATIVE", 0u);
        }
    };
    cb.onFrameSkip = [](int frames) {
        FreeCam::QueueFrameSkip(frames);
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "+%d", frames);
        FreeCam::PushIpcToast("FRAME SKIP", buf, 0u);
    };

    cb.onToggleTelemetry = []() { DxgiHook::ToggleTelemetryStrip(); };
    cb.onToggleTimestop = []() { FreeCam::ToggleTimestop(); };
    cb.onToggleGameHud = []() { FreeCam::ToggleGameHud(); };
    cb.onReleaseWorld = []() {
        FreeCam::SetTimeOfDay(false, 12.0f);
        FreeCam::SetWeatherIndex(-1);
        FreeCam::SetWetnessOverride(-1.0f);
        FreeCam::SetPuddleOverride(-1.0f);
        FreeCam::PushIpcToast("WORLD", "GAME CONTROL", 0u);
    };

    cb.onPathCreate = [](const std::string& name) {
        const size_t idx = FreeCam::Paths().CreatePath(name);
        g_vm.activePathIndex = static_cast<int>(idx);
    };
    cb.onPathDelete = [](int idx) {
        if (idx >= 0) {
            FreeCam::SetPathPlaying(false);
            (void)FreeCam::Paths().DeletePath(static_cast<size_t>(idx));
        }
    };
    cb.onPathAppendNode = []() {
        if (g_vm.activePathIndex < 0) {
            g_vm.activePathIndex = static_cast<int>(FreeCam::Paths().CreatePath("Path 1"));
        }
        const auto snap = FreeCam::GetSnapshot();
        (void)FreeCam::Paths().AppendNode(static_cast<size_t>(g_vm.activePathIndex), MakeNodeFromCamera(snap.cam, g_vm));
    };
    cb.onPathInsertNode = []() {
        if (g_vm.activePathIndex < 0) {
            return;
        }
        const auto snap = FreeCam::GetSnapshot();
        (void)FreeCam::Paths().InsertNode(static_cast<size_t>(g_vm.activePathIndex), 0u, MakeNodeFromCamera(snap.cam, g_vm));
    };
    cb.onPathReplaceNode = []() {
        if (g_vm.activePathIndex < 0 || g_vm.nodeCount <= 0) {
            return;
        }
        const auto snap = FreeCam::GetSnapshot();
        (void)FreeCam::Paths().ReplaceNode(static_cast<size_t>(g_vm.activePathIndex),
                                           static_cast<size_t>(g_vm.nodeCount - 1),
                                           MakeNodeFromCamera(snap.cam, g_vm));
    };
    cb.onPathDeleteNode = []() {
        if (g_vm.activePathIndex < 0 || g_vm.nodeCount <= 0) {
            return;
        }
        (void)FreeCam::Paths().DeleteNode(static_cast<size_t>(g_vm.activePathIndex),
                                          static_cast<size_t>(g_vm.nodeCount - 1));
    };
    cb.onPathTogglePlay = []() {
        if (g_vm.activePathIndex >= 0 && g_vm.nodeCount > 0) {
            if (!FreeCam::IsActive()) {
                FreeCam::SetActive(true); // a path moves the FreeCam
            }
            FreeCam::SetPathPlaying(FreeCam::IsShotPlaying() || !FreeCam::IsPathPlaying(), static_cast<size_t>(g_vm.activePathIndex), g_vm.pathLoop);
        }
    };
    cb.onPathScrub = [](float t) {
        if (g_vm.activePathIndex >= 0) {
            FreeCam::ScrubPath(static_cast<size_t>(g_vm.activePathIndex), static_cast<double>(t));
        }
    };
    cb.onPathSaveJson = []() {
        if (s6::paths::SavePathsJson(s6::paths::GetDefaultPathsJsonPath(), FreeCam::Paths().GetPaths())) {
            FreeCam::PushIpcToast("PATHS", "SAVED", 2u);
        }
    };
    cb.onPathLoadJson = []() {
        std::vector<s6::paths::CameraPath> loaded;
        if (s6::paths::LoadPathsJson(s6::paths::GetDefaultPathsJsonPath(), loaded)) {
            FreeCam::SetPathPlaying(false);
            FreeCam::Paths().GetPathsMutable() = std::move(loaded);
            g_vm.activePathIndex = FreeCam::Paths().GetPaths().empty() ? -1 : 0;
            FreeCam::PushIpcToast("PATHS", "LOADED", 2u);
        }
    };

    cb.onSceneSave = [](const std::string& name) { (void)FreeCam::SaveScene(name); };
    cb.onSceneLoad = [](int idx, bool here) { (void)FreeCam::LoadScene(static_cast<size_t>(idx), here); };
    cb.onStudioLoad = [](int idx) { (void)FreeCam::LoadStudio(static_cast<size_t>(idx)); };
    cb.onSceneDelete = [](int idx) { (void)FreeCam::DeleteScene(static_cast<size_t>(idx)); };

    cb.onStudio = [](s6::ui::StudioOp op, int actor, int value, float right, float away, float turnDeg) {
        using s6::ui::StudioOp;
        switch (op) {
            case StudioOp::Pose: FreeCam::PlayPose(actor, value); break;
            case StudioOp::Face: FreeCam::PlayFace(actor, value); break;
            case StudioOp::FaceCamera: FreeCam::TurnToCamera(actor); break;
            case StudioOp::Move: FreeCam::MoveActor(actor, right, away, turnDeg); break;
            case StudioOp::Add: FreeCam::AddPed(value, actor != 0); break;
            case StudioOp::Remove: FreeCam::RemovePed(actor); break;
            case StudioOp::Clear: FreeCam::ClearCast(); break;
            case StudioOp::Stage: (void)FreeCam::StageSituation(value); break;
            case StudioOp::Everyone: FreeCam::CopyPoseToEveryone(actor); break;
            case StudioOp::LookAtCamera: FreeCam::LookAtCamera(actor, value != 0); break;
            case StudioOp::RightHand: FreeCam::SetHandItem(actor, StudioCast::kRight, value); break;
            case StudioOp::LeftHand: FreeCam::SetHandItem(actor, StudioCast::kLeft, value); break;
            case StudioOp::Marks: FreeCam::SetFaceMarks(actor, static_cast<uint32_t>(value)); break;
        }
    };

    cb.onShotSetStart = []() { FreeCam::MarkShot(false); };
    cb.onShotSetEnd = []() { FreeCam::MarkShot(true); };
    cb.onShotTogglePlay = []() { (void)FreeCam::ToggleShot(); };
    cb.onShotPreview = [](float t) { FreeCam::ScrubPath(FreeCam::kShotPath, static_cast<double>(t)); };
    cb.onShotKeep = []() {
        if (const int idx = FreeCam::KeepShot(); idx >= 0) {
            g_vm.activePathIndex = idx;
            FreeCam::PushIpcToast("SHOT", "KEPT AS PATH", 2u);
        }
    };

    cb.onLightAdd = [](int lightType) {
        s6::lights::LightRig rig = FreeCam::ActiveRig();
        s6::lights::StudioLight l{};
        l.name = (lightType == 1 ? "Spot " : "Point ") + std::to_string(rig.lights.size() + 1);
        l.type = static_cast<s6::lights::LightType>(lightType);
        l.enabled = true;
        const auto snap = FreeCam::GetSnapshot();
        l.pos[0] = snap.cam.pos[0];
        l.pos[1] = snap.cam.pos[1];
        l.pos[2] = snap.cam.pos[2] + 0.5f;
        rig.lights.push_back(std::move(l));
        g_vm.selectedLightIndex = static_cast<int>(rig.lights.size()) - 1;
        FreeCam::SetActiveRig(rig);
    };
    cb.onLightDelete = [](int idx) {
        s6::lights::LightRig rig = FreeCam::ActiveRig();
        if (idx >= 0 && static_cast<size_t>(idx) < rig.lights.size()) {
            rig.lights.erase(rig.lights.begin() + idx);
            // The same light stays selected, whichever row was deleted.
            g_vm.selectedLightIndex =
                s6::ui::SelectionAfterRemove(g_vm.selectedLightIndex, idx, static_cast<int>(rig.lights.size()));
            FreeCam::SetActiveRig(rig);
        }
    };
    cb.onLightSaveRig = []() {
        std::vector<s6::lights::LightRig> rigs{ FreeCam::ActiveRig() };
        if (s6::lights::SaveRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs)) {
            FreeCam::PushIpcToast("LIGHT RIG", "SAVED", 2u);
        }
    };
    cb.onLightLoadRig = []() {
        std::vector<s6::lights::LightRig> rigs;
        if (s6::lights::LoadRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs) && !rigs.empty()) {
            FreeCam::SetActiveRig(rigs.front());
            g_vm.selectedLightIndex = rigs.front().lights.empty() ? -1 : 0;
            FreeCam::PushIpcToast("LIGHT RIG", "LOADED", 2u);
        }
    };

    cb.onStage = [](const s6::stage::Request& request) { FreeCam::PushStageRequest(request); };
    return cb;
}

std::mutex g_remoteMutex;
s6::drawer::State g_published{};
bool g_hasPublished = false;

struct RemoteItem {
    bool isEdit = false;
    s6::drawer::State before{};
    s6::drawer::State after{};
    s6::drawer::Request request{};
};
std::vector<RemoteItem> g_remoteQueue;

void PushRemote(RemoteItem item) {
    std::lock_guard<std::mutex> lock(g_remoteMutex);
    if (g_remoteQueue.size() < 256u) {
        g_remoteQueue.push_back(std::move(item));
    }
}

void RunCommand(const s6::ui::RangefinderCallbacks& cb, const s6::drawer::Request& r) {
    using s6::drawer::Cmd;
    switch (r.cmd) {
        case Cmd::ToggleFreecam: cb.onToggleFreecam(); break;
        case Cmd::ResetCamera: cb.onResetCamera(); break;
        case Cmd::TeleportPlayer: cb.onTeleportPlayer(); break;
        case Cmd::SaveSlot: cb.onSaveSlot(r.i); break;
        case Cmd::RecallSlot: cb.onRecallSlot(r.i); break;
        case Cmd::OpenFolder: cb.onOpenCaptureFolder(); break;
        case Cmd::Hotsample: cb.onApplyHotsample(static_cast<uint32_t>(r.i), static_cast<uint32_t>(r.j)); break;
        case Cmd::RestoreNative: cb.onRestoreNativeRes(); break;
        case Cmd::FrameSkip: cb.onFrameSkip(r.i); break;
        case Cmd::PathCreate: cb.onPathCreate(r.text); break;
        case Cmd::PathDelete: cb.onPathDelete(r.i); break;
        case Cmd::PathAppend: cb.onPathAppendNode(); break;
        case Cmd::PathInsert: cb.onPathInsertNode(); break;
        case Cmd::PathReplace: cb.onPathReplaceNode(); break;
        case Cmd::PathDeleteNode: cb.onPathDeleteNode(); break;
        case Cmd::PathTogglePlay: cb.onPathTogglePlay(); break;
        case Cmd::PathScrub: cb.onPathScrub(r.f[0]); break;
        case Cmd::PathSave: cb.onPathSaveJson(); break;
        case Cmd::PathLoad: cb.onPathLoadJson(); break;
        case Cmd::LightAdd: cb.onLightAdd(r.i); break;
        case Cmd::LightDelete: cb.onLightDelete(r.i); break;
        case Cmd::LightSave: cb.onLightSaveRig(); break;
        case Cmd::LightLoad: cb.onLightLoadRig(); break;
        case Cmd::ReleaseWorld: cb.onReleaseWorld(); break;
        case Cmd::ShotSetStart: cb.onShotSetStart(); break;
        case Cmd::ShotSetEnd: cb.onShotSetEnd(); break;
        case Cmd::ShotTogglePlay: cb.onShotTogglePlay(); break;
        case Cmd::ShotPreview: cb.onShotPreview(r.f[0]); break;
        case Cmd::ShotKeep: cb.onShotKeep(); break;
        case Cmd::SceneSave: cb.onSceneSave(r.text); break;
        case Cmd::SceneLoad: r.j == 2 ? cb.onStudioLoad(r.i) : cb.onSceneLoad(r.i, r.j != 0); break;
        case Cmd::SceneDelete: cb.onSceneDelete(r.i); break;
        case Cmd::Stage: cb.onStage(r.stage); break;
        case Cmd::Studio: cb.onStudio(static_cast<s6::ui::StudioOp>(r.i), r.j, r.k, r.f[0], r.f[1], r.f[2]); break;
    }
}

} // namespace

void ServiceRemote(const Config& config) {
    static const s6::ui::RangefinderCallbacks cb = MakeCallbacks();
    std::vector<RemoteItem> batch;
    {
        std::lock_guard<std::mutex> lock(g_remoteMutex);
        batch.swap(g_remoteQueue);
    }
    SyncVmFromRuntime(config);
    for (const RemoteItem& item : batch) {
        if (item.isEdit) {
            ApplyEdits(item.before, item.after);
        } else {
            RunCommand(cb, item.request);
        }
        SyncVmFromRuntime(config);
    }
    s6::drawer::State state = s6::drawer::FromViewModel(g_vm);
    state.maskAck = FreeCam::GetSnapshot().lastAckedMaskPhase;
    std::lock_guard<std::mutex> lock(g_remoteMutex);
    g_published = state;
    g_hasPublished = true;
}

bool IsOpen() {
    return g_isOpen;
}

void Render(bool* open, Config& config, const std::filesystem::path& moduleDir) {
    g_isOpen = (open != nullptr && *open);
    if (!g_isOpen) {
        FreeCam::SetKeyCapture(false);
        Input::ResetMenuState();
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const float frameDt = std::clamp(io.DeltaTime, 0.001f, 0.1f);
    const MenuInput nav = Input::PollMenu(frameDt, io.WantTextInput);
    if (nav.quickTeleport) {
        FreeCam::TeleportPlayerHere(FreeCam::TeleportGroundSnap());
    }
    if (nav.back) {
        *open = false;
        g_isOpen = false;
        Input::ResetMenuState();
        return;
    }

    g_vm.viewportW = static_cast<uint32_t>(std::max(1.0f, io.DisplaySize.x));
    g_vm.viewportH = static_cast<uint32_t>(std::max(1.0f, io.DisplaySize.y));
    g_vm.uiScale = std::clamp(s6::pipe::UiScaleForHeight(g_vm.viewportH) * config.menuScale, 0.75f, 2.25f);
    g_vm.frametimeMs = io.DeltaTime * 1000.0f;
    SyncVmFromRuntime(config);

    s6::ui::RangefinderCallbacks cb = MakeCallbacks();
    cb.onCloseDrawer = [open]() {
        if (open) {
            *open = false;
        }
        g_isOpen = false;
    };

    g_vm.dataDir = moduleDir;
    const s6::drawer::State before = s6::drawer::FromViewModel(g_vm);
    s6::ui::RenderRangefinderDrawer(g_vm, cb, g_uiState);
    FreeCam::SetKeyCapture(g_vm.keyCapture);

    ApplyEdits(before, s6::drawer::FromViewModel(g_vm));
    FreeCam::SyncIpc(config, nullptr, g_vm.drawerOpen);

    if (!g_vm.drawerOpen) {
        *open = false;
        g_isOpen = false;
        Input::ResetMenuState();
    }
}

} // namespace vc::Inspector

extern "C" __declspec(dllexport) int ShutterSix_DrawerPull(s6::drawer::State* out) {
    std::lock_guard<std::mutex> lock(vc::Inspector::g_remoteMutex);
    if (!out || out->size != sizeof(s6::drawer::State) || !vc::Inspector::g_hasPublished) {
        return 0;
    }
    *out = vc::Inspector::g_published;
    return 1;
}

extern "C" __declspec(dllexport) void ShutterSix_DrawerEdit(const s6::drawer::State* before,
                                                            const s6::drawer::State* after) {
    if (before && after && before->size == sizeof(s6::drawer::State) && after->size == sizeof(s6::drawer::State)) {
        vc::Inspector::PushRemote({ true, *before, *after, {} });
    }
}

extern "C" __declspec(dllexport) void ShutterSix_DrawerCommand(const s6::drawer::Request* request) {
    if (request) {
        vc::Inspector::RemoteItem item{};
        item.request = *request;
        item.request.text[sizeof(item.request.text) - 1u] = '\0';
        vc::Inspector::PushRemote(std::move(item));
    }
}

// Wheel and typed text: the ASI removes them from the game's message queue before the add-on can see them.
extern "C" __declspec(dllexport) void ShutterSix_DrainUiMessages(s6::drawer::UiMessageFn handler) {
    if (handler) {
        vc::Input::DrainUiMessages(handler);
    }
}
