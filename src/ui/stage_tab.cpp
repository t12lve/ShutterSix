// SPDX-License-Identifier: GPL-3.0-or-later
#include "stage_tab.h"

#include "rangefinder_style.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace s6::ui {

namespace {

constexpr float kStepM = 0.25f;
constexpr float kTurnDeg = 15.0f;
constexpr float kConfirmSeconds = 5.0f;

const s6::stage::Preset& PresetOf(int preset) {
    const auto presets = s6::stage::Presets();
    return presets[preset >= 0 && preset < static_cast<int>(presets.size()) ? static_cast<std::size_t>(preset) : 0u];
}

void MutedText(const char* text) {
    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("%s", text);
    ImGui::PopStyleColor();
}

// Presets: a studio is a saved scene, of which only the walls and the lights are loaded here.
void SavedStudios(const RangefinderViewModel& vm, const RangefinderCallbacks& cb, RangefinderUiState& state, float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float saveW = std::round(54.0f * scale);
    DrawSectionHeader("Saved Studios", scale);
    ImGui::SetNextItemWidth(availW - saveW - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##new_studio", "Studio name", state.newStudioName, sizeof(state.newStudioName));
    ImGui::SameLine();
    const int count = static_cast<int>(vm.sceneNames.size());
    if (ImGui::Button("Save", ImVec2(saveW, 0.0f)) && cb.onSceneSave) {
        cb.onSceneSave(state.newStudioName);
        state.selectedScene = count; // the new one
        state.sceneToDelete = -1;
    }
    if (count == 0) {
        MutedText("Save the walls and the lights once, load them anywhere.");
        return;
    }
    const int selected = std::clamp(state.selectedScene, 0, count - 1);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##studio_sel", vm.sceneNames[static_cast<std::size_t>(selected)].c_str(),
                          ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(vm.sceneNames[static_cast<std::size_t>(i)].c_str(), i == selected)) {
                state.selectedScene = i;
                state.sceneToDelete = -1;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::Button("Load Studio Here", ImVec2(availW, 0.0f)) && cb.onStudioLoad) cb.onStudioLoad(selected);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Puts only the walls and the lights around your character. They replace the current ones.\n"
                          "The Scene tab also loads the camera, the sky, the look and the cast, and deletes.");
    }
}

bool Slider(const char* id, float& value, float lo, float hi, const char* format, ImGuiSliderFlags flags = 0) {
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    return ImGui::SliderFloat(id, &value, lo, hi, format, flags | ImGuiSliderFlags_AlwaysClamp);
}

// The stage keeps [0..1], the slider shows percent. Written back only on a change, not each frame.
void PercentSlider(const char* id, float& value, const char* format) {
    float percent = value * 100.0f;
    if (Slider(id, percent, 0.0f, 100.0f, format)) value = percent / 100.0f;
}

} // namespace

void RenderStageTab(RangefinderViewModel& vm, const RangefinderCallbacks& cb, RangefinderUiState& state, float scale) {
    using s6::stage::Op;
    const float availW = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float halfW = (availW - gap) * 0.5f;
    const float quarterW = (availW - 3.0f * gap) * 0.25f;

    const int count = std::clamp(vm.stage.count, 0, s6::stage::kMaxElements);
    if (state.stagePickNew && count > state.stageCountSeen) {
        state.stageElement = count - 1;
        state.stagePickNew = false;
    }
    state.stageCountSeen = count;
    state.stageElement = std::clamp(state.stageElement, 0, (std::max)(count - 1, 0));
    const int castCount = static_cast<int>(vm.cast.size());
    if (state.stageAround >= castCount || state.stageAround < s6::stage::kAroundVehicle) {
        state.stageAround = s6::stage::kAroundCharacter;
    }
    const int presetCount = static_cast<int>(s6::stage::Presets().size());
    state.stagePreset = std::clamp(state.stagePreset, 0, presetCount - 1);

    const auto send = [&](Op op, float right = 0.0f, float away = 0.0f, float up = 0.0f, float turnDeg = 0.0f) {
        if (!cb.onStage) return;
        s6::stage::Request request{};
        request.op = op;
        request.index = state.stageElement;
        request.value = state.stagePreset;
        request.around = state.stageAround;
        request.move[0] = right;
        request.move[1] = away;
        request.move[2] = up;
        request.move[3] = turnDeg;
        cb.onStage(request);
    };

    DrawSectionHeader("Stage", scale);
    ImGui::Checkbox("Show Stage", &vm.stage.visible);
    ImGui::SameLine(availW * 0.52f);
    ImGui::Checkbox("Dark World", &vm.stage.darkWorld);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Holds the game at midnight while the stage is on screen, so that the sun does not light it.\n"
                          "Your hour comes back afterwards.");
    }

    const float addW = std::round(54.0f * scale);
    ImGui::SetNextItemWidth(availW - addW - gap);
    if (ImGui::BeginCombo("##stage_preset", PresetOf(state.stagePreset).label, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < presetCount; ++i) {
            if (ImGui::Selectable(PresetOf(i).label, i == state.stagePreset)) state.stagePreset = i;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(count >= s6::stage::kMaxElements);
    if (ImGui::Button("Add", ImVec2(addW, 0.0f))) {
        state.stagePickNew = true;
        send(Op::Add);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        const bool full = count >= s6::stage::kMaxElements;
        ImGui::SetTooltip("%s", full ? "8 elements at most." : "Adds the element around the choice below.");
    }

    const auto aroundName = [&](int i) {
        if (i == s6::stage::kAroundVehicle) return "Vehicle";
        return i < 0 ? "Character" : vm.cast[static_cast<std::size_t>(i)].name.c_str();
    };
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Around");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##stage_around", aroundName(state.stageAround))) {
        const auto entry = [&](int i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(aroundName(i), i == state.stageAround)) state.stageAround = i;
            ImGui::PopID();
        };
        for (int i = s6::stage::kAroundCharacter; i < castCount; ++i) entry(i);
        entry(s6::stage::kAroundVehicle);
        ImGui::EndCombo();
    }

    if (count == 0) {
        MutedText("No element yet.");
    } else {
        const auto elementName = [&](int i, char (&text)[48]) {
            const int preset = vm.stage.elements[static_cast<std::size_t>(i)].preset;
            std::snprintf(text, sizeof(text), "%d. %s", i + 1, PresetOf(preset).label);
            return text;
        };
        char name[48]{};
        ImGui::SetNextItemWidth(availW);
        if (ImGui::BeginCombo("##stage_element", elementName(state.stageElement, name), ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < count; ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(elementName(i, name), i == state.stageElement)) state.stageElement = i;
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }

        s6::stage::Element& e = vm.stage.elements[static_cast<std::size_t>(state.stageElement)];
        const s6::stage::Shape shape = PresetOf(e.preset).shape;
        ImGui::Checkbox("On / Off", &e.enabled);
        if (ImGui::Button("Fit Around", ImVec2(halfW, 0.0f))) send(Op::Around);
        ImGui::SameLine();
        if (ImGui::Button("Line Up with Camera", ImVec2(halfW, 0.0f))) send(Op::LineUp);
        if (ImGui::Button("Left", ImVec2(quarterW, 0.0f))) send(Op::Nudge, -kStepM);
        ImGui::SameLine();
        if (ImGui::Button("Right", ImVec2(quarterW, 0.0f))) send(Op::Nudge, kStepM);
        ImGui::SameLine();
        if (ImGui::Button("Closer", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, -kStepM);
        ImGui::SameLine();
        if (ImGui::Button("Away", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, kStepM);
        if (ImGui::Button("Down", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, 0.0f, -kStepM);
        ImGui::SameLine();
        if (ImGui::Button("Up", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, 0.0f, kStepM);
        ImGui::SameLine();
        if (ImGui::Button("Turn -15", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, 0.0f, 0.0f, -kTurnDeg);
        ImGui::SameLine();
        if (ImGui::Button("Turn +15", ImVec2(quarterW, 0.0f))) send(Op::Nudge, 0.0f, 0.0f, 0.0f, kTurnDeg);

        using s6::stage::Shape;
        const bool real = s6::stage::IsRoom(shape);
        const bool mask = s6::stage::IsMask(shape);
        const bool tubes = shape == Shape::LightTubes;
        const bool lamps = real || mask || tubes || shape == Shape::Backlight; // only the colour of its light can change
        const float kMin = real ? s6::stage::kMinRealBoxM : s6::stage::kMinSizeM;
        const float kMax = real ? s6::stage::kMaxRealBoxM : s6::stage::kMaxSizeM;
        const bool panel = s6::stage::IsLedPanel(shape);
        if (!tubes) {
            Slider("##stage_width", e.size[0], kMin, panel ? s6::stage::kMaxLedPanelM : mask ? s6::stage::kMaxMaskM : kMax,
                   shape == Shape::Backlight ? "Lamps %.2f m Apart" : "Width %.2f m",
                   ImGuiSliderFlags_Logarithmic);
        }
        if (real || (s6::stage::IsDrawn(shape) && shape != Shape::Wall)) {
            Slider("##stage_depth", e.size[1], kMin, kMax, "Depth %.2f m", ImGuiSliderFlags_Logarithmic);
        }
        if (mask) {
            Slider("##stage_lamp", e.size[1], kMin, 10.0f, "Lamp %.2f m Behind", ImGuiSliderFlags_Logarithmic);
            Slider("##stage_tilt", e.tiltDeg, -90.0f, 90.0f, "Tilt %.0f deg");
        }
        Slider("##stage_height", e.size[2], kMin, kMax, panel || mask ? "Middle %.2f m Up" : "Height %.2f m",
               ImGuiSliderFlags_Logarithmic);

        if (shape == Shape::ObsidianBox) {
            MutedText("Absolute black walls: they block the light of the world and no lamp can light them. Add a Backlight "
                      "or your lights (Rig tab), and keep the camera inside.");
        } else if (real) {
            MutedText("Real concrete walls: they block the light of the world. Put your lights inside (Rig tab) and keep "
                      "the camera inside.");
        } else if (s6::stage::IsLitWall(shape)) {
            MutedText("Real panels in the game: no flicker on faces and hair. Two LED Walls share one colour, a Light Wall "
                      "next to them has its own. By day, raise Brightness to 100 % or turn Dark World on.");
        } else if (tubes) {
            MutedText("A real lamp of the game: its tubes light the scene and make real shadows. Each one has its own colour. "
                      "To light the face, put it beside the camera and turn it around.");
        } else if (panel) {
            MutedText("One real panel of the game: no flicker on faces and hair. Each kind has its own colour, so two LED Rings "
                      "share one. In the dark the panel shows, and its Light On lights the scene.");
        } else if (shape == Shape::Backlight) {
            MutedText("Two lamps behind the subject. Nothing shows in the picture but their light.");
        } else if (mask) {
            MutedText("A real object of the game that cuts the light into shadows, with its own lamp behind it. Line Up with "
                      "Camera: the light comes from where the camera is. Turn its light off to put the object in front of "
                      "your own lamps: Rig lights with Cast Shadows.");
        }
        DrawSectionHeader(lamps ? "Light Colour" : "Surface", scale);
        Slider("##stage_hue", e.hue, 0.0f, 359.0f, "Hue %.0f");
        PercentSlider("##stage_saturation", e.saturation, "Saturation %.0f %%");
        if (!lamps) PercentSlider("##stage_brightness", e.brightness, "Brightness %.0f %%");
        ImVec4 preview(0.0f, 0.0f, 0.0f, 1.0f);
        ImGui::ColorConvertHSVtoRGB(e.hue / 360.0f, e.saturation, lamps ? 1.0f : e.brightness, preview.x, preview.y, preview.z);
        ImGui::ColorButton("##stage_colour", preview, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
                           ImVec2(availW, std::round(14.0f * scale)));

        DrawSectionHeader("Light", scale);
        ImGui::Checkbox("Light On / Off", &e.lightOn);
        ImGui::BeginDisabled(!e.lightOn);
        Slider("##stage_intensity", e.intensity, 0.0f, s6::stage::kMaxIntensity, "Intensity %.1f", ImGuiSliderFlags_Logarithmic);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("At night: 500 is dim, 5 000 lights a face, 20 000 and more is a hard backlight.\n"
                              "A drawn surface gets no brighter above 20, only its light does.");
        }
        if (!tubes) Slider("##stage_range", e.range, 1.0f, 50.0f, "Range %.1f m");
        ImGui::EndDisabled();

        ImGui::Dummy(ImVec2(0.0f, std::round(5.0f * scale)));
        if (ImGui::Button("Restore Default", ImVec2(halfW, 0.0f))) send(Op::Restore);
        ImGui::SameLine();
        if (ImGui::Button("Delete", ImVec2(halfW, 0.0f))) send(Op::Remove);

        // The second click confirms. Any click elsewhere cancels, and so does time: the arm outlives a closed drawer.
        float* armedAt = ImGui::GetStateStorage()->GetFloatRef(ImGui::GetID("stage_clear_armed"), -1.0f);
        const float now = static_cast<float>(ImGui::GetTime());
        const bool armed = *armedAt >= 0.0f && now - *armedAt < kConfirmSeconds;
        if (ImGui::Button(armed ? "Clear for Good?###stage_clear" : "Clear Stage###stage_clear", ImVec2(availW, 0.0f))) {
            if (armed) {
                send(Op::Clear);
                state.stageElement = 0;
            }
            *armedAt = armed ? -1.0f : now;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsItemHovered()) {
            *armedAt = -1.0f;
        }
    }

    SavedStudios(vm, cb, state, scale);
    MutedText("Real Box, Obsidian Box, the lit walls, the LED panels, the Light Tubes and the Shadow elements are objects of the game. The other shapes are drawn "
              "over the picture and cover the game's menus. Show Stage also has a key (Keys tab).");
}

} // namespace s6::ui
