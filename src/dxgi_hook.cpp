// SPDX-License-Identifier: GPL-3.0-or-later
#include "dxgi_hook.h"

#include "config.h"
#include "freecam.h"
#include "hotsample.h"
#include "input.h"
#include "inspector.h"
#include "mcp/mcp_bridge.h"
#include "overlay.h"
#include "rage/photo_cam.h"
#include "vicesuite.h"
#include "vtable_indices.h"

#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

// Declared in imgui_impl_win32.h only behind #if 0, by design.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string_view>
#include <vector>

namespace vc::DxgiHook {

namespace {

using Microsoft::WRL::ComPtr;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ResizeBuffers1Fn = HRESULT(STDMETHODCALLTYPE*)(
    IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);
using ExecuteCommandListsFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

struct FrameContext {
    ComPtr<ID3D12CommandAllocator> commandAllocator;
    ComPtr<ID3D12Resource> renderTarget;
    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle{};
    UINT64 fenceValue = 0;
};

struct SrvDescriptorAllocator {
    ComPtr<ID3D12DescriptorHeap> heap;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuStart{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuStart{};
    UINT incrementSize = 0;
    UINT capacity = 0;
    std::vector<UINT> freeIndices;
    std::mutex mutex;

    bool Initialize(ID3D12Device* device, UINT numDescriptors) {
        std::lock_guard<std::mutex> lock(mutex);
        ResetLocked();

        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = numDescriptors;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)))) {
            return false;
        }

        cpuStart = heap->GetCPUDescriptorHandleForHeapStart();
        gpuStart = heap->GetGPUDescriptorHandleForHeapStart();
        incrementSize = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        capacity = numDescriptors;

        freeIndices.reserve(numDescriptors);
        for (UINT i = numDescriptors; i > 0; --i) {
            freeIndices.push_back(i - 1);
        }
        return true;
    }

    void Reset() {
        std::lock_guard<std::mutex> lock(mutex);
        ResetLocked();
    }

    void ResetLocked() {
        heap.Reset();
        cpuStart = {};
        gpuStart = {};
        incrementSize = 0;
        capacity = 0;
        freeIndices.clear();
    }

    static void Alloc(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
        D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        auto* self = static_cast<SrvDescriptorAllocator*>(info->UserData);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->freeIndices.empty()) {
            *outCpu = {};
            *outGpu = {};
            return;
        }
        const UINT idx = self->freeIndices.back();
        self->freeIndices.pop_back();
        outCpu->ptr = self->cpuStart.ptr + static_cast<SIZE_T>(idx) * self->incrementSize;
        outGpu->ptr = self->gpuStart.ptr + static_cast<UINT64>(idx) * self->incrementSize;
    }

    static void Free(
        ImGui_ImplDX12_InitInfo* info,
        D3D12_CPU_DESCRIPTOR_HANDLE cpu,
        D3D12_GPU_DESCRIPTOR_HANDLE /*gpu*/) {
        auto* self = static_cast<SrvDescriptorAllocator*>(info->UserData);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->incrementSize == 0 || cpu.ptr < self->cpuStart.ptr) {
            return;
        }
        const UINT idx = static_cast<UINT>((cpu.ptr - self->cpuStart.ptr) / self->incrementSize);
        if (idx < self->capacity) {
            self->freeIndices.push_back(idx);
        }
    }
};

struct HotkeyEdgeState {
    bool prevCam = false;
    bool prevCamAlt = false;
    bool prevHud = false;
    bool prevInspector = false;
    bool prevCorner = false;
    bool prevTeleport = false;
    bool prevShutter = false;
    bool prevTimestop = false;
    bool prevFrameSkip = false;
    bool prevGameHud = false;
    bool prevPlayShot = false;
    bool prevShowStage = false;
    bool prevSlots[kNumCameraSlots]{};
};

std::atomic<bool> g_pipePumpMode{ false };
HWND g_pumpHwnd = nullptr;

// Module & configuration (render thread, under g_renderMutex)
std::filesystem::path g_dataDir;
Config g_config{};
ULONGLONG g_lastIniCheckTick = 0;
FILETIME g_lastIniWriteTime{};
HotkeyEdgeState g_hotkeyState{};

// Free camera / inspector
bool g_inputInstalled = false;
bool g_inspectorOpen = false;
LARGE_INTEGER g_lastTickQpc{};

// Hook targets & originals
void* g_presentTarget = nullptr;
void* g_present1Target = nullptr;
void* g_resizeBuffersTarget = nullptr;
void* g_resizeBuffers1Target = nullptr;
void* g_executeCmdListsTarget = nullptr;
PresentFn g_oPresent = nullptr;
Present1Fn g_oPresent1 = nullptr;
ResizeBuffersFn g_oResizeBuffers = nullptr;
ResizeBuffers1Fn g_oResizeBuffers1 = nullptr;
ExecuteCommandListsFn g_oExecuteCommandLists = nullptr;
std::atomic<bool> g_hooksInstalled{ false };
std::atomic<bool> g_shuttingDown{ false };

// Queue capture synchronization
std::atomic<ID3D12Device*> g_deviceRaw{ nullptr };
std::atomic<bool> g_queueCaptured{ false };
std::mutex g_queueMutex;
ComPtr<ID3D12CommandQueue> g_commandQueue;

// Render state (guarded by g_renderMutex)
std::mutex g_renderMutex;
bool g_initialized = false;
bool g_imguiWin32Init = false;
bool g_imguiDx12Init = false;
HWND g_gameHwnd = nullptr;
ComPtr<IDXGISwapChain3> g_swapChain;
ComPtr<ID3D12Device> g_device;
ComPtr<ID3D12DescriptorHeap> g_rtvHeap;
ComPtr<ID3D12GraphicsCommandList> g_commandList;
ComPtr<ID3D12Fence> g_fence;
HANDLE g_fenceEvent = nullptr;
UINT64 g_fenceValue = 0;
DXGI_FORMAT g_rtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
std::vector<FrameContext> g_frameContexts;
SrvDescriptorAllocator g_srvAlloc;

bool GetIniWriteTime(FILETIME& outFt) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(GetIniPath(g_dataDir).c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    outFt = fad.ftLastWriteTime;
    return true;
}

void ApplyConfig(Config cfg) {
    g_config = std::move(cfg);
    Input::SetHotkeys(g_config);
    if (g_inputInstalled) {
        FreeCam::OnConfigReloaded(g_config);
        s6::mcp::SetEnabled(g_config.mcpEnabled);
    }
}

void PollIniHotReload() {
    const ULONGLONG nowTick = GetTickCount64();
    if ((nowTick - g_lastIniCheckTick) < 500) {
        return;
    }
    g_lastIniCheckTick = nowTick;

    FILETIME ft{};
    if (GetIniWriteTime(ft) && CompareFileTime(&ft, &g_lastIniWriteTime) != 0) {
        g_lastIniWriteTime = ft;
        ApplyConfig(LoadOrCreateConfig(g_dataDir));
    }
}

bool IsGameFocused() {
    DWORD fgPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
    return fgPid == GetCurrentProcessId();
}

void SetInspectorOpen(bool open) {
    if (g_inspectorOpen != open) {
        Input::ResetMenuState();
    }
    g_inspectorOpen = open;
    // Never swallow user input into an invisible drawer if the pipe is absent/unresponsive.
    const bool uiVisible = !g_pipePumpMode.load(std::memory_order_acquire) || FreeCam::IsPipeActive();
    Input::SetUiOpen(open && uiVisible);
}

void PollHotkeys(bool focused, bool textInputActive) {
    textInputActive = textInputActive || (g_inspectorOpen && FreeCam::IsKeyCaptureActive());
    if (!focused) {
        g_hotkeyState = {};
        return;
    }

    // Read below every user32 detour: works for RIDEV_NOLEGACY games (no WM_KEYDOWN) and is never
    // masked by our own or another mod's suppression. Every bind is an exact chord, so Ctrl+F12 or
    // a ViceMon Ctrl+Shift chord never doubles as a bare ViceCam key.
    const auto& ctl = g_config.controls;
    const unsigned hudMods = Input::HotkeyMods(g_config);
    const bool camDown = !textInputActive && vicesuite::ChordDown(ctl.keyToggleFreecam, 0);
    const bool camAltDown = !textInputActive &&
                            vicesuite::ChordDown(ctl.keyToggleFreecamAlt, static_cast<unsigned>(ctl.keyToggleFreecamAltMods));
    const bool inspectorDown = !textInputActive && vicesuite::ChordDown(ctl.keyToggleMenu, 0);
    const bool hudDown = !textInputActive && vicesuite::ChordDown(g_config.toggleHudVk, hudMods);
    const bool cornerDown = vicesuite::ChordDown(g_config.cornerVk, vicesuite::kModCtrl);
    const bool teleportDown = !textInputActive && FreeCam::IsActive() &&
                              vicesuite::ChordDown(ctl.keyTeleport, static_cast<unsigned>(ctl.keyTeleportMods));
    const bool shutterDown = !textInputActive && FreeCam::IsActive() &&
                             (vicesuite::ChordDown(ctl.keyShutter, 0) || vicesuite::ChordDown(ctl.keyShutterAlt, 0));
    const bool timestopDown = !textInputActive &&
                              (vicesuite::ChordDown(ctl.keyTimestop, 0) || vicesuite::ChordDown(ctl.keyTimestopAlt, 0));
    const bool frameSkipDown = !textInputActive &&
                               (vicesuite::ChordDown(ctl.keyFrameSkip, 0) || vicesuite::ChordDown(ctl.keyFrameSkipAlt, 0));
    const bool gameHudDown = !textInputActive && vicesuite::ChordDown(ctl.keyGameHud, 0);
    const bool playShotDown = !textInputActive && vicesuite::ChordDown(ctl.keyPlayShot, 0);
    const bool showStageDown = !textInputActive && vicesuite::ChordDown(ctl.keyShowStage, 0);

    if ((camDown && !g_hotkeyState.prevCam) || (camAltDown && !g_hotkeyState.prevCamAlt)) {
        const auto snap = FreeCam::GetSnapshot();
        const auto rt = FreeCam::GetRuntimeStatus();
        const bool fresh = FreeCam::IsScriptTickFresh(350u);
        FreeCam::LogEvent("Hotkey End: focused=%d tickFresh=%d ticks=%llu pauseFlags=0x%X active=%d cam=%d exists=%d isActive=%d isRender=%d rtState=%d photoHook=%d status=\"%s\"",
                          focused ? 1 : 0, fresh ? 1 : 0,
                          static_cast<unsigned long long>(rt.scriptTicks),
                          snap.pauseStateFlags, snap.active ? 1 : 0,
                          snap.camHandle, snap.camExists ? 1 : 0,
                          snap.camIsActive ? 1 : 0, snap.camIsRendering ? 1 : 0,
                          static_cast<int>(rt.state), vc::rage::photo_cam::Installed() ? 1 : 0,
                          rt.statusText.c_str());
        if (!fresh) {
            FreeCam::ForceReleaseInput();
            // Without our own hook, VISE's ticks are all we get, and they stop with the frame number.
            const bool viseOnly = !rt.hookInstalled && std::string_view(FreeCam::RuntimeName()) == "VISE";
            FreeCam::PushIpcToast("FREECAM", viseOnly ? "BLOCKED BY VISE" : "PAUSED BY GAME", 0u);
        } else {
            FreeCam::Toggle(); // the script tick announces the real outcome
        }
    }
    if (inspectorDown && !g_hotkeyState.prevInspector) {
        const bool nextOpen = !g_inspectorOpen;
        SetInspectorOpen(nextOpen);
        FreeCam::LogEvent("Hotkey Menu: drawer=%d pipeActive=%d", nextOpen ? 1 : 0, FreeCam::IsPipeActive() ? 1 : 0);
        FreeCam::PushIpcToast("DRAWER", nextOpen ? "OPEN" : "CLOSED", nextOpen ? 1u : 0u);
    }
    if (teleportDown && !g_hotkeyState.prevTeleport) {
        FreeCam::TeleportPlayerHere(FreeCam::TeleportGroundSnap());
        FreeCam::PushIpcToast("TELEPORT", "PLAYER MOVED", 2u);
    }
    if (shutterDown && !g_hotkeyState.prevShutter) {
        FreeCam::TriggerShutter();
        FreeCam::LogEvent("Hotkey Shutter triggered");
        FreeCam::PushIpcToast("SHUTTER", "CAPTURING", 2u);
    }
    if (timestopDown && !g_hotkeyState.prevTimestop) {
        const bool nextPaused = !FreeCam::GetControls().timePaused;
        FreeCam::ToggleTimestop();
        FreeCam::LogEvent("Hotkey Timestop: paused=%d", nextPaused ? 1 : 0);
        FreeCam::PushIpcToast("TIMESTOP", nextPaused ? "ON" : "OFF", nextPaused ? 1u : 0u);
    }
    if (frameSkipDown && !g_hotkeyState.prevFrameSkip) {
        FreeCam::QueueFrameSkip(g_config.frameSkipCount);
        char val[24]{};
        std::snprintf(val, sizeof(val), "+%d", g_config.frameSkipCount);
        FreeCam::PushIpcToast("FRAME SKIP", val, 1u);
    }
    if (gameHudDown && !g_hotkeyState.prevGameHud) {
        const bool nextHidden = !FreeCam::GetControls().gameHudHidden;
        FreeCam::ToggleGameHud();
        FreeCam::LogEvent("Hotkey GameHud: hidden=%d", nextHidden ? 1 : 0);
        FreeCam::PushIpcToast("HUD", nextHidden ? "HIDDEN" : "VISIBLE", nextHidden ? 1u : 0u);
    }
    if (playShotDown && !g_hotkeyState.prevPlayShot) {
        (void)FreeCam::ToggleShot();
    }
    if (showStageDown && !g_hotkeyState.prevShowStage) {
        (void)FreeCam::ToggleStage();
    }
    if (hudDown && !g_hotkeyState.prevHud) {
        ToggleTelemetryStrip();
    }
    if (cornerDown && !g_hotkeyState.prevCorner) {
        g_config.hudCorner = static_cast<HudCorner>((static_cast<uint8_t>(g_config.hudCorner) + 1) % 4);
        SaveHudCorner(g_dataDir, g_config.hudCorner);
        GetIniWriteTime(g_lastIniWriteTime);
        NotifyCornerChanged(g_config.hudCorner);
    }

    // Camera slots 1..5: Ctrl + key saves, the bare key recalls.
    for (size_t i = 0; i < kNumCameraSlots; ++i) {
        const uint32_t fvk = kSlotKeys[i];
        const bool saveDown = !textInputActive && FreeCam::IsActive() && vicesuite::ChordDown(fvk, vicesuite::kModCtrl);
        const bool recallDown = !textInputActive && vicesuite::ChordDown(fvk, 0);
        const bool anyDown = saveDown || recallDown;
        if (anyDown && !g_hotkeyState.prevSlots[i]) {
            char slotLbl[16]{};
            std::snprintf(slotLbl, sizeof(slotLbl), "SLOT %zu", i + 1);
            if (saveDown) {
                (void)FreeCam::SaveSlot(i);
                FreeCam::PushIpcToast(slotLbl, "SAVED", 2u);
            } else {
                const bool ok = FreeCam::RecallSlot(i);
                FreeCam::PushIpcToast(slotLbl, ok ? "RECALLED" : "EMPTY", ok ? 1u : 0u);
            }
        }
        g_hotkeyState.prevSlots[i] = anyDown;
    }

    g_hotkeyState.prevCam = camDown;
    g_hotkeyState.prevCamAlt = camAltDown;
    g_hotkeyState.prevHud = hudDown;
    g_hotkeyState.prevInspector = inspectorDown;
    g_hotkeyState.prevCorner = cornerDown;
    g_hotkeyState.prevTeleport = teleportDown;
    g_hotkeyState.prevShutter = shutterDown;
    g_hotkeyState.prevTimestop = timestopDown;
    g_hotkeyState.prevFrameSkip = frameSkipDown;
    g_hotkeyState.prevGameHud = gameHudDown;
    g_hotkeyState.prevPlayShot = playShotDown;
    g_hotkeyState.prevShowStage = showStageDown;
}

void TickCamera(bool focused, bool textInputActive) {
    textInputActive = textInputActive || (g_inspectorOpen && FreeCam::IsKeyCaptureActive());
    LARGE_INTEGER now{};
    LARGE_INTEGER freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const float dt = g_lastTickQpc.QuadPart == 0
        ? 0.0f
        : static_cast<float>(now.QuadPart - g_lastTickQpc.QuadPart) / static_cast<float>(freq.QuadPart);
    g_lastTickQpc = now;

    const GlobalChords chords = Input::PollGlobalChords(g_config.controls, focused);
    if (chords.toggleCam) {
        FreeCam::Toggle();
    }
    if (chords.toggleMenu) {
        SetInspectorOpen(!g_inspectorOpen);
    }
    if (chords.teleport && FreeCam::IsActive()) {
        FreeCam::TeleportPlayerHere(FreeCam::TeleportGroundSnap());
    }

    FreeCam::TickRender(g_config, dt, focused, textInputActive);
}

bool IsDeviceRemovedHr(HRESULT hr) noexcept {
    return hr == DXGI_ERROR_DEVICE_REMOVED ||
           hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG;
}

bool IsCurrentDeviceRemoved() noexcept {
    return g_device && FAILED(g_device->GetDeviceRemovedReason());
}

void WaitForGpu() {
    if (!g_commandQueue || !g_fence || !g_fenceEvent || IsCurrentDeviceRemoved()) {
        return;
    }
    if (g_fence->GetCompletedValue() == UINT64_MAX) {
        return;
    }
    const UINT64 waitVal = ++g_fenceValue;
    if (SUCCEEDED(g_commandQueue->Signal(g_fence.Get(), waitVal))) {
        const UINT64 completed = g_fence->GetCompletedValue();
        if (completed != UINT64_MAX && completed < waitVal) {
            if (SUCCEEDED(g_fence->SetEventOnCompletion(waitVal, g_fenceEvent))) {
                WaitForSingleObject(g_fenceEvent, 2000);
            }
        }
    }
}

void ReleaseSwapChainTargets() {
    g_frameContexts.clear();
    g_rtvHeap.Reset();
}

bool CreateSwapChainTargets(IDXGISwapChain3* swapChain, UINT bufferCount, DXGI_FORMAT rtvFormat) {
    ReleaseSwapChainTargets();

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = bufferCount;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(g_device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_rtvHeap)))) {
        return false;
    }

    const UINT rtvStep = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();

    g_frameContexts.resize(bufferCount);
    for (UINT i = 0; i < bufferCount; ++i) {
        FrameContext& ctx = g_frameContexts[i];
        ctx.rtvHandle.ptr = rtvStart.ptr + static_cast<SIZE_T>(i) * rtvStep;
        if (FAILED(swapChain->GetBuffer(i, IID_PPV_ARGS(&ctx.renderTarget)))) {
            ReleaseSwapChainTargets();
            return false;
        }
        D3D12_RENDER_TARGET_VIEW_DESC rtvViewDesc{};
        rtvViewDesc.Format = rtvFormat;
        rtvViewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        g_device->CreateRenderTargetView(ctx.renderTarget.Get(), &rtvViewDesc, ctx.rtvHandle);

        if (FAILED(g_device->CreateCommandAllocator(
                D3D12_COMMAND_LIST_TYPE_DIRECT,
                IID_PPV_ARGS(&ctx.commandAllocator)))) {
            ReleaseSwapChainTargets();
            return false;
        }
    }
    return true;
}

bool InitImGuiDx12(UINT bufferCount, DXGI_FORMAT rtvFormat) {
    ImGui_ImplDX12_InitInfo info{};
    info.Device = g_device.Get();
    info.CommandQueue = g_commandQueue.Get();
    info.NumFramesInFlight = static_cast<int>(bufferCount);
    info.RTVFormat = rtvFormat;
    info.DSVFormat = DXGI_FORMAT_UNKNOWN;
    info.UserData = &g_srvAlloc;
    info.SrvDescriptorHeap = g_srvAlloc.heap.Get();
    info.SrvDescriptorAllocFn = &SrvDescriptorAllocator::Alloc;
    info.SrvDescriptorFreeFn = &SrvDescriptorAllocator::Free;

    if (!ImGui_ImplDX12_Init(&info)) {
        return false;
    }
    g_imguiDx12Init = true;
    return true;
}

// Only used on the render thread under g_renderMutex (never under the loader lock).
void CleanupRenderState(bool waitForGpu = true) {
    if (waitForGpu && !IsCurrentDeviceRemoved()) {
        WaitForGpu();
    }

    if (g_imguiDx12Init) {
        ImGui_ImplDX12_Shutdown();
        g_imguiDx12Init = false;
    }
    if (g_imguiWin32Init) {
        ImGui_ImplWin32_Shutdown();
        g_imguiWin32Init = false;
    }
    if (ImGui::GetCurrentContext()) {
        ShutdownOverlay();
        ImGui::DestroyContext();
    }

    ReleaseSwapChainTargets();
    g_srvAlloc.Reset();
    g_commandList.Reset();
    g_fence.Reset();
    g_fenceValue = 0;
    if (g_fenceEvent) {
        CloseHandle(g_fenceEvent);
        g_fenceEvent = nullptr;
    }
    {
        std::lock_guard<std::mutex> queueLock(g_queueMutex);
        g_commandQueue.Reset();
    }
    g_device.Reset();
    g_swapChain.Reset();
    g_gameHwnd = nullptr;
    g_initialized = false;
}

// Releases all D3D12/DXGI references on DXGI_ERROR_DEVICE_REMOVED / DEVICE_RESET and re-arms
// ExecuteCommandLists capture so ViceCam can cleanly re-initialize if the host recreates its device.
void ResetForDeviceLost(bool deviceRemoved) {
    CleanupRenderState(!deviceRemoved);
    {
        std::lock_guard<std::mutex> queueLock(g_queueMutex);
        g_deviceRaw.store(nullptr, std::memory_order_release);
        g_commandQueue.Reset();
        g_queueCaptured.store(false, std::memory_order_release);
    }
    // Clearing g_queueCaptured re-arms capture; the hook itself stays enabled for the process lifetime.
}

bool InitializeRenderState(IDXGISwapChain3* swapChain, ID3D12Device* device) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swapChain->GetDesc(&desc)) || desc.BufferCount == 0 || !desc.OutputWindow) {
        return false;
    }

    g_swapChain = swapChain;
    g_device = device;
    g_gameHwnd = desc.OutputWindow;
    g_rtvFormat = desc.BufferDesc.Format;

    if (!g_srvAlloc.Initialize(g_device.Get(), 64)) {
        CleanupRenderState();
        return false;
    }

    if (!CreateSwapChainTargets(swapChain, desc.BufferCount, g_rtvFormat)) {
        CleanupRenderState();
        return false;
    }

    if (FAILED(g_device->CreateCommandList(
            0,
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            g_frameContexts[0].commandAllocator.Get(),
            nullptr,
            IID_PPV_ARGS(&g_commandList)))) {
        CleanupRenderState();
        return false;
    }
    g_commandList->Close();

    if (FAILED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
        CleanupRenderState();
        return false;
    }
    g_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_fenceEvent) {
        CleanupRenderState();
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard);
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;

    InitOverlayStyle();
    LoadOverlayFonts();

    if (!ImGui_ImplWin32_Init(g_gameHwnd)) {
        CleanupRenderState();
        return false;
    }
    g_imguiWin32Init = true;

    if (!InitImGuiDx12(desc.BufferCount, g_rtvFormat)) {
        CleanupRenderState();
        return false;
    }

    if (!g_inputInstalled) {
        Input::SetHotkeys(g_config);
        Input::Install(g_gameHwnd);
        // First frame: the exe is fully unpacked now, so AOB scans see real code.
        FreeCam::Initialize(g_dataDir, g_config);
        s6::mcp::SetEnabled(g_config.mcpEnabled);
        g_inputInstalled = true;
    }
    g_initialized = true;
    return true;
}

void RenderImGuiFrame() {
    if (!g_initialized || !g_swapChain || !g_commandQueue || g_frameContexts.empty()) {
        return;
    }
    if (IsCurrentDeviceRemoved()) {
        ResetForDeviceLost(true);
        return;
    }

    const UINT bbIdx = g_swapChain->GetCurrentBackBufferIndex();
    if (bbIdx >= g_frameContexts.size()) {
        return;
    }

    FrameContext& ctx = g_frameContexts[bbIdx];
    if (!ctx.renderTarget) {
        return;
    }
    const D3D12_RESOURCE_DESC rtDesc = ctx.renderTarget->GetDesc();
    const uint32_t backbufferWidth = static_cast<uint32_t>(rtDesc.Width);
    const uint32_t backbufferHeight = static_cast<uint32_t>(rtDesc.Height);
    if (backbufferWidth == 0 || backbufferHeight == 0) {
        return;
    }

    const UINT64 completedValue = g_fence->GetCompletedValue();
    if (completedValue == UINT64_MAX) {
        ResetForDeviceLost(true);
        return;
    }
    if (ctx.fenceValue != 0 && completedValue < ctx.fenceValue) {
        if (SUCCEEDED(g_fence->SetEventOnCompletion(ctx.fenceValue, g_fenceEvent))) {
            WaitForSingleObject(g_fenceEvent, 1000);
        }
        if (g_fence->GetCompletedValue() == UINT64_MAX || IsCurrentDeviceRemoved()) {
            ResetForDeviceLost(true);
            return;
        }
    }

    const HRESULT allocHr = ctx.commandAllocator->Reset();
    if (FAILED(allocHr)) {
        if (IsDeviceRemovedHr(allocHr) || IsCurrentDeviceRemoved()) {
            ResetForDeviceLost(true);
        }
        return;
    }
    const HRESULT listHr = g_commandList->Reset(ctx.commandAllocator.Get(), nullptr);
    if (FAILED(listHr)) {
        if (IsDeviceRemovedHr(listHr) || IsCurrentDeviceRemoved()) {
            ResetForDeviceLost(true);
        }
        return;
    }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = ctx.renderTarget.Get();
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_commandList->ResourceBarrier(1, &barrier);

    {
        // ImGui reads modifier keys through GetKeyState; let those calls see real state.
        Input::ScopedPassthrough passthrough;
        ImGuiIO& io = ImGui::GetIO();
        constexpr ImGuiConfigFlags kNoInput = ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard;
        io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard);
        io.ConfigFlags = g_inspectorOpen ? (io.ConfigFlags & ~kNoInput) : (io.ConfigFlags | kNoInput);
        io.MouseDrawCursor = g_inspectorOpen;  // games often hide the OS cursor
        Input::DrainUiMessages(&ImGui_ImplWin32_WndProcHandler);

        ImGui_ImplDX12_NewFrame();
        ImGui_ImplWin32_NewFrame();
        io.DisplaySize = ImVec2(static_cast<float>(backbufferWidth), static_cast<float>(backbufferHeight));
        io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
        ImGui::NewFrame();

        const SessionSnapshot snap = FreeCam::GetSnapshot();
        const SessionControls ctrl = FreeCam::GetControls();
        PillStatus status{};
        status.freeCam = snap.active;
        status.cutscenePlaying = snap.cutscenePlaying;
        status.mcpBridgeActive = s6::mcp::IsRunning();
        status.mcpClientConnected = s6::mcp::IsClientConnected();
        status.speed = snap.cam.speed;
        status.fov = snap.cam.fov;
        status.roll = snap.cam.roll;
        status.frameGuidePreset = ctrl.frameGuidePreset;
        status.guideRuleOfThirds = ctrl.guideRuleOfThirds;
        status.guideCenterMark = ctrl.guideCenterMark;
        RenderOverlay(status, g_config, backbufferWidth, backbufferHeight);

        if (g_inspectorOpen) {
            bool open = true;
            Inspector::Render(&open, g_config, g_dataDir);
            if (!open) {
                SetInspectorOpen(false);
            }
        }

        ImGui::Render();
    }

    g_commandList->OMSetRenderTargets(1, &ctx.rtvHandle, FALSE, nullptr);
    ID3D12DescriptorHeap* heaps[] = { g_srvAlloc.heap.Get() };
    g_commandList->SetDescriptorHeaps(1, heaps);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_commandList.Get());

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    g_commandList->ResourceBarrier(1, &barrier);

    const HRESULT closeHr = g_commandList->Close();
    if (SUCCEEDED(closeHr)) {
        ID3D12CommandList* lists[] = { g_commandList.Get() };
        if (g_oExecuteCommandLists) {
            g_oExecuteCommandLists(g_commandQueue.Get(), 1, lists);
        } else {
            g_commandQueue->ExecuteCommandLists(1, lists);
        }

        const UINT64 nextFence = ++g_fenceValue;
        const HRESULT sigHr = g_commandQueue->Signal(g_fence.Get(), nextFence);
        if (SUCCEEDED(sigHr)) {
            ctx.fenceValue = nextFence;
        } else if (IsDeviceRemovedHr(sigHr) || IsCurrentDeviceRemoved()) {
            ResetForDeviceLost(true);
        }
    } else if (IsDeviceRemovedHr(closeHr) || IsCurrentDeviceRemoved()) {
        ResetForDeviceLost(true);
    }
}

void STDMETHODCALLTYPE hkExecuteCommandLists(
    ID3D12CommandQueue* pQueue,
    UINT NumCommandLists,
    ID3D12CommandList* const* ppCommandLists) {

    // Once captured this is a pure pass-through. The hook is never disabled: MH_DisableHook would restore
    // the bytes MinHook saw at create time and wipe any detour another mod stacked on top since.
    if (g_queueCaptured.load(std::memory_order_acquire)) {
        return g_oExecuteCommandLists(pQueue, NumCommandLists, ppCommandLists);
    }
    if (!g_shuttingDown.load(std::memory_order_acquire)) {
        ID3D12Device* expectedDevice = g_deviceRaw.load(std::memory_order_acquire);
        if (expectedDevice && pQueue && pQueue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            ComPtr<ID3D12Device> queueDevice;
            if (SUCCEEDED(pQueue->GetDevice(IID_PPV_ARGS(&queueDevice))) && queueDevice.Get() == expectedDevice) {
                std::lock_guard<std::mutex> lock(g_queueMutex);
                if (!g_queueCaptured.load(std::memory_order_relaxed)) {
                    g_commandQueue = pQueue;
                    g_queueCaptured.store(true, std::memory_order_release);
                }
            }
        }
    }

    g_oExecuteCommandLists(pQueue, NumCommandLists, ppCommandLists);
}

// Shared by Present and Present1; runs before the original call.
void OnPresent(IDXGISwapChain* pSwapChain, UINT Flags) {
    if (g_shuttingDown.load(std::memory_order_acquire) || (Flags & DXGI_PRESENT_TEST) != 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_renderMutex);
    if (g_initialized && IsCurrentDeviceRemoved()) {
        ResetForDeviceLost(true);
    }

    if (!g_initialized) {
        ComPtr<IDXGISwapChain3> sc3;
        ComPtr<ID3D12Device> dev;
        if (SUCCEEDED(pSwapChain->QueryInterface(IID_PPV_ARGS(&sc3))) &&
            SUCCEEDED(sc3->GetDevice(IID_PPV_ARGS(&dev))) &&
            SUCCEEDED(dev->GetDeviceRemovedReason())) {
            g_deviceRaw.store(dev.Get(), std::memory_order_release);
            if (g_queueCaptured.load(std::memory_order_acquire) && g_commandQueue) {
                if (!InitializeRenderState(sc3.Get(), dev.Get())) {
                    ResetForDeviceLost(FAILED(dev->GetDeviceRemovedReason()));
                }
            }
        }
    }

    if (g_initialized && pSwapChain == g_swapChain.Get()) {
        PollIniHotReload();
        const bool focused = IsGameFocused();
        const bool textInputActive =
            g_inspectorOpen && ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
        PollHotkeys(focused, textInputActive);
        TickCamera(focused, textInputActive);
        FreeCam::SyncIpc(g_config, g_gameHwnd, g_inspectorOpen);
        const SessionControls curCtrls = FreeCam::GetControls();
        const bool guidesActive =
            curCtrls.frameGuidePreset > 0 || curCtrls.guideRuleOfThirds || curCtrls.guideCenterMark;
        if (g_config.hudMode != HudMode::Hidden || g_inspectorOpen || guidesActive) {
            RenderImGuiFrame();
        }
    }
}

// One guard for both entry points, in case a runtime routes one through the other.
thread_local bool t_inPresent = false;

void GuardedOnPresent(IDXGISwapChain* pSwapChain, UINT Flags) {
    if (!t_inPresent) {
        t_inPresent = true;
        OnPresent(pSwapChain, Flags);
        t_inPresent = false;
    }
}

void HandlePresentResult(IDXGISwapChain* pSwapChain, HRESULT hr) {
    if (!IsDeviceRemovedHr(hr) || g_shuttingDown.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard<std::mutex> lock(g_renderMutex);
    if (g_initialized && pSwapChain == g_swapChain.Get()) {
        ResetForDeviceLost(true);
    }
}

HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags) {
    GuardedOnPresent(pSwapChain, Flags);
    const HRESULT hr = g_oPresent(pSwapChain, SyncInterval, Flags);
    HandlePresentResult(pSwapChain, hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE hkPresent1(
    IDXGISwapChain1* pSwapChain,
    UINT SyncInterval,
    UINT Flags,
    const DXGI_PRESENT_PARAMETERS* pParams) {
    GuardedOnPresent(pSwapChain, Flags);
    const HRESULT hr = g_oPresent1(pSwapChain, SyncInterval, Flags, pParams);
    HandlePresentResult(pSwapChain, hr);
    return hr;
}

// Shared by ResizeBuffers and ResizeBuffers1; `resize` performs the original call.
template <typename ResizeCall>
HRESULT HandleResize(IDXGISwapChain* pSwapChain, ResizeCall&& resize) {
    if (g_shuttingDown.load(std::memory_order_acquire)) {
        return resize();
    }

    std::lock_guard<std::mutex> lock(g_renderMutex);

    const bool isTargetSwapChain = g_initialized && (pSwapChain == g_swapChain.Get());
    if (isTargetSwapChain && IsCurrentDeviceRemoved()) {
        ResetForDeviceLost(true);
        return resize();
    }

    const UINT oldBufferCount = static_cast<UINT>(g_frameContexts.size());
    if (isTargetSwapChain) {
        WaitForGpu();
        if (g_imguiDx12Init) {
            ImGui_ImplDX12_InvalidateDeviceObjects();
        }
        ReleaseSwapChainTargets();
    }

    const HRESULT hr = resize();

    if (isTargetSwapChain) {
        if (IsDeviceRemovedHr(hr) || IsCurrentDeviceRemoved()) {
            ResetForDeviceLost(true);
        } else if (SUCCEEDED(hr)) {
            DXGI_SWAP_CHAIN_DESC desc{};
            if (SUCCEEDED(g_swapChain->GetDesc(&desc)) && desc.BufferCount > 0) {
                const DXGI_FORMAT newFmt = desc.BufferDesc.Format;
                if (CreateSwapChainTargets(g_swapChain.Get(), desc.BufferCount, newFmt)) {
                    if (newFmt != g_rtvFormat || desc.BufferCount != oldBufferCount) {
                        g_rtvFormat = newFmt;
                        if (g_imguiDx12Init) {
                            ImGui_ImplDX12_Shutdown();
                            g_imguiDx12Init = false;
                        }
                        if (!InitImGuiDx12(desc.BufferCount, g_rtvFormat) && IsCurrentDeviceRemoved()) {
                            ResetForDeviceLost(true);
                        }
                    } else if (g_imguiDx12Init) {
                        ImGui_ImplDX12_CreateDeviceObjects();
                    }
                } else if (IsCurrentDeviceRemoved()) {
                    ResetForDeviceLost(true);
                }
            }
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE hkResizeBuffers(
    IDXGISwapChain* pSwapChain,
    UINT BufferCount,
    UINT Width,
    UINT Height,
    DXGI_FORMAT NewFormat,
    UINT SwapChainFlags) {
    return HandleResize(pSwapChain, [&] {
        return g_oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);
    });
}

HRESULT STDMETHODCALLTYPE hkResizeBuffers1(
    IDXGISwapChain3* pSwapChain,
    UINT BufferCount,
    UINT Width,
    UINT Height,
    DXGI_FORMAT NewFormat,
    UINT SwapChainFlags,
    const UINT* pCreationNodeMask,
    IUnknown* const* ppPresentQueue) {
    return HandleResize(pSwapChain, [&] {
        return g_oResizeBuffers1(
            pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags, pCreationNodeMask, ppPresentQueue);
    });
}

bool ResolveDummyVtableAddresses() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ViceCamDummyClass";

    const ATOM atom = RegisterClassExW(&wc);
    if (!atom) {
        return false;
    }

    HWND dummyHwnd = CreateWindowExW(
        0, wc.lpszClassName, L"ViceCamDummy", WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);

    bool ok = false;
    if (dummyHwnd) {
        {
            ComPtr<IDXGIFactory4> factory;
            ComPtr<ID3D12Device> device;
            ComPtr<ID3D12CommandQueue> cmdQueue;
            ComPtr<IDXGISwapChain1> swapChain1;
            ComPtr<IDXGISwapChain3> swapChain3;

            if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) &&
                SUCCEEDED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {

                D3D12_COMMAND_QUEUE_DESC cqDesc{};
                cqDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
                if (SUCCEEDED(device->CreateCommandQueue(&cqDesc, IID_PPV_ARGS(&cmdQueue)))) {
                    DXGI_SWAP_CHAIN_DESC1 scDesc{};
                    scDesc.BufferCount = 2;
                    scDesc.Width = 100;
                    scDesc.Height = 100;
                    scDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                    scDesc.SampleDesc.Count = 1;

                    if (SUCCEEDED(factory->CreateSwapChainForHwnd(
                            cmdQueue.Get(), dummyHwnd, &scDesc, nullptr, nullptr, &swapChain1)) &&
                        SUCCEEDED(swapChain1.As(&swapChain3))) {
                        void** scVtable = *reinterpret_cast<void***>(swapChain3.Get());
                        void** cqVtable = *reinterpret_cast<void***>(cmdQueue.Get());
                        g_presentTarget = scVtable[VC_VT_SWAPCHAIN_PRESENT];
                        g_resizeBuffersTarget = scVtable[VC_VT_SWAPCHAIN_RESIZEBUFFERS];
                        g_present1Target = scVtable[VC_VT_SWAPCHAIN1_PRESENT1];
                        g_resizeBuffers1Target = scVtable[VC_VT_SWAPCHAIN3_RESIZEBUFFERS1];
                        g_executeCmdListsTarget = cqVtable[VC_VT_QUEUE_EXECUTECOMMANDLISTS];
                        ok = g_presentTarget && g_resizeBuffersTarget && g_present1Target &&
                             g_resizeBuffers1Target && g_executeCmdListsTarget;
                    }
                }
            }
        }

        DestroyWindow(dummyHwnd);
    }

    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return ok;
}

struct MainWindowSearch {
    HWND hwnd = nullptr;
    int64_t area = 0;
};

BOOL CALLBACK FindMainGameWindow(HWND hwnd, LPARAM outSearch) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(hwnd)) {
        return TRUE;
    }
    // Skip click-through/tool overlay windows (e.g. 1World-SpeedHUD DirectComposition/layered HUD).
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if ((exStyle & (WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) != 0) {
        return TRUE;
    }
    RECT rc{};
    if (GetClientRect(hwnd, &rc) && rc.right >= 320 && rc.bottom >= 200) {
        const int64_t area = static_cast<int64_t>(rc.right) * static_cast<int64_t>(rc.bottom);
        auto* best = reinterpret_cast<MainWindowSearch*>(outSearch);
        if (area > best->area) {
            best->hwnd = hwnd;
            best->area = area;
        }
    }
    return TRUE;
}

DWORD WINAPI PipePumpThreadProc(LPVOID) {
    // Smart Rendering Handoff: ShutterSix_Pipe.addon64 owns the DX12/ReShade overlay & capture.
    // We skip hooking DXGI Present and run a lightweight ~120 Hz input/hotkey/IPC pump.
    HWND hwnd = nullptr;
    while (!hwnd && !g_shuttingDown.load(std::memory_order_acquire)) {
        MainWindowSearch search{};
        EnumWindows(&FindMainGameWindow, reinterpret_cast<LPARAM>(&search));
        hwnd = search.hwnd;
        if (!hwnd) {
            Sleep(100);
        }
    }
    if (g_shuttingDown.load(std::memory_order_acquire)) {
        return 0;
    }
    g_pumpHwnd = hwnd;
    g_gameHwnd = hwnd;

    const vicesuite::ScopedLock hookLock(vicesuite::kD3D12HookLock);
    (void)MH_Initialize();
    Input::SetHotkeys(g_config);
    Input::Install(hwnd);
    FreeCam::Initialize(g_dataDir, g_config);
    s6::mcp::SetEnabled(g_config.mcpEnabled);
    FreeCam::LogEvent("DxgiHook::PipePumpThreadProc started hwnd=0x%p", static_cast<void*>(hwnd));
    g_inputInstalled = true;

    while (!g_shuttingDown.load(std::memory_order_acquire)) {
        PollIniHotReload();
        // Adopt ReShade's exact swapchain HWND once ShutterSix_Pipe publishes it over IPC.
        if (const uint64_t pipeHwndRaw = FreeCam::GetPipeGameHwnd(); pipeHwndRaw != 0u) {
            HWND pipeHwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(pipeHwndRaw));
            if (IsWindow(pipeHwnd) && pipeHwnd != g_pumpHwnd) {
                g_pumpHwnd = pipeHwnd;
                g_gameHwnd = pipeHwnd;
                hwnd = pipeHwnd;
                FreeCam::LogEvent("Adopted ReShade swapchain hwnd=0x%p", static_cast<void*>(pipeHwnd));
            }
        }
        DWORD fgPid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
        const bool focused = (fgPid == GetCurrentProcessId());
        PollHotkeys(focused, false);
        TickCamera(focused, false);
        FreeCam::SyncIpc(g_config, hwnd, g_inspectorOpen);
        Inspector::ServiceRemote(g_config);
        if (FreeCam::ConsumePipeDrawerCloseRequest() && g_inspectorOpen) {
            SetInspectorOpen(false);
        }
        if (FreeCam::ConsumePipeTelemetryToggleRequest()) {
            ToggleTelemetryStrip();
        }
        Sleep(8);
    }
    return 0;
}

} // namespace

void Install(HMODULE hModule) {
    // Everything ShutterSix writes lives in %LOCALAPPDATA%\ShutterSix\; legacy copies beside .asi are only read once.
    const std::filesystem::path moduleDir = GetModuleDirectory(hModule);
    vicesuite::DataFile(moduleDir, L"ShutterSix", L"ViceCamWaypoints.ini");
    g_dataDir = vicesuite::DataFile(moduleDir, L"ShutterSix", L"ShutterSix.ini").parent_path();
    g_config = LoadOrCreateConfig(g_dataDir);
    GetIniWriteTime(g_lastIniWriteTime);
    g_lastIniCheckTick = GetTickCount64();

    // Smart Rendering Handoff: when ReShade companion add-on is loaded, skip DX12 Present hooks
    // to eliminate double-hook conflicts with DLSS/FSR Frame Generation.
    if (GetModuleHandleW(L"ShutterSix_Pipe.addon64") != nullptr) {
        g_pipePumpMode.store(true, std::memory_order_release);
        if (HANDLE thread = CreateThread(nullptr, 0, PipePumpThreadProc, nullptr, 0, nullptr)) {
            CloseHandle(thread);
        }
        return;
    }

    if (!ResolveDummyVtableAddresses()) {
        return;
    }

    // Create+enable must not interleave with another ShutterSix DLL patching the same prologues.
    const vicesuite::ScopedLock hookLock(vicesuite::kD3D12HookLock);
    if (MH_Initialize() != MH_OK) {
        return;
    }

    if (MH_CreateHook(g_presentTarget, reinterpret_cast<void*>(&hkPresent),
            reinterpret_cast<void**>(&g_oPresent)) != MH_OK ||
        MH_CreateHook(g_present1Target, reinterpret_cast<void*>(&hkPresent1),
            reinterpret_cast<void**>(&g_oPresent1)) != MH_OK ||
        MH_CreateHook(g_resizeBuffersTarget, reinterpret_cast<void*>(&hkResizeBuffers),
            reinterpret_cast<void**>(&g_oResizeBuffers)) != MH_OK ||
        MH_CreateHook(g_resizeBuffers1Target, reinterpret_cast<void*>(&hkResizeBuffers1),
            reinterpret_cast<void**>(&g_oResizeBuffers1)) != MH_OK ||
        MH_CreateHook(g_executeCmdListsTarget, reinterpret_cast<void*>(&hkExecuteCommandLists),
            reinterpret_cast<void**>(&g_oExecuteCommandLists)) != MH_OK) {
        MH_Uninitialize();
        return;
    }

    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        MH_Uninitialize();
        return;
    }

    g_hooksInstalled.store(true, std::memory_order_release);
}

void ToggleTelemetryStrip() {
    g_config.hudMode = (g_config.hudMode == HudMode::Minimal) ? HudMode::Hidden : HudMode::Minimal;
    SaveHudMode(g_dataDir, g_config.hudMode);
    GetIniWriteTime(g_lastIniWriteTime);
    const bool vis = (g_config.hudMode != HudMode::Hidden);
    FreeCam::LogEvent("Telemetry strip: visible=%d", vis ? 1 : 0);
    FreeCam::PushIpcToast("TELEMETRY", vis ? "ON" : "OFF", vis ? 1u : 0u);
}

void SetControlTuning(float padLookRate, float responseExpo, float mouseSens) {
    g_config.padLookRate = std::clamp(padLookRate, 10.0f, 500.0f);
    g_config.responseExpo = std::clamp(responseExpo, 0.0f, 1.0f);
    g_config.mouseSens = std::clamp(mouseSens, 0.005f, 1.0f);
    SaveControlTuning(g_dataDir, g_config.padLookRate, g_config.responseExpo, g_config.mouseSens);
    GetIniWriteTime(g_lastIniWriteTime);
}

void SetPadTuning(float stickSens, float triggerSens, float dpadSens, bool dji) {
    g_config.padStickSens = std::clamp(stickSens, kPadSensMin, kPadSensMax);
    g_config.padTriggerSens = std::clamp(triggerSens, kPadSensMin, kPadSensMax);
    g_config.padDpadSens = std::clamp(dpadSens, kPadSensMin, kPadSensMax);
    g_config.padDji = dji;
    SavePadTuning(g_dataDir, g_config);
    GetIniWriteTime(g_lastIniWriteTime);
}

void SetMcpEnabled(bool enabled) {
    g_config.mcpEnabled = enabled;
    SaveMcpEnabled(g_dataDir, enabled);
    GetIniWriteTime(g_lastIniWriteTime);
    s6::mcp::SetEnabled(enabled);
    FreeCam::PushIpcToast("MCP BRIDGE", enabled ? "LOCAL PIPE ON" : "OFF", enabled ? 2u : 0u);
}

void SetCutsceneAutoPause(bool enabled) {
    g_config.cutsceneAutoPause = enabled;
    SaveCutsceneAutoPause(g_dataDir, enabled);
    GetIniWriteTime(g_lastIniWriteTime);
    FreeCam::SetCutsceneAutoPause(enabled);
    FreeCam::PushIpcToast("CUTSCENE", enabled ? "AUTO-SLOW ON" : "AUTO-SLOW OFF", enabled ? 1u : 0u);
}

void SetDrawerOpen(bool open) {
    SetInspectorOpen(open);
}

bool ApplyHotsample(uint32_t width, uint32_t height) {
    HWND hwnd = g_gameHwnd ? g_gameHwnd : g_pumpHwnd;
    return s6::hotsample::Apply(hwnd, width, height);
}

bool ApplyHotsamplePreset(int presetIndex) {
    HWND hwnd = g_gameHwnd ? g_gameHwnd : g_pumpHwnd;
    return s6::hotsample::ApplyPreset(hwnd, static_cast<s6::hotsample::PresetId>(presetIndex));
}

bool RestoreNativeResolution() {
    HWND hwnd = g_gameHwnd ? g_gameHwnd : g_pumpHwnd;
    return s6::hotsample::RestoreNative(hwnd);
}

void ShutdownForProcessExit() {
    // Called from DLL_PROCESS_DETACH under the loader lock. The module is pinned, so this
    // only happens at process exit: never wait on GPU fences or release D3D12/ImGui
    // objects here (the OS reclaims them); just stop every hook from doing work and put
    // the game's original code bytes back (VirtualProtect + memcpy: loader-lock safe).
    g_shuttingDown.store(true, std::memory_order_release);
    s6::mcp::ShutdownForProcessExit();
    Input::Shutdown();
    if (g_hooksInstalled.exchange(false, std::memory_order_acq_rel)) {
        MH_DisableHook(MH_ALL_HOOKS);
    }
    FreeCam::RestoreForProcessExit();
}

} // namespace vc::DxgiHook
