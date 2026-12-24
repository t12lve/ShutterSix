// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <reshade.hpp>

#include <cstdint>

// Leaves out the interface of the game (money, map icons) from its own drawing. No native of the game hides it, and the
// image "without interface" that it gives to DLSS frame generation still contains it.
namespace s6::pipe::game_ui {

void Register();   // DllMain, with the other ReShade events
void Unregister();

// Each frame. finalImage: the interface is drawn on an image of its size and format. The 3D scene has other formats, and
// also a smaller size when an upscaler is on.
void SetHidden(bool hidden, const reshade::api::resource_desc& finalImage) noexcept;

} // namespace s6::pipe::game_ui
