// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pipe_state.h"

namespace s6::pipe::dlss_nr {

// Scans loaded process modules (nvngx_dlssnr.dll, GITC Uplift, RenoDX DLSS 5)
// and ReShade techniques for active DLSS 5 Neural Rendering runtimes.
NrStatus DetectRuntime(reshade::api::effect_runtime* runtime);

// Applies NR mode (0 = Off, 1 = Live, 2 = CaptureOnly).
// When forceEnabledForCapture is true, enables the NR technique for capture warmup/shoot.
void ApplyMode(reshade::api::effect_runtime* runtime,
               NrStatus& status,
               int32_t nrMode,
               bool forceEnabledForCapture,
               float nrIntensity);

} // namespace s6::pipe::dlss_nr
