// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"
#include "input.h"

#include <filesystem>

namespace vc::Inspector {

// Returns whether the Rangefinder Right Drawer is currently open.
bool IsOpen();

// Right-docked Precision Rangefinder Drawer (Insert / LB+RB+Y by default).
// Standalone DX12 adapter delegating rendering to s6::ui::RenderRangefinderDrawer.
// ReShade mode: applies what the drawer of ShutterSix_Pipe asked for, then publishes the current state.
// Call it on the thread that runs FreeCam::TickRender.
void ServiceRemote(const Config& config);

void Render(bool* open, Config& config, const std::filesystem::path& moduleDir);

} // namespace vc::Inspector
