// SPDX-License-Identifier: GPL-3.0-or-later
// ShutterSix_Pipe.addon64 — Optional ReShade 6.8+ companion add-on (ABI 20).
// Renders the always-visible Rangefinder overlay (Toasts, Telemetry Strip, Drawer) inside
// reshade_present using an isolated ImGuiContext* — zero double DX12 hook, zero Home required.

#include "pipe_capture.h"
#include "pipe_dlss_nr.h"
#include "pipe_game_ui.h"
#include "pipe_dx12_ui.h"
#include "pipe_lut_upload.h"
#include "pipe_runtime_filter.h"
#include "pipe_state.h"
#include "pipe_viewport.h"

#include "../config.h"
#include "../optics/dlss_nr_presets.h"
#include "../ui/drawer_state.h"
#include "../ui/rangefinder_ui.h"
#include "../vicesuite.h"
#include "../world/time_weather.h"

#include <Windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace {

s6::pipe::PipeContext g_pipe;
std::mutex g_runtimeMutex; // serializes effect_runtime & swapchain lifecycle across render/overlay threads
s6::ui::RangefinderUiState g_uiState{};
s6::ui::RangefinderViewModel g_uiVm{};
std::vector<s6::pipe::lut_upload::DiscoveredLut> g_cachedLuts;
bool g_lutsScanned = false;
bool g_loggedFirstBeginEffects = false;
bool g_loggedDepthFound = false;
bool g_announcedPipeReady = false;
bool g_hasPrevToastSnap = false;
s6::ipc::ShutterSixIpcBlock g_prevToastSnap{};
uint32_t g_lastToastSeq = 0u;
uint32_t g_telemetryToggleSeq = 0u;
uint32_t g_timeToggleSeq = 0u;
uint32_t g_hudToggleSeq = 0u;

// Exports of ShutterSix.asi (same process). All null when the ASI is absent or from another build.
s6::drawer::PullFn g_asiPull = nullptr;
s6::drawer::EditFn g_asiEdit = nullptr;
s6::drawer::CommandFn g_asiCommand = nullptr;
s6::stage::PullFn g_asiStagePull = nullptr;
s6::drawer::State g_asiState{};
bool g_asiStateOk = false;

void PullAsiState() {
    if (!g_asiPull) {
        const HMODULE asi = GetModuleHandleW(L"ShutterSix.asi");
        if (!asi) {
            return;
        }
        g_asiPull = reinterpret_cast<s6::drawer::PullFn>(GetProcAddress(asi, "ShutterSix_DrawerPull"));
        g_asiEdit = reinterpret_cast<s6::drawer::EditFn>(GetProcAddress(asi, "ShutterSix_DrawerEdit"));
        g_asiCommand = reinterpret_cast<s6::drawer::CommandFn>(GetProcAddress(asi, "ShutterSix_DrawerCommand"));
        g_asiStagePull = reinterpret_cast<s6::stage::PullFn>(GetProcAddress(asi, "ShutterSix_StagePull"));
        s6::pipe::dx12_ui::SetMessageSource(
            reinterpret_cast<s6::drawer::DrainMessagesFn>(GetProcAddress(asi, "ShutterSix_DrainUiMessages")));
        if (!g_asiPull || !g_asiEdit || !g_asiCommand) {
            g_asiPull = nullptr;
            return;
        }
    }
    g_asiState.size = sizeof(s6::drawer::State);
    const bool ok = g_asiPull(&g_asiState) != 0;
    if (ok && !g_asiStateOk) {
        reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: drawer connected to ShutterSix.asi");
    }
    g_asiStateOk = ok;
    if (ok) {
        g_pipe.asiAck = true;
        g_pipe.maskAck = g_asiState.maskAck;
        g_pipe.weather = s6::world::WeatherId(g_asiState.weatherIndex);
        g_pipe.wetness = g_asiState.wetness;
        g_pipe.puddles = g_asiState.puddles;
    }
}

// Read here and not at Present: the camera that the image was rendered with is the last one the ASI saw.
void PushStage(reshade::api::effect_runtime* runtime, const s6::pipe::OpticsUniforms& u) {
    if (u.stageCount.handle == 0u) {
        return;
    }
    s6::stage::Frame frame{};
    if (!g_asiStagePull || g_asiStagePull(&frame) == 0) {
        frame.count = 0;
    }
    runtime->set_uniform_value_int(u.stageCount, &frame.count, 1);
    if (frame.count > 0) {
        runtime->set_uniform_value_float(u.stageCamera, &frame.camera[0][0], 12);
        runtime->set_uniform_value_float(u.stageElements, frame.elements[0].place, sizeof(frame.elements) / sizeof(float));
    }
}

void SendCommand(s6::drawer::Cmd cmd, int32_t i = 0, int32_t j = 0) {
    if (g_asiCommand) {
        s6::drawer::Request r{};
        r.cmd = cmd;
        r.i = i;
        r.j = j;
        g_asiCommand(&r);
    }
}

// Every button of the drawer that acts on the game.
void WireAsiCallbacks(s6::ui::RangefinderCallbacks& cb) {
    using s6::drawer::Cmd;
    cb.onToggleFreecam = [] { SendCommand(Cmd::ToggleFreecam); };
    cb.onResetCamera = [] { SendCommand(Cmd::ResetCamera); };
    cb.onTeleportPlayer = [] { SendCommand(Cmd::TeleportPlayer); };
    cb.onSaveSlot = [](int i) { SendCommand(Cmd::SaveSlot, i); };
    cb.onRecallSlot = [](int i) { SendCommand(Cmd::RecallSlot, i); };
    cb.onOpenCaptureFolder = [] { SendCommand(Cmd::OpenFolder); };
    cb.onApplyHotsample = [](uint32_t w, uint32_t h) {
        SendCommand(Cmd::Hotsample, static_cast<int32_t>(w), static_cast<int32_t>(h));
    };
    cb.onRestoreNativeRes = [] { SendCommand(Cmd::RestoreNative); };
    cb.onFrameSkip = [](int n) { SendCommand(Cmd::FrameSkip, n); };
    cb.onReleaseWorld = [] { SendCommand(Cmd::ReleaseWorld); };
    cb.onPathCreate = [](const std::string& name) {
        s6::drawer::Request r{};
        r.cmd = Cmd::PathCreate;
        s6::ipc::SetFixedString(r.text, sizeof(r.text), name.c_str());
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onPathDelete = [](int i) { SendCommand(Cmd::PathDelete, i); };
    cb.onPathAppendNode = [] { SendCommand(Cmd::PathAppend); };
    cb.onPathInsertNode = [] { SendCommand(Cmd::PathInsert); };
    cb.onPathReplaceNode = [] { SendCommand(Cmd::PathReplace); };
    cb.onPathDeleteNode = [] { SendCommand(Cmd::PathDeleteNode); };
    cb.onPathTogglePlay = [] { SendCommand(Cmd::PathTogglePlay); };
    cb.onPathScrub = [](float t) {
        s6::drawer::Request r{};
        r.cmd = Cmd::PathScrub;
        r.f[0] = t;
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onPathSaveJson = [] { SendCommand(Cmd::PathSave); };
    cb.onPathLoadJson = [] { SendCommand(Cmd::PathLoad); };
    cb.onSceneSave = [](const std::string& name) {
        s6::drawer::Request r{};
        r.cmd = Cmd::SceneSave;
        s6::ipc::SetFixedString(r.text, sizeof(r.text), name.c_str());
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onSceneLoad = [](int i, bool here) { SendCommand(Cmd::SceneLoad, i, here ? 1 : 0); };
    cb.onStudioLoad = [](int i) { SendCommand(Cmd::SceneLoad, i, 2); };
    cb.onSceneDelete = [](int i) { SendCommand(Cmd::SceneDelete, i); };
    cb.onStudio = [](s6::ui::StudioOp op, int actor, int value, float right, float away, float turnDeg) {
        s6::drawer::Request r{};
        r.cmd = Cmd::Studio;
        r.i = static_cast<int32_t>(op);
        r.j = actor;
        r.k = value;
        r.f[0] = right;
        r.f[1] = away;
        r.f[2] = turnDeg;
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onStage = [](const s6::stage::Request& request) {
        s6::drawer::Request r{};
        r.cmd = Cmd::Stage;
        r.stage = request;
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onShotSetStart = [] { SendCommand(Cmd::ShotSetStart); };
    cb.onShotSetEnd = [] { SendCommand(Cmd::ShotSetEnd); };
    cb.onShotTogglePlay = [] { SendCommand(Cmd::ShotTogglePlay); };
    cb.onShotPreview = [](float t) {
        s6::drawer::Request r{};
        r.cmd = Cmd::ShotPreview;
        r.f[0] = t;
        if (g_asiCommand) g_asiCommand(&r);
    };
    cb.onShotKeep = [] { SendCommand(Cmd::ShotKeep); };
    cb.onLightAdd = [](int type) { SendCommand(Cmd::LightAdd, type); };
    cb.onLightDelete = [](int i) { SendCommand(Cmd::LightDelete, i); };
    cb.onLightSaveRig = [] { SendCommand(Cmd::LightSave); };
    cb.onLightLoadRig = [] { SendCommand(Cmd::LightLoad); };
    cb.onActorNudge = [](float dx, float dy, float dz, float dHeadingDeg) {
        s6::drawer::Request r{};
        r.cmd = Cmd::ActorNudge;
        r.f[0] = dx;
        r.f[1] = dy;
        r.f[2] = dz;
        r.f[3] = dHeadingDeg;
        if (g_asiCommand) g_asiCommand(&r);
    };
}

s6::optics::NrFilterSettings ExtractNrFilter(const s6::ipc::ShutterSixIpcBlock& snap) noexcept {
    s6::optics::NrFilterSettings s{};
    s.preset = snap.nrFilterPreset;
    s.passes = snap.nrPasses;
    s.style = snap.nrStyle;
    s.intensity = snap.nrIntensity;
    s.localStructure = snap.nrLocalStructure;
    s.localTone = snap.nrLocalTone;
    s.skinStructure = snap.nrSkinStructure;
    s6::optics::UnpackNrFilterFlags(snap.nrFilterFlags, s);
    return s6::optics::SanitizeNrFilterSettings(s);
}

void WriteNrFilterToIpc(const s6::optics::NrFilterSettings& raw, s6::ipc::ShutterSixIpcBlock& snap) noexcept {
    const auto s = s6::optics::SanitizeNrFilterSettings(raw);
    snap.nrFilterPreset = s.preset;
    snap.nrPasses = s.passes;
    snap.nrStyle = s.style;
    snap.nrIntensity = s.intensity;
    snap.nrLocalStructure = s.localStructure;
    snap.nrLocalTone = s.localTone;
    snap.nrSkinStructure = s.skinStructure;
    snap.nrFilterFlags = s6::optics::PackNrFilterFlags(s);
}

// The shared block starts at zero, so the drawer would show every output unticked and DLSS 5 off.
void ApplyFirstRunDefaults(s6::ipc::ShutterSixIpcBlock& snap) {
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    if (snap.captureFlags == 0u) {
        snap.captureFlags = s6::ipc::CaptureFlags::kExr | s6::ipc::CaptureFlags::kPng |
                            s6::ipc::CaptureFlags::kDepth | s6::ipc::CaptureFlags::kMetadataJson;
    }
    snap.nrMode = static_cast<int32_t>(s6::ipc::NrMode::Live);
    if (snap.nrWarmupFrames == 0u) {
        snap.nrWarmupFrames = 8u;
    }
    const auto savedFilter = vc::LoadDlssNrFilter(vicesuite::DataDir(L"ShutterSix"));
    WriteNrFilterToIpc(savedFilter, snap);
}

std::filesystem::path GetHostProcessDir() {
    wchar_t pathBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, pathBuf, MAX_PATH);
    if (len == 0u || len >= MAX_PATH) {
        return {};
    }
    return std::filesystem::path(pathBuf).parent_path();
}

void RefreshLutCatalog() {
    g_cachedLuts = s6::pipe::lut_upload::ScanAllLutFolders(g_pipe.gameDir);
    g_uiVm.lutNames.clear();
    g_uiVm.lutCategories.clear();
    g_uiVm.lutNames.reserve(g_cachedLuts.size());
    g_uiVm.lutCategories.reserve(g_cachedLuts.size());
    for (const auto& entry : g_cachedLuts) {
        g_uiVm.lutNames.push_back(entry.displayName);
        g_uiVm.lutCategories.push_back(entry.category);
    }
    g_lutsScanned = true;
}

void RefreshPipeFlags(s6::ipc::ShutterSixIpcBlock& snap) {
    uint32_t flags = s6::ipc::PipeFlags::kReshadeActive;
    if (g_pipe.nr.detected) flags |= s6::ipc::PipeFlags::kDlss5NrDetected;
    if (g_pipe.depthAvailable) flags |= s6::ipc::PipeFlags::kDepthAvailable;
    if (g_pipe.lutLoaded) flags |= s6::ipc::PipeFlags::kLutLoaded;
    if (g_pipe.shaderActive) flags |= s6::ipc::PipeFlags::kShaderActive;
    if (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle) flags |= s6::ipc::PipeFlags::kCaptureBusy;
    if (g_pipe.previewBusy) flags |= s6::ipc::PipeFlags::kPreviewBusy;
    snap.pipeFlags = flags;
    // Written every time, so a stale ASI write cannot lose a click.
    snap.telemetryToggleSeq = g_telemetryToggleSeq;
    snap.timeToggleSeq = g_timeToggleSeq;
    snap.hudToggleSeq = g_hudToggleSeq;
    snap.nrDetected = g_pipe.nr.detected ? 1u : 0u;
    snap.nrActivePasses = g_pipe.nr.activePasses;
    snap.nrHookState = g_pipe.nr.hookState;
    if (auto* rt = g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        snap.gameHwnd = static_cast<uint64_t>(
            reinterpret_cast<uintptr_t>(rt->get_hwnd()));
    }
}

void ConsumeIpcToast(const s6::ipc::ShutterSixIpcBlock& snap) {
    if (snap.toastSeq == 0u || snap.toastSeq == g_lastToastSeq) {
        return;
    }
    g_lastToastSeq = snap.toastSeq;
    s6::ui::ToastTone tone = s6::ui::ToastTone::Active;
    if (snap.toastTone == 0u) tone = s6::ui::ToastTone::Neutral;
    else if (snap.toastTone == 2u) tone = s6::ui::ToastTone::Success;
    s6::ui::PushToast(snap.toastLabel, snap.toastValue, tone);
}

void UpdateIpcAutoToasts(const s6::ipc::ShutterSixIpcBlock& cur) {
    ConsumeIpcToast(cur);

    if (!g_hasPrevToastSnap) {
        g_prevToastSnap = cur;
        g_hasPrevToastSnap = true;
        return;
    }

    // FREECAM is announced by the ASI mailbox only: it alone knows whether the camera really follows.
    // The toasts below share their label as dedupe key with the mailbox, so one action shows one toast.
    const bool prevPaused = (g_prevToastSnap.uiFlags & s6::ipc::UiFlags::kTimePaused) != 0u;
    const bool curPaused = (cur.uiFlags & s6::ipc::UiFlags::kTimePaused) != 0u;
    if (prevPaused != curPaused) {
        s6::ui::PushToast("TIMESTOP", curPaused ? "ON" : "OFF",
                          curPaused ? s6::ui::ToastTone::Active : s6::ui::ToastTone::Neutral);
    }

    const bool prevHudHidden = (g_prevToastSnap.uiFlags & s6::ipc::UiFlags::kGameHudHidden) != 0u;
    const bool curHudHidden = (cur.uiFlags & s6::ipc::UiFlags::kGameHudHidden) != 0u;
    if (prevHudHidden != curHudHidden) {
        s6::ui::PushToast("HUD", curHudHidden ? "HIDDEN" : "VISIBLE",
                          curHudHidden ? s6::ui::ToastTone::Active : s6::ui::ToastTone::Neutral);
    }

    if (g_prevToastSnap.hotsampleW != cur.hotsampleW || g_prevToastSnap.hotsampleH != cur.hotsampleH) {
        char buf[64]{};
        if (cur.hotsampleW > 0u && cur.hotsampleH > 0u) {
            std::snprintf(buf, sizeof(buf), "%ux%u", cur.hotsampleW, cur.hotsampleH);
            s6::ui::PushToast("HOTSAMPLE", buf, s6::ui::ToastTone::Active, "ipc_hotsample");
        } else {
            s6::ui::PushToast("HOTSAMPLE", "NATIVE", s6::ui::ToastTone::Neutral, "ipc_hotsample");
        }
    }

    if (g_prevToastSnap.captureReqSeq != cur.captureReqSeq && cur.captureReqSeq != 0u) {
        s6::ui::PushToast("SHUTTER", "CAPTURING", s6::ui::ToastTone::Success);
    }

    g_prevToastSnap = cur;
}

s6::pipe::RuntimeCandidate InspectRuntimeCandidate(reshade::api::effect_runtime* runtime) {
    s6::pipe::RuntimeCandidate c{};
    if (!runtime) {
        return c;
    }
    if (auto* dev = runtime->get_device()) {
        c.isD3D12 = (dev->get_api() == reshade::api::device_api::d3d12);
    }
    HWND hwnd = static_cast<HWND>(runtime->get_hwnd());
    c.hasValidHwnd = (hwnd != nullptr && IsWindow(hwnd) != FALSE);
    runtime->get_screenshot_width_and_height(&c.width, &c.height);
    if ((c.width == 0u || c.height == 0u) && c.hasValidHwnd) {
        RECT rc{};
        if (GetClientRect(hwnd, &rc) && rc.right > 0 && rc.bottom > 0) {
            c.width = static_cast<uint32_t>(rc.right);
            c.height = static_cast<uint32_t>(rc.bottom);
        }
    }
    return c;
}

void DisableOpticsOnSecondaryRuntime(reshade::api::effect_runtime* runtime) {
    if (!runtime) {
        return;
    }
    // DirectComposition / offscreen overlay swapchains (hwnd == nullptr, e.g. 1World-SpeedHUD)
    // use premultiplied alpha transparency: disable ReShade effects completely on them so no
    // shader pass can clobber alpha to 1.0 and turn the transparent HUD background opaque black.
    if (runtime->get_hwnd() == nullptr) {
        runtime->set_effects_state(false);
    }
    // Also explicitly turn off ShutterSix_Optics on any secondary runtime (even windowed ones).
    const auto tech = runtime->find_technique("ShutterSix_Optics.fx", "ShutterSix_Optics");
    if (tech.handle != 0u) {
        runtime->set_technique_state(tech, false);
    }
}

bool IsActiveRuntimeSwapchain(reshade::api::swapchain* swapchain) {
    auto* active = g_pipe.activeRuntime.load(std::memory_order_acquire);
    if (!active || !swapchain) {
        return false;
    }
    return s6::pipe::SwapchainMatchesActiveRuntime(
        active->get_device(),
        active->get_hwnd(),
        active->get_native(),
        swapchain->get_device(),
        swapchain->get_hwnd(),
        swapchain->get_native());
}

// Effects compile after init_effect_runtime, and every reload invalidates the handles.
void OnReloadedEffects(reshade::api::effect_runtime* runtime) {
    if (runtime != g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        DisableOpticsOnSecondaryRuntime(runtime);
        return;
    }
    s6::pipe::lut_upload::CacheOpticsUniforms(runtime, g_pipe.uniforms);
    g_pipe.shaderActive = g_pipe.uniforms.valid;
    if (g_pipe.uniforms.opticsTechnique.handle != 0u) {
        runtime->set_technique_state(g_pipe.uniforms.opticsTechnique, true);
    }
    s6::pipe::dlss_nr::Refresh(
        runtime, g_pipe.nr, true, g_pipe.gameDir, ExtractNrFilter(g_pipe.lastSnapshot).allowStandalone);
    // The new LUT texture is empty: forget the uploaded name so the next frame uploads it again.
    g_pipe.lastLutName.clear();
    g_pipe.lutLoaded = false;
    g_loggedDepthFound = false;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "ShutterSix_Pipe: effects reloaded | Optics=%d | LutTex=%d | DepthTex=%d",
                  g_pipe.shaderActive ? 1 : 0,
                  g_pipe.uniforms.lutTex.handle != 0u ? 1 : 0,
                  g_pipe.uniforms.depthTex.handle != 0u ? 1 : 0);
    reshade::log::message(reshade::log::level::info, msg);
}

void OnInitEffectRuntime(reshade::api::effect_runtime* runtime) {
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    const auto cand = InspectRuntimeCandidate(runtime);
    auto* current = g_pipe.activeRuntime.load(std::memory_order_acquire);
    const bool sameRuntime = (current == runtime);
    if (!sameRuntime && !s6::pipe::ShouldAdoptEffectRuntime(
                            current != nullptr, g_pipe.activeRuntimeWidth, g_pipe.activeRuntimeHeight, cand)) {
        DisableOpticsOnSecondaryRuntime(runtime);
        char msg[256]{};
        const int apiId = (runtime && runtime->get_device())
            ? static_cast<int>(runtime->get_device()->get_api())
            : -1;
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: ignoring secondary effect_runtime (api=%d, hwnd=0x%llX, %ux%u)",
                      apiId,
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(runtime ? runtime->get_hwnd() : nullptr)),
                      cand.width, cand.height);
        reshade::log::message(reshade::log::level::info, msg);
        return;
    }

    if (current != nullptr && !sameRuntime) {
        s6::pipe::dlss_nr::Shutdown();
        s6::pipe::dx12_ui::OnSwapchainReset();
    }

    g_pipe.activeRuntimeWidth = cand.width;
    g_pipe.activeRuntimeHeight = cand.height;
    g_pipe.gameDir = GetHostProcessDir();
    const bool ipcOk = g_pipe.ipc.Open(true);

    s6::pipe::lut_upload::CacheOpticsUniforms(runtime, g_pipe.uniforms);
    g_pipe.shaderActive = g_pipe.uniforms.valid;
    s6::pipe::dlss_nr::Refresh(
        runtime, g_pipe.nr, true, g_pipe.gameDir, ExtractNrFilter(g_pipe.lastSnapshot).allowStandalone);
    g_pipe.depthAvailable = false; // read every frame once the effect is compiled
    g_lutsScanned = false;
    g_loggedFirstBeginEffects = false;
    g_loggedDepthFound = false;

    g_pipe.activeRuntime.store(runtime, std::memory_order_release);

    if (ipcOk) {
        s6::ipc::ShutterSixIpcBlock snap{};
        if (g_pipe.ipc.Read(snap)) {
            g_pipe.lastSnapshot = snap;
            g_pipe.hasSnapshot = true;
            g_lastToastSeq = snap.toastSeq;
        }
        ApplyFirstRunDefaults(g_pipe.lastSnapshot);
        RefreshPipeFlags(g_pipe.lastSnapshot);
        g_pipe.ipc.Write(g_pipe.lastSnapshot);
    }

    char msg[256]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: init_effect_runtime (%ux%u, hwnd=0x%llX) | IPC=%s | Optics=%d | Depth=%d | DLSS5_NR=%d (%s)",
                  cand.width, cand.height,
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(runtime->get_hwnd())),
                  ipcOk ? "connected" : "failed",
                  g_pipe.shaderActive ? 1 : 0,
                  g_pipe.depthAvailable ? 1 : 0,
                  g_pipe.nr.detected ? 1 : 0,
                  g_pipe.nr.backendName.empty() ? "none" : g_pipe.nr.backendName.c_str());
    reshade::log::message(reshade::log::level::info, msg);

    if (ipcOk && !g_announcedPipeReady) {
        s6::ui::PushToast("SHUTTERSIX", "PIPE READY", s6::ui::ToastTone::Success, "pipe_ready");
        g_announcedPipeReady = true;
    }
}

void OnDestroyEffectRuntime(reshade::api::effect_runtime* runtime) {
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    if (g_pipe.activeRuntime.load(std::memory_order_acquire) == runtime) {
        g_pipe.activeRuntime.store(nullptr, std::memory_order_release);
        g_pipe.activeRuntimeWidth = 0u;
        g_pipe.activeRuntimeHeight = 0u;
        s6::pipe::dlss_nr::Shutdown();
        s6::pipe::dx12_ui::OnSwapchainReset();
        g_pipe.uniforms = {};
        g_pipe.shaderActive = false;
        g_loggedDepthFound = false;
        reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: destroy_effect_runtime");
    }
}

void OnInitSwapchain(reshade::api::swapchain* swapchain, bool resize) {
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    if (!resize || !IsActiveRuntimeSwapchain(swapchain)) {
        return;
    }
    if (auto* active = g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        uint32_t w = 0u;
        uint32_t h = 0u;
        active->get_screenshot_width_and_height(&w, &h);
        if (w > 0u && h > 0u) {
            g_pipe.activeRuntimeWidth = w;
            g_pipe.activeRuntimeHeight = h;
        }
    }
    s6::pipe::dlss_nr::OnSwapchainReset();
    s6::pipe::dx12_ui::OnSwapchainReset();
}

void OnDestroySwapchain(reshade::api::swapchain* swapchain, bool /*resize*/) {
    std::lock_guard<std::mutex> lock(g_runtimeMutex);
    if (!IsActiveRuntimeSwapchain(swapchain)) {
        return;
    }
    s6::pipe::dlss_nr::OnSwapchainReset();
    s6::pipe::dx12_ui::OnSwapchainReset();
}

void OnReshadeBeginEffects(reshade::api::effect_runtime* runtime,
                           reshade::api::command_list* /*cmdList*/,
                           reshade::api::resource_view rtv,
                           reshade::api::resource_view /*rtvSrgb*/) {
    if (runtime != g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        return;
    }
    if (!g_loggedFirstBeginEffects) {
        g_loggedFirstBeginEffects = true;
        reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: first reshade_begin_effects tick");
    }
    if (!g_pipe.ipc.IsOpen()) {
        g_pipe.ipc.Open(true);
    }

    s6::ipc::ShutterSixIpcBlock snap{};
    if (g_pipe.ipc.Read(snap)) {
        g_pipe.lastSnapshot = snap;
        g_pipe.hasSnapshot = true;
        UpdateIpcAutoToasts(snap);
    } else if (g_pipe.hasSnapshot) {
        snap = g_pipe.lastSnapshot;
    }

    const std::string requestedLut(snap.activeLutName);
    if (snap.lutReloadSeq != g_pipe.lastLutReloadSeq || requestedLut != g_pipe.lastLutName) {
        g_pipe.lastLutReloadSeq = snap.lutReloadSeq;
        g_pipe.lastLutName = requestedLut;
        if (!requestedLut.empty()) {
            std::string error;
            g_pipe.lutLoaded = s6::pipe::lut_upload::LoadAndUploadLut(
                runtime, g_pipe.uniforms, g_pipe.gameDir, requestedLut, g_pipe.activeLutSize, &error);
            if (g_pipe.lutLoaded) {
                s6::ui::PushToast("LUT", requestedLut.c_str(), s6::ui::ToastTone::Active, "ipc_lut");
            } else {
                s6::ui::PushToast("LUT", "FAILED", s6::ui::ToastTone::Neutral, "ipc_lut");
                reshade::log::message(reshade::log::level::error, ("ShutterSix_Pipe: LUT: " + error).c_str());
            }
        } else {
            g_pipe.lutLoaded = false;
        }
    }

    const bool depthNow = s6::pipe::capture::IsDepthAvailable(runtime, g_pipe.uniforms);
    if (depthNow != g_pipe.depthAvailable) {
        g_pipe.depthAvailable = depthNow;
    }
    if (depthNow && !g_loggedDepthFound) {
        g_loggedDepthFound = true;
        reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: depth buffer found");
    }

    const bool bypassForCapture = (g_pipe.capturePhase == s6::pipe::CapturePhase::CaptureFrameB);
    s6::pipe::lut_upload::PushOpticsUniforms(
        runtime, g_pipe.uniforms, snap, g_pipe.activeLutSize, g_pipe.lutLoaded, bypassForCapture);
    PushStage(runtime, g_pipe.uniforms);

    s6::pipe::game_ui::SetHidden((snap.uiFlags & s6::ipc::UiFlags::kHideGameIcons) != 0u,
                                 runtime->get_device()->get_resource_desc(runtime->get_current_back_buffer()));
    const auto nrFilter = ExtractNrFilter(snap);
    if (g_pipe.capturePhase == s6::pipe::CapturePhase::Idle) {
        if (!g_pipe.standaloneModeAdjusted) {
            if (g_pipe.nr.evaluating || g_pipe.nr.techniqueDetected) {
                g_pipe.standaloneModeAdjusted = true;
            } else if (g_pipe.nr.standaloneReady && nrFilter.allowStandalone &&
                       snap.nrMode == static_cast<int32_t>(s6::ipc::NrMode::Live)) {
                // Default to Capture Only when starting in Standalone NR (VODKA NR off) so live framing stays fast.
                snap.nrMode = static_cast<int32_t>(s6::ipc::NrMode::CaptureOnly);
                g_pipe.lastSnapshot.nrMode = snap.nrMode;
                g_pipe.ipc.Write(g_pipe.lastSnapshot);
                g_pipe.standaloneModeAdjusted = true;
            }
        }
        s6::pipe::dlss_nr::ApplySettings(runtime, g_pipe.nr, snap.nrMode, false, false, nrFilter);
    }

    const bool capActive = (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle);
    const int32_t stMode = capActive
        ? static_cast<int32_t>(g_pipe.nr.enabledNow ? s6::ipc::NrMode::Live : s6::ipc::NrMode::Off)
        : snap.nrMode;
    const bool stForceCap = capActive && g_pipe.nr.enabledNow;
    if (!bypassForCapture) {
        s6::pipe::dlss_nr::ExecuteStandalone(runtime, rtv, g_pipe.nr, g_pipe.uniforms, stMode, stForceCap, capActive, nrFilter);
    }
}

void OnReshadeFinishEffects(reshade::api::effect_runtime* runtime,
                            reshade::api::command_list* /*cmdList*/,
                            reshade::api::resource_view /*rtv*/,
                            reshade::api::resource_view /*rtvSrgb*/) {
    if (runtime != g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        return;
    }
    if (!g_pipe.hasSnapshot) {
        return;
    }

    s6::ipc::ShutterSixIpcBlock snap = g_pipe.lastSnapshot;
    s6::pipe::capture::StepCaptureStateMachine(g_pipe, runtime, snap);
    s6::pipe::capture::StepPreviewRequest(g_pipe, runtime, snap);

    // Re-read the latest shared block so FinishEffects never overwrites an ASI/MCP patch sent mid-frame.
    s6::ipc::ShutterSixIpcBlock latest{};
    if (g_pipe.ipc.Read(latest)) {
        latest.captureAckSeq = snap.captureAckSeq;
        latest.captureErrorCode = snap.captureErrorCode;
        latest.maskPhase = snap.maskPhase;
        latest.previewAckSeq = snap.previewAckSeq;
        snap = latest;
    }
    snap.pipeHeartbeat = ++g_pipe.frameCounter;
    RefreshPipeFlags(snap);
    g_pipe.lastSnapshot = snap;
    g_pipe.ipc.Write(snap);
}

void DrawOverlayCallback(uint32_t vpW, uint32_t vpH, void* /*userData*/) {
    if (!g_lutsScanned) {
        RefreshLutCatalog();
    }

    s6::ipc::ShutterSixIpcBlock snap = g_pipe.lastSnapshot;
    g_uiVm.SyncFromIpc(snap);
    g_uiVm.isReshadePipe = true;
    g_uiVm.runtimeLabel = "RESHADE";
    g_uiVm.viewportW = vpW;
    g_uiVm.viewportH = vpH;
    g_uiVm.uiScale = s6::pipe::UiScaleForHeight(vpH);
    g_uiVm.nrDetected = g_pipe.nr.detected;
    g_uiVm.nrModuleLoaded = g_pipe.nr.moduleDetected;
    g_uiVm.nrStandaloneMode = g_pipe.nr.standaloneReady && !g_pipe.nr.evaluating && !g_pipe.nr.techniqueDetected;
    g_uiVm.nrActivePasses = static_cast<int>(g_pipe.nr.activePasses);
    g_uiVm.nrHookState = g_pipe.nr.hookState;
    if (g_asiStateOk) {
        s6::drawer::ToViewModel(g_asiState, g_uiVm);
    }
    g_uiVm.stageAvailable = g_pipe.uniforms.stageCount.handle != 0u;
    g_uiVm.lutLoaded = g_pipe.lutLoaded;
    g_uiVm.captureBusy = (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle);

    // Hide all overlay elements cleanly during screenshot capture frames.
    if (g_uiVm.captureBusy) {
        return;
    }

    // Composition framing guides draw behind the drawer, telemetry strip, and toasts.
    s6::ui::RenderFramingGuides(g_uiVm);

    // Toasts ALWAYS render (even when the telemetry strip and the drawer are closed).
    s6::ui::RenderToasts(g_uiVm.drawerOpen, g_uiVm.captureBusy, g_uiVm.uiScale, g_uiVm.viewportW, nullptr);

    bool dirty = false;
    s6::ui::RangefinderCallbacks cb{};
    WireAsiCallbacks(cb);
    cb.onReloadLuts = [&]() {
        RefreshLutCatalog();
        ++snap.lutReloadSeq;
        s6::ui::PushToast("LUTS", "RELOADED", s6::ui::ToastTone::Success, "ipc_lut_reload");
        dirty = true;
    };
    cb.onNrFilterChanged = [&]() {
        s6::optics::NrFilterSettings f{};
        f.preset = static_cast<uint8_t>(std::clamp(g_uiVm.nrFilterPreset, 0, static_cast<int>(s6::optics::NrFilterPreset::Count) - 1));
        f.passes = static_cast<uint8_t>(std::clamp(g_uiVm.nrPasses, 1, s6::optics::kMaxNrPasses));
        f.style = static_cast<uint8_t>(std::clamp(g_uiVm.nrStyle, 0, static_cast<int>(s6::optics::NrStyle::Count) - 1));
        f.intensity = g_uiVm.nrIntensity;
        f.localStructure = g_uiVm.nrLocalStructure;
        f.localTone = g_uiVm.nrLocalTone;
        f.skinStructure = g_uiVm.nrSkinStructure;
        f.useAutoMask = g_uiVm.nrUseAutoMask;
        f.multipassCaptureOnly = g_uiVm.nrMultipassCaptureOnly;
        f.overrideTuning = g_uiVm.nrOverrideTuning;
        f.allowStandalone = g_uiVm.nrAllowStandalone;
        static const std::filesystem::path kNrDataDir = vicesuite::DataDir(L"ShutterSix");
        vc::SaveDlssNrFilter(kNrDataDir, f);
        dirty = true;
    };
    cb.onCaptureShutter = [&]() {
        ++snap.captureReqSeq;
        s6::ui::PushToast("SHUTTER", "CAPTURING", s6::ui::ToastTone::Success);
        dirty = true;
    };
    cb.onToggleTimestop = [&]() {
        ++g_timeToggleSeq;
        dirty = true;
    };
    cb.onToggleGameHud = [&]() {
        ++g_hudToggleSeq;
        dirty = true;
    };
    cb.onToggleTelemetry = [&]() {
        ++g_telemetryToggleSeq;
        dirty = true;
    };
    cb.onCloseDrawer = [&]() {
        g_uiVm.drawerOpen = false;
        snap.uiFlags &= ~s6::ipc::UiFlags::kDrawerOpen;
        dirty = true;
    };
    cb.onStateDirty = [&]() {
        dirty = true;
    };

    if (g_uiVm.telemetryVisible) {
        s6::ui::RenderTelemetryStrip(g_uiVm, nullptr);
    }
    if (g_uiVm.drawerOpen) {
        static const std::filesystem::path kDataDir = vicesuite::DataDir(L"ShutterSix");
        g_uiVm.dataDir = kDataDir;
        s6::ui::RenderRangefinderDrawer(g_uiVm, cb, g_uiState);
        if (g_asiStateOk) {
            const s6::drawer::State edited = s6::drawer::FromViewModel(g_uiVm);
            if (s6::drawer::HasEdits(g_asiState, edited)) {
                g_asiEdit(&g_asiState, &edited);
            }
        }
    } else {
        g_uiState.keyListening = -1;
        g_uiState.keyHold = false;
        g_uiVm.keyCapture = false;
    }
    if (g_uiVm.keyCapture != ((snap.uiFlags & s6::ipc::UiFlags::kKeyCaptureActive) != 0u) ||
        snap.telemetryToggleSeq != g_telemetryToggleSeq || snap.timeToggleSeq != g_timeToggleSeq ||
        snap.hudToggleSeq != g_hudToggleSeq) {
        dirty = true; // repairs a flag or a toggle counter that the ASI overwrote with an older value
    }

    if (dirty) {
        g_uiVm.WriteToIpc(snap);
        RefreshPipeFlags(snap);
        g_pipe.lastSnapshot = snap;
        g_pipe.hasSnapshot = true;
        g_pipe.ipc.Write(snap);
    }
}

void OnReshadePresent(reshade::api::effect_runtime* runtime) {
    if (runtime != g_pipe.activeRuntime.load(std::memory_order_acquire)) {
        return;
    }
    if (!g_pipe.ipc.IsOpen()) {
        g_pipe.ipc.Open(true);
    }

    s6::ipc::ShutterSixIpcBlock snap{};
    if (g_pipe.ipc.Read(snap)) {
        g_pipe.lastSnapshot = snap;
        g_pipe.hasSnapshot = true;
        UpdateIpcAutoToasts(snap);
    }

    PullAsiState();
    s6::pipe::dlss_nr::Refresh(
        runtime, g_pipe.nr, false, g_pipe.gameDir, ExtractNrFilter(g_pipe.lastSnapshot).allowStandalone);

    // Bump heartbeat & publish swapchain HWND every Present even if effects haven't run yet.
    g_pipe.lastSnapshot.pipeHeartbeat = ++g_pipe.frameCounter;
    RefreshPipeFlags(g_pipe.lastSnapshot);
    g_pipe.hasSnapshot = true;
    g_pipe.ipc.Write(g_pipe.lastSnapshot);

    const bool drawerOpen = (g_pipe.lastSnapshot.uiFlags & s6::ipc::UiFlags::kDrawerOpen) != 0u;
    const bool captureBusy = (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle);
    s6::pipe::dx12_ui::RenderFrame(runtime, drawerOpen && !captureBusy, &DrawOverlayCallback, nullptr);
}

} // namespace

extern "C" __declspec(dllexport) const char* NAME = "ShutterSix_Pipe";
extern "C" __declspec(dllexport) const char* DESCRIPTION =
    "ShutterSix ReShade 6.8+ companion add-on: always-visible DX12 Rangefinder UI, Optics shader bridge, 3D LUT hot-upload, DLSS 5 NR, and HDR/Depth capture.";

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    switch (reason) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(hModule);
            if (!reshade::register_addon(hModule)) {
                return FALSE;
            }
            reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: registered addon (API 20, DX12 reshade_present overlay)");
            reshade::register_event<reshade::addon_event::init_effect_runtime>(&OnInitEffectRuntime);
            reshade::register_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroyEffectRuntime);
            reshade::register_event<reshade::addon_event::reshade_reloaded_effects>(&OnReloadedEffects);
            reshade::register_event<reshade::addon_event::init_swapchain>(&OnInitSwapchain);
            reshade::register_event<reshade::addon_event::destroy_swapchain>(&OnDestroySwapchain);
            reshade::register_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::register_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::register_event<reshade::addon_event::reshade_present>(&OnReshadePresent);
            s6::pipe::game_ui::Register();
            break;

        case DLL_PROCESS_DETACH:
            s6::pipe::game_ui::Unregister();
            reshade::unregister_event<reshade::addon_event::reshade_present>(&OnReshadePresent);
            reshade::unregister_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::unregister_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::unregister_event<reshade::addon_event::destroy_swapchain>(&OnDestroySwapchain);
            reshade::unregister_event<reshade::addon_event::init_swapchain>(&OnInitSwapchain);
            reshade::unregister_event<reshade::addon_event::reshade_reloaded_effects>(&OnReloadedEffects);
            reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroyEffectRuntime);
            reshade::unregister_event<reshade::addon_event::init_effect_runtime>(&OnInitEffectRuntime);
            s6::pipe::dx12_ui::Shutdown();
            s6::pipe::capture::ShutdownWriter();
            g_pipe.ipc.Close();
            reshade::unregister_addon(hModule);
            break;

        default:
            break;
    }
    return TRUE;
}
