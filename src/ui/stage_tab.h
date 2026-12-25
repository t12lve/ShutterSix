// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "rangefinder_ui.h"

namespace s6::ui {

// The body of the Studio tab of the drawer: stage, studio lights, saved studios. `scale` is the scale of the drawer.
void RenderStageTab(RangefinderViewModel& vm, const RangefinderCallbacks& cb, RangefinderUiState& state, float scale);

} // namespace s6::ui
