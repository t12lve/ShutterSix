// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Contract between the ReShade drawer (ShutterSix_Pipe.addon64) and ShutterSix.asi, which owns the camera and the
// world. Both DLLs live in the game process, so the add-on calls three exports of the ASI. Plain data only crosses.
//
// The add-on pulls a State, draws the drawer, and sends (before, after) when the user changed something. The ASI
// applies only the fields that differ, so a control that nobody touched never overrides the game.

#include "rangefinder_ui.h"
#include "../optics/focal_math.h"

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace s6::drawer {

// X(type, name, view-model member)
#define S6_DRAWER_FIELDS(X)                               \
    X(float, vFovDeg, vFovDeg)                            \
    X(float, rollDeg, rot[2])                             \
    X(float, speed, speed)                                \
    X(float, damping, damping)                            \
    X(float, padLookRate, padLookRate)                    \
    X(float, responseExpo, responseExpo)                  \
    X(float, mouseSens, mouseSens)                        \
    X(float, padStickSens, padStickSens)                  \
    X(float, padTriggerSens, padTriggerSens)              \
    X(float, padDpadSens, padDpadSens)                    \
    X(int32_t, padDji, padDji)                            \
    X(float, nearClip, nearClip)                          \
    X(int32_t, foliageLodPersist, foliageLodPersist)      \
    X(int32_t, nativeDofDisabled, nativeDofDisabled)      \
    X(int32_t, focusLossGuard, focusLossGuard)            \
    X(int32_t, mcpEnabled, mcpEnabled)                    \
    X(int32_t, useHardPause, useHardPause)                \
    X(int32_t, cutsceneAutoPause, cutsceneAutoPause)      \
    X(int32_t, photoFilterIndex, photoFilterIndex)        \
    X(float, photoFilterStrength, photoFilterStrength)    \
    X(int32_t, frameGuidePreset, frameGuidePreset)        \
    X(int32_t, guideRuleOfThirds, guideRuleOfThirds)      \
    X(int32_t, guideCenterMark, guideCenterMark)          \
    X(float, timeScale, timeScale)                        \
    X(float, timeOfDayHours, timeOfDayHours)              \
    X(int32_t, timeOverride, timeOverride)                \
    X(float, timeCycleSpeed, timeCycleSpeed)              \
    X(int32_t, weatherIndex, weatherIndex)                \
    X(float, wetness, wetness)                            \
    X(float, puddles, puddles)                            \
    X(int32_t, playerVisible, playerVisible)              \
    X(int32_t, playerInvincible, playerInvincible)        \
    X(int32_t, freezeNpcs, freezeNpcs)                    \
    X(int32_t, activePathIndex, activePathIndex)          \
    X(int32_t, pathLoop, pathLoop)                        \
    X(int32_t, pathPlayerRelative, pathPlayerRelative)    \
    X(float, shakeAmplitude, shakeAmplitude)              \
    X(float, shakeFrequency, shakeFrequency)              \
    X(int32_t, selectedLightIndex, selectedLightIndex)    \
    X(int32_t, lightEnabled, lightEnabled)                \
    X(int32_t, lightType, lightType)                      \
    X(int32_t, lightAttachMode, lightAttachMode)          \
    X(int32_t, lightUseKelvin, lightUseKelvin)            \
    X(float, lightKelvin, lightKelvin)                    \
    X(float, lightR, lightRgb[0])                         \
    X(float, lightG, lightRgb[1])                         \
    X(float, lightB, lightRgb[2])                         \
    X(float, lightIntensity, lightIntensity)              \
    X(float, lightRange, lightRange)                      \
    X(float, lightInnerConeDeg, lightInnerConeDeg)        \
    X(float, lightOuterConeDeg, lightOuterConeDeg)        \
    X(int32_t, lightCastShadows, lightCastShadows)

inline constexpr int kMaxNames = 32;
inline constexpr int kNameLen = 48;

struct State {
    uint32_t size = sizeof(State); // both DLLs must come from the same build

#define X(type, name, member) type name = {};
    S6_DRAWER_FIELDS(X)
#undef X

    // Read-only for the drawer
    int32_t hudCorner = 3;
    int32_t cutscenePlaying = 0;
    float sunriseHours = 0.0f;
    float sunsetHours = 0.0f;
    int32_t pathPlaying = 0;
    int32_t nodeCount = 0;
    float pathTotalDuration = 0.0f;
    int32_t slotValid[5]{};
    float slotFovDeg[5]{};
    uint32_t maskAck = 0u; // last s6::ipc::MaskPhase that the script thread carried out
    int32_t pathCount = 0;
    int32_t lightCount = 0;
    char pathNames[kMaxNames][kNameLen]{};
    char lightNames[kMaxNames][kNameLen]{};
};

enum class Cmd : int32_t {
    ToggleFreecam,
    ResetCamera,
    TeleportPlayer,
    SaveSlot,      // i
    RecallSlot,    // i
    OpenFolder,
    Hotsample,     // i x j
    RestoreNative,
    FrameSkip,     // i
    PathCreate,    // text
    PathDelete,    // i
    PathAppend,
    PathInsert,
    PathReplace,
    PathDeleteNode,
    PathTogglePlay,
    PathScrub,     // f[0]
    PathSave,
    PathLoad,
    LightAdd,      // i
    LightDelete,   // i
    LightSave,
    LightLoad,
    ActorNudge,    // f[0..3]
    ReleaseWorld,
};

struct Request {
    Cmd cmd = Cmd::ToggleFreecam;
    int32_t i = 0;
    int32_t j = 0;
    float f[4]{};
    char text[64]{};
};

// Exports of ShutterSix.asi. Pull returns 0 until the first state is ready.
using PullFn = int (*)(State* out);
using EditFn = void (*)(const State* before, const State* after);
using CommandFn = void (*)(const Request* request);
using UiMessageFn = LRESULT (*)(HWND, UINT, WPARAM, LPARAM);
using DrainMessagesFn = void (*)(UiMessageFn handler);

inline void CopyNames(const std::vector<std::string>& in, char (&out)[kMaxNames][kNameLen], int32_t& count) {
    count = static_cast<int32_t>((std::min)(in.size(), static_cast<size_t>(kMaxNames)));
    for (int32_t i = 0; i < count; ++i) {
        s6::ipc::SetFixedString(out[i], kNameLen, in[static_cast<size_t>(i)].c_str());
    }
}

inline State FromViewModel(const s6::ui::RangefinderViewModel& vm) {
    State s{};
#define X(type, name, member) s.name = static_cast<type>(vm.member);
    S6_DRAWER_FIELDS(X)
#undef X
    s.hudCorner = vm.hudCorner;
    s.cutscenePlaying = vm.cutscenePlaying ? 1 : 0;
    s.sunriseHours = vm.sunriseHours;
    s.sunsetHours = vm.sunsetHours;
    s.pathPlaying = vm.pathPlaying ? 1 : 0;
    s.nodeCount = vm.nodeCount;
    s.pathTotalDuration = vm.pathTotalDuration;
    for (int i = 0; i < 5; ++i) {
        s.slotValid[i] = vm.slots[i].valid ? 1 : 0;
        s.slotFovDeg[i] = vm.slots[i].vFovDeg;
    }
    CopyNames(vm.pathNames, s.pathNames, s.pathCount);
    CopyNames(vm.lightNames, s.lightNames, s.lightCount);
    return s;
}

inline void ToViewModel(const State& s, s6::ui::RangefinderViewModel& vm) {
#define X(type, name, member) vm.member = static_cast<std::remove_reference_t<decltype((vm.member))>>(s.name);
    S6_DRAWER_FIELDS(X)
#undef X
    vm.focalMm = s6::optics::VFovDegToFocalMm(vm.vFovDeg);
    vm.hudCorner = s.hudCorner;
    vm.cutscenePlaying = s.cutscenePlaying != 0;
    vm.sunriseHours = s.sunriseHours;
    vm.sunsetHours = s.sunsetHours;
    vm.pathPlaying = s.pathPlaying != 0;
    vm.nodeCount = s.nodeCount;
    vm.pathTotalDuration = s.pathTotalDuration;
    for (int i = 0; i < 5; ++i) {
        vm.slots[i].valid = s.slotValid[i] != 0;
        vm.slots[i].vFovDeg = s.slotFovDeg[i];
        vm.slots[i].focalMm = s6::optics::VFovDegToFocalMm(s.slotFovDeg[i]);
    }
    vm.pathNames.assign(s.pathNames, s.pathNames + std::clamp(s.pathCount, 0, kMaxNames));
    vm.lightNames.assign(s.lightNames, s.lightNames + std::clamp(s.lightCount, 0, kMaxNames));
}

// True when a control of the drawer differs (names and read-only values do not count).
inline bool HasEdits(const State& a, const State& b) {
#define X(type, name, member) if (a.name != b.name) return true;
    S6_DRAWER_FIELDS(X)
#undef X
    return false;
}

} // namespace s6::drawer
