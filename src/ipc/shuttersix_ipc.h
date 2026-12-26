// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Canonical lock-free shared-memory IPC contract between ShutterSix.asi and ShutterSix_Pipe.addon64.
// Exact size: 512 bytes, 64-byte aligned, standard-layout & trivially copyable.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace s6::ipc {

inline constexpr wchar_t kSharedMemName[] = L"Local\\ShutterSix_IPC_v1";
inline constexpr uint32_t kIpcMagic = 0x50493653u; // 'S6IP' little-endian
inline constexpr uint32_t kIpcVersion = 1u;

namespace PipeFlags {
inline constexpr uint32_t kReshadeActive = 1u << 0;
inline constexpr uint32_t kDlss5NrDetected = 1u << 1;
inline constexpr uint32_t kDepthAvailable = 1u << 2;
inline constexpr uint32_t kLutLoaded = 1u << 3;
inline constexpr uint32_t kShaderActive = 1u << 4;
inline constexpr uint32_t kCaptureBusy = 1u << 5;
inline constexpr uint32_t kPreviewBusy = 1u << 6;
} // namespace PipeFlags

namespace UiFlags {
inline constexpr uint32_t kFreecamActive = 1u << 0;
inline constexpr uint32_t kDrawerOpen = 1u << 1;
inline constexpr uint32_t kTelemetryVisible = 1u << 2;
inline constexpr uint32_t kGameHudHidden = 1u << 3;
inline constexpr uint32_t kNativeDofDisabled = 1u << 4;
inline constexpr uint32_t kLetterboxRemoved = 1u << 5;
inline constexpr uint32_t kFocusLossGuard = 1u << 6;
inline constexpr uint32_t kTimePaused = 1u << 7;
inline constexpr uint32_t kPlayerRelativePath = 1u << 8;
inline constexpr uint32_t kBypassAllShaders = 1u << 9;
inline constexpr uint32_t kKeyCaptureActive = 1u << 10;   // pipe -> ASI: the Keys tab waits for a key, hotkeys pause
inline constexpr uint32_t kMcpBridgeActive = 1u << 11;    // ASI -> pipe: Local MCP Named Pipe server is active
inline constexpr uint32_t kMcpClientConnected = 1u << 12; // ASI -> pipe: an MCP client is connected / recently active
inline constexpr uint32_t kCutscenePlaying = 1u << 13;    // ASI -> pipe: ANIMSCENE::_IS_CUTSCENE_PLAYING is active
inline constexpr uint32_t kCutsceneAutoPause = 1u << 14;  // ASI -> pipe: auto-slow-time (0.0001x) on cutscene FreeCam
inline constexpr uint32_t kHideGameIcons = 1u << 15;      // ASI -> pipe: show the image of the game without its interface
} // namespace UiFlags

namespace FrameGuideFlags {
inline constexpr uint8_t kRuleOfThirds = 1u << 0;
inline constexpr uint8_t kCenterMark   = 1u << 1;
} // namespace FrameGuideFlags

namespace CaptureFlags {
inline constexpr uint32_t kExr = 1u << 0;
inline constexpr uint32_t kTiff = 1u << 1;
inline constexpr uint32_t kPng = 1u << 2;
inline constexpr uint32_t kDepth = 1u << 3;
inline constexpr uint32_t kMask = 1u << 4;
inline constexpr uint32_t kDualNr = 1u << 5;
inline constexpr uint32_t kMetadataJson = 1u << 6;
} // namespace CaptureFlags

enum class FisheyeMode : int32_t {
    Off = 0,
    Stereographic = 1,
    Equidistant = 2,
    Equisolid = 3,
};

enum class NrMode : int32_t {
    Off = 0,
    Live = 1,
    CaptureOnly = 2,
};

enum class MaskTarget : uint32_t {
    None = 0,
    Player = 1,
    Vehicle = 2,
    Npcs = 3,
};

enum class MaskPhase : uint32_t {
    Idle = 0,
    FrameA_Ready = 1,
    HideEntity = 2,
    FrameB_Ready = 3,
    RestoreEntity = 4,
};

struct alignas(64) ShutterSixIpcBlock {
    // 0x000: Header & seqlock
    uint32_t magic = kIpcMagic;
    uint32_t version = kIpcVersion;
    uint32_t seq = 0u; // Seqlock: even = consistent snapshot, odd = writer active
    uint32_t pipeFlags = 0u;
    uint32_t uiFlags = 0u;
    uint32_t captureFlags = 0u;

    // 0x018: Heartbeats (monotonic frame/tick counters)
    uint64_t asiHeartbeat = 0u;
    uint64_t pipeHeartbeat = 0u;

    // 0x028: Camera telemetry
    float pos[3]{};            // World X, Y, Z (meters)
    float rot[3]{};            // Pitch, Yaw, Roll (degrees)
    float vFovDeg = 50.0f;     // Vertical FOV (degrees)
    float focalMm = 35.0f;     // 35mm-equivalent focal length
    float nearClip = 0.1f;     // Camera near clip plane
    float timeScale = 1.0f;    // Game time scale
    float timeOfDayHours = 12.0f;
    uint32_t hotsampleW = 0u;
    uint32_t hotsampleH = 0u;
    uint32_t nativeW = 0u;
    uint32_t nativeH = 0u;

    // 0x064: Optics & shader uniforms
    int32_t fisheyeMode = 0;         // FisheyeMode
    float fisheyeStrength = 0.0f;
    uint32_t fisheyeCircular = 0u;   // 0 = auto-crop, 1 = circular
    float fisheyeChromatic = 0.0f;
    uint32_t opticalDofEnabled = 0u; // 0/1
    float dofFocusDist = 0.1f;
    float dofApertureFStop = 2.8f;
    float dofFocusUv[2]{ 0.5f, 0.5f };
    int32_t lutIndex = -1;
    float lutIntensity = 1.0f;
    float grainIntensity = 0.0f;
    float vignetteIntensity = 0.0f;

    // 0x098: DLSS 5 Neural Rendering
    int32_t nrMode = 0; // NrMode
    uint32_t nrWarmupFrames = 8u;
    float nrIntensity = 1.0f;
    uint32_t nrDetected = 0u; // 0/1

    // 0x0A8: Capture & cutout mask handshake
    uint32_t captureReqSeq = 0u;
    uint32_t captureAckSeq = 0u;
    uint32_t maskTarget = 0u; // MaskTarget
    uint32_t maskPhase = 0u;  // MaskPhase
    int32_t captureErrorCode = 0;
    uint32_t lutReloadSeq = 0u;

    // 0x0C0: Strings (UTF-8, null-terminated)
    char activeLutName[64]{};
    char captureDir[128]{};

    // 0x180: Swapchain HWND (pipe -> ASI) & discreet toast mailbox (ASI -> pipe)
    uint64_t gameHwnd = 0u;
    uint32_t toastSeq = 0u;
    uint8_t toastTone = 0u; // 0 = Neutral, 1 = Active, 2 = Success
    uint8_t toastPad[3]{};
    char toastLabel[24]{};
    char toastValue[40]{};

    // 0x1D0: Toggle requests (pipe -> ASI), each counter is bumped once per click. A counter cannot be
    // cleared by a stale write the way a state flag can, so the ASI never turns a toggle back by itself.
    uint32_t telemetryToggleSeq = 0u;
    uint32_t timeToggleSeq = 0u;
    uint32_t hudToggleSeq = 0u;

    // 0x1DC: DLSS 5 Neural Rendering filter preset, per-pass tuning & live status (20 bytes)
    uint8_t nrFilterPreset = 0u;      // s6::optics::NrFilterPreset (0=Standard .. 6=Custom)
    uint8_t nrPasses = 1u;            // 1..3 user-selected pass count
    uint8_t nrStyle = 0u;             // 0=Standard, 1=Natural, 2=Cinematic
    uint8_t nrFilterFlags = 1u;       // s6::optics::NrFilterFlags (bit0=AutoMask, bit1=MultipassCapOnly, bit2=Override)
    float nrLocalStructure = 1.0f;    // DLSSNR.LocalStructureStrength (0.0..2.0)
    float nrLocalTone = 1.0f;         // DLSSNR.LocalToneStrength (0.0..2.0)
    float nrSkinStructure = -1.0f;    // DLSSNR.SkinStructureStrength (-1.0 = auto, or 0.0..2.0)
    uint8_t nrActivePasses = 0u;      // pipe -> UI: effective pass count last executed (0..3)
    uint8_t nrHookState = 0u;         // pipe -> UI: bit0=tuningWritable, bit1=multipassOk, bit2=dedicatedHandles
    uint8_t nrPad[2]{};

    // 0x1F0: MCP fast-preview handshake (8 bytes), framing guides & native Photo Mode filter (4 bytes), update version (3 bytes), reserved (1 byte)
    uint32_t previewReqSeq = 0u;        // ASI/MCP -> pipe: request clean preview JPEG + depth grid
    uint32_t previewAckSeq = 0u;        // pipe -> ASI/MCP: preview files written
    uint8_t frameGuidePreset = 0u;      // 0=Off, 1=16:9, 2=2.39:1, 3=4:3, 4=1:1, 5=9:16
    uint8_t frameGuideFlags = 0u;       // FrameGuideFlags (bit0=RuleOfThirds, bit1=CenterMark)
    uint8_t photoFilterIndex = 0u;      // 0=Off, 1..12 = s6::optics::kPhotoFilters
    uint8_t photoFilterStrengthPct = 100u; // 0..100 integer percent
    uint8_t updateMajor = 0u;           // ASI -> pipe: latest GitHub release if newer than installed (0.0.0 = none)
    uint8_t updateMinor = 0u;
    uint8_t updatePatch = 0u;
    uint8_t reserved = 0u;
};

static_assert(sizeof(ShutterSixIpcBlock) == 512, "ShutterSixIpcBlock must be exactly 512 bytes");
static_assert(alignof(ShutterSixIpcBlock) == 64, "ShutterSixIpcBlock must be 64-byte aligned");
static_assert(std::is_standard_layout_v<ShutterSixIpcBlock>, "ShutterSixIpcBlock must be standard-layout");
static_assert(std::is_trivially_copyable_v<ShutterSixIpcBlock>, "ShutterSixIpcBlock must be trivially copyable");

// Pure lock-free seqlock write/read helpers for ShutterSixIpcBlock (works in shared memory or unit tests).
inline void SeqlockWrite(ShutterSixIpcBlock* dst, const ShutterSixIpcBlock& src) noexcept {
    std::atomic_ref<uint32_t> seqRef(dst->seq);
    const uint32_t s = seqRef.load(std::memory_order_relaxed);
    const uint32_t odd = (s & 1u) ? (s + 2u) : (s + 1u);
    seqRef.store(odd, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_release);

    // Copy everything except the seq field itself.
    const std::size_t seqOffset = offsetof(ShutterSixIpcBlock, seq);
    const auto* srcBytes = reinterpret_cast<const uint8_t*>(&src);
    auto* dstBytes = reinterpret_cast<uint8_t*>(dst);
    std::memcpy(dstBytes, srcBytes, seqOffset);
    std::memcpy(dstBytes + seqOffset + sizeof(uint32_t),
                srcBytes + seqOffset + sizeof(uint32_t),
                sizeof(ShutterSixIpcBlock) - (seqOffset + sizeof(uint32_t)));

    dst->magic = kIpcMagic;
    dst->version = kIpcVersion;

    std::atomic_thread_fence(std::memory_order_release);
    seqRef.store(odd + 1u, std::memory_order_release);
}

inline bool SeqlockRead(const ShutterSixIpcBlock* src, ShutterSixIpcBlock& out, uint32_t maxSpins = 64u) noexcept {
    std::atomic_ref<uint32_t> seqRef(const_cast<uint32_t&>(src->seq));
    for (uint32_t i = 0; i < maxSpins; ++i) {
        const uint32_t s1 = seqRef.load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) {
            continue;
        }
        ShutterSixIpcBlock tmp{};
        std::memcpy(&tmp, src, sizeof(ShutterSixIpcBlock));
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = seqRef.load(std::memory_order_acquire);
        if (s1 == s2 && tmp.magic == kIpcMagic && tmp.version == kIpcVersion) {
            tmp.seq = s1;
            out = tmp;
            return true;
        }
    }
    return false;
}

// True once per new value of a peer-owned request counter; an older value is a stale write, not a request.
inline bool AcceptRequest(uint32_t& seen, uint32_t peerSeq) noexcept {
    if (peerSeq <= seen) {
        return false;
    }
    seen = peerSeq;
    return true;
}

inline void SetFixedString(char* dst, std::size_t dstSize, const char* src) noexcept {
    if (!dst || dstSize == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const std::size_t len = std::strlen(src);
    const std::size_t copyLen = (len < dstSize - 1u) ? len : (dstSize - 1u);
    std::memcpy(dst, src, copyLen);
    dst[copyLen] = '\0';
}

} // namespace s6::ipc
