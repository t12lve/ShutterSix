// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_dx12_ui.h"

#include "pipe_viewport.h"

#include "../ui/rangefinder_style.h"
#include "../vicesuite.h"

#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#if defined(_MSC_VER)
#  pragma warning(push, 0)
#endif
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <imgui_impl_win32.h>
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace s6::pipe::dx12_ui {

namespace {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kMaxBackBuffers = 8u;
constexpr uint32_t kSrvHeapCapacity = 64u;

struct SrvAllocatorState {
    ID3D12DescriptorHeap* heap = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE cpuStart{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpuStart{};
    uint32_t increment = 0u;
    std::array<bool, kSrvHeapCapacity> used{};
};

struct OverlayState {
    bool initialized = false;
    bool loggedFirstDraw = false;
    ImGuiContext* imguiCtx = nullptr;
    HWND hwnd = nullptr;
    WNDPROC origWndProc = nullptr;
    ID3D12Device* device = nullptr;       // borrowed from ReShade
    ID3D12CommandQueue* queue = nullptr;  // borrowed from ReShade
    DXGI_FORMAT rtvFormat = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t bufferCount = 0u;

    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    uint32_t rtvIncrement = 0u;
    ComPtr<ID3D12DescriptorHeap> srvHeap;
    SrvAllocatorState srvAlloc{};
    std::array<ID3D12Resource*, kMaxBackBuffers> backBuffers{};
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kMaxBackBuffers> rtvHandles{};

    std::array<ComPtr<ID3D12CommandAllocator>, kMaxBackBuffers> cmdAllocators;
    ComPtr<ID3D12GraphicsCommandList> cmdList;
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = nullptr;
    uint64_t nextFenceValue = 1u;
    std::array<uint64_t, kMaxBackBuffers> bufferFenceValues{};

    std::atomic<bool> drawerInteractive{ false };
    float appliedUiScale = 0.0f;
};

OverlayState g_ui;

void SrvAllocFn(ImGui_ImplDX12_InitInfo* info,
                D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
                D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
    auto* alloc = static_cast<SrvAllocatorState*>(info->UserData);
    for (uint32_t i = 0u; i < kSrvHeapCapacity; ++i) {
        if (!alloc->used[i]) {
            alloc->used[i] = true;
            outCpu->ptr = alloc->cpuStart.ptr + static_cast<SIZE_T>(i) * alloc->increment;
            outGpu->ptr = alloc->gpuStart.ptr + static_cast<UINT64>(i) * alloc->increment;
            return;
        }
    }
    outCpu->ptr = alloc->cpuStart.ptr;
    outGpu->ptr = alloc->gpuStart.ptr;
}

void SrvFreeFn(ImGui_ImplDX12_InitInfo* info,
               D3D12_CPU_DESCRIPTOR_HANDLE cpu,
               D3D12_GPU_DESCRIPTOR_HANDLE /*gpu*/) {
    auto* alloc = static_cast<SrvAllocatorState*>(info->UserData);
    if (!alloc || alloc->increment == 0u || cpu.ptr < alloc->cpuStart.ptr) {
        return;
    }
    const uint32_t idx = static_cast<uint32_t>((cpu.ptr - alloc->cpuStart.ptr) / alloc->increment);
    if (idx < kSrvHeapCapacity) {
        alloc->used[idx] = false;
    }
}

LPARAM ScaleMouseToBackBuffer(HWND hwnd, LPARAM lParam) noexcept {
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) {
        return lParam;
    }
    const int x = ClientToBackBuffer(static_cast<short>(LOWORD(lParam)), rc.right, g_ui.width);
    const int y = ClientToBackBuffer(static_cast<short>(HIWORD(lParam)), rc.bottom, g_ui.height);
    return MAKELPARAM(x, y);
}

bool IsMouseOrKeyMessage(UINT msg) noexcept {
    switch (msg) {
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_CHAR:
            return true;
        default:
            return false;
    }
}

LRESULT CALLBACK PipeWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_ui.drawerInteractive.load(std::memory_order_acquire) && g_ui.imguiCtx != nullptr) {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(g_ui.imguiCtx);
        const LPARAM uiLParam = (msg == WM_MOUSEMOVE) ? ScaleMouseToBackBuffer(hwnd, lParam) : lParam;
        const LRESULT handled = ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, uiLParam);
        const ImGuiIO& io = ImGui::GetIO();
        const bool wantCapture = (io.WantCaptureMouse || io.WantCaptureKeyboard) && IsMouseOrKeyMessage(msg);
        ImGui::SetCurrentContext(prev);
        if (handled || wantCapture) {
            return 1;
        }
    }
    if (g_ui.origWndProc) {
        return CallWindowProcW(g_ui.origWndProc, hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void WaitForGpuIdle() {
    if (!g_ui.queue || !g_ui.fence || !g_ui.fenceEvent) {
        return;
    }
    const uint64_t val = g_ui.nextFenceValue++;
    if (SUCCEEDED(g_ui.queue->Signal(g_ui.fence.Get(), val))) {
        if (g_ui.fence->GetCompletedValue() < val) {
            if (SUCCEEDED(g_ui.fence->SetEventOnCompletion(val, g_ui.fenceEvent))) {
                WaitForSingleObject(g_ui.fenceEvent, 2000u);
            }
        }
    }
}

void WaitForBuffer(uint32_t idx) {
    if (idx >= kMaxBackBuffers || !g_ui.fence || !g_ui.fenceEvent) {
        return;
    }
    const uint64_t val = g_ui.bufferFenceValues[idx];
    if (val != 0u && g_ui.fence->GetCompletedValue() < val) {
        if (SUCCEEDED(g_ui.fence->SetEventOnCompletion(val, g_ui.fenceEvent))) {
            WaitForSingleObject(g_ui.fenceEvent, 2000u);
        }
    }
}

void UninstallWndProc() {
    if (g_ui.hwnd && g_ui.origWndProc && IsWindow(g_ui.hwnd)) {
        SetWindowLongPtrW(g_ui.hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_ui.origWndProc));
    }
    g_ui.origWndProc = nullptr;
}

void ReleaseBackBufferViews() {
    g_ui.backBuffers.fill(nullptr);
    g_ui.rtvHandles.fill(D3D12_CPU_DESCRIPTOR_HANDLE{});
    g_ui.bufferFenceValues.fill(0u);
    g_ui.rtvHeap.Reset();
    g_ui.bufferCount = 0u;
    g_ui.width = 0u;
    g_ui.height = 0u;
}

bool EnsureBackBufferViews(reshade::api::effect_runtime* runtime,
                           ID3D12Device* device,
                           DXGI_FORMAT& outFormat,
                           uint32_t& outW,
                           uint32_t& outH) {
    const uint32_t count = (std::min)(runtime->get_back_buffer_count(), kMaxBackBuffers);
    if (count == 0u) {
        return false;
    }

    const auto bb0Res = runtime->get_back_buffer(0u);
    if (bb0Res.handle == 0u) {
        return false;
    }
    auto* bb0 = reinterpret_cast<ID3D12Resource*>(bb0Res.handle);
    const D3D12_RESOURCE_DESC d0 = bb0->GetDesc();
    outFormat = d0.Format;
    outW = static_cast<uint32_t>(d0.Width);
    outH = d0.Height;

    if (g_ui.rtvHeap &&
        g_ui.bufferCount == count &&
        g_ui.rtvFormat == d0.Format &&
        g_ui.width == outW &&
        g_ui.height == outH &&
        g_ui.backBuffers[0] == bb0) {
        return true;
    }

    WaitForGpuIdle();
    ReleaseBackBufferViews();

    D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
    rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvDesc.NumDescriptors = count;
    rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&g_ui.rtvHeap)))) {
        return false;
    }
    g_ui.rtvIncrement = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE handle = g_ui.rtvHeap->GetCPUDescriptorHandleForHeapStart();

    for (uint32_t i = 0u; i < count; ++i) {
        const auto bbRes = runtime->get_back_buffer(i);
        if (bbRes.handle == 0u) {
            ReleaseBackBufferViews();
            return false;
        }
        auto* bb = reinterpret_cast<ID3D12Resource*>(bbRes.handle);
        device->CreateRenderTargetView(bb, nullptr, handle);
        g_ui.backBuffers[i] = bb;
        g_ui.rtvHandles[i] = handle;
        handle.ptr += g_ui.rtvIncrement;

        if (!g_ui.cmdAllocators[i]) {
            if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      IID_PPV_ARGS(&g_ui.cmdAllocators[i])))) {
                ReleaseBackBufferViews();
                return false;
            }
        }
    }

    g_ui.bufferCount = count;
    g_ui.rtvFormat = d0.Format;
    g_ui.width = outW;
    g_ui.height = outH;
    return true;
}

bool EnsureInitialized(reshade::api::effect_runtime* runtime) {
    reshade::api::device* apiDev = runtime->get_device();
    reshade::api::command_queue* apiQueue = runtime->get_command_queue();
    HWND hwnd = static_cast<HWND>(runtime->get_hwnd());
    if (!apiDev || !apiQueue || !hwnd || !IsWindow(hwnd)) {
        return false;
    }
    if (apiDev->get_api() != reshade::api::device_api::d3d12) {
        return false;
    }

    auto* device = reinterpret_cast<ID3D12Device*>(apiDev->get_native());
    auto* queue = reinterpret_cast<ID3D12CommandQueue*>(apiQueue->get_native());
    if (!device || !queue) {
        return false;
    }

    if (g_ui.initialized && (g_ui.device != device || g_ui.queue != queue || g_ui.hwnd != hwnd)) {
        Shutdown();
    }

    DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
    uint32_t w = 0u;
    uint32_t h = 0u;
    if (!EnsureBackBufferViews(runtime, device, fmt, w, h)) {
        return false;
    }

    if (g_ui.initialized) {
        return true;
    }

    g_ui.device = device;
    g_ui.queue = queue;
    g_ui.hwnd = hwnd;

    D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
    srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    srvDesc.NumDescriptors = kSrvHeapCapacity;
    srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&g_ui.srvHeap)))) {
        Shutdown();
        return false;
    }
    g_ui.srvAlloc = {};
    g_ui.srvAlloc.heap = g_ui.srvHeap.Get();
    g_ui.srvAlloc.cpuStart = g_ui.srvHeap->GetCPUDescriptorHandleForHeapStart();
    g_ui.srvAlloc.gpuStart = g_ui.srvHeap->GetGPUDescriptorHandleForHeapStart();
    g_ui.srvAlloc.increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    if (FAILED(device->CreateCommandList(0u,
                                         D3D12_COMMAND_LIST_TYPE_DIRECT,
                                         g_ui.cmdAllocators[0].Get(),
                                         nullptr,
                                         IID_PPV_ARGS(&g_ui.cmdList)))) {
        Shutdown();
        return false;
    }
    (void)g_ui.cmdList->Close();

    if (FAILED(device->CreateFence(0u, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_ui.fence)))) {
        Shutdown();
        return false;
    }
    g_ui.fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_ui.fenceEvent) {
        Shutdown();
        return false;
    }
    g_ui.nextFenceValue = 1u;

    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    g_ui.imguiCtx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_ui.imguiCtx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    // Load a crisp vector TrueType font so dynamic DPI scaling at 1440p/4K stays razor-sharp.
    {
        std::error_code ec;
        ImFont* loaded = nullptr;
        constexpr const char* kCandidates[] = {
            "C:\\Windows\\Fonts\\segoeui.ttf",
            "C:\\Windows\\Fonts\\consola.ttf",
        };
        for (const char* path : kCandidates) {
            if (std::filesystem::exists(path, ec)) {
                loaded = io.Fonts->AddFontFromFileTTF(path, 14.5f);
                if (loaded) {
                    break;
                }
            }
        }
        if (!loaded) {
            loaded = io.Fonts->AddFontDefault();
        }
        io.FontDefault = loaded;
    }
    s6::ui::ApplyRangefinderStyle(ImGui::GetStyle());
    g_ui.appliedUiScale = 0.0f;

    ImGui_ImplWin32_Init(hwnd);

    ImGui_ImplDX12_InitInfo initInfo{};
    initInfo.Device = device;
    initInfo.CommandQueue = queue;
    initInfo.NumFramesInFlight = static_cast<int>(g_ui.bufferCount);
    initInfo.RTVFormat = fmt;
    initInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
    initInfo.UserData = &g_ui.srvAlloc;
    initInfo.SrvDescriptorHeap = g_ui.srvHeap.Get();
    initInfo.SrvDescriptorAllocFn = &SrvAllocFn;
    initInfo.SrvDescriptorFreeFn = &SrvFreeFn;
    ImGui_ImplDX12_Init(&initInfo);
    ImGui::SetCurrentContext(prevCtx);

    g_ui.origWndProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&PipeWndProc)));

    g_ui.initialized = true;
    g_ui.loggedFirstDraw = false;

    char msg[256]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: DX12 always-visible overlay initialized (%ux%u, buffers=%u, format=%d, hwnd=0x%llX)",
                  w, h, g_ui.bufferCount, static_cast<int>(fmt),
                  static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hwnd)));
    reshade::log::message(reshade::log::level::info, msg);
    return true;
}

// Mouse position and buttons are read directly, so only the wheel and the keyboard come from the queue.
LRESULT FeedQueuedMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
        case WM_CHAR:
        case WM_KEYDOWN:
        case WM_KEYUP:
            return ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);
        default:
            return 0;
    }
}

s6::drawer::DrainMessagesFn g_drainMessages = nullptr;

} // namespace

void SetMessageSource(s6::drawer::DrainMessagesFn drain) {
    g_drainMessages = drain;
}

void RenderFrame(reshade::api::effect_runtime* runtime,
                 bool drawerInteractive,
                 RenderCallback callback,
                 void* userData) {
    if (!runtime || !callback) {
        return;
    }
    if (!EnsureInitialized(runtime)) {
        return;
    }

    g_ui.drawerInteractive.store(drawerInteractive, std::memory_order_release);

    const uint32_t bbIdx = runtime->get_current_back_buffer_index();
    if (bbIdx >= g_ui.bufferCount) {
        return;
    }

    WaitForBuffer(bbIdx);

    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_ui.imguiCtx);
    ImGuiIO& io = ImGui::GetIO();
    io.MouseDrawCursor = drawerInteractive;

    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    // Lay out and clip in back-buffer pixels, not in the DPI-virtualized client rect set by the Win32 backend.
    io.DisplaySize = ImVec2(static_cast<float>(g_ui.width), static_cast<float>(g_ui.height));
    io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
    const float uiScale = UiScaleForHeight(g_ui.height);
    if (std::fabs(uiScale - g_ui.appliedUiScale) > 0.005f) {
        ImGuiStyle& style = ImGui::GetStyle();
        style = ImGuiStyle{};
        s6::ui::ApplyRangefinderStyle(style);
        style.ScaleAllSizes(uiScale);
        style.FontScaleDpi = uiScale;
        g_ui.appliedUiScale = uiScale;
    }
    POINT cursor{};
    RECT client{};
    if (drawerInteractive && GetCursorPos(&cursor) && ScreenToClient(g_ui.hwnd, &cursor) &&
        GetClientRect(g_ui.hwnd, &client)) {
        // The backend also queues an unscaled cursor position when the game window gets no WM_MOUSEMOVE.
        io.AddMousePosEvent(static_cast<float>(ClientToBackBuffer(cursor.x, client.right, g_ui.width)),
                            static_cast<float>(ClientToBackBuffer(cursor.y, client.bottom, g_ui.height)));
        // ShutterSix.asi swallows WM_*BUTTONDOWN before PipeWndProc sees it, so read the button itself.
        const int primary = GetSystemMetrics(SM_SWAPBUTTON) != 0 ? VK_RBUTTON : VK_LBUTTON;
        DWORD fgPid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left,
                               fgPid == GetCurrentProcessId() && vicesuite::RawKeyDown(primary));
        if (g_drainMessages) {
            g_drainMessages(&FeedQueuedMessage);
        }
    }
    ImGui::NewFrame();

    callback(g_ui.width, g_ui.height, userData);

    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    const bool hasDrawData = (drawData != nullptr && drawData->CmdListsCount > 0);

    if (hasDrawData) {
        ID3D12CommandAllocator* alloc = g_ui.cmdAllocators[bbIdx].Get();
        ID3D12Resource* bb = g_ui.backBuffers[bbIdx];
        if (alloc && bb && SUCCEEDED(alloc->Reset()) && SUCCEEDED(g_ui.cmdList->Reset(alloc, nullptr))) {
            D3D12_RESOURCE_BARRIER toRt{};
            toRt.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toRt.Transition.pResource = bb;
            toRt.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toRt.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
            toRt.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
            g_ui.cmdList->ResourceBarrier(1u, &toRt);

            g_ui.cmdList->OMSetRenderTargets(1u, &g_ui.rtvHandles[bbIdx], FALSE, nullptr);
            ID3D12DescriptorHeap* heaps[] = { g_ui.srvHeap.Get() };
            g_ui.cmdList->SetDescriptorHeaps(1u, heaps);

            ImGui_ImplDX12_RenderDrawData(drawData, g_ui.cmdList.Get());

            D3D12_RESOURCE_BARRIER toPresent{};
            toPresent.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toPresent.Transition.pResource = bb;
            toPresent.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            toPresent.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
            toPresent.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
            g_ui.cmdList->ResourceBarrier(1u, &toPresent);

            if (SUCCEEDED(g_ui.cmdList->Close())) {
                // Flush ReShade's immediate command list first so Optics post-FX (DoF, fisheye, LUTs)
                // finish executing on the GPU queue before our Rangefinder drawer & toasts draw on top.
                if (auto* rsQueue = runtime->get_command_queue()) {
                    rsQueue->flush_immediate_command_list();
                }
                ID3D12CommandList* lists[] = { g_ui.cmdList.Get() };
                g_ui.queue->ExecuteCommandLists(1u, lists);
                const uint64_t signalVal = g_ui.nextFenceValue++;
                if (SUCCEEDED(g_ui.queue->Signal(g_ui.fence.Get(), signalVal))) {
                    g_ui.bufferFenceValues[bbIdx] = signalVal;
                }
            }
        }

        if (!g_ui.loggedFirstDraw) {
            g_ui.loggedFirstDraw = true;
            reshade::log::message(reshade::log::level::info, "ShutterSix_Pipe: first reshade_present drawn");
        }
    }

    ImGui::SetCurrentContext(prevCtx);
}

void OnSwapchainReset() {
    if (!g_ui.initialized) {
        return;
    }
    WaitForGpuIdle();
    ReleaseBackBufferViews();
}

void Shutdown() {
    UninstallWndProc();
    WaitForGpuIdle();

    if (g_ui.imguiCtx) {
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(g_ui.imguiCtx);
        ImGui_ImplDX12_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(g_ui.imguiCtx);
        ImGui::SetCurrentContext(prevCtx != g_ui.imguiCtx ? prevCtx : nullptr);
        g_ui.imguiCtx = nullptr;
    }

    ReleaseBackBufferViews();
    for (auto& a : g_ui.cmdAllocators) {
        a.Reset();
    }
    g_ui.cmdList.Reset();
    g_ui.srvHeap.Reset();
    g_ui.fence.Reset();
    if (g_ui.fenceEvent) {
        CloseHandle(g_ui.fenceEvent);
        g_ui.fenceEvent = nullptr;
    }

    g_ui.device = nullptr;
    g_ui.queue = nullptr;
    g_ui.hwnd = nullptr;
    g_ui.initialized = false;
    g_ui.loggedFirstDraw = false;
    g_ui.drawerInteractive.store(false, std::memory_order_release);
}

} // namespace s6::pipe::dx12_ui
