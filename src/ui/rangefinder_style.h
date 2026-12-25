// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// ShutterSix Precision Rangefinder Design System (Dear ImGui)
// Anti-slop matte anodized graphite/slate camera-body ethos:
//   - Zero neon/glow/gradients/emoji/pulsing dots
//   - 1px structural hairlines (white @ 10%)
//   - Sole restrained focal accent: muted Leica-red enamel (#C2412D)
//   - Tabular numeric alignment and nested camera-body radii (4/3/2 px)

#include <imgui.h>

#include <cstdint>
#include <string>
#include <vector>

namespace s6::ui {

namespace Palette {
// Float ImVec4 tokens (RGBA)
inline constexpr ImVec4 kBgVoid       = ImVec4(0.059f, 0.063f, 0.071f, 0.94f); // #0F1012
inline constexpr ImVec4 kBgDrawer     = ImVec4(0.086f, 0.094f, 0.106f, 0.94f); // #16181B
inline constexpr ImVec4 kBgSurface    = ImVec4(0.118f, 0.129f, 0.149f, 0.96f); // #1E2126
inline constexpr ImVec4 kBgHover      = ImVec4(0.153f, 0.169f, 0.192f, 1.00f); // #272B31
inline constexpr ImVec4 kBgActive     = ImVec4(0.192f, 0.212f, 0.243f, 1.00f); // #31363E

inline constexpr ImVec4 kBorderHair   = ImVec4(1.000f, 1.000f, 1.000f, 0.10f); // white @ 10%
inline constexpr ImVec4 kBorderFocus  = ImVec4(1.000f, 1.000f, 1.000f, 0.22f); // white @ 22%

inline constexpr ImVec4 kInkPrimary   = ImVec4(0.910f, 0.918f, 0.937f, 1.00f); // #E8EAEF
inline constexpr ImVec4 kInkSecondary = ImVec4(0.612f, 0.639f, 0.686f, 1.00f); // #9CA3AF
inline constexpr ImVec4 kInkMuted     = ImVec4(0.369f, 0.396f, 0.439f, 1.00f); // #5E6570

// Sole focal accent: muted vermilion / Leica enamel
inline constexpr ImVec4 kAccentRange  = ImVec4(0.761f, 0.255f, 0.176f, 1.00f); // #C2412D
inline constexpr ImVec4 kAccentHover  = ImVec4(0.831f, 0.318f, 0.239f, 1.00f); // #D4513D
inline constexpr ImVec4 kAccentSubtle = ImVec4(0.761f, 0.255f, 0.176f, 0.18f); // #C2412D @ 18%

// Static semantic dots ONLY (no full-fill neon pills)
inline constexpr ImVec4 kStateLive    = ImVec4(0.431f, 0.620f, 0.459f, 1.00f); // #6E9E75 (sage)
inline constexpr ImVec4 kStateWarn    = ImVec4(0.761f, 0.608f, 0.341f, 1.00f); // #C29B57 (brass)

// Packed ImU32 helpers for ImDrawList
inline constexpr ImU32 kU32BgVoid       = IM_COL32(15, 16, 18, 240);
inline constexpr ImU32 kU32BgDrawer     = IM_COL32(22, 24, 27, 238);
inline constexpr ImU32 kU32BgSurface    = IM_COL32(30, 33, 38, 245);
inline constexpr ImU32 kU32BgHover      = IM_COL32(39, 43, 49, 255);
inline constexpr ImU32 kU32BgActive     = IM_COL32(49, 54, 62, 255);
inline constexpr ImU32 kU32BorderHair   = IM_COL32(255, 255, 255, 26);
inline constexpr ImU32 kU32BorderFocus  = IM_COL32(255, 255, 255, 56);
inline constexpr ImU32 kU32InkPrimary   = IM_COL32(232, 234, 239, 255);
inline constexpr ImU32 kU32InkSecondary = IM_COL32(156, 163, 175, 255);
inline constexpr ImU32 kU32InkMuted     = IM_COL32(94, 101, 112, 255);
inline constexpr ImU32 kU32AccentRange  = IM_COL32(194, 65, 45, 255);
inline constexpr ImU32 kU32AccentHover  = IM_COL32(212, 81, 61, 255);
inline constexpr ImU32 kU32AccentSubtle = IM_COL32(194, 65, 45, 46);
inline constexpr ImU32 kU32StateLive    = IM_COL32(110, 158, 117, 255);
inline constexpr ImU32 kU32StateWarn    = IM_COL32(194, 155, 87, 255);
} // namespace Palette

// Apply the ShutterSix Rangefinder theme to an ImGuiStyle instance.
void ApplyRangefinderStyle(ImGuiStyle& style) noexcept;

// Draw a flat matte hairline status chip (optional 5px static dot, zero glow/pulse).
// Advances ImGui cursor horizontally by chip width + spacing when sameLine == true.
void DrawStatusChip(const char* text,
                    ImU32 textColor,
                    bool hasDot,
                    ImU32 dotColor,
                    float scale = 1.0f);

// Quiet sentence-case section header with a single 1px structural hairline below.
void DrawSectionHeader(const char* title, float scale = 1.0f);

// 9-stop horizontal 35mm focal-length rail (12/16/24/35/50/85/135/300/600 mm).
// Returns true if the user clicked a stop and updated focalMm/vFovDeg.
bool DrawFocalStopRail(float& focalMm, float& vFovDeg, float width, float scale = 1.0f);

// Right-aligned tabular label/value readout row (for camera telemetry).
void DrawKeyValueRow(const char* label, const char* value, ImU32 valueColor = Palette::kU32InkPrimary);

// Primary Rangefinder button with crisp 1px accent border (no neon fill or glow).
bool AccentButton(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));

// Subtle hairline segmented toggle button (used for compact boolean toggles / presets).
bool ToggleChip(const char* label, bool active, const ImVec2& size = ImVec2(0.0f, 0.0f));

// Two clicks: the first one shows `ask`, the second one within 5 s returns true. A click elsewhere cancels.
bool ConfirmButton(const char* id, const char* label, const char* ask, const ImVec2& size);

// One thing in a list.
struct ListRow {
    std::string name;
    int on = -1;           // 1 = on, 0 = off, -1 = no switch
    bool removable = true; // false = no delete button
};

// The row whose name, switch or delete button was clicked, -1 = none.
struct ListClick {
    int select = -1;
    int toggle = -1;
    int remove = -1;
};

// One row for each thing, 6 in sight, then it scrolls. Rows with the same name get a number. `empty` says how to add.
ListClick DrawList(const char* id, const std::vector<ListRow>& rows, int selected, const char* empty, float scale);

} // namespace s6::ui
