// SPDX-License-Identifier: GPL-3.0-or-later
#include "mcp_bridge.h"

#include "mcp_framing.h"
#include "../config.h"
#include "../dxgi_hook.h"
#include "../freecam.h"
#include "../hotsample.h"
#include "../input.h"
#include "../ipc/shuttersix_ipc.h"
#include "../lights/light_rig.h"
#include "../lut/cube_lut.h"
#include "../optics/dlss_nr_presets.h"
#include "../optics/focal_math.h"
#include "../optics/photo_studio_presets.h"
#include "../paths/shot_presets.h"
#include "../paths/spline_path.h"
#include "../vicesuite.h"
#include "../world/ped_catalog.h"
#include "../world/situations.h"
#include "../world/time_weather.h"
#include "version.h"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::mcp {

namespace {

using json = nlohmann::json;

std::mutex g_lifecycleMutex;
HANDLE g_stopEvent = nullptr;
HANDLE g_thread = nullptr;
std::atomic<bool> g_running{ false };
std::atomic<bool> g_shuttingDown{ false };

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string ToLowerAscii(std::string_view s) {
    std::string out(s);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::filesystem::path GetHostProcessDir() {
    wchar_t pathBuf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, pathBuf, MAX_PATH);
    if (len == 0u || len >= MAX_PATH) {
        return {};
    }
    return std::filesystem::path(pathBuf).parent_path();
}

int WeatherIndexFromJson(const json& val) {
    if (val.is_number_integer()) {
        return s6::world::ClampWeatherIndex(val.get<int>());
    }
    if (val.is_string()) {
        if (const auto index = s6::world::FindWeather(ToLowerAscii(val.get<std::string>()))) {
            return *index;
        }
    }
    std::string known = "game";
    for (const auto& w : s6::world::kWeathers) {
        known += std::string(", ") + w.id;
    }
    throw std::runtime_error("The game has no weather " + val.dump() + ". Available: " + known);
}

const char* FisheyeName(int32_t mode) noexcept {
    switch (static_cast<s6::ipc::FisheyeMode>(mode)) {
        case s6::ipc::FisheyeMode::Stereographic: return "stereographic";
        case s6::ipc::FisheyeMode::Equidistant: return "equidistant";
        case s6::ipc::FisheyeMode::Equisolid: return "equisolid";
        case s6::ipc::FisheyeMode::Off:
        default: return "off";
    }
}

int32_t ParseFisheyeMode(const json& val) {
    if (val.is_number_integer()) {
        return std::clamp(val.get<int32_t>(), 0, 3);
    }
    if (val.is_string()) {
        const std::string s = ToLowerAscii(val.get<std::string>());
        if (s == "stereographic") return 1;
        if (s == "equidistant") return 2;
        if (s == "equisolid") return 3;
        return 0;
    }
    return 0;
}

const char* NrModeName(int32_t mode) noexcept {
    switch (static_cast<s6::ipc::NrMode>(mode)) {
        case s6::ipc::NrMode::Live: return "live";
        case s6::ipc::NrMode::CaptureOnly: return "capture_only";
        case s6::ipc::NrMode::Off:
        default: return "off";
    }
}

int32_t ParseNrMode(const json& val) {
    if (val.is_number_integer()) {
        return std::clamp(val.get<int32_t>(), 0, 2);
    }
    if (val.is_string()) {
        const std::string s = ToLowerAscii(val.get<std::string>());
        if (s == "live" || s == "on") return 1;
        if (s == "capture_only" || s == "capture") return 2;
        return 0;
    }
    return 0;
}

uint8_t ParseNrPreset(const json& val) {
    if (val.is_number_integer()) {
        return static_cast<uint8_t>(std::clamp(val.get<int>(), 0, static_cast<int>(s6::optics::NrFilterPreset::Count) - 1));
    }
    if (val.is_string()) {
        const std::string s = ToLowerAscii(val.get<std::string>());
        for (uint8_t i = 0; i < static_cast<uint8_t>(s6::optics::NrFilterPreset::Count); ++i) {
            const auto& meta = s6::optics::GetNrFilterPresetMeta(i);
            if (s == ToLowerAscii(meta.shortId) || s == ToLowerAscii(meta.uiLabel)) {
                return i;
            }
        }
        if (s == "natural") return static_cast<uint8_t>(s6::optics::NrFilterPreset::NaturalFaithful);
        if (s == "cinematic") return static_cast<uint8_t>(s6::optics::NrFilterPreset::CinematicClean);
        if (s == "portrait") return static_cast<uint8_t>(s6::optics::NrFilterPreset::PortraitKeepFaces);
        if (s == "photoreal" || s == "photoreal_2x" || s == "2pass") return static_cast<uint8_t>(s6::optics::NrFilterPreset::Photoreal2Pass);
        if (s == "editorial" || s == "editorial_3x" || s == "3pass") return static_cast<uint8_t>(s6::optics::NrFilterPreset::Editorial3Pass);
    }
    return 0u;
}

uint32_t ParseMaskTarget(const json& val) {
    if (val.is_number_integer()) {
        return static_cast<uint32_t>(std::clamp(val.get<int>(), 0, 3));
    }
    if (val.is_string()) {
        const std::string s = ToLowerAscii(val.get<std::string>());
        if (s == "player" || s == "character" || s == "ped") return 1u;
        if (s == "vehicle" || s == "car") return 2u;
        if (s == "npcs" || s == "npc" || s == "crowd") return 3u;
    }
    return 0u;
}

const char* MaskTargetName(uint32_t target) noexcept {
    switch (static_cast<s6::ipc::MaskTarget>(target)) {
        case s6::ipc::MaskTarget::Player: return "player";
        case s6::ipc::MaskTarget::Vehicle: return "vehicle";
        case s6::ipc::MaskTarget::Npcs: return "npcs";
        case s6::ipc::MaskTarget::None:
        default: return "none";
    }
}

void WaitMsSafe(uint32_t ms) {
    if (ms == 0u) {
        return;
    }
    const DWORD capped = static_cast<DWORD>(std::min<uint32_t>(ms, 15000u));
    if (g_stopEvent) {
        (void)WaitForSingleObject(g_stopEvent, capped);
    } else {
        Sleep(capped);
    }
}

const char* PedModelId(uint64_t model) noexcept {
    for (const auto& m : s6::world::kPedModels) {
        if (m.model == model) return m.id;
    }
    return "";
}

json CastJson(const vc::SessionSnapshot& snap) {
    json cast = json::array();
    for (const vc::StudioCast::Actor& a : snap.cast) {
        cast.push_back({
            { "index", cast.size() },
            { "model", a.modelName.empty() ? PedModelId(a.model) : a.modelName.c_str() },
            { "ready", a.ped.valid() },
            { "pos", { a.pos.x, a.pos.y, a.pos.z } },
            { "heading_deg", vc::WrapDeg(vc::RadToDeg(a.headingRad)) },
            { "pose", s6::world::kPoses[static_cast<size_t>(a.pose)].id },
            { "face", s6::world::kFaces[static_cast<size_t>(a.face)].id },
            { "marks", s6::world::MarkIds(a.marks) },
            { "right_hand", s6::world::kHandItems[static_cast<size_t>(a.hands[vc::StudioCast::kRight])].id },
            { "left_hand", s6::world::kHandItems[static_cast<size_t>(a.hands[vc::StudioCast::kLeft])].id },
        });
    }
    return cast;
}

template <class Table>
json CatalogIds(const Table& table) {
    json ids = json::array();
    for (const auto& entry : table) ids.push_back(entry.id);
    return ids;
}

json BuildStateJson() {
    const vc::SessionSnapshot snap = vc::FreeCam::GetSnapshot();
    const vc::SessionControls ctrl = vc::FreeCam::GetControls();
    const s6::ipc::ShutterSixIpcBlock ipc = vc::FreeCam::GetIpcSnapshot();
    const auto slots = vc::FreeCam::GetSlots();
    const auto hs = s6::hotsample::GetState();
    const auto& rig = vc::FreeCam::ActiveRig();
    const auto& paths = vc::FreeCam::Paths().GetPaths();

    const uint32_t vpW = hs.active ? hs.targetW : (ipc.nativeW > 0u ? ipc.nativeW : 1920u);
    const uint32_t vpH = hs.active ? hs.targetH : (ipc.nativeH > 0u ? ipc.nativeH : 1080u);

    json slotsArr = json::array();
    for (size_t i = 0; i < slots.size(); ++i) {
        slotsArr.push_back({
            { "slot", i + 1 },
            { "valid", slots[i].valid },
            { "focal_mm", s6::optics::VFovDegToFocalMm(slots[i].vFovDeg) },
            { "vfov_deg", slots[i].vFovDeg },
            { "pos", { slots[i].pos[0], slots[i].pos[1], slots[i].pos[2] } },
        });
    }

    s6::optics::NrFilterSettings nrFlags{};
    s6::optics::UnpackNrFilterFlags(ipc.nrFilterFlags, nrFlags);

    return json{
#ifdef SHUTTERSIX_VERSION_STRING
        { "version", SHUTTERSIX_VERSION_STRING },
#else
        { "version", VICECAM_VERSION_STRING },
#endif
        { "runtime", vc::FreeCam::RuntimeName() },
        { "pipe_active", vc::FreeCam::IsPipeActive() },
        { "depth_available", (ipc.pipeFlags & s6::ipc::PipeFlags::kDepthAvailable) != 0u },
        { "camera", {
            { "active", snap.active },
            { "cam_type", snap.camType },
            { "photo_mode_live", snap.photoModeLive },
            { "cutscene_playing", snap.cutscenePlaying },
            { "cam_is_rendering", snap.camIsRendering },
            { "pos", { snap.cam.pos[0], snap.cam.pos[1], snap.cam.pos[2] } },
            { "pitch", snap.cam.pitch },
            { "yaw", snap.cam.yaw },
            { "roll", snap.cam.roll },
            { "vfov_deg", snap.cam.fov },
            { "focal_mm", s6::optics::VFovDegToFocalMm(snap.cam.fov) },
            { "near_clip", snap.cam.nearClip },
            { "speed", snap.cam.speed },
            { "foliage_lod_persist", ctrl.foliageLodPersist },
            { "native_dof_disabled", ctrl.nativeDofDisabled },
        } },
        { "player", {
            { "valid", snap.playerValid },
            { "in_vehicle", snap.inVehicle },
            { "pos", { snap.playerPos[0], snap.playerPos[1], snap.playerPos[2] } },
            { "heading_deg", vc::WrapDeg(vc::RadToDeg(snap.playerHeadingRad)) },
            { "model", PedModelId(snap.character.model) },
            { "visible", ctrl.playerVisible },
            { "invincible", ctrl.playerInvincible },
            { "freeze_npcs", ctrl.freezeNpcs },
            { "headlights", s6::world::HeadlightsId(ctrl.headlights) },
            { "pose", s6::world::kPoses[static_cast<size_t>(snap.character.pose)].id },
            { "face", s6::world::kFaces[static_cast<size_t>(snap.character.face)].id },
            { "marks", s6::world::MarkIds(snap.character.marks) },
            { "right_hand", s6::world::kHandItems[static_cast<size_t>(snap.character.hands[vc::StudioCast::kRight])].id },
            { "left_hand", s6::world::kHandItems[static_cast<size_t>(snap.character.hands[vc::StudioCast::kLeft])].id },
        } },
        { "cast", CastJson(snap) },
        { "time", {
            { "paused", ctrl.timePaused },
            { "hard_pause", ctrl.hardPause },
            { "cutscene_auto_pause", ctrl.cutsceneAutoPause },
            { "cutscene_auto_paused", snap.cutsceneAutoPaused },
            { "native_paused", snap.nativePaused },
            { "time_scale", ctrl.timeScale },
            { "time_of_day_hours", vc::ShownTimeOfDay(ctrl, snap) },
            { "override_time", ctrl.overrideTimeOfDay },
            { "cycle_hours_per_second", ctrl.timeCycleSpeed },
            { "clock_paused", ctrl.pauseClock },
        } },
        { "atmosphere", {
            { "weather_index", ctrl.weatherIndex },
            { "weather", s6::world::WeatherId(ctrl.weatherIndex) },
            { "wetness", ctrl.wetnessOverride },
            { "puddles", ctrl.puddleOverride },
            { "hud_hidden", ctrl.gameHudHidden },
            { "letterbox_removed", ctrl.removeLetterbox },
        } },
        { "optics", {
            { "fisheye_mode", FisheyeName(ipc.fisheyeMode) },
            { "fisheye_strength", ipc.fisheyeStrength },
            { "fisheye_circular", ipc.fisheyeCircular != 0u },
            { "fisheye_chromatic", ipc.fisheyeChromatic },
            { "optical_dof_enabled", ipc.opticalDofEnabled != 0u },
            { "dof_focus_dist", ipc.dofFocusDist },
            { "dof_aperture_fstop", ipc.dofApertureFStop },
            { "dof_focus_uv", { ipc.dofFocusUv[0], ipc.dofFocusUv[1] } },
            { "frame_guide", s6::optics::GetFrameGuidePreset(ctrl.frameGuidePreset).shortId },
            { "guide_thirds", ctrl.guideRuleOfThirds },
            { "guide_center", ctrl.guideCenterMark },
            { "bypass_all_shaders", (ipc.uiFlags & s6::ipc::UiFlags::kBypassAllShaders) != 0u },
        } },
        { "color", {
            { "lut_name", std::string(ipc.activeLutName) },
            { "lut_intensity", ipc.lutIntensity },
            { "lut_loaded", (ipc.pipeFlags & s6::ipc::PipeFlags::kLutLoaded) != 0u },
            { "photo_filter", s6::optics::GetPhotoFilterPreset(ctrl.photoFilterIndex).shortId },
            { "photo_filter_index", ctrl.photoFilterIndex },
            { "photo_filter_strength", ctrl.photoFilterStrength },
            { "grain", ipc.grainIntensity },
            { "vignette", ipc.vignetteIntensity },
        } },
        { "dlss5", {
            { "detected", ipc.nrDetected != 0u },
            { "mode", NrModeName(ipc.nrMode) },
            { "preset", s6::optics::GetNrFilterPresetMeta(ipc.nrFilterPreset).shortId },
            { "passes", static_cast<int>(ipc.nrPasses) },
            { "active_passes", static_cast<int>(ipc.nrActivePasses) },
            { "style", s6::optics::NrStyleName(ipc.nrStyle) },
            { "intensity", ipc.nrIntensity },
            { "local_structure", ipc.nrLocalStructure },
            { "local_tone", ipc.nrLocalTone },
            { "skin_structure", ipc.nrSkinStructure },
            { "use_auto_mask", nrFlags.useAutoMask },
            { "multipass_capture_only", nrFlags.multipassCaptureOnly },
            { "allow_standalone", nrFlags.allowStandalone },
            { "standalone_ready", (ipc.nrHookState & (1u << 3)) != 0u },
            { "standalone_active", (ipc.nrHookState & (1u << 4)) != 0u },
        } },
        { "viewport", {
            { "width", vpW },
            { "height", vpH },
            { "native_w", ipc.nativeW },
            { "native_h", ipc.nativeH },
            { "hotsample_w", ipc.hotsampleW },
            { "hotsample_h", ipc.hotsampleH },
        } },
        { "capture", {
            { "dir", std::string(ipc.captureDir) },
            { "exr", (ipc.captureFlags & s6::ipc::CaptureFlags::kExr) != 0u },
            { "tiff", (ipc.captureFlags & s6::ipc::CaptureFlags::kTiff) != 0u },
            { "png", (ipc.captureFlags & s6::ipc::CaptureFlags::kPng) != 0u },
            { "depth", (ipc.captureFlags & s6::ipc::CaptureFlags::kDepth) != 0u },
            { "mask", (ipc.captureFlags & s6::ipc::CaptureFlags::kMask) != 0u },
            { "dual_nr", (ipc.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u },
            { "json", (ipc.captureFlags & s6::ipc::CaptureFlags::kMetadataJson) != 0u },
            { "mask_target", MaskTargetName(ipc.maskTarget) },
            { "busy", (ipc.pipeFlags & s6::ipc::PipeFlags::kCaptureBusy) != 0u },
        } },
        { "slots", slotsArr },
        { "lights_count", rig.lights.size() },
        { "paths_count", paths.size() },
        { "data_dir", PathToUtf8(vicesuite::DataDir(L"ShutterSix")) },
    };
}

json HandleListLuts() {
    json items = json::array();
    auto appendDir = [&](const std::filesystem::path& dir, std::string_view cat) {
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec)) {
            return;
        }
        const auto entries = shuttersix::lut::ScanLutDirectory(dir, cat, true);
        for (const auto& e : entries) {
            items.push_back({
                { "name", e.displayName },
                { "category", std::string(cat) },
                { "size", e.size },
            });
        }
    };

    const std::filesystem::path appRoot = vicesuite::DataDir(L"ShutterSix") / L"luts";
    appendDir(appRoot / L"starter", "Starter");
    appendDir(appRoot / L"ShutterSixPLUS", "ShutterSixPLUS");
    appendDir(appRoot / L"custom", "User");

    const std::filesystem::path gameDir = GetHostProcessDir();
    if (!gameDir.empty()) {
        const std::filesystem::path localRoot = gameDir / L"ShutterSix" / L"luts";
        appendDir(localRoot / L"starter", "Starter");
        appendDir(localRoot / L"ShutterSixPLUS", "ShutterSixPLUS");
        appendDir(localRoot / L"custom", "User");
    }

    const s6::ipc::ShutterSixIpcBlock ipc = vc::FreeCam::GetIpcSnapshot();
    return json{
        { "active_lut", std::string(ipc.activeLutName) },
        { "lut_intensity", ipc.lutIntensity },
        { "count", items.size() },
        { "luts", items },
    };
}

json HandleSetMode(const json& args) {
    if (args.contains("freecam") && args["freecam"].is_boolean()) {
        vc::FreeCam::SetActive(args["freecam"].get<bool>());
    }
    if (args.value("reset_camera", false)) {
        vc::FreeCam::ResetToPlayer();
    }
    if (args.contains("timestop") && args["timestop"].is_boolean()) {
        const bool hard = args.value("hard_pause", vc::FreeCam::GetControls().hardPause);
        vc::FreeCam::SetTimestop(args["timestop"].get<bool>(), hard);
    } else if (args.contains("hard_pause") && args["hard_pause"].is_boolean()) {
        vc::FreeCam::SetTimestop(vc::FreeCam::GetControls().timePaused, args["hard_pause"].get<bool>());
    }
    if (args.contains("time_scale") && args["time_scale"].is_number()) {
        vc::FreeCam::SetTimeScale(args["time_scale"].get<float>());
    }
    if (args.contains("frame_skip") && args["frame_skip"].is_number_integer()) {
        vc::FreeCam::QueueFrameSkip(args["frame_skip"].get<int>());
    }
    if (args.contains("hide_hud") && args["hide_hud"].is_boolean()) {
        vc::FreeCam::SetGameHudHidden(args["hide_hud"].get<bool>());
    }
    if (args.contains("drawer_open") && args["drawer_open"].is_boolean()) {
        vc::DxgiHook::SetDrawerOpen(args["drawer_open"].get<bool>());
    }
    if (args.contains("focus_loss_guard") && args["focus_loss_guard"].is_boolean()) {
        vc::Input::SetFocusLossGuard(args["focus_loss_guard"].get<bool>());
    }
    if (args.contains("remove_letterbox") && args["remove_letterbox"].is_boolean()) {
        vc::FreeCam::SetRemoveLetterbox(args["remove_letterbox"].get<bool>());
    }
    if (args.contains("cutscene_auto_pause") && args["cutscene_auto_pause"].is_boolean()) {
        vc::DxgiHook::SetCutsceneAutoPause(args["cutscene_auto_pause"].get<bool>());
    }
    WaitMsSafe(args.value("wait_ms", 40u));
    return BuildStateJson();
}

json HandleSetCameraPose(const json& args) {
    const vc::SessionSnapshot cur = vc::FreeCam::GetSnapshot();
    float x = cur.cam.pos[0];
    float y = cur.cam.pos[1];
    float z = cur.cam.pos[2];
    if (args.contains("pos") && args["pos"].is_array() && args["pos"].size() >= 3) {
        x = args["pos"][0].get<float>();
        y = args["pos"][1].get<float>();
        z = args["pos"][2].get<float>();
    }
    const float pitch = args.contains("pitch") ? args["pitch"].get<float>() : cur.cam.pitch;
    const float yaw = args.contains("yaw") ? args["yaw"].get<float>() : cur.cam.yaw;
    const float roll = args.contains("roll") ? args["roll"].get<float>() : cur.cam.roll;
    float vFov = cur.cam.fov;
    if (args.contains("focal_mm") && args["focal_mm"].is_number()) {
        vFov = s6::optics::FocalMmToVFovDeg(args["focal_mm"].get<float>());
    } else if (args.contains("vfov_deg") && args["vfov_deg"].is_number()) {
        vFov = args["vfov_deg"].get<float>();
    }
    const float nearClip = args.contains("near_clip") ? args["near_clip"].get<float>() : cur.cam.nearClip;
    const bool activate = args.value("activate", true);

    vc::FreeCam::SetCameraPose(x, y, z, pitch, yaw, roll, vFov, nearClip, activate);
    WaitMsSafe(args.value("wait_ms", 50u));
    return json{
        { "requested", {
            { "pos", { x, y, z } },
            { "pitch", pitch },
            { "yaw", yaw },
            { "roll", roll },
            { "vfov_deg", vFov },
            { "focal_mm", s6::optics::VFovDegToFocalMm(vFov) },
            { "near_clip", nearClip },
        } },
        { "camera", BuildStateJson()["camera"] },
    };
}

json HandleFrameSubject(const json& args) {
    const vc::SessionSnapshot snap = vc::FreeCam::GetSnapshot();
    const s6::ipc::ShutterSixIpcBlock ipc = vc::FreeCam::GetIpcSnapshot();
    const auto hs = s6::hotsample::GetState();

    OrbitFrameRequest req{};
    bool customTarget = false;
    if (args.contains("target") && args["target"].is_array() && args["target"].size() >= 3) {
        req.subjectPos[0] = args["target"][0].get<float>();
        req.subjectPos[1] = args["target"][1].get<float>();
        req.subjectPos[2] = args["target"][2].get<float>();
        req.subjectHeadingRad = args.contains("heading_deg") ? vc::DegToRad(args["heading_deg"].get<float>()) : 0.0f;
        req.heightOffsetM = args.value("height_offset_m", 0.0f);
        customTarget = true;
    } else {
        req.subjectPos[0] = snap.playerPos[0];
        req.subjectPos[1] = snap.playerPos[1];
        req.subjectPos[2] = snap.playerPos[2];
        req.subjectHeadingRad = snap.playerHeadingRad;
        req.heightOffsetM = args.value("height_offset_m", 0.55f);
    }

    req.azimuthDeg = args.value("azimuth_deg", 25.0f);
    req.elevationDeg = args.value("elevation_deg", 5.0f);
    req.distanceM = args.value("distance_m", 2.8f);
    if (args.contains("focal_mm") && args["focal_mm"].is_number()) {
        req.vFovDeg = s6::optics::FocalMmToVFovDeg(args["focal_mm"].get<float>());
    } else if (args.contains("vfov_deg") && args["vfov_deg"].is_number()) {
        req.vFovDeg = args["vfov_deg"].get<float>();
    } else {
        req.vFovDeg = s6::optics::FocalMmToVFovDeg(50.0f);
    }
    const uint32_t vpW = hs.active ? hs.targetW : (ipc.nativeW > 0u ? ipc.nativeW : 1920u);
    const uint32_t vpH = hs.active ? hs.targetH : (ipc.nativeH > 0u ? ipc.nativeH : 1080u);
    req.aspectRatio = (vpH > 0u) ? (static_cast<float>(vpW) / static_cast<float>(vpH)) : (16.0f / 9.0f);
    req.ruleOfThirdsX = args.value("rule_of_thirds_x", 0.0f);
    req.ruleOfThirdsY = args.value("rule_of_thirds_y", 0.0f);
    req.rollDeg = args.value("roll_deg", 0.0f);
    req.nearClip = args.value("near_clip", snap.cam.nearClip);

    const CameraPoseResult pose = ComputeOrbitPose(req);
    const bool activate = args.value("activate", true);
    vc::FreeCam::SetCameraPose(
        pose.pos[0], pose.pos[1], pose.pos[2],
        pose.pitchDeg, pose.yawDeg, pose.rollDeg,
        pose.vFovDeg, pose.nearClip, activate);
    WaitMsSafe(args.value("wait_ms", 55u));

    return json{
        { "target_mode", customTarget ? "point" : "player" },
        { "computed_pose", {
            { "pos", { pose.pos[0], pose.pos[1], pose.pos[2] } },
            { "pitch", pose.pitchDeg },
            { "yaw", pose.yawDeg },
            { "roll", pose.rollDeg },
            { "vfov_deg", pose.vFovDeg },
            { "focal_mm", pose.focalMm },
            { "near_clip", pose.nearClip },
        } },
        { "camera", BuildStateJson()["camera"] },
    };
}

json HandleMoveCamera(const json& args) {
    const vc::SessionSnapshot snap = vc::FreeCam::GetSnapshot();
    const CameraPoseResult pose = ComputeRelativeMove(
        snap.cam,
        args.value("forward_m", 0.0f),
        args.value("right_m", 0.0f),
        args.value("up_m", 0.0f),
        args.value("delta_pitch_deg", 0.0f),
        args.value("delta_yaw_deg", 0.0f),
        args.value("delta_roll_deg", 0.0f),
        args.value("delta_focal_mm", 0.0f));
    const bool activate = args.value("activate", true);
    vc::FreeCam::SetCameraPose(
        pose.pos[0], pose.pos[1], pose.pos[2],
        pose.pitchDeg, pose.yawDeg, pose.rollDeg,
        pose.vFovDeg, pose.nearClip, activate);
    WaitMsSafe(args.value("wait_ms", 50u));
    return json{
        { "camera", BuildStateJson()["camera"] },
    };
}

json HandleSlots(const json& args) {
    const std::string action = ToLowerAscii(args.value("action", "list"));
    const int slot = args.value("slot", 1);
    if (action == "save") {
        const bool ok = (slot >= 1 && slot <= static_cast<int>(vc::kNumCameraSlots)) &&
                        vc::FreeCam::SaveSlot(static_cast<size_t>(slot - 1));
        return json{ { "saved", ok }, { "slot", slot } };
    }
    if (action == "recall") {
        const bool ok = (slot >= 1 && slot <= static_cast<int>(vc::kNumCameraSlots)) &&
                        vc::FreeCam::RecallSlot(static_cast<size_t>(slot - 1));
        WaitMsSafe(45u);
        return json{ { "recalled", ok }, { "slot", slot }, { "camera", BuildStateJson()["camera"] } };
    }
    return json{ { "slots", BuildStateJson()["slots"] } };
}

json HandleSetOptics(const json& args) {
    if (args.contains("focal_mm") && args["focal_mm"].is_number()) {
        vc::FreeCam::SetFov(s6::optics::FocalMmToVFovDeg(args["focal_mm"].get<float>()));
    } else if (args.contains("vfov_deg") && args["vfov_deg"].is_number()) {
        vc::FreeCam::SetFov(args["vfov_deg"].get<float>());
    }
    if (args.contains("roll_deg") && args["roll_deg"].is_number()) {
        vc::FreeCam::SetRoll(args["roll_deg"].get<float>());
    }
    if (args.contains("near_clip") && args["near_clip"].is_number()) {
        vc::FreeCam::SetNearClip(args["near_clip"].get<float>());
    }
    if (args.contains("foliage_lod_persist") && args["foliage_lod_persist"].is_boolean()) {
        vc::FreeCam::SetFoliageLodPersist(args["foliage_lod_persist"].get<bool>());
    }
    if (args.contains("native_dof_disabled") && args["native_dof_disabled"].is_boolean()) {
        vc::FreeCam::SetNativeDofDisabled(args["native_dof_disabled"].get<bool>());
    }

    vc::FreeCam::PatchPipeIpc([args](s6::ipc::ShutterSixIpcBlock& ipc) {
        if (args.contains("fisheye_mode")) {
            ipc.fisheyeMode = ParseFisheyeMode(args["fisheye_mode"]);
        }
        if (args.contains("fisheye_strength") && args["fisheye_strength"].is_number()) {
            ipc.fisheyeStrength = std::clamp(args["fisheye_strength"].get<float>(), 0.0f, 1.0f);
        }
        if (args.contains("fisheye_circular") && args["fisheye_circular"].is_boolean()) {
            ipc.fisheyeCircular = args["fisheye_circular"].get<bool>() ? 1u : 0u;
        }
        if (args.contains("fisheye_chromatic") && args["fisheye_chromatic"].is_number()) {
            ipc.fisheyeChromatic = std::clamp(args["fisheye_chromatic"].get<float>(), 0.0f, 1.0f);
        }
        if (args.contains("optical_dof_enabled") && args["optical_dof_enabled"].is_boolean()) {
            ipc.opticalDofEnabled = args["optical_dof_enabled"].get<bool>() ? 1u : 0u;
        }
        if (args.contains("dof_aperture_fstop") && args["dof_aperture_fstop"].is_number()) {
            ipc.dofApertureFStop = std::clamp(args["dof_aperture_fstop"].get<float>(), 1.2f, 22.0f);
        }
        if (args.contains("dof_focus_dist") && args["dof_focus_dist"].is_number()) {
            ipc.dofFocusDist = std::clamp(args["dof_focus_dist"].get<float>(), 0.0001f, 1.0f);
            // Reset click-focus point to center when explicit focus distance is set (so S6_DofUseClickFocus is false).
            if (!args.contains("dof_focus_uv")) {
                ipc.dofFocusUv[0] = 0.5f;
                ipc.dofFocusUv[1] = 0.5f;
            }
        }
        if (args.contains("dof_focus_uv") && args["dof_focus_uv"].is_array() && args["dof_focus_uv"].size() >= 2) {
            ipc.dofFocusUv[0] = std::clamp(args["dof_focus_uv"][0].get<float>(), 0.0f, 1.0f);
            ipc.dofFocusUv[1] = std::clamp(args["dof_focus_uv"][1].get<float>(), 0.0f, 1.0f);
        }
        if (args.contains("bypass_all_shaders") && args["bypass_all_shaders"].is_boolean()) {
            if (args["bypass_all_shaders"].get<bool>()) {
                ipc.uiFlags |= s6::ipc::UiFlags::kBypassAllShaders;
            } else {
                ipc.uiFlags &= ~s6::ipc::UiFlags::kBypassAllShaders;
            }
        }
    });

    WaitMsSafe(args.value("wait_ms", 45u));
    const json st = BuildStateJson();
    return json{ { "camera", st["camera"] }, { "optics", st["optics"] } };
}

json HandleSetColor(const json& args) {
    if (args.contains("photo_filter") || args.contains("photo_filter_index") || args.contains("photo_filter_strength")) {
        const auto cur = vc::FreeCam::GetControls();
        int filterIdx = cur.photoFilterIndex;
        float strength = cur.photoFilterStrength;
        if (args.contains("photo_filter_index") && args["photo_filter_index"].is_number_integer()) {
            filterIdx = s6::optics::ClampPhotoFilterIndex(args["photo_filter_index"].get<int>());
        } else if (args.contains("photo_filter") && args["photo_filter"].is_string()) {
            const int found = s6::optics::FindPhotoFilterById(args["photo_filter"].get<std::string>());
            if (found >= 0) {
                filterIdx = found;
            }
        }
        if (args.contains("photo_filter_strength") && args["photo_filter_strength"].is_number()) {
            strength = std::clamp(args["photo_filter_strength"].get<float>(), 0.0f, 1.0f);
        }
        vc::FreeCam::SetPhotoFilter(filterIdx, strength);
    }
    vc::FreeCam::PatchPipeIpc([args](s6::ipc::ShutterSixIpcBlock& ipc) {
        if (args.contains("lut_name") && args["lut_name"].is_string()) {
            const std::string name = args["lut_name"].get<std::string>();
            s6::ipc::SetFixedString(ipc.activeLutName, sizeof(ipc.activeLutName), name.c_str());
            ipc.lutIndex = name.empty() ? -1 : 0;
        }
        if (args.contains("lut_intensity") && args["lut_intensity"].is_number()) {
            ipc.lutIntensity = std::clamp(args["lut_intensity"].get<float>(), 0.0f, 1.0f);
        }
        if (args.contains("grain") && args["grain"].is_number()) {
            ipc.grainIntensity = std::clamp(args["grain"].get<float>(), 0.0f, 0.25f);
        }
        if (args.contains("vignette") && args["vignette"].is_number()) {
            ipc.vignetteIntensity = std::clamp(args["vignette"].get<float>(), 0.0f, 1.0f);
        }
        if (args.contains("bypass_all_shaders") && args["bypass_all_shaders"].is_boolean()) {
            if (args["bypass_all_shaders"].get<bool>()) {
                ipc.uiFlags |= s6::ipc::UiFlags::kBypassAllShaders;
            } else {
                ipc.uiFlags &= ~s6::ipc::UiFlags::kBypassAllShaders;
            }
        }
        if (args.value("reload_luts", false)) {
            ++ipc.lutReloadSeq;
        }
    });

    WaitMsSafe(args.value("wait_ms", 55u));
    return json{ { "color", BuildStateJson()["color"] } };
}

json HandleSetDlss5(const json& args) {
    const bool persist = args.value("persist", false);
    vc::FreeCam::PatchPipeIpc([args, persist](s6::ipc::ShutterSixIpcBlock& ipc) {
        s6::optics::NrFilterSettings f{};
        f.preset = ipc.nrFilterPreset;
        f.passes = ipc.nrPasses;
        f.style = ipc.nrStyle;
        f.intensity = ipc.nrIntensity;
        f.localStructure = ipc.nrLocalStructure;
        f.localTone = ipc.nrLocalTone;
        f.skinStructure = ipc.nrSkinStructure;
        s6::optics::UnpackNrFilterFlags(ipc.nrFilterFlags, f);

        if (args.contains("preset")) {
            const uint8_t p = ParseNrPreset(args["preset"]);
            const bool keepStandalone = f.allowStandalone;
            f = s6::optics::MakePresetFilterSettings(static_cast<s6::optics::NrFilterPreset>(p));
            f.allowStandalone = keepStandalone;
        }
        if (args.contains("mode")) {
            ipc.nrMode = ParseNrMode(args["mode"]);
        }
        if (args.contains("passes") && args["passes"].is_number_integer()) {
            f.passes = static_cast<uint8_t>(std::clamp(args["passes"].get<int>(), 1, s6::optics::kMaxNrPasses));
        }
        if (args.contains("intensity") && args["intensity"].is_number()) {
            f.intensity = std::clamp(args["intensity"].get<float>(), 0.0f, 1.5f);
            f.overrideTuning = true;
        }
        if (args.contains("style") && args["style"].is_number_integer()) {
            f.style = static_cast<uint8_t>(std::clamp(args["style"].get<int>(), 0, static_cast<int>(s6::optics::NrStyle::Count) - 1));
            f.overrideTuning = true;
        }
        if (args.contains("local_structure") && args["local_structure"].is_number()) {
            f.localStructure = std::clamp(args["local_structure"].get<float>(), 0.0f, 2.0f);
            f.overrideTuning = true;
        }
        if (args.contains("local_tone") && args["local_tone"].is_number()) {
            f.localTone = std::clamp(args["local_tone"].get<float>(), 0.0f, 2.0f);
            f.overrideTuning = true;
        }
        if (args.contains("skin_structure") && args["skin_structure"].is_number()) {
            const float v = args["skin_structure"].get<float>();
            f.skinStructure = (v < 0.0f) ? -1.0f : std::clamp(v, 0.0f, 2.0f);
            f.overrideTuning = true;
        }
        if (args.contains("use_auto_mask") && args["use_auto_mask"].is_boolean()) {
            f.useAutoMask = args["use_auto_mask"].get<bool>();
        }
        if (args.contains("multipass_capture_only") && args["multipass_capture_only"].is_boolean()) {
            f.multipassCaptureOnly = args["multipass_capture_only"].get<bool>();
        }
        if (args.contains("override_tuning") && args["override_tuning"].is_boolean()) {
            f.overrideTuning = args["override_tuning"].get<bool>();
        }
        if (args.contains("allow_standalone") && args["allow_standalone"].is_boolean()) {
            f.allowStandalone = args["allow_standalone"].get<bool>();
        }
        if (args.contains("warmup_frames") && args["warmup_frames"].is_number_integer()) {
            ipc.nrWarmupFrames = static_cast<uint32_t>(std::clamp(args["warmup_frames"].get<int>(), 1, 30));
        }

        f = s6::optics::SanitizeNrFilterSettings(f);
        ipc.nrFilterPreset = f.preset;
        ipc.nrPasses = f.passes;
        ipc.nrStyle = f.style;
        ipc.nrIntensity = f.intensity;
        ipc.nrLocalStructure = f.localStructure;
        ipc.nrLocalTone = f.localTone;
        ipc.nrSkinStructure = f.skinStructure;
        ipc.nrFilterFlags = s6::optics::PackNrFilterFlags(f);

        if (persist) {
            vc::SaveDlssNrFilter(vicesuite::DataDir(L"ShutterSix"), f);
        }
    });

    WaitMsSafe(args.value("wait_ms", 50u));
    return json{ { "dlss5", BuildStateJson()["dlss5"] } };
}

json HandleSetAtmosphere(const json& args) {
    if (args.value("release_world", false)) {
        vc::FreeCam::SetTimeOfDay(false, 12.0f);
        vc::FreeCam::SetClockPaused(false);
        vc::FreeCam::SetWeatherIndex(-1);
        vc::FreeCam::SetWetnessOverride(-1.0f);
        vc::FreeCam::SetPuddleOverride(-1.0f);
    } else {
        // Read first: a weather that does not exist must not leave the other settings half applied.
        const std::optional<int> weather =
            args.contains("weather") ? std::optional<int>(WeatherIndexFromJson(args["weather"])) : std::nullopt;
        if (args.contains("time_of_day_hours") && args["time_of_day_hours"].is_number()) {
            const bool overrideTime = args.value("override_time", true);
            vc::FreeCam::SetTimeOfDay(overrideTime, args["time_of_day_hours"].get<float>());
            vc::FreeCam::SetTimeCycleSpeed(0.0f); // a time that was asked for stays, unless the call also runs the cycle
        } else if (args.contains("override_time") && args["override_time"].is_boolean()) {
            vc::FreeCam::SetTimeOfDay(args["override_time"].get<bool>(),
                                      vc::ShownTimeOfDay(vc::FreeCam::GetControls(), vc::FreeCam::GetSnapshot()));
        }
        if (args.contains("cycle_hours_per_second") && args["cycle_hours_per_second"].is_number()) {
            vc::FreeCam::SetTimeCycleSpeed(args["cycle_hours_per_second"].get<float>());
        }
        if (args.contains("clock_paused") && args["clock_paused"].is_boolean()) {
            vc::FreeCam::SetClockPaused(args["clock_paused"].get<bool>());
        }
        if (weather) {
            vc::FreeCam::SetWeatherIndex(*weather);
        }
        if (args.contains("wetness") && args["wetness"].is_number()) {
            vc::FreeCam::SetWetnessOverride(args["wetness"].get<float>());
        }
        if (args.contains("puddles") && args["puddles"].is_number()) {
            vc::FreeCam::SetPuddleOverride(args["puddles"].get<float>());
        }
        if (args.contains("remove_letterbox") && args["remove_letterbox"].is_boolean()) {
            vc::FreeCam::SetRemoveLetterbox(args["remove_letterbox"].get<bool>());
        }
    }

    WaitMsSafe(args.value("wait_ms", 50u));
    const json st = BuildStateJson();
    return json{ { "time", st["time"] }, { "atmosphere", st["atmosphere"] } };
}

json SerializeLight(const s6::lights::StudioLight& l, size_t idx) {
    const char* attachStr = (l.attachMode == s6::lights::LightAttachMode::CameraRelative)
        ? "camera"
        : ((l.attachMode == s6::lights::LightAttachMode::SubjectRelative) ? "subject" : "world");
    return json{
        { "index", idx },
        { "name", l.name },
        { "enabled", l.enabled },
        { "type", l.type == s6::lights::LightType::Spot ? "spot" : "point" },
        { "attach", attachStr },
        { "pos", { l.pos[0], l.pos[1], l.pos[2] } },
        { "dir_pitch_deg", l.dirPitchDeg },
        { "dir_yaw_deg", l.dirYawDeg },
        { "use_kelvin", l.useKelvin },
        { "kelvin", l.kelvin },
        { "rgb", { l.rgb[0], l.rgb[1], l.rgb[2] } },
        { "intensity", l.intensity },
        { "range", l.range },
        { "inner_cone_deg", l.innerConeDeg },
        { "outer_cone_deg", l.outerConeDeg },
        { "cast_shadows", l.castShadows },
    };
}

void ApplyLightFields(s6::lights::StudioLight& l, const json& args) {
    if (args.contains("name") && args["name"].is_string()) l.name = args["name"].get<std::string>();
    if (args.contains("enabled") && args["enabled"].is_boolean()) l.enabled = args["enabled"].get<bool>();
    if (args.contains("type") && args["type"].is_string()) {
        l.type = (ToLowerAscii(args["type"].get<std::string>()) == "spot")
            ? s6::lights::LightType::Spot : s6::lights::LightType::Point;
    }
    if (args.contains("attach") && args["attach"].is_string()) {
        const std::string a = ToLowerAscii(args["attach"].get<std::string>());
        if (a == "camera") l.attachMode = s6::lights::LightAttachMode::CameraRelative;
        else if (a == "subject" || a == "player") l.attachMode = s6::lights::LightAttachMode::SubjectRelative;
        else l.attachMode = s6::lights::LightAttachMode::World;
    }
    if (args.contains("pos") && args["pos"].is_array() && args["pos"].size() >= 3) {
        l.pos[0] = args["pos"][0].get<float>();
        l.pos[1] = args["pos"][1].get<float>();
        l.pos[2] = args["pos"][2].get<float>();
    }
    if (args.contains("dir_pitch_deg") && args["dir_pitch_deg"].is_number()) l.dirPitchDeg = args["dir_pitch_deg"].get<float>();
    if (args.contains("dir_yaw_deg") && args["dir_yaw_deg"].is_number()) l.dirYawDeg = args["dir_yaw_deg"].get<float>();
    if (args.contains("kelvin") && args["kelvin"].is_number()) {
        l.useKelvin = true;
        l.kelvin = std::clamp(args["kelvin"].get<float>(), 1800.0f, 12000.0f);
    }
    if (args.contains("rgb") && args["rgb"].is_array() && args["rgb"].size() >= 3) {
        l.useKelvin = false;
        l.rgb[0] = std::clamp(args["rgb"][0].get<float>(), 0.0f, 1.0f);
        l.rgb[1] = std::clamp(args["rgb"][1].get<float>(), 0.0f, 1.0f);
        l.rgb[2] = std::clamp(args["rgb"][2].get<float>(), 0.0f, 1.0f);
    }
    if (args.contains("intensity") && args["intensity"].is_number()) l.intensity = std::clamp(args["intensity"].get<float>(), 0.0f, s6::lights::kMaxIntensity);
    if (args.contains("range") && args["range"].is_number()) l.range = std::clamp(args["range"].get<float>(), 0.5f, 120.0f);
    if (args.contains("inner_cone_deg") && args["inner_cone_deg"].is_number()) l.innerConeDeg = std::clamp(args["inner_cone_deg"].get<float>(), 1.0f, 85.0f);
    if (args.contains("outer_cone_deg") && args["outer_cone_deg"].is_number()) l.outerConeDeg = std::clamp(args["outer_cone_deg"].get<float>(), l.innerConeDeg, 89.5f);
    if (args.contains("cast_shadows") && args["cast_shadows"].is_boolean()) l.castShadows = args["cast_shadows"].get<bool>();
}

json HandleStudioLights(const json& args) {
    const std::string action = ToLowerAscii(args.value("action", "list"));
    s6::lights::LightRig rig = vc::FreeCam::ActiveRig();

    if (action == "add") {
        s6::lights::StudioLight l{};
        l.name = "Light " + std::to_string(rig.lights.size() + 1);
        l.enabled = true;
        const auto snap = vc::FreeCam::GetSnapshot();
        l.pos[0] = snap.cam.pos[0];
        l.pos[1] = snap.cam.pos[1];
        l.pos[2] = snap.cam.pos[2] + 0.5f;
        l.intensity = 2.0f;
        l.range = 12.0f;
        ApplyLightFields(l, args);
        rig.lights.push_back(l);
        vc::FreeCam::SetActiveRig(rig);
    } else if (action == "update") {
        const int idx = args.value("index", -1);
        if (idx >= 0 && static_cast<size_t>(idx) < rig.lights.size()) {
            ApplyLightFields(rig.lights[static_cast<size_t>(idx)], args);
            vc::FreeCam::SetActiveRig(rig);
        }
    } else if (action == "delete") {
        const int idx = args.value("index", -1);
        if (idx >= 0 && static_cast<size_t>(idx) < rig.lights.size()) {
            rig.lights.erase(rig.lights.begin() + idx);
            vc::FreeCam::SetActiveRig(rig);
        }
    } else if (action == "clear") {
        rig.lights.clear();
        vc::FreeCam::SetActiveRig(rig);
    } else if (action == "save_rig") {
        std::vector<s6::lights::LightRig> rigs{ rig };
        const bool ok = s6::lights::SaveRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs);
        return json{ { "saved", ok }, { "count", rig.lights.size() } };
    } else if (action == "load_rig") {
        std::vector<s6::lights::LightRig> rigs;
        const bool ok = s6::lights::LoadRigsJson(s6::lights::GetDefaultRigsJsonPath(), rigs) && !rigs.empty();
        if (ok) {
            rig = rigs.front();
            vc::FreeCam::SetActiveRig(rig);
        }
        return json{ { "loaded", ok }, { "count", rig.lights.size() } };
    }

    json list = json::array();
    for (size_t i = 0; i < rig.lights.size(); ++i) {
        list.push_back(SerializeLight(rig.lights[i], i));
    }
    return json{ { "count", list.size() }, { "lights", list } };
}

json HandleDollyPath(const json& args) {
    const std::string action = ToLowerAscii(args.value("action", "list"));
    auto& mgr = vc::FreeCam::Paths();
    const int idx = args.value("index", 0);

    if (action == "create") {
        const size_t newIdx = mgr.CreatePath(args.value("name", "MCP Path"));
        return json{ { "created_index", newIdx }, { "count", mgr.GetPaths().size() } };
    }
    if (action == "append_node") {
        size_t targetIdx = static_cast<size_t>(std::max(0, idx));
        if (mgr.GetPaths().empty()) {
            targetIdx = mgr.CreatePath("MCP Path");
        }
        const auto snap = vc::FreeCam::GetSnapshot();
        s6::paths::PathNode n{};
        n.x = snap.cam.pos[0];
        n.y = snap.cam.pos[1];
        n.z = snap.cam.pos[2];
        n.pitch = snap.cam.pitch;
        n.yaw = snap.cam.yaw;
        n.roll = snap.cam.roll;
        n.vFovDeg = snap.cam.fov;
        n.durationSec = args.value("duration_sec", 3.0f);
        n.easeInOut = args.value("ease_in_out", true);
        const bool ok = mgr.AppendNode(targetIdx, n);
        return json{ { "appended", ok }, { "index", targetIdx } };
    }
    if (action == "scrub") {
        if (idx >= 0 && static_cast<size_t>(idx) < mgr.GetPaths().size()) {
            if (!vc::FreeCam::IsActive()) vc::FreeCam::SetActive(true);
            vc::FreeCam::ScrubPath(static_cast<size_t>(idx), args.value("time_sec", 0.0));
            WaitMsSafe(45u);
            return json{ { "scrubbed", true }, { "camera", BuildStateJson()["camera"] } };
        }
        return json{ { "scrubbed", false } };
    }
    if (action == "play") {
        if (idx >= 0 && static_cast<size_t>(idx) < mgr.GetPaths().size()) {
            if (!vc::FreeCam::IsActive()) vc::FreeCam::SetActive(true);
            vc::FreeCam::SetPathPlaying(true, static_cast<size_t>(idx), args.value("loop", false));
            return json{ { "playing", true } };
        }
        return json{ { "playing", false } };
    }
    if (action == "stop") {
        vc::FreeCam::SetPathPlaying(false);
        return json{ { "playing", false } };
    }
    if (action == "shot") {
        std::optional<s6::paths::ShotType> type;
        if (args.contains("type")) {
            type = s6::paths::FindShotType(args["type"].get<std::string>());
            if (!type) throw std::runtime_error("unknown shot type");
        }
        const std::string mark = args.value("mark", "");
        if (mark == "start" || mark == "end") vc::FreeCam::MarkShot(mark == "end");
        vc::FreeCam::UpdateShot([&](s6::paths::Shot& shot) {
            if (type) shot.type = *type;
            shot.distanceM = std::clamp(args.value("distance_m", shot.distanceM), 0.1f, s6::paths::kMaxShotDistanceM);
            shot.angleDeg = std::clamp(args.value("angle_deg", shot.angleDeg), 5.0f, 360.0f);
            shot.durationSec = std::clamp(args.value("duration_sec", shot.durationSec), s6::paths::kMinShotSec, s6::paths::kMaxShotSec);
            shot.ease = args.value("ease", shot.ease);
        });
        if (args.contains("play") && args["play"].get<bool>() != vc::FreeCam::IsShotPlaying()) (void)vc::FreeCam::ToggleShot();
        const int kept = args.value("keep", false) ? vc::FreeCam::KeepShot() : -1;
        const s6::paths::Shot shot = vc::FreeCam::GetShot();
        return json{
            { "type", s6::paths::kShotTypes[static_cast<size_t>(shot.type)].id },
            { "types", CatalogIds(s6::paths::kShotTypes) },
            { "ready", s6::paths::ShotReady(shot) },
            { "playing", vc::FreeCam::IsShotPlaying() },
            { "distance_m", shot.distanceM },
            { "angle_deg", shot.angleDeg },
            { "duration_sec", shot.durationSec },
            { "ease", shot.ease },
            { "kept_as_path", kept },
        };
    }
    if (action == "delete") {
        vc::FreeCam::SetPathPlaying(false);
        const bool ok = (idx >= 0) && mgr.DeletePath(static_cast<size_t>(idx));
        return json{ { "deleted", ok } };
    }
    if (action == "save") {
        const bool ok = s6::paths::SavePathsJson(s6::paths::GetDefaultPathsJsonPath(), mgr.GetPaths());
        return json{ { "saved", ok } };
    }
    if (action == "load") {
        std::vector<s6::paths::CameraPath> loaded;
        const bool ok = s6::paths::LoadPathsJson(s6::paths::GetDefaultPathsJsonPath(), loaded);
        if (ok) {
            vc::FreeCam::SetPathPlaying(false);
            mgr.GetPathsMutable() = std::move(loaded);
        }
        return json{ { "loaded", ok }, { "count", mgr.GetPaths().size() } };
    }

    json list = json::array();
    for (size_t i = 0; i < mgr.GetPaths().size(); ++i) {
        const auto& p = mgr.GetPaths()[i];
        list.push_back({
            { "index", i },
            { "name", p.name },
            { "nodes", p.nodes.size() },
            { "duration_sec", s6::paths::PathManager::TotalDuration(p) },
            { "loop", p.loop },
            { "player_relative", p.playerRelative },
        });
    }
    return json{ { "playing", vc::FreeCam::IsPathPlaying() }, { "paths", list } };
}

json HandleSetActor(const json& args) {
    // Read first: a wrong word must not leave the other settings half applied.
    uint32_t marks = 0u;
    if (args.contains("marks") && !s6::world::FindMarks(args["marks"].get<std::vector<std::string>>(), marks)) {
        throw std::runtime_error("unknown mark");
    }
    constexpr std::array<const char*, 2> kHands = { "right_hand", "left_hand" }; // by StudioCast::Hand
    std::array<int, 2> items{};
    for (size_t hand = 0; hand < kHands.size(); ++hand) {
        items[hand] = args.contains(kHands[hand]) ? s6::world::FindHandItem(args[kHands[hand]].get<std::string>()) : 0;
        if (items[hand] < 0) throw std::runtime_error("unknown hand item");
    }
    const std::string anyModel = args.contains("add_ped_model") ? args["add_ped_model"].get<std::string>() : std::string{};
    if (args.contains("add_ped_model") && !s6::world::IsModelName(anyModel)) {
        throw std::runtime_error("add_ped_model takes the name of a ped model, in lower case");
    }
    const auto known = [&args](const char* key, auto find, const char* error) {
        const int found = args.contains(key) ? find(args[key].get<std::string>()) : 0;
        if (found < 0) throw std::runtime_error(error);
        return found;
    };
    const int pedModel = known("add_ped", s6::world::FindPedModel, "unknown ped model");
    const int pose = known("pose", s6::world::FindPose, "unknown pose");
    const int face = known("face", s6::world::FindFace, "unknown face");
    const int actor = args.value("actor", vc::StudioCast::kCharacter);
    if (args.contains("headlights")) {
        const auto state = args["headlights"].is_string()
            ? s6::world::FindHeadlights(args["headlights"].get<std::string>())
            : std::nullopt;
        if (!state) throw std::runtime_error("headlights must be game, on or off");
        vc::FreeCam::SetHeadlights(*state);
    }
    if (args.contains("look_at_camera") && !args["look_at_camera"].is_boolean()) {
        throw std::runtime_error("look_at_camera must be true or false");
    }
    if (args.contains("player_visible") && args["player_visible"].is_boolean()) {
        vc::FreeCam::SetPlayerVisible(args["player_visible"].get<bool>());
    }
    if (args.contains("player_invincible") && args["player_invincible"].is_boolean()) {
        vc::FreeCam::SetPlayerInvincible(args["player_invincible"].get<bool>());
    }
    if (args.contains("freeze_npcs") && args["freeze_npcs"].is_boolean()) {
        vc::FreeCam::SetFreezeNpcs(args["freeze_npcs"].get<bool>());
    }
    if (args.contains("reposition_player") && args["reposition_player"].is_object()) {
        const auto& rp = args["reposition_player"];
        const auto snap = vc::FreeCam::GetSnapshot();
        const float x = rp.value("x", snap.playerPos[0]);
        const float y = rp.value("y", snap.playerPos[1]);
        const float z = rp.value("z", snap.playerPos[2]);
        const float h = rp.value("heading_deg", vc::RadToDeg(snap.playerHeadingRad));
        vc::FreeCam::RepositionPlayer(x, y, z, h);
    }
    if (args.contains("nudge_player") && args["nudge_player"].is_object()) {
        const auto& np = args["nudge_player"];
        const auto snap = vc::FreeCam::GetSnapshot();
        const float curH = vc::RadToDeg(snap.playerHeadingRad);
        vc::FreeCam::RepositionPlayer(
            snap.playerPos[0] + np.value("dx", 0.0f),
            snap.playerPos[1] + np.value("dy", 0.0f),
            snap.playerPos[2] + np.value("dz", 0.0f),
            curH + np.value("d_heading_deg", 0.0f));
    }
    if (args.value("teleport_player_here", false)) {
        vc::FreeCam::TeleportPlayerHere(args.value("snap_ground", true));
    }
    if (args.value("clear_cast", false)) {
        vc::FreeCam::ClearCast();
    }
    if (args.contains("add_ped")) {
        vc::FreeCam::AddPed(pedModel, args.value("at_camera", true));
    }
    if (!anyModel.empty()) {
        vc::FreeCam::AddPedModel(anyModel, args.value("at_camera", true));
    }
    if (args.contains("pose")) {
        vc::FreeCam::PlayPose(actor, pose);
    }
    if (args.contains("face")) {
        vc::FreeCam::PlayFace(actor, face);
    }
    if (args.contains("marks")) {
        vc::FreeCam::SetFaceMarks(actor, marks);
    }
    for (size_t hand = 0; hand < kHands.size(); ++hand) {
        if (args.contains(kHands[hand])) vc::FreeCam::SetHandItem(actor, static_cast<int>(hand), items[hand]);
    }
    if (args.contains("move") && args["move"].is_object()) {
        const json& m = args["move"];
        vc::FreeCam::MoveActor(actor, m.value("right_m", 0.0f), m.value("away_m", 0.0f), m.value("turn_deg", 0.0f));
    }
    if (args.value("turn_to_camera", false)) {
        vc::FreeCam::TurnToCamera(actor);
    }
    if (args.contains("look_at_camera")) {
        vc::FreeCam::LookAtCamera(actor, args["look_at_camera"].get<bool>());
    }
    if (args.value("remove", false)) {
        vc::FreeCam::RemovePed(actor);
    }
    WaitMsSafe(args.value("wait_ms", 45u));
    const json state = BuildStateJson();
    json out{ { "player", state["player"] }, { "cast", state["cast"] } };
    if (args.value("catalog", false)) {
        out["poses"] = CatalogIds(s6::world::kPoses);
        out["faces"] = CatalogIds(s6::world::kFaces);
        out["marks"] = CatalogIds(s6::world::kMarks);
        out["hand_items"] = CatalogIds(s6::world::kHandItems);
        out["add_ped_model"] = true; // the command takes any person of the game
        out["ped_models"] = CatalogIds(s6::world::kPedModels);
    }
    return out;
}

json HandleScenes(const json& args) {
    const std::string action = ToLowerAscii(args.value("action", "list"));
    const size_t index = args.value("index", size_t{ 0 });
    bool ok = true;
    if (action == "save") {
        ok = vc::FreeCam::SaveScene(args.value("name", "Scene"));
    } else if (action == "load") {
        ok = vc::FreeCam::LoadScene(index, args.value("here", true));
    } else if (action == "load_studio") {
        ok = vc::FreeCam::LoadStudio(index);
    } else if (action == "delete") {
        ok = vc::FreeCam::DeleteScene(index);
    } else if (action == "stage") {
        const int situation = s6::world::FindById(s6::world::kSituations, args.at("situation").get<std::string>());
        if (situation < 0) throw std::runtime_error("unknown situation");
        ok = vc::FreeCam::StageSituation(situation);
    } else if (action != "list") {
        throw std::runtime_error("unknown action");
    }
    WaitMsSafe(args.value("wait_ms", 45u));
    return json{ { "done", ok }, { "scenes", vc::FreeCam::SceneNames() }, { "situations", CatalogIds(s6::world::kSituations) } };
}

json HandleStage(const json& args) {
    using s6::stage::Op;
    const std::string action = ToLowerAscii(args.value("action", "list"));
    s6::stage::Request request{};
    request.index = args.value("index", 0);
    if (args.contains("around")) {
        const json& around = args["around"];
        if (around.is_number_integer() && around.get<int>() >= 0) {
            request.around = around.get<int>();
        } else if (around == "vehicle") {
            request.around = s6::stage::kAroundVehicle;
        } else if (around != "character") {
            throw std::runtime_error("around must be character, vehicle or the number of a cast member");
        }
    }

    if (action == "update") {
        bool found = false;
        vc::FreeCam::EditStage([&](s6::stage::Stage& stage) {
            stage.visible = args.value("visible", stage.visible);
            stage.darkWorld = args.value("dark_world", stage.darkWorld);
            found = request.index >= 0 && request.index < stage.count;
            if (!found) {
                return;
            }
            s6::stage::Element e = stage.elements[static_cast<size_t>(request.index)];
            e.enabled = args.value("enabled", e.enabled);
            e.size[0] = args.value("width_m", e.size[0]);
            e.size[1] = args.value("depth_m", e.size[1]);
            e.size[2] = args.value("height_m", e.size[2]);
            e.hue = args.value("hue", e.hue);
            e.saturation = args.value("saturation", e.saturation);
            e.brightness = args.value("brightness", e.brightness);
            e.lightOn = args.value("light_on", e.lightOn);
            e.intensity = args.value("intensity", e.intensity);
            e.range = args.value("range_m", e.range);
            e.tiltDeg = args.value("tilt_deg", e.tiltDeg);
            stage.elements[static_cast<size_t>(request.index)] = s6::stage::Sanitize(e);
        });
        if (!found && args.contains("index")) throw std::runtime_error("no element with this index");
    } else if (action != "list") {
        if (action == "add") {
            request.op = Op::Add;
            request.value = s6::stage::PresetFromId(args.at("preset").get<std::string>());
            if (request.value < 0) throw std::runtime_error("unknown stage preset");
        } else if (action == "remove") {
            request.op = Op::Remove;
        } else if (action == "clear") {
            request.op = Op::Clear;
        } else if (action == "line_up") {
            request.op = Op::LineUp;
        } else if (action == "fit") {
            request.op = Op::Around;
        } else if (action == "restore") {
            request.op = Op::Restore;
        } else if (action == "move") {
            request.op = Op::Nudge;
            request.move[0] = args.value("right_m", 0.0f);
            request.move[1] = args.value("away_m", 0.0f);
            request.move[2] = args.value("up_m", 0.0f);
            request.move[3] = args.value("turn_deg", 0.0f);
        } else {
            throw std::runtime_error("unknown action");
        }
        const int before = vc::FreeCam::GetStage().count;
        vc::FreeCam::PushStageRequest(request);
        // The game adds it at its next script tick. The caller needs its index: wait for it, 1 s at most when it is refused.
        for (int i = 0; request.op == Op::Add && i < 40 && vc::FreeCam::GetStage().count == before; ++i) WaitMsSafe(25u);
    }
    WaitMsSafe(args.value("wait_ms", 45u));

    const s6::stage::Stage stage = vc::FreeCam::GetStage();
    json elements = json::array();
    for (int i = 0; i < stage.count; ++i) {
        const s6::stage::Element& e = stage.elements[static_cast<size_t>(i)];
        elements.push_back({
            { "index", i }, { "preset", s6::stage::Presets()[e.preset].id }, { "enabled", e.enabled },
            { "pos", { e.pos[0], e.pos[1], e.pos[2] } }, { "heading_deg", e.headingDeg },
            { "width_m", e.size[0] }, { "depth_m", e.size[1] }, { "height_m", e.size[2] },
            { "hue", e.hue }, { "saturation", e.saturation }, { "brightness", e.brightness },
            { "light_on", e.lightOn }, { "intensity", e.intensity }, { "range_m", e.range },
            { "tilt_deg", e.tiltDeg },
        });
    }
    json presets = json::array();
    for (const s6::stage::Preset& p : s6::stage::Presets()) {
        presets.push_back(p.id);
    }
    // "available" stays for older clients: every shape is made of objects of the game now.
    return json{ { "available", true }, { "visible", stage.visible },
                 { "dark_world", stage.darkWorld }, { "real_walls", vc::FreeCam::GetSnapshot().realWalls },
                 { "elements", elements }, { "presets", presets } };
}

json HandleSetHotsampling(const json& args) {
    if (args.value("restore_native", false)) {
        const bool ok = vc::DxgiHook::RestoreNativeResolution();
        WaitMsSafe(150u);
        return json{ { "restored", ok }, { "viewport", BuildStateJson()["viewport"] } };
    }
    uint32_t w = args.value("width", 0u);
    uint32_t h = args.value("height", 0u);
    if (args.contains("preset") && args["preset"].is_string()) {
        const std::string p = ToLowerAscii(args["preset"].get<std::string>());
        if (p == "4:5" || p == "instagram" || p == "portrait_4x5") { w = 1728u; h = 2160u; }
        else if (p == "2:3" || p == "poster") { w = 1440u; h = 2160u; }
        else if (p == "1:1" || p == "square") { w = 2160u; h = 2160u; }
        else if (p == "21:9" || p == "cinemascope" || p == "scope") { w = 3840u; h = 1646u; }
        else if (p == "4k" || p == "uhd" || p == "16:9") { w = 3840u; h = 2160u; }
        else if (p == "6k") { w = 5760u; h = 3240u; }
        else if (p == "8k") { w = 7680u; h = 4320u; }
    }
    bool ok = false;
    if (w >= 320u && h >= 200u) {
        ok = vc::DxgiHook::ApplyHotsample(w, h);
        WaitMsSafe(200u);
    }
    return json{ { "applied", ok }, { "width", w }, { "height", h }, { "viewport", BuildStateJson()["viewport"] } };
}

json HandleRequestPreview(const json& args) {
    if (!vc::FreeCam::IsPipeActive()) {
        return json{
            { "ok", false },
            { "pipe_active", false },
            { "error", "ReShade companion ShutterSix_Pipe.addon64 is not active; preview requires ReShade pipe." },
        };
    }

    const uint32_t settleMs = args.value("settle_ms", 120u);
    WaitMsSafe(settleMs);

    const uint32_t targetSeq = std::max(
        vc::FreeCam::GetIpcSnapshot().previewReqSeq,
        vc::FreeCam::GetIpcSnapshot().previewAckSeq) + 1u;

    vc::FreeCam::PatchPipeIpc([targetSeq](s6::ipc::ShutterSixIpcBlock& ipc) {
        ipc.previewReqSeq = targetSeq;
    });

    const uint32_t timeoutMs = std::clamp(args.value("timeout_ms", 4000u), 200u, 15000u);
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    bool acked = false;
    while (!g_shuttingDown.load(std::memory_order_acquire) && GetTickCount64() < deadline) {
        const auto cur = vc::FreeCam::GetIpcSnapshot();
        if (cur.previewAckSeq >= targetSeq) {
            acked = true;
            break;
        }
        WaitMsSafe(20u);
    }

    const std::filesystem::path dataDir = vicesuite::DataDir(L"ShutterSix");
    const std::filesystem::path jpgPath = dataDir / L"mcp_preview.jpg";
    const std::filesystem::path depthPath = dataDir / L"mcp_depth_grid.json";
    const auto finalIpc = vc::FreeCam::GetIpcSnapshot();

    return json{
        { "ok", acked },
        { "timed_out", !acked },
        { "preview_path", PathToUtf8(jpgPath) },
        { "depth_grid_path", PathToUtf8(depthPath) },
        { "depth_available", (finalIpc.pipeFlags & s6::ipc::PipeFlags::kDepthAvailable) != 0u },
        { "pipe_active", vc::FreeCam::IsPipeActive() },
    };
}

bool ReadFileWriteTime(const std::filesystem::path& path, FILETIME& outFt) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return false;
    }
    outFt = fad.ftLastWriteTime;
    return true;
}

json HandleCaptureRaw(const json& args) {
    if (!vc::FreeCam::IsPipeActive()) {
        return json{
            { "ok", false },
            { "pipe_active", false },
            { "error", "ReShade companion ShutterSix_Pipe.addon64 is not active; RAW multi-pass capture requires ReShade pipe." },
        };
    }

    const uint32_t settleMs = args.value("settle_ms", 120u);
    WaitMsSafe(settleMs);

    const std::filesystem::path manifestPath = vicesuite::DataDir(L"ShutterSix") / L"mcp_last_capture.json";
    FILETIME beforeFt{};
    bool hadBefore = ReadFileWriteTime(manifestPath, beforeFt);

    const auto startSnap = vc::FreeCam::GetIpcSnapshot();
    const uint32_t targetSeq = std::max(startSnap.captureReqSeq, startSnap.captureAckSeq) + 1u;

    vc::FreeCam::PatchPipeIpc([args, targetSeq](s6::ipc::ShutterSixIpcBlock& ipc) {
        uint32_t flags = ipc.captureFlags;
        if (flags == 0u) {
            flags = s6::ipc::CaptureFlags::kExr | s6::ipc::CaptureFlags::kPng |
                    s6::ipc::CaptureFlags::kDepth | s6::ipc::CaptureFlags::kMetadataJson;
        }
        auto setBit = [&](const char* key, uint32_t bit) {
            if (args.contains(key) && args[key].is_boolean()) {
                if (args[key].get<bool>()) flags |= bit;
                else flags &= ~bit;
            }
        };
        setBit("exr", s6::ipc::CaptureFlags::kExr);
        setBit("tiff", s6::ipc::CaptureFlags::kTiff);
        setBit("png", s6::ipc::CaptureFlags::kPng);
        setBit("depth", s6::ipc::CaptureFlags::kDepth);
        setBit("mask", s6::ipc::CaptureFlags::kMask);
        setBit("dual_nr", s6::ipc::CaptureFlags::kDualNr);
        setBit("json", s6::ipc::CaptureFlags::kMetadataJson);

        if (args.contains("mask_target")) {
            const uint32_t mt = ParseMaskTarget(args["mask_target"]);
            ipc.maskTarget = mt;
            if (mt != 0u && !args.contains("mask")) {
                flags |= s6::ipc::CaptureFlags::kMask;
            } else if (mt == 0u && !args.contains("mask")) {
                flags &= ~s6::ipc::CaptureFlags::kMask;
            }
        }
        ipc.captureFlags = flags;
        ipc.captureReqSeq = targetSeq;
    });

    const uint32_t timeoutMs = std::clamp(args.value("timeout_ms", 15000u), 1000u, 30000u);
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    bool acked = false;
    while (!g_shuttingDown.load(std::memory_order_acquire) && GetTickCount64() < deadline) {
        const auto cur = vc::FreeCam::GetIpcSnapshot();
        if (cur.captureAckSeq >= targetSeq) {
            acked = true;
            break;
        }
        WaitMsSafe(30u);
    }

    const bool wantDualNr = args.contains("dual_nr") && args["dual_nr"].is_boolean()
                                ? args["dual_nr"].get<bool>()
                                : ((startSnap.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u);
    const bool expectDualPair = wantDualNr && (startSnap.nrDetected != 0u);

    // Wait for the background async EXR/TIFF/PNG writer to finish writing mcp_last_capture.json.
    // For Dual NR, two bundles are written sequentially (_NR_OFF then _NR_ON); wait until _NR_ON finishes
    // and merge both file lists so subsequent MCP calls never read a stale _NR_ON manifest.
    bool manifestUpdated = false;
    json lastManifest{};
    json offFiles = json::array();
    const ULONGLONG writeDeadline = std::min(deadline, GetTickCount64() + (expectDualPair ? 14000u : 8000u));
    while (acked && !g_shuttingDown.load(std::memory_order_acquire) && GetTickCount64() < writeDeadline) {
        FILETIME curFt{};
        if (ReadFileWriteTime(manifestPath, curFt) &&
            (!hadBefore || CompareFileTime(&curFt, &beforeFt) != 0)) {
            std::ifstream ifs(manifestPath, std::ios::binary);
            if (ifs.is_open()) {
                try {
                    json parsed = json::parse(ifs);
                    const std::string baseName = parsed.value("base_name", std::string{});
                    if (expectDualPair && baseName.size() >= 7u &&
                        baseName.compare(baseName.size() - 7u, 7u, "_NR_OFF") == 0) {
                        if (parsed.contains("files_written") && parsed["files_written"].is_array()) {
                            offFiles = parsed["files_written"];
                        }
                        beforeFt = curFt;
                        hadBefore = true;
                        lastManifest = std::move(parsed);
                    } else {
                        if (expectDualPair && !offFiles.empty() &&
                            parsed.contains("files_written") && parsed["files_written"].is_array()) {
                            json combined = offFiles;
                            for (const auto& f : parsed["files_written"]) {
                                combined.push_back(f);
                            }
                            parsed["files_written"] = std::move(combined);
                        }
                        lastManifest = std::move(parsed);
                        manifestUpdated = true;
                        break;
                    }
                } catch (...) {
                }
            }
        }
        WaitMsSafe(40u);
    }

    if (manifestUpdated && !lastManifest.is_null()) {
        return lastManifest;
    }
    if (!lastManifest.is_null()) {
        return lastManifest;
    }

    return json{
        { "ok", acked },
        { "acked", acked },
        { "manifest_updated", manifestUpdated },
        { "capture_dir", std::string(vc::FreeCam::GetIpcSnapshot().captureDir) },
        { "error", acked ? "Capture acknowledged; async disk write still finishing." : "Timed out waiting for capture acknowledgement." },
    };
}

std::string DispatchRequestLine(const std::string& line) {
    json resp{};
    resp["ok"] = false;
    try {
        const json req = json::parse(line);
        if (req.contains("id")) {
            resp["id"] = req["id"];
        }
        const std::string cmd = ToLowerAscii(req.value("cmd", ""));
        const json args = req.contains("args") && req["args"].is_object() ? req["args"] : json::object();

        if (cmd == "ping") {
            const auto snap = vc::FreeCam::GetSnapshot();
            const auto ipc = vc::FreeCam::GetIpcSnapshot();
            resp["ok"] = true;
            resp["data"] = {
#ifdef SHUTTERSIX_VERSION_STRING
                { "version", SHUTTERSIX_VERSION_STRING },
#else
                { "version", VICECAM_VERSION_STRING },
#endif
                { "runtime", vc::FreeCam::RuntimeName() },
                { "pipe_active", vc::FreeCam::IsPipeActive() },
                { "depth_available", (ipc.pipeFlags & s6::ipc::PipeFlags::kDepthAvailable) != 0u },
                { "nr_detected", ipc.nrDetected != 0u },
                { "photo_mode_live", snap.photoModeLive },
                { "freecam_active", snap.active },
                { "data_dir", PathToUtf8(vicesuite::DataDir(L"ShutterSix")) },
            };
        } else if (cmd == "get_state") {
            resp["ok"] = true;
            resp["data"] = BuildStateJson();
        } else if (cmd == "list_luts") {
            resp["ok"] = true;
            resp["data"] = HandleListLuts();
        } else if (cmd == "set_mode") {
            resp["ok"] = true;
            resp["data"] = HandleSetMode(args);
        } else if (cmd == "set_camera_pose") {
            resp["ok"] = true;
            resp["data"] = HandleSetCameraPose(args);
        } else if (cmd == "frame_subject") {
            resp["ok"] = true;
            resp["data"] = HandleFrameSubject(args);
        } else if (cmd == "move_camera") {
            resp["ok"] = true;
            resp["data"] = HandleMoveCamera(args);
        } else if (cmd == "slots") {
            resp["ok"] = true;
            resp["data"] = HandleSlots(args);
        } else if (cmd == "set_optics") {
            resp["ok"] = true;
            resp["data"] = HandleSetOptics(args);
        } else if (cmd == "set_color") {
            resp["ok"] = true;
            resp["data"] = HandleSetColor(args);
        } else if (cmd == "set_dlss5") {
            resp["ok"] = true;
            resp["data"] = HandleSetDlss5(args);
        } else if (cmd == "set_atmosphere") {
            resp["ok"] = true;
            resp["data"] = HandleSetAtmosphere(args);
        } else if (cmd == "studio_lights") {
            resp["ok"] = true;
            resp["data"] = HandleStudioLights(args);
        } else if (cmd == "dolly_path") {
            resp["ok"] = true;
            resp["data"] = HandleDollyPath(args);
        } else if (cmd == "scenes") {
            resp["ok"] = true;
            resp["data"] = HandleScenes(args);
        } else if (cmd == "stage") {
            resp["ok"] = true;
            resp["data"] = HandleStage(args);
        } else if (cmd == "set_actor") {
            resp["ok"] = true;
            resp["data"] = HandleSetActor(args);
        } else if (cmd == "set_hotsampling") {
            resp["ok"] = true;
            resp["data"] = HandleSetHotsampling(args);
        } else if (cmd == "request_preview") {
            const json data = HandleRequestPreview(args);
            resp["ok"] = data.value("ok", false);
            resp["data"] = data;
        } else if (cmd == "capture_raw") {
            const json data = HandleCaptureRaw(args);
            resp["ok"] = data.value("ok", false);
            resp["data"] = data;
        } else {
            resp["error"] = "Unknown MCP command: " + cmd;
        }
    } catch (const std::exception& ex) {
        resp["ok"] = false;
        resp["error"] = ex.what();
    } catch (...) {
        resp["ok"] = false;
        resp["error"] = "Unexpected error while handling MCP request";
    }
    return resp.dump() + "\n";
}

bool WriteAllOverlapped(HANDLE pipe, const std::string& data, HANDLE ioEvent) {
    size_t sent = 0;
    while (sent < data.size()) {
        OVERLAPPED ov{};
        ov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - sent, 65536u));
        const BOOL ok = WriteFile(pipe, data.data() + sent, chunk, &written, &ov);
        if (!ok) {
            const DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                return false;
            }
            HANDLE waits[2] = { ioEvent, g_stopEvent };
            const DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, 5000);
            if (waitRes != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &ov);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &written, FALSE)) {
                return false;
            }
        }
        sent += written;
    }
    return true;
}

void ServeClient(HANDLE pipe, HANDLE ioEvent) {
    std::string accum;
    char buf[4096]{};
    while (!g_shuttingDown.load(std::memory_order_acquire)) {
        OVERLAPPED ov{};
        ov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        DWORD got = 0;
        const BOOL ok = ReadFile(pipe, buf, sizeof(buf), &got, &ov);
        if (!ok) {
            const DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { ioEvent, g_stopEvent };
                const DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (waitRes != WAIT_OBJECT_0) {
                    CancelIoEx(pipe, &ov);
                    break;
                }
                if (!GetOverlappedResult(pipe, &ov, &got, FALSE) || got == 0u) {
                    break;
                }
            } else {
                break;
            }
        }
        if (got == 0u) {
            break;
        }
        accum.append(buf, got);
        if (accum.size() > 1024u * 1024u) {
            break; // Guard against unbounded request framing
        }
        for (;;) {
            const size_t nl = accum.find('\n');
            if (nl == std::string::npos) {
                break;
            }
            std::string line = accum.substr(0, nl);
            accum.erase(0, nl + 1u);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line.empty()) {
                continue;
            }
            vc::FreeCam::SetMcpClientActivity(true);
            const std::string reply = DispatchRequestLine(line);
            if (!WriteAllOverlapped(pipe, reply, ioEvent)) {
                return;
            }
        }
    }
}

DWORD WINAPI PipeServerThreadProc(LPVOID) {
    HANDLE ioEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ioEvent) {
        g_running.store(false, std::memory_order_release);
        vc::FreeCam::SetMcpBridgeActive(false);
        return 0;
    }

    vc::FreeCam::LogEvent("MCP Bridge started on \\\\.\\pipe\\ShutterSix_MCP_v1 (local-only)");
    vc::FreeCam::SetMcpBridgeActive(true);

    // Keep a single Named Pipe instance open across client sessions (DisconnectNamedPipe ->
    // ConnectNamedPipe) so back-to-back MCP tool calls never hit a transient ERROR_FILE_NOT_FOUND gap.
    HANDLE pipe = INVALID_HANDLE_VALUE;
    while (!g_shuttingDown.load(std::memory_order_acquire)) {
        if (pipe == INVALID_HANDLE_VALUE) {
            pipe = CreateNamedPipeW(
                kPipeName,
                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                4u,
                65536u,
                65536u,
                0u,
                nullptr);
            if (pipe == INVALID_HANDLE_VALUE) {
                WaitMsSafe(500u);
                continue;
            }
        }

        OVERLAPPED ov{};
        ov.hEvent = ioEvent;
        ResetEvent(ioEvent);
        bool connected = false;
        if (ConnectNamedPipe(pipe, &ov)) {
            connected = true;
        } else {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                connected = true;
            } else if (err == ERROR_IO_PENDING) {
                HANDLE waits[2] = { ioEvent, g_stopEvent };
                const DWORD waitRes = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (waitRes == WAIT_OBJECT_0) {
                    DWORD ignored = 0;
                    connected = GetOverlappedResult(pipe, &ov, &ignored, FALSE) != 0;
                } else {
                    CancelIoEx(pipe, &ov);
                }
            } else {
                CloseHandle(pipe);
                pipe = INVALID_HANDLE_VALUE;
                WaitMsSafe(100u);
                continue;
            }
        }

        if (connected && !g_shuttingDown.load(std::memory_order_acquire)) {
            vc::FreeCam::SetMcpClientActivity(true);
            ServeClient(pipe, ioEvent);
            vc::FreeCam::SetMcpClientActivity(false);
            FlushFileBuffers(pipe);
            DisconnectNamedPipe(pipe);
        }
    }

    if (pipe != INVALID_HANDLE_VALUE) {
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }

    CloseHandle(ioEvent);
    vc::FreeCam::SetMcpBridgeActive(false);
    g_running.store(false, std::memory_order_release);
    vc::FreeCam::LogEvent("MCP Bridge stopped");
    return 0;
}

} // namespace

void SetEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(g_lifecycleMutex);
    if (enabled) {
        if (g_running.load(std::memory_order_acquire)) {
            return;
        }
        if (g_thread) {
            WaitForSingleObject(g_thread, 2000);
            CloseHandle(g_thread);
            g_thread = nullptr;
        }
        if (!g_stopEvent) {
            g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        } else {
            ResetEvent(g_stopEvent);
        }
        if (!g_stopEvent) {
            return;
        }
        g_shuttingDown.store(false, std::memory_order_release);
        g_running.store(true, std::memory_order_release);
        g_thread = CreateThread(nullptr, 0, &PipeServerThreadProc, nullptr, 0, nullptr);
        if (!g_thread) {
            g_running.store(false, std::memory_order_release);
            vc::FreeCam::SetMcpBridgeActive(false);
        }
    } else {
        g_shuttingDown.store(true, std::memory_order_release);
        if (g_stopEvent) {
            SetEvent(g_stopEvent);
        }
        if (g_thread) {
            WaitForSingleObject(g_thread, 2000);
            CloseHandle(g_thread);
            g_thread = nullptr;
        }
        g_running.store(false, std::memory_order_release);
        vc::FreeCam::SetMcpBridgeActive(false);
    }
}

bool IsRunning() noexcept {
    return g_running.load(std::memory_order_acquire);
}

bool IsClientConnected() noexcept {
    return vc::FreeCam::IsMcpClientConnected();
}

void ShutdownForProcessExit() noexcept {
    g_shuttingDown.store(true, std::memory_order_release);
    if (g_stopEvent) {
        SetEvent(g_stopEvent);
    }
}

} // namespace s6::mcp
