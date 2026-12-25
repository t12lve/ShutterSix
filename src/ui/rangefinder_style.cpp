// SPDX-License-Identifier: GPL-3.0-or-later
#include "rangefinder_style.h"

#include "../optics/focal_math.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace s6::ui {

void ApplyRangefinderStyle(ImGuiStyle& s) noexcept {
    // Machined flat camera-body geometry, 1px structural hairlines, nested radii
    s.WindowRounding    = 4.0f;
    s.ChildRounding     = 3.0f;
    s.FrameRounding     = 2.0f;
    s.PopupRounding     = 3.0f;
    s.ScrollbarRounding = 2.0f;
    s.GrabRounding      = 2.0f;
    s.TabRounding       = 2.0f;

    s.WindowBorderSize  = 1.0f;
    s.ChildBorderSize   = 1.0f;
    s.FrameBorderSize   = 1.0f;
    s.PopupBorderSize   = 1.0f;
    s.TabBorderSize     = 0.0f;

    s.WindowPadding     = ImVec2(14.0f, 12.0f);
    s.FramePadding      = ImVec2(8.0f, 5.0f);
    s.ItemSpacing       = ImVec2(8.0f, 6.0f);
    s.ItemInnerSpacing  = ImVec2(6.0f, 4.0f);
    s.ScrollbarSize     = 7.0f;
    s.GrabMinSize       = 8.0f;
    s.IndentSpacing     = 12.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_Text]                 = Palette::kInkPrimary;
    c[ImGuiCol_TextDisabled]         = Palette::kInkMuted;
    c[ImGuiCol_WindowBg]             = Palette::kBgDrawer;
    c[ImGuiCol_ChildBg]              = ImVec4(Palette::kBgVoid.x, Palette::kBgVoid.y, Palette::kBgVoid.z, 0.55f);
    c[ImGuiCol_PopupBg]              = ImVec4(Palette::kBgDrawer.x, Palette::kBgDrawer.y, Palette::kBgDrawer.z, 0.98f);
    c[ImGuiCol_Border]               = Palette::kBorderHair;
    c[ImGuiCol_BorderShadow]         = ImVec4(0.0f, 0.0f, 0.0f, 0.0f); // zero shadow/glow

    c[ImGuiCol_FrameBg]              = Palette::kBgVoid;
    c[ImGuiCol_FrameBgHovered]       = Palette::kBgHover;
    c[ImGuiCol_FrameBgActive]        = Palette::kBgActive;

    c[ImGuiCol_TitleBg]              = Palette::kBgDrawer;
    c[ImGuiCol_TitleBgActive]        = Palette::kBgDrawer;
    c[ImGuiCol_TitleBgCollapsed]     = ImVec4(Palette::kBgDrawer.x, Palette::kBgDrawer.y, Palette::kBgDrawer.z, 0.85f);

    c[ImGuiCol_MenuBarBg]            = Palette::kBgVoid;
    c[ImGuiCol_ScrollbarBg]          = ImVec4(Palette::kBgVoid.x, Palette::kBgVoid.y, Palette::kBgVoid.z, 0.40f);
    c[ImGuiCol_ScrollbarGrab]        = ImVec4(1.0f, 1.0f, 1.0f, 0.16f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(1.0f, 1.0f, 1.0f, 0.28f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(Palette::kAccentRange.x, Palette::kAccentRange.y, Palette::kAccentRange.z, 0.72f);

    c[ImGuiCol_CheckMark]            = Palette::kInkPrimary;
    c[ImGuiCol_SliderGrab]           = ImVec4(Palette::kInkSecondary.x, Palette::kInkSecondary.y, Palette::kInkSecondary.z, 0.88f);
    c[ImGuiCol_SliderGrabActive]     = Palette::kAccentRange;

    c[ImGuiCol_Button]               = Palette::kBgSurface;
    c[ImGuiCol_ButtonHovered]        = Palette::kBgHover;
    c[ImGuiCol_ButtonActive]         = Palette::kBgActive;

    c[ImGuiCol_Header]               = ImVec4(Palette::kBgSurface.x, Palette::kBgSurface.y, Palette::kBgSurface.z, 0.82f);
    c[ImGuiCol_HeaderHovered]        = Palette::kBgHover;
    c[ImGuiCol_HeaderActive]         = Palette::kAccentSubtle;

    c[ImGuiCol_Separator]            = Palette::kBorderHair;
    c[ImGuiCol_SeparatorHovered]     = Palette::kBorderFocus;
    c[ImGuiCol_SeparatorActive]      = Palette::kAccentRange;

    c[ImGuiCol_ResizeGrip]           = ImVec4(1.0f, 1.0f, 1.0f, 0.08f);
    c[ImGuiCol_ResizeGripHovered]    = ImVec4(1.0f, 1.0f, 1.0f, 0.18f);
    c[ImGuiCol_ResizeGripActive]     = Palette::kAccentRange;

    c[ImGuiCol_Tab]                  = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TabHovered]           = Palette::kBgHover;
    c[ImGuiCol_TabSelected]          = Palette::kBgSurface;
    c[ImGuiCol_TabDimmed]            = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    c[ImGuiCol_TabDimmedSelected]    = Palette::kBgSurface;
}

void DrawStatusChip(const char* text,
                    ImU32 textColor,
                    bool hasDot,
                    ImU32 dotColor,
                    float scale) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = std::max(10.0f, ImGui::GetFontSize() * 0.84f);
    const float padX = std::round(7.0f * scale);
    const float padY = std::round(3.0f * scale);
    const float dotR = std::max(2.0f, 2.5f * scale);
    const float dotGap = hasDot ? std::round(5.0f * scale) : 0.0f;
    const float dotBlock = hasDot ? (dotR * 2.0f + dotGap) : 0.0f;

    const ImVec2 textSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
    const float w = std::round(padX * 2.0f + dotBlock + textSz.x);
    const float h = std::round(textSz.y + padY * 2.0f);

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + w, p0.y + h);

    dl->AddRectFilled(p0, p1, Palette::kU32BgVoid, 2.0f * scale);
    dl->AddRect(p0, p1, Palette::kU32BorderHair, 2.0f * scale, 0, 1.0f);

    float tx = p0.x + padX;
    if (hasDot) {
        const ImVec2 center(tx + dotR, p0.y + h * 0.5f);
        dl->AddCircleFilled(center, dotR, dotColor, 12);
        tx += dotBlock;
    }
    dl->AddText(font, fontSize, ImVec2(tx, p0.y + (h - textSz.y) * 0.5f), textColor, text);
    ImGui::Dummy(ImVec2(w, h));
}

void DrawSectionHeader(const char* title, float scale) {
    ImGui::Dummy(ImVec2(0.0f, std::round(5.0f * scale)));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = std::max(11.0f, ImGui::GetFontSize() * 0.90f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 textSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, title);

    dl->AddText(font, fontSize, p0, Palette::kU32InkSecondary, title);
    const float lineY = std::round(p0.y + textSz.y + 3.0f * scale);
    dl->AddLine(ImVec2(p0.x, lineY), ImVec2(p0.x + w, lineY), Palette::kU32BorderHair, 1.0f);
    ImGui::Dummy(ImVec2(w, textSz.y + std::round(7.0f * scale)));
}

bool DrawFocalStopRail(float& focalMm, float& vFovDeg, float width, float scale) {
    constexpr auto& stops = s6::optics::kFocalStops;
    constexpr int kCount = static_cast<int>(stops.size());
    const float railW = std::max(180.0f, width);
    const float railH = std::round(26.0f * scale);
    const float cellW = railW / static_cast<float>(kCount);
    const float fontSize = std::max(10.0f, ImGui::GetFontSize() * 0.80f);
    const float rounding = 2.0f * scale;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 railMax(origin.x + railW, origin.y + railH);

    // Outer recessed fill
    dl->AddRectFilled(origin, railMax, Palette::kU32BgVoid, rounding);

    bool changed = false;
    for (int i = 0; i < kCount; ++i) {
        const float stopMm = stops[static_cast<std::size_t>(i)];
        const bool isActive = std::fabs(focalMm - stopMm) <= 0.5f;

        const float x0 = origin.x + std::round(cellW * static_cast<float>(i));
        const float x1 = (i == kCount - 1) ? railMax.x : (origin.x + std::round(cellW * static_cast<float>(i + 1)));
        const ImVec2 cMin(x0, origin.y);
        const ImVec2 cMax(x1, railMax.y);

        ImGui::SetCursorScreenPos(cMin);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##stop", ImVec2(x1 - x0, railH))) {
            focalMm = stopMm;
            vFovDeg = s6::optics::FocalMmToVFovDeg(stopMm);
            changed = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (isActive) {
            dl->AddRectFilled(cMin, cMax, Palette::kU32AccentSubtle, 0.0f);
            // 2px matte Leica-red bottom tick (no neon glow)
            dl->AddRectFilled(ImVec2(cMin.x + 1.0f, cMax.y - std::max(2.0f, 2.0f * scale)), cMax, Palette::kU32AccentRange);
        } else if (hovered) {
            dl->AddRectFilled(cMin, cMax, Palette::kU32BgHover, 0.0f);
        }

        if (i > 0) {
            dl->AddLine(ImVec2(cMin.x, cMin.y + 3.0f), ImVec2(cMin.x, cMax.y - 3.0f), Palette::kU32BorderHair, 1.0f);
        }

        char lbl[12]{};
        std::snprintf(lbl, sizeof(lbl), "%.0f", stopMm);
        const ImVec2 tSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, lbl);
        const ImVec2 tPos(cMin.x + (x1 - x0 - tSz.x) * 0.5f, cMin.y + (railH - tSz.y) * 0.5f - (isActive ? 1.0f : 0.0f));
        dl->AddText(font, fontSize, tPos,
                    isActive ? Palette::kU32InkPrimary : (hovered ? Palette::kU32InkPrimary : Palette::kU32InkSecondary),
                    lbl);
    }

    // Crisp 1px outer hairline border
    dl->AddRect(origin, railMax, Palette::kU32BorderHair, rounding, 0, 1.0f);

    // Restore cursor below the rail
    ImGui::SetCursorScreenPos(ImVec2(origin.x, railMax.y + ImGui::GetStyle().ItemSpacing.y));
    return changed;
}

void DrawKeyValueRow(const char* label, const char* value, ImU32 valueColor) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = ImGui::GetFontSize();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 vSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, value);
    const ImVec2 lSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);

    dl->AddText(font, fontSize, p0, Palette::kU32InkSecondary, label);
    dl->AddText(font, fontSize, ImVec2(p0.x + w - vSz.x, p0.y), valueColor, value);
    ImGui::Dummy(ImVec2(w, std::max(lSz.y, vSz.y)));
}

bool AccentButton(const char* label, const ImVec2& size) {
    ImGui::PushStyleColor(ImGuiCol_Button, Palette::kAccentSubtle);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(Palette::kAccentRange.x, Palette::kAccentRange.y, Palette::kAccentRange.z, 0.30f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::kAccentRange);
    ImGui::PushStyleColor(ImGuiCol_Border, Palette::kAccentRange);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool ToggleChip(const char* label, bool active, const ImVec2& size) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, Palette::kAccentSubtle);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(Palette::kAccentRange.x, Palette::kAccentRange.y, Palette::kAccentRange.z, 0.28f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::kAccentRange);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(Palette::kAccentRange.x, Palette::kAccentRange.y, Palette::kAccentRange.z, 0.75f));
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkPrimary);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, Palette::kBgVoid);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Palette::kBgHover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::kBgActive);
        ImGui::PushStyleColor(ImGuiCol_Border, Palette::kBorderHair);
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkSecondary);
    }
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return pressed;
}

bool ConfirmButton(const char* id, const char* label, const char* ask, const ImVec2& size) {
    constexpr float kConfirmSeconds = 5.0f;
    ImGui::PushID(id);
    // Time cancels too: the arm outlives a closed drawer.
    float* armedAt = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("armed"), -1.0f);
    const float now = static_cast<float>(ImGui::GetTime());
    const bool armed = *armedAt >= 0.0f && now - *armedAt < kConfirmSeconds;
    bool confirmed = false;
    char text[64]{};
    std::snprintf(text, sizeof(text), "%s###confirm", armed ? ask : label);
    if (ImGui::Button(text, size)) {
        confirmed = armed;
        *armedAt = armed ? -1.0f : now;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsItemHovered()) {
        *armedAt = -1.0f;
    }
    ImGui::PopID();
    return confirmed;
}

ListClick DrawList(const char* id, const std::vector<ListRow>& rows, int selected, const char* empty, float scale) {
    constexpr int kVisibleRows = 6;
    ListClick click;
    const int count = static_cast<int>(rows.size());
    if (count == 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        ImGui::TextWrapped("%s", empty);
        ImGui::PopStyleColor();
        return click;
    }

    const float rowH = ImGui::GetFrameHeight();
    const float gap = std::round(4.0f * scale);
    const float switchW = std::round(38.0f * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, std::round(2.0f * scale)));
    const int inSight = std::min(count, kVisibleRows);
    const float height = rowH * static_cast<float>(inSight) + ImGui::GetStyle().ItemSpacing.y * static_cast<float>(inSight - 1);
    if (ImGui::BeginChild(id, ImVec2(0.0f, height), ImGuiChildFlags_NavFlattened)) {
        // A selection that the code changed, such as a new element, comes into sight.
        int* shown = ImGui::GetStateStorage()->GetIntRef(ImGui::GetID("shown"), -1);
        for (int i = 0; i < count; ++i) {
            const ListRow& row = rows[static_cast<std::size_t>(i)];
            const int before = static_cast<int>(std::count_if(rows.begin(), rows.begin() + i,
                                                              [&](const ListRow& r) { return r.name == row.name; }));
            std::string label = row.name;
            if (before > 0) {
                const bool digit = !label.empty() && label.back() >= '0' && label.back() <= '9';
                label += digit ? " (" + std::to_string(before + 1) + ")" : " " + std::to_string(before + 1);
            }

            ImGui::PushID(i);
            const float buttons = (row.on >= 0 ? switchW + gap : 0.0f) + (row.removable ? rowH + gap : 0.0f);
            const float nameW = ImGui::GetContentRegionAvail().x - buttons;
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
            ImGui::PushStyleColor(ImGuiCol_Text, row.on == 0 ? Palette::kInkMuted : Palette::kInkPrimary);
            // The "###" keeps the id when the name changes, as from "(loading)".
            if (ImGui::Selectable(("  " + label + "###name").c_str(), i == selected, ImGuiSelectableFlags_None,
                                  ImVec2(nameW, rowH))) {
                click.select = i;
            }
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            if (i == selected) {
                if (*shown != selected && !ImGui::IsItemVisible()) ImGui::SetScrollHereY();
                ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + std::max(2.0f, 2.0f * scale), p0.y + rowH),
                                                          Palette::kU32AccentRange);
            }
            if (row.on >= 0) {
                ImGui::SameLine();
                if (ToggleChip(row.on != 0 ? "On###switch" : "Off###switch", row.on != 0, ImVec2(switchW, rowH))) {
                    click.toggle = i;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turn %s %s", label.c_str(), row.on != 0 ? "off" : "on");
            }
            if (row.removable) {
                ImGui::SameLine();
                if (ImGui::Button("X###delete", ImVec2(rowH, rowH))) click.remove = i;
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delete %s", label.c_str());
            }
            ImGui::PopID();
        }
        *shown = selected;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    return click;
}

} // namespace s6::ui
