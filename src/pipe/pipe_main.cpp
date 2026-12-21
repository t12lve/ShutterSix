// SPDX-License-Identifier: GPL-3.0-or-later
// ShutterSix_Pipe.addon64 — Optional ReShade 6.8+ companion add-on (ABI 20).
// Renders the always-visible Rangefinder overlay (Toasts, Telemetry Strip, Drawer) inside
// reshade_present using an isolated ImGuiContext* — zero double DX12 hook, zero Home required.

#include "pipe_capture.h"
#include "pipe_dlss_nr.h"
#include "pipe_dx12_ui.h"
#include "pipe_lut_upload.h"
#include "pipe_state.h"
#include "pipe_viewport.h"

#include "../ui/rangefinder_ui.h"
#include "../vicesuite.h"

#include <Windows.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

s6::pipe::PipeContext g_pipe;
s6::ui::RangefinderUiState g_uiState{};
s6::ui::RangefinderViewModel g_uiVm{};
std::vector<s6::pipe::lut_upload::DiscoveredLut> g_cachedLuts;
bool g_lutsScanned = false;
bool g_loggedFirstBeginEffects = false;
bool g_announcedPipeReady = false;
bool g_hasPrevToastSnap = false;
s6::ipc::ShutterSixIpcBlock g_prevToastSnap{};
uint32_t g_lastToastSeq = 0u;
uint32_t g_telemetryToggleSeq = 0u;
uint32_t g_timeToggleSeq = 0u;
uint32_t g_hudToggleSeq = 0u;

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
    snap.pipeFlags = flags;
    // Written every time, so a stale ASI write cannot lose a click.
    snap.telemetryToggleSeq = g_telemetryToggleSeq;
    snap.timeToggleSeq = g_timeToggleSeq;
    snap.hudToggleSeq = g_hudToggleSeq;
    snap.nrDetected = g_pipe.nr.detected ? 1u : 0u;
    if (g_pipe.activeRuntime) {
        snap.gameHwnd = static_cast<uint64_t>(
            reinterpret_cast<uintptr_t>(g_pipe.activeRuntime->get_hwnd()));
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

void OnInitEffectRuntime(reshade::api::effect_runtime* runtime) {
    g_pipe.activeRuntime = runtime;
    g_pipe.gameDir = GetHostProcessDir();
    const bool ipcOk = g_pipe.ipc.Open(true);

    s6::pipe::lut_upload::CacheOpticsUniforms(runtime, g_pipe.uniforms);
    g_pipe.shaderActive = g_pipe.uniforms.valid;
    g_pipe.nr = s6::pipe::dlss_nr::DetectRuntime(runtime);
    g_pipe.depthAvailable = s6::pipe::capture::IsDepthAvailable(runtime);
    g_lutsScanned = false;
    g_loggedFirstBeginEffects = false;

    if (ipcOk) {
        s6::ipc::ShutterSixIpcBlock snap{};
        if (g_pipe.ipc.Read(snap)) {
            g_pipe.lastSnapshot = snap;
            g_pipe.hasSnapshot = true;
            g_lastToastSeq = snap.toastSeq;
        }
        RefreshPipeFlags(g_pipe.lastSnapshot);
        g_pipe.ipc.Write(g_pipe.lastSnapshot);
    }

    char msg[256]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: init_effect_runtime | IPC=%s | Optics=%d | Depth=%d | DLSS5_NR=%d (%s)",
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
    if (g_pipe.activeRuntime == runtime) {
        s6::pipe::dx12_ui::OnSwapchainReset();
        g_pipe.activeRuntime = nullptr;
        g_pipe.uniforms = {};
        g_pipe.shaderActive = false;
        reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: destroy_effect_runtime");
    }
}

void OnInitSwapchain(reshade::api::swapchain* /*swapchain*/, bool resize) {
    if (resize) {
        s6::pipe::dx12_ui::OnSwapchainReset();
    }
}

void OnDestroySwapchain(reshade::api::swapchain* /*swapchain*/, bool /*resize*/) {
    s6::pipe::dx12_ui::OnSwapchainReset();
}

void OnReshadeBeginEffects(reshade::api::effect_runtime* runtime,
                           reshade::api::command_list* /*cmdList*/,
                           reshade::api::resource_view /*rtv*/,
                           reshade::api::resource_view /*rtvSrgb*/) {
    if (runtime != g_pipe.activeRuntime) {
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
            g_pipe.lutLoaded = s6::pipe::lut_upload::LoadAndUploadLut(
                runtime, g_pipe.uniforms, g_pipe.gameDir, requestedLut, g_pipe.activeLutSize);
            if (g_pipe.lutLoaded) {
                s6::ui::PushToast("LUT", requestedLut.c_str(), s6::ui::ToastTone::Active, "ipc_lut");
            }
        } else {
            g_pipe.lutLoaded = false;
        }
    }

    const bool bypassForCapture = (g_pipe.capturePhase == s6::pipe::CapturePhase::CaptureFrameB);
    s6::pipe::lut_upload::PushOpticsUniforms(
        runtime, g_pipe.uniforms, snap, g_pipe.activeLutSize, g_pipe.lutLoaded, bypassForCapture);

    if (g_pipe.capturePhase == s6::pipe::CapturePhase::Idle) {
        s6::pipe::dlss_nr::ApplyMode(runtime, g_pipe.nr, snap.nrMode, false, snap.nrIntensity);
    }
}

void OnReshadeFinishEffects(reshade::api::effect_runtime* runtime,
                            reshade::api::command_list* /*cmdList*/,
                            reshade::api::resource_view /*rtv*/,
                            reshade::api::resource_view /*rtvSrgb*/) {
    if (runtime != g_pipe.activeRuntime) {
        return;
    }
    if (!g_pipe.hasSnapshot) {
        return;
    }

    s6::ipc::ShutterSixIpcBlock snap = g_pipe.lastSnapshot;
    s6::pipe::capture::StepCaptureStateMachine(g_pipe, runtime, snap);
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
    g_uiVm.lutLoaded = g_pipe.lutLoaded;
    g_uiVm.captureBusy = (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle);

    // Hide all overlay elements cleanly during screenshot capture frames.
    if (g_uiVm.captureBusy) {
        return;
    }

    // Toasts ALWAYS render (even when Telemetry Strip H and Right Drawer Tab are closed).
    s6::ui::RenderToasts(g_uiVm.drawerOpen, g_uiVm.captureBusy, g_uiVm.uiScale, g_uiVm.viewportW, nullptr);

    bool dirty = false;
    s6::ui::RangefinderCallbacks cb{};
    cb.onReloadLuts = [&]() {
        RefreshLutCatalog();
        ++snap.lutReloadSeq;
        s6::ui::PushToast("LUTS", "RELOADED", s6::ui::ToastTone::Success, "ipc_lut_reload");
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
    if (runtime != g_pipe.activeRuntime) {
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
            reshade::register_event<reshade::addon_event::init_swapchain>(&OnInitSwapchain);
            reshade::register_event<reshade::addon_event::destroy_swapchain>(&OnDestroySwapchain);
            reshade::register_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::register_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::register_event<reshade::addon_event::reshade_present>(&OnReshadePresent);
            break;

        case DLL_PROCESS_DETACH:
            reshade::unregister_event<reshade::addon_event::reshade_present>(&OnReshadePresent);
            reshade::unregister_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::unregister_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::unregister_event<reshade::addon_event::destroy_swapchain>(&OnDestroySwapchain);
            reshade::unregister_event<reshade::addon_event::init_swapchain>(&OnInitSwapchain);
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
