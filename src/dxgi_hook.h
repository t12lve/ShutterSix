// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <Windows.h>

#include <cstdint>

namespace vc::DxgiHook {

// Automatically skips DX12 Present hooking when ShutterSix_Pipe.addon64 is loaded
// (Smart Rendering Handoff) and runs a lightweight input/IPC/hotkey pump instead.
void Install(HMODULE hModule);
// DLL_PROCESS_DETACH only (loader lock held): non-blocking, releases nothing.
void ShutdownForProcessExit();

// Dynamic windowed/borderless hotsampling helpers.
bool ApplyHotsample(uint32_t width, uint32_t height);
bool ApplyHotsamplePreset(int presetIndex);
bool RestoreNativeResolution();

// Shows or hides the Telemetry Strip and remembers the choice in ShutterSix.ini ([hud] mode).
void ToggleTelemetryStrip();

// Updates gamepad stick look speed/curve and mouse sensitivity live and persists to ShutterSix.ini.
void SetControlTuning(float padLookRate, float responseExpo, float mouseSens);

// Updates the gamepad sensitivities and layout (classic / DJI remote) live and persists to ShutterSix.ini.
void SetPadTuning(float stickSens, float triggerSens, float dpadSens, bool dji);

// Enables or disables the opt-in local-only MCP Named Pipe bridge and persists to ShutterSix.ini.
void SetMcpEnabled(bool enabled);

// Persists and applies Cutscene Auto-Slow-Time (0.0001x safe) in ShutterSix.ini.
void SetCutsceneAutoPause(bool enabled);

// Opens or closes the Rangefinder Right Drawer programmatically (e.g., from MCP).
void SetDrawerOpen(bool open);

} // namespace vc::DxgiHook
