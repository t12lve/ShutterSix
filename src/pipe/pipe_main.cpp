// SPDX-License-Identifier: GPL-3.0-or-later
// ShutterSix_Pipe.addon64 — Optional ReShade 6.8+ companion add-on (ABI 20).

#include "pipe_capture.h"
#include "pipe_dlss_nr.h"
#include "pipe_lut_upload.h"
#include "pipe_state.h"

#include "../ui/rangefinder_style.h"
#include "../ui/rangefinder_ui.h"

#include <imgui.h>
#include <Windows.h>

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
bool g_styleApplied = false;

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
    snap.nrDetected = g_pipe.nr.detected ? 1u : 0u;
}

void OnInitEffectRuntime(reshade::api::effect_runtime* runtime) {
    g_pipe.activeRuntime = runtime;
    g_pipe.gameDir = GetHostProcessDir();
    g_pipe.ipc.Open(true);

    s6::pipe::lut_upload::CacheOpticsUniforms(runtime, g_pipe.uniforms);
    g_pipe.shaderActive = g_pipe.uniforms.valid;
    g_pipe.nr = s6::pipe::dlss_nr::DetectRuntime(runtime);
    g_pipe.depthAvailable = s6::pipe::capture::IsDepthAvailable(runtime);
    g_lutsScanned = false;
    g_styleApplied = false;
}

void OnDestroyEffectRuntime(reshade::api::effect_runtime* runtime) {
    if (g_pipe.activeRuntime == runtime) {
        g_pipe.activeRuntime = nullptr;
        g_pipe.uniforms = {};
        g_pipe.shaderActive = false;
        g_styleApplied = false;
    }
}

void OnReshadeBeginEffects(reshade::api::effect_runtime* runtime,
                           reshade::api::command_list* /*cmdList*/,
                           reshade::api::resource_view /*rtv*/,
                           reshade::api::resource_view /*rtvSrgb*/) {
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

void OnReshadeOverlay(reshade::api::effect_runtime* runtime) {
    if (runtime != g_pipe.activeRuntime) {
        return;
    }
    if (!g_styleApplied) {
        s6::ui::ApplyRangefinderStyle(ImGui::GetStyle());
        g_styleApplied = true;
    }
    if (!g_lutsScanned) {
        RefreshLutCatalog();
    }

    uint32_t vpW = 1920u;
    uint32_t vpH = 1080u;
    runtime->get_screenshot_width_and_height(&vpW, &vpH);

    s6::ipc::ShutterSixIpcBlock snap = g_pipe.lastSnapshot;
    g_uiVm.SyncFromIpc(snap);
    g_uiVm.isReshadePipe = true;
    g_uiVm.runtimeLabel = "RESHADE";
    g_uiVm.viewportW = vpW;
    g_uiVm.viewportH = vpH;
    g_uiVm.nrDetected = g_pipe.nr.detected;
    g_uiVm.lutLoaded = g_pipe.lutLoaded;
    g_uiVm.captureBusy = (g_pipe.capturePhase != s6::pipe::CapturePhase::Idle);

    // Hide UI automatically while capturing frames.
    if (g_uiVm.captureBusy) {
        return;
    }

    bool dirty = false;
    s6::ui::RangefinderCallbacks cb{};
    cb.onReloadLuts = [&]() {
        RefreshLutCatalog();
        ++snap.lutReloadSeq;
        dirty = true;
    };
    cb.onCaptureShutter = [&]() {
        ++snap.captureReqSeq;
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
        s6::ui::RenderRangefinderDrawer(g_uiVm, cb, g_uiState);
    }

    if (dirty) {
        g_uiVm.WriteToIpc(snap);
        RefreshPipeFlags(snap);
        g_pipe.lastSnapshot = snap;
        g_pipe.hasSnapshot = true;
        g_pipe.ipc.Write(snap);
    }
}

} // namespace

extern "C" __declspec(dllexport) const char* NAME = "ShutterSix_Pipe";
extern "C" __declspec(dllexport) const char* DESCRIPTION =
    "ShutterSix ReShade 6.8+ companion add-on: Optics shader bridge, 3D LUT hot-upload, DLSS 5 NR, and HDR/Depth capture.";

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*reserved*/) {
    switch (reason) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(hModule);
            if (!reshade::register_addon(hModule)) {
                return FALSE;
            }
            reshade::register_event<reshade::addon_event::init_effect_runtime>(&OnInitEffectRuntime);
            reshade::register_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroyEffectRuntime);
            reshade::register_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::register_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::register_event<reshade::addon_event::reshade_overlay>(&OnReshadeOverlay);
            break;

        case DLL_PROCESS_DETACH:
            reshade::unregister_event<reshade::addon_event::reshade_overlay>(&OnReshadeOverlay);
            reshade::unregister_event<reshade::addon_event::reshade_finish_effects>(&OnReshadeFinishEffects);
            reshade::unregister_event<reshade::addon_event::reshade_begin_effects>(&OnReshadeBeginEffects);
            reshade::unregister_event<reshade::addon_event::destroy_effect_runtime>(&OnDestroyEffectRuntime);
            reshade::unregister_event<reshade::addon_event::init_effect_runtime>(&OnInitEffectRuntime);
            s6::pipe::capture::ShutdownWriter();
            g_pipe.ipc.Close();
            reshade::unregister_addon(hModule);
            break;

        default:
            break;
    }
    return TRUE;
}

// ReShade 6.8's imgui_function_table_19250 omits ImFont::CalcTextSizeA; forward cleanly
// through ImGui::CalcTextSize (which IS in the host function table) scaled by size / GetFontSize().
ImVec2 ImFont::CalcTextSizeA(float size, float /*max_width*/, float wrap_width,
                             const char* text_begin, const char* text_end,
                             const char** remaining) {
    if (remaining) {
        *remaining = text_end ? text_end : (text_begin ? text_begin + std::strlen(text_begin) : nullptr);
    }
    const ImVec2 base = ImGui::CalcTextSize(text_begin, text_end, false, wrap_width);
    const float curSize = ImGui::GetFontSize();
    if (curSize > 0.0f && size > 0.0f && size != curSize) {
        const float scale = size / curSize;
        return ImVec2(base.x * scale, base.y * scale);
    }
    return base;
}
