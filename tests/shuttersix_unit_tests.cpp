// SPDX-License-Identifier: GPL-3.0-or-later
#include "shuttersix_unit_tests.h"

#include "capture/capture_bundle.h"
#include "capture/cutout_mask.h"
#include "capture/exr_writer.h"
#include "capture/png_writer.h"
#include "capture/tiff_writer.h"
#include "ipc/shuttersix_ipc.h"
#include "lights/light_rig.h"
#include "lut/cube_lut.h"
#include "lut/starter_luts.h"
#include "optics/focal_math.h"
#include "paths/spline_path.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

void Expect(bool cond, const char* name, const std::string& detail = {}) {
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "[FAIL] " << name;
        if (!detail.empty()) {
            std::cout << " -- " << detail;
        }
        std::cout << '\n';
    }
}

bool Near(float a, float b, float eps = 1e-3f) {
    return std::fabs(a - b) <= eps;
}

std::vector<uint8_t> ReadAllBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return {};
    }
    const auto sz = in.tellg();
    if (sz <= 0) {
        return {};
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<std::size_t>(sz));
    in.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

std::filesystem::path FindRepoRoot() {
    // Support running shuttersix_tests.exe from build/Release, build, or repo root.
    std::filesystem::path cur = std::filesystem::current_path();
    for (int i = 0; i < 6; ++i) {
        if (std::filesystem::exists(cur / "assets" / "luts" / "starter" / "Kodak_2383_Clean.cube")) {
            return cur;
        }
        if (!cur.has_parent_path() || cur == cur.parent_path()) {
            break;
        }
        cur = cur.parent_path();
    }
    return std::filesystem::path(R"(d:\ShutterSix)");
}

// ============================================================================
// 1. Focal-length & Optics Math
// ============================================================================
void TestOpticsMath() {
    using namespace s6::optics;

    Expect(Near(kMinVFovDeg, 1.0f, 1e-5f), "optics.min_vfov");
    Expect(Near(kMaxVFovDeg, 145.0f, 1e-5f), "optics.max_vfov");
    Expect(Near(ClampVFovDeg(-10.0f), 1.0f, 1e-5f), "optics.clamp_low");
    Expect(Near(ClampVFovDeg(220.0f), 145.0f, 1e-5f), "optics.clamp_high");

    // Exact formula check: f = 24 / (2 * tan(vFov / 2))
    const float expected50 = 24.0f / (2.0f * std::tan(DegToRad(50.0f) * 0.5f));
    Expect(Near(VFovDegToFocalMm(50.0f), expected50, 1e-3f), "optics.vfov_to_focal_50deg");

    // Round-trip across full range
    for (float fov : {1.0f, 12.0f, 24.0f, 39.6f, 50.0f, 90.0f, 130.0f, 145.0f}) {
        const float mm = VFovDegToFocalMm(fov);
        const float rt = FocalMmToVFovDeg(mm);
        Expect(Near(rt, fov, 0.05f), "optics.roundtrip_vfov_focal");
    }

    // 9 quick focal stops
    Expect(kFocalStops.size() == 9, "optics.nine_focal_stops");
    Expect(Near(kFocalStops.front(), 12.0f) && Near(kFocalStops.back(), 600.0f), "optics.stops_bounds");
    Expect(Near(StepFocalStop(35.0f, 1), 50.0f), "optics.step_stop_up");
    Expect(Near(StepFocalStop(35.0f, -1), 24.0f), "optics.step_stop_down");
    Expect(Near(StepFocalStop(12.0f, -3), 12.0f), "optics.step_stop_clamp_low");
    Expect(Near(StepFocalStop(600.0f, 3), 600.0f), "optics.step_stop_clamp_high");

    // Smooth logarithmic wheel zoom
    const float wider = SmoothWheelFocalMm(50.0f, -1.0f);
    const float tighter = SmoothWheelFocalMm(50.0f, 1.0f);
    Expect(wider < 50.0f && tighter > 50.0f, "optics.wheel_zoom_direction");
    const float ratioLow = SmoothWheelFocalMm(12.0f, 1.0f) / 12.0f;
    const float ratioHigh = SmoothWheelFocalMm(600.0f, 1.0f) / 600.0f;
    Expect(Near(ratioLow, ratioHigh, 1e-3f), "optics.wheel_zoom_logarithmic");

    // Fisheye vFOV auto-boost into [130, 145]
    Expect(Near(ComputeFisheyeTargetVFov(45.0f, 0, 1.0f), 45.0f), "optics.fisheye_off_unchanged");
    const float boostedMin = ComputeFisheyeTargetVFov(45.0f, 1, 0.01f);
    const float boostedMax = ComputeFisheyeTargetVFov(45.0f, 2, 1.5f);
    Expect(boostedMin >= 130.0f && boostedMin <= 145.0f, "optics.fisheye_boost_floor");
    Expect(Near(boostedMax, 145.0f, 1e-3f), "optics.fisheye_boost_max");

    std::cout << "[PASS] Optics math\n";
}

// ============================================================================
// 2. Catmull-Rom Spline Paths
// ============================================================================
void TestSplinePaths(const std::filesystem::path& tempDir) {
    using namespace s6::paths;

    PathManager mgr;
    const std::size_t idx = mgr.CreatePath("Test Dolly");
    Expect(mgr.RenamePath(idx, "Ocean Drive"), "paths.rename");

    PathNode n0;
    n0.x = 0.0f; n0.y = 0.0f; n0.z = 10.0f;
    n0.yaw = 170.0f; n0.vFovDeg = 50.0f;
    n0.overrideTimeOfDay = true; n0.timeOfDayHours = 23.0f;
    n0.durationSec = 2.0f; n0.easeInOut = false;

    PathNode n1 = n0;
    n1.x = 10.0f; n1.y = 5.0f; n1.z = 12.0f;
    n1.yaw = -170.0f; n1.vFovDeg = 35.0f;
    n1.timeOfDayHours = 1.0f; // wraps across midnight

    PathNode n2 = n1;
    n2.x = 20.0f; n2.y = 0.0f; n2.z = 10.0f;
    n2.yaw = -150.0f; n2.vFovDeg = 28.0f;

    Expect(mgr.AppendNode(idx, n0), "paths.append0");
    Expect(mgr.AppendNode(idx, n2), "paths.append2");
    Expect(mgr.InsertNode(idx, 1, n1), "paths.insert1");
    Expect(mgr.GetPath(idx) && mgr.GetPath(idx)->nodes.size() == 3, "paths.count3");

    const auto* path = mgr.GetPath(idx);
    Expect(Near(PathManager::TotalDuration(*path), 4.0f, 1e-3f), "paths.total_duration");

    // Shortest-arc yaw across +-180 deg at midpoint of segment 0 (t=1.0s)
    const auto mid = PathManager::Evaluate(*path, 1.0, false);
    const float yawDist = std::fabs(ShortestAngleDeltaDeg(mid.yaw, 180.0f));
    Expect(yawDist < 2.0f, "paths.shortest_arc_yaw", "yaw=" + std::to_string(mid.yaw));

    // 24h ToD wraparound across midnight (23.0 -> 1.0 midpoint should be ~0.0 / 24.0)
    const float todDist = std::min(std::fabs(mid.timeOfDayHours - 0.0f),
                                   std::fabs(mid.timeOfDayHours - 24.0f));
    Expect(mid.overrideTimeOfDay && todDist < 0.2f, "paths.tod_wraparound",
           "tod=" + std::to_string(mid.timeOfDayHours));

    // Position continuity near node 1 (t=2.0s)
    const auto pre = PathManager::Evaluate(*path, 1.999, false);
    const auto post = PathManager::Evaluate(*path, 2.001, false);
    Expect(Near(pre.x, post.x, 0.05f) && Near(pre.y, post.y, 0.05f) && Near(pre.z, post.z, 0.05f),
           "paths.position_continuity");

    // Player-relative coordinate round-trip
    const float playerPos[3]{120.0f, -45.0f, 8.5f};
    const float headingRad = 0.78539816f; // 45 deg
    const PathNode local = WorldToPlayerLocal(n1, playerPos, headingRad);
    const PathNode worldRt = PlayerLocalToWorld(local, playerPos, headingRad);
    Expect(Near(worldRt.x, n1.x, 1e-3f) && Near(worldRt.y, n1.y, 1e-3f) && Near(worldRt.z, n1.z, 1e-3f),
           "paths.player_relative_roundtrip");

    // Deterministic handheld shake
    const auto s1 = EvaluateHandheldShake(1.234, 0.15f, 1.5f);
    const auto s2 = EvaluateHandheldShake(1.234, 0.15f, 1.5f);
    Expect(Near(s1.posOffset[0], s2.posOffset[0], 1e-6f) &&
               Near(s1.rotOffsetDeg[1], s2.rotOffsetDeg[1], 1e-6f),
           "paths.shake_deterministic");
    const auto sZero = EvaluateHandheldShake(1.234, 0.0f, 1.5f);
    Expect(Near(sZero.posOffset[0], 0.0f, 1e-6f), "paths.shake_zero_amp");

    // Node replace & delete
    Expect(mgr.ReplaceNode(idx, 2, n2), "paths.replace");
    Expect(mgr.DeleteNode(idx, 2), "paths.delete_node");
    Expect(mgr.GetPath(idx)->nodes.size() == 2, "paths.count2");

    // JSON save/load round-trip
    const auto jsonPath = tempDir / "test_paths.json";
    std::string err;
    Expect(SavePathsJson(jsonPath, mgr.GetPaths(), &err), "paths.json_save", err);
    std::vector<CameraPath> loaded;
    Expect(LoadPathsJson(jsonPath, loaded, &err), "paths.json_load", err);
    Expect(loaded.size() == 1 && loaded[0].name == "Ocean Drive" && loaded[0].nodes.size() == 2,
           "paths.json_roundtrip");

    std::cout << "[PASS] Catmull-Rom spline paths\n";
}

// ============================================================================
// 3. Custom Studio Light Rigs
// ============================================================================
void TestLightRigs(const std::filesystem::path& tempDir) {
    using namespace s6::lights;

    const LinearRgb warm = KelvinToLinearRGB(2700.0f);
    const LinearRgb daylight = KelvinToLinearRGB(5600.0f);
    const LinearRgb cool = KelvinToLinearRGB(9000.0f);
    Expect(warm.r > warm.b, "lights.kelvin_warm_red_dominant");
    Expect(cool.b > cool.r, "lights.kelvin_cool_blue_dominant");
    Expect(std::fabs(daylight.r - daylight.g) < 0.25f, "lights.kelvin_daylight_balanced");

    // Uncapped 12+ lights
    LightRig rig;
    rig.name = "Studio 12";
    rig.dimAmbient = true;
    rig.ambientDimAmount = 0.65f;
    for (int i = 0; i < 12; ++i) {
        StudioLight l;
        l.name = "Key " + std::to_string(i);
        l.type = (i % 2 == 0) ? LightType::Spot : LightType::Point;
        l.kelvin = 3000.0f + static_cast<float>(i) * 500.0f;
        l.range = 12.0f;
        rig.lights.push_back(l);
    }
    Expect(rig.lights.size() == 12, "lights.uncapped_count");

    // Spot cascade decomposition
    const float origin[3]{0.0f, 0.0f, 2.0f};
    const float dir[3]{0.0f, 1.0f, 0.0f};
    std::vector<SpotCascadeNode> nodes;
    ComputeSpotCascade(rig.lights[0], origin, dir, nodes, 6);
    Expect(nodes.size() >= 2 && nodes.size() <= 6, "lights.spot_cascade_nodes");

    std::vector<SpotCascadeNode> ptNodes;
    ComputeSpotCascade(rig.lights[1], origin, dir, ptNodes, 6);
    Expect(ptNodes.size() == 1, "lights.point_single_node");

    // JSON save/load round-trip
    const auto jsonPath = tempDir / "test_rigs.json";
    std::string err;
    Expect(SaveRigsJson(jsonPath, {rig}, &err), "lights.json_save", err);
    std::vector<LightRig> loaded;
    Expect(LoadRigsJson(jsonPath, loaded, &err), "lights.json_load", err);
    Expect(loaded.size() == 1 && loaded[0].lights.size() == 12 && loaded[0].dimAmbient,
           "lights.json_roundtrip");

    std::cout << "[PASS] Custom Studio Light Rigs\n";
}

// ============================================================================
// 4. Lock-Free 512B IPC Framing
// ============================================================================
void TestIpcFraming() {
    using namespace s6::ipc;

    Expect(sizeof(ShutterSixIpcBlock) == 512, "ipc.sizeof_512");
    Expect(alignof(ShutterSixIpcBlock) == 64, "ipc.alignof_64");

    ShutterSixIpcBlock shared{};
    ShutterSixIpcBlock writer{};
    writer.asiHeartbeat = 42u;
    writer.focalMm = 85.0f;
    writer.vFovDeg = 16.07f;
    writer.pipeFlags = PipeFlags::kReshadeActive | PipeFlags::kDepthAvailable;
    SetFixedString(writer.activeLutName, sizeof(writer.activeLutName), "Kodak_2383_Clean.cube");

    SeqlockWrite(&shared, writer);
    Expect((shared.seq & 1u) == 0u && shared.seq > 0u, "ipc.seqlock_even_after_write");

    ShutterSixIpcBlock reader{};
    Expect(SeqlockRead(&shared, reader), "ipc.seqlock_read_ok");
    Expect(reader.asiHeartbeat == 42u && Near(reader.focalMm, 85.0f), "ipc.seqlock_payload_match");
    Expect(std::strcmp(reader.activeLutName, "Kodak_2383_Clean.cube") == 0, "ipc.fixed_string_match");

    // Odd-sequence torn-read rejection
    shared.seq = 7u;
    ShutterSixIpcBlock torn{};
    Expect(!SeqlockRead(&shared, torn, 8u), "ipc.odd_seq_rejected");

    // Fixed-string truncation & null-termination safety
    char tiny[8]{};
    SetFixedString(tiny, sizeof(tiny), "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    Expect(tiny[7] == '\0' && std::strlen(tiny) == 7, "ipc.fixed_string_truncated");

    std::cout << "[PASS] Lock-free 512B IPC framing\n";
}

// ============================================================================
// 5. 3D .cube LUT Parser & Assets
// ============================================================================
void TestCubeLuts(const std::filesystem::path& repoRoot) {
    using namespace shuttersix::lut;

    // 17^3 / 33^3 / 65^3 synthetic identity serialization + parse round-trip
    for (int n : {17, 33, 65}) {
        CubeLut3D idLut;
        idLut.title = "Identity " + std::to_string(n);
        idLut.size = n;
        idLut.data.resize(idLut.EntryCount() * 3u);
        const float denom = static_cast<float>(n - 1);
        for (int b = 0; b < n; ++b) {
            for (int g = 0; g < n; ++g) {
                for (int r = 0; r < n; ++r) {
                    idLut.SetEntry(r, g, b, r / denom, g / denom, b / denom);
                }
            }
        }
        const std::string text = SerializeCube(idLut, 5);
        const auto parsed = ParseCubeString(text);
        Expect(parsed.ok && parsed.lut.size == n, "lut.parse_synthetic_size");
        const auto s = parsed.lut.SampleTrilinear(0.25f, 0.5f, 0.75f);
        Expect(Near(s[0], 0.25f, 1e-3f) && Near(s[1], 0.5f, 1e-3f) && Near(s[2], 0.75f, 1e-3f),
               "lut.trilinear_accuracy");
    }

    // Parse all 5 built-in starter LUTs
    const auto starterDir = repoRoot / "assets" / "luts" / "starter";
    const auto starters = ScanLutDirectory(starterDir, "Starter", false);
    Expect(starters.size() == 5, "lut.starter_count_5", "got=" + std::to_string(starters.size()));
    for (const auto& entry : starters) {
        const auto parsed = ParseCubeFile(entry.path);
        Expect(parsed.ok && parsed.lut.size == 33, "lut.starter_parse", entry.path.string());
        if (parsed.ok) {
            const auto strip8 = parsed.lut.PackTo2DStripRGBA8();
            const auto strip16 = parsed.lut.PackTo2DStripRGBA16F();
            const std::size_t expected =
                static_cast<std::size_t>(kShaderLutTexWidth) * static_cast<std::size_t>(kShaderLutTexHeight) * 4u;
            Expect(strip8.size() == expected && strip16.size() == expected, "lut.strip_size");
        }
    }

    // Parse at least 2 real ShutterSixPLUS LUTs
    const auto plusDir = repoRoot / "assets" / "luts" / "ShutterSixPLUS";
    const auto plusEntries = ScanLutDirectory(plusDir, "ShutterSixPLUS", false);
    Expect(plusEntries.size() >= 2, "lut.plus_dir_nonempty");
    for (std::size_t i = 0; i < std::min<std::size_t>(2, plusEntries.size()); ++i) {
        const auto parsed = ParseCubeFile(plusEntries[i].path);
        Expect(parsed.ok && parsed.lut.size == 33, "lut.plus_parse", plusEntries[i].path.string());
    }

    // Malformed .cube diagnostics
    Expect(!ParseCubeString("LUT_1D_SIZE 1024\n").ok, "lut.reject_1d");
    Expect(!ParseCubeString("LUT_3D_SIZE 2\n0 0 0\n").ok, "lut.reject_truncated");
    Expect(!ParseCubeString("LUT_3D_SIZE 256\n").ok, "lut.reject_out_of_range");
    Expect(!ParseCubeString("TITLE \"Missing\"\n0 0 0\n").ok, "lut.reject_missing_size");

    std::cout << "[PASS] 3D .cube LUT engine & assets\n";
}

// ============================================================================
// 6. Capture I/O (TIFF, Cutout Mask, PNG, FP16 EXR, Async Bundle)
// ============================================================================
void TestCaptureIO(const std::filesystem::path& tempDir) {
    using namespace shuttersix::capture;

    constexpr uint32_t kW = 16;
    constexpr uint32_t kH = 16;
    std::string err;

    // 16-bit Grayscale & RGB TIFF
    std::vector<uint16_t> gray16(kW * kH, 32768u);
    std::vector<uint8_t> tiffBytes;
    Expect(EncodeTiff16Gray(gray16.data(), kW, kH, tiffBytes, &err), "capture.tiff16_gray", err);
    Expect(tiffBytes.size() > kW * kH * 2u && tiffBytes[0] == 'I' && tiffBytes[1] == 'I' && tiffBytes[2] == 42,
           "capture.tiff16_gray_header");

    std::vector<uint16_t> rgb16(kW * kH * 3u, 50000u);
    std::vector<uint8_t> tiffRgbBytes;
    Expect(EncodeTiff16Rgb(rgb16.data(), kW, kH, tiffRgbBytes, &err), "capture.tiff16_rgb", err);
    Expect(tiffRgbBytes.size() > kW * kH * 6u, "capture.tiff16_rgb_payload");

    // Differential 2-frame cutout mask (speckle removal + feathering)
    std::vector<float> depthA(kW * kH, 0.8f);
    std::vector<float> depthB(kW * kH, 0.8f);
    // Solid foreground 6x6 block
    for (uint32_t y = 5; y < 11; ++y) {
        for (uint32_t x = 5; x < 11; ++x) {
            depthA[y * kW + x] = 0.2f;
        }
    }
    // Single isolated 1px jitter speckle (should be removed by 3x3 majority filter)
    depthA[1 * kW + 1] = 0.2f;

    CutoutMaskResult mask;
    Expect(ComputeDifferentialMask(depthA.data(), depthB.data(), kW, kH, 0.01f, 1, mask, &err),
           "capture.cutout_mask", err);
    Expect(mask.alphaU8[1 * kW + 1] == 0u, "capture.cutout_speckle_removed");
    Expect(mask.alphaU8[8 * kW + 8] == 255u, "capture.cutout_fg_solid");

    // PNG Gray8 & ACES HDR->SDR PNG
    const auto maskPng = tempDir / "mask.png";
    Expect(WritePngGray8(maskPng, mask.alphaU8.data(), kW, kH, &err), "capture.png_gray8", err);
    const auto maskBytes = ReadAllBytes(maskPng);
    Expect(maskBytes.size() > 8 && maskBytes[0] == 0x89 && maskBytes[1] == 'P', "capture.png_gray8_sig");

    std::vector<float> hdrRgba(kW * kH * 4u, 0.0f);
    for (std::size_t i = 0; i < kW * kH; ++i) {
        hdrRgba[i * 4u + 0] = 3.5f; // HDR > 1.0 headroom
        hdrRgba[i * 4u + 1] = 1.25f;
        hdrRgba[i * 4u + 2] = 0.4f;
        hdrRgba[i * 4u + 3] = 1.0f;
    }
    const auto sdrPng = tempDir / "sdr.png";
    Expect(WritePngSdrFromFloatRgba(sdrPng, hdrRgba.data(), kW, kH, TonemapMode::AcesFilmic, 1.0f, false, &err),
           "capture.png_sdr_aces", err);
    Expect(std::filesystem::exists(sdrPng), "capture.png_sdr_exists");

    // FP16 EXR with HDR > 1.0 + Z depth + A alpha override
    const auto exrPath = tempDir / "hdr_test.exr";
    ExrWriteOptions exrOpts;
    exrOpts.zipCompression = true;
    exrOpts.writeAlpha = true;
    exrOpts.depthChannel = depthA.data();
    exrOpts.alphaOverride = mask.alphaF32.data();
    Expect(WriteExrHalfRgba(exrPath, hdrRgba.data(), kW, kH, exrOpts, &err), "capture.exr_write", err);
    const auto exrBytes = ReadAllBytes(exrPath);
    // OpenEXR magic number: 0x76, 0x2F, 0x31, 0x01
    Expect(exrBytes.size() > 64 && exrBytes[0] == 0x76 && exrBytes[1] == 0x2F && exrBytes[2] == 0x31 &&
               exrBytes[3] == 0x01,
           "capture.exr_magic");

    // AsyncCaptureWriter bundle + JSON sidecar
    const auto sessionDir = tempDir / "session";
    {
        AsyncCaptureWriter writer(2, tempDir);
        writer.SetSessionDir(sessionDir);

        CaptureJob job;
        job.width = kW;
        job.height = kH;
        job.beautyRgba = hdrRgba;
        job.depth = depthA;
        job.depthMaskB = depthB;
        job.writeExr = true;
        job.writeDepthTiff = true;
        job.writeMaskPng = true;
        job.writeSdrPng = true;
        job.writeJsonSidecar = true;
        job.metadata.focalMm = 35.0f;
        job.metadata.vfovDeg = 37.85f;
        job.metadata.lut.name = "Kodak_2383_Clean.cube";

        Expect(writer.Enqueue(std::move(job)), "capture.async_enqueue");
        writer.Flush();
        Expect(writer.CompletedCount() == 1 && writer.FailedCount() == 0, "capture.async_completed");
        writer.Shutdown();
    }

    Expect(std::filesystem::exists(sessionDir / "shot_0001.exr"), "capture.bundle_exr");
    Expect(std::filesystem::exists(sessionDir / "shot_0001_depth.tif"), "capture.bundle_depth");
    Expect(std::filesystem::exists(sessionDir / "shot_0001_mask.png"), "capture.bundle_mask");
    Expect(std::filesystem::exists(sessionDir / "shot_0001.json"), "capture.bundle_json");

    const auto sidecar = ReadAllBytes(sessionDir / "shot_0001.json");
    const std::string sidecarText(sidecar.begin(), sidecar.end());
    Expect(sidecarText.find("Kodak_2383_Clean.cube") != std::string::npos, "capture.bundle_json_content");

    std::cout << "[PASS] Capture I/O (TIFF, Cutout Mask, PNG, FP16 EXR, Async Bundle)\n";
}

} // namespace

namespace shuttersix::tests {

int RunShutterSixUnitTests() {
    g_passed = 0;
    g_failed = 0;

    const auto repoRoot = FindRepoRoot();
    const auto tempDir = std::filesystem::temp_directory_path() / "shuttersix_unit_tests";
    std::error_code ec;
    std::filesystem::remove_all(tempDir, ec);
    std::filesystem::create_directories(tempDir, ec);

    TestOpticsMath();
    TestSplinePaths(tempDir);
    TestLightRigs(tempDir);
    TestIpcFraming();
    TestCubeLuts(repoRoot);
    TestCaptureIO(tempDir);

    std::filesystem::remove_all(tempDir, ec);

    std::cout << "ShutterSix unit tests: " << g_passed << " passed, " << g_failed << " failed.\n";
    return g_failed;
}

} // namespace shuttersix::tests
