// SPDX-License-Identifier: GPL-3.0-or-later
#include "stage_tab.h"

#include "rangefinder_style.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace s6::ui {

namespace {

constexpr float kStepM = 0.25f;
constexpr float kTurnDeg = 15.0f;

constexpr const char* kLightAttachModes[] = {
    "World", "Camera Relative", "Subject Relative"
};

// The Add list, by preset id. obsidian_box is the same as black_box: scenes and MCP still load it, the list does not offer it.
struct PresetGroup {
    const char* name;
    const char* ids[6];
};
constexpr PresetGroup kPresetGroups[] = {
    { "Rooms", { "black_box", "real_box", "colour_box", "tunnel", "cylinder", "dome" } },
    { "Walls", { "plain_wall", "led_wall", "light_wall", "studio_cove" } },
    { "Lights", { "backlight", "led_rectangle", "led_square", "led_ring", "light_tubes" } },
    { "Shadows", { "shadow_blinds", "shadow_window", "shadow_leaves" } },
};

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
                          "The World tab also loads the camera, the sky, the look and the cast, and deletes.");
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

void StudioLights(RangefinderViewModel& vm, const RangefinderCallbacks& cb, RangefinderUiState& state, float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;

    DrawSectionHeader("Studio Lights", scale);
    if (ImGui::Button("+ Point", ImVec2(halfW, 0.0f)) && cb.onLightAdd && !state.lightRemoval.Pending()) cb.onLightAdd(0);
    ImGui::SameLine();
    if (ImGui::Button("+ Spot", ImVec2(halfW, 0.0f)) && cb.onLightAdd && !state.lightRemoval.Pending()) cb.onLightAdd(1);

    const int count = static_cast<int>(vm.lightNames.size());
    std::vector<ListRow> rows;
    for (int i = 0; i < count; ++i) {
        const bool on = i < static_cast<int>(vm.lightOn.size()) && vm.lightOn[static_cast<std::size_t>(i)] != 0;
        rows.push_back({ vm.lightNames[static_cast<std::size_t>(i)], on ? 1 : 0 });
    }
    const ListClick click = DrawList("##lights", rows, vm.selectedLightIndex, "No light yet: press + Point or + Spot.", scale);
    if (!state.lightRemoval.Pending()) { // else the numbers are about to move
        if (click.select >= 0) vm.selectedLightIndex = click.select;
        if (click.toggle >= 0 && click.toggle < static_cast<int>(vm.lightOn.size())) {
            vm.lightOn[static_cast<std::size_t>(click.toggle)] ^= 1;
        }
        if (click.remove >= 0 && cb.onLightDelete) {
            state.lightRemoval = { click.remove, count, vm.selectedLightIndex, ImGui::GetTime() + 1.0 };
            cb.onLightDelete(click.remove);
        }
    }

    if (vm.selectedLightIndex >= 0 && vm.selectedLightIndex < count) {
        ImGui::SetNextItemWidth(availW);
        ImGui::Combo("Attach", &vm.lightAttachMode, kLightAttachModes, IM_ARRAYSIZE(kLightAttachModes));
        ImGui::Checkbox("Use Kelvin", &vm.lightUseKelvin);
        if (vm.lightUseKelvin) {
            ImGui::SetNextItemWidth(availW);
            ImGui::SliderFloat("##kelvin", &vm.lightKelvin, 1800.0f, 12000.0f, "Temp %.0f K");
        } else {
            ImGui::SetNextItemWidth(availW);
            ImGui::ColorEdit3("Color", vm.lightRgb, ImGuiColorEditFlags_NoInputs);
        }
        ImGui::SetNextItemWidth(availW);
        ImGui::SliderFloat("##l_int", &vm.lightIntensity, 0.0f, s6::lights::kMaxIntensity, "Intensity %.1f",
                           ImGuiSliderFlags_Logarithmic);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("At night: 500 is dim, 5 000 lights a face, 20 000 and more is a hard backlight.\nCtrl + click to type a value.");
        }
        ImGui::SetNextItemWidth(availW);
        ImGui::SliderFloat("##l_rng", &vm.lightRange, 0.5f, 80.0f, "Range %.1f m");
        if (vm.lightType == 1) {
            ImGui::SetNextItemWidth(halfW);
            ImGui::SliderFloat("##l_in", &vm.lightInnerConeDeg, 1.0f, 80.0f, "Inner %.0f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(halfW);
            ImGui::SliderFloat("##l_out", &vm.lightOuterConeDeg, 5.0f, 120.0f, "Outer %.0f");
        }
        ImGui::Checkbox("Cast Shadows", &vm.lightCastShadows);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("People and objects stop the light.\nA spot gets a true beam, darker close to the subject: set its intensity again.");
        }
    }
    if (ImGui::Button("Save Rig", ImVec2(halfW, 0.0f)) && cb.onLightSaveRig) cb.onLightSaveRig();
    ImGui::SameLine();
    if (ImGui::Button("Load Rig", ImVec2(halfW, 0.0f)) && cb.onLightLoadRig) cb.onLightLoadRig();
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
        // While a deleted row is still on screen the number of the selected element is about to move.
        if (!cb.onStage || state.elementRemoval.Pending()) return;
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
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hides or shows all the elements. It also has a key (Keys tab).");
    ImGui::SameLine(availW * 0.52f);
    ImGui::Checkbox("Dark World", &vm.stage.darkWorld);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Holds the game at midnight while the stage is on screen, so that the sun does not light it.\n"
                          "Your hour comes back afterwards. A closed room or volume turns it on, and off when you delete it.");
    }

    const float addW = std::round(54.0f * scale);
    ImGui::SetNextItemWidth(availW - addW - gap);
    if (ImGui::BeginCombo("##stage_preset", PresetOf(state.stagePreset).label, ImGuiComboFlags_HeightLargest)) {
        for (const PresetGroup& group : kPresetGroups) {
            ImGui::SeparatorText(group.name);
            for (const char* id : group.ids) {
                if (id == nullptr) break;
                const int i = s6::stage::PresetFromId(id);
                if (i >= 0 && ImGui::Selectable(PresetOf(i).label, i == state.stagePreset)) state.stagePreset = i;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(count >= s6::stage::kMaxElements);
    if (ImGui::Button("Add", ImVec2(addW, 0.0f))) {
        state.stagePickNew = !state.elementRemoval.Pending(); // the request is dropped while a delete waits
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

    std::vector<ListRow> rows;
    for (int i = 0; i < count; ++i) {
        const s6::stage::Element& element = vm.stage.elements[static_cast<std::size_t>(i)];
        rows.push_back({ PresetOf(element.preset).label, element.enabled ? 1 : 0 });
    }
    const ListClick click = DrawList("##elements", rows, state.stageElement, "No element yet: pick one above and press Add.", scale);
    if (!state.elementRemoval.Pending()) { // else the numbers are about to move
        if (click.select >= 0) state.stageElement = click.select;
        if (click.toggle >= 0) {
            bool& enabled = vm.stage.elements[static_cast<std::size_t>(click.toggle)].enabled;
            enabled = !enabled;
        }
        if (click.remove >= 0 && cb.onStage) {
            state.elementRemoval = { click.remove, count, state.stageElement, ImGui::GetTime() + 1.0 };
            s6::stage::Request request{};
            request.op = Op::Remove;
            request.index = click.remove;
            cb.onStage(request);
        }
    }

    if (count > 0) {
        s6::stage::Element& e = vm.stage.elements[static_cast<std::size_t>(state.stageElement)];
        const s6::stage::Shape shape = PresetOf(e.preset).shape;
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
        if (real || (shape >= Shape::Cove && shape <= Shape::Dome)) {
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
                      "or a studio light. From outside you see in, but the open side lets light in.");
        } else if (real) {
            MutedText("Real concrete walls: they block the light of the world. Put your lights inside. From outside you see "
                      "in, but the open side lets light in.");
        } else if (shape == Shape::LedWall) {
            MutedText("Real LED panels of the game. All LED Walls take the colour of the first one in the list. By day, raise "
                      "Brightness to 100 % or turn Dark World on.");
        } else if (s6::stage::IsLitWall(shape) || (shape >= Shape::Cove && shape <= Shape::Dome)) {
            MutedText("Real sheets of light of the game. Plain Wall, Light Wall, Studio Cove, Colour Box, Tunnel, Cylinder and "
                      "Dome all take the colour of the first one in the list. By day, raise Brightness or turn Dark World on.");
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
                      "your own lamps: studio lights with Cast Shadows.");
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
            ImGui::SetTooltip("At night: 500 is dim, 5 000 lights a face, 20 000 and more is a hard backlight.");
        }
        if (!tubes) Slider("##stage_range", e.range, 1.0f, 50.0f, "Range %.1f m");
        ImGui::EndDisabled();

        ImGui::Dummy(ImVec2(0.0f, std::round(5.0f * scale)));
        if (ImGui::Button("Restore Default", ImVec2(availW, 0.0f))) send(Op::Restore);
        if (ConfirmButton("stage_clear", "Clear Stage", "Clear for Good?", ImVec2(availW, 0.0f))) {
            send(Op::Clear);
            state.stageElement = 0;
        }
    }

    StudioLights(vm, cb, state, scale);

    SavedStudios(vm, cb, state, scale);
}

} // namespace s6::ui
