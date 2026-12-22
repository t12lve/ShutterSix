// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "config.h"

#include <cstdint>

namespace vc {

struct PillStatus {
    bool freeCam = false;
    bool cutscenePlaying = false;
    bool mcpBridgeActive = false;
    bool mcpClientConnected = false;
    float speed = 1.0f;
    float fov = 65.0f;
    float roll = 0.0f;
    int frameGuidePreset = 0;
    bool guideRuleOfThirds = false;
    bool guideCenterMark = false;
};

void InitOverlayStyle();
void LoadOverlayFonts();
void ShutdownOverlay();
void NotifyCornerChanged(HudCorner corner);
void RenderOverlay(const PillStatus& status, const Config& config, uint32_t backbufferWidth, uint32_t backbufferHeight);

} // namespace vc
