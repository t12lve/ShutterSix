// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"
#include "input.h"

#include <filesystem>

namespace vc::Inspector {

// Returns whether the Rangefinder Right Drawer is currently open.
bool IsOpen();

// Right-docked Precision Rangefinder Drawer (Tab / LB+RB+Y).
// Standalone DX12 adapter delegating rendering to s6::ui::RenderRangefinderDrawer.
void Render(bool* open, Config& config, const std::filesystem::path& moduleDir);

} // namespace vc::Inspector
