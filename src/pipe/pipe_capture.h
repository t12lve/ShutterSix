// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pipe_state.h"

namespace s6::pipe::capture {

// Checks whether the ReShade depth semantic binding exists and is non-null.
bool IsDepthAvailable(reshade::api::effect_runtime* runtime, const OpticsUniforms& uniforms);

// Steps the capture & 2-frame differential cutout mask state machine once per frame.
// Writes maskPhase, captureAckSeq, captureErrorCode into ioSnapshot (caller commits via IPC).
void StepCaptureStateMachine(PipeContext& ctx,
                             reshade::api::effect_runtime* runtime,
                             s6::ipc::ShutterSixIpcBlock& ioSnapshot);

// Handles MCP fast-preview requests (downscaled post-FX JPEG + 64x36 linear R32F depth grid).
void StepPreviewRequest(PipeContext& ctx,
                        reshade::api::effect_runtime* runtime,
                        s6::ipc::ShutterSixIpcBlock& ioSnapshot);

// Flushes and shuts down the background async capture writer cleanly.
void ShutdownWriter();

} // namespace s6::pipe::capture
