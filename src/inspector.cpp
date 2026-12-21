// SPDX-License-Identifier: GPL-3.0-or-later
#include "inspector.h"

#include "dxgi_hook.h"
#include "freecam.h"
#include "hotsample.h"
#include "lights/light_rig.h"
#include "optics/focal_math.h"
#include "paths/spline_path.h"
#include "ui/rangefinder_ui.h"

#include <imgui.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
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

void SyncVmFromRuntime(const Config& config, const ImGuiIO& io) {
    const SessionSnapshot snap = FreeCam::GetSnapshot();
    const SessionControls ctrl = FreeCam::GetControls();
    const auto slots = FreeCam::GetSlots();
    const s6::hotsample::HotsampleState hs = s6::hotsample::GetState();

    g_vm.isReshadePipe = FreeCam::IsPipeActive();
    g_vm.runtimeLabel = FreeCam::RuntimeName();
    g_vm.freecamActive = snap.active;
    g_vm.drawerOpen = true;
    g_vm.telemetryVisible = (config.hudMode != HudMode::Hidden);
    g_vm.viewportW = static_cast<uint32_t>(std::max(1.0f, io.DisplaySize.x));
    g_vm.viewportH = static_cast<uint32_t>(std::max(1.0f, io.DisplaySize.y));
    g_vm.nativeW = hs.nativeW > 0u ? hs.nativeW : g_vm.viewportW;
    g_vm.nativeH = hs.nativeH > 0u ? hs.nativeH : g_vm.viewportH;
    g_vm.hotsampleW = hs.active ? hs.targetW : 0u;
    g_vm.hotsampleH = hs.active ? hs.targetH : 0u;
    g_vm.uiScale = std::clamp((io.DisplaySize.y / 1080.0f) * config.menuScale, 0.75f, 1.75f);
    g_vm.frametimeMs = io.DeltaTime * 1000.0f;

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
    g_vm.freezePlayer = FreeCam::FreezePlayer();
    g_vm.foliageLodPersist = ctrl.foliageLodPersist;
    g_vm.nativeDofDisabled = ctrl.nativeDofDisabled;
    g_vm.letterboxRemoved = ctrl.removeLetterbox;
    g_vm.gameHudHidden = ctrl.gameHudHidden;
    g_vm.focusLossGuard = Input::IsFocusLossGuardEnabled();
    g_vm.timePaused = ctrl.timePaused;
    g_vm.useHardPause = ctrl.hardPause;
    g_vm.timeScale = ctrl.timeScale;
    g_vm.timeOfDayHours = ctrl.timeOfDayHours;
    g_vm.weatherIndex = std::clamp(ctrl.weatherIndex >= 0 ? ctrl.weatherIndex : 0, 0, 6);
    g_vm.wetness = ctrl.wetnessOverride >= 0.0f ? ctrl.wetnessOverride : 0.0f;
    g_vm.puddles = ctrl.puddleOverride >= 0.0f ? ctrl.puddleOverride : 0.0f;
    g_vm.playerVisible = ctrl.playerVisible;
    g_vm.playerInvincible = ctrl.playerInvincible;
    g_vm.freezeNpcs = ctrl.freezeNpcs;
    g_vm.p3BonePoseStubEnabled = ctrl.p3BonePoseStubEnabled;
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
    g_vm.pathPlaying = FreeCam::IsPathPlaying();

    // Active studio light rig
    const s6::lights::LightRig& rig = FreeCam::ActiveRig();
    g_vm.dimAmbient = rig.dimAmbient;
    g_vm.ambientDimAmount = rig.ambientDimAmount;
    g_vm.lightNames.clear();
    g_vm.lightNames.reserve(rig.lights.size());
    for (const auto& l : rig.lights) {
        g_vm.lightNames.push_back(l.name);
    }
    if (rig.lights.empty()) {
        g_vm.selectedLightIndex = -1;
    } else {
        g_vm.selectedLightIndex = std::clamp(g_vm.selectedLightIndex < 0 ? 0 : g_vm.selectedLightIndex,
                                             0, static_cast<int>(rig.lights.size()) - 1);
        const auto& l = rig.lights[static_cast<size_t>(g_vm.selectedLightIndex)];
        g_vm.lightEnabled = l.enabled;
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

void PushRuntimeControlsFromVm(const Config& config) {
    FreeCam::SetFoliageLodPersist(g_vm.foliageLodPersist);
    FreeCam::SetNativeDofDisabled(g_vm.nativeDofDisabled);
    FreeCam::SetRemoveLetterbox(g_vm.letterboxRemoved);
    FreeCam::SetGameHudHidden(g_vm.gameHudHidden);
    Input::SetFocusLossGuard(g_vm.focusLossGuard);
    FreeCam::SetTimestop(g_vm.timePaused, g_vm.useHardPause);
    FreeCam::SetTimeScale(g_vm.timeScale);
    FreeCam::SetTimeOfDay(true, g_vm.timeOfDayHours);
    FreeCam::SetWeatherIndex(g_vm.weatherIndex);
    FreeCam::SetWetnessOverride(g_vm.wetness);
    FreeCam::SetPuddleOverride(g_vm.puddles);
    FreeCam::SetPlayerVisible(g_vm.playerVisible);
    FreeCam::SetPlayerInvincible(g_vm.playerInvincible);
    FreeCam::SetFreezeNpcs(g_vm.freezeNpcs);

    // Sync active path metadata
    if (g_vm.activePathIndex >= 0) {
        if (auto* p = FreeCam::Paths().GetPathMutable(static_cast<size_t>(g_vm.activePathIndex))) {
            p->loop = g_vm.pathLoop;
            p->playerRelative = g_vm.pathPlayerRelative;
            p->shakeAmplitude = g_vm.shakeAmplitude;
            p->shakeFrequency = g_vm.shakeFrequency;
        }
    }

    // Sync active light rig metadata
    s6::lights::LightRig rig = FreeCam::ActiveRig();
    rig.dimAmbient = g_vm.dimAmbient;
    rig.ambientDimAmount = g_vm.ambientDimAmount;
    if (g_vm.selectedLightIndex >= 0 && static_cast<size_t>(g_vm.selectedLightIndex) < rig.lights.size()) {
        auto& l = rig.lights[static_cast<size_t>(g_vm.selectedLightIndex)];
        l.enabled = g_vm.lightEnabled;
        l.type = static_cast<s6::lights::LightType>(g_vm.lightType);
        l.attachMode = static_cast<s6::lights::LightAttachMode>(g_vm.lightAttachMode);
        l.useKelvin = g_vm.lightUseKelvin;
        l.kelvin = g_vm.lightKelvin;
        l.rgb[0] = g_vm.lightRgb[0];
        l.rgb[1] = g_vm.lightRgb[1];
        l.rgb[2] = g_vm.lightRgb[2];
        l.intensity = g_vm.lightIntensity;
        l.range = g_vm.lightRange;
        l.innerConeDeg = g_vm.lightInnerConeDeg;
        l.outerConeDeg = g_vm.lightOuterConeDeg;
        l.castShadows = g_vm.lightCastShadows;
    }
    FreeCam::SetActiveRig(rig);

    FreeCam::SyncIpc(config, nullptr, g_vm.drawerOpen);
}

} // namespace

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

    SyncVmFromRuntime(config, io);

    s6::ui::RangefinderCallbacks cb;
    cb.onToggleFreecam = []() { FreeCam::Toggle(); };
    cb.onResetCamera = []() { FreeCam::ResetToPlayer(); };
    cb.onTeleportPlayer = []() { FreeCam::TeleportPlayerHere(FreeCam::TeleportGroundSnap()); };
    cb.onFocalChanged = [](float focalMm) { FreeCam::SetFov(s6::optics::FocalMmToVFovDeg(focalMm)); };
    cb.onVFovChanged = [](float vFovDeg) { FreeCam::SetFov(vFovDeg); };
    cb.onRollChanged = [](float rollDeg) { FreeCam::SetRoll(rollDeg); };
    cb.onSpeedChanged = [](float speed) { FreeCam::SetSpeed(speed); };
    cb.onDampingChanged = [](float damping) { FreeCam::SetDamping(damping); };
    cb.onNearClipChanged = [](float nearClip) { FreeCam::SetNearClip(nearClip); };
    cb.onSaveSlot = [](int slotIdx) {
        if (FreeCam::SaveSlot(static_cast<size_t>(slotIdx))) {
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "SLOT %d", slotIdx + 1);
            s6::ui::PushToast(lbl, "SAVED", s6::ui::ToastTone::Success, "slot");
        }
    };
    cb.onRecallSlot = [](int slotIdx) {
        if (FreeCam::RecallSlot(static_cast<size_t>(slotIdx))) {
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "SLOT %d", slotIdx + 1);
            s6::ui::PushToast(lbl, "RECALLED", s6::ui::ToastTone::Neutral, "slot");
        }
    };

    cb.onCaptureShutter = []() {
        FreeCam::TriggerShutter();
        s6::ui::PushToast("SHUTTER", "CAPTURED", s6::ui::ToastTone::Success, "shutter");
    };
    cb.onOpenCaptureFolder = []() {
        if (!g_vm.captureDir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(g_vm.captureDir, ec);
            ShellExecuteA(nullptr, "open", g_vm.captureDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    };
    cb.onApplyHotsample = [](uint32_t w, uint32_t h) {
        if (DxgiHook::ApplyHotsample(w, h)) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%ux%u", w, h);
            s6::ui::PushToast("HOTSAMPLE", buf, s6::ui::ToastTone::Active, "hotsample");
        }
    };
    cb.onRestoreNativeRes = []() {
        if (DxgiHook::RestoreNativeResolution()) {
            s6::ui::PushToast("HOTSAMPLE", "NATIVE", s6::ui::ToastTone::Neutral, "hotsample");
        }
    };
    cb.onFrameSkip = [](int frames) {
        FreeCam::QueueFrameSkip(frames);
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "+%d", frames);
        s6::ui::PushToast("FRAME SKIP", buf, s6::ui::ToastTone::Neutral, "frameskip");
    };

    cb.onToggleTelemetry = []() { DxgiHook::ToggleTelemetryStrip(); };

    cb.onPathCreate = [](const std::string& name) {
        const size_t idx = FreeCam::Paths().CreatePath(name);
        g_vm.activePathIndex = static_cast<int>(idx);
    };
    cb.onPathDelete = [](int idx) {
        if (idx >= 0) {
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
        if (g_vm.activePathIndex >= 0) {
            FreeCam::SetPathPlaying(!FreeCam::IsPathPlaying(), static_cast<size_t>(g_vm.activePathIndex), g_vm.pathLoop);
        }
    };
    cb.onPathScrub = [](float t) {
        if (g_vm.activePathIndex >= 0) {
            FreeCam::ScrubPath(static_cast<size_t>(g_vm.activePathIndex), static_cast<double>(t));
        }
    };
    cb.onPathSaveJson = []() {
        if (s6::paths::SavePathsJson(s6::paths::GetDefaultPathsJsonPath(), FreeCam::Paths().GetPaths())) {
            s6::ui::PushToast("PATHS", "SAVED", s6::ui::ToastTone::Success, "paths_io");
        }
    };
    cb.onPathLoadJson = []() {
        std::vector<s6::paths::CameraPath> loaded;
        if (s6::paths::LoadPathsJson(s6::paths::GetDefaultPathsJsonPath(), loaded)) {
            FreeCam::Paths().GetPathsMutable() = std::move(loaded);
            g_vm.activePathIndex = FreeCam::Paths().GetPaths().empty() ? -1 : 0;
            s6::ui::PushToast("PATHS", "LOADED", s6::ui::ToastTone::Success, "paths_io");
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
            g_vm.selectedLightIndex = rig.lights.empty() ? -1 : std::min(idx, static_cast<int>(rig.lights.size()) - 1);
            FreeCam::SetActiveRig(rig);
        }
    };
    cb.onLightSaveRig = []() {
        std::vector<s6::lights::LightRig> rigs{ FreeCam::ActiveRig() };
        if (s6::lights::SaveRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs)) {
            s6::ui::PushToast("LIGHT RIG", "SAVED", s6::ui::ToastTone::Success, "rig_io");
        }
    };
    cb.onLightLoadRig = []() {
        std::vector<s6::lights::LightRig> rigs;
        if (s6::lights::LoadRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs) && !rigs.empty()) {
            FreeCam::SetActiveRig(rigs.front());
            g_vm.selectedLightIndex = rigs.front().lights.empty() ? -1 : 0;
            s6::ui::PushToast("LIGHT RIG", "LOADED", s6::ui::ToastTone::Success, "rig_io");
        }
    };

    cb.onActorNudge = [](float dx, float dy, float dz, float dHeadingDeg) {
        const auto snap = FreeCam::GetSnapshot();
        const float curHeadingDeg = snap.playerHeadingRad * (180.0f / 3.14159265358979323846f);
        FreeCam::RepositionPlayer(snap.playerPos[0] + dx, snap.playerPos[1] + dy, snap.playerPos[2] + dz, curHeadingDeg + dHeadingDeg);
    };

    cb.onStateDirty = [&config]() { PushRuntimeControlsFromVm(config); };
    cb.onCloseDrawer = [open]() {
        if (open) {
            *open = false;
        }
        g_isOpen = false;
    };

    g_vm.dataDir = moduleDir;
    s6::ui::RenderRangefinderDrawer(g_vm, cb, g_uiState);
    FreeCam::SetKeyCapture(g_vm.keyCapture);

    // Ensure rig/path/control edits made directly in widgets are pushed every frame while open.
    PushRuntimeControlsFromVm(config);

    if (!g_vm.drawerOpen) {
        *open = false;
        g_isOpen = false;
        Input::ResetMenuState();
    }
}

} // namespace vc::Inspector
