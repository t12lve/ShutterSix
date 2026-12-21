// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pipe_state.h"
#include "../optics/dlss_nr_presets.h"

#include <filesystem>

namespace s6::pipe::dlss_nr {

namespace HookStateBits {
inline constexpr uint8_t kTuningWritable   = 1u << 0;
inline constexpr uint8_t kMultipassAllowed = 1u << 1;
inline constexpr uint8_t kDedicatedHandles = 1u << 2;
inline constexpr uint8_t kStandaloneReady  = 1u << 3;
inline constexpr uint8_t kStandaloneActive = 1u << 4;
} // namespace HookStateBits

// Finds the DLSS 5 Neural Rendering runtime (nvngx_dlssnr.dll run by VODKA, a ReShade technique, or
// standalone _nvngx.dll fallback) and hooks _nvngx.dll's D3D12 feature evaluation/lifecycle.
void Refresh(reshade::api::effect_runtime* runtime,
             NrStatus& status,
             bool effectsReloaded,
             const std::filesystem::path& gameDir = {},
             bool allowStandalone = true);

// Applies NR mode (0 = Off, 1 = Live, 2 = CaptureOnly), filter preset/tuning, and pass count (1..3).
// When `isCaptureActive` is true, CaptureOnly and Multipass-on-Capture-Only engage their full pass stack.
void ApplySettings(reshade::api::effect_runtime* runtime,
                   NrStatus& status,
                   int32_t nrMode,
                   bool forceEnabledForCapture,
                   bool isCaptureActive,
                   const s6::optics::NrFilterSettings& filter);

// Executes DLSS 5 Neural Rendering directly from ReShade (pre-ShutterSix_Optics) when VODKA is NOT
// running NR and standalone fallback is allowed + active for the current frame.
void ExecuteStandalone(reshade::api::effect_runtime* runtime,
                       reshade::api::resource_view rtv,
                       NrStatus& status,
                       const OpticsUniforms& uniforms,
                       int32_t nrMode,
                       bool forceEnabledForCapture,
                       bool isCaptureActive,
                       const s6::optics::NrFilterSettings& filter);

// Waits for standalone GPU work and releases standalone textures/handles cleanly on resize/hotsample.
void OnSwapchainReset() noexcept;

// Releases intermediate ping-pong D3D12 textures, standalone resources, and extra NGX handles on detach.
void Shutdown() noexcept;

// Total NR evaluations (VODKA hook + standalone fallback) since start-up.
uint64_t EvaluationCount() noexcept;

} // namespace s6::pipe::dlss_nr
