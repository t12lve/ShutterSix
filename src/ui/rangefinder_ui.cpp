// SPDX-License-Identifier: GPL-3.0-or-later
#include "rangefinder_ui.h"
#include "rangefinder_style.h"
#include "drawer_state.h"
#include "stage_tab.h"

#include "../optics/dlss_nr_presets.h"
#include "../optics/focal_math.h"
#include "../optics/photo_studio_presets.h"
#include "../paths/shot_presets.h"
#include "../vicesuite.h"
#include "../world/ped_catalog.h"
#include "../world/pose_catalog.h"
#include "../world/situations.h"
#include "../world/time_weather.h"
#include "version.h"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace s6::ui {

namespace {

struct HotsamplePreset {
    const char* label;
    uint32_t w;
    uint32_t h;
};

constexpr HotsamplePreset kHotsamplePresets[] = {
    { "4:5 IG",     1728u, 2160u },
    { "2:3 Poster", 1440u, 2160u },
    { "1:1 Square", 2160u, 2160u },
    { "21:9 Scope", 3840u, 1646u },
    { "4K UHD",     3840u, 2160u },
    { "6K",         5760u, 3240u },
    { "8K",         7680u, 4320u },
};

constexpr const char* kFisheyeModes[] = {
    "Off (Rectilinear)",
    "Stereographic",
    "Equidistant",
    "Equisolid"
};

constexpr const char* kNrModes[] = {
    "OFF",
    "LIVE",
    "CAPTURE ONLY"
};

constexpr const char* kNrStyles[] = {
    "0: Standard",
    "1: Natural",
    "2: Cinematic"
};

constexpr const char* kMaskTargets[] = {
    "None",
    "Player",
    "Vehicle",
    "NPCs"
};

constexpr const char* kLightAttachModes[] = {
    "World", "Camera Relative", "Subject Relative"
};

void RenderNrBadge(const RangefinderViewModel& vm, float scale) {
    if (!vm.nrDetected) {
        DrawStatusChip(vm.nrModuleLoaded ? "NR: OFF IN VODKA" : "NR: NOT DETECTED", Palette::kU32InkMuted, false, 0, scale);
    } else if (vm.nrStandaloneMode) {
        if (vm.nrMode == 1) {
            char chip[32]{};
            if (vm.nrActivePasses > 1) {
                std::snprintf(chip, sizeof(chip), "NR: STANDALONE %dx", vm.nrActivePasses);
            } else {
                std::snprintf(chip, sizeof(chip), "NR: STANDALONE");
            }
            DrawStatusChip(chip, Palette::kU32InkPrimary, true, Palette::kU32StateLive, scale);
        } else if (vm.nrMode == 2) {
            char chip[32]{};
            if (vm.nrPasses > 1) {
                std::snprintf(chip, sizeof(chip), "NR: STDLN CAP %dx", vm.nrPasses);
            } else {
                std::snprintf(chip, sizeof(chip), "NR: STDLN CAP");
            }
            DrawStatusChip(chip, Palette::kU32InkPrimary, true, Palette::kU32StateWarn, scale);
        } else {
            DrawStatusChip("NR: STDLN OFF", Palette::kU32InkSecondary, true, Palette::kU32InkMuted, scale);
        }
    } else if (vm.nrMode == 1) {
        if (vm.nrActivePasses > 1) {
            char chip[24]{};
            std::snprintf(chip, sizeof(chip), "NR: LIVE %dx", vm.nrActivePasses);
            DrawStatusChip(chip, Palette::kU32InkPrimary, true, Palette::kU32StateLive, scale);
        } else if (vm.nrPasses > 1 && vm.nrMultipassCaptureOnly) {
            char chip[28]{};
            std::snprintf(chip, sizeof(chip), "NR: LIVE (%dx CAP)", vm.nrPasses);
            DrawStatusChip(chip, Palette::kU32InkPrimary, true, Palette::kU32StateLive, scale);
        } else {
            DrawStatusChip("NR: LIVE", Palette::kU32InkPrimary, true, Palette::kU32StateLive, scale);
        }
    } else if (vm.nrMode == 2) {
        if (vm.nrPasses > 1) {
            char chip[28]{};
            std::snprintf(chip, sizeof(chip), "NR: CAP %dx", vm.nrPasses);
            DrawStatusChip(chip, Palette::kU32InkPrimary, true, Palette::kU32StateWarn, scale);
        } else {
            DrawStatusChip("NR: CAPTURE ONLY", Palette::kU32InkPrimary, true, Palette::kU32StateWarn, scale);
        }
    } else {
        DrawStatusChip("NR: OFF", Palette::kU32InkSecondary, true, Palette::kU32InkMuted, scale);
    }
}

void RenderPipeBadge(const RangefinderViewModel& vm, float scale) {
    if (vm.isReshadePipe) {
        DrawStatusChip("PIPE: RESHADE", Palette::kU32InkPrimary, false, 0, scale);
    } else {
        DrawStatusChip("PIPE: STANDALONE", Palette::kU32InkSecondary, false, 0, scale);
    }
}

// Two rows of four: eight labels do not fit in one.
bool DrawUnderlineTabs(DrawerTab& activeTab, float width, float scale) {
    constexpr const char* kLabels[] = { "Camera", "Studio", "People", "World", "Motion", "Look", "Capture", "Keys" };
    constexpr int kTabCount = IM_ARRAYSIZE(kLabels);
    constexpr int kPerRow = 4;
    const float tabW = width / static_cast<float>(kPerRow);
    const float tabH = std::round(26.0f * scale);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* font = ImGui::GetFont();
    const float fontSize = std::max(11.0f, ImGui::GetFontSize() * 0.92f);

    bool changed = false;
    for (int i = 0; i < kTabCount; ++i) {
        const bool isSelected = (static_cast<int>(activeTab) == i);
        const int column = i % kPerRow;
        const float top = origin.y + tabH * static_cast<float>(i / kPerRow);
        const ImVec2 tMin(origin.x + std::round(tabW * static_cast<float>(column)), top);
        const ImVec2 tMax(origin.x + std::round(tabW * static_cast<float>(column + 1)), top + tabH);

        ImGui::SetCursorScreenPos(tMin);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##tab", ImVec2(tMax.x - tMin.x, tabH), ImGuiButtonFlags_EnableNav)) {
            activeTab = static_cast<DrawerTab>(i);
            changed = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();

        if (hovered && !isSelected) {
            dl->AddRectFilled(tMin, tMax, Palette::kU32BgHover);
        }

        const ImVec2 sz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, kLabels[i]);
        dl->AddText(font, fontSize,
                    ImVec2(tMin.x + (tMax.x - tMin.x - sz.x) * 0.5f, tMin.y + (tabH - sz.y) * 0.5f),
                    isSelected ? Palette::kU32InkPrimary : (hovered ? Palette::kU32InkPrimary : Palette::kU32InkSecondary),
                    kLabels[i]);

        if (isSelected) {
            dl->AddRectFilled(ImVec2(tMin.x + 6.0f, tMax.y - 2.0f), ImVec2(tMax.x - 6.0f, tMax.y), Palette::kU32AccentRange);
        }
    }

    const float height = tabH * static_cast<float>((kTabCount + kPerRow - 1) / kPerRow);
    dl->AddLine(ImVec2(origin.x, origin.y + height), ImVec2(origin.x + width, origin.y + height), Palette::kU32BorderHair, 1.0f);
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + std::round(6.0f * scale)));
    return changed;
}

// The index rule of the lists: a row above, the selected one in the middle and at the end, a row below, the only row.
static_assert(SelectionAfterRemove(2, 0, 2) == 1);
static_assert(SelectionAfterRemove(1, 1, 2) == 1);
static_assert(SelectionAfterRemove(2, 2, 2) == 1);
static_assert(SelectionAfterRemove(0, 2, 2) == 0);
static_assert(SelectionAfterRemove(0, 0, 0) == -1);
static_assert(SelectionAfterRemove(-1, 0, 2) == -1); // the character stays selected

// The deleted row, once it has left its list. -1 = still waiting, or nothing to wait for.
int TakeRemoved(ListRemoval& removal, int count) {
    const int row = removal.row;
    if (row >= 0 && count < removal.count) {
        removal.row = -1;
        return row;
    }
    if (ImGui::GetTime() > removal.until) removal.row = -1; // refused
    return -1;
}

// After a delete the selection stays on the same thing. Each frame, whatever the tab on screen.
void SettleLists(const RangefinderViewModel& vm, RangefinderUiState& state) {
    const int elements = vm.stage.count;
    if (const int row = TakeRemoved(state.elementRemoval, elements); row >= 0) {
        state.stageElement = (std::max)(SelectionAfterRemove(state.elementRemoval.selected, row, elements), 0);
    }
    // The selected light belongs to the ASI, which moves it: here the list only waits.
    (void)TakeRemoved(state.lightRemoval, static_cast<int>(vm.lightNames.size()));
    const int people = static_cast<int>(vm.cast.size());
    if (const int row = TakeRemoved(state.personRemoval, people); row >= 0) {
        state.studioActor = SelectionAfterRemove(state.personRemoval.selected, row, people);
        // "Around" of the stage holds the number of a person too.
        if (state.stageAround == row) {
            state.stageAround = s6::stage::kAroundCharacter;
        } else if (state.stageAround > row) {
            --state.stageAround;
        }
    }
}

void MarkDirty(const RangefinderCallbacks& cb) {
    if (cb.onStateDirty) {
        cb.onStateDirty();
    }
}

struct ToastEntry {
    std::string label;
    std::string value;
    std::string dedupeKey;
    ToastTone tone = ToastTone::Active;
    std::chrono::steady_clock::time_point createdAt{};
};

std::mutex g_toastMutex;
std::vector<ToastEntry> g_toasts;
int g_lastToastRenderFrame = -1;
float g_toastTopInset = 0.0f; // the telemetry strip can sit in the toast corner

// One-shot startup update notification card state.
uint32_t g_updateCardVersion = 0u;
std::chrono::steady_clock::time_point g_updateCardStart{};
int g_lastUpdateCardFrame = -1;
float g_updateCardBottomInset = 0.0f;

struct AutoToastSnapshot {
    bool initialized = false;
    bool timePaused = false;
    float timeScale = 1.0f;
    bool gameHudHidden = false;
    bool nativeDofDisabled = false;
    bool opticalDofEnabled = false;
    int fisheyeMode = 0;
    int selectedLutIndex = -1;
    std::string activeLutName;
    int nrMode = 0;
    int nrFilterPreset = 0;
    int nrPasses = 1;
    bool foliageLodPersist = false;
    bool letterboxRemoved = false;
    bool focusLossGuard = false;
    bool playerVisible = true;
    bool playerInvincible = false;
    bool freezeNpcs = false;
    uint32_t hotsampleW = 0u;
    uint32_t hotsampleH = 0u;
    bool pathPlaying = false;
    int photoFilterIndex = 0;
    int frameGuidePreset = 0;
};

AutoToastSnapshot g_autoSnap{};

std::string ToUpperAscii(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - ('a' - 'A'));
        }
    }
    return out;
}

void UpdateAutoToasts(const RangefinderViewModel& vm) {
    if (!g_autoSnap.initialized) {
        g_autoSnap.initialized = true;
        g_autoSnap.timePaused = vm.timePaused;
        g_autoSnap.timeScale = vm.timeScale;
        g_autoSnap.gameHudHidden = vm.gameHudHidden;
        g_autoSnap.nativeDofDisabled = vm.nativeDofDisabled;
        g_autoSnap.opticalDofEnabled = vm.opticalDofEnabled;
        g_autoSnap.fisheyeMode = vm.fisheyeMode;
        g_autoSnap.selectedLutIndex = vm.selectedLutIndex;
        g_autoSnap.activeLutName = vm.activeLutName;
        g_autoSnap.nrMode = vm.nrMode;
        g_autoSnap.nrFilterPreset = vm.nrFilterPreset;
        g_autoSnap.nrPasses = vm.nrPasses;
        g_autoSnap.foliageLodPersist = vm.foliageLodPersist;
        g_autoSnap.letterboxRemoved = vm.letterboxRemoved;
        g_autoSnap.focusLossGuard = vm.focusLossGuard;
        g_autoSnap.playerVisible = vm.playerVisible;
        g_autoSnap.playerInvincible = vm.playerInvincible;
        g_autoSnap.freezeNpcs = vm.freezeNpcs;
        g_autoSnap.hotsampleW = vm.hotsampleW;
        g_autoSnap.hotsampleH = vm.hotsampleH;
        g_autoSnap.pathPlaying = vm.pathPlaying;
        g_autoSnap.photoFilterIndex = vm.photoFilterIndex;
        g_autoSnap.frameGuidePreset = vm.frameGuidePreset;
        return;
    }

    // FREECAM is announced by FreeCam (freecam.cpp) with the real outcome.
    // Same words as the hotkey toast (dxgi_hook.cpp), so one key press does not show two messages in a row.
    if (vm.timePaused != g_autoSnap.timePaused) {
        g_autoSnap.timePaused = vm.timePaused;
        PushToast("TIMESTOP", vm.timePaused ? "ON" : "OFF", vm.timePaused ? ToastTone::Active : ToastTone::Neutral);
    }
    if (vm.photoFilterIndex != g_autoSnap.photoFilterIndex) {
        g_autoSnap.photoFilterIndex = vm.photoFilterIndex;
        const auto& preset = s6::optics::GetPhotoFilterPreset(vm.photoFilterIndex);
        PushToast("PHOTO FILTER", vm.photoFilterIndex > 0 ? ToUpperAscii(preset.uiLabel).c_str() : "OFF",
                  vm.photoFilterIndex > 0 ? ToastTone::Active : ToastTone::Neutral, "photo_filter");
    }
    if (vm.frameGuidePreset != g_autoSnap.frameGuidePreset) {
        g_autoSnap.frameGuidePreset = vm.frameGuidePreset;
        const auto& guide = s6::optics::GetFrameGuidePreset(vm.frameGuidePreset);
        PushToast("FRAME GUIDE", vm.frameGuidePreset > 0 ? ToUpperAscii(guide.shortId).c_str() : "OFF",
                  vm.frameGuidePreset > 0 ? ToastTone::Active : ToastTone::Neutral, "frame_guide");
    }
    if (std::fabs(vm.timeScale - g_autoSnap.timeScale) >= 0.05f) {
        g_autoSnap.timeScale = vm.timeScale;
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "%.2fx", vm.timeScale);
        PushToast("TIME SCALE", buf, ToastTone::Neutral, "timescale");
    }
    if (vm.gameHudHidden != g_autoSnap.gameHudHidden) {
        g_autoSnap.gameHudHidden = vm.gameHudHidden;
        PushToast("HUD", vm.gameHudHidden ? "HIDDEN" : "VISIBLE",
                  vm.gameHudHidden ? ToastTone::Active : ToastTone::Neutral);
    }
    if (vm.nativeDofDisabled != g_autoSnap.nativeDofDisabled) {
        g_autoSnap.nativeDofDisabled = vm.nativeDofDisabled;
        PushToast("NATIVE DOF", vm.nativeDofDisabled ? "DISABLED" : "RESTORED",
                  vm.nativeDofDisabled ? ToastTone::Active : ToastTone::Neutral, "native_dof");
    }
    if (vm.opticalDofEnabled != g_autoSnap.opticalDofEnabled) {
        g_autoSnap.opticalDofEnabled = vm.opticalDofEnabled;
        PushToast("OPTICAL DOF", vm.opticalDofEnabled ? "ON" : "OFF",
                  vm.opticalDofEnabled ? ToastTone::Active : ToastTone::Neutral, "optical_dof");
    }
    if (vm.fisheyeMode != g_autoSnap.fisheyeMode) {
        g_autoSnap.fisheyeMode = vm.fisheyeMode;
        const char* names[] = { "OFF", "STEREOGRAPHIC", "EQUIDISTANT", "EQUISOLID" };
        const int idx = std::clamp(vm.fisheyeMode, 0, 3);
        PushToast("FISHEYE", names[idx], idx > 0 ? ToastTone::Active : ToastTone::Neutral, "fisheye");
    }
    if (vm.selectedLutIndex != g_autoSnap.selectedLutIndex || vm.activeLutName != g_autoSnap.activeLutName) {
        g_autoSnap.selectedLutIndex = vm.selectedLutIndex;
        g_autoSnap.activeLutName = vm.activeLutName;
        if (vm.selectedLutIndex < 0 && vm.activeLutName.empty()) {
            PushToast("LUT", "NONE", ToastTone::Neutral, "lut");
        } else {
            std::string shortName = vm.activeLutName;
            if (shortName.size() > 22) {
                shortName.resize(22);
            }
            const std::string upper = ToUpperAscii(shortName.empty() ? "LOADED" : shortName);
            PushToast("LUT", upper.c_str(), ToastTone::Active, "lut");
        }
    }
    if (vm.nrMode != g_autoSnap.nrMode) {
        g_autoSnap.nrMode = vm.nrMode;
        const char* names[] = { "OFF", "LIVE", "CAPTURE ONLY" };
        const int idx = std::clamp(vm.nrMode, 0, 2);
        PushToast("DLSS 5 NR", names[idx], idx > 0 ? ToastTone::Active : ToastTone::Neutral, "nr_mode");
    }
    if (vm.nrFilterPreset != g_autoSnap.nrFilterPreset) {
        g_autoSnap.nrFilterPreset = vm.nrFilterPreset;
        const auto& meta = s6::optics::GetNrFilterPresetMeta(static_cast<uint8_t>(std::max(0, vm.nrFilterPreset)));
        const std::string upper = ToUpperAscii(meta.shortId);
        PushToast("DLSS 5 FILTER", upper.c_str(),
                  vm.nrFilterPreset > 0 ? ToastTone::Active : ToastTone::Neutral, "nr_filter");
    }
    if (vm.nrPasses != g_autoSnap.nrPasses) {
        g_autoSnap.nrPasses = vm.nrPasses;
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%dx PASS%s", vm.nrPasses, vm.nrPasses > 1 ? "ES" : "");
        PushToast("DLSS 5 PASSES", buf, vm.nrPasses > 1 ? ToastTone::Active : ToastTone::Neutral, "nr_passes");
    }
    if (vm.foliageLodPersist != g_autoSnap.foliageLodPersist) {
        g_autoSnap.foliageLodPersist = vm.foliageLodPersist;
        PushToast("LOD PERSIST", vm.foliageLodPersist ? "ON" : "OFF",
                  vm.foliageLodPersist ? ToastTone::Active : ToastTone::Neutral, "lod_persist");
    }
    if (vm.letterboxRemoved != g_autoSnap.letterboxRemoved) {
        g_autoSnap.letterboxRemoved = vm.letterboxRemoved;
        PushToast("LETTERBOX", vm.letterboxRemoved ? "REMOVED" : "RESTORED",
                  vm.letterboxRemoved ? ToastTone::Active : ToastTone::Neutral, "letterbox");
    }
    if (vm.focusLossGuard != g_autoSnap.focusLossGuard) {
        g_autoSnap.focusLossGuard = vm.focusLossGuard;
        PushToast("FOCUS GUARD", vm.focusLossGuard ? "ON" : "OFF",
                  vm.focusLossGuard ? ToastTone::Active : ToastTone::Neutral, "focus_guard");
    }
    if (vm.playerVisible != g_autoSnap.playerVisible) {
        g_autoSnap.playerVisible = vm.playerVisible;
        PushToast("PLAYER", vm.playerVisible ? "VISIBLE" : "HIDDEN",
                  vm.playerVisible ? ToastTone::Neutral : ToastTone::Active, "player_vis");
    }
    if (vm.playerInvincible != g_autoSnap.playerInvincible) {
        g_autoSnap.playerInvincible = vm.playerInvincible;
        PushToast("GODMODE", vm.playerInvincible ? "ON" : "OFF",
                  vm.playerInvincible ? ToastTone::Active : ToastTone::Neutral, "player_inv");
    }
    if (vm.freezeNpcs != g_autoSnap.freezeNpcs) {
        g_autoSnap.freezeNpcs = vm.freezeNpcs;
        PushToast("NPCS", vm.freezeNpcs ? "FROZEN" : "ACTIVE",
                  vm.freezeNpcs ? ToastTone::Active : ToastTone::Neutral, "freeze_npcs");
    }
    if (vm.hotsampleW != g_autoSnap.hotsampleW || vm.hotsampleH != g_autoSnap.hotsampleH) {
        g_autoSnap.hotsampleW = vm.hotsampleW;
        g_autoSnap.hotsampleH = vm.hotsampleH;
        if (vm.hotsampleW > 0u && vm.hotsampleH > 0u) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%ux%u", vm.hotsampleW, vm.hotsampleH);
            PushToast("HOTSAMPLE", buf, ToastTone::Active, "hotsample");
        } else {
            PushToast("HOTSAMPLE", "NATIVE", ToastTone::Neutral, "hotsample");
        }
    }
    if (vm.pathPlaying != g_autoSnap.pathPlaying) {
        g_autoSnap.pathPlaying = vm.pathPlaying;
        PushToast("PATH", vm.pathPlaying ? "PLAYING" : "STOPPED",
                  vm.pathPlaying ? ToastTone::Active : ToastTone::Neutral, "path_play");
    }
}

void RenderCameraTab(RangefinderViewModel& vm, const RangefinderCallbacks& cb, float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;

    // The first three gestures: take the camera, hold the moment, start again
    const float thirdW = (availW - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
    if (ToggleChip(vm.freecamActive ? "FreeCam: ON" : "FreeCam: OFF", vm.freecamActive, ImVec2(thirdW, 0.0f))) {
        vm.freecamActive = !vm.freecamActive;
        if (cb.onToggleFreecam) {
            cb.onToggleFreecam();
        }
        MarkDirty(cb);
    }
    ImGui::SameLine();
    if (ToggleChip(vm.timePaused ? "Timestop: ON" : "Timestop: OFF", vm.timePaused, ImVec2(thirdW, 0.0f))) {
        vm.timePaused = !vm.timePaused;
        if (cb.onToggleTimestop) { cb.onToggleTimestop(); }
        MarkDirty(cb);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Camera", ImVec2(thirdW, 0.0f))) {
        if (cb.onResetCamera) {
            cb.onResetCamera();
        }
    }

    // The game owns its own camera: these controls move the FreeCam only.
    if (!vm.freecamActive) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        ImGui::TextWrapped("Turn FreeCam on to use the lens, speed and clip controls.");
        ImGui::PopStyleColor();
    }
    ImGui::BeginDisabled(!vm.freecamActive);
    DrawSectionHeader("Focal Length (35mm eq.)", scale);
    if (DrawFocalStopRail(vm.focalMm, vm.vFovDeg, availW, scale)) {
        if (cb.onFocalChanged) {
            cb.onFocalChanged(vm.focalMm);
        }
        if (cb.onVFovChanged) {
            cb.onVFovChanged(vm.vFovDeg);
        }
        MarkDirty(cb);
    }

    char readout[48]{};
    std::snprintf(readout, sizeof(readout), "%.1f mm  |  %.1f deg", vm.focalMm, vm.vFovDeg);
    DrawKeyValueRow("Active Lens", readout, Palette::kU32InkPrimary);

    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##vfov", &vm.vFovDeg, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg, "vFOV %.1f deg")) {
        vm.focalMm = s6::optics::VFovDegToFocalMm(vm.vFovDeg);
        if (cb.onVFovChanged) {
            cb.onVFovChanged(vm.vFovDeg);
        }
        MarkDirty(cb);
    }

    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##roll", &vm.rot[2], -90.0f, 90.0f, "Roll %.1f deg")) {
        if (cb.onRollChanged) {
            cb.onRollChanged(vm.rot[2]);
        }
        MarkDirty(cb);
    }

    ImGui::EndDisabled();

    DrawSectionHeader("Depth of Field", scale);
    if (ImGui::Checkbox("Optical DoF (6-Blade Iris)", &vm.opticalDofEnabled)) {
        MarkDirty(cb);
    }
    if (vm.opticalDofEnabled) {
        ImGui::SetNextItemWidth(availW);
        const float minFocusMeters = s6::optics::MinDofFocusMetersForNearClip(vm.nearClip);
        float focusMeters = s6::optics::NormalizedDepthToMeters(vm.dofFocusDist, vm.nearClip);
        const char* focusFmt = (focusMeters < 10.0f) ? "Focus Distance %.2f m"
                                                     : "Focus Distance %.1f m";
        if (ImGui::SliderFloat("##dof_dist", &focusMeters,
                               minFocusMeters,
                               s6::optics::kMaxDofFocusMeters,
                               focusFmt,
                               ImGuiSliderFlags_Logarithmic)) {
            vm.dofFocusDist = s6::optics::MetersToNormalizedDepth(focusMeters, vm.nearClip);
            vm.dofFocusUv[0] = vm.dofFocusUv[1] = 0.5f; // back from click-to-focus to the slider
            MarkDirty(cb);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Focus distance in meters (%.2f m - %.0f m, calibrated to near clip %.2f m).\nDragging overrides Click-to-Focus; Ctrl+Click to type an exact value.",
                              minFocusMeters, s6::optics::kMaxDofFocusMeters, s6::optics::ClampDofNearClip(vm.nearClip));
        }
        // Quick photographic aperture stops (matches ShutterSix_Optics thin-lens curve).
        constexpr float kApertureStops[] = { 1.4f, 2.8f, 5.6f, 8.0f, 16.0f };
        constexpr const char* kApertureLabels[] = { "f/1.4", "f/2.8", "f/5.6", "f/8", "f/16" };
        const float apW = (availW - ImGui::GetStyle().ItemSpacing.x * 4.0f) / 5.0f;
        for (int i = 0; i < 5; ++i) {
            if (i > 0) {
                ImGui::SameLine();
            }
            ImGui::PushID(100 + i);
            const bool active = std::fabs(vm.dofApertureFStop - kApertureStops[i]) < 0.15f;
            if (ToggleChip(kApertureLabels[i], active, ImVec2(apW, 0.0f))) {
                vm.dofApertureFStop = kApertureStops[i];
                MarkDirty(cb);
            }
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##dof_ap", &vm.dofApertureFStop, 1.2f, 22.0f, "Aperture f/%.1f")) {
            MarkDirty(cb);
        }
        if (ToggleChip(vm.clickToFocusActive ? "Click the picture to focus" : "Click-to-Focus", vm.clickToFocusActive, ImVec2(availW, 0.0f))) {
            vm.clickToFocusActive = !vm.clickToFocusActive;
            MarkDirty(cb);
        }
    }

    DrawSectionHeader("Composition Guides", scale);
    const int curGuide = s6::optics::ClampFrameGuideIndex(vm.frameGuidePreset);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##frame_guide", s6::optics::GetFrameGuidePreset(curGuide).uiLabel)) {
        for (int i = 0; i < s6::optics::kFrameGuideCount; ++i) {
            const bool selected = (curGuide == i);
            ImGui::PushID(i);
            if (ImGui::Selectable(s6::optics::kFrameGuides[static_cast<std::size_t>(i)].uiLabel, selected)) {
                vm.frameGuidePreset = i;
                MarkDirty(cb);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ToggleChip("Rule of Thirds", vm.guideRuleOfThirds, ImVec2(halfW, 0.0f))) {
        vm.guideRuleOfThirds = !vm.guideRuleOfThirds;
        MarkDirty(cb);
    }
    ImGui::SameLine();
    if (ToggleChip("Center Mark", vm.guideCenterMark, ImVec2(halfW, 0.0f))) {
        vm.guideCenterMark = !vm.guideCenterMark;
        MarkDirty(cb);
    }

    DrawSectionHeader("Time & Frame Control", scale);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##timescale", &vm.timeScale, 0.01f, 4.0f, "Time Scale %.2fx", ImGuiSliderFlags_Logarithmic)) {
        MarkDirty(cb);
    }
    ImGui::SetNextItemWidth(halfW);
    ImGui::SliderInt("##frameskip_n", &vm.frameSkipCount, 1, 10, "+%d frames");
    ImGui::SameLine();
    if (ImGui::Button("Step Frame", ImVec2(halfW, 0.0f))) {
        if (cb.onFrameSkip) {
            cb.onFrameSkip(vm.frameSkipCount);
        }
    }
    if (ImGui::Checkbox("Auto-Slow Time in Cutscenes (0.0001x)", &vm.cutsceneAutoPause)) {
        MarkDirty(cb);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("When opening FreeCam during a cutscene, automatically engage script-safe 0.0001x slow-time and restore 1.0x on close.");
    }
    if (vm.cutscenePlaying) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kStateWarn);
        ImGui::TextWrapped("Cutscene active: using script-safe 0.0001x slow-time (never stalls script ticks).");
        ImGui::PopStyleColor();
    }
    if (ToggleChip(vm.useHardPause ? "Timestop without FreeCam: Hard Pause" : "Timestop without FreeCam: 0.0001x", vm.useHardPause,
                   ImVec2(availW, 0.0f))) {
        vm.useHardPause = !vm.useHardPause;
        MarkDirty(cb);
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("FreeCam always slows time to 0.0001x, so that the picture follows the camera.");
    }

    DrawSectionHeader("Camera Save Slots", scale);
    const float slotW = (availW - ImGui::GetStyle().ItemSpacing.x * 4.0f) / 5.0f;
    for (int i = 0; i < 5; ++i) {
        if (i > 0) {
            ImGui::SameLine();
        }
        char lbl[16]{};
        std::snprintf(lbl, sizeof(lbl), "%d", i + 1);
        ImGui::PushID(i);
        if (ToggleChip(lbl, vm.slots[i].valid, ImVec2(slotW, 0.0f))) {
            if (ImGui::GetIO().KeyCtrl) {
                if (cb.onSaveSlot) {
                    cb.onSaveSlot(i);
                }
            } else {
                if (cb.onRecallSlot) {
                    cb.onRecallSlot(i);
                }
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(vm.slots[i].valid
                                  ? "Click to recall slot %d (%.0f mm)\nCtrl+Click to overwrite"
                                  : "Slot %d: Empty (click Save below or Ctrl+Click)",
                              i + 1, vm.slots[i].focalMm);
        }
        ImGui::PopID();
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2.0f * scale, std::round(3.0f * scale)));
    for (int i = 0; i < 5; ++i) {
        if (i > 0) {
            ImGui::SameLine();
        }
        ImGui::PushID(200 + i);
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkSecondary);
        const bool savePressed = ImGui::Button("Save", ImVec2(slotW, 0.0f));
        ImGui::PopStyleColor();
        if (savePressed && cb.onSaveSlot) {
            cb.onSaveSlot(i);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(vm.slots[i].valid
                                  ? "Click to save current camera to slot %d (overwrites %.0f mm)"
                                  : "Click to save current camera to slot %d",
                              i + 1, vm.slots[i].focalMm);
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();

    DrawSectionHeader("Movement", scale);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##speed", &vm.speed, 0.05f, 40.0f, "Move / Left Stick %.2fx", ImGuiSliderFlags_Logarithmic)) {
        if (cb.onSpeedChanged) {
            cb.onSpeedChanged(vm.speed);
        }
        MarkDirty(cb);
    }
    if (ImGui::CollapsingHeader("Gamepad & Mouse")) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##pad_look", &vm.padLookRate, 15.0f, 400.0f, "Stick Look %.0f deg/s at 1.00x")) {
            MarkDirty(cb);
        }
        if (ToggleChip("Classic", !vm.padDji, ImVec2(halfW, 0.0f))) {
            vm.padDji = false;
            MarkDirty(cb);
        }
        ImGui::SameLine();
        if (ToggleChip("DJI RC", vm.padDji, ImVec2(halfW, 0.0f))) {
            vm.padDji = true;
            MarkDirty(cb);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("DJI remote, Mode 2.\nLeft stick: up / down and turn.\nRight stick: level flight, forward / back and sideways.\nRT / LT: gimbal tilt up / down.");
        }
        const auto sensSlider = [&](const char* id, float& value, const char* format) {
            ImGui::SetNextItemWidth(availW);
            if (ImGui::SliderFloat(id, &value, 0.05f, 2.0f, format, ImGuiSliderFlags_Logarithmic)) {
                MarkDirty(cb);
            }
        };
        sensSlider("##stick_sens", vm.padStickSens, "Stick Sensitivity %.2fx");
        sensSlider("##trigger_sens", vm.padTriggerSens, "Trigger Sensitivity %.2fx");
        sensSlider("##dpad_sens", vm.padDpadSens, "D-pad Sensitivity %.2fx");
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##pad_expo", &vm.responseExpo, 0.0f, 1.0f, "Stick / Trigger Curve (Expo) %.2f")) {
            MarkDirty(cb);
        }
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##damp", &vm.damping, 0.0f, 30.0f, "Move Damping %.1f")) {
            if (cb.onDampingChanged) {
                cb.onDampingChanged(vm.damping);
            }
            MarkDirty(cb);
        }
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##mouse_sens", &vm.mouseSens, 0.01f, 0.50f, "Mouse Look %.3f")) {
            MarkDirty(cb);
        }
    }
    if (ImGui::CollapsingHeader("Lens Fisheye")) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::Combo("##fisheye_mode", &vm.fisheyeMode, kFisheyeModes, IM_ARRAYSIZE(kFisheyeModes))) {
            if (vm.fisheyeMode > 0 && vm.fisheyeStrength <= 0.0f) {
                vm.fisheyeStrength = 0.65f;
            }
            MarkDirty(cb);
        }
        if (vm.fisheyeMode > 0) {
            ImGui::SetNextItemWidth(availW);
            if (ImGui::SliderFloat("##fisheye_str", &vm.fisheyeStrength, 0.0f, 1.5f, "Strength %.2f")) {
                MarkDirty(cb);
            }
            if (ToggleChip(vm.fisheyeCircular ? "Circular Frame" : "Auto-Crop Frame", vm.fisheyeCircular, ImVec2(halfW, 0.0f))) {
                vm.fisheyeCircular = !vm.fisheyeCircular;
                MarkDirty(cb);
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(halfW);
            if (ImGui::SliderFloat("##fisheye_ca", &vm.fisheyeChromatic, 0.0f, 0.05f, "CA %.3f")) {
                MarkDirty(cb);
            }
        }
    }
    if (ImGui::CollapsingHeader("Near Clip & Streaming")) {
        ImGui::BeginDisabled(!vm.freecamActive);
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##nearclip", &vm.nearClip, 0.01f, 5.0f, "Near Clip %.2f m", ImGuiSliderFlags_Logarithmic)) {
            if (cb.onNearClipChanged) {
                cb.onNearClipChanged(vm.nearClip);
            }
            MarkDirty(cb);
        }
        if (ImGui::Checkbox("Foliage / LOD Persistence", &vm.foliageLodPersist)) {
            MarkDirty(cb);
        }
        if (ImGui::Checkbox("Disable Native Game DoF", &vm.nativeDofDisabled)) {
            MarkDirty(cb);
        }
        ImGui::EndDisabled();
    }
}

void RenderLookTab(RangefinderViewModel& vm,
                   const RangefinderCallbacks& cb,
                   RangefinderUiState& state,
                   float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    auto notifyNrSaved = [&]() {
        if (cb.onNrFilterChanged) {
            cb.onNrFilterChanged();
        }
        MarkDirty(cb);
    };
    auto applyPresetToVm = [&](s6::optics::NrFilterPreset preset) {
        const auto d = s6::optics::MakePresetFilterSettings(preset);
        vm.nrFilterPreset = static_cast<int>(d.preset);
        vm.nrPasses = static_cast<int>(d.passes);
        vm.nrStyle = static_cast<int>(d.style);
        vm.nrIntensity = d.intensity;
        vm.nrLocalStructure = d.localStructure;
        vm.nrLocalTone = d.localTone;
        vm.nrSkinStructure = d.skinStructure;
        vm.nrUseAutoMask = d.useAutoMask;
        vm.nrMultipassCaptureOnly = d.multipassCaptureOnly;
        vm.nrOverrideTuning = d.overrideTuning;
        if (preset == s6::optics::NrFilterPreset::Custom) {
            state.nrTuningExpanded = true;
        }
        notifyNrSaved();
    };
    auto markCustomEdit = [&](bool saveNow) {
        vm.nrFilterPreset = static_cast<int>(s6::optics::NrFilterPreset::Custom);
        vm.nrOverrideTuning = true;
        if (saveNow) {
            notifyNrSaved();
        } else {
            MarkDirty(cb);
        }
    };

    char lutHeader[48]{};
    std::snprintf(lutHeader, sizeof(lutHeader), "3D LUT (.cube) [%zu]", vm.lutNames.size());
    DrawSectionHeader(lutHeader, scale);
    const char* currentLutLabel = "(None)";
    if (vm.selectedLutIndex >= 0 && static_cast<std::size_t>(vm.selectedLutIndex) < vm.lutNames.size()) {
        currentLutLabel = vm.lutNames[static_cast<std::size_t>(vm.selectedLutIndex)].c_str();
    } else if (!vm.activeLutName.empty()) {
        currentLutLabel = vm.activeLutName.c_str();
    }

    ImGui::SetNextItemWidth(availW - 72.0f * scale);
    if (ImGui::BeginCombo("##lut_combo", currentLutLabel, ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("(None)", vm.selectedLutIndex < 0)) {
            vm.selectedLutIndex = -1;
            vm.activeLutName.clear();
            MarkDirty(cb);
        }
        for (std::size_t i = 0; i < vm.lutNames.size(); ++i) {
            const bool selected = (vm.selectedLutIndex == static_cast<int>(i));
            std::string entry = vm.lutNames[i];
            if (i < vm.lutCategories.size() && !vm.lutCategories[i].empty()) {
                entry += "  [" + vm.lutCategories[i] + "]";
            }
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(entry.c_str(), selected)) {
                vm.selectedLutIndex = static_cast<int>(i);
                vm.activeLutName = vm.lutNames[i];
                MarkDirty(cb);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload", ImVec2(availW - (availW - 72.0f * scale) - ImGui::GetStyle().ItemSpacing.x, 0.0f))) {
        if (cb.onReloadLuts) {
            cb.onReloadLuts();
        }
        MarkDirty(cb);
    }

    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##lut_int", &vm.lutIntensity, 0.0f, 1.0f, "LUT Intensity %.2f")) {
        MarkDirty(cb);
    }

    DrawSectionHeader("GTA VI Photo Mode Filters", scale);
    const int curFilter = s6::optics::ClampPhotoFilterIndex(vm.photoFilterIndex);
    const float clearBtnW = std::round(64.0f * scale);
    ImGui::SetNextItemWidth(curFilter > 0 ? (availW - clearBtnW - ImGui::GetStyle().ItemSpacing.x) : availW);
    if (ImGui::BeginCombo("##photo_filter", s6::optics::GetPhotoFilterPreset(curFilter).uiLabel, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < s6::optics::kPhotoFilterCount; ++i) {
            const bool selected = (curFilter == i);
            ImGui::PushID(i);
            if (ImGui::Selectable(s6::optics::kPhotoFilters[static_cast<std::size_t>(i)].uiLabel, selected)) {
                vm.photoFilterIndex = i;
                MarkDirty(cb);
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (curFilter > 0) {
        ImGui::SameLine();
        if (ImGui::Button("Clear##pf", ImVec2(clearBtnW, 0.0f))) {
            vm.photoFilterIndex = 0;
            MarkDirty(cb);
        }
        ImGui::SetNextItemWidth(availW);
        float pct = std::clamp(vm.photoFilterStrength, 0.0f, 1.0f) * 100.0f;
        if (ImGui::SliderFloat("##pf_str", &pct, 0.0f, 100.0f, "Filter Strength %.0f%%")) {
            vm.photoFilterStrength = std::clamp(pct / 100.0f, 0.0f, 1.0f);
            MarkDirty(cb);
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("Native game timecycle filters. Work in cutscenes and stack with 3D LUTs & DLSS 5 NR.");
    ImGui::PopStyleColor();

    DrawSectionHeader("Optical Finish", scale);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##grain", &vm.grainIntensity, 0.0f, 0.25f, "Film Grain %.3f")) {
        MarkDirty(cb);
    }
    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##vignette", &vm.vignetteIntensity, 0.0f, 1.0f, "Vignette %.2f")) {
        MarkDirty(cb);
    }
    if (ImGui::Checkbox("Bypass All Shaders", &vm.bypassAllShaders)) {
        MarkDirty(cb);
    }

    DrawSectionHeader("DLSS 5 Neural Rendering", scale);
    RenderNrBadge(vm, scale);
    const bool standaloneReady = (vm.nrHookState & 0x08u) != 0u;
    if (standaloneReady && vm.nrStandaloneMode) {
        if (ImGui::Checkbox("Standalone NR (without VODKA)", &vm.nrAllowStandalone)) {
            notifyNrSaved();
        }
        if (vm.nrAllowStandalone) {
            ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
            ImGui::TextWrapped("Running via ReShade (zero motion vectors). Best in Capture Only or Photo Mode; press Delete to hide HUD.");
            ImGui::PopStyleColor();
        }
    }
    if (!vm.nrDetected) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        if (standaloneReady && !vm.nrAllowStandalone) {
            ImGui::TextWrapped("VODKA NR is off. Enable 'Standalone NR' above or turn NR on in VODKA (F10 > Graphics).");
        } else {
            ImGui::TextWrapped("Neural Rendering is inactive. Enable it in VODKA (F10 > Graphics) or clear nr-session.owner after a crash.");
        }
        ImGui::PopStyleColor();
    }
    ImGui::BeginDisabled(!vm.nrDetected);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::Combo("##nr_mode", &vm.nrMode, kNrModes, IM_ARRAYSIZE(kNrModes))) {
        MarkDirty(cb);
    }

    // Filter preset selector (community recipes + Custom).
    const int clampedPreset = std::clamp(vm.nrFilterPreset, 0, static_cast<int>(s6::optics::kNrFilterPresets.size()) - 1);
    const auto& presetMeta = s6::optics::GetNrFilterPresetMeta(static_cast<uint8_t>(clampedPreset));
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##nr_filter_preset", presetMeta.uiLabel, ImGuiComboFlags_HeightLarge)) {
        for (std::size_t i = 0; i < s6::optics::kNrFilterPresets.size(); ++i) {
            const auto& entry = s6::optics::kNrFilterPresets[i];
            const bool selected = (clampedPreset == static_cast<int>(i));
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(entry.uiLabel, selected)) {
                if (entry.id == s6::optics::NrFilterPreset::Custom) {
                    vm.nrFilterPreset = static_cast<int>(s6::optics::NrFilterPreset::Custom);
                    vm.nrOverrideTuning = true;
                    state.nrTuningExpanded = true;
                    notifyNrSaved();
                } else {
                    applyPresetToVm(entry.id);
                }
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("%s", presetMeta.creditHint);
    ImGui::PopStyleColor();

    // Pass count chips (1 / 2 / 3 passes) selectable on any filter.
    const float passW = (availW - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
    for (int p = 1; p <= s6::optics::kMaxNrPasses; ++p) {
        if (p > 1) {
            ImGui::SameLine();
        }
        char pLbl[16]{};
        std::snprintf(pLbl, sizeof(pLbl), "%d %s", p, p == 1 ? "Pass" : "Passes");
        ImGui::PushID(p);
        if (ToggleChip(pLbl, vm.nrPasses == p, ImVec2(passW, 0.0f))) {
            vm.nrPasses = p;
            notifyNrSaved();
        }
        ImGui::PopID();
    }

    if (vm.nrPasses > 1) {
        if (ImGui::Checkbox("Multi-Pass on Capture Only (keep FPS)", &vm.nrMultipassCaptureOnly)) {
            notifyNrSaved();
        }
        if ((vm.nrHookState & 0x02u) == 0u && vm.nrDetected) {
            ImGui::PushStyleColor(ImGuiCol_Text, Palette::kStateWarn);
            ImGui::TextWrapped("Multi-pass fell back to 1 pass (see ReShade.log).");
            ImGui::PopStyleColor();
        }
    }

    if (vm.nrMode == 2 || (vm.nrPasses > 1 && vm.nrMultipassCaptureOnly)) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderInt("##nr_warmup", &vm.nrWarmupFrames, 1, 32, "Warm-up Frames %d")) {
            MarkDirty(cb);
        }
    }

    ImGui::SetNextItemWidth(availW);
    if (ImGui::SliderFloat("##nr_int", &vm.nrIntensity, 0.0f, 1.5f, "NR Intensity x%.2f")) {
        MarkDirty(cb);
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        notifyNrSaved();
    }

    // Collapsible Fine Tuning & Custom Filter panel.
    const char* toggleLbl = state.nrTuningExpanded ? "- Fine Tuning & Custom Filter" : "+ Fine Tuning & Custom Filter";
    if (ImGui::Button(toggleLbl, ImVec2(availW, 0.0f))) {
        state.nrTuningExpanded = !state.nrTuningExpanded;
    }
    if (state.nrTuningExpanded) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::Combo("##nr_style", &vm.nrStyle, kNrStyles, IM_ARRAYSIZE(kNrStyles))) {
            markCustomEdit(true);
        }
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##nr_struct", &vm.nrLocalStructure, 0.0f, 2.0f, "Local Structure %.2f")) {
            markCustomEdit(false);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            notifyNrSaved();
        }
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##nr_tone", &vm.nrLocalTone, 0.0f, 2.0f, "Local Tone %.2f")) {
            markCustomEdit(false);
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            notifyNrSaved();
        }
        bool autoSkin = (vm.nrSkinStructure < 0.0f);
        if (ImGui::Checkbox("Auto Skin Structure", &autoSkin)) {
            vm.nrSkinStructure = autoSkin ? -1.0f : 0.35f;
            markCustomEdit(true);
        }
        if (!autoSkin) {
            ImGui::SetNextItemWidth(availW);
            if (ImGui::SliderFloat("##nr_skin", &vm.nrSkinStructure, 0.0f, 2.0f, "Skin Structure %.2f")) {
                markCustomEdit(false);
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                notifyNrSaved();
            }
        }
        if (ImGui::Checkbox("Auto Mask (Protect Faces / UI)", &vm.nrUseAutoMask)) {
            markCustomEdit(true);
        }
        if (ImGui::Button("Reset to VODKA Default", ImVec2(availW, 0.0f))) {
            applyPresetToVm(s6::optics::NrFilterPreset::Standard);
        }
    }
    ImGui::EndDisabled();
}

void RenderCaptureTab(RangefinderViewModel& vm,
                      const RangefinderCallbacks& cb,
                      RangefinderUiState& state,
                      float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;

    DrawSectionHeader("Multi-Pass Outputs", scale);
    if (ImGui::Checkbox("FP16 Linear EXR", &vm.captureExr)) { MarkDirty(cb); }
    ImGui::SameLine(availW * 0.52f);
    if (ImGui::Checkbox("16-bit TIFF", &vm.captureTiff)) { MarkDirty(cb); }

    if (ImGui::Checkbox("Lossless PNG", &vm.capturePng)) { MarkDirty(cb); }
    ImGui::SameLine(availW * 0.52f);
    if (ImGui::Checkbox("16-bit Depth TIF", &vm.captureDepth)) { MarkDirty(cb); }

    if (ImGui::Checkbox("2-Frame Cutout Mask", &vm.captureMask)) {
        if (vm.captureMask && vm.maskTarget == 0) {
            vm.maskTarget = 1; // a mask needs a target
        }
        MarkDirty(cb);
    }
    ImGui::SameLine(availW * 0.52f);
    if (ImGui::Checkbox("JSON Sidecar", &vm.captureMetadataJson)) { MarkDirty(cb); }

    if (vm.captureMask) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::Combo("Mask Target", &vm.maskTarget, kMaskTargets, IM_ARRAYSIZE(kMaskTargets))) {
            MarkDirty(cb);
        }
    }
    if (ImGui::Checkbox("Dual NR (_NR_OFF + _NR_ON)", &vm.captureDualNr)) { MarkDirty(cb); }

    if (!vm.captureDir.empty()) {
        ImGui::TextDisabled("%s", vm.captureDir.c_str());
    }
    if (ImGui::Button("Open Capture Folder", ImVec2(availW, 0.0f))) {
        if (cb.onOpenCaptureFolder) {
            cb.onOpenCaptureFolder();
        }
    }

    DrawSectionHeader("Hotsampling Resolution", scale);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##hs_preset", kHotsamplePresets[state.selectedHotsamplePreset].label)) {
        for (int i = 0; i < IM_ARRAYSIZE(kHotsamplePresets); ++i) {
            char line[48]{};
            std::snprintf(line, sizeof(line), "%s (%ux%u)",
                          kHotsamplePresets[i].label,
                          kHotsamplePresets[i].w,
                          kHotsamplePresets[i].h);
            if (ImGui::Selectable(line, state.selectedHotsamplePreset == i)) {
                state.selectedHotsamplePreset = i;
                state.customW = static_cast<int>(kHotsamplePresets[i].w);
                state.customH = static_cast<int>(kHotsamplePresets[i].h);
            }
        }
        ImGui::EndCombo();
    }

    ImGui::SetNextItemWidth(halfW);
    ImGui::InputInt("##hs_w", &state.customW, 0, 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(halfW);
    ImGui::InputInt("##hs_h", &state.customH, 0, 0);

    if (ImGui::Button("Apply Resize", ImVec2(halfW, 0.0f))) {
        const uint32_t w = static_cast<uint32_t>(std::clamp(state.customW, 320, 16384));
        const uint32_t h = static_cast<uint32_t>(std::clamp(state.customH, 200, 16384));
        vm.hotsampleW = w;
        vm.hotsampleH = h;
        if (cb.onApplyHotsample) {
            cb.onApplyHotsample(w, h);
        }
        MarkDirty(cb);
    }
    ImGui::SameLine();
    if (ImGui::Button("Restore Native", ImVec2(halfW, 0.0f))) {
        vm.hotsampleW = 0u;
        vm.hotsampleH = 0u;
        if (cb.onRestoreNativeRes) {
            cb.onRestoreNativeRes();
        }
        MarkDirty(cb);
    }

    DrawSectionHeader("Viewport Guards", scale);
    if (ImGui::Checkbox("Alt-Tab Focus-Loss Guard", &vm.focusLossGuard)) { MarkDirty(cb); }
    if (ImGui::Checkbox("Hide Minimap", &vm.gameHudHidden)) {
        if (cb.onToggleGameHud) { cb.onToggleGameHud(); }
        MarkDirty(cb);
    }
    if (ImGui::Checkbox("Telemetry Strip", &vm.telemetryVisible) && cb.onToggleTelemetry) { cb.onToggleTelemetry(); }
    if (ImGui::Checkbox("Local MCP Bridge (ShutterSIX MCP - Beta)", &vm.mcpEnabled)) { MarkDirty(cb); }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Opt-in BETA local-only Windows Named Pipe (\\\\.\\pipe\\ShutterSix_MCP_v1) for ShutterSIX MCP.\n100% free & zero network sockets. Lets Antigravity, OpenCode, Claude, Codex, Cursor frame and capture shots.");
    }
}

// A list of a catalogue in src/world/. True when the user picked an entry, also the one that is on already.
template <class Table>
bool PickFrom(const char* id, const Table& table, int& index) {
    bool picked = false;
    index = std::clamp(index, 0, static_cast<int>(table.size()) - 1);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo(id, table[static_cast<std::size_t>(index)].label, ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < static_cast<int>(table.size()); ++i) {
            if (ImGui::Selectable(table[static_cast<std::size_t>(i)].label, i == index)) {
                index = i;
                picked = true;
            }
        }
        ImGui::EndCombo();
    }
    return picked;
}

// Several marks at once: the list stays open, and None cleans the face.
bool PickMarks(uint32_t& marks) {
    using s6::world::kMarks;
    std::string preview;
    int count = 0;
    for (std::size_t i = 0; i < kMarks.size(); ++i) {
        if (marks & (1u << i)) {
            preview += (count++ ? ", " : "") + std::string(kMarks[i].label);
        }
    }
    if (count == 0) preview = "None";
    if (count > 2) preview = std::to_string(count) + " Marks";
    const uint32_t before = marks;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##studio_marks", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("None", marks == 0u)) marks = 0u;
        for (std::size_t i = 0; i < kMarks.size(); ++i) {
            if (ImGui::Selectable(kMarks[i].label, (marks & (1u << i)) != 0u, ImGuiSelectableFlags_NoAutoClosePopups)) marks ^= 1u << i;
        }
        ImGui::EndCombo();
    }
    return marks != before;
}

void RenderPeopleTab(RangefinderViewModel& vm,
                     const RangefinderCallbacks& cb,
                     RangefinderUiState& state,
                     float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float halfW = (availW - gap) * 0.5f;
    const float quarterW = (availW - 3.0f * gap) * 0.25f;
    const auto studio = [&](StudioOp op, int actor, int value = 0, float right = 0.0f, float away = 0.0f, float turnDeg = 0.0f) {
        // While a deleted row is still on screen the numbers of the people are about to move.
        if (cb.onStudio && !state.personRemoval.Pending()) cb.onStudio(op, actor, value, right, away, turnDeg);
    };

    DrawSectionHeader("People", scale);
    const int castCount = static_cast<int>(vm.cast.size());
    if (state.studioPickNew && castCount > state.studioCastSeen) {
        state.studioActor = castCount - 1;
        state.studioPickNew = false;
    }
    state.studioCastSeen = castCount;
    state.studioActor = std::clamp(state.studioActor, -1, castCount - 1);

    PickFrom("##studio_model", s6::world::kPedModels, state.studioModel);
    ImGui::BeginDisabled(castCount >= s6::drawer::kMaxCastRows);
    if (ImGui::Button("Add at Camera", ImVec2(halfW, 0.0f))) {
        studio(StudioOp::Add, 1, state.studioModel);
        state.studioPickNew = !state.personRemoval.Pending(); // the request is dropped while a delete waits
    }
    ImGui::SameLine();
    if (ImGui::Button("Add Beside", ImVec2(halfW, 0.0f))) {
        studio(StudioOp::Add, 0, state.studioModel);
        state.studioPickNew = !state.personRemoval.Pending();
    }
    ImGui::EndDisabled();

    // Row 0 is the character of the player, then the added people.
    std::vector<ListRow> rows{ { "Character", -1, false } };
    for (const CastMemberUi& member : vm.cast) rows.push_back({ member.name });
    const ListClick click = DrawList("##people", rows, state.studioActor + 1, "", scale);
    if (!state.personRemoval.Pending()) {
        if (click.select >= 0) state.studioActor = click.select - 1;
        if (click.remove > 0) {
            studio(StudioOp::Remove, click.remove - 1);
            state.personRemoval = { click.remove - 1, castCount, state.studioActor, ImGui::GetTime() + 1.0 };
        }
    }
    if (castCount == 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        ImGui::TextWrapped("Only your character: pick a model above and press Add.");
        ImGui::PopStyleColor();
    }

    DrawSectionHeader("Pose & Expression", scale);
    const int actor = std::clamp(state.studioActor, -1, castCount - 1);
    int pose = actor < 0 ? vm.characterPose : vm.cast[static_cast<std::size_t>(actor)].pose;
    int face = actor < 0 ? vm.characterFace : vm.cast[static_cast<std::size_t>(actor)].face;
    ImGui::TextUnformatted("Pose");
    if (PickFrom("##studio_pose", s6::world::kPoses, pose)) studio(StudioOp::Pose, actor, pose);
    ImGui::TextUnformatted("Expression");
    if (PickFrom("##studio_face", s6::world::kFaces, face)) studio(StudioOp::Face, actor, face);
    uint32_t marks = actor < 0 ? vm.characterMarks : vm.cast[static_cast<std::size_t>(actor)].marks;
    ImGui::TextUnformatted("Face Marks");
    if (PickMarks(marks)) studio(StudioOp::Marks, actor, static_cast<int>(marks));
    int right = actor < 0 ? vm.characterRightHand : vm.cast[static_cast<std::size_t>(actor)].rightHand;
    int left = actor < 0 ? vm.characterLeftHand : vm.cast[static_cast<std::size_t>(actor)].leftHand;
    ImGui::TextUnformatted("Right Hand - Beta");
    if (PickFrom("##studio_right", s6::world::kHandItems, right)) studio(StudioOp::RightHand, actor, right);
    ImGui::TextUnformatted("Left Hand - Beta");
    if (PickFrom("##studio_left", s6::world::kHandItems, left)) studio(StudioOp::LeftHand, actor, left);
    if (ImGui::Button("Left", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, -0.25f);
    ImGui::SameLine();
    if (ImGui::Button("Right", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, 0.25f);
    ImGui::SameLine();
    if (ImGui::Button("Closer", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, 0.0f, -0.25f);
    ImGui::SameLine();
    if (ImGui::Button("Away", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, 0.0f, 0.25f);
    if (ImGui::Button("Turn -15", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, 0.0f, 0.0f, -15.0f);
    ImGui::SameLine();
    if (ImGui::Button("Turn +15", ImVec2(quarterW, 0.0f))) studio(StudioOp::Move, actor, 0, 0.0f, 0.0f, 15.0f);
    ImGui::SameLine();
    if (ImGui::Button("Face Camera", ImVec2(halfW, 0.0f))) studio(StudioOp::FaceCamera, actor);
    if (ImGui::Button("Look at Camera", ImVec2(halfW, 0.0f))) studio(StudioOp::LookAtCamera, actor, 1);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turns the head and eyes toward the current camera position.");
    ImGui::SameLine();
    if (ImGui::Button("Clear Look", ImVec2(halfW, 0.0f))) studio(StudioOp::LookAtCamera, actor, 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stops looking at the camera and returns the gaze to normal.");
    ImGui::BeginDisabled(castCount == 0);
    if (ImGui::Button("Apply to Everyone", ImVec2(availW, 0.0f))) studio(StudioOp::Everyone, actor);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Everyone takes the pose, the expression, the face marks and the hand items of the selected person.");
    if (ConfirmButton("cast_clear", "Clear Cast", "Clear for Good?", ImVec2(availW, 0.0f))) studio(StudioOp::Clear, -1);
    ImGui::EndDisabled();
    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("Poses and people stay while FreeCam or Photo Mode is open, and 10 seconds more (3 for an Action of your character). 8 people at most.");
    ImGui::PopStyleColor();

    DrawSectionHeader("Actor Basics", scale);
    ImGui::Checkbox("Player Visible", &vm.playerVisible);
    ImGui::SameLine(availW * 0.52f);
    ImGui::Checkbox("Invulnerable", &vm.playerInvincible);
    ImGui::Checkbox("Freeze Nearby NPCs", &vm.freezeNpcs);

    if (ImGui::Button("Teleport Player Here", ImVec2(availW, 0.0f)) && cb.onTeleportPlayer) { cb.onTeleportPlayer(); }
}

void Headlights(RangefinderViewModel& vm, float scale) {
    constexpr const char* kLabels[] = { "Game##headlights", "On##headlights", "Off##headlights" };
    const float thirdW = (ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
    DrawSectionHeader("Headlights", scale);
    for (int i = 0; i < 3; ++i) {
        if (i > 0) ImGui::SameLine();
        if (ToggleChip(kLabels[i], vm.headlights == i, ImVec2(thirdW, 0.0f))) vm.headlights = i;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The vehicle in the middle of the picture. Else yours, or the last one you drove.");
    }
}

void RenderWorldTab(RangefinderViewModel& vm,
                    const RangefinderCallbacks& cb,
                    RangefinderUiState& state,
                    float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    const float thirdW = (availW - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;

    DrawSectionHeader("Time & Weather", scale);
    const int shownMinutes = static_cast<int>(s6::world::WrapHours(vm.timeOfDayHours) * 60.0f);
    char timeLabel[32]{};
    std::snprintf(timeLabel, sizeof(timeLabel), "%s %02d:%02d", vm.timeOverride ? "Time" : "Game Time",
                  shownMinutes / 60, shownMinutes % 60);
    const float resetW = std::round(54.0f * scale);
    const float besideResetW = availW - resetW - ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(besideResetW);
    if (ImGui::SliderFloat("##tod", &vm.timeOfDayHours, 0.0f, 23.99f, timeLabel)) {
        vm.timeOverride = true;
        MarkDirty(cb);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset##time", ImVec2(resetW, 0.0f))) {
        vm.timeOverride = false; // also stops the cycle
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Stops the cycle and returns to the time before your first change.");
    }
    int column = 0;
    for (const auto& moment : s6::world::DayMoments(vm.sunriseHours, vm.sunsetHours)) {
        if (column++ % 3 != 0) {
            ImGui::SameLine();
        }
        const bool shown = vm.timeOverride && std::fabs(vm.timeOfDayHours - moment.hours) < 0.01f;
        if (ToggleChip(moment.uiLabel, shown, ImVec2(thirdW, 0.0f))) {
            vm.timeOfDayHours = moment.hours;
            vm.timeOverride = true;
        }
    }
    ImGui::SetNextItemWidth(availW);
    ImGui::SliderFloat("##day_cycle", &vm.timeCycleSpeed, 0.0f, s6::world::kMaxCycleSpeed,
                       vm.timeCycleSpeed > 0.0f ? "Day/Night Cycle %.2f h/s" : "Day/Night Cycle Off");
    char curWeather[32]{};
    std::snprintf(curWeather, sizeof(curWeather), "Weather: %s",
                  vm.weatherIndex < 0 ? "Game" : s6::world::kWeathers[static_cast<std::size_t>(vm.weatherIndex)].uiLabel);
    ImGui::SetNextItemWidth(besideResetW);
    if (ImGui::BeginCombo("##weather", curWeather, ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable("Game", vm.weatherIndex < 0)) { vm.weatherIndex = s6::world::kGameWeather; }
        for (int i = 0; i < s6::world::kWeatherCount; ++i) {
            if (ImGui::Selectable(s6::world::kWeathers[static_cast<std::size_t>(i)].uiLabel, vm.weatherIndex == i)) {
                vm.weatherIndex = i;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const bool resetWeather = ImGui::Button("Reset##weather", ImVec2(resetW, 0.0f));
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Returns to the weather before your first change. Clears wetness and puddles.");
    }
    ImGui::SetNextItemWidth(halfW);
    ImGui::SliderFloat("##wet", &vm.wetness, 0.0f, 1.0f, "Wetness %.2f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(halfW);
    ImGui::SliderFloat("##pud", &vm.puddles, 0.0f, 1.0f, "Puddles %.2f");
    if (resetWeather) { // after the sliders, so that they never show -1
        vm.weatherIndex = s6::world::kGameWeather;
        vm.wetness = -1.0f;
        vm.puddles = -1.0f;
    }
    if (ImGui::Button("Give Time and Weather Back to the Game", ImVec2(availW, 0.0f)) && cb.onReleaseWorld) {
        cb.onReleaseWorld();
    }

    Headlights(vm, scale);

    DrawSectionHeader("Staged Situations", scale);
    PickFrom("##situation", s6::world::kSituations, state.studioSituation);
    if (ImGui::Button("Set Up Around Character", ImVec2(availW, 0.0f))) {
        if (cb.onStudio) cb.onStudio(StudioOp::Stage, -1, state.studioSituation, 0.0f, 0.0f, 0.0f);
        state.studioActor = -1;
        state.studioPickNew = false;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Places a cast, a camera, lights, a time and a weather around your character.\n"
                          "It replaces the current cast and lights. Change what you want, then save it as a scene.");
    }

    DrawSectionHeader("Saved Scenes", scale);
    ImGui::SetNextItemWidth(availW);
    ImGui::InputTextWithHint("##new_scene", "Scene name", state.newSceneName, sizeof(state.newSceneName));
    if (ImGui::Button("Save Scene", ImVec2(availW, 0.0f)) && cb.onSceneSave) {
        cb.onSceneSave(state.newSceneName);
        state.selectedScene = static_cast<int>(vm.sceneNames.size()); // the new one
        state.sceneToDelete = -1;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Stores camera, time, weather, filter, LUT, lens effects, lights, pose, expression, cast and stage.");
    }

    const int count = static_cast<int>(vm.sceneNames.size());
    if (count == 0) {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        ImGui::TextWrapped("No scene yet.");
        ImGui::PopStyleColor();
        return;
    }
    const int selected = std::clamp(state.selectedScene, 0, count - 1);
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##scene_sel", vm.sceneNames[static_cast<std::size_t>(selected)].c_str(), ImGuiComboFlags_HeightLarge)) {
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
    if (ImGui::Button("Load Here", ImVec2(halfW, 0.0f)) && cb.onSceneLoad) { cb.onSceneLoad(selected, true); }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Places the camera, the lights and the cast around your character, where it stands now.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Load at Origin", ImVec2(halfW, 0.0f)) && cb.onSceneLoad) { cb.onSceneLoad(selected, false); }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Places the camera and the lights where you saved the scene.\nYour character does not move. "
                          "The cast comes only within 60 m of that place.");
    }
    const bool confirm = state.sceneToDelete == selected;
    if (ImGui::Button(confirm ? "Delete for Good?###scene_del" : "Delete###scene_del", ImVec2(availW, 0.0f)) && cb.onSceneDelete) {
        if (confirm) {
            cb.onSceneDelete(selected);
        }
        state.sceneToDelete = confirm ? -1 : selected;
    }
}

void RenderMotionTab(RangefinderViewModel& vm,
                     const RangefinderCallbacks& cb,
                     RangefinderUiState& state,
                     float scale) {
    const float availW = ImGui::GetContentRegionAvail().x;
    const float halfW = (availW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    const float thirdW = (availW - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;

    // Video shot: one move from a start camera
    DrawSectionHeader("Video Shot", scale);
    const auto shotType = static_cast<s6::paths::ShotType>(std::clamp(vm.shotType, 0, s6::paths::kShotTypeCount - 1));
    if (ToggleChip("Set Start", vm.shotHasStart, ImVec2(halfW, 0.0f)) && cb.onShotSetStart) { cb.onShotSetStart(); }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Stores the current camera as the first image of the shot.");
    }
    ImGui::SameLine();
    if (ToggleChip("Set End", vm.shotHasEnd && shotType == s6::paths::ShotType::Free, ImVec2(halfW, 0.0f)) && cb.onShotSetEnd) {
        cb.onShotSetEnd();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Stores the current camera as the last image and selects Free A > B.\nThe other shots need no end.");
    }
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##shot_type", s6::paths::kShotTypes[static_cast<std::size_t>(shotType)].uiLabel,
                          ImGuiComboFlags_HeightLarge)) {
        for (int i = 0; i < s6::paths::kShotTypeCount; ++i) {
            if (ImGui::Selectable(s6::paths::kShotTypes[static_cast<std::size_t>(i)].uiLabel, vm.shotType == i)) {
                vm.shotType = i;
            }
        }
        ImGui::EndCombo();
    }
    if (s6::paths::IsOrbit(shotType)) {
        ImGui::SetNextItemWidth(availW);
        ImGui::SliderFloat("##shot_angle", &vm.shotAngleDeg, 5.0f, 360.0f, "Angle %.0f deg");
    } else if (shotType != s6::paths::ShotType::Free) {
        ImGui::SetNextItemWidth(availW);
        ImGui::SliderFloat("##shot_dist", &vm.shotDistanceM, 0.1f, s6::paths::kMaxShotDistanceM, "Distance %.1f m",
                           ImGuiSliderFlags_Logarithmic);
    }
    ImGui::SetNextItemWidth(availW);
    ImGui::SliderFloat("##shot_dur", &vm.shotDurationSec, s6::paths::kMinShotSec, s6::paths::kMaxShotSec, "Duration %.1f s",
                       ImGuiSliderFlags_Logarithmic);
    ImGui::Checkbox("Soft Start and Stop", &vm.shotEase);
    const bool shotReady = vm.shotHasStart && (shotType != s6::paths::ShotType::Free || vm.shotHasEnd);
    if (shotReady) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##shot_preview", &vm.shotPreviewT, 0.0f, vm.shotDurationSec, "Preview %.2f s") && cb.onShotPreview) {
            cb.onShotPreview(vm.shotPreviewT);
        }
        if (ToggleChip(vm.shotPlaying ? "Stop Shot" : "Play Shot", vm.shotPlaying, ImVec2(halfW, 0.0f)) && cb.onShotTogglePlay) {
            cb.onShotTogglePlay();
        }
        ImGui::SameLine();
        if (ImGui::Button("Keep as Path", ImVec2(halfW, 0.0f)) && cb.onShotKeep) { cb.onShotKeep(); }
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
        ImGui::TextWrapped("%s", vm.shotHasStart ? "Frame the last image, then press Set End."
                                                 : "Frame the first image with FreeCam, then press Set Start.");
        ImGui::PopStyleColor();
    }

    // Camera Paths (Dolly Cam)
    DrawSectionHeader("Camera Paths (Catmull-Rom)", scale);
    const char* curPath = (vm.activePathIndex >= 0 && static_cast<std::size_t>(vm.activePathIndex) < vm.pathNames.size())
                              ? vm.pathNames[static_cast<std::size_t>(vm.activePathIndex)].c_str()
                              : "(No Path)";
    ImGui::SetNextItemWidth(availW);
    if (ImGui::BeginCombo("##path_sel", curPath)) {
        for (std::size_t i = 0; i < vm.pathNames.size(); ++i) {
            if (ImGui::Selectable(vm.pathNames[i].c_str(), vm.activePathIndex == static_cast<int>(i))) {
                vm.activePathIndex = static_cast<int>(i);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(availW - 98.0f * scale - 2.0f * ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##new_path", "Path name", state.newPathName, sizeof(state.newPathName));
    ImGui::SameLine();
    if (ImGui::Button("Create", ImVec2(50.0f * scale, 0.0f))) {
        if (cb.onPathCreate) {
            cb.onPathCreate(state.newPathName[0] ? state.newPathName : "Path");
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Del", ImVec2(48.0f * scale, 0.0f))) {
        if (cb.onPathDelete && vm.activePathIndex >= 0) {
            cb.onPathDelete(vm.activePathIndex);
        }
    }

    if (ImGui::Button("Append", ImVec2(halfW, 0.0f)) && cb.onPathAppendNode) { cb.onPathAppendNode(); }
    ImGui::SameLine();
    if (ImGui::Button("Insert", ImVec2(halfW, 0.0f)) && cb.onPathInsertNode) { cb.onPathInsertNode(); }
    if (ImGui::Button("Replace", ImVec2(halfW, 0.0f)) && cb.onPathReplaceNode) { cb.onPathReplaceNode(); }
    ImGui::SameLine();
    if (ImGui::Button("Delete Node", ImVec2(halfW, 0.0f)) && cb.onPathDeleteNode) { cb.onPathDeleteNode(); }

    ImGui::SetNextItemWidth(availW);
    ImGui::SliderFloat("##node_dur", &vm.nodeDurationSec, 0.1f, 30.0f, "New Node Lasts %.1f s", ImGuiSliderFlags_Logarithmic);

    if (vm.pathTotalDuration > 0.0f) {
        ImGui::SetNextItemWidth(availW);
        if (ImGui::SliderFloat("##scrub", &vm.pathScrubT, 0.0f, vm.pathTotalDuration, "Scrub %.2f s")) {
            if (cb.onPathScrub) {
                cb.onPathScrub(vm.pathScrubT);
            }
        }
    }
    if (ToggleChip(vm.pathPlaying ? "Stop Path" : "Play Path", vm.pathPlaying, ImVec2(thirdW, 0.0f))) {
        vm.pathPlaying = !vm.pathPlaying;
        if (cb.onPathTogglePlay) {
            cb.onPathTogglePlay();
        }
    }
    ImGui::SameLine();
    if (ToggleChip("Loop", vm.pathLoop, ImVec2(thirdW, 0.0f))) { vm.pathLoop = !vm.pathLoop; }
    ImGui::SameLine();
    if (ToggleChip("Player Rel", vm.pathPlayerRelative, ImVec2(thirdW, 0.0f))) {
        vm.pathPlayerRelative = !vm.pathPlayerRelative;
        MarkDirty(cb);
    }

    ImGui::SetNextItemWidth(availW);
    ImGui::SliderFloat("##shake_amp", &vm.shakeAmplitude, 0.0f, 0.5f, "Shake Amp %.3f m");
    ImGui::SetNextItemWidth(availW);
    ImGui::SliderFloat("##shake_freq", &vm.shakeFrequency, 0.2f, 5.0f, "Shake Freq %.2f Hz");

    if (ImGui::Button("Save Paths", ImVec2(halfW, 0.0f)) && cb.onPathSaveJson) { cb.onPathSaveJson(); }
    ImGui::SameLine();
    if (ImGui::Button("Load Paths", ImVec2(halfW, 0.0f)) && cb.onPathLoadJson) { cb.onPathLoadJson(); }
}

uint32_t PollPressedKey() {
    for (uint32_t vk = 0x08u; vk <= 0xFEu; ++vk) {
        if (s6::keys::IsBindableVk(vk) && vicesuite::RawKeyDown(static_cast<int>(vk))) {
            return vk;
        }
    }
    return 0u;
}

void RenderKeysTab(RangefinderViewModel& vm, RangefinderUiState& state, float scale) {
    if (vm.dataDir.empty()) {
        ImGui::TextColored(Palette::kInkMuted, "Key bindings are not available.");
        return;
    }
    if (!state.keysLoaded) {
        state.keyRows = s6::keys::LoadRows(vm.dataDir);
        state.keysLoaded = true;
    }

    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("Click a key, then press the new one. Esc cancels.");
    ImGui::PopStyleColor();

    const float availW = ImGui::GetContentRegionAvail().x;
    const float btnW = std::round(118.0f * scale);
    const char* group = nullptr;
    for (size_t i = 0; i < state.keyRows.size(); ++i) {
        const s6::keys::Row& row = state.keyRows[i];
        if (group == nullptr || std::strcmp(group, row.group) != 0) {
            group = row.group;
            DrawSectionHeader(group, scale);
        }
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(row.conflict ? Palette::kStateWarn : Palette::kInkPrimary, "%s", row.label);
        ImGui::SameLine(availW - btnW);
        const bool listening = (state.keyListening == static_cast<int>(i));
        char text[48]{};
        if (listening) {
            std::snprintf(text, sizeof(text), "Press a key...");
        } else {
            std::snprintf(text, sizeof(text), "%s%s", row.prefix.c_str(), row.name.c_str());
        }
        if (ImGui::Button(text, ImVec2(btnW, 0.0f))) {
            state.keyListening = static_cast<int>(i);
            state.keyArmed = false;
        }
        if (row.conflict && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Another action uses the same key.");
        }
        ImGui::PopID();
    }

    ImGui::Dummy(ImVec2(0.0f, std::round(6.0f * scale)));
    if (ImGui::Button("Reset all to defaults", ImVec2(availW, 0.0f))) {
        s6::keys::ResetAll(vm.dataDir);
        state.keyListening = -1;
        state.keysLoaded = false;
    }
    ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkMuted);
    ImGui::TextWrapped("Fixed: F1-F4 and Numpad 5 recall a camera slot, Ctrl + the same key saves it. Orange names share a key with another action.");
    ImGui::PopStyleColor();

    if (state.keyListening >= 0 && static_cast<size_t>(state.keyListening) < state.keyRows.size()) {
        const bool esc = vicesuite::RawKeyDown(VK_ESCAPE);
        const uint32_t pressed = PollPressedKey();
        if (!state.keyArmed) {
            state.keyArmed = (!esc && pressed == 0u); // ignore the key that was already down at the click
        } else if (esc) {
            state.keyListening = -1;
            state.keyHold = true;
        } else if (pressed != 0u) {
            (void)s6::keys::SetBinding(vm.dataDir, static_cast<size_t>(state.keyListening), pressed);
            state.keyListening = -1;
            state.keyHold = true;
            state.keysLoaded = false;
        }
    }
}

} // namespace

void RangefinderViewModel::SyncFromIpc(const s6::ipc::ShutterSixIpcBlock& ipc) noexcept {
    isReshadePipe = (ipc.pipeFlags & s6::ipc::PipeFlags::kReshadeActive) != 0u;
    nrDetected = (ipc.nrDetected != 0u) || ((ipc.pipeFlags & s6::ipc::PipeFlags::kDlss5NrDetected) != 0u);
    lutLoaded = (ipc.pipeFlags & s6::ipc::PipeFlags::kLutLoaded) != 0u;
    captureBusy = (ipc.pipeFlags & s6::ipc::PipeFlags::kCaptureBusy) != 0u;

    freecamActive = (ipc.uiFlags & s6::ipc::UiFlags::kFreecamActive) != 0u;
    drawerOpen = (ipc.uiFlags & s6::ipc::UiFlags::kDrawerOpen) != 0u;
    telemetryVisible = (ipc.uiFlags & s6::ipc::UiFlags::kTelemetryVisible) != 0u;
    gameHudHidden = (ipc.uiFlags & s6::ipc::UiFlags::kGameHudHidden) != 0u;
    nativeDofDisabled = (ipc.uiFlags & s6::ipc::UiFlags::kNativeDofDisabled) != 0u;
    letterboxRemoved = (ipc.uiFlags & s6::ipc::UiFlags::kLetterboxRemoved) != 0u;
    focusLossGuard = (ipc.uiFlags & s6::ipc::UiFlags::kFocusLossGuard) != 0u;
    mcpBridgeActive = (ipc.uiFlags & s6::ipc::UiFlags::kMcpBridgeActive) != 0u;
    mcpClientConnected = (ipc.uiFlags & s6::ipc::UiFlags::kMcpClientConnected) != 0u;
    timePaused = (ipc.uiFlags & s6::ipc::UiFlags::kTimePaused) != 0u;
    cutscenePlaying = (ipc.uiFlags & s6::ipc::UiFlags::kCutscenePlaying) != 0u;
    cutsceneAutoPause = (ipc.uiFlags & s6::ipc::UiFlags::kCutsceneAutoPause) != 0u;
    pathPlayerRelative = (ipc.uiFlags & s6::ipc::UiFlags::kPlayerRelativePath) != 0u;
    bypassAllShaders = (ipc.uiFlags & s6::ipc::UiFlags::kBypassAllShaders) != 0u;

    captureExr = (ipc.captureFlags & s6::ipc::CaptureFlags::kExr) != 0u;
    captureTiff = (ipc.captureFlags & s6::ipc::CaptureFlags::kTiff) != 0u;
    capturePng = (ipc.captureFlags & s6::ipc::CaptureFlags::kPng) != 0u;
    captureDepth = (ipc.captureFlags & s6::ipc::CaptureFlags::kDepth) != 0u;
    captureMask = (ipc.captureFlags & s6::ipc::CaptureFlags::kMask) != 0u;
    captureDualNr = (ipc.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u;
    captureMetadataJson = (ipc.captureFlags & s6::ipc::CaptureFlags::kMetadataJson) != 0u;

    pos[0] = ipc.pos[0]; pos[1] = ipc.pos[1]; pos[2] = ipc.pos[2];
    rot[0] = ipc.rot[0]; rot[1] = ipc.rot[1]; rot[2] = ipc.rot[2];
    vFovDeg = ipc.vFovDeg;
    focalMm = ipc.focalMm;
    nearClip = ipc.nearClip;
    timeScale = ipc.timeScale;
    timeOfDayHours = ipc.timeOfDayHours;
    hotsampleW = ipc.hotsampleW;
    hotsampleH = ipc.hotsampleH;
    nativeW = ipc.nativeW;
    nativeH = ipc.nativeH;

    fisheyeMode = ipc.fisheyeMode;
    fisheyeStrength = ipc.fisheyeStrength;
    fisheyeCircular = ipc.fisheyeCircular != 0u;
    fisheyeChromatic = ipc.fisheyeChromatic;
    opticalDofEnabled = ipc.opticalDofEnabled != 0u;
    dofFocusDist = ipc.dofFocusDist;
    dofApertureFStop = ipc.dofApertureFStop;
    dofFocusUv[0] = ipc.dofFocusUv[0];
    dofFocusUv[1] = ipc.dofFocusUv[1];
    selectedLutIndex = ipc.lutIndex;
    lutIntensity = ipc.lutIntensity;
    grainIntensity = ipc.grainIntensity;
    vignetteIntensity = ipc.vignetteIntensity;

    nrMode = ipc.nrMode;
    nrWarmupFrames = static_cast<int>(ipc.nrWarmupFrames);
    nrIntensity = ipc.nrIntensity;
    nrFilterPreset = static_cast<int>(ipc.nrFilterPreset);
    nrPasses = std::clamp(static_cast<int>(ipc.nrPasses), 1, s6::optics::kMaxNrPasses);
    nrStyle = std::clamp(static_cast<int>(ipc.nrStyle), 0, static_cast<int>(s6::optics::NrStyle::Count) - 1);
    nrLocalStructure = ipc.nrLocalStructure;
    nrLocalTone = ipc.nrLocalTone;
    nrSkinStructure = ipc.nrSkinStructure;
    nrUseAutoMask = (ipc.nrFilterFlags & s6::optics::NrFilterFlags::kUseAutoMask) != 0u;
    nrMultipassCaptureOnly = (ipc.nrFilterFlags & s6::optics::NrFilterFlags::kMultipassCaptureOnly) != 0u;
    nrOverrideTuning = (ipc.nrFilterFlags & s6::optics::NrFilterFlags::kOverrideTuning) != 0u;
    nrAllowStandalone = (ipc.nrFilterFlags & s6::optics::NrFilterFlags::kAllowStandalone) != 0u;
    nrActivePasses = static_cast<int>(ipc.nrActivePasses);
    nrHookState = ipc.nrHookState;
    maskTarget = static_cast<int>(ipc.maskTarget);

    activeLutName = ipc.activeLutName;
    captureDir = ipc.captureDir;

    frameGuidePreset = s6::optics::ClampFrameGuideIndex(static_cast<int>(ipc.frameGuidePreset));
    guideRuleOfThirds = (ipc.frameGuideFlags & s6::ipc::FrameGuideFlags::kRuleOfThirds) != 0u;
    guideCenterMark = (ipc.frameGuideFlags & s6::ipc::FrameGuideFlags::kCenterMark) != 0u;
    photoFilterIndex = s6::optics::ClampPhotoFilterIndex(static_cast<int>(ipc.photoFilterIndex));
    photoFilterStrength = std::clamp(static_cast<float>(ipc.photoFilterStrengthPct) / 100.0f, 0.0f, 1.0f);
    updateMajor = ipc.updateMajor;
    updateMinor = ipc.updateMinor;
    updatePatch = ipc.updatePatch;
}

void RangefinderViewModel::WriteToIpc(s6::ipc::ShutterSixIpcBlock& ipc) const noexcept {
    uint32_t ui = 0u;
    if (freecamActive) ui |= s6::ipc::UiFlags::kFreecamActive;
    if (drawerOpen) ui |= s6::ipc::UiFlags::kDrawerOpen;
    if (telemetryVisible) ui |= s6::ipc::UiFlags::kTelemetryVisible;
    if (gameHudHidden) ui |= s6::ipc::UiFlags::kGameHudHidden;
    if (nativeDofDisabled) ui |= s6::ipc::UiFlags::kNativeDofDisabled;
    if (letterboxRemoved) ui |= s6::ipc::UiFlags::kLetterboxRemoved;
    if (focusLossGuard) ui |= s6::ipc::UiFlags::kFocusLossGuard;
    if (mcpBridgeActive) ui |= s6::ipc::UiFlags::kMcpBridgeActive;
    if (mcpClientConnected) ui |= s6::ipc::UiFlags::kMcpClientConnected;
    if (timePaused) ui |= s6::ipc::UiFlags::kTimePaused;
    if (cutscenePlaying) ui |= s6::ipc::UiFlags::kCutscenePlaying;
    if (cutsceneAutoPause) ui |= s6::ipc::UiFlags::kCutsceneAutoPause;
    if (pathPlayerRelative) ui |= s6::ipc::UiFlags::kPlayerRelativePath;
    if (bypassAllShaders) ui |= s6::ipc::UiFlags::kBypassAllShaders;
    if (keyCapture) ui |= s6::ipc::UiFlags::kKeyCaptureActive;
    ipc.uiFlags = ui;

    uint32_t cap = 0u;
    if (captureExr) cap |= s6::ipc::CaptureFlags::kExr;
    if (captureTiff) cap |= s6::ipc::CaptureFlags::kTiff;
    if (capturePng) cap |= s6::ipc::CaptureFlags::kPng;
    if (captureDepth) cap |= s6::ipc::CaptureFlags::kDepth;
    if (captureMask) cap |= s6::ipc::CaptureFlags::kMask;
    if (captureDualNr) cap |= s6::ipc::CaptureFlags::kDualNr;
    if (captureMetadataJson) cap |= s6::ipc::CaptureFlags::kMetadataJson;
    ipc.captureFlags = cap;

    ipc.pos[0] = pos[0]; ipc.pos[1] = pos[1]; ipc.pos[2] = pos[2];
    ipc.rot[0] = rot[0]; ipc.rot[1] = rot[1]; ipc.rot[2] = rot[2];
    ipc.vFovDeg = vFovDeg;
    ipc.focalMm = focalMm;
    ipc.nearClip = nearClip;
    ipc.timeScale = timeScale;
    ipc.timeOfDayHours = timeOfDayHours;
    ipc.hotsampleW = hotsampleW;
    ipc.hotsampleH = hotsampleH;

    ipc.fisheyeMode = fisheyeMode;
    ipc.fisheyeStrength = fisheyeStrength;
    ipc.fisheyeCircular = fisheyeCircular ? 1u : 0u;
    ipc.fisheyeChromatic = fisheyeChromatic;
    ipc.opticalDofEnabled = opticalDofEnabled ? 1u : 0u;
    ipc.dofFocusDist = dofFocusDist;
    ipc.dofApertureFStop = dofApertureFStop;
    ipc.dofFocusUv[0] = dofFocusUv[0];
    ipc.dofFocusUv[1] = dofFocusUv[1];
    ipc.lutIndex = selectedLutIndex;
    ipc.lutIntensity = lutIntensity;
    ipc.grainIntensity = grainIntensity;
    ipc.vignetteIntensity = vignetteIntensity;

    ipc.nrMode = nrMode;
    ipc.nrWarmupFrames = static_cast<uint32_t>(std::max(1, nrWarmupFrames));
    ipc.nrIntensity = nrIntensity;
    ipc.nrFilterPreset = static_cast<uint8_t>(std::clamp(nrFilterPreset, 0, static_cast<int>(s6::optics::NrFilterPreset::Count) - 1));
    ipc.nrPasses = static_cast<uint8_t>(std::clamp(nrPasses, 1, s6::optics::kMaxNrPasses));
    ipc.nrStyle = static_cast<uint8_t>(std::clamp(nrStyle, 0, static_cast<int>(s6::optics::NrStyle::Count) - 1));
    ipc.nrLocalStructure = std::clamp(nrLocalStructure, 0.0f, 2.0f);
    ipc.nrLocalTone = std::clamp(nrLocalTone, 0.0f, 2.0f);
    ipc.nrSkinStructure = (nrSkinStructure < 0.0f) ? -1.0f : std::clamp(nrSkinStructure, 0.0f, 2.0f);
    {
        s6::optics::NrFilterSettings f{};
        f.useAutoMask = nrUseAutoMask;
        f.multipassCaptureOnly = nrMultipassCaptureOnly;
        f.overrideTuning = nrOverrideTuning;
        f.allowStandalone = nrAllowStandalone;
        ipc.nrFilterFlags = s6::optics::PackNrFilterFlags(f);
    }
    ipc.maskTarget = static_cast<uint32_t>(std::clamp(maskTarget, 0, 3));

    s6::ipc::SetFixedString(ipc.activeLutName, sizeof(ipc.activeLutName), activeLutName.c_str());
    s6::ipc::SetFixedString(ipc.captureDir, sizeof(ipc.captureDir), captureDir.c_str());

    ipc.frameGuidePreset = static_cast<uint8_t>(s6::optics::ClampFrameGuideIndex(frameGuidePreset));
    ipc.frameGuideFlags =
        (guideRuleOfThirds ? s6::ipc::FrameGuideFlags::kRuleOfThirds : 0u) |
        (guideCenterMark ? s6::ipc::FrameGuideFlags::kCenterMark : 0u);
    ipc.photoFilterIndex = static_cast<uint8_t>(s6::optics::ClampPhotoFilterIndex(photoFilterIndex));
    ipc.photoFilterStrengthPct =
        static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(photoFilterStrength * 100.0f)), 0, 100));
    ipc.updateMajor = updateMajor;
    ipc.updateMinor = updateMinor;
    ipc.updatePatch = updatePatch;
}

void PushToast(const char* label,
               const char* value,
               ToastTone tone,
               const char* dedupeKey) {
    if (!label || !label[0]) {
        return;
    }
    const char* safeVal = value ? value : "";
    const std::string key = (dedupeKey && dedupeKey[0]) ? std::string(dedupeKey) : std::string(label);
    const auto now = std::chrono::steady_clock::now();

    std::lock_guard<std::mutex> lock(g_toastMutex);
    for (auto it = g_toasts.begin(); it != g_toasts.end(); ++it) {
        if (it->dedupeKey == key) {
            ToastEntry updated = std::move(*it);
            g_toasts.erase(it);
            updated.label = label;
            updated.value = safeVal;
            updated.tone = tone;
            updated.createdAt = now;
            g_toasts.push_back(std::move(updated));
            return;
        }
    }

    constexpr std::size_t kMaxVisibleToasts = 4u;
    if (g_toasts.size() >= kMaxVisibleToasts) {
        g_toasts.erase(g_toasts.begin());
    }

    ToastEntry e{};
    e.label = label;
    e.value = safeVal;
    e.dedupeKey = key;
    e.tone = tone;
    e.createdAt = now;
    g_toasts.push_back(std::move(e));
}

void RenderUpdateCard(uint8_t major,
                      uint8_t minor,
                      uint8_t patch,
                      bool drawerOpen,
                      bool captureBusy,
                      float uiScale,
                      uint32_t viewportW,
                      ImFont* monoFont) {
    const int curFrame = ImGui::GetFrameCount();
    if (curFrame == g_lastUpdateCardFrame) {
        return;
    }
    g_lastUpdateCardFrame = curFrame;
    g_updateCardBottomInset = 0.0f;

    const uint32_t packed =
        (static_cast<uint32_t>(major) << 16) |
        (static_cast<uint32_t>(minor) << 8) |
        static_cast<uint32_t>(patch);
    if (packed == 0u || captureBusy) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (g_updateCardVersion != packed) {
        g_updateCardVersion = packed;
        g_updateCardStart = now;
    }

    constexpr float kFadeInSec = 0.20f;
    constexpr float kHoldSec = 10.0f;
    constexpr float kFadeOutSec = 0.40f;
    constexpr float kTotalSec = kFadeInSec + kHoldSec + kFadeOutSec;

    const float age = std::chrono::duration<float>(now - g_updateCardStart).count();
    if (age >= kTotalSec) {
        return;
    }

    float alpha = 1.0f;
    if (age < kFadeInSec) {
        alpha = std::clamp(age / kFadeInSec, 0.0f, 1.0f);
    } else if (age > (kFadeInSec + kHoldSec)) {
        alpha = std::clamp(1.0f - (age - kFadeInSec - kHoldSec) / kFadeOutSec, 0.0f, 1.0f);
    }
    if (alpha <= 0.01f) {
        return;
    }

    const int secsLeft = std::max(1, static_cast<int>(std::ceil(std::max(0.0f, (kFadeInSec + kHoldSec) - age))));

    char titleStr[] = "ShutterSix Update";
    char hideStr[32]{};
    std::snprintf(hideStr, sizeof(hideStr), "(hiding in %d s)", secsLeft);
    char verStr[80]{};
#ifdef SHUTTERSIX_VERSION_STRING
    std::snprintf(verStr, sizeof(verStr), "v%u.%u.%u available (installed: v%s)",
                  major, minor, patch, SHUTTERSIX_VERSION_STRING);
#else
    std::snprintf(verStr, sizeof(verStr), "v%u.%u.%u available (installed: v%s)",
                  major, minor, patch, VICECAM_VERSION_STRING);
#endif
    const char* footStr = "Download the latest release on GitHub";

    const float scale = std::clamp(uiScale, 0.75f, 2.25f);
    const float vpW = viewportW > 0u ? static_cast<float>(viewportW) : std::max(1.0f, ImGui::GetIO().DisplaySize.x);
    const float drawerOffset = drawerOpen ? std::min(vpW - 16.0f, std::round(320.0f * scale)) : 0.0f;
    const float margin = std::round(14.0f * scale);
    const float barW = std::max(3.0f, std::round(4.0f * scale));
    const float padLeft = std::round(14.0f * scale);
    const float padRight = std::round(16.0f * scale);
    const float padY = std::round(12.0f * scale);
    const float titleGap = std::round(24.0f * scale);
    const float lineGap1 = std::round(9.0f * scale);
    const float lineGap2 = std::round(6.0f * scale);
    const float rounding = std::round(6.0f * scale);

    const float titleSize = std::round(15.0f * scale);
    const float metaSize = std::round(12.0f * scale);
    const float bodySize = std::round(13.0f * scale);
    const float footSize = std::round(12.5f * scale);

    ImFont* font = monoFont ? monoFont : ImGui::GetFont();
    const ImVec2 tSz = font->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, titleStr);
    const ImVec2 hSz = font->CalcTextSizeA(metaSize, FLT_MAX, 0.0f, hideStr);
    const ImVec2 vSz = font->CalcTextSizeA(bodySize, FLT_MAX, 0.0f, verStr);
    const ImVec2 fSz = font->CalcTextSizeA(footSize, FLT_MAX, 0.0f, footStr);

    const float row1W = tSz.x + titleGap + hSz.x;
    const float innerW = std::max({ row1W, vSz.x, fSz.x });
    const float cardW = std::round(barW + padLeft + innerW + padRight);
    const float cardH = std::round(padY + tSz.y + lineGap1 + vSz.y + lineGap2 + fSz.y + padY);

    const float x1 = vpW - drawerOffset - margin;
    const float y0 = margin + g_toastTopInset;
    const ImVec2 p0(x1 - cardW, y0);
    const ImVec2 p1(x1, y0 + cardH);

    const ImU32 bgCol = IM_COL32(20, 22, 26, static_cast<int>(std::lround(234.0f * alpha)));
    const ImU32 brdCol = IM_COL32(255, 255, 255, static_cast<int>(std::lround(32.0f * alpha)));
    const ImU32 accentCol = IM_COL32(194, 65, 45, static_cast<int>(std::lround(255.0f * alpha))); // Leica red #C2412D
    const ImU32 titleCol = IM_COL32(240, 242, 246, static_cast<int>(std::lround(255.0f * alpha)));
    const ImU32 metaCol = IM_COL32(148, 156, 170, static_cast<int>(std::lround(255.0f * alpha)));
    const ImU32 bodyCol = IM_COL32(210, 214, 222, static_cast<int>(std::lround(255.0f * alpha)));
    const ImU32 footCol = IM_COL32(150, 160, 176, static_cast<int>(std::lround(255.0f * alpha)));

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, bgCol, rounding);
    dl->AddRectFilled(p0, ImVec2(p0.x + barW, p1.y), accentCol, rounding, ImDrawFlags_RoundCornersLeft);
    dl->AddRect(p0, p1, brdCol, rounding, 0, 1.0f);

    const float tx = p0.x + barW + padLeft;
    float ty = p0.y + padY;
    dl->AddText(font, titleSize, ImVec2(tx, ty), titleCol, titleStr);
    const float hx = p1.x - padRight - hSz.x;
    const float hy = ty + std::max(0.0f, (tSz.y - hSz.y) * 0.5f);
    dl->AddText(font, metaSize, ImVec2(hx, hy), metaCol, hideStr);

    ty += tSz.y + lineGap1;
    dl->AddText(font, bodySize, ImVec2(tx, ty), bodyCol, verStr);

    ty += vSz.y + lineGap2;
    dl->AddText(font, footSize, ImVec2(tx, ty), footCol, footStr);

    g_updateCardBottomInset = cardH + std::round(8.0f * scale);
}

void RenderToasts(bool drawerOpen,
                  bool captureBusy,
                  float uiScale,
                  uint32_t viewportW,
                  ImFont* monoFont) {
    if (captureBusy) {
        return; // Never draw toasts inside captured screenshots
    }

    const int curFrame = ImGui::GetFrameCount();
    if (curFrame == g_lastToastRenderFrame) {
        return; // Deduplicate if both RenderOverlay and RenderTelemetryStrip run on the same frame
    }
    g_lastToastRenderFrame = curFrame;

    constexpr float kFadeInSec = 0.12f;
    constexpr float kHoldSec = 1.80f;
    constexpr float kFadeOutSec = 0.35f;
    constexpr float kTotalSec = kFadeInSec + kHoldSec + kFadeOutSec;

    const auto now = std::chrono::steady_clock::now();
    std::vector<ToastEntry> snapshot;
    {
        std::lock_guard<std::mutex> lock(g_toastMutex);
        g_toasts.erase(
            std::remove_if(g_toasts.begin(), g_toasts.end(),
                           [&now](const ToastEntry& t) {
                               const float age = std::chrono::duration<float>(now - t.createdAt).count();
                               return age >= kTotalSec;
                           }),
            g_toasts.end());
        if (g_toasts.empty()) {
            return;
        }
        snapshot = g_toasts;
    }

    const float scale = std::clamp(uiScale, 0.75f, 2.25f);
    const float vpW = viewportW > 0u ? static_cast<float>(viewportW) : std::max(1.0f, ImGui::GetIO().DisplaySize.x);
    const float drawerOffset = drawerOpen ? std::min(vpW - 16.0f, std::round(320.0f * scale)) : 0.0f;
    const float margin = std::round(14.0f * scale);
    const float barW = std::max(2.0f, std::round(2.5f * scale));
    const float padLeft = std::round(10.0f * scale);
    const float padRight = std::round(11.0f * scale);
    const float padY = std::round(6.5f * scale);
    const float midGap = std::round(10.0f * scale);
    const float toastGap = std::round(7.0f * scale);
    const float fontSize = std::round(12.5f * scale);
    const float rounding = std::round(2.0f * scale);

    ImFont* font = monoFont ? monoFont : ImGui::GetFont();
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    float curY = margin + g_toastTopInset + g_updateCardBottomInset;
    // Draw newest first at the top-right
    for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
        const float age = std::chrono::duration<float>(now - it->createdAt).count();
        float alpha = 1.0f;
        if (age < kFadeInSec) {
            alpha = std::clamp(age / kFadeInSec, 0.0f, 1.0f);
        } else if (age > (kFadeInSec + kHoldSec)) {
            alpha = std::clamp(1.0f - (age - kFadeInSec - kHoldSec) / kFadeOutSec, 0.0f, 1.0f);
        }
        if (alpha <= 0.01f) {
            continue;
        }

        const ImVec2 lSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, it->label.c_str());
        const ImVec2 vSz = it->value.empty() ? ImVec2(0.0f, 0.0f)
                                             : font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, it->value.c_str());
        const float toastW = std::round(barW + padLeft + lSz.x + (it->value.empty() ? 0.0f : (midGap + vSz.x)) + padRight);
        const float toastH = std::round(std::max(lSz.y, vSz.y) + padY * 2.0f);

        const float x1 = vpW - drawerOffset - margin;
        const ImVec2 p0(x1 - toastW, curY);
        const ImVec2 p1(x1, curY + toastH);

        const ImU32 bgCol = IM_COL32(22, 24, 27, static_cast<int>(std::lround(230.0f * alpha)));
        const ImU32 brdCol = IM_COL32(255, 255, 255, static_cast<int>(std::lround(26.0f * alpha)));
        const ImU32 lblCol = IM_COL32(156, 163, 175, static_cast<int>(std::lround(255.0f * alpha)));
        const ImU32 valCol = IM_COL32(232, 234, 239, static_cast<int>(std::lround(255.0f * alpha)));

        ImU32 accentCol = IM_COL32(94, 101, 112, static_cast<int>(std::lround(255.0f * alpha)));
        if (it->tone == ToastTone::Active) {
            accentCol = IM_COL32(194, 65, 45, static_cast<int>(std::lround(255.0f * alpha))); // Leica red #C2412D
        } else if (it->tone == ToastTone::Success) {
            accentCol = IM_COL32(110, 158, 117, static_cast<int>(std::lround(255.0f * alpha))); // Sage #6E9E75
        }

        dl->AddRectFilled(p0, p1, bgCol, rounding);
        dl->AddRectFilled(p0, ImVec2(p0.x + barW, p1.y), accentCol, rounding, ImDrawFlags_RoundCornersLeft);
        dl->AddRect(p0, p1, brdCol, rounding, 0, 1.0f);

        const float textY = p0.y + (toastH - fontSize) * 0.5f;
        float tx = p0.x + barW + padLeft;
        dl->AddText(font, fontSize, ImVec2(tx, textY), lblCol, it->label.c_str());
        if (!it->value.empty()) {
            tx += lSz.x + midGap;
            dl->AddText(font, fontSize, ImVec2(tx, textY), valCol, it->value.c_str());
        }

        curY += toastH + toastGap;
    }
}

void RenderRangefinderDrawer(RangefinderViewModel& vm,
                             const RangefinderCallbacks& cb,
                             RangefinderUiState& state) {
    UpdateAutoToasts(vm);
    if (!vm.drawerOpen || vm.viewportW == 0u || vm.viewportH == 0u) {
        return;
    }

    const float scale = std::clamp(vm.uiScale, 0.75f, 2.25f);
    const float drawerW = std::min(static_cast<float>(vm.viewportW) - 16.0f, std::round(320.0f * scale));
    const float drawerH = static_cast<float>(vm.viewportH);
    const float footerH = std::round(44.0f * scale);

    ImGui::SetNextWindowPos(ImVec2(static_cast<float>(vm.viewportW) - drawerW, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(drawerW, drawerH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(14.0f * scale), std::round(12.0f * scale)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, Palette::kBgDrawer);
    ImGui::PushStyleColor(ImGuiCol_Border, Palette::kBorderHair);

    const ImGuiWindowFlags winFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;

    if (ImGui::Begin("##ShutterSixRightDrawer", nullptr, winFlags)) {
        // 1. Header bar
        ImGui::TextColored(Palette::kInkPrimary, "ShutterSix");
        ImGui::SameLine();
#ifdef SHUTTERSIX_VERSION_STRING
        ImGui::TextColored(Palette::kInkMuted, "v" SHUTTERSIX_VERSION_STRING);
#else
        ImGui::TextColored(Palette::kInkMuted, "v" VICECAM_VERSION_STRING);
#endif
        if (vm.HasUpdate()) {
            char updLbl[32]{};
            std::snprintf(updLbl, sizeof(updLbl), "UPDATE v%u.%u.%u",
                          vm.updateMajor, vm.updateMinor, vm.updatePatch);
            ImGui::SameLine(0.0f, std::round(8.0f * scale));
            ImGui::PushStyleColor(ImGuiCol_Button, Palette::kBgSurface);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Palette::kBgHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, Palette::kBgActive);
            ImGui::PushStyleColor(ImGuiCol_Border, Palette::kAccentRange);
            ImGui::PushStyleColor(ImGuiCol_Text, Palette::kInkPrimary);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, std::round(2.0f * scale));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(std::round(6.0f * scale), std::round(1.0f * scale)));
            if (ImGui::SmallButton(updLbl) && cb.onOpenUpdateUrl) {
                cb.onOpenUpdateUrl();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Open GitHub Releases in browser");
            }
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(5);
        }
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - ImGui::CalcTextSize("Close").x -
                        2.0f * ImGui::GetStyle().FramePadding.x);
        if (ImGui::SmallButton("Close")) {
            vm.drawerOpen = false;
            if (cb.onCloseDrawer) {
                cb.onCloseDrawer();
            }
            MarkDirty(cb);
        }

        // 2. Status chip row
        RenderPipeBadge(vm, scale);
        ImGui::SameLine(0.0f, std::round(6.0f * scale));
        RenderNrBadge(vm, scale);
        if (vm.mcpBridgeActive) {
            ImGui::SameLine(0.0f, std::round(6.0f * scale));
            DrawStatusChip(vm.mcpClientConnected ? "MCP LIVE" : "MCP BETA",
                           Palette::kU32InkPrimary,
                           true,
                           vm.mcpClientConnected ? Palette::kU32StateLive : Palette::kU32StateWarn,
                           scale);
        }
        if (vm.cutscenePlaying) {
            ImGui::SameLine(0.0f, std::round(6.0f * scale));
            DrawStatusChip("CUTSCENE",
                           Palette::kU32InkPrimary,
                           true,
                           vm.freecamActive ? Palette::kU32AccentRange : Palette::kU32StateWarn,
                           scale);
        }
        ImGui::Dummy(ImVec2(0.0f, std::round(4.0f * scale)));

        // 3. Underline section tabs
        SettleLists(vm, state);
        DrawUnderlineTabs(state.activeTab, ImGui::GetContentRegionAvail().x, scale);

        // 4. Scrollable body
        const float bodyH = std::max(60.0f, ImGui::GetContentRegionAvail().y - footerH - std::round(4.0f * scale));
        ImGui::BeginChild("##DrawerBody", ImVec2(0.0f, bodyH), false);
        if (state.activeTab != DrawerTab::Keys) {
            state.keyListening = -1;
        }
        switch (state.activeTab) {
            case DrawerTab::Camera:  RenderCameraTab(vm, cb, scale); break;
            case DrawerTab::Studio:  RenderStageTab(vm, cb, state, scale); break;
            case DrawerTab::People:  RenderPeopleTab(vm, cb, state, scale); break;
            case DrawerTab::World:   RenderWorldTab(vm, cb, state, scale); break;
            case DrawerTab::Motion:  RenderMotionTab(vm, cb, state, scale); break;
            case DrawerTab::Look:    RenderLookTab(vm, cb, state, scale); break;
            case DrawerTab::Capture: RenderCaptureTab(vm, cb, state, scale); break;
            case DrawerTab::Keys:    RenderKeysTab(vm, state, scale); break;
        }
        // The bound key is still down for a few frames: the ASI would read it as a hotkey press.
        if (state.keyHold && PollPressedKey() == 0u && !vicesuite::RawKeyDown(VK_ESCAPE)) {
            state.keyHold = false;
        }
        // Typing a name must not fire the hotkeys either.
        vm.keyCapture = (state.keyListening >= 0) || state.keyHold || ImGui::GetIO().WantTextInput;
        ImGui::EndChild();

        // 5. Pinned footer action bar
        const ImVec2 fPos = ImGui::GetCursorScreenPos();
        const float fW = ImGui::GetContentRegionAvail().x;
        ImGui::GetWindowDrawList()->AddLine(fPos, ImVec2(fPos.x + fW, fPos.y), Palette::kU32BorderHair, 1.0f);
        ImGui::Dummy(ImVec2(0.0f, std::round(6.0f * scale)));

        const char* statusStr = vm.captureBusy ? "Capturing..." : (vm.captureStatusText.empty() ? "Ready" : vm.captureStatusText.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(vm.captureBusy ? Palette::kStateWarn : Palette::kInkMuted, "%s", statusStr);

        const float capBtnW = std::round(96.0f * scale);
        ImGui::SameLine(fW - capBtnW + ImGui::GetStyle().WindowPadding.x);
        if (AccentButton(vm.captureBusy ? "Busy" : "Capture", ImVec2(capBtnW, 0.0f)) && !vm.captureBusy) {
            if (cb.onCaptureShutter) {
                cb.onCaptureShutter();
            }
        }
    }
    ImGui::End();

    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);

    const ImGuiIO& io = ImGui::GetIO();
    if (vm.clickToFocusActive && !io.WantCaptureMouse && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        io.DisplaySize.x > 0.0f && io.DisplaySize.y > 0.0f) {
        vm.dofFocusUv[0] = std::clamp(io.MousePos.x / io.DisplaySize.x, 0.0f, 1.0f);
        vm.dofFocusUv[1] = std::clamp(io.MousePos.y / io.DisplaySize.y, 0.0f, 1.0f);
        vm.clickToFocusActive = false;
        PushToast("FOCUS", "POINT SET", ToastTone::Success);
        MarkDirty(cb);
    }
}

void RenderFramingGuides(const RangefinderViewModel& vm) {
    if (vm.captureBusy || vm.viewportW == 0u || vm.viewportH == 0u) {
        return;
    }
    const int preset = s6::optics::ClampFrameGuideIndex(vm.frameGuidePreset);
    if (preset == 0 && !vm.guideRuleOfThirds && !vm.guideCenterMark) {
        return;
    }

    const float vpW = static_cast<float>(vm.viewportW);
    const float vpH = static_cast<float>(vm.viewportH);
    const auto r = s6::optics::ComputeFrameGuideRect(vpW, vpH, preset);
    const float frameW = r.x1 - r.x0;
    const float frameH = r.y1 - r.y0;
    if (frameW <= 1.0f || frameH <= 1.0f) {
        return;
    }

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    constexpr ImU32 kMatteCol   = IM_COL32(8, 10, 14, 172);
    constexpr ImU32 kBorderCol  = IM_COL32(232, 234, 239, 120);
    constexpr ImU32 kLineShadow = IM_COL32(0, 0, 0, 115);
    constexpr ImU32 kLineCol    = IM_COL32(236, 238, 242, 138);

    if (r.letterboxed) {
        dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(vpW, r.y0), kMatteCol);
        dl->AddRectFilled(ImVec2(0.0f, r.y1), ImVec2(vpW, vpH), kMatteCol);
        dl->AddLine(ImVec2(0.0f, r.y0), ImVec2(vpW, r.y0), kBorderCol, 1.0f);
        dl->AddLine(ImVec2(0.0f, r.y1), ImVec2(vpW, r.y1), kBorderCol, 1.0f);
    } else if (r.pillarboxed) {
        dl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(r.x0, vpH), kMatteCol);
        dl->AddRectFilled(ImVec2(r.x1, 0.0f), ImVec2(vpW, vpH), kMatteCol);
        dl->AddLine(ImVec2(r.x0, 0.0f), ImVec2(r.x0, vpH), kBorderCol, 1.0f);
        dl->AddLine(ImVec2(r.x1, 0.0f), ImVec2(r.x1, vpH), kBorderCol, 1.0f);
    }

    if (vm.guideRuleOfThirds) {
        for (int i = 1; i <= 2; ++i) {
            const float x = std::round(r.x0 + frameW * (static_cast<float>(i) / 3.0f));
            const float y = std::round(r.y0 + frameH * (static_cast<float>(i) / 3.0f));
            dl->AddLine(ImVec2(x + 1.0f, r.y0), ImVec2(x + 1.0f, r.y1), kLineShadow, 1.0f);
            dl->AddLine(ImVec2(x, r.y0), ImVec2(x, r.y1), kLineCol, 1.0f);
            dl->AddLine(ImVec2(r.x0, y + 1.0f), ImVec2(r.x1, y + 1.0f), kLineShadow, 1.0f);
            dl->AddLine(ImVec2(r.x0, y), ImVec2(r.x1, y), kLineCol, 1.0f);
        }
    }

    if (vm.guideCenterMark) {
        const float cx = std::round((r.x0 + r.x1) * 0.5f);
        const float cy = std::round((r.y0 + r.y1) * 0.5f);
        const float arm = std::round(std::clamp(std::min(frameW, frameH) * 0.018f, 10.0f, 24.0f));
        const float gap = std::round(std::max(3.0f, arm * 0.25f));
        // Four-segment rangefinder reticle with shadow for legibility on bright or dark scenes.
        dl->AddLine(ImVec2(cx - arm, cy + 1.0f), ImVec2(cx - gap, cy + 1.0f), kLineShadow, 1.0f);
        dl->AddLine(ImVec2(cx + gap, cy + 1.0f), ImVec2(cx + arm, cy + 1.0f), kLineShadow, 1.0f);
        dl->AddLine(ImVec2(cx + 1.0f, cy - arm), ImVec2(cx + 1.0f, cy - gap), kLineShadow, 1.0f);
        dl->AddLine(ImVec2(cx + 1.0f, cy + gap), ImVec2(cx + 1.0f, cy + arm), kLineShadow, 1.0f);

        dl->AddLine(ImVec2(cx - arm, cy), ImVec2(cx - gap, cy), kLineCol, 1.0f);
        dl->AddLine(ImVec2(cx + gap, cy), ImVec2(cx + arm, cy), kLineCol, 1.0f);
        dl->AddLine(ImVec2(cx, cy - arm), ImVec2(cx, cy - gap), kLineCol, 1.0f);
        dl->AddLine(ImVec2(cx, cy + gap), ImVec2(cx, cy + arm), kLineCol, 1.0f);
    }
}

void RenderTelemetryStrip(const RangefinderViewModel& vm, ImFont* monoFont) {
    if (!vm.telemetryVisible || vm.viewportW == 0u || vm.viewportH == 0u) {
        return;
    }

    const float scale = std::clamp(vm.uiScale, 0.75f, 2.25f);
    ImFont* font = monoFont ? monoFont : ImGui::GetFont();
    const float fontSize = std::round(12.5f * scale);
    const float stripH = std::round(30.0f * scale);
    const float padX = std::round(10.0f * scale);
    const float gap = std::round(9.0f * scale);
    const float margin = std::round(14.0f * scale);

    char focalStr[24]{};
    std::snprintf(focalStr, sizeof(focalStr), "%.0f mm", vm.focalMm);
    char fovStr[24]{};
    std::snprintf(fovStr, sizeof(fovStr), "%.1f\xC2\xB0", vm.vFovDeg);
    char rollStr[24]{};
    const float rClean = (std::fabs(vm.rot[2]) < 0.05f) ? 0.0f : vm.rot[2];
    std::snprintf(rollStr, sizeof(rollStr), "R %.1f\xC2\xB0", rClean);

    char resStr[32]{};
    const uint32_t outW = vm.hotsampleW > 0u ? vm.hotsampleW : vm.viewportW;
    const uint32_t outH = vm.hotsampleH > 0u ? vm.hotsampleH : vm.viewportH;
    std::snprintf(resStr, sizeof(resStr), "%ux%u", outW, outH);

    char ftStr[24]{};
    if (vm.frametimeMs > 0.01f) {
        std::snprintf(ftStr, sizeof(ftStr), "%.1f ms", vm.frametimeMs);
    }

    const char* pipeStr = vm.isReshadePipe ? "PIPE: RESHADE" : "PIPE: STANDALONE";
    const char* nrStr = !vm.nrDetected ? (vm.nrModuleLoaded ? "NR: OFF IN VODKA" : "NR: NOT DETECTED")
                        : (vm.nrStandaloneMode
                            ? (vm.nrMode == 1 ? "NR: STANDALONE" : (vm.nrMode == 2 ? "NR: STDLN CAP" : "NR: STDLN OFF"))
                            : (vm.nrMode == 1 ? "NR: LIVE"
                            : (vm.nrMode == 2 ? "NR: CAPTURE ONLY" : "NR: OFF")));
    const bool nrDot = vm.nrDetected;
    const ImU32 nrDotCol = vm.nrMode == 1 ? Palette::kU32StateLive
                           : (vm.nrMode == 2 ? Palette::kU32StateWarn : Palette::kU32InkMuted);

    const char* mcpStr = !vm.mcpBridgeActive
                             ? "MCP: OFF"
                             : (vm.mcpClientConnected ? "MCP: CONNECTED" : "MCP: READY");
    const bool mcpDot = vm.mcpBridgeActive;
    const ImU32 mcpDotCol = vm.mcpClientConnected ? Palette::kU32StateLive : Palette::kU32StateWarn;

    const char* sep = "|";
    const float sepW = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, sep).x;
    const float dotR = std::max(2.0f, 2.5f * scale);

    const char* modeStr = vm.cutscenePlaying
        ? (vm.freecamActive ? "CUT·FREE" : "CUTSCENE")
        : (vm.freecamActive ? "FREE" : "STBY");
    const char* items[] = {
        modeStr,
        focalStr,
        fovStr,
        rollStr,
        resStr,
        pipeStr,
        nrStr,
        mcpStr
    };
    const int itemCount = 8;

    float totalW = padX * 2.0f;
    for (int i = 0; i < itemCount; ++i) {
        if (i > 0) {
            totalW += gap * 2.0f + sepW;
        }
        if ((i == 6 && nrDot) || (i == 7 && mcpDot)) {
            totalW += dotR * 2.0f + 5.0f * scale;
        }
        totalW += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, items[i]).x;
    }
    if (ftStr[0] != '\0') {
        totalW += gap * 2.0f + sepW + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, ftStr).x;
    }

    const bool right = (vm.hudCorner == 1 || vm.hudCorner == 2);
    const bool top = (vm.hudCorner == 0 || vm.hudCorner == 1);
    const float drawerW = vm.drawerOpen ? std::round(320.0f * scale) : 0.0f;
    const ImVec2 p0(right ? static_cast<float>(vm.viewportW) - drawerW - margin - totalW : margin,
                    top ? margin : static_cast<float>(vm.viewportH) - margin - stripH);
    g_toastTopInset = (right && top) ? stripH + margin : 0.0f;
    const ImVec2 p1(p0.x + totalW, p0.y + stripH);

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, Palette::kU32BgDrawer, 2.0f * scale);
    dl->AddRect(p0, p1, Palette::kU32BorderHair, 2.0f * scale, 0, 1.0f);

    float cx = p0.x + padX;
    const float midY = p0.y + stripH * 0.5f;
    const float textY = midY - fontSize * 0.5f;

    for (int i = 0; i < itemCount; ++i) {
        if (i > 0) {
            cx += gap;
            dl->AddText(font, fontSize, ImVec2(cx, textY), Palette::kU32InkMuted, sep);
            cx += sepW + gap;
        }
        ImU32 col = Palette::kU32InkSecondary;
        if (i == 0) {
            col = vm.freecamActive
                ? Palette::kU32AccentRange
                : (vm.cutscenePlaying ? Palette::kU32StateWarn : Palette::kU32InkMuted);
        } else if (i == 1 || (i == 5 && vm.isReshadePipe)) {
            col = Palette::kU32InkPrimary;
        } else if (i == 6) {
            col = vm.nrDetected ? Palette::kU32InkPrimary : Palette::kU32InkMuted;
            if (nrDot) {
                dl->AddCircleFilled(ImVec2(cx + dotR, midY), dotR, nrDotCol, 12);
                cx += dotR * 2.0f + 5.0f * scale;
            }
        } else if (i == 7) {
            col = vm.mcpBridgeActive ? Palette::kU32InkPrimary : Palette::kU32InkMuted;
            if (mcpDot) {
                dl->AddCircleFilled(ImVec2(cx + dotR, midY), dotR, mcpDotCol, 12);
                cx += dotR * 2.0f + 5.0f * scale;
            }
        }
        dl->AddText(font, fontSize, ImVec2(cx, textY), col, items[i]);
        cx += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, items[i]).x;
    }

    if (ftStr[0] != '\0') {
        cx += gap;
        dl->AddText(font, fontSize, ImVec2(cx, textY), Palette::kU32InkMuted, sep);
        cx += sepW + gap;
        dl->AddText(font, fontSize, ImVec2(cx, textY), Palette::kU32InkSecondary, ftStr);
    }

    UpdateAutoToasts(vm);
    RenderUpdateCard(vm.updateMajor, vm.updateMinor, vm.updatePatch, vm.drawerOpen, vm.captureBusy, scale, vm.viewportW, font);
    RenderToasts(vm.drawerOpen, vm.captureBusy, scale, vm.viewportW, font);
}

void RenderRangefinderFromIpc(s6::ipc::ShutterSixIpcBlock& ipc,
                              const RangefinderCallbacks& cb,
                              RangefinderUiState& state,
                              bool renderDrawer,
                              bool renderTelemetry,
                              uint32_t viewportW,
                              uint32_t viewportH) {
    RangefinderViewModel vm;
    vm.SyncFromIpc(ipc);
    vm.viewportW = viewportW;
    vm.viewportH = viewportH;
    vm.drawerOpen = renderDrawer;
    vm.telemetryVisible = renderTelemetry;
    vm.frametimeMs = ImGui::GetIO().DeltaTime * 1000.0f;

    UpdateAutoToasts(vm);
    RenderFramingGuides(vm);

    if (renderDrawer) {
        RenderRangefinderDrawer(vm, cb, state);
    }
    if (renderTelemetry) {
        RenderTelemetryStrip(vm, ImGui::GetFont());
    } else {
        RenderUpdateCard(vm.updateMajor, vm.updateMinor, vm.updatePatch, renderDrawer, vm.captureBusy, vm.uiScale, viewportW, ImGui::GetFont());
        RenderToasts(renderDrawer, vm.captureBusy, vm.uiScale, viewportW, ImGui::GetFont());
    }

    vm.WriteToIpc(ipc);
}

} // namespace s6::ui
