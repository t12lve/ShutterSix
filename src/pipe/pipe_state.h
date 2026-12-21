// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../ipc/ipc_channel.h"
#include "../ipc/shuttersix_ipc.h"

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
    reshade::api::effect_technique opticsTechnique{};
};

struct NrStatus {
    bool detected = false;
    bool moduleDetected = false;
    bool techniqueDetected = false;
    bool enabledNow = false;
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

    reshade::api::effect_runtime* activeRuntime = nullptr;
    uint64_t frameCounter = 0u;
    bool depthAvailable = false;
    bool lutLoaded = false;
    bool shaderActive = false;

    OpticsUniforms uniforms{};
    NrStatus nr{};

    uint32_t lastLutReloadSeq = 0u;
    std::string lastLutName;
    int activeLutSize = 33;

    uint32_t lastCaptureReqSeq = 0u;
    CapturePhase capturePhase = CapturePhase::Idle;
    uint32_t captureWaitFrames = 0u;
    uint32_t dualNrPassIndex = 0u;
    uint32_t reservedShotNumber = 0u;
    std::vector<float> frameABeautyRgba;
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
