// SPDX-License-Identifier: GPL-3.0-or-later
#include "overlay.h"

#include "inspector.h"
#include "optics/focal_math.h"
#include "pipe/pipe_viewport.h"
#include "ui/rangefinder_style.h"
#include "ui/rangefinder_ui.h"
#include "update_check.h"

#include <imgui.h>

#include <algorithm>
#include <filesystem>
#include <string>

namespace vc {

namespace {

ImFont* g_fontRegular = nullptr;
ImFont* g_fontBold = nullptr;
ULONGLONG g_cornerFlashUntilTick = 0;
std::string g_cornerFlashText;
constexpr float kFontRegularSize = 14.0f;
constexpr float kFontBoldSize = 15.0f;

const char* CornerDisplayLabel(HudCorner corner) {
    switch (corner) {
        case HudCorner::TopRight:    return "Corner: Top-Right";
        case HudCorner::BottomRight: return "Corner: Bottom-Right";
        case HudCorner::BottomLeft:  return "Corner: Bottom-Left";
        case HudCorner::TopLeft:
        default:                     return "Corner: Top-Left";
    }
}

} // namespace

void InitOverlayStyle() {
    s6::ui::ApplyRangefinderStyle(ImGui::GetStyle());
}

void LoadOverlayFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    std::error_code ec;
    constexpr char kConsolaRegular[] = "C:\\Windows\\Fonts\\consola.ttf";
    constexpr char kConsolaBold[] = "C:\\Windows\\Fonts\\consolab.ttf";

    if (std::filesystem::exists(kConsolaRegular, ec)) {
        g_fontRegular = io.Fonts->AddFontFromFileTTF(kConsolaRegular, kFontRegularSize);
    }
    if (!g_fontRegular) {
        g_fontRegular = io.Fonts->AddFontDefault();
    }
    if (std::filesystem::exists(kConsolaBold, ec)) {
        g_fontBold = io.Fonts->AddFontFromFileTTF(kConsolaBold, kFontBoldSize);
    }
    if (!g_fontBold) {
        g_fontBold = g_fontRegular;
    }
    io.FontDefault = g_fontRegular;
}

void ShutdownOverlay() {
    g_fontRegular = nullptr;
    g_fontBold = nullptr;
    g_cornerFlashUntilTick = 0;
    g_cornerFlashText.clear();
}

void NotifyCornerChanged(HudCorner corner) {
    g_cornerFlashText = CornerDisplayLabel(corner);
    g_cornerFlashUntilTick = GetTickCount64() + 2000ULL;
    s6::ui::PushToast("HUD CORNER", CornerDisplayLabel(corner) + 8, s6::ui::ToastTone::Neutral, "hud_corner");
}

void RenderOverlay(const PillStatus& st, const Config& config, uint32_t backbufferWidth, uint32_t backbufferHeight) {
    if (backbufferWidth == 0 || backbufferHeight == 0) {
        return;
    }

    const float uiScale = std::clamp(s6::pipe::UiScaleForHeight(backbufferHeight) * config.menuScale, 0.75f, 2.25f);
    s6::ui::RangefinderViewModel vm;
    vm.isReshadePipe = false;
    vm.freecamActive = st.freeCam;
    vm.cutscenePlaying = st.cutscenePlaying;
    vm.mcpBridgeActive = st.mcpBridgeActive;
    vm.mcpClientConnected = st.mcpClientConnected;
    vm.drawerOpen = Inspector::IsOpen();
    vm.telemetryVisible = (config.hudMode != HudMode::Hidden);
    vm.hudCorner = static_cast<int>(config.hudCorner);
    vm.uiScale = uiScale;
    vm.viewportW = backbufferWidth;
    vm.viewportH = backbufferHeight;
    vm.vFovDeg = st.fov;
    vm.focalMm = s6::optics::VFovDegToFocalMm(st.fov);
    vm.rot[2] = st.roll;
    vm.speed = st.speed;
    vm.frameGuidePreset = st.frameGuidePreset;
    vm.guideRuleOfThirds = st.guideRuleOfThirds;
    vm.guideCenterMark = st.guideCenterMark;
    vm.frametimeMs = ImGui::GetIO().DeltaTime * 1000.0f;
    vm.nrDetected = false;
    const auto upd = s6::update::GetAvailableUpdate();
    vm.updateMajor = upd.major;
    vm.updateMinor = upd.minor;
    vm.updatePatch = upd.patch;

    s6::ui::RenderFramingGuides(vm);

    if (config.hudMode == HudMode::Hidden) {
        // Keep discreet Rangefinder toasts and startup update card visible even when the telemetry strip (H) is hidden.
        s6::ui::RenderUpdateCard(vm.updateMajor, vm.updateMinor, vm.updatePatch, Inspector::IsOpen(), false, uiScale, backbufferWidth, g_fontRegular);
        s6::ui::RenderToasts(Inspector::IsOpen(), false, uiScale, backbufferWidth, g_fontRegular);
        return;
    }

    s6::ui::RenderTelemetryStrip(vm, g_fontRegular);

    if (!g_cornerFlashText.empty() && GetTickCount64() < g_cornerFlashUntilTick) {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        ImFont* font = g_fontRegular ? g_fontRegular : ImGui::GetFont();
        const float fontSize = std::max(11.0f, 12.0f * vm.uiScale);
        const float margin = 14.0f * vm.uiScale;
        const float y = static_cast<float>(backbufferHeight) - margin - (36.0f * vm.uiScale) - fontSize;
        dl->AddText(font, fontSize, ImVec2(margin, y), s6::ui::Palette::kU32InkSecondary, g_cornerFlashText.c_str());
    }
}

} // namespace vc
