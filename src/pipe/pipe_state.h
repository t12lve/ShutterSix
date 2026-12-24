// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../ipc/ipc_channel.h"
#include "../ipc/shuttersix_ipc.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#  pragma warning(push, 0)
#endif
#include <reshade.hpp>
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif

namespace s6::pipe {

struct OpticsUniforms {
    bool valid = false;
    reshade::api::effect_uniform_variable bypassAll{};
    reshade::api::effect_uniform_variable fisheyeMode{};
    reshade::api::effect_uniform_variable fisheyeStrength{};
    reshade::api::effect_uniform_variable fisheyeCircular{};
    reshade::api::effect_uniform_variable fisheyeChromatic{};
    reshade::api::effect_uniform_variable dofEnabled{};
    reshade::api::effect_uniform_variable dofFocusDist{};
    reshade::api::effect_uniform_variable dofAperture{};
    reshade::api::effect_uniform_variable dofFocusPoint{};
    reshade::api::effect_uniform_variable dofUseClickFocus{};
    reshade::api::effect_uniform_variable dofMaxBlur{};
    reshade::api::effect_uniform_variable lutEnabled{};
    reshade::api::effect_uniform_variable lutIntensity{};
    reshade::api::effect_uniform_variable lutSize{};
    reshade::api::effect_uniform_variable grainIntensity{};
    reshade::api::effect_uniform_variable vignetteIntensity{};
    reshade::api::effect_texture_variable lutTex{};
    reshade::api::effect_texture_variable depthTex{};       // R32F, linear 0..1, written by the shader
    reshade::api::effect_texture_variable depthSourceTex{}; // ReShade DEPTH binding
    reshade::api::effect_technique opticsTechnique{};
    // ShutterSix_Stage.fxh, optional: all three exist or none
    reshade::api::effect_uniform_variable stageCount{};
    reshade::api::effect_uniform_variable stageCamera{};
    reshade::api::effect_uniform_variable stageElements{};
};

struct NrStatus {
    bool detected = false;         // Neural Rendering available (VODKA live, ReShade technique, or Standalone ready)
    bool moduleDetected = false;   // nvngx_dlssnr.dll loaded or present in game/dlss folder
    bool techniqueDetected = false;
    bool evaluating = false;       // VODKA evaluated the NGX feature less than one second ago
    bool standaloneReady = false;  // _nvngx.dll ready to run DLSS 5 NR directly when VODKA NR is off
    bool standaloneActive = false; // Standalone DLSS 5 NR ran on the most recent active frame
    bool enabledNow = false;
    uint8_t activePasses = 0u; // effective pass count last executed (0..3)
    uint8_t hookState = 0u;    // bit0=tuning, bit1=multipass, bit2=dedicatedHandles, bit3=standaloneReady, bit4=standaloneActive
    std::string backendName;
    reshade::api::effect_technique nrTechnique{};
};

enum class CapturePhase : uint8_t {
    Idle = 0,
    NrWarmup,
    CaptureFrameA,
    WaitEntityHidden,
    CaptureFrameB,
    DualNrSecondPassWarmup,
    DualNrCaptureFrameB,
    SubmitBundle,
};

#if defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable : 4324) // ShutterSixIpcBlock is alignas(64)
#endif
struct PipeContext {
    s6::ipc::IpcChannel ipc;
    s6::ipc::ShutterSixIpcBlock lastSnapshot{};
    bool hasSnapshot = false;

    std::atomic<reshade::api::effect_runtime*> activeRuntime{ nullptr };
    uint32_t activeRuntimeWidth = 0u;
    uint32_t activeRuntimeHeight = 0u;
    uint64_t frameCounter = 0u;
    bool depthAvailable = false;
    bool lutLoaded = false;
    bool shaderActive = false;
    bool standaloneModeAdjusted = false;

    OpticsUniforms uniforms{};
    NrStatus nr{};

    uint32_t lastLutReloadSeq = 0u;
    std::string lastLutName;
    int activeLutSize = 33;

    uint32_t lastCaptureReqSeq = 0u;
    uint32_t lastPreviewReqSeq = 0u;
    bool previewBusy = false;
    CapturePhase capturePhase = CapturePhase::Idle;
    uint32_t captureWaitFrames = 0u;
    uint64_t captureWaitUntilEval = 0u; // NGX evaluation count to reach before the shot
    uint64_t captureDeadlineMs = 0u;    // a wait never lasts longer than this
    uint64_t captureHiddenAtMs = 0u;    // when the ASI confirmed that the mask target is hidden
    bool asiAck = false;                // the ASI publishes maskAck
    uint32_t maskAck = 0u;              // last mask phase that the ASI carried out
    std::string captureNote;            // requested output that this shot cannot give
    std::string weather;                // atmosphere for the JSON file
    float wetness = 0.0f;
    float puddles = 0.0f;
    uint32_t dualNrPassIndex = 0u;
    uint32_t reservedShotNumber = 0u;
    std::vector<float> frameABeautyRgba;
    bool frameAIsHdr = false;
    std::vector<float> frameADepth;
    std::vector<float> frameBDepth;
    uint32_t frameAWidth = 0u;
    uint32_t frameAHeight = 0u;
    std::filesystem::path gameDir;
};
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif

} // namespace s6::pipe
