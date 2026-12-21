// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_dlss_nr.h"

#include "../vicesuite.h"

#include <MinHook.h>

#include <Windows.h>
#include <TlHelp32.h>
#include <d3d12.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct ID3D11Resource;

namespace s6::pipe::dlss_nr {

namespace {

// Same declaration order as NVSDK_NGX_Parameter in the public NGX SDK: the compiler must lay out the same vtable.
struct NgxParameter {
    virtual void Set(const char* name, unsigned long long value) = 0;
    virtual void Set(const char* name, float value) = 0;
    virtual void Set(const char* name, double value) = 0;
    virtual void Set(const char* name, unsigned int value) = 0;
    virtual void Set(const char* name, int value) = 0;
    virtual void Set(const char* name, ID3D11Resource* value) = 0;
    virtual void Set(const char* name, ID3D12Resource* value) = 0;
    virtual void Set(const char* name, void* value) = 0;
    virtual unsigned Get(const char* name, unsigned long long* value) const = 0;
    virtual unsigned Get(const char* name, float* value) const = 0;
    virtual unsigned Get(const char* name, double* value) const = 0;
    virtual unsigned Get(const char* name, unsigned int* value) const = 0;
    virtual unsigned Get(const char* name, int* value) const = 0;
    virtual unsigned Get(const char* name, ID3D11Resource** value) const = 0;
    virtual unsigned Get(const char* name, ID3D12Resource** value) const = 0;
    virtual unsigned Get(const char* name, void** value) const = 0;
    virtual void Reset() = 0;
};

using EvaluateFn       = unsigned (*)(ID3D12GraphicsCommandList*, const void* handle, NgxParameter*, void* progress);
using CreateFeatureFn  = unsigned (*)(ID3D12GraphicsCommandList*, int featureId, NgxParameter*, void** outHandle);
using ReleaseFeatureFn = unsigned (*)(void* handle);
using AllocParamsFn    = unsigned (*)(NgxParameter** outParams);
using DestroyParamsFn  = unsigned (*)(NgxParameter* params);

constexpr const char* kKeyIntensity      = "DLSSNR.Intensity";
constexpr const char* kKeyStyle          = "DLSSNR.Style";
constexpr const char* kKeyLocalStructure = "DLSSNR.LocalStructureStrength";
constexpr const char* kKeyLocalTone      = "DLSSNR.LocalToneStrength";
constexpr const char* kKeySkinStructure  = "DLSSNR.SkinStructureStrength";
constexpr const char* kKeyUseAutoMask    = "DLSSNR.UseAutoMask";
constexpr const char* kKeyReset          = "DLSSNR.Reset";
constexpr const char* kKeyColor          = "DLSSNR.Color";
constexpr const char* kKeyOutput         = "DLSSNR.Output";
constexpr const char* kKeyDepth          = "DLSSNR.Depth";
constexpr const char* kKeyDepthInverted  = "DLSSNR.DepthInverted";
constexpr const char* kKeyMVec           = "DLSSNR.MVec";
constexpr const char* kKeyMVecScaleX     = "DLSSNR.MVecScaleX";
constexpr const char* kKeyMVecScaleY     = "DLSSNR.MVecScaleY";
constexpr const char* kKeyWidth          = "DLSSNR.Width";
constexpr const char* kKeyHeight         = "DLSSNR.Height";
constexpr const char* kKeyScalingRatio   = "DLSSNR.ScalingRatio";
constexpr const char* kKeyRenderPreset   = "DLSSNR.Hint.Render.Preset";
constexpr const char* kKeyEnabled        = "DLSSNR.Enabled";
constexpr const char* kKeyUiCorrection   = "DLSSNR.UICorrection";
constexpr const char* kKeyControlMask    = "DLSSNR.ControlMask";
constexpr const char* kKeyUi             = "DLSSNR.UI";
constexpr const char* kKeyUiAlpha        = "DLSSNR.UIAlpha";
constexpr const char* kKeyBackbuffer     = "DLSSNR.Backbuffer";

constexpr const char* kKeyColorSubX = "DLSSNR.ColorSubrectBaseX";
constexpr const char* kKeyColorSubY = "DLSSNR.ColorSubrectBaseY";
constexpr const char* kKeyColorSubW = "DLSSNR.ColorSubrectWidth";
constexpr const char* kKeyColorSubH = "DLSSNR.ColorSubrectHeight";
constexpr const char* kKeyOutSubX   = "DLSSNR.OutputSubrectBaseX";
constexpr const char* kKeyOutSubY   = "DLSSNR.OutputSubrectBaseY";
constexpr const char* kKeyOutSubW   = "DLSSNR.OutputSubrectWidth";
constexpr const char* kKeyOutSubH   = "DLSSNR.OutputSubrectHeight";
constexpr const char* kKeyDepthSubX = "DLSSNR.DepthSubrectBaseX";
constexpr const char* kKeyDepthSubY = "DLSSNR.DepthSubrectBaseY";
constexpr const char* kKeyDepthSubW = "DLSSNR.DepthSubrectWidth";
constexpr const char* kKeyDepthSubH = "DLSSNR.DepthSubrectHeight";
constexpr const char* kKeyMVecSubX  = "DLSSNR.MVecSubrectBaseX";
constexpr const char* kKeyMVecSubY  = "DLSSNR.MVecSubrectBaseY";
constexpr const char* kKeyMVecSubW  = "DLSSNR.MVecSubrectWidth";
constexpr const char* kKeyMVecSubH  = "DLSSNR.MVecSubrectHeight";

constexpr int kFeatureIdDlssNr = 18; // NVSDK_NGX_Feature_DLSS_NR (verified in VODKA / _nvngx.dll)
constexpr unsigned kNgxSuccess = 1u;
constexpr ULONGLONG kRescanMs = 1000;
constexpr ULONGLONG kLiveMs = 1000;

EvaluateFn g_origEval = nullptr;
CreateFeatureFn g_origCreate = nullptr;
ReleaseFeatureFn g_origRelease = nullptr;
AllocParamsFn g_allocParams = nullptr;
DestroyParamsFn g_destroyParams = nullptr;

struct RuntimeConfig {
    bool enabled = true;
    bool captureActive = false;
    s6::optics::NrFilterSettings filter{};
};

std::mutex g_cfgMutex;
RuntimeConfig g_cfg{};

std::atomic<uint64_t> g_evaluations{ 0 };
std::atomic<uint64_t> g_standaloneEvaluations{ 0 };
std::atomic<ULONGLONG> g_lastEvaluation{ 0 };
std::atomic<ULONGLONG> g_lastStandaloneEval{ 0 };
std::atomic<uint8_t> g_lastActivePasses{ 0 };
std::atomic<bool> g_writeAllowed{ true };
std::atomic<bool> g_multipassAllowed{ true };
std::atomic<bool> g_extraHandlesAllowed{ true };
std::atomic<bool> g_usingDedicatedHandles{ false };
std::atomic<bool> g_hookAttempted{ false };
std::atomic<bool> g_hookInstalled{ false };
std::atomic<bool> g_ngxContextSeen{ false };
std::atomic<bool> g_ngxDeviceCaptured{ false };
std::atomic<bool> g_standaloneFailed{ false };
std::atomic<bool> g_standaloneLoggedStart{ false };
std::atomic<bool> g_standaloneDllOnDisk{ false };

std::mutex g_ngxDevMutex;
ID3D12Device* g_ngxDevice = nullptr; // exact ID3D12Device* (wrapped or raw) used by _nvngx.dll

// Protected by g_resMutex (only touched inside CreateFeature / ReleaseFeature / EvaluateFeature on render thread).
struct NrCreateSnapshot {
    bool valid = false;
    int featureId = 0;
    const void* primaryHandle = nullptr;
    unsigned int creationNodeMask = 1u;
    unsigned int visibilityNodeMask = 1u;
    unsigned int width = 0u;
    unsigned int height = 0u;
    unsigned int outWidth = 0u;
    unsigned int outHeight = 0u;
    unsigned int nrWidth = 0u;
    unsigned int nrHeight = 0u;
    bool hasScalingRatio = false;
    float scalingRatio = 1.0f;
    bool hasPreset = false;
    int renderPreset = 0;
    bool hasStyle = false;
    int style = 0;
    bool hasAutoMask = false;
    int useAutoMask = 1;
};

std::mutex g_resMutex;
NrCreateSnapshot g_createSnap{};
std::array<void*, s6::optics::kMaxNrPasses - 1> g_extraHandles{};

ID3D12Device* g_pingDevice = nullptr;
UINT64 g_pingW = 0;
UINT g_pingH = 0;
DXGI_FORMAT g_pingFormat = DXGI_FORMAT_UNKNOWN;
std::array<ID3D12Resource*, s6::optics::kMaxNrPasses - 1> g_pingTex{};
std::vector<ID3D12Resource*> g_retiredTex;

// Isolated D3D12 + NGX state for Standalone DLSS 5 NR (runs directly from ReShade when VODKA NR is off).
struct StandaloneState {
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList* cmdList = nullptr;
    ID3D12Fence* fence = nullptr;
    HANDLE fenceEvent = nullptr;
    uint64_t fenceValue = 0u;

    UINT64 width = 0u;
    UINT height = 0u;
    DXGI_FORMAT colorFormat = DXGI_FORMAT_UNKNOWN;

    ID3D12Resource* colorIn = nullptr;
    ID3D12Resource* output = nullptr;
    std::array<ID3D12Resource*, s6::optics::kMaxNrPasses - 1> ping{};
    ID3D12Resource* depth = nullptr;
    ID3D12Resource* zeroMVec = nullptr;

    std::array<void*, s6::optics::kMaxNrPasses> handles{};
    bool extraHandlesAllowed = true;
    bool multipassAllowed = true;
    bool wasCaptureActive = false;
    bool loggedReady = false;
};

std::mutex g_stMutex;
StandaloneState g_st{};

// Safe SEH helpers: the NGX parameter block belongs to external modules.
bool GetFloat(const NgxParameter* p, const char* k, float& out) noexcept {
    __try {
        return p->Get(k, &out) == kNgxSuccess && std::isfinite(out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetInt(const NgxParameter* p, const char* k, int& out) noexcept {
    __try {
        return p->Get(k, &out) == kNgxSuccess;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetUint(const NgxParameter* p, const char* k, unsigned int& out) noexcept {
    __try {
        return p->Get(k, &out) == kNgxSuccess;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool GetResource(const NgxParameter* p, const char* k, ID3D12Resource*& out) noexcept {
    __try {
        out = nullptr;
        return p->Get(k, &out) == kNgxSuccess && out != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = nullptr;
        return false;
    }
}

bool SetFloat(NgxParameter* p, const char* k, float v) noexcept {
    __try {
        p->Set(k, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SetInt(NgxParameter* p, const char* k, int v) noexcept {
    __try {
        p->Set(k, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SetUint(NgxParameter* p, const char* k, unsigned int v) noexcept {
    __try {
        p->Set(k, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SetResource(NgxParameter* p, const char* k, ID3D12Resource* r) noexcept {
    __try {
        p->Set(k, r);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

ID3D12Device* SafeGetDeviceFromCmdList(ID3D12GraphicsCommandList* list) noexcept {
    ID3D12Device* dev = nullptr;
    __try {
        if (FAILED(list->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&dev)))) {
            dev = nullptr;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        dev = nullptr;
    }
    return dev;
}

void CaptureNgxDeviceFromCmdList(ID3D12GraphicsCommandList* list) noexcept {
    if (!list || g_ngxDeviceCaptured.load(std::memory_order_acquire)) {
        return;
    }
    ID3D12Device* dev = SafeGetDeviceFromCmdList(list);
    if (dev) {
        std::lock_guard<std::mutex> lock(g_ngxDevMutex);
        if (!g_ngxDevice) {
            g_ngxDevice = dev; // keep 1 ref until Shutdown()
            g_ngxDeviceCaptured.store(true, std::memory_order_release);
        } else {
            dev->Release();
        }
    }
}

ID3D12Device* BorrowNgxDeviceAddRef() noexcept {
    std::lock_guard<std::mutex> lock(g_ngxDevMutex);
    if (g_ngxDevice) {
        g_ngxDevice->AddRef();
        return g_ngxDevice;
    }
    return nullptr;
}

HRESULT SafeGetDeviceRemovedReason(ID3D12Device* dev) noexcept {
    if (!dev) {
        return E_POINTER;
    }
    __try {
        return dev->GetDeviceRemovedReason();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_FAIL;
    }
}

unsigned SafeStandaloneCreateFeature(ID3D12GraphicsCommandList* list,
                                     int featureId,
                                     NgxParameter* params,
                                     void** outHandle,
                                     unsigned long& outSehCode) noexcept {
    outSehCode = 0ul;
    __try {
        return g_origCreate(list, featureId, params, outHandle);
    } __except (outSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        if (outHandle) {
            *outHandle = nullptr;
        }
        return 0xBAD000FFu;
    }
}

unsigned SafeStandaloneEvaluateFeature(ID3D12GraphicsCommandList* list,
                                       const void* handle,
                                       NgxParameter* params,
                                       unsigned long& outSehCode) noexcept {
    outSehCode = 0ul;
    __try {
        return g_origEval(list, handle, params, nullptr);
    } __except (outSehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return 0xBAD000FFu;
    }
}

void TransitionBarrier(ID3D12GraphicsCommandList* list,
                       ID3D12Resource* res,
                       D3D12_RESOURCE_STATES before,
                       D3D12_RESOURCE_STATES after) noexcept {
    if (!list || !res || before == after) {
        return;
    }
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    b.Transition.pResource = res;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = before;
    b.Transition.StateAfter = after;
    list->ResourceBarrier(1u, &b);
}

void RetirePingPongTexturesLocked(bool immediateRelease) noexcept {
    for (auto*& tex : g_pingTex) {
        if (tex) {
            if (immediateRelease) {
                tex->Release();
            } else {
                g_retiredTex.push_back(tex);
            }
            tex = nullptr;
        }
    }
    if (immediateRelease) {
        for (auto* old : g_retiredTex) {
            if (old) {
                old->Release();
            }
        }
        g_retiredTex.clear();
        if (g_pingDevice) {
            g_pingDevice->Release();
            g_pingDevice = nullptr;
        }
    } else if (g_retiredTex.size() > 8u) {
        // Reclaim oldest resources safely well after GPU frame ring completion.
        while (g_retiredTex.size() > 6u) {
            if (g_retiredTex.front()) {
                g_retiredTex.front()->Release();
            }
            g_retiredTex.erase(g_retiredTex.begin());
        }
    }
    g_pingW = 0;
    g_pingH = 0;
    g_pingFormat = DXGI_FORMAT_UNKNOWN;
}

bool EnsurePingPongTexturesLocked(ID3D12Resource* origOutput, int neededCount) noexcept {
    if (!origOutput || neededCount <= 0 || neededCount > static_cast<int>(g_pingTex.size())) {
        return false;
    }
    ID3D12Device* dev = nullptr;
    if (FAILED(origOutput->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&dev))) || !dev) {
        return false;
    }
    const D3D12_RESOURCE_DESC outDesc = origOutput->GetDesc();
    if (outDesc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        outDesc.Width == 0 || outDesc.Height == 0 || outDesc.SampleDesc.Count != 1u) {
        dev->Release();
        return false;
    }

    const bool mismatch = (dev != g_pingDevice) ||
                          (outDesc.Width != g_pingW) ||
                          (outDesc.Height != g_pingH) ||
                          (outDesc.Format != g_pingFormat);
    if (mismatch) {
        RetirePingPongTexturesLocked(false);
        if (g_pingDevice) {
            g_pingDevice->Release();
        }
        g_pingDevice = dev; // transfer ref
        g_pingW = outDesc.Width;
        g_pingH = outDesc.Height;
        g_pingFormat = outDesc.Format;
    } else {
        dev->Release();
    }

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC texDesc{};
    texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texDesc.Alignment = 0;
    texDesc.Width = outDesc.Width;
    texDesc.Height = outDesc.Height;
    texDesc.DepthOrArraySize = 1;
    texDesc.MipLevels = 1;
    texDesc.Format = outDesc.Format;
    texDesc.SampleDesc.Count = 1;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    texDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    for (int i = 0; i < neededCount; ++i) {
        if (!g_pingTex[static_cast<std::size_t>(i)]) {
            ID3D12Resource* created = nullptr;
            const HRESULT hr = g_pingDevice->CreateCommittedResource(
                &heap,
                D3D12_HEAP_FLAG_NONE,
                &texDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                nullptr,
                __uuidof(ID3D12Resource),
                reinterpret_cast<void**>(&created));
            if (FAILED(hr) || !created) {
                char msg[160]{};
                std::snprintf(msg, sizeof(msg),
                              "ShutterSix_Pipe: DLSS 5 multi-pass ping-pong texture alloc failed (hr=0x%08lX); staying on 1 pass",
                              static_cast<unsigned long>(hr));
                reshade::log::message(reshade::log::level::warning, msg);
                return false;
            }
            g_pingTex[static_cast<std::size_t>(i)] = created;
        }
    }
    return true;
}

void ReleaseExtraHandlesLocked() noexcept {
    if (g_origRelease) {
        for (void*& h : g_extraHandles) {
            if (h) {
                (void)g_origRelease(h);
                h = nullptr;
            }
        }
    } else {
        g_extraHandles.fill(nullptr);
    }
    g_usingDedicatedHandles.store(false, std::memory_order_relaxed);
}

void* GetOrCreateExtraHandleLocked(ID3D12GraphicsCommandList* list,
                                   const void* primaryHandle,
                                   int extraIndex) noexcept {
    if (extraIndex < 0 || extraIndex >= static_cast<int>(g_extraHandles.size())) {
        return nullptr;
    }
    if (g_extraHandles[static_cast<std::size_t>(extraIndex)]) {
        return g_extraHandles[static_cast<std::size_t>(extraIndex)];
    }
    if (!g_extraHandlesAllowed.load(std::memory_order_relaxed) ||
        !g_createSnap.valid ||
        g_createSnap.primaryHandle != primaryHandle ||
        !g_origCreate || !g_allocParams || !g_destroyParams) {
        return nullptr;
    }

    NgxParameter* p = nullptr;
    if (g_allocParams(&p) != kNgxSuccess || !p) {
        g_extraHandlesAllowed.store(false, std::memory_order_relaxed);
        return nullptr;
    }

    (void)SetUint(p, "CreationNodeMask", g_createSnap.creationNodeMask);
    (void)SetUint(p, "VisibilityNodeMask", g_createSnap.visibilityNodeMask);
    if (g_createSnap.width > 0u) (void)SetUint(p, "Width", g_createSnap.width);
    if (g_createSnap.height > 0u) (void)SetUint(p, "Height", g_createSnap.height);
    if (g_createSnap.outWidth > 0u) (void)SetUint(p, "OutWidth", g_createSnap.outWidth);
    if (g_createSnap.outHeight > 0u) (void)SetUint(p, "OutHeight", g_createSnap.outHeight);
    if (g_createSnap.nrWidth > 0u) (void)SetUint(p, kKeyWidth, g_createSnap.nrWidth);
    if (g_createSnap.nrHeight > 0u) (void)SetUint(p, kKeyHeight, g_createSnap.nrHeight);
    if (g_createSnap.hasScalingRatio) (void)SetFloat(p, kKeyScalingRatio, g_createSnap.scalingRatio);
    if (g_createSnap.hasPreset) (void)SetInt(p, kKeyRenderPreset, g_createSnap.renderPreset);
    if (g_createSnap.hasStyle) (void)SetInt(p, kKeyStyle, g_createSnap.style);
    if (g_createSnap.hasAutoMask) (void)SetInt(p, kKeyUseAutoMask, g_createSnap.useAutoMask);
    (void)SetInt(p, kKeyEnabled, 1);

    void* created = nullptr;
    const unsigned res = g_origCreate(list, g_createSnap.featureId, p, &created);
    (void)g_destroyParams(p);

    if (res == kNgxSuccess && created) {
        g_extraHandles[static_cast<std::size_t>(extraIndex)] = created;
        g_usingDedicatedHandles.store(true, std::memory_order_relaxed);
        char msg[128]{};
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: DLSS 5 dedicated pass-%d NGX handle created", extraIndex + 2);
        reshade::log::message(reshade::log::level::info, msg);
        return created;
    }

    g_extraHandlesAllowed.store(false, std::memory_order_relaxed);
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: dedicated pass-%d handle returned 0x%08X; using stateless reset refinement",
                  extraIndex + 2, res);
    reshade::log::message(reshade::log::level::info, msg);
    return nullptr;
}

struct SavedNrParams {
    bool hasIntensity = false;
    float intensity = 1.0f;
    bool hasStyle = false;
    int style = 0;
    bool hasLocalStructure = false;
    float localStructure = 1.0f;
    bool hasLocalTone = false;
    float localTone = 1.0f;
    bool hasSkinStructure = false;
    float skinStructure = -1.0f;
    bool hasAutoMask = false;
    int autoMask = 1;
    bool hasReset = false;
    int reset = 0;
    ID3D12Resource* color = nullptr;
    ID3D12Resource* output = nullptr;
    bool hasColorSub = false;
    unsigned int colorSub[4]{};
    bool hasOutSub = false;
    unsigned int outSub[4]{};
};

void SaveParams(const NgxParameter* params, SavedNrParams& s) noexcept {
    s.hasIntensity      = GetFloat(params, kKeyIntensity, s.intensity);
    s.hasStyle          = GetInt(params, kKeyStyle, s.style);
    s.hasLocalStructure = GetFloat(params, kKeyLocalStructure, s.localStructure);
    s.hasLocalTone      = GetFloat(params, kKeyLocalTone, s.localTone);
    s.hasSkinStructure  = GetFloat(params, kKeySkinStructure, s.skinStructure);
    s.hasAutoMask       = GetInt(params, kKeyUseAutoMask, s.autoMask);
    s.hasReset          = GetInt(params, kKeyReset, s.reset);
    (void)GetResource(params, kKeyColor, s.color);
    (void)GetResource(params, kKeyOutput, s.output);
    s.hasColorSub = GetUint(params, kKeyColorSubX, s.colorSub[0]) &&
                    GetUint(params, kKeyColorSubY, s.colorSub[1]) &&
                    GetUint(params, kKeyColorSubW, s.colorSub[2]) &&
                    GetUint(params, kKeyColorSubH, s.colorSub[3]);
    s.hasOutSub   = GetUint(params, kKeyOutSubX, s.outSub[0]) &&
                    GetUint(params, kKeyOutSubY, s.outSub[1]) &&
                    GetUint(params, kKeyOutSubW, s.outSub[2]) &&
                    GetUint(params, kKeyOutSubH, s.outSub[3]);
}

void RestoreParams(NgxParameter* params, const SavedNrParams& s) noexcept {
    if (s.hasIntensity)      (void)SetFloat(params, kKeyIntensity, s.intensity);
    if (s.hasStyle)          (void)SetInt(params, kKeyStyle, s.style);
    if (s.hasLocalStructure) (void)SetFloat(params, kKeyLocalStructure, s.localStructure);
    if (s.hasLocalTone)      (void)SetFloat(params, kKeyLocalTone, s.localTone);
    if (s.hasSkinStructure)  (void)SetFloat(params, kKeySkinStructure, s.skinStructure);
    if (s.hasAutoMask)       (void)SetInt(params, kKeyUseAutoMask, s.autoMask);
    if (s.hasReset)          (void)SetInt(params, kKeyReset, s.reset);
    if (s.color)             (void)SetResource(params, kKeyColor, s.color);
    if (s.output)            (void)SetResource(params, kKeyOutput, s.output);
    if (s.hasColorSub) {
        (void)SetUint(params, kKeyColorSubX, s.colorSub[0]);
        (void)SetUint(params, kKeyColorSubY, s.colorSub[1]);
        (void)SetUint(params, kKeyColorSubW, s.colorSub[2]);
        (void)SetUint(params, kKeyColorSubH, s.colorSub[3]);
    }
}

void ApplyPassTuning(NgxParameter* params,
                     const SavedNrParams& saved,
                     const s6::optics::NrPassTuning& pass,
                     bool overrideTuning) noexcept {
    if (overrideTuning) {
        (void)SetFloat(params, kKeyIntensity, pass.intensity);
        (void)SetInt(params, kKeyStyle, pass.style);
        (void)SetFloat(params, kKeyLocalStructure, pass.localStructure);
        (void)SetFloat(params, kKeyLocalTone, pass.localTone);
        (void)SetFloat(params, kKeySkinStructure, pass.skinStructure);
        (void)SetInt(params, kKeyUseAutoMask, pass.useAutoMask ? 1 : 0);
    } else if (std::fabs(pass.intensity - 1.0f) > 1e-4f) {
        (void)SetFloat(params, kKeyIntensity, saved.intensity * pass.intensity);
    }
}

unsigned HookedCreateFeature(ID3D12GraphicsCommandList* list,
                             int featureId,
                             NgxParameter* params,
                             void** outHandle) {
    CaptureNgxDeviceFromCmdList(list);
    const unsigned res = g_origCreate(list, featureId, params, outHandle);
    if (res == kNgxSuccess) {
        g_ngxContextSeen.store(true, std::memory_order_relaxed);
    }
    if (res == kNgxSuccess && params && outHandle && *outHandle) {
        unsigned int nrW = 0u;
        unsigned int nrH = 0u;
        const bool isNr = GetUint(params, kKeyWidth, nrW) &&
                          GetUint(params, kKeyHeight, nrH) &&
                          s6::optics::IsRealNrCreateDimensions(nrW, nrH);
        if (isNr) {
            std::lock_guard<std::mutex> lock(g_resMutex);
            ReleaseExtraHandlesLocked();
            g_createSnap = {};
            g_createSnap.valid = true;
            g_createSnap.featureId = featureId;
            g_createSnap.primaryHandle = *outHandle;
            (void)GetUint(params, "CreationNodeMask", g_createSnap.creationNodeMask);
            (void)GetUint(params, "VisibilityNodeMask", g_createSnap.visibilityNodeMask);
            (void)GetUint(params, "Width", g_createSnap.width);
            (void)GetUint(params, "Height", g_createSnap.height);
            (void)GetUint(params, "OutWidth", g_createSnap.outWidth);
            (void)GetUint(params, "OutHeight", g_createSnap.outHeight);
            g_createSnap.nrWidth = nrW;
            g_createSnap.nrHeight = nrH;
            g_createSnap.hasScalingRatio = GetFloat(params, kKeyScalingRatio, g_createSnap.scalingRatio);
            g_createSnap.hasPreset       = GetInt(params, kKeyRenderPreset, g_createSnap.renderPreset);
            g_createSnap.hasStyle        = GetInt(params, kKeyStyle, g_createSnap.style);
            g_createSnap.hasAutoMask     = GetInt(params, kKeyUseAutoMask, g_createSnap.useAutoMask);
            g_extraHandlesAllowed.store(true, std::memory_order_relaxed);
            g_multipassAllowed.store(true, std::memory_order_relaxed);
            char msg[160]{};
            std::snprintf(msg, sizeof(msg),
                          "ShutterSix_Pipe: observed DLSS 5 NR CreateFeature (id=%d, %ux%u)",
                          featureId, g_createSnap.nrWidth, g_createSnap.nrHeight);
            reshade::log::message(reshade::log::level::info, msg);
        }
    }
    return res;
}

unsigned HookedReleaseFeature(void* handle) {
    if (handle) {
        std::lock_guard<std::mutex> lock(g_resMutex);
        if (g_createSnap.valid && g_createSnap.primaryHandle == handle) {
            ReleaseExtraHandlesLocked();
            g_createSnap.valid = false;
            g_createSnap.primaryHandle = nullptr;
        }
    }
    return g_origRelease(handle);
}

unsigned HookedEvaluate(ID3D12GraphicsCommandList* list, const void* handle, NgxParameter* params, void* progress) {
    // We hook _nvngx.dll!NVSDK_NGX_D3D12_EvaluateFeature (above nvngx_dlssnr.dll) so that
    // nvngx_dlssnr.dll sees its legitimate _nvngx.dll caller return address and never rejects
    // the call with 0xBAD00002. Non-NR NGX features (DLSS SR/RR, Reflex 2 LateWarp) do not carry
    // "DLSSNR.Intensity" and pass through untouched.
    g_ngxContextSeen.store(true, std::memory_order_relaxed);
    CaptureNgxDeviceFromCmdList(list);
    float ownIntensity = 1.0f;
    const bool isNrCall = (params != nullptr) &&
                          GetFloat(params, kKeyIntensity, ownIntensity) &&
                          ownIntensity >= 0.0f && ownIntensity <= 100.0f;
    if (!isNrCall) {
        return g_origEval(list, handle, params, progress);
    }

    g_lastEvaluation.store(GetTickCount64(), std::memory_order_relaxed);
    const uint64_t evalIdx = g_evaluations.fetch_add(1, std::memory_order_relaxed);
    if (evalIdx == 0u) {
        char msg[128]{};
        std::snprintf(msg, sizeof(msg), "ShutterSix_Pipe: DLSS 5 NR runs via _nvngx.dll, strength=%.2f",
                      static_cast<double>(ownIntensity));
        reshade::log::message(reshade::log::level::info, msg);
    }

    RuntimeConfig cfg{};
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        cfg = g_cfg;
    }

    if (!g_writeAllowed.load(std::memory_order_relaxed)) {
        g_lastActivePasses.store(1u, std::memory_order_relaxed);
        return g_origEval(list, handle, params, progress);
    }

    // Disabled (NR mode Off or idle CaptureOnly): force intensity 0 on a single pass.
    if (!cfg.enabled) {
        g_lastActivePasses.store(0u, std::memory_order_relaxed);
        const bool wrote = SetFloat(params, kKeyIntensity, 0.0f);
        const unsigned res = g_origEval(list, handle, params, progress);
        if (wrote) {
            (void)SetFloat(params, kKeyIntensity, ownIntensity);
            if (res != kNgxSuccess) {
                g_writeAllowed.store(false, std::memory_order_relaxed);
            }
        }
        return res;
    }

    const bool mpAllowed = g_multipassAllowed.load(std::memory_order_relaxed);
    const s6::optics::NrPassPlan plan = s6::optics::BuildNrPassPlan(cfg.filter, cfg.captureActive, mpAllowed);

    // Pure untouched VODKA passthrough (Standard preset, 1 pass, intensity 1.0).
    if (!plan.overrideTuning && plan.count == 1 && std::fabs(plan.passes[0].intensity - 1.0f) <= 1e-4f) {
        g_lastActivePasses.store(1u, std::memory_order_relaxed);
        return g_origEval(list, handle, params, progress);
    }

    SavedNrParams saved{};
    SaveParams(params, saved);
    saved.intensity = ownIntensity;
    saved.hasIntensity = true;

    // Single pass with custom tuning / preset / intensity scaling.
    if (plan.count == 1 || !list || !saved.color || !saved.output || saved.color == saved.output) {
        g_lastActivePasses.store(1u, std::memory_order_relaxed);
        ApplyPassTuning(params, saved, plan.passes[0], plan.overrideTuning);
        const unsigned res = g_origEval(list, handle, params, progress);
        RestoreParams(params, saved);
        if (res != kNgxSuccess) {
            g_writeAllowed.store(false, std::memory_order_relaxed);
            char msg[176]{};
            std::snprintf(msg, sizeof(msg),
                          "ShutterSix_Pipe: NGX returned 0x%08X with custom DLSS 5 tuning; restoring VODKA defaults",
                          res);
            reshade::log::message(reshade::log::level::warning, msg);
        }
        return res;
    }

    // Multi-pass execution (2 or 3 passes) using ping-pong D3D12 textures.
    // origColor stays in NON_PIXEL_SHADER_RESOURCE and origOutput stays in UNORDERED_ACCESS throughout.
    ID3D12Resource* ping0 = nullptr;
    ID3D12Resource* ping1 = nullptr;
    void* pass2Handle = nullptr;
    void* pass3Handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_resMutex);
        const int neededTex = plan.count - 1;
        if (!EnsurePingPongTexturesLocked(saved.output, neededTex)) {
            g_multipassAllowed.store(false, std::memory_order_relaxed);
            g_lastActivePasses.store(1u, std::memory_order_relaxed);
            ApplyPassTuning(params, saved, plan.passes[0], plan.overrideTuning);
            const unsigned res = g_origEval(list, handle, params, progress);
            RestoreParams(params, saved);
            return res;
        }
        ping0 = g_pingTex[0];
        ping1 = (neededTex >= 2) ? g_pingTex[1] : nullptr;
        pass2Handle = GetOrCreateExtraHandleLocked(list, handle, 0);
        if (plan.count >= 3) {
            pass3Handle = GetOrCreateExtraHandleLocked(list, handle, 1);
        }
    }

    // --- Pass 1: origColor (SRV) -> ping0 (UAV) ---
    ApplyPassTuning(params, saved, plan.passes[0], plan.overrideTuning);
    (void)SetResource(params, kKeyColor, saved.color);
    (void)SetResource(params, kKeyOutput, ping0);
    unsigned res1 = g_origEval(list, handle, params, progress);
    if (res1 != kNgxSuccess) {
        // Fallback immediately to clean single-pass into origOutput so frame is never lost.
        g_multipassAllowed.store(false, std::memory_order_relaxed);
        g_lastActivePasses.store(1u, std::memory_order_relaxed);
        RestoreParams(params, saved);
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: DLSS 5 multi-pass P1 returned 0x%08X; falling back to 1 pass", res1);
        reshade::log::message(reshade::log::level::warning, msg);
        return g_origEval(list, handle, params, progress);
    }

    // Align ColorSubrect to OutputSubrect for passes reading from ping textures.
    if (saved.hasOutSub && saved.outSub[2] > 0u && saved.outSub[3] > 0u) {
        (void)SetUint(params, kKeyColorSubX, saved.outSub[0]);
        (void)SetUint(params, kKeyColorSubY, saved.outSub[1]);
        (void)SetUint(params, kKeyColorSubW, saved.outSub[2]);
        (void)SetUint(params, kKeyColorSubH, saved.outSub[3]);
    }

    TransitionBarrier(list, ping0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    auto rescueToOrigOutput = [&](ID3D12Resource* goodSrvTex, const char* stageName, unsigned errCode) {
        g_multipassAllowed.store(false, std::memory_order_relaxed);
        char msg[160]{};
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: DLSS 5 multi-pass %s returned 0x%08X; preserving previous pass & dropping to 1 pass",
                      stageName, errCode);
        reshade::log::message(reshade::log::level::warning, msg);
        TransitionBarrier(list, goodSrvTex, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        TransitionBarrier(list, saved.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(saved.output, goodSrvTex);
        TransitionBarrier(list, saved.output, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        TransitionBarrier(list, goodSrvTex, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    };

    if (plan.count == 2) {
        // --- Pass 2: ping0 (SRV) -> origOutput (UAV) ---
        ApplyPassTuning(params, saved, plan.passes[1], plan.overrideTuning);
        (void)SetResource(params, kKeyColor, ping0);
        (void)SetResource(params, kKeyOutput, saved.output);
        if (!pass2Handle) {
            (void)SetInt(params, kKeyReset, 1);
        }
        const unsigned res2 = g_origEval(list, pass2Handle ? pass2Handle : handle, params, progress);
        if (res2 != kNgxSuccess) {
            rescueToOrigOutput(ping0, "P2", res2);
            RestoreParams(params, saved);
            g_lastActivePasses.store(1u, std::memory_order_relaxed);
            return kNgxSuccess;
        }
        TransitionBarrier(list, ping0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        RestoreParams(params, saved);
        g_lastActivePasses.store(2u, std::memory_order_relaxed);
        return kNgxSuccess;
    }

    // --- Pass 2 (of 3): ping0 (SRV) -> ping1 (UAV) ---
    ApplyPassTuning(params, saved, plan.passes[1], plan.overrideTuning);
    (void)SetResource(params, kKeyColor, ping0);
    (void)SetResource(params, kKeyOutput, ping1);
    if (!pass2Handle) {
        (void)SetInt(params, kKeyReset, 1);
    }
    const unsigned res2 = g_origEval(list, pass2Handle ? pass2Handle : handle, params, progress);
    if (res2 != kNgxSuccess) {
        rescueToOrigOutput(ping0, "P2/3", res2);
        RestoreParams(params, saved);
        g_lastActivePasses.store(1u, std::memory_order_relaxed);
        return kNgxSuccess;
    }

    TransitionBarrier(list, ping0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    TransitionBarrier(list, ping1, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);

    // --- Pass 3 (of 3): ping1 (SRV) -> origOutput (UAV) ---
    ApplyPassTuning(params, saved, plan.passes[2], plan.overrideTuning);
    (void)SetResource(params, kKeyColor, ping1);
    (void)SetResource(params, kKeyOutput, saved.output);
    if (!pass3Handle) {
        (void)SetInt(params, kKeyReset, 1);
    } else if (saved.hasReset) {
        (void)SetInt(params, kKeyReset, saved.reset);
    }
    const unsigned res3 = g_origEval(list, pass3Handle ? pass3Handle : handle, params, progress);
    if (res3 != kNgxSuccess) {
        rescueToOrigOutput(ping1, "P3/3", res3);
        RestoreParams(params, saved);
        g_lastActivePasses.store(2u, std::memory_order_relaxed);
        return kNgxSuccess;
    }

    TransitionBarrier(list, ping1, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    RestoreParams(params, saved);
    g_lastActivePasses.store(3u, std::memory_order_relaxed);
    return kNgxSuccess;
}

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string WideToUtf8Lower(const wchar_t* ws) {
    std::string out;
    for (const wchar_t* p = ws; p && *p; ++p) {
        out.push_back((*p < 128) ? static_cast<char>(std::tolower(static_cast<unsigned char>(*p))) : '?');
    }
    return out;
}

HMODULE FindModuleMatching(std::string_view needle, std::string& outName) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    HMODULE found = nullptr;
    if (Module32FirstW(snap, &me)) {
        do {
            const std::string name = WideToUtf8Lower(me.szModule);
            if (name.find(needle) != std::string::npos) {
                outName = name;
                found = me.hModule;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

void InstallCoreHooks(HMODULE coreModule) {
    if (g_hookAttempted.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    void* targetEval = reinterpret_cast<void*>(GetProcAddress(coreModule, "NVSDK_NGX_D3D12_EvaluateFeature"));
    if (!targetEval) {
        reshade::log::message(reshade::log::level::warning,
                              "ShutterSix_Pipe: _nvngx.dll has no NVSDK_NGX_D3D12_EvaluateFeature export");
        return;
    }
    // Keep _nvngx.dll pinned so hooks never point into unloaded memory.
    HMODULE pinned = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(targetEval), &pinned);

    g_allocParams = reinterpret_cast<AllocParamsFn>(GetProcAddress(coreModule, "NVSDK_NGX_D3D12_AllocateParameters"));
    g_destroyParams = reinterpret_cast<DestroyParamsFn>(GetProcAddress(coreModule, "NVSDK_NGX_D3D12_DestroyParameters"));
    void* targetCreate = reinterpret_cast<void*>(GetProcAddress(coreModule, "NVSDK_NGX_D3D12_CreateFeature"));
    void* targetRelease = reinterpret_cast<void*>(GetProcAddress(coreModule, "NVSDK_NGX_D3D12_ReleaseFeature"));

    const vicesuite::ScopedLock hookLock(vicesuite::kD3D12HookLock);
    (void)MH_Initialize();

    MH_STATUS stEval = MH_CreateHook(targetEval, reinterpret_cast<void*>(&HookedEvaluate),
                                     reinterpret_cast<void**>(&g_origEval));
    if (stEval == MH_OK) {
        stEval = MH_EnableHook(targetEval);
    }

    if (stEval == MH_OK && targetCreate && targetRelease) {
        if (MH_CreateHook(targetCreate, reinterpret_cast<void*>(&HookedCreateFeature),
                          reinterpret_cast<void**>(&g_origCreate)) == MH_OK) {
            (void)MH_EnableHook(targetCreate);
        }
        if (MH_CreateHook(targetRelease, reinterpret_cast<void*>(&HookedReleaseFeature),
                          reinterpret_cast<void**>(&g_origRelease)) == MH_OK) {
            (void)MH_EnableHook(targetRelease);
        }
    }

    g_hookInstalled.store(stEval == MH_OK, std::memory_order_release);
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: DLSS 5 NR core hooks (_nvngx.dll): eval=%s lifecycle=%s",
                  MH_StatusToString(stEval),
                  (g_origCreate && g_origRelease) ? "ok" : "skipped");
    reshade::log::message(stEval == MH_OK ? reshade::log::level::info : reshade::log::level::error, msg);
}

struct TechScanCtx {
    reshade::api::effect_technique tech{};
    std::string techName;
};

void ScanTechniqueCallback(reshade::api::effect_runtime* runtime, reshade::api::effect_technique tech, void* userData) {
    auto* ctx = static_cast<TechScanCtx*>(userData);
    if (ctx->tech.handle != 0u) {
        return;
    }
    char nameBuf[256]{};
    runtime->get_technique_name(tech, nameBuf);
    const std::string lower = ToLowerAscii(nameBuf);
    if (lower.find("dlss5") != std::string::npos || lower.find("gitc") != std::string::npos ||
        lower.find("renodx_nr") != std::string::npos || lower.find("neuralrender") != std::string::npos) {
        ctx->tech = tech;
        ctx->techName = nameBuf;
    }
}

DXGI_FORMAT StripSrgbForUav(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            return DXGI_FORMAT_R10G10B10A2_UNORM;
        default:
            return DXGI_FORMAT_UNKNOWN;
    }
}

void WaitStandaloneIdleLocked() noexcept {
    if (!g_st.fence || !g_st.fenceEvent || g_st.fenceValue == 0u) {
        return;
    }
    if (g_st.fence->GetCompletedValue() < g_st.fenceValue) {
        if (SUCCEEDED(g_st.fence->SetEventOnCompletion(g_st.fenceValue, g_st.fenceEvent))) {
            WaitForSingleObject(g_st.fenceEvent, 3000u);
        }
    }
}

void ReleaseStandaloneLocked() noexcept {
    WaitStandaloneIdleLocked();
    if (g_origRelease) {
        for (void*& h : g_st.handles) {
            if (h) {
                (void)g_origRelease(h);
                h = nullptr;
            }
        }
    } else {
        g_st.handles.fill(nullptr);
    }
    auto rel = [](auto*& ptr) {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    };
    rel(g_st.colorIn);
    rel(g_st.output);
    for (auto*& p : g_st.ping) {
        rel(p);
    }
    rel(g_st.depth);
    rel(g_st.zeroMVec);
    rel(g_st.cmdList);
    rel(g_st.alloc);
    rel(g_st.fence);
    if (g_st.fenceEvent) {
        CloseHandle(g_st.fenceEvent);
        g_st.fenceEvent = nullptr;
    }
    rel(g_st.queue);
    rel(g_st.device);
    g_st.fenceValue = 0u;
    g_st.width = 0u;
    g_st.height = 0u;
    g_st.colorFormat = DXGI_FORMAT_UNKNOWN;
    g_st.extraHandlesAllowed = true;
    g_st.multipassAllowed = true;
    g_st.wasCaptureActive = false;
    g_st.loggedReady = false;
}

bool CreateTex2D(ID3D12Device* dev,
                 UINT64 w,
                 UINT h,
                 DXGI_FORMAT fmt,
                 D3D12_RESOURCE_FLAGS flags,
                 D3D12_RESOURCE_STATES initialState,
                 ID3D12Resource** out) noexcept {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = w;
    desc.Height = h;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = fmt;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = flags;
    return SUCCEEDED(dev->CreateCommittedResource(
               &heap, D3D12_HEAP_FLAG_NONE, &desc, initialState, nullptr,
               __uuidof(ID3D12Resource), reinterpret_cast<void**>(out))) &&
           (*out != nullptr);
}

bool UploadConstantTextureLocked(ID3D12Resource* dst,
                                 DXGI_FORMAT fmt,
                                 UINT64 w,
                                 UINT h,
                                 const void* pixelBytes,
                                 std::size_t pixelSize,
                                 D3D12_RESOURCE_STATES afterState) noexcept {
    D3D12_RESOURCE_DESC dstDesc{};
    dstDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    dstDesc.Width = w;
    dstDesc.Height = h;
    dstDesc.DepthOrArraySize = 1;
    dstDesc.MipLevels = 1;
    dstDesc.Format = fmt;
    dstDesc.SampleDesc.Count = 1;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT numRows = 0u;
    UINT64 rowBytes = 0u;
    UINT64 totalBytes = 0u;
    g_st.device->GetCopyableFootprints(&dstDesc, 0u, 1u, 0u, &footprint, &numRows, &rowBytes, &totalBytes);
    if (totalBytes == 0u || numRows == 0u) {
        return false;
    }

    D3D12_HEAP_PROPERTIES upHeap{};
    upHeap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC upDesc{};
    upDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    upDesc.Width = totalBytes;
    upDesc.Height = 1u;
    upDesc.DepthOrArraySize = 1u;
    upDesc.MipLevels = 1u;
    upDesc.Format = DXGI_FORMAT_UNKNOWN;
    upDesc.SampleDesc.Count = 1u;
    upDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ID3D12Resource* upload = nullptr;
    if (FAILED(g_st.device->CreateCommittedResource(
            &upHeap, D3D12_HEAP_FLAG_NONE, &upDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
            __uuidof(ID3D12Resource), reinterpret_cast<void**>(&upload))) ||
        !upload) {
        return false;
    }

    void* mapped = nullptr;
    D3D12_RANGE emptyRange{ 0u, 0u };
    if (FAILED(upload->Map(0u, &emptyRange, &mapped)) || !mapped) {
        upload->Release();
        return false;
    }

    auto* dstBytes = static_cast<uint8_t*>(mapped) + footprint.Offset;
    const auto* srcPix = static_cast<const uint8_t*>(pixelBytes);
    bool allZero = true;
    for (std::size_t k = 0; k < pixelSize; ++k) {
        if (srcPix[k] != 0u) {
            allZero = false;
            break;
        }
    }
    if (allZero) {
        std::memset(dstBytes, 0, static_cast<std::size_t>(footprint.Footprint.RowPitch) * numRows);
    } else {
        for (UINT y = 0u; y < numRows; ++y) {
            uint8_t* row = dstBytes + static_cast<std::size_t>(y) * footprint.Footprint.RowPitch;
            for (UINT64 x = 0u; x < w; ++x) {
                std::memcpy(row + static_cast<std::size_t>(x) * pixelSize, srcPix, pixelSize);
            }
        }
    }
    upload->Unmap(0u, nullptr);

    WaitStandaloneIdleLocked();
    if (FAILED(g_st.alloc->Reset()) || FAILED(g_st.cmdList->Reset(g_st.alloc, nullptr))) {
        upload->Release();
        return false;
    }

    D3D12_TEXTURE_COPY_LOCATION dstLoc{};
    dstLoc.pResource = dst;
    dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLoc.SubresourceIndex = 0u;
    D3D12_TEXTURE_COPY_LOCATION srcLoc{};
    srcLoc.pResource = upload;
    srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLoc.PlacedFootprint = footprint;

    g_st.cmdList->CopyTextureRegion(&dstLoc, 0u, 0u, 0u, &srcLoc, nullptr);
    TransitionBarrier(g_st.cmdList, dst, D3D12_RESOURCE_STATE_COPY_DEST, afterState);
    bool ok = false;
    if (SUCCEEDED(g_st.cmdList->Close())) {
        ID3D12CommandList* lists[] = { g_st.cmdList };
        g_st.queue->ExecuteCommandLists(1u, lists);
        const uint64_t nextVal = ++g_st.fenceValue;
        if (SUCCEEDED(g_st.queue->Signal(g_st.fence, nextVal))) {
            WaitStandaloneIdleLocked();
            ok = true;
        }
    }
    upload->Release();
    return ok;
}

bool CreateStandaloneHandleLocked(int slotIndex) noexcept {
    if (slotIndex < 0 || slotIndex >= s6::optics::kMaxNrPasses) {
        return false;
    }
    if (g_st.handles[static_cast<std::size_t>(slotIndex)]) {
        return true;
    }
    if (!g_origCreate || !g_allocParams || !g_destroyParams || !g_st.cmdList || !g_st.alloc || !g_st.queue) {
        return false;
    }

    WaitStandaloneIdleLocked();
    if (FAILED(g_st.alloc->Reset()) || FAILED(g_st.cmdList->Reset(g_st.alloc, nullptr))) {
        return false;
    }

    NgxParameter* p = nullptr;
    if (g_allocParams(&p) != kNgxSuccess || !p) {
        return false;
    }
    const auto w = static_cast<unsigned int>(g_st.width);
    const auto h = static_cast<unsigned int>(g_st.height);
    (void)SetUint(p, "CreationNodeMask", 1u);
    (void)SetUint(p, "VisibilityNodeMask", 1u);
    (void)SetUint(p, "Width", w);
    (void)SetUint(p, "Height", h);
    (void)SetUint(p, "OutWidth", w);
    (void)SetUint(p, "OutHeight", h);
    (void)SetUint(p, kKeyWidth, w);
    (void)SetUint(p, kKeyHeight, h);
    (void)SetFloat(p, kKeyScalingRatio, 1.0f);
    (void)SetInt(p, kKeyRenderPreset, 0);
    (void)SetFloat(p, kKeyIntensity, 1.0f);
    (void)SetInt(p, kKeyStyle, 0);
    (void)SetFloat(p, kKeyLocalStructure, 1.0f);
    (void)SetFloat(p, kKeyLocalTone, 1.0f);
    (void)SetFloat(p, kKeySkinStructure, -1.0f);
    (void)SetInt(p, kKeyUseAutoMask, 1);
    (void)SetInt(p, kKeyUiCorrection, 0);
    (void)SetResource(p, kKeyControlMask, nullptr);
    (void)SetResource(p, kKeyUi, nullptr);
    (void)SetResource(p, kKeyUiAlpha, nullptr);
    (void)SetResource(p, kKeyBackbuffer, nullptr);
    (void)SetInt(p, kKeyEnabled, 1);

    void* created = nullptr;
    unsigned long sehCode = 0ul;
    const unsigned res = SafeStandaloneCreateFeature(g_st.cmdList, kFeatureIdDlssNr, p, &created, sehCode);
    (void)g_destroyParams(p);

    if (res != kNgxSuccess || !created) {
        (void)g_st.cmdList->Close();
        char msg[224]{};
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: Standalone DLSS 5 NR CreateFeature(id=%d, pass=%d, %ux%u) failed (0x%08X, seh=0x%08lX)",
                      kFeatureIdDlssNr, slotIndex + 1, w, h, res, sehCode);
        reshade::log::message(slotIndex == 0 ? reshade::log::level::warning : reshade::log::level::info, msg);
        return false;
    }

    if (SUCCEEDED(g_st.cmdList->Close())) {
        ID3D12CommandList* lists[] = { g_st.cmdList };
        g_st.queue->ExecuteCommandLists(1u, lists);
        const uint64_t nextVal = ++g_st.fenceValue;
        if (SUCCEEDED(g_st.queue->Signal(g_st.fence, nextVal))) {
            WaitStandaloneIdleLocked();
        }
    }

    g_st.handles[static_cast<std::size_t>(slotIndex)] = created;
    char msg[160]{};
    std::snprintf(msg, sizeof(msg),
                  "ShutterSix_Pipe: Standalone DLSS 5 NR handle created (pass=%d, %ux%u)",
                  slotIndex + 1, w, h);
    reshade::log::message(reshade::log::level::info, msg);
    return true;
}

bool EnsureStandaloneReadyLocked(ID3D12Device* ngxDev,
                                 UINT64 w,
                                 UINT h,
                                 DXGI_FORMAT uavFmt,
                                 int neededPasses) noexcept {
    if (!ngxDev || w == 0u || h == 0u || uavFmt == DXGI_FORMAT_UNKNOWN) {
        return false;
    }

    const bool mismatch = (g_st.device != ngxDev) || (g_st.queue == nullptr) ||
                          (g_st.width != w) || (g_st.height != h) || (g_st.colorFormat != uavFmt);
    if (mismatch) {
        ReleaseStandaloneLocked();
        ngxDev->AddRef();
        g_st.device = ngxDev;
        g_st.width = w;
        g_st.height = h;
        g_st.colorFormat = uavFmt;

        // Create our command queue, allocator, and command list on the exact ID3D12Device* that
        // _nvngx.dll was initialized with (including any ReShade/Streamline wrapper proxy), so
        // nvngx_dlssnr.dll's SetDescriptorHeaps and ExecuteCommandLists unwrap matching proxies.
        D3D12_COMMAND_QUEUE_DESC qDesc{};
        qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        qDesc.NodeMask = 0u;
        if (FAILED(ngxDev->CreateCommandQueue(&qDesc, __uuidof(ID3D12CommandQueue),
                                              reinterpret_cast<void**>(&g_st.queue))) ||
            !g_st.queue ||
            FAILED(ngxDev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                                                  reinterpret_cast<void**>(&g_st.alloc))) ||
            FAILED(ngxDev->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, g_st.alloc, nullptr,
                                             __uuidof(ID3D12GraphicsCommandList),
                                             reinterpret_cast<void**>(&g_st.cmdList))) ||
            FAILED(g_st.cmdList->Close()) ||
            FAILED(ngxDev->CreateFence(0u, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence),
                                       reinterpret_cast<void**>(&g_st.fence)))) {
            ReleaseStandaloneLocked();
            return false;
        }
        g_st.fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!g_st.fenceEvent) {
            ReleaseStandaloneLocked();
            return false;
        }

        // Staging textures shared across ReShade's swapchain queue and our NGX queue rest in
        // D3D12_RESOURCE_STATE_COMMON between frames so cross-queue handoff is strictly D3D12-legal.
        // Give colorIn (and depth/mvec when supported) ALLOW_UNORDERED_ACCESS to match VODKA's NR setup.
        const bool depthOk =
            CreateTex2D(ngxDev, w, h, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_COPY_DEST, &g_st.depth) ||
            CreateTex2D(ngxDev, w, h, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE,
                        D3D12_RESOURCE_STATE_COPY_DEST, &g_st.depth);
        const bool mvecOk =
            CreateTex2D(ngxDev, w, h, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                        D3D12_RESOURCE_STATE_COPY_DEST, &g_st.zeroMVec) ||
            CreateTex2D(ngxDev, w, h, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_NONE,
                        D3D12_RESOURCE_STATE_COPY_DEST, &g_st.zeroMVec);
        if (!CreateTex2D(ngxDev, w, h, uavFmt, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                         D3D12_RESOURCE_STATE_COMMON, &g_st.colorIn) ||
            !CreateTex2D(ngxDev, w, h, uavFmt, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                         D3D12_RESOURCE_STATE_COMMON, &g_st.output) ||
            !depthOk || !mvecOk) {
            ReleaseStandaloneLocked();
            return false;
        }

        const float defaultDepth = 0.5f;
        const uint32_t zeroMv = 0u;
        if (!UploadConstantTextureLocked(g_st.depth, DXGI_FORMAT_R32_FLOAT, w, h,
                                         &defaultDepth, sizeof(defaultDepth), D3D12_RESOURCE_STATE_COMMON) ||
            !UploadConstantTextureLocked(g_st.zeroMVec, DXGI_FORMAT_R16G16_FLOAT, w, h,
                                         &zeroMv, sizeof(zeroMv), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)) {
            ReleaseStandaloneLocked();
            return false;
        }

        if (!CreateStandaloneHandleLocked(0)) {
            g_standaloneFailed.store(true, std::memory_order_relaxed);
            ReleaseStandaloneLocked();
            return false;
        }
    }

    const int neededPings = std::clamp(neededPasses - 1, 0, s6::optics::kMaxNrPasses - 1);
    for (int i = 0; i < neededPings; ++i) {
        if (!g_st.ping[static_cast<std::size_t>(i)]) {
            if (!CreateTex2D(ngxDev, w, h, uavFmt, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                             D3D12_RESOURCE_STATE_UNORDERED_ACCESS, &g_st.ping[static_cast<std::size_t>(i)])) {
                g_st.multipassAllowed = false;
                break;
            }
        }
        if (g_st.extraHandlesAllowed && !g_st.handles[static_cast<std::size_t>(i + 1)]) {
            if (!CreateStandaloneHandleLocked(i + 1)) {
                g_st.extraHandlesAllowed = false;
            }
        }
    }
    return g_st.handles[0] != nullptr;
}

void SetStandaloneSubrects(NgxParameter* p, uint32_t w, uint32_t h) noexcept {
    (void)SetUint(p, kKeyColorSubX, 0u);
    (void)SetUint(p, kKeyColorSubY, 0u);
    (void)SetUint(p, kKeyColorSubW, w);
    (void)SetUint(p, kKeyColorSubH, h);
    (void)SetUint(p, kKeyOutSubX, 0u);
    (void)SetUint(p, kKeyOutSubY, 0u);
    (void)SetUint(p, kKeyOutSubW, w);
    (void)SetUint(p, kKeyOutSubH, h);
    (void)SetUint(p, kKeyDepthSubX, 0u);
    (void)SetUint(p, kKeyDepthSubY, 0u);
    (void)SetUint(p, kKeyDepthSubW, w);
    (void)SetUint(p, kKeyDepthSubH, h);
    (void)SetUint(p, kKeyMVecSubX, 0u);
    (void)SetUint(p, kKeyMVecSubY, 0u);
    (void)SetUint(p, kKeyMVecSubW, w);
    (void)SetUint(p, kKeyMVecSubH, h);
}

void ApplyStandalonePassTuning(NgxParameter* p, const s6::optics::NrPassTuning& pass) noexcept {
    (void)SetInt(p, kKeyEnabled, 1);
    (void)SetFloat(p, kKeyIntensity, pass.intensity);
    (void)SetInt(p, kKeyStyle, pass.style);
    (void)SetFloat(p, kKeyLocalStructure, pass.localStructure);
    (void)SetFloat(p, kKeyLocalTone, pass.localTone);
    (void)SetFloat(p, kKeySkinStructure, pass.skinStructure);
    (void)SetInt(p, kKeyUseAutoMask, pass.useAutoMask ? 1 : 0);
}

bool HasDlssNrDllOnDisk(const std::filesystem::path& gameDir) noexcept {
    if (gameDir.empty()) {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::exists(gameDir / L"dlss" / L"nvngx_dlssnr.dll", ec) && !ec) {
        return true;
    }
    ec.clear();
    if (std::filesystem::exists(gameDir / L"nvngx_dlssnr.dll", ec) && !ec) {
        return true;
    }
    ec.clear();
    return std::filesystem::exists(gameDir / L"dlss-nr-compat" / L"nvngx_dlssnr.dll", ec) && !ec;
}

} // namespace

void Refresh(reshade::api::effect_runtime* runtime,
             NrStatus& status,
             bool effectsReloaded,
             const std::filesystem::path& gameDir,
             bool allowStandalone) {
    static ULONGLONG nextScan = 0;
    const ULONGLONG now = GetTickCount64();
    if ((!status.moduleDetected || !g_hookAttempted.load(std::memory_order_relaxed) || !g_standaloneDllOnDisk.load(std::memory_order_relaxed)) &&
        now >= nextScan) {
        nextScan = now + kRescanMs;
        if (!status.moduleDetected) {
            std::string name;
            if (FindModuleMatching("nvngx_dlssnr", name) != nullptr) {
                status.moduleDetected = true;
                status.backendName = name;
            }
        }
        if (!g_standaloneDllOnDisk.load(std::memory_order_relaxed) && HasDlssNrDllOnDisk(gameDir)) {
            g_standaloneDllOnDisk.store(true, std::memory_order_relaxed);
            if (status.backendName.empty()) {
                status.backendName = "nvngx_dlssnr.dll (standalone)";
            }
        }
        if (!g_hookAttempted.load(std::memory_order_relaxed)) {
            std::string coreName;
            if (const HMODULE coreMod = FindModuleMatching("_nvngx.dll", coreName)) {
                InstallCoreHooks(coreMod);
            }
        }
    }
    if (effectsReloaded && runtime) {
        TechScanCtx scan{};
        runtime->enumerate_techniques(nullptr, &ScanTechniqueCallback, &scan);
        status.nrTechnique = scan.tech;
        status.techniqueDetected = scan.tech.handle != 0u;
        if (status.techniqueDetected) {
            status.enabledNow = runtime->get_technique_state(scan.tech);
            status.backendName = scan.techName;
        }
    }

    const ULONGLONG lastVodka = g_lastEvaluation.load(std::memory_order_relaxed);
    status.evaluating = lastVodka != 0 && (lastVodka >= now || now - lastVodka < kLiveMs);

    const ULONGLONG lastSt = g_lastStandaloneEval.load(std::memory_order_relaxed);
    status.standaloneActive = !status.evaluating && lastSt != 0 && (lastSt >= now || now - lastSt < kLiveMs);

    const bool coreApiReady = g_hookInstalled.load(std::memory_order_relaxed) &&
                              g_origCreate != nullptr && g_origEval != nullptr &&
                              g_origRelease != nullptr && g_allocParams != nullptr &&
                              g_destroyParams != nullptr;
    status.standaloneReady = coreApiReady &&
                             g_ngxDeviceCaptured.load(std::memory_order_relaxed) &&
                             !g_standaloneFailed.load(std::memory_order_relaxed) &&
                             (status.moduleDetected || g_standaloneDllOnDisk.load(std::memory_order_relaxed));

    const bool vodkaOrTech = status.techniqueDetected || (status.evaluating && g_writeAllowed.load(std::memory_order_relaxed));
    status.detected = s6::optics::IsNrControlAvailable(vodkaOrTech, status.standaloneReady, allowStandalone);
    status.activePasses = (status.evaluating || status.standaloneActive)
                              ? g_lastActivePasses.load(std::memory_order_relaxed)
                              : 0u;

    uint8_t hs = 0u;
    if (g_writeAllowed.load(std::memory_order_relaxed)) hs |= HookStateBits::kTuningWritable;
    if (g_multipassAllowed.load(std::memory_order_relaxed)) hs |= HookStateBits::kMultipassAllowed;
    if (g_usingDedicatedHandles.load(std::memory_order_relaxed)) hs |= HookStateBits::kDedicatedHandles;
    if (status.standaloneReady) hs |= HookStateBits::kStandaloneReady;
    if (status.standaloneActive) hs |= HookStateBits::kStandaloneActive;
    status.hookState = hs;
}

void ApplySettings(reshade::api::effect_runtime* runtime,
                   NrStatus& status,
                   int32_t nrMode,
                   bool forceEnabledForCapture,
                   bool isCaptureActive,
                   const s6::optics::NrFilterSettings& filter) {
    const auto mode = static_cast<s6::ipc::NrMode>(nrMode);
    const bool enable = mode == s6::ipc::NrMode::Live ||
                        (mode == s6::ipc::NrMode::CaptureOnly && forceEnabledForCapture);
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_cfg.enabled = enable;
        g_cfg.captureActive = isCaptureActive;
        g_cfg.filter = s6::optics::SanitizeNrFilterSettings(filter);
    }

    if (runtime && status.nrTechnique.handle != 0u && status.enabledNow != enable) {
        runtime->set_technique_state(status.nrTechnique, enable);
    }
    status.enabledNow = enable;
}

void ExecuteStandalone(reshade::api::effect_runtime* runtime,
                       reshade::api::resource_view rtv,
                       NrStatus& status,
                       const OpticsUniforms& uniforms,
                       int32_t nrMode,
                       bool forceEnabledForCapture,
                       bool isCaptureActive,
                       const s6::optics::NrFilterSettings& rawFilter) {
    // If VODKA itself runs DLSS 5 NR, immediately yield to VODKA's native pipeline (with true motion vectors)
    // and reclaim any standalone GPU buffers so zero VRAM is wasted.
    if (status.evaluating) {
        std::lock_guard<std::mutex> lock(g_stMutex);
        if (g_st.device) {
            ReleaseStandaloneLocked();
            reshade::log::message(reshade::log::level::info,
                                  "ShutterSix_Pipe: VODKA DLSS 5 NR became active; released standalone fallback resources");
        }
        status.standaloneActive = false;
        return;
    }

    const auto filter = s6::optics::SanitizeNrFilterSettings(rawFilter);
    if (!s6::optics::ShouldRunStandaloneNr(status.evaluating, status.techniqueDetected, status.standaloneReady,
                                           filter.allowStandalone, nrMode, forceEnabledForCapture)) {
        status.standaloneActive = false;
        return;
    }
    if (!runtime) {
        return;
    }

    reshade::api::device* rsDev = runtime->get_device();
    reshade::api::command_queue* rsQueue = runtime->get_command_queue();
    if (!rsDev || !rsQueue || rsDev->get_api() != reshade::api::device_api::d3d12) {
        return;
    }

    reshade::api::resource bbRes{ 0u };
    if (rtv.handle != 0u) {
        bbRes = rsDev->get_resource_from_view(rtv);
    }
    if (bbRes.handle == 0u) {
        bbRes = runtime->get_current_back_buffer();
    }
    if (bbRes.handle == 0u) {
        return;
    }

    ID3D12Device* ngxDev = BorrowNgxDeviceAddRef();
    auto* nativeBb = reinterpret_cast<ID3D12Resource*>(bbRes.handle);
    if (!ngxDev || !nativeBb) {
        if (ngxDev) {
            ngxDev->Release();
        }
        return;
    }

    const D3D12_RESOURCE_DESC bbDesc = nativeBb->GetDesc();
    const DXGI_FORMAT uavFmt = StripSrgbForUav(bbDesc.Format);
    if (bbDesc.Width == 0u || bbDesc.Height == 0u || uavFmt == DXGI_FORMAT_UNKNOWN) {
        ngxDev->Release();
        return;
    }

    std::lock_guard<std::mutex> lock(g_stMutex);
    const s6::optics::NrPassPlan plan = s6::optics::BuildNrPassPlan(filter, isCaptureActive, g_st.multipassAllowed);
    const bool readyOk = EnsureStandaloneReadyLocked(ngxDev, bbDesc.Width, bbDesc.Height, uavFmt, plan.count);
    ngxDev->Release();
    if (!readyOk) {
        status.standaloneActive = false;
        return;
    }

    const int effCount = g_st.multipassAllowed ? plan.count : 1;

    // Optional live ReShade linearized depth texture (S6_DepthTex, R32_FLOAT 0..1) from the previous frame.
    reshade::api::resource depthSrcRes{ 0u };
    if (uniforms.depthTex.handle != 0u) {
        reshade::api::resource_view dSrv{}, dSrvSrgb{};
        runtime->get_texture_binding(uniforms.depthTex, &dSrv, &dSrvSrgb);
        if (dSrv.handle != 0u) {
            const reshade::api::resource dRes = rsDev->get_resource_from_view(dSrv);
            const reshade::api::resource_desc dDesc = rsDev->get_resource_desc(dRes);
            if (dRes.handle != 0u &&
                dDesc.texture.width == static_cast<uint32_t>(bbDesc.Width) &&
                dDesc.texture.height == bbDesc.Height &&
                dDesc.texture.format == reshade::api::format::r32_float) {
                depthSrcRes = dRes;
            }
        }
    }

    const reshade::api::resource colorInRes{ reinterpret_cast<uint64_t>(g_st.colorIn) };
    const reshade::api::resource outputRes{ reinterpret_cast<uint64_t>(g_st.output) };
    const reshade::api::resource depthRes{ reinterpret_cast<uint64_t>(g_st.depth) };

    // Phase 1 (ReShade present queue): copy swapchain backbuffer -> stColorIn and S6_DepthTex -> stDepth.
    // Never touch swapchain backbuffers or ReShade effect targets from our secondary NGX queue (triggers
    // DXGI_ERROR_ACCESS_DENIED 0x887A002B under Streamline DLSS-G proxied swapchains).
    reshade::api::command_list* rsCmd = rsQueue->get_immediate_command_list();
    if (!rsCmd) {
        return;
    }
    rsCmd->barrier(bbRes, reshade::api::resource_usage::render_target, reshade::api::resource_usage::copy_source);
    rsCmd->barrier(colorInRes, reshade::api::resource_usage::general, reshade::api::resource_usage::copy_dest);
    rsCmd->copy_texture_region(bbRes, 0u, nullptr, colorInRes, 0u, nullptr);
    rsCmd->barrier(colorInRes, reshade::api::resource_usage::copy_dest, reshade::api::resource_usage::general);
    rsCmd->barrier(bbRes, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::render_target);

    if (depthSrcRes.handle != 0u) {
        rsCmd->barrier(depthSrcRes, reshade::api::resource_usage::shader_resource, reshade::api::resource_usage::copy_source);
        rsCmd->barrier(depthRes, reshade::api::resource_usage::general, reshade::api::resource_usage::copy_dest);
        rsCmd->copy_texture_region(depthSrcRes, 0u, nullptr, depthRes, 0u, nullptr);
        rsCmd->barrier(depthRes, reshade::api::resource_usage::copy_dest, reshade::api::resource_usage::general);
        rsCmd->barrier(depthSrcRes, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::shader_resource);
    }
    rsQueue->flush_immediate_command_list();
    rsQueue->wait_idle();

    if (const HRESULT dr1 = SafeGetDeviceRemovedReason(g_st.device); FAILED(dr1)) {
        char msg[176]{};
        std::snprintf(msg, sizeof(msg),
                      "ShutterSix_Pipe: Standalone DLSS 5 NR Phase 1 (copy-in) lost GPU device (0x%08lX); disabling fallback",
                      static_cast<unsigned long>(dr1));
        reshade::log::message(reshade::log::level::error, msg);
        g_standaloneFailed.store(true, std::memory_order_relaxed);
        status.standaloneActive = false;
        return;
    }

    // Phase 2 (isolated NGX queue): transition our private staging textures out of COMMON,
    // evaluate 1..3 DLSS 5 NR passes, and return them to COMMON before handing back to ReShade.
    WaitStandaloneIdleLocked();
    if (FAILED(g_st.alloc->Reset()) || FAILED(g_st.cmdList->Reset(g_st.alloc, nullptr))) {
        return;
    }

    TransitionBarrier(g_st.cmdList, g_st.colorIn, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    TransitionBarrier(g_st.cmdList, g_st.depth, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

    NgxParameter* evalParams = nullptr;
    if (g_allocParams(&evalParams) != kNgxSuccess || !evalParams) {
        TransitionBarrier(g_st.cmdList, g_st.colorIn, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
        TransitionBarrier(g_st.cmdList, g_st.depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
        TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
        (void)g_st.cmdList->Close();
        return;
    }

    const auto w = static_cast<uint32_t>(bbDesc.Width);
    const auto h = static_cast<uint32_t>(bbDesc.Height);
    (void)SetUint(evalParams, kKeyWidth, w);
    (void)SetUint(evalParams, kKeyHeight, h);
    (void)SetFloat(evalParams, kKeyScalingRatio, 1.0f);
    (void)SetInt(evalParams, kKeyUiCorrection, 0);
    (void)SetResource(evalParams, kKeyControlMask, nullptr);
    (void)SetResource(evalParams, kKeyUi, nullptr);
    (void)SetResource(evalParams, kKeyUiAlpha, nullptr);
    (void)SetResource(evalParams, kKeyBackbuffer, nullptr);
    SetStandaloneSubrects(evalParams, w, h);
    (void)SetResource(evalParams, kKeyDepth, g_st.depth);
    (void)SetInt(evalParams, kKeyDepthInverted, 0);
    (void)SetResource(evalParams, kKeyMVec, g_st.zeroMVec);
    (void)SetFloat(evalParams, kKeyMVecScaleX, 1.0f);
    (void)SetFloat(evalParams, kKeyMVecScaleY, 1.0f);

    // In Live mode with zero motion vectors, Reset=1 prevents temporal ghosting while moving camera.
    // During frozen CaptureOnly warmup, Reset=1 on first frame then Reset=0 lets DLSS 5 converge cleanly.
    const int resetPass1 = (!isCaptureActive || !g_st.wasCaptureActive) ? 1 : 0;
    g_st.wasCaptureActive = isCaptureActive;

    uint8_t ranPasses = 0u;
    bool evalOk = false;

    if (effCount == 1) {
        ApplyStandalonePassTuning(evalParams, plan.passes[0]);
        (void)SetResource(evalParams, kKeyColor, g_st.colorIn);
        (void)SetResource(evalParams, kKeyOutput, g_st.output);
        (void)SetInt(evalParams, kKeyReset, resetPass1);
        unsigned long sehCode = 0ul;
        const unsigned r1 = SafeStandaloneEvaluateFeature(g_st.cmdList, g_st.handles[0], evalParams, sehCode);
        if (r1 == kNgxSuccess) {
            evalOk = true;
            ranPasses = 1u;
        } else {
            char msg[200]{};
            std::snprintf(msg, sizeof(msg),
                          "ShutterSix_Pipe: Standalone DLSS 5 NR EvaluateFeature failed (0x%08X, seh=0x%08lX); disabling standalone fallback",
                          r1, sehCode);
            reshade::log::message(reshade::log::level::warning, msg);
            g_standaloneFailed.store(true, std::memory_order_relaxed);
        }
    } else {
        // Pass 1: colorIn (SRV) -> ping[0] (UAV)
        ApplyStandalonePassTuning(evalParams, plan.passes[0]);
        (void)SetResource(evalParams, kKeyColor, g_st.colorIn);
        (void)SetResource(evalParams, kKeyOutput, g_st.ping[0]);
        (void)SetInt(evalParams, kKeyReset, resetPass1);
        unsigned long seh1 = 0ul;
        const unsigned r1 = SafeStandaloneEvaluateFeature(g_st.cmdList, g_st.handles[0], evalParams, seh1);
        if (r1 != kNgxSuccess) {
            g_st.multipassAllowed = false;
            char msg[200]{};
            std::snprintf(msg, sizeof(msg),
                          "ShutterSix_Pipe: Standalone DLSS 5 NR P1 failed (0x%08X, seh=0x%08lX); disabling standalone fallback",
                          r1, seh1);
            reshade::log::message(reshade::log::level::warning, msg);
            g_standaloneFailed.store(true, std::memory_order_relaxed);
        } else {
            TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            void* h2 = g_st.handles[1] ? g_st.handles[1] : g_st.handles[0];
            const int resetP2 = g_st.handles[1] ? resetPass1 : 1;

            if (effCount == 2) {
                // Pass 2: ping[0] (SRV) -> output (UAV)
                ApplyStandalonePassTuning(evalParams, plan.passes[1]);
                (void)SetResource(evalParams, kKeyColor, g_st.ping[0]);
                (void)SetResource(evalParams, kKeyOutput, g_st.output);
                (void)SetInt(evalParams, kKeyReset, resetP2);
                unsigned long seh2 = 0ul;
                const unsigned r2 = SafeStandaloneEvaluateFeature(g_st.cmdList, h2, evalParams, seh2);
                if (r2 == kNgxSuccess) {
                    evalOk = true;
                    ranPasses = 2u;
                } else {
                    g_st.multipassAllowed = false;
                    TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
                    g_st.cmdList->CopyResource(g_st.output, g_st.ping[0]);
                    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    evalOk = true;
                    ranPasses = 1u;
                }
                TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            } else {
                // Pass 2 (of 3): ping[0] (SRV) -> ping[1] (UAV)
                ApplyStandalonePassTuning(evalParams, plan.passes[1]);
                (void)SetResource(evalParams, kKeyColor, g_st.ping[0]);
                (void)SetResource(evalParams, kKeyOutput, g_st.ping[1]);
                (void)SetInt(evalParams, kKeyReset, resetP2);
                unsigned long seh2 = 0ul;
                const unsigned r2 = SafeStandaloneEvaluateFeature(g_st.cmdList, h2, evalParams, seh2);
                if (r2 != kNgxSuccess) {
                    g_st.multipassAllowed = false;
                    TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
                    g_st.cmdList->CopyResource(g_st.output, g_st.ping[0]);
                    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    evalOk = true;
                    ranPasses = 1u;
                } else {
                    TransitionBarrier(g_st.cmdList, g_st.ping[0], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    TransitionBarrier(g_st.cmdList, g_st.ping[1], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                    void* h3 = g_st.handles[2] ? g_st.handles[2] : g_st.handles[0];
                    const int resetP3 = g_st.handles[2] ? resetPass1 : 1;

                    // Pass 3 (of 3): ping[1] (SRV) -> output (UAV)
                    ApplyStandalonePassTuning(evalParams, plan.passes[2]);
                    (void)SetResource(evalParams, kKeyColor, g_st.ping[1]);
                    (void)SetResource(evalParams, kKeyOutput, g_st.output);
                    (void)SetInt(evalParams, kKeyReset, resetP3);
                    unsigned long seh3 = 0ul;
                    const unsigned r3 = SafeStandaloneEvaluateFeature(g_st.cmdList, h3, evalParams, seh3);
                    if (r3 == kNgxSuccess) {
                        evalOk = true;
                        ranPasses = 3u;
                    } else {
                        g_st.multipassAllowed = false;
                        TransitionBarrier(g_st.cmdList, g_st.ping[1], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                        TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
                        g_st.cmdList->CopyResource(g_st.output, g_st.ping[1]);
                        TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                        TransitionBarrier(g_st.cmdList, g_st.ping[1], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                        evalOk = true;
                        ranPasses = 2u;
                    }
                    TransitionBarrier(g_st.cmdList, g_st.ping[1], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                }
            }
        }
    }

    (void)g_destroyParams(evalParams);

    // Return shared staging textures to COMMON before closing the NGX queue list.
    TransitionBarrier(g_st.cmdList, g_st.colorIn, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
    TransitionBarrier(g_st.cmdList, g_st.depth, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
    TransitionBarrier(g_st.cmdList, g_st.output, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);

    bool gpuOk = false;
    if (SUCCEEDED(g_st.cmdList->Close())) {
        ID3D12CommandList* lists[] = { g_st.cmdList };
        g_st.queue->ExecuteCommandLists(1u, lists);
        const uint64_t nextVal = ++g_st.fenceValue;
        if (SUCCEEDED(g_st.queue->Signal(g_st.fence, nextVal))) {
            WaitStandaloneIdleLocked();
            const uint64_t completed = g_st.fence->GetCompletedValue();
            const HRESULT dr2 = SafeGetDeviceRemovedReason(g_st.device);
            if (completed == UINT64_MAX || FAILED(dr2)) {
                char msg[200]{};
                std::snprintf(msg, sizeof(msg),
                              "ShutterSix_Pipe: Standalone DLSS 5 NR Phase 2 (NGX eval) lost GPU device (hr=0x%08lX, fence=%llu); disabling fallback",
                              static_cast<unsigned long>(dr2), static_cast<unsigned long long>(completed));
                reshade::log::message(reshade::log::level::error, msg);
                g_standaloneFailed.store(true, std::memory_order_relaxed);
                evalOk = false;
            } else {
                gpuOk = true;
            }
        }
    }

    // Phase 3 (ReShade present queue): copy stOutput -> swapchain backbuffer.
    if (evalOk && gpuOk) {
        if (reshade::api::command_list* outCmd = rsQueue->get_immediate_command_list()) {
            outCmd->barrier(outputRes, reshade::api::resource_usage::general, reshade::api::resource_usage::copy_source);
            outCmd->barrier(bbRes, reshade::api::resource_usage::render_target, reshade::api::resource_usage::copy_dest);
            outCmd->copy_texture_region(outputRes, 0u, nullptr, bbRes, 0u, nullptr);
            outCmd->barrier(bbRes, reshade::api::resource_usage::copy_dest, reshade::api::resource_usage::render_target);
            outCmd->barrier(outputRes, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::general);
            rsQueue->flush_immediate_command_list();
            rsQueue->wait_idle();
            if (const HRESULT dr3 = SafeGetDeviceRemovedReason(g_st.device); FAILED(dr3)) {
                char msg[176]{};
                std::snprintf(msg, sizeof(msg),
                              "ShutterSix_Pipe: Standalone DLSS 5 NR Phase 3 (copy-out) lost GPU device (0x%08lX); disabling fallback",
                              static_cast<unsigned long>(dr3));
                reshade::log::message(reshade::log::level::error, msg);
                g_standaloneFailed.store(true, std::memory_order_relaxed);
                evalOk = false;
            }
        } else {
            evalOk = false;
        }
    }

    if (evalOk && gpuOk) {
        g_lastStandaloneEval.store(GetTickCount64(), std::memory_order_relaxed);
        g_standaloneEvaluations.fetch_add(1u, std::memory_order_relaxed);
        g_lastActivePasses.store(ranPasses, std::memory_order_relaxed);
        status.standaloneActive = true;
        status.activePasses = ranPasses;
        if (!g_standaloneLoggedStart.exchange(true, std::memory_order_relaxed)) {
            char msg[176]{};
            std::snprintf(msg, sizeof(msg),
                          "ShutterSix_Pipe: Standalone DLSS 5 NR running via ReShade (%ux%u, fmt=%d, passes=%u, depth=%d)",
                          w, h, static_cast<int>(bbDesc.Format), static_cast<unsigned>(ranPasses),
                          depthSrcRes.handle != 0u ? 1 : 0);
            reshade::log::message(reshade::log::level::info, msg);
        }
    } else {
        status.standaloneActive = false;
        if (g_standaloneFailed.load(std::memory_order_relaxed)) {
            ReleaseStandaloneLocked();
        }
    }
}

void OnSwapchainReset() noexcept {
    std::lock_guard<std::mutex> lock(g_stMutex);
    ReleaseStandaloneLocked();
}

void Shutdown() noexcept {
    {
        std::lock_guard<std::mutex> lock(g_stMutex);
        ReleaseStandaloneLocked();
    }
    {
        std::lock_guard<std::mutex> lock(g_resMutex);
        ReleaseExtraHandlesLocked();
        RetirePingPongTexturesLocked(true);
    }
    {
        std::lock_guard<std::mutex> lock(g_ngxDevMutex);
        if (g_ngxDevice) {
            g_ngxDevice->Release();
            g_ngxDevice = nullptr;
        }
        g_ngxDeviceCaptured.store(false, std::memory_order_release);
    }
}

uint64_t EvaluationCount() noexcept {
    return g_evaluations.load(std::memory_order_relaxed) +
           g_standaloneEvaluations.load(std::memory_order_relaxed);
}

} // namespace s6::pipe::dlss_nr
