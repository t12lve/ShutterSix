// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Always-visible DX12 Dear ImGui overlay rendered inside ReShade's reshade_present event.
// Owns an isolated ImGuiContext* (zero conflict with ReShade's internal ImGui) and installs
// NO second MinHook on DXGI Present (100% Streamline / DLSS Frame Generation safe).

#include "pipe_state.h"
#include "../ui/drawer_state.h"

#include <cstdint>

namespace s6::pipe::dx12_ui {

// ShutterSix.asi removes the wheel and typed text from the game before the add-on sees them: this export hands them over.
void SetMessageSource(s6::drawer::DrainMessagesFn drain);

using RenderCallback = void (*)(uint32_t viewportW, uint32_t viewportH, void* userData);

// Renders one frame of the always-visible overlay onto ReShade's current backbuffer.
// Lazily initializes D3D12/Win32 ImGui resources and recreates RTVs on resize/format change.
void RenderFrame(reshade::api::effect_runtime* runtime,
                 bool drawerInteractive,
                 RenderCallback callback,
                 void* userData);

// Releases backbuffer-bound RTVs (called on swapchain destroy/resize) after GPU fence wait.
void OnSwapchainReset();

// Full teardown (called on DLL_PROCESS_DETACH or device shutdown).
void Shutdown();

} // namespace s6::pipe::dx12_ui
