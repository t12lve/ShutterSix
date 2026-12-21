// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Force-included on ShutterSix_Pipe.addon64 only.
// Ensures Dear ImGui v1.92.5 (IMGUI_VERSION_NUM == 19250) and ImTextureID == ImU64
// are included BEFORE <reshade.hpp> so every ImGui::* call routes through ReShade 6.8's
// host imgui_function_table_19250 with zero separate ImGui runtime or GImGui context.

#ifndef ImTextureID
#  define ImTextureID ImU64
#endif

#if defined(_MSC_VER)
#  pragma warning(push, 0)
#endif
#include <imgui.h>
#include <reshade.hpp>
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif
