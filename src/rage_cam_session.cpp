// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from CaullenOmdahl/vi-spectator-cam (src/main.cpp) & letilav0/VISE (sdk/include/vise_game.hpp & scripts/examples/freecam.luau)
// Copyright (c) 2026 CaullenOmdahl, Copyright (c) 2026 letilav0 - Licensed under the MIT License.

#include "rage_cam_session.h"

#include "optics/photo_studio_presets.h"
#include "rage/photo_cam.h"
#include "rage/shadow_light.h"
#include "rage/photo_pause.h"
#include "rage/time_fold.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vc {

namespace {

constexpr int kMaxMaskHiddenTicks = 60; // Safety auto-restore so entities never stay invisible.

inline vise::Vec3 ToVise(const float v[3]) noexcept {
    return { v[0], v[1], v[2] };
}

inline bool SameHandle(vise::NativeHandle a, vise::NativeHandle b) noexcept {
    return a.lo == b.lo && a.hi == b.hi;
}

inline bool HandleInList(const std::vector<vise::NativeHandle>& list, vise::NativeHandle h) noexcept {
    for (const auto& item : list) {
        if (SameHandle(item, h)) {
            return true;
        }
    }
    return false;
}

int32_t TryCreateCamWithParams(const vise_host_api_v1* host,
                               uint32_t camHash,
                               vise::Vec3 pos,
                               vise::Vec3 rotRad,
                               float fovDeg,
                               vise_status_t& outStatus) noexcept {
    vise::NativeCall nc{};
    nc.push_u32(camHash);
    nc.push_vec3(pos);
    nc.push_vec3(rotRad);
    // Native SET_CAM_FOV / CREATE_CAMERA_WITH_PARAMS cap is [1.0, 130.0] deg.
    nc.push_f32(std::clamp(fovDeg, 1.0f, 130.0f));
    nc.push_bool(true);
    nc.push_i32(2);
    outStatus = host->invoke_native(host->ctx, vise::natives::CAMERA::CREATE_CAMERA_WITH_PARAMS, &nc.ctx);
    return (outStatus == VISE_OK) ? nc.return_i32() : 0;
}

int32_t TryCreateCamBasic(const vise_host_api_v1* host,
                          uint32_t camHash,
                          vise_status_t& outStatus) noexcept {
    vise::NativeCall nc{};
    nc.push_u32(camHash);
    nc.push_bool(true);
    outStatus = host->invoke_native(host->ctx, vise::natives::CAMERA::CREATE_CAMERA, &nc.ctx);
    return (outStatus == VISE_OK) ? nc.return_i32() : 0;
}

bool QueryCamBool(const vise_host_api_v1* host, uint64_t hash, int32_t camHandle) noexcept {
    if (!host || !host->invoke_native || camHandle == 0) {
        return false;
    }
    vise::NativeCall nc{};
    nc.push_i32(camHandle);
    if (host->invoke_native(host->ctx, hash, &nc.ctx) != VISE_OK) {
        return false;
    }
    return nc.return_bool();
}

void InvokeSetCamNearClip(const vise_host_api_v1* host, int32_t camHandle, float nearClip) noexcept {
    if (!host || !host->invoke_native || camHandle == 0) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_i32(camHandle);
    nc.push_f32(std::clamp(nearClip, 0.01f, 5.0f));
    (void)host->invoke_native(host->ctx, vise::natives::CAMERA::SET_CAM_NEAR_CLIP, &nc.ctx);
}

void InvokeClearCamDofParams(const vise_host_api_v1* host, int32_t camHandle) noexcept {
    if (!host || !host->invoke_native || camHandle == 0) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_i32(camHandle);
    (void)host->invoke_native(host->ctx, vise::natives::CAMERA::_CLEAR_CAM_DOF_PARAMS, &nc.ctx);
}

void InvokeOverrideLodScale(const vise_host_api_v1* host, float scale) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_f32(scale);
    (void)host->invoke_native(host->ctx, vise::natives::STREAMING::OVERRIDE_LODSCALE_THIS_FRAME, &nc.ctx);
}

void InvokeSetGamePaused(const vise_host_api_v1* host, bool paused) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_bool(paused);
    (void)host->invoke_native(host->ctx, vise::natives::MISC::SET_GAME_PAUSED, &nc.ctx);
}

void InvokeUnlockTimeScale(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    (void)host->invoke_native(host->ctx, vise::natives::MISC::_UNLOCK_TIME_SCALE, &nc.ctx);
}

uint32_t InvokeGetPauseStateFlags(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        return 0u;
    }
    vise::NativeCall nc{};
    if (host->invoke_native(host->ctx, vise::natives::MISC::_GET_PAUSE_STATE_FLAGS, &nc.ctx) != VISE_OK) {
        return 0u;
    }
    return static_cast<uint32_t>(nc.return_i32());
}

void InvokeSetThisScriptCanBePaused(const vise_host_api_v1* host, bool canBePaused) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_bool(canBePaused);
    (void)host->invoke_native(host->ctx, vise::natives::MISC::SET_THIS_SCRIPT_CAN_BE_PAUSED, &nc.ctx);
}

bool InvokeIsCutscenePlaying(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        return false;
    }
    vise::NativeCall nc{};
    if (host->invoke_native(host->ctx, vise::natives::ANIMSCENE::_IS_CUTSCENE_PLAYING, &nc.ctx) != VISE_OK) {
        return false;
    }
    return nc.return_bool();
}

bool InvokeIsScreenFadedIn(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        return true;
    }
    vise::NativeCall nc{};
    if (host->invoke_native(host->ctx, vise::natives::CAMERA::IS_SCREEN_FADED_IN, &nc.ctx) != VISE_OK) {
        return true; // Do not block on builds/mocks where this native is absent.
    }
    return nc.return_bool();
}

bool InvokeSetTimecycleModifier(const vise_host_api_v1* host, uint32_t modifierHash, float strength) noexcept {
    if (!host || !host->invoke_native || modifierHash == 0u) {
        return false;
    }
    vise::NativeCall nc{};
    nc.push_u32(modifierHash);
    if (host->invoke_native(host->ctx, vise::natives::GRAPHICS::_SET_TIMECYCLE_MODIFIER_BY_HASH, &nc.ctx) != VISE_OK) {
        return false;
    }
    vise::NativeCall ns{};
    ns.push_f32(std::clamp(strength, 0.0f, 1.0f));
    (void)host->invoke_native(host->ctx, vise::natives::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH, &ns.ctx);
    return true;
}

void InvokeSetTimecycleStrength(const vise_host_api_v1* host, float strength) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall ns{};
    ns.push_f32(std::clamp(strength, 0.0f, 1.0f));
    (void)host->invoke_native(host->ctx, vise::natives::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH, &ns.ctx);
}

void InvokeClearTimecycleModifier(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    (void)host->invoke_native(host->ctx, vise::natives::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER, &nc.ctx);
}

bool TryReadFinalRenderedCam(const vise_host_api_v1* host,
                             vise::Vec3& outPos,
                             vise::Vec3& outRotRad,
                             float& outFovDeg,
                             float& outNearClip,
                             bool& outHasPos,
                             bool& outHasRot,
                             bool& outHasFov,
                             bool& outHasNear) noexcept {
    outHasPos = outHasRot = outHasFov = outHasNear = false;
    if (!host || !host->invoke_native) {
        return false;
    }
    {
        vise::NativeCall nc{};
        if (host->invoke_native(host->ctx, vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_COORD, &nc.ctx) == VISE_OK) {
            const vise::Vec3 v = nc.return_vec3();
            if (vise::game::is_finite(v) && (v.x != 0.0f || v.y != 0.0f || v.z != 0.0f)) {
                outPos = v;
                outHasPos = true;
            }
        }
    }
    {
        vise::NativeCall nc{};
        nc.push_i32(2);
        if (host->invoke_native(host->ctx, vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_ROT, &nc.ctx) == VISE_OK) {
            const vise::Vec3 r = nc.return_vec3();
            if (vise::game::is_finite(r)) {
                outRotRad = r;
                outHasRot = true;
            }
        }
    }
    {
        vise::NativeCall nc{};
        if (host->invoke_native(host->ctx, vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_FOV, &nc.ctx) == VISE_OK) {
            const float fov = nc.return_f32();
            if (std::isfinite(fov) && fov >= 1.0f && fov <= 145.0f) {
                outFovDeg = fov;
                outHasFov = true;
            }
        }
    }
    {
        vise::NativeCall nc{};
        if (host->invoke_native(host->ctx, vise::natives::CAMERA::GET_FINAL_RENDERED_CAM_NEAR_CLIP, &nc.ctx) == VISE_OK) {
            const float clip = nc.return_f32();
            if (std::isfinite(clip) && clip >= 0.001f && clip <= 10.0f) {
                outNearClip = clip;
                outHasNear = true;
            }
        }
    }
    return outHasPos || outHasRot || outHasFov || outHasNear;
}

void InvokeDrawLightWithRange(const vise_host_api_v1* host,
                              const float pos[3],
                              const float rgb[3],
                              float range,
                              float intensity) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    const int32_t r = std::clamp(static_cast<int32_t>(std::lround(rgb[0] * 255.0f)), 0, 255);
    const int32_t g = std::clamp(static_cast<int32_t>(std::lround(rgb[1] * 255.0f)), 0, 255);
    const int32_t b = std::clamp(static_cast<int32_t>(std::lround(rgb[2] * 255.0f)), 0, 255);
    vise::NativeCall nc{};
    nc.push_vec3({ pos[0], pos[1], pos[2] });
    nc.push_i32(r);
    nc.push_i32(g);
    nc.push_i32(b);
    nc.push_f32((std::max)(range, 0.1f));
    nc.push_f32((std::max)(intensity, 0.0f));
    (void)host->invoke_native(host->ctx, vise::natives::GRAPHICS::DRAW_LIGHT_WITH_RANGE, &nc.ctx);
}

// false = this build of the game is not the one we know: the lamp is then drawn without shadows.
bool DrawWithShadows(const s6::lights::StudioLight& light, const s6::lights::ResolvedLightTransform& at, uint32_t number) noexcept {
    rage::shadow_light::Lamp lamp{};
    std::copy_n(at.pos, 3, lamp.pos);
    std::copy_n(at.dir, 3, lamp.dir);
    s6::lights::ResolveLightRGB(light, lamp.rgb);
    lamp.intensity = light.intensity;
    lamp.range = light.range;
    lamp.spot = light.type == s6::lights::LightType::Spot;
    lamp.innerDeg = light.innerConeDeg;
    lamp.outerDeg = light.outerConeDeg;
    lamp.number = number;
    return rage::shadow_light::Draw(lamp);
}

void InvokeSetMinimapOverride(const vise_host_api_v1* host, bool show) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    vise::NativeCall nc{};
    nc.push_bool(show);
    (void)host->invoke_native(host->ctx, vise::natives::MAP::_SET_SHOW_MINIMAP_OVERRIDE, &nc.ctx);
}

// Shows a weather type at once and holds it until CLEAR_WEATHER_TYPE_PERSIST.
void InvokeSetWeather(const vise_host_api_v1* host, uint32_t typeHash) noexcept {
    vise::NativeCall nc{};
    nc.push_u32(typeHash);
    nc.push_bool(true);  // now
    nc.push_bool(true);  // persist
    nc.push_bool(false); // transition
    nc.push_f32(0.0f);
    nc.push_bool(false); // lock: CLEAR_WEATHER_TYPE_PERSIST does not clear it
    nc.push_bool(false); // clear wetness
    (void)host->invoke_native(host->ctx, vise::natives::MISC::SET_WEATHER_TYPE, &nc.ctx);
}

float ReadClockHours(const vise_host_api_v1* host) noexcept {
    const auto now = vise::game::Clock(host).time();
    return static_cast<float>(now.hours) + static_cast<float>(now.minutes) / 60.0f +
           static_cast<float>(now.seconds) / 3600.0f;
}

void SetClockHours(const vise_host_api_v1* host, float hours) noexcept {
    const int32_t total = static_cast<int32_t>(std::lround(s6::world::WrapHours(hours) * 3600.0f)) % 86400;
    vise::game::Clock(host).set_time(total / 3600, total / 60 % 60, total % 60, false);
}

float InvokeClockHours(const vise_host_api_v1* host, uint64_t native) noexcept {
    vise::NativeCall nc{};
    return host->invoke_native(host->ctx, native, &nc.ctx) == VISE_OK ? nc.return_f32() : 0.0f;
}

void InvokeSetWetnessOverride(const vise_host_api_v1* host, float wetness) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    if (wetness < 0.0f) {
        vise::NativeCall nc{};
        (void)host->invoke_native(host->ctx, vise::natives::MISC::_CLEAR_WIND_DIRECTION, &nc.ctx);
        return;
    }
    // Note: MISC::SET_WIND_DIRECTION is a verified misnomer in RAGE9 that sets surface wetness override.
    vise::NativeCall nc{};
    nc.push_f32(std::clamp(wetness, 0.0f, 1.0f));
    (void)host->invoke_native(host->ctx, vise::natives::MISC::SET_WIND_DIRECTION, &nc.ctx);
}

void InvokeSetPuddleOverride(const vise_host_api_v1* host, float level) noexcept {
    if (!host || !host->invoke_native) {
        return;
    }
    if (level < 0.0f) {
        vise::NativeCall nc{};
        (void)host->invoke_native(host->ctx, vise::natives::MISC::_CLEAR_PUDDLE_LEVEL_OVERRIDE, &nc.ctx);
        return;
    }
    vise::NativeCall nc{};
    nc.push_f32(std::clamp(level, 0.0f, 1.0f));
    (void)host->invoke_native(host->ctx, vise::natives::MISC::_SET_PUDDLE_LEVEL_OVERRIDE, &nc.ctx);
}

// Binary-verified RAGE9 ABI for PED::GET_CLOSEST_PED (0x58807E9B3CC54789, 10 cells):
//   [0..1] Vec3 pos, [2] float radius, [3] bool includeNonMission, [4] bool includeMission,
//   [5] vise::NativeHandle* outPed (16-byte writable out-pointer; MUST NOT be null because
//   the native holds the engine's global entity mutex while writing *outPed),
//   [6] bool p7, [7] bool p8, [8] bool p9, [9] bool p10 -> returns bool (found).
vise::NativeHandle TryGetClosestPed(const vise_host_api_v1* host, const float pos[3], float radius) noexcept {
    if (!host || !host->invoke_native) {
        return {};
    }
    alignas(16) vise::NativeHandle outPed{};
    vise::NativeCall nc{};
    nc.push_vec3({ pos[0], pos[1], pos[2] });
    nc.push_f32(radius);
    nc.push_bool(true);
    nc.push_bool(true);
    nc.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&outPed)));
    nc.push_bool(false);
    nc.push_bool(false);
    nc.push_bool(true);
    nc.push_bool(true);
    if (host->invoke_native(host->ctx, vise::natives::PED::GET_CLOSEST_PED, &nc.ctx) != VISE_OK) {
        return {};
    }
    return nc.return_bool() ? outPed : vise::NativeHandle{};
}

// Who a cutscene films: the person nearest to the middle of the picture. Not valid when the character of the player at
// `player` is nearer, or when there is nobody in the middle third of the picture.
vise::NativeHandle PersonInView(const vise_host_api_v1* host, const CamState& cam, const vise::Vec3& player) noexcept {
    const float yaw = s6::optics::DegToRad(cam.yaw);
    const float pitch = s6::optics::DegToRad(cam.pitch);
    const float away[3] = { -std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch) };
    // How far from the middle, 1 = as far to the side as in front. The place of a person is at the hips.
    const auto offAxis = [&](const vise::Vec3& at) {
        const float d[3] = { at.x - cam.pos[0], at.y - cam.pos[1], at.z + 0.5f - cam.pos[2] };
        const float front = d[0] * away[0] + d[1] * away[1] + d[2] * away[2];
        const float all = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        return front > 0.1f ? std::sqrt((std::max)(all - front * front, 0.0f)) / front : 1e9f; // NaN loses below
    };
    vise::NativeHandle best{};
    float bestOff = (std::min)(offAxis(player), 0.6f * std::tan(0.5f * s6::optics::DegToRad(cam.fov)) * 16.0f / 9.0f);
    for (const float reach : { 0.8f, 1.6f, 2.5f, 4.0f, 6.0f, 9.0f, 14.0f }) {
        const float at[3] = { cam.pos[0] + reach * away[0], cam.pos[1] + reach * away[1], cam.pos[2] + reach * away[2] - 0.5f };
        const vise::NativeHandle ped = TryGetClosestPed(host, at, 0.5f + 0.4f * reach);
        const vise::game::Entity ent(host, ped);
        if (ped.valid() && ent.exists() && offAxis(ent.coords(true)) < bestOff) {
            best = ped;
            bestOff = offAxis(ent.coords(true));
        }
    }
    return best;
}

// The game gives one closest ped per point, so probe a grid of points around the player.
constexpr int kNpcProbes = 25;
constexpr float kSettleSec = 2.0f; // time a new pose or expression needs to show
constexpr uint32_t kScriptLock = 0x02u; // _GET_PAUSE_STATE_FLAGS: SET_GAME_PAUSED holds the world
vise::NativeHandle ProbeNpc(const vise_host_api_v1* host, const float center[3], int probe) noexcept {
    if (probe == 0) {
        return TryGetClosestPed(host, center, 35.0f);
    }
    constexpr float kRings[] = { 5.0f, 12.0f, 25.0f };
    const float ring = kRings[(probe - 1) / 8];
    const float angle = static_cast<float>((probe - 1) % 8) * 0.785398f;
    const float pos[3] = { center[0] + ring * std::cos(angle), center[1] + ring * std::sin(angle), center[2] };
    return TryGetClosestPed(host, pos, ring * 0.6f);
}

} // namespace

void RageCamSession::InitFromConfig(const Config& cfg) noexcept {
    if (!defaultsInitialized_) {
        cam_ = MakeInitialCamState(cfg);
        defaultsInitialized_ = true;
    }
}

void RageCamSession::SeedFromPlayer(const vise_host_api_v1* host, const Config& cfg) noexcept {
    InitFromConfig(cfg);
    vise::game::Camera cam(host);

    vise::Vec3 finalPos{}, finalRotRad{};
    float finalFov = 0.0f;
    float finalNear = 0.0f;
    bool hasFinalPos = false, hasFinalRot = false, hasFinalFov = false, hasFinalNear = false;
    (void)TryReadFinalRenderedCam(
        host, finalPos, finalRotRad, finalFov, finalNear,
        hasFinalPos, hasFinalRot, hasFinalFov, hasFinalNear);

    vise::Vec3 pos = hasFinalPos ? finalPos : cam.coords();
    const vise::Vec3 rotRad = hasFinalRot ? finalRotRad : cam.cam_rot_rad(2);
    const float fov = hasFinalFov ? finalFov : cam.fov();

    if (!vise::game::is_finite(pos) || (pos.x == 0.0f && pos.y == 0.0f && pos.z == 0.0f)) {
        const auto ped = vise::game::Player::local(host).ped();
        if (ped.valid()) {
            pos = ped.coords(true);
            pos.z += 1.0f;
        }
    }

    if (vise::game::is_finite(pos)) {
        cam_.pos[0] = pos.x;
        cam_.pos[1] = pos.y;
        cam_.pos[2] = pos.z;
    }
    cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    cam_.pitch = std::isfinite(rotRad.x) ? ClampPitchDeg(RadToDeg(rotRad.x)) : 0.0f;
    cam_.roll = hasFinalRot && std::isfinite(rotRad.y) ? WrapDeg(RadToDeg(rotRad.y)) : 0.0f;
    cam_.yaw = std::isfinite(rotRad.z) ? WrapDeg(RadToDeg(rotRad.z)) : 0.0f;
    const float validFov = (std::isfinite(fov) && fov >= cfg.fovMin && fov <= cfg.fovMax)
        ? fov
        : std::clamp(cfg.fovDefault, cfg.fovMin, cfg.fovMax);
    cam_.fov = validFov;
    cam_.baseFov = validFov;
    cam_.nearClip = hasFinalNear
        ? std::clamp(finalNear, 0.01f, 5.0f)
        : std::clamp(cfg.nearClipDefault, 0.01f, 5.0f);
    cam_.foliageLodPersist = cfg.foliageLodPersist;
}

void RageCamSession::QueryCamState(const vise_host_api_v1* host) noexcept {
    if (nativeCam_) {
        camExists_ = camIsActive_ = camIsRendering_ = rage::photo_cam::IsLive();
        return;
    }
    if (!host || camHandle_ == 0) {
        camExists_ = false;
        camIsActive_ = false;
        camIsRendering_ = false;
        return;
    }
    camExists_ = QueryCamBool(host, vise::natives::CAMERA::DOES_CAM_EXIST, camHandle_);
    camIsActive_ = QueryCamBool(host, vise::natives::CAMERA::IS_CAM_ACTIVE, camHandle_);
    camIsRendering_ = QueryCamBool(host, vise::natives::CAMERA::IS_CAM_RENDERING, camHandle_);
}

void RageCamSession::AssertCamActiveAndRendering(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native || camHandle_ == 0) {
        return;
    }
    {
        vise::NativeCall nc{};
        nc.push_i32(camHandle_);
        nc.push_bool(true);
        (void)host->invoke_native(host->ctx, vise::natives::CAMERA::SET_CAM_ACTIVE, &nc.ctx);
    }
    {
        vise::NativeCall nc{};
        nc.push_bool(true);
        nc.push_bool(false);
        nc.push_i32(0);
        // When native Photo Mode / pause owns the frame, pass false so the engine does not fight our cam.
        nc.push_bool(pauseStateFlags_ == 0u);
        nc.push_bool(false);
        nc.push_i32(0);
        const vise_status_t st =
            host->invoke_native(host->ctx, vise::natives::CAMERA::RENDER_SCRIPT_CAMS, &nc.ctx);
        lastRenderStatus_ = static_cast<int32_t>(st);
    }
}

void RageCamSession::ApplyPoseToCam(const vise_host_api_v1* host) noexcept {
    if (nativeCam_) {
        rage::photo_cam::Publish(rage::photo_cam::MakePose(cam_));
        return;
    }
    if (!host || camHandle_ == 0) {
        return;
    }
    vise::game::Camera cam(host);
    const vise::Vec3 pos = ToVise(cam_.pos);
    const vise::Vec3 rotRad{
        DegToRad(cam_.pitch),
        DegToRad(cam_.roll),
        DegToRad(cam_.yaw),
    };
    (void)cam.set_cam_coord(camHandle_, pos, true);
    (void)cam.set_cam_rot(camHandle_, rotRad, 2, true);
    // Native SET_CAM_FOV cap is 130.0 deg; values above 130 are handled by ReShade optical fisheye.
    (void)cam.set_cam_fov(camHandle_, std::clamp(cam_.fov, 1.0f, 130.0f));
    InvokeSetCamNearClip(host, camHandle_, cam_.nearClip);
}

bool RageCamSession::CreateAndActivateCam(const vise_host_api_v1* host) noexcept {
    if (!host || !host->invoke_native) {
        lastCreateStatus_ = VISE_ERR_UNAVAILABLE;
        camType_ = "NONE";
        camHandle_ = 0;
        return false;
    }

    const vise::Vec3 pos = ToVise(cam_.pos);
    const vise::Vec3 rotRad{
        DegToRad(cam_.pitch),
        DegToRad(cam_.roll),
        DegToRad(cam_.yaw),
    };

    vise_status_t createSt = VISE_ERR_INTERNAL;
    int32_t handle = TryCreateCamWithParams(host, kCamDefaultScripted, pos, rotRad, cam_.fov, createSt);
    if (handle != 0) {
        camType_ = "SCRIPTED";
    } else {
        handle = TryCreateCamWithParams(host, kCamDefaultAnimated, pos, rotRad, cam_.fov, createSt);
        if (handle != 0) {
            camType_ = "ANIMATED";
        } else {
            handle = TryCreateCamBasic(host, kCamDefaultScripted, createSt);
            if (handle != 0) {
                camType_ = "SCRIPTED_BASIC";
            } else {
                handle = TryCreateCamBasic(host, kCamDefaultAnimated, createSt);
                if (handle != 0) {
                    camType_ = "ANIMATED_BASIC";
                }
            }
        }
    }

    lastCreateStatus_ = static_cast<int32_t>(createSt);
    camHandle_ = handle;
    if (camHandle_ == 0) {
        camType_ = "NONE";
        camExists_ = false;
        camIsActive_ = false;
        camIsRendering_ = false;
        return false;
    }

    ApplyPoseToCam(host);
    AssertCamActiveAndRendering(host);
    QueryCamState(host);
    return true;
}

bool RageCamSession::Activate(const vise_host_api_v1* host, const Config& cfg) noexcept {
    if (!host) {
        lastStatus_ = "RAGE runtime host unavailable";
        return false;
    }
    InitFromConfig(cfg);

    cutscenePlaying_ = InvokeIsCutscenePlaying(host);
    if (!InvokeIsScreenFadedIn(host)) {
        lastStatus_ = "Screen is faded out (wait for fade-in)";
        return false;
    }

    const auto ped = vise::game::Player::local(host).ped();
    vise::Vec3 probePos{}, probeRot{};
    float probeFov = 0.0f, probeNear = 0.0f;
    bool hasProbePos = false, hasProbeRot = false, hasProbeFov = false, hasProbeNear = false;
    const bool hasFinalCam = TryReadFinalRenderedCam(
        host, probePos, probeRot, probeFov, probeNear,
        hasProbePos, hasProbeRot, hasProbeFov, hasProbeNear);

    // Cutscenes and non-player shots may not expose a valid player ped: allow activation whenever
    // the rendered camera is readable, a cutscene is playing, or native Photo Mode is live.
    if (!ped.valid() && !hasFinalCam && !cutscenePlaying_ && !rage::photo_cam::IsLive()) {
        lastStatus_ = "Player ped unavailable yet";
        return false;
    }

    // Snapshot pause ownership before taking over so we never unpause native Photo Mode on exit.
    enteredPauseFlags_ = InvokeGetPauseStateFlags(host);
    pauseStateFlags_ = enteredPauseFlags_;
    if (appliedPaused_ && appliedHardPause_) { // our own hold: StepTimeAndPause takes the one that lets the camera move
        InvokeSetGamePaused(host, false);
        appliedPaused_ = false;
        enteredPauseFlags_ &= ~kScriptLock;
    }
    InvokeSetThisScriptCanBePaused(host, false);
    scriptPauseImmuneApplied_ = true;

    SeedFromPlayer(host, cfg);
    if (camHandle_ != 0) {
        vise::game::Camera cam(host);
        if (cam.does_cam_exist(camHandle_)) {
            (void)cam.set_active(camHandle_, false);
            (void)cam.destroy_cam(camHandle_, false);
        }
        camHandle_ = 0;
    }

    // The engine never renders a scripted camera over its Photo Mode camera: drive that one instead.
    nativeCam_ = rage::photo_cam::IsLive();
    enteredInCutscene_ = cutscenePlaying_;
    cutsceneAutoPaused_ = false;
    lostTicks_ = 0;
    if (nativeCam_) {
        camType_ = "PHOTO_MODE";
        ApplyPoseToCam(host);
        QueryCamState(host);
    } else if (!CreateAndActivateCam(host)) {
        active_ = false;
        enteredInCutscene_ = false;
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "CREATE_CAM returned 0 (status=%d)", lastCreateStatus_);
        lastStatus_ = buf;
        return false;
    }

    active_ = true;

    // Never freeze the player ped during a cutscene or native Photo Mode (already frozen by the
    // engine, and freezing can disturb scripted/interactive scenes such as synced animations).
    if (cfg.freezePlayer && ped.valid() && !cutscenePlaying_ && !nativeCam_) {
        frozenPed_ = ped.handle();
        (void)ped.freeze_entity_position(true);
    }

    // Cutscene Photo Mode: auto-engage script-safe 0.0001x slow-time instead of SET_GAME_PAUSED
    // so the cutscene freezes cleanly without halting the script thread.
    if (cutscenePlaying_ && cfg.cutsceneAutoPause && enteredPauseFlags_ == 0u && !nativeCam_) {
        InvokeUnlockTimeScale(host);
        ApplyTimeScale(host, 0.0001f, true);
        cutsceneAutoPaused_ = true;
        appliedPaused_ = true;
        appliedHardPause_ = false;
        appliedTimeScale_ = 0.0001f;
    }

    if (cfg.updateStreamingFocus) {
        vise::game::Streaming streaming(host);
        (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
    }

    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "%s (%.1f, %.1f, %.1f)",
                  cutscenePlaying_ ? "Cutscene FreeCam active" : "FreeCam active",
                  cam_.pos[0], cam_.pos[1], cam_.pos[2]);
    lastStatus_ = buf;
    return true;
}

void RageCamSession::Deactivate(const vise_host_api_v1* host, const Config& cfg) noexcept {
    StepPhotoLocks(false);
    CancelTeleport(host, cfg);
    RestoreHiddenMaskEntities(host);

    if (host && appliedPaused_) {
        if (enteredPauseFlags_ == 0u && appliedHardPause_) {
            InvokeSetGamePaused(host, false);
        }
        appliedPaused_ = false;
    }
    if (host && scriptPauseImmuneApplied_) {
        InvokeSetThisScriptCanBePaused(host, true);
        scriptPauseImmuneApplied_ = false;
    }
    enteredPauseFlags_ = 0u;
    rage::photo_cam::Release();
    if (host && (appliedTimeScale_ != 1.0f || cutsceneAutoPaused_)) {
        if (appliedTimeScale_ < 0.01f || cutsceneAutoPaused_) {
            InvokeUnlockTimeScale(host);
        }
        ApplyTimeScale(host, 1.0f, false);
        appliedTimeScale_ = 1.0f;
    }
    if (host && enteredInCutscene_ && appliedPhotoFilterIndex_ != 0) {
        ClearPhotoFilter(host);
    }
    cutsceneAutoPaused_ = false;
    enteredInCutscene_ = false;
    if (host && appliedHudHidden_) {
        InvokeSetMinimapOverride(host, true);
        appliedHudHidden_ = false;
    }
    if (host && !appliedPlayerVisible_) {
        const auto ped = vise::game::Player::local(host).ped();
        if (ped.valid()) {
            (void)ped.set_visible(true);
        }
        appliedPlayerVisible_ = true;
    }

    if (host && host->invoke_native && !nativeCam_ && (active_ || camHandle_ != 0)) {
        vise::NativeCall nc{};
        nc.push_bool(false);
        nc.push_bool(false);
        nc.push_i32(0);
        nc.push_bool(true);
        nc.push_bool(false);
        nc.push_i32(0);
        lastRenderStatus_ = static_cast<int32_t>(
            host->invoke_native(host->ctx, vise::natives::CAMERA::RENDER_SCRIPT_CAMS, &nc.ctx));
    }

    if (host && camHandle_ != 0) {
        vise::game::Camera cam(host);
        if (cam.does_cam_exist(camHandle_)) {
            (void)cam.set_active(camHandle_, false);
            (void)cam.destroy_cam(camHandle_, false);
        }
    }
    nativeCam_ = false;
    camHandle_ = 0;
    camExists_ = false;
    camIsActive_ = false;
    camIsRendering_ = false;
    camType_ = "NONE";
    active_ = false;

    if (host && cfg.updateStreamingFocus) {
        vise::game::Streaming streaming(host);
        (void)streaming.clear_focus();
    }
    if (frozenPed_.valid() && host) {
        (void)vise::game::Entity(host, frozenPed_).freeze_entity_position(false);
        frozenPed_ = {};
    }
    for (const auto& npc : frozenNpcs_) {
        if (host && npc.valid()) {
            const vise::game::Entity ent(host, npc);
            if (ent.exists()) {
                (void)ent.freeze_entity_position(false);
            }
        }
    }
    frozenNpcs_.clear();
    appliedFreezeNpcs_ = false;

    cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    lastStatus_ = "Standby";
}

void RageCamSession::Toggle(const vise_host_api_v1* host, const Config& cfg) noexcept {
    if (active_) {
        Deactivate(host, cfg);
    } else {
        (void)Activate(host, cfg);
    }
}

void RageCamSession::ResetToPlayer(const vise_host_api_v1* host, const Config& cfg) noexcept {
    if (!host) {
        return;
    }
    if (!active_) {
        // Snapshot pause ownership before taking over so we never unpause native Photo Mode on exit.
        enteredPauseFlags_ = InvokeGetPauseStateFlags(host);
        pauseStateFlags_ = enteredPauseFlags_;
        InvokeSetThisScriptCanBePaused(host, false);
        scriptPauseImmuneApplied_ = true;
    }

    SeedFromPlayer(host, cfg);
    if (active_ && (nativeCam_ || camHandle_ != 0)) {
        ApplyPoseToCam(host);
        if (cfg.updateStreamingFocus) {
            vise::game::Streaming streaming(host);
            (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
        }
    }
    lastStatus_ = "Reset camera to player viewpoint";
}

void RageCamSession::JumpToWaypoint(const vise_host_api_v1* host,
                                    const Config& cfg,
                                    const Waypoint& wp) noexcept {
    if (!host) {
        return;
    }
    if (!active_ && !Activate(host, cfg)) {
        return;
    }
    cam_.pos[0] = wp.x;
    cam_.pos[1] = wp.y;
    cam_.pos[2] = wp.z;
    cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    cam_.pitch = ClampPitchDeg(wp.pitch);
    cam_.yaw = WrapDeg(wp.yaw);
    cam_.roll = WrapDeg(wp.roll);
    cam_.fov = std::clamp(wp.fov, cfg.fovMin, cfg.fovMax);

    ApplyPoseToCam(host);
    if (cfg.updateStreamingFocus) {
        vise::game::Streaming streaming(host);
        (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
    }
    lastStatus_ = "Jumped to " + wp.name;
}

void RageCamSession::RecallSlot(const vise_host_api_v1* host,
                                const Config& cfg,
                                const CameraSlot& slot) noexcept {
    if (!host || !slot.valid) {
        return;
    }
    if (!active_ && !Activate(host, cfg)) {
        return;
    }
    cam_.pos[0] = slot.pos[0];
    cam_.pos[1] = slot.pos[1];
    cam_.pos[2] = slot.pos[2];
    cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    cam_.pitch = ClampPitchDeg(slot.pitch);
    cam_.yaw = WrapDeg(slot.yaw);
    cam_.roll = WrapDeg(slot.roll);
    cam_.fov = std::clamp(slot.vFovDeg, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg);
    cam_.nearClip = std::clamp(slot.nearClip, 0.01f, 5.0f);
    ApplyPoseToCam(host);
    lastStatus_ = "Recalled camera slot";
}

bool RageCamSession::SetPose(const vise_host_api_v1* host,
                             const Config& cfg,
                             float x,
                             float y,
                             float z,
                             float pitchDeg,
                             float yawDeg,
                             float rollDeg,
                             float fovDeg,
                             float nearClip,
                             bool activateIfNeeded) noexcept {
    if (!host || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        return false;
    }
    if (!active_) {
        if (!activateIfNeeded || !Activate(host, cfg)) {
            return false;
        }
    }
    cam_.pos[0] = x;
    cam_.pos[1] = y;
    cam_.pos[2] = z;
    cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    if (std::isfinite(pitchDeg)) {
        cam_.pitch = ClampPitchDeg(pitchDeg);
    }
    if (std::isfinite(yawDeg)) {
        cam_.yaw = WrapDeg(yawDeg);
    }
    if (std::isfinite(rollDeg)) {
        cam_.roll = WrapDeg(rollDeg);
    }
    if (std::isfinite(fovDeg) && fovDeg > 0.0f) {
        cam_.fov = std::clamp(fovDeg, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg);
    }
    if (std::isfinite(nearClip) && nearClip > 0.0f) {
        cam_.nearClip = std::clamp(nearClip, 0.01f, 5.0f);
    }
    ApplyPoseToCam(host);
    if (cfg.updateStreamingFocus) {
        vise::game::Streaming streaming(host);
        (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
    }
    lastStatus_ = "Camera pose set";
    return true;
}

void RageCamSession::RepositionPlayer(const vise_host_api_v1* host,
                                      float x,
                                      float y,
                                      float z,
                                      float headingDeg) noexcept {
    if (!host || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        return;
    }
    const auto ped = vise::game::Player::local(host).ped();
    if (!ped.valid()) {
        return;
    }
    (void)ped.set_coords_and_heading({ x, y, z }, DegToRad(WrapDeg(headingDeg)), false, false, 0.0f);
    playerPos_[0] = x;
    playerPos_[1] = y;
    playerPos_[2] = z;
    playerHeadingRad_ = DegToRad(WrapDeg(headingDeg));
    studio_.RepeatPose();
}

void RageCamSession::BeginTeleport(const vise_host_api_v1* host,
                                   const Config& cfg,
                                   float x,
                                   float y,
                                   float z,
                                   float yawDeg,
                                   bool snapGround) noexcept {
    if (!host || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
        return;
    }

    CancelTeleport(host, cfg);

    const auto player = vise::game::Player::local(host);
    const auto ped = player.ped();
    if (!ped.valid()) {
        lastStatus_ = "Teleport unavailable: player ped invalid";
        return;
    }

    vise::game::Streaming streaming(host);
    if (streaming.is_player_switch_in_progress()) {
        lastStatus_ = "Teleport skipped: player switch in progress";
        return;
    }

    const auto veh = player.current_vehicle(false);
    const bool useVeh = veh.valid() && veh.exists();
    const vise::NativeHandle target = useVeh ? veh.handle() : ped.handle();
    const vise::Vec3 cur = vise::game::Entity(host, target).coords(true);

    teleport_.active = true;
    teleport_.isVehicle = useVeh;
    teleport_.snapGround = snapGround;
    teleport_.target = target;
    teleport_.x = x;
    teleport_.y = y;
    teleport_.z = z;
    teleport_.yawDeg = WrapDeg(yawDeg);
    teleport_.elapsedSec = 0.0f;
    teleport_.loadSceneActive = false;

    const vise::Vec3 dst{ x, y, z };
    (void)streaming.request_collision_at_coord(dst);
    (void)streaming.set_focus_pos_and_vel(dst, {});

    const float dx = x - cur.x;
    const float dy = y - cur.y;
    const float dz = z - cur.z;
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

    if (dist > 80.0f) {
        (void)vise::game::Entity(host, target).freeze_entity_position(true);
        if (streaming.is_load_scene_active()) {
            (void)streaming.load_scene_stop();
        }
        teleport_.loadSceneActive = streaming.load_scene_start_sphere(dst, 60.0f, 0);
        lastStatus_ = "Streaming collision for teleport...";
        if (!teleport_.loadSceneActive) {
            FinishTeleport(host, cfg);
        }
        return;
    }

    FinishTeleport(host, cfg);
}

void RageCamSession::StepTeleport(const vise_host_api_v1* host, const Config& cfg, float dt) noexcept {
    if (!teleport_.active || !host) {
        return;
    }
    teleport_.elapsedSec += dt;

    vise::game::Entity targetEnt(host, teleport_.target);
    if (!targetEnt.exists()) {
        CancelTeleport(host, cfg);
        lastStatus_ = "Teleport canceled: entity no longer exists";
        return;
    }

    vise::game::Streaming streaming(host);
    const vise::Vec3 dst{ teleport_.x, teleport_.y, teleport_.z };
    (void)streaming.request_collision_at_coord(dst);
    (void)streaming.set_focus_pos_and_vel(dst, {});

    const bool sceneLoaded = !teleport_.loadSceneActive || streaming.is_load_scene_loaded();
    if ((sceneLoaded && teleport_.elapsedSec >= 0.05f) || teleport_.elapsedSec >= 2.0f) {
        FinishTeleport(host, cfg);
    }
}

void RageCamSession::FinishTeleport(const vise_host_api_v1* host, const Config& cfg) noexcept {
    if (!teleport_.active || !host) {
        return;
    }

    float finalZ = teleport_.z;
    if (teleport_.snapGround) {
        vise::game::World world(host);
        auto hit = world.get_ground_z_and_normal({ teleport_.x, teleport_.y, teleport_.z + 2.0f });
        if (!hit.has_value()) {
            hit = world.get_ground_z_and_normal({ teleport_.x, teleport_.y, teleport_.z + 50.0f });
        }
        if (hit.has_value() && std::isfinite(hit->z)) {
            finalZ = hit->z + (teleport_.isVehicle ? 0.5f : 1.0f);
        }
    }

    const vise::Vec3 finalPos{ teleport_.x, teleport_.y, finalZ };
    vise::game::Entity targetEnt(host, teleport_.target);
    (void)targetEnt.set_coords_and_heading(finalPos, DegToRad(teleport_.yawDeg), false, false, 0.0f);
    studio_.RepeatPose();
    if (teleport_.isVehicle) {
        (void)vise::game::Vehicle(host, teleport_.target).set_on_ground_properly();
    }

    const bool keepFrozen =
        active_ && cfg.freezePlayer && SameHandle(teleport_.target, frozenPed_);
    if (!keepFrozen) {
        (void)targetEnt.freeze_entity_position(false);
    }

    vise::game::Streaming streaming(host);
    if (teleport_.loadSceneActive) {
        (void)streaming.load_scene_stop();
    }
    if (active_ && cfg.updateStreamingFocus) {
        (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
    } else {
        (void)streaming.clear_focus();
    }

    playerPos_[0] = finalPos.x;
    playerPos_[1] = finalPos.y;
    playerPos_[2] = finalPos.z;

    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "Teleported %s to (%.1f, %.1f, %.1f)",
                  teleport_.isVehicle ? "vehicle" : "player",
                  finalPos.x, finalPos.y, finalPos.z);
    lastStatus_ = buf;
    teleport_ = {};
}

void RageCamSession::CancelTeleport(const vise_host_api_v1* host, const Config& cfg) noexcept {
    if (!teleport_.active) {
        return;
    }
    if (host) {
        vise::game::Streaming streaming(host);
        if (teleport_.loadSceneActive) {
            (void)streaming.load_scene_stop();
        }
        const bool keepFrozen =
            active_ && cfg.freezePlayer && SameHandle(teleport_.target, frozenPed_);
        if (!keepFrozen && teleport_.target.valid()) {
            (void)vise::game::Entity(host, teleport_.target).freeze_entity_position(false);
        }
        if (active_ && cfg.updateStreamingFocus) {
            (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), {});
        } else {
            (void)streaming.clear_focus();
        }
    }
    teleport_ = {};
}

void RageCamSession::SetSpeed(float speed) noexcept {
    cam_.speed = std::clamp(speed, kSpeedMin, kSpeedMax);
}

void RageCamSession::SetFov(const vise_host_api_v1* host, const Config& cfg, float fovDeg) noexcept {
    const float lo = (std::max)(s6::optics::kMinVFovDeg, cfg.fovMin);
    const float hi = (std::min)(s6::optics::kMaxVFovDeg, cfg.fovMax);
    cam_.fov = std::clamp(fovDeg, lo, hi);
    if (active_ && nativeCam_) {
        ApplyPoseToCam(host);
    } else if (active_ && host && camHandle_ != 0) {
        (void)vise::game::Camera(host).set_cam_fov(camHandle_, std::clamp(cam_.fov, 1.0f, 130.0f));
    }
}

void RageCamSession::SetRoll(const vise_host_api_v1* host, float rollDeg) noexcept {
    cam_.roll = WrapDeg(rollDeg);
    if (active_ && nativeCam_) {
        ApplyPoseToCam(host);
    } else if (active_ && host && camHandle_ != 0) {
        (void)vise::game::Camera(host).set_cam_rot(
            camHandle_, { DegToRad(cam_.pitch), DegToRad(cam_.roll), DegToRad(cam_.yaw) }, 2, true);
    }
}

void RageCamSession::SetNearClip(const vise_host_api_v1* host, float nearClip) noexcept {
    cam_.nearClip = std::clamp(nearClip, 0.01f, 5.0f);
    if (active_ && nativeCam_) {
        ApplyPoseToCam(host);
    } else if (active_ && host && camHandle_ != 0) {
        InvokeSetCamNearClip(host, camHandle_, cam_.nearClip);
    }
}

void RageCamSession::ApplyFreezeSetting(const vise_host_api_v1* host, bool freeze) noexcept {
    if (!active_ || !host) {
        return;
    }
    if (freeze) {
        if (!frozenPed_.valid()) {
            const auto ped = vise::game::Player::local(host).ped();
            if (ped.valid()) {
                frozenPed_ = ped.handle();
                (void)ped.freeze_entity_position(true);
            }
        }
    } else if (frozenPed_.valid()) {
        (void)vise::game::Entity(host, frozenPed_).freeze_entity_position(false);
        frozenPed_ = {};
    }
}

void RageCamSession::ApplyControls(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    cam_.nearClip = std::clamp(controls.nearClip, 0.01f, 5.0f);
    cam_.foliageLodPersist = controls.foliageLodPersist;
    cutscenePlaying_ = InvokeIsCutscenePlaying(host);
    StepTimeAndPause(host, controls);
    StepAtmosphere(host, controls);
    StepPhotoFilter(host, controls);
    StepActors(host, controls);
}

void RageCamSession::ApplyOpticsNatives(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host || !active_ || (camHandle_ == 0 && !nativeCam_)) {
        return;
    }
    if (controls.foliageLodPersist) {
        InvokeOverrideLodScale(host, 2.0f);
    }
    if (controls.nativeDofDisabled) {
        InvokeClearCamDofParams(host, camHandle_);
    }
}

void RageCamSession::ApplyTimeScale(const vise_host_api_v1* host, float scale, bool force) noexcept {
    namespace fold = rage::time_fold;
    // The mode must change first: SET_TIME_SCALE folds the channels before it returns.
    if (scale < 1.0f) {
        if (fold::GreatestWins()) {
            fold::SetGreatestWins(false);
            foldHeld_ = true;
            foldHeldInCutscene_ = cutscenePlaying_;
        }
    } else {
        // The mode belongs to the scene where we found it: do not leave a cutscene's mode on in gameplay.
        if (foldHeld_ && foldHeldInCutscene_ == cutscenePlaying_) {
            fold::SetGreatestWins(true);
        }
        foldHeld_ = false;
    }
    (void)vise::game::World(host).set_time_scale(scale, force);
}

// The native Photo Mode holds the world. Lets it run for a moment, then holds it again as the game left it.
// Never calls SET_GAME_PAUSED(true) here (which freezes other script threads that Photo Mode exit never unpauses).
void RageCamSession::StepPhotoLocks(bool release) noexcept {
    const bool photo = rage::photo_cam::IsLive() && rage::photo_pause::IsPhotoModeOpen();
    if (photoReleased_ && !(release && photo)) {
        rage::photo_pause::CloseMenuLock();
        photoReleased_ = false;
    } else if (!photoReleased_ && release && photo && rage::photo_pause::OpenMenuLock()) {
        photoReleased_ = true;
    }
}

void RageCamSession::StepTimeAndPause(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    StepPhotoLocks(settleSec_ > 0.0f && !inVehicle_); // in a vehicle the game stops for good
    if (frameSkipRemaining_ > 0 || settleSec_ > 0.0f) {
        // Temporarily unpause for one tick only if we own the pause (never unpause native Photo Mode).
        if (appliedPaused_ && enteredPauseFlags_ == 0u) {
            InvokeSetGamePaused(host, false);
            appliedPaused_ = false;
        }
        if (enteredPauseFlags_ == 0u || photoReleased_) {
            if (appliedTimeScale_ < 0.01f) {
                InvokeUnlockTimeScale(host);
            }
            ApplyTimeScale(host, 1.0f, false);
            appliedTimeScale_ = 1.0f;
        }
        frameSkipRemaining_ = (std::max)(frameSkipRemaining_ - 1, 0);
        return;
    }

    if (controls.timePaused) {
        // In cutscenes or native Photo Mode, avoid SET_GAME_PAUSED (can halt script ticks or leave scripts frozen
        // after Photo Mode exit): always use the script-safe 0.0001x time-scale hold instead. The same for our
        // scripted camera: behind SET_GAME_PAUSED the picture stays where it was while the camera moves.
        const bool useHardPauseNow =
            controls.hardPause && !cutscenePlaying_ && !cutsceneAutoPaused_ && !active_ && !rage::photo_cam::IsLive();
        if (useHardPauseNow) {
            if (!appliedPaused_ || !appliedHardPause_) {
                InvokeSetGamePaused(host, true);
                appliedPaused_ = true;
                appliedHardPause_ = true;
            }
        } else {
            if (appliedPaused_ && appliedHardPause_ && enteredPauseFlags_ == 0u) {
                InvokeSetGamePaused(host, false);
            }
            // CRITICAL: NEVER pass 0.0f to SET_TIME_SCALE (trips g_TimeScaleLocked).
            InvokeUnlockTimeScale(host);
            ApplyTimeScale(host, 0.0001f, true);
            appliedPaused_ = true;
            appliedHardPause_ = false;
            appliedTimeScale_ = 0.0001f;
        }
        return;
    }

    cutsceneAutoPaused_ = false;
    if (appliedPaused_) {
        if (enteredPauseFlags_ == 0u && appliedHardPause_) {
            InvokeSetGamePaused(host, false);
        }
        appliedPaused_ = false;
    }
    const float desiredScale = std::clamp(controls.timeScale, 0.01f, 4.0f);
    const bool foldChanged = desiredScale < 1.0f && rage::time_fold::GreatestWins(); // a cutscene started
    if (std::fabs(desiredScale - appliedTimeScale_) > 1e-4f || foldChanged) {
        const bool force = desiredScale > 1.0f;
        if (force || appliedTimeScale_ < 0.01f) {
            InvokeUnlockTimeScale(host);
        }
        ApplyTimeScale(host, desiredScale, force);
        appliedTimeScale_ = desiredScale;
    }
}

void RageCamSession::ClearPhotoFilter(const vise_host_api_v1* host) noexcept {
    if (host && appliedPhotoFilterIndex_ != 0) {
        InvokeClearTimecycleModifier(host);
    }
    appliedPhotoFilterIndex_ = 0;
    appliedPhotoFilterStrength_ = 1.0f;
}

void RageCamSession::StepPhotoFilter(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    const int desiredIdx = s6::optics::ClampPhotoFilterIndex(controls.photoFilterIndex);
    const float desiredStrength = std::clamp(controls.photoFilterStrength, 0.0f, 1.0f);
    if (desiredIdx == 0) {
        if (appliedPhotoFilterIndex_ != 0) {
            ClearPhotoFilter(host);
        }
        return;
    }
    if (desiredIdx != appliedPhotoFilterIndex_) {
        const auto& preset = s6::optics::GetPhotoFilterPreset(desiredIdx);
        if (InvokeSetTimecycleModifier(host, preset.modifierHash, desiredStrength)) {
            appliedPhotoFilterIndex_ = desiredIdx;
            appliedPhotoFilterStrength_ = desiredStrength;
        }
    } else if (std::fabs(desiredStrength - appliedPhotoFilterStrength_) > 1e-3f) {
        InvokeSetTimecycleStrength(host, desiredStrength);
        appliedPhotoFilterStrength_ = desiredStrength;
    }
}

SkyReadback ReadSky(const vise_host_api_v1* host) noexcept {
    SkyReadback out{};
    if (!host || !host->invoke_native) {
        return out;
    }
    vise::NativeCall sky{};
    if (host->invoke_native(host->ctx, vise::natives::CLOCK::_GET_SKY_TIME_OF_DAY, &sky.ctx) == VISE_OK) {
        out.skyFraction = sky.return_f32();
    }
    uint32_t previous = 0u;
    uint32_t next = 0u;
    float blend = 0.0f;
    vise::NativeCall nc{};
    nc.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&previous)));
    nc.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&next)));
    nc.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&blend)));
    if (host->invoke_native(host->ctx, vise::natives::MISC::GET_CURR_WEATHER_STATE, &nc.ctx) == VISE_OK) {
        out.weatherType = next;
    }
    return out;
}

void RageCamSession::StepAtmosphere(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    if (controls.pauseClock != appliedClockPaused_) {
        vise::game::Clock(host).pause(controls.pauseClock);
        appliedClockPaused_ = controls.pauseClock;
    }
    if (controls.overrideTimeOfDay || darkWorld_) {
        if (!timeHeld_) {
            timeHeld_ = true;
            gameClockHours_ = ReadClockHours(host);
        }
        SetClockHours(host, darkWorld_ ? 0.0f : controls.timeOfDayHours);
    } else if (timeHeld_) {
        timeHeld_ = false;
        SetClockHours(host, gameClockHours_);
    }
    // The midnight of the stage is only for the eyes: the drawer and saved scenes keep the hour that comes back.
    clockHours_ = darkWorld_ ? gameClockHours_ : ReadClockHours(host);
    const float sunrise = InvokeClockHours(host, vise::natives::CLOCK::_GET_SUNRISE_TIME);
    const float sunset = InvokeClockHours(host, vise::natives::CLOCK::_GET_SUNSET_TIME);
    const bool sunKnown = sunrise > 3.0f && sunrise < 11.0f && sunset > 14.0f && sunset < 22.0f;
    sunriseHours_ = sunKnown ? sunrise : s6::world::kDefaultSunrise;
    sunsetHours_ = sunKnown ? sunset : s6::world::kDefaultSunset;

    const int weather = s6::world::ClampWeatherIndex(controls.weatherIndex);
    if (weather != appliedWeatherIndex_) {
        if (weather >= 0) {
            if (appliedWeatherIndex_ < 0) {
                gameWeatherType_ = ReadSky(host).weatherType;
            }
            InvokeSetWeather(host, s6::world::kWeathers[static_cast<size_t>(weather)].typeHash);
        } else {
            if (gameWeatherType_ != 0u) {
                InvokeSetWeather(host, gameWeatherType_);
            }
            // CLEAR_OVERRIDE_WEATHER acts on another slot and would leave the game on our weather.
            vise::NativeCall nc{};
            (void)host->invoke_native(host->ctx, vise::natives::MISC::CLEAR_WEATHER_TYPE_PERSIST, &nc.ctx);
        }
        appliedWeatherIndex_ = weather;
    }
    if (std::fabs(controls.wetnessOverride - appliedWetness_) > 1e-3f) {
        appliedWetness_ = controls.wetnessOverride;
        InvokeSetWetnessOverride(host, controls.wetnessOverride);
    }
    if (std::fabs(controls.puddleOverride - appliedPuddle_) > 1e-3f) {
        appliedPuddle_ = controls.puddleOverride;
        InvokeSetPuddleOverride(host, controls.puddleOverride);
    }
    if (controls.gameHudHidden != appliedHudHidden_) {
        appliedHudHidden_ = controls.gameHudHidden;
        InvokeSetMinimapOverride(host, !controls.gameHudHidden);
    }
}

void RageCamSession::StepActors(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    const auto player = vise::game::Player::local(host);
    const auto ped = player.ped();
    if (ped.valid()) {
        if (controls.playerVisible != appliedPlayerVisible_ && hiddenMaskEntities_.empty()) {
            appliedPlayerVisible_ = controls.playerVisible;
            (void)ped.set_visible(controls.playerVisible);
        }
        if (controls.playerInvincible != appliedPlayerInvincible_) {
            appliedPlayerInvincible_ = controls.playerInvincible;
            player.set_invincible(controls.playerInvincible);
        }
    }

    if (controls.freezeNpcs) {
        appliedFreezeNpcs_ = true;
        npcProbe_ = (npcProbe_ + 1) % kNpcProbes; // one probe per tick: the whole area takes under half a second
        const vise::NativeHandle nearPed = ProbeNpc(host, playerPos_, npcProbe_);
        if (nearPed.valid() && (!ped.valid() || !SameHandle(nearPed, ped.handle()))) {
            const vise::game::Entity ent(host, nearPed);
            if (ent.exists()) {
                if (!HandleInList(frozenNpcs_, nearPed) && frozenNpcs_.size() < 64) {
                    frozenNpcs_.push_back(nearPed);
                }
                (void)ent.freeze_entity_position(true);
            }
        }
    } else if (appliedFreezeNpcs_) {
        for (const auto& npc : frozenNpcs_) {
            if (npc.valid()) {
                const vise::game::Entity ent(host, npc);
                if (ent.exists()) {
                    (void)ent.freeze_entity_position(false);
                }
            }
        }
        frozenNpcs_.clear();
        appliedFreezeNpcs_ = false;
    }
}

// The vehicle in the middle of the picture when the user asks, else the same one as before, else the one that the character
// drives or drove last. The game puts the state back on some events, so it is checked at each tick.
void RageCamSession::StepHeadlights(const vise_host_api_v1* host, int wanted, bool open) noexcept {
    constexpr float kReachM = 100.0f;
    constexpr int32_t kWorldAndVehicles = 1 | 2; // people do not hide the vehicle behind them
    constexpr int32_t kOff = 1; // for the game: 0 = as it wants
    constexpr int32_t kOn = 2;
    if (wanted == 0 && headlightsAsked_ == 0) {
        return;
    }
    const vise::game::NativeInvoker inv(host);
    const auto there = [&](vise::NativeHandle car) { return car.valid() && vise::game::Entity(host, car).exists(); };
    const auto set = [&](vise::NativeHandle car, int32_t state) {
        (void)inv.invoke_void(vise::natives::VEHICLE::_SET_HEADLIGHT_STATE_OF_VEHICLE, car, state, int32_t{ 0 }, int32_t{ 0 });
    };
    vise::NativeHandle car = headlightCar_;
    if (open && wanted != 0 && (wanted != headlightsAsked_ || !there(car))) {
        const float yaw = s6::optics::DegToRad(cam_.yaw);
        const float pitch = s6::optics::DegToRad(cam_.pitch);
        const vise::Vec3 from = ToVise(cam_.pos);
        const vise::Vec3 to{ from.x - kReachM * std::sin(yaw) * std::cos(pitch),
                             from.y + kReachM * std::cos(yaw) * std::cos(pitch), from.z + kReachM * std::sin(pitch) };
        const auto hit = vise::game::World(host).raycast(from, to, kWorldAndVehicles);
        if (hit && there(hit->entity) && inv.call<bool>(vise::natives::ENTITY::IS_ENTITY_A_VEHICLE, hit->entity)) {
            car = hit->entity;
        } else if (!there(car)) {
            car = vise::game::Player::local(host).current_vehicle(true).handle();
        }
    }
    if (headlightsHeld_ && (!open || wanted == 0 || !SameHandle(car, headlightCar_))) {
        if (there(headlightCar_)) {
            set(headlightCar_, headlightsBefore_);
        }
        headlightsHeld_ = false;
    }
    if (open || wanted == 0) {
        headlightsAsked_ = wanted;
        headlightCar_ = wanted == 0 ? vise::NativeHandle{} : car;
    }
    if (!open || wanted == 0 || !there(car)) {
        return;
    }
    const int32_t now = inv.call<int32_t>(vise::natives::VEHICLE::_GET_HEADLIGHT_STATE, car);
    if (!headlightsHeld_) {
        headlightsHeld_ = true;
        headlightsBefore_ = now;
    }
    const int32_t state = wanted == 1 ? kOn : kOff;
    if (now != state) {
        set(car, state);
    }
}

void RageCamSession::RenderStudioLights(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host || controls.activeRig.lights.empty()) {
        return;
    }
    const float camRotDeg[3] = { cam_.pitch, cam_.yaw, cam_.roll };
    uint32_t number = 0u;
    for (const auto& light : controls.activeRig.lights) {
        ++number;
        if (!light.enabled || light.intensity <= 0.0f || light.range <= 0.0f) {
            continue;
        }
        const auto xform = s6::lights::ResolveLightTransform(
            light, cam_.pos, camRotDeg, playerPos_, playerHeadingRad_);
        if (light.castShadows && DrawWithShadows(light, xform, number)) {
            continue;
        }
        s6::lights::ComputeSpotCascade(light, xform.pos, xform.dir, cascadeScratch_, 6);
        for (const auto& node : cascadeScratch_) {
            InvokeDrawLightWithRange(host, node.pos, node.rgb, node.range, node.intensity);
        }
    }
}

bool RageCamSession::StageSubject(const vise_host_api_v1* host, int around, s6::stage::Subject& out) const noexcept {
    if (!host || !playerValid_) {
        return false;
    }
    vise::Vec3 pos{ playerPos_[0], playerPos_[1], playerPos_[2] };
    float headingRad = playerHeadingRad_;
    float middleM = 1.0f; // from the ground to the position that the game gives
    out = {};
    if (around == s6::stage::kAroundVehicle) {
        constexpr float kReachM = 15.0f;
        const auto vehicle = vise::game::Player::local(host).current_vehicle(true); // or the last one
        if (!vehicle.valid() || !vehicle.exists()) {
            return false;
        }
        const vise::Vec3 at = vehicle.coords(true);
        if (!vise::game::is_finite(at) || std::hypot(at.x - pos.x, at.y - pos.y) > kReachM) {
            return false;
        }
        pos = at;
        headingRad = vehicle.heading_rad();
        middleM = 0.6f;
        // ponytail: the size of a large car, the sliders do the rest; GET_MODEL_DIMENSIONS once its layout is known.
        out.size[0] = 2.1f;
        out.size[1] = 5.0f;
        out.size[2] = 1.6f;
    } else if (around >= 0) {
        const std::vector<StudioCast::Actor> cast = studio_.Cast();
        if (static_cast<size_t>(around) >= cast.size()) {
            return false;
        }
        pos = cast[static_cast<size_t>(around)].pos;
        headingRad = cast[static_cast<size_t>(around)].headingRad;
    } else if (cutscenePlaying_) {
        const vise::game::Entity person(host, PersonInView(host, cam_, pos));
        if (person.handle().valid() && person.exists() && vise::game::is_finite(person.coords(true))) {
            pos = person.coords(true);
            headingRad = person.heading_rad();
        }
    }
    out.pos[0] = pos.x;
    out.pos[1] = pos.y;
    out.pos[2] = pos.z - middleM;
    out.headingDeg = RadToDeg(headingRad);
    // The real ground, unless the subject stands on something that the probe does not see.
    constexpr float kProbeAgreesM = 0.4f;
    const auto ground = vise::game::World(host).get_ground_z_and_normal({ pos.x, pos.y, pos.z + 1.0f });
    if (ground && std::fabs(ground->z - out.pos[2]) < kProbeAgreesM) { // false for NaN
        out.pos[2] = ground->z;
    }
    return true;
}

vise::Vec3 RageCamSession::ActiveCameraPos(const vise_host_api_v1* host) const noexcept {
    if (active_) {
        return ToVise(cam_.pos);
    }
    vise::Vec3 finalPos{}, finalRot{};
    float finalFov = 0.0f, finalNear = 0.0f;
    bool hasPos = false, hasRot = false, hasFov = false, hasNear = false;
    if (TryReadFinalRenderedCam(host, finalPos, finalRot, finalFov, finalNear,
                                hasPos, hasRot, hasFov, hasNear) && hasPos) {
        return finalPos;
    }
    if (host) {
        const vise::Vec3 gp = vise::game::Camera(host).coords();
        if (vise::game::is_finite(gp) && (gp.x != 0.0f || gp.y != 0.0f || gp.z != 0.0f)) {
            return gp;
        }
    }
    return ToVise(cam_.pos);
}

void RageCamSession::StepStage(const vise_host_api_v1* host, const SessionControls& controls, float dt) noexcept {
    constexpr float kDarkLingerSec = 10.0f;
    const s6::stage::Stage& stage = controls.stage;
    const bool open = active_ || rage::photo_cam::IsLive();
    const std::vector<s6::stage::Panel> panels = s6::stage::GamePanels(stage, cam_.pos);
    RealBox::Env env{};
    env.open = open;
    env.running = pauseStateFlags_ == 0u;
    env.dt = dt;
    // In a cutscene the character of the player can be far from the set.
    const float* middle = cutscenePlaying_ ? cam_.pos : playerPos_;
    env.park = { middle[0], middle[1] + 40.0f, middle[2] + 40.0f };
    // A cutscene only slows down: the walls come without letting the scene run away from the picture.
    if (realBox_.Step(host, env, panels) && controls.timePaused && !cutscenePlaying_) {
        settleSec_ = kSettleSec;
    }
    bool shown = false;
    for (int i = 0; stage.visible && i < stage.count; ++i) {
        shown = shown || stage.elements[static_cast<size_t>(i)].enabled;
    }
    darkSec_ = !(shown && stage.darkWorld) ? 0.0f : (open ? kDarkLingerSec : (std::max)(darkSec_ - (env.running ? dt : 0.0f), 0.0f));
    darkWorld_ = darkSec_ > 0.0f;

    if (!shown || !open) {
        return;
    }
    constexpr uint32_t kMaskLamps = 0x10000u; // far from the numbers of the Rig
    s6::lights::StudioLight lamp{};
    cascadeScratch_.clear();
    for (int i = 0; i < stage.count; ++i) {
        const s6::stage::Element& e = stage.elements[static_cast<size_t>(i)];
        if (s6::stage::MaskLight(e, lamp)) { // without shadows there is no pattern: nothing is better
            (void)DrawWithShadows(lamp, s6::lights::ResolveLightTransform(lamp, nullptr, nullptr, nullptr, 0.0f),
                                  kMaskLamps + static_cast<uint32_t>(i));
        }
        s6::stage::LightNodes(e, cascadeScratch_);
    }
    for (const auto& node : cascadeScratch_) {
        InvokeDrawLightWithRange(host, node.pos, node.rgb, node.range, node.intensity);
    }
}

void RageCamSession::RestoreHiddenMaskEntities(const vise_host_api_v1* host) noexcept {
    if (hiddenMaskEntities_.empty()) {
        maskHiddenTicks_ = 0;
        return;
    }
    if (host) {
        for (const auto& h : hiddenMaskEntities_) {
            if (h.valid()) {
                (void)vise::game::Entity(host, h).set_visible(true);
            }
        }
    }
    hiddenMaskEntities_.clear();
    maskHiddenTicks_ = 0;
}

void RageCamSession::StepMaskResponder(const vise_host_api_v1* host, const SessionControls& controls) noexcept {
    if (!host) {
        return;
    }
    using s6::ipc::MaskPhase;
    using s6::ipc::MaskTarget;

    const auto phase = static_cast<MaskPhase>(controls.maskPhase);
    const auto target = static_cast<MaskTarget>(controls.maskTarget);

    if (phase == MaskPhase::HideEntity && target != MaskTarget::None) {
        if (hiddenMaskEntities_.empty()) {
            const auto player = vise::game::Player::local(host);
            if (target == MaskTarget::Player) {
                const auto ped = player.ped();
                if (ped.valid()) {
                    hiddenMaskEntities_.push_back(ped.handle());
                }
            } else if (target == MaskTarget::Vehicle) {
                const auto veh = player.current_vehicle(false);
                if (veh.valid()) {
                    hiddenMaskEntities_.push_back(veh.handle());
                }
            } else if (target == MaskTarget::Npcs) {
                const auto ped = player.ped();
                for (int probe = 0; probe < kNpcProbes; ++probe) {
                    const vise::NativeHandle nearPed = ProbeNpc(host, playerPos_, probe);
                    if (nearPed.valid() && (!ped.valid() || !SameHandle(nearPed, ped.handle())) &&
                        !HandleInList(hiddenMaskEntities_, nearPed)) {
                        hiddenMaskEntities_.push_back(nearPed);
                    }
                }
                for (const auto& npc : frozenNpcs_) {
                    if (npc.valid() && !HandleInList(hiddenMaskEntities_, npc)) {
                        hiddenMaskEntities_.push_back(npc);
                    }
                }
            }
            for (const auto& h : hiddenMaskEntities_) {
                (void)vise::game::Entity(host, h).set_visible(false);
            }
            maskHiddenTicks_ = 0;
        }
        lastAckedMaskPhase_ = static_cast<uint32_t>(MaskPhase::HideEntity);
    } else if (phase == MaskPhase::RestoreEntity || phase == MaskPhase::Idle) {
        if (!hiddenMaskEntities_.empty()) {
            RestoreHiddenMaskEntities(host);
        }
        lastAckedMaskPhase_ = controls.maskPhase;
    }

    // Safety auto-restore: never leave entities invisible longer than kMaxMaskHiddenTicks.
    if (!hiddenMaskEntities_.empty()) {
        ++maskHiddenTicks_;
        if (maskHiddenTicks_ >= kMaxMaskHiddenTicks) {
            RestoreHiddenMaskEntities(host);
            lastAckedMaskPhase_ = static_cast<uint32_t>(MaskPhase::RestoreEntity);
        }
    }
}

void RageCamSession::Tick(const vise_host_api_v1* host,
                          const CamInput& in,
                          const Config& cfg,
                          const SessionControls& controls,
                          float dt) noexcept {
    if (!host) {
        return;
    }
    InitFromConfig(cfg);

    if (in.toggleCam) {
        Toggle(host, cfg);
    }

    if (teleport_.active) {
        StepTeleport(host, cfg, dt);
    }

    const auto player = vise::game::Player::local(host);
    const auto ped = player.ped();
    playerValid_ = ped.valid();
    if (playerValid_) {
        const vise::Vec3 ppos = ped.coords(true);
        if (vise::game::is_finite(ppos)) {
            playerPos_[0] = ppos.x;
            playerPos_[1] = ppos.y;
            playerPos_[2] = ppos.z;
        }
        playerHeadingRad_ = ped.heading_rad();
        const auto veh = player.current_vehicle(false);
        inVehicle_ = veh.valid() && veh.exists();
    } else {
        inVehicle_ = false;
    }

    cutscenePlaying_ = InvokeIsCutscenePlaying(host);
    if (controls.pendingFrameSkips > 0) {
        frameSkipRemaining_ += std::clamp(controls.pendingFrameSkips, 1, 10);
    }
    settleSec_ = (std::max)(settleSec_ - dt, 0.0f);
    StepStage(host, controls, dt);
    StepTimeAndPause(host, controls);
    StepAtmosphere(host, controls);
    StepPhotoFilter(host, controls);
    StepActors(host, controls);
    {
        StudioCast::Env env{};
        env.character = playerValid_ ? ped.handle() : vise::NativeHandle{};
        env.inVehicle = inVehicle_;
        env.cutscene = cutscenePlaying_;
        env.stuck = inVehicle_ && rage::photo_cam::IsLive();
        env.open = active_ || rage::photo_cam::IsLive();
        constexpr uint32_t kMenuShown = 0x80u; // stays while the world runs behind an open Photo Mode
        env.running = photoReleased_ ? (pauseStateFlags_ & ~kMenuShown) == 0u : !appliedPaused_ && pauseStateFlags_ == 0u;
        env.dt = dt;
        const float seconds = studio_.Step(host, env);
        if (controls.timePaused || rage::photo_cam::IsLive()) {
            settleSec_ = (std::max)(settleSec_, seconds);
        }
    }
    StepHeadlights(host, controls.headlights, active_ || rage::photo_cam::IsLive());
    StepMaskResponder(host, controls);
    RenderStudioLights(host, controls);

    pauseStateFlags_ = InvokeGetPauseStateFlags(host);

    if (!active_) {
        // Passively mirror the final rendered camera (incl. native Photo Mode) into telemetry & IPC.
        vise::Vec3 finalPos{}, finalRotRad{};
        float finalFov = 0.0f;
        float finalNear = 0.0f;
        bool hasPos = false, hasRot = false, hasFov = false, hasNear = false;
        if (TryReadFinalRenderedCam(
                host, finalPos, finalRotRad, finalFov, finalNear,
                hasPos, hasRot, hasFov, hasNear)) {
            if (hasPos) {
                cam_.pos[0] = finalPos.x;
                cam_.pos[1] = finalPos.y;
                cam_.pos[2] = finalPos.z;
            }
            if (hasRot) {
                cam_.pitch = ClampPitchDeg(RadToDeg(finalRotRad.x));
                cam_.roll = WrapDeg(RadToDeg(finalRotRad.y));
                cam_.yaw = WrapDeg(RadToDeg(finalRotRad.z));
            }
            if (hasFov) {
                cam_.fov = std::clamp(finalFov, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg);
            }
            if (hasNear) {
                cam_.nearClip = std::clamp(finalNear, 0.01f, 5.0f);
            }
        }
        return;
    }

    if (!nativeCam_ && rage::photo_cam::IsLive()) {
        Deactivate(host, cfg);
        lastStatus_ = "Native Photo Mode took the view";
        return;
    }

    QueryCamState(host);
    if (nativeCam_) {
        // Nothing to assert: the engine renders this camera by itself.
    } else if (!camExists_) {
        (void)CreateAndActivateCam(host);
        if (camHandle_ == 0) {
            return;
        }
    } else if (!camIsActive_ || !camIsRendering_ || pauseStateFlags_ != 0u) {
        // While native Photo Mode / pause is active, re-assert script cam ownership each tick
        // so the engine's internal camera cannot silently reclaim rendering.
        AssertCamActiveAndRendering(host);
        QueryCamState(host);
    }

    // Active means the user's input goes to our camera. Give it back when that camera is not on screen:
    // native Photo Mode was closed, or a cutscene/pause state refused our scripted camera.
    const bool mustRender = nativeCam_ || (enteredPauseFlags_ != 0u && pauseStateFlags_ != 0u) || cutscenePlaying_;
    lostTicks_ = (mustRender && !camIsRendering_) ? lostTicks_ + 1 : 0;
    if (lostTicks_ >= kMaxLostTicks) {
        Deactivate(host, cfg);
        lastStatus_ = "Released: the game does not render our camera";
        return;
    }

    if (controls.pathPlaying) {
        cam_.pos[0] = controls.pathSample.x;
        cam_.pos[1] = controls.pathSample.y;
        cam_.pos[2] = controls.pathSample.z;
        cam_.pitch = ClampPitchDeg(controls.pathSample.pitch);
        cam_.yaw = WrapDeg(controls.pathSample.yaw);
        cam_.roll = WrapDeg(controls.pathSample.roll);
        cam_.fov = std::clamp(controls.pathSample.vFovDeg, s6::optics::kMinVFovDeg, s6::optics::kMaxVFovDeg);
        cam_.vel[0] = cam_.vel[1] = cam_.vel[2] = 0.0f;
    } else {
        Integrate(cam_, in, cfg, dt);
    }
    cam_.nearClip = std::clamp(controls.nearClip, 0.01f, 5.0f);
    cam_.foliageLodPersist = controls.foliageLodPersist;

    ApplyPoseToCam(host);
    ApplyOpticsNatives(host, controls);

    if (cfg.updateStreamingFocus && !teleport_.active) {
        vise::game::Streaming streaming(host);
        (void)streaming.set_focus_pos_and_vel(ToVise(cam_.pos), ToVise(cam_.vel));
    }
}

void RageCamSession::Tick(const vise_host_api_v1* host,
                          const CamInput& in,
                          const Config& cfg,
                          float dt) noexcept {
    const SessionControls defaults{};
    Tick(host, in, cfg, defaults, dt);
}

SessionSnapshot RageCamSession::Snapshot() const noexcept {
    SessionSnapshot s{};
    s.active = active_;
    s.playerValid = playerValid_;
    s.inVehicle = inVehicle_;
    s.teleportPending = teleport_.active;
    s.timePaused = appliedPaused_;
    s.nativePaused = (pauseStateFlags_ != 0u);
    s.pauseStateFlags = pauseStateFlags_;
    s.gameHudHidden = appliedHudHidden_;
    s.maskEntityHidden = !hiddenMaskEntities_.empty();
    s.lastAckedMaskPhase = lastAckedMaskPhase_;
    s.camHandle = camHandle_;
    s.camExists = camExists_;
    s.camIsActive = camIsActive_;
    s.camIsRendering = camIsRendering_;
    s.photoModeLive = rage::photo_cam::IsLive();
    s.cutscenePlaying = cutscenePlaying_;
    s.cutsceneAutoPaused = cutsceneAutoPaused_;
    s.lastCreateStatus = lastCreateStatus_;
    s.lastRenderStatus = lastRenderStatus_;
    s.camType = camType_;
    s.cam = cam_;
    s.playerPos[0] = playerPos_[0];
    s.playerPos[1] = playerPos_[1];
    s.playerPos[2] = playerPos_[2];
    s.playerHeadingRad = playerHeadingRad_;
    s.clockHours = clockHours_;
    s.sunriseHours = sunriseHours_;
    s.sunsetHours = sunsetHours_;
    s.character = studio_.Character();
    s.cast = studio_.Cast();
    s.realWalls = realBox_.Standing();
    s.lastStatus = lastStatus_;
    return s;
}

} // namespace vc
