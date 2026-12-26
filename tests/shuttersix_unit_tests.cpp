// SPDX-License-Identifier: GPL-3.0-or-later
#include "shuttersix_unit_tests.h"

#include "capture/capture_bundle.h"
#include "capture/cutout_mask.h"
#include "capture/exr_writer.h"
#include "capture/png_writer.h"
#include "capture/tiff_writer.h"
#include "config.h"
#include "ipc/shuttersix_ipc.h"
#include "lights/light_rig.h"
#include "lut/cube_lut.h"
#include "lut/starter_luts.h"
#include "mcp/mcp_framing.h"
#include "optics/dlss_nr_presets.h"
#include "optics/focal_math.h"
#include "paths/shot_presets.h"
#include "paths/spline_path.h"
#include "world/ped_catalog.h"
#include "world/pose_catalog.h"
#include "world/scene_preset.h"
#include "world/situations.h"
#include "world/time_weather.h"
#include "pipe/pipe_runtime_filter.h"
#include "update_check.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#pragma warning(push, 0)
#include <miniz.h>
#include <tinyexr.h>
#pragma warning(pop)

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

uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                                 (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t ReadBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

uint8_t PaethPredictor(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) {
        return static_cast<uint8_t>(a);
    }
    if (pb <= pc) {
        return static_cast<uint8_t>(b);
    }
    return static_cast<uint8_t>(c);
}

struct DecodedPng8 {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t channels = 0;
    std::vector<uint8_t> pixels;
};

bool DecodePng8(const std::vector<uint8_t>& bytes, DecodedPng8& out, std::string* error) {
    static const uint8_t kSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (bytes.size() < 8 || std::memcmp(bytes.data(), kSig, sizeof(kSig)) != 0) {
        if (error != nullptr) *error = "bad PNG signature";
        return false;
    }

    uint32_t width = 0;
    uint32_t height = 0;
    uint8_t bitDepth = 0;
    uint8_t colorType = 0;
    uint8_t interlace = 0;
    bool haveHeader = false;
    std::vector<uint8_t> idat;

    std::size_t pos = 8;
    while (pos + 12 <= bytes.size()) {
        const uint32_t len = ReadBe32(bytes.data() + pos);
        if (static_cast<std::size_t>(len) > bytes.size() - pos - 12) {
            if (error != nullptr) *error = "PNG chunk overflows file";
            return false;
        }
        const char* type = reinterpret_cast<const char*>(bytes.data() + pos + 4);
        const uint8_t* data = bytes.data() + pos + 8;
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len < 13) {
                if (error != nullptr) *error = "short PNG IHDR";
                return false;
            }
            width = ReadBe32(data);
            height = ReadBe32(data + 4);
            bitDepth = data[8];
            colorType = data[9];
            interlace = data[12];
            haveHeader = true;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), data, data + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos += 12 + static_cast<std::size_t>(len);
    }

    if (!haveHeader || width == 0 || height == 0 || bitDepth != 8 || interlace != 0 || idat.empty()) {
        if (error != nullptr) *error = "unsupported or incomplete PNG";
        return false;
    }

    uint32_t channels = 0;
    if (colorType == 0) {
        channels = 1;
    } else if (colorType == 2) {
        channels = 3;
    } else if (colorType == 6) {
        channels = 4;
    } else {
        if (error != nullptr) *error = "unsupported PNG color type";
        return false;
    }

    const std::size_t stride = static_cast<std::size_t>(width) * channels;
    const std::size_t expectedRaw = static_cast<std::size_t>(height) * (stride + 1u);
    std::vector<uint8_t> raw(expectedRaw);
    mz_ulong dstLen = static_cast<mz_ulong>(raw.size());
    const int zr = mz_uncompress(raw.data(), &dstLen, idat.data(), static_cast<mz_ulong>(idat.size()));
    if (zr != MZ_OK || dstLen != static_cast<mz_ulong>(raw.size())) {
        if (error != nullptr) *error = "PNG inflate failed";
        return false;
    }

    out.width = width;
    out.height = height;
    out.channels = channels;
    out.pixels.assign(static_cast<std::size_t>(height) * stride, 0);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* src = raw.data() + static_cast<std::size_t>(y) * (stride + 1u);
        const uint8_t filter = src[0];
        const uint8_t* scan = src + 1;
        uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * stride;
        const uint8_t* prev = (y > 0) ? (out.pixels.data() + static_cast<std::size_t>(y - 1u) * stride) : nullptr;
        for (std::size_t x = 0; x < stride; ++x) {
            const int a = (x >= channels) ? static_cast<int>(dst[x - channels]) : 0;
            const int b = (prev != nullptr) ? static_cast<int>(prev[x]) : 0;
            const int c = (prev != nullptr && x >= channels) ? static_cast<int>(prev[x - channels]) : 0;
            int predictor = 0;
            switch (filter) {
                case 0: predictor = 0; break;
                case 1: predictor = a; break;
                case 2: predictor = b; break;
                case 3: predictor = (a + b) / 2; break;
                case 4: predictor = PaethPredictor(a, b, c); break;
                default:
                    if (error != nullptr) *error = "unsupported PNG filter";
                    return false;
            }
            dst[x] = static_cast<uint8_t>((static_cast<int>(scan[x]) + predictor) & 0xFF);
        }
    }
    return true;
}

struct ParsedTiff16 {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t bitsPerSample = 0;
    uint32_t samplesPerPixel = 0;
    uint32_t photometric = 0;
    uint32_t compression = 0;
    uint32_t planarConfiguration = 0;
    uint32_t stripOffset = 0;
    uint32_t stripByteCount = 0;
    std::vector<uint16_t> pixels;
};

bool ParseTiff16(const std::vector<uint8_t>& bytes, ParsedTiff16& out, std::string* error) {
    if (bytes.size() < 8 || bytes[0] != 'I' || bytes[1] != 'I' || ReadU16LE(bytes.data() + 2) != 42) {
        if (error != nullptr) *error = "bad TIFF header";
        return false;
    }
    const uint32_t ifdOffset = ReadU32LE(bytes.data() + 4);
    if (ifdOffset + 2u > bytes.size()) {
        if (error != nullptr) *error = "bad TIFF IFD offset";
        return false;
    }
    const uint16_t entryCount = ReadU16LE(bytes.data() + ifdOffset);
    if (static_cast<std::size_t>(ifdOffset) + 2u + static_cast<std::size_t>(entryCount) * 12u > bytes.size()) {
        if (error != nullptr) *error = "TIFF IFD overflows file";
        return false;
    }

    bool bitsOk = false;
    for (uint16_t i = 0; i < entryCount; ++i) {
        const uint8_t* entry = bytes.data() + ifdOffset + 2u + static_cast<std::size_t>(i) * 12u;
        const uint16_t tag = ReadU16LE(entry);
        const uint16_t type = ReadU16LE(entry + 2);
        const uint32_t count = ReadU32LE(entry + 4);
        const uint32_t value = ReadU32LE(entry + 8);
        const auto scalar = [&]() -> uint32_t {
            return (type == 3) ? static_cast<uint32_t>(ReadU16LE(entry + 8)) : value;
        };
        switch (tag) {
            case 256: out.width = value; break;
            case 257: out.height = value; break;
            case 258:
                if (count == 1) {
                    out.bitsPerSample = ReadU16LE(entry + 8);
                    bitsOk = (out.bitsPerSample == 16);
                } else if (count == 3 && static_cast<std::size_t>(value) + 6u <= bytes.size()) {
                    bitsOk = true;
                    for (uint32_t c = 0; c < 3; ++c) {
                        const uint16_t b = ReadU16LE(bytes.data() + value + c * 2u);
                        if (b != 16) bitsOk = false;
                    }
                    out.bitsPerSample = 16;
                }
                break;
            case 259: out.compression = scalar(); break;
            case 262: out.photometric = scalar(); break;
            case 273: out.stripOffset = value; break;
            case 277: out.samplesPerPixel = scalar(); break;
            case 279: out.stripByteCount = value; break;
            case 284: out.planarConfiguration = scalar(); break;
            default: break;
        }
    }

    if (out.width == 0 || out.height == 0 || !bitsOk ||
        (out.samplesPerPixel != 1 && out.samplesPerPixel != 3) ||
        static_cast<std::size_t>(out.stripOffset) + out.stripByteCount > bytes.size()) {
        if (error != nullptr) *error = "invalid TIFF tags or strip bounds";
        return false;
    }
    const std::size_t sampleCount =
        static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * out.samplesPerPixel;
    if (out.stripByteCount != sampleCount * sizeof(uint16_t)) {
        if (error != nullptr) *error = "unexpected TIFF strip byte count";
        return false;
    }
    out.pixels.resize(sampleCount);
    std::memcpy(out.pixels.data(), bytes.data() + out.stripOffset, out.stripByteCount);
    return true;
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

    // Thin-lens Optical DoF Circle of Confusion calibrated on real GTA VI depth (focus=0.0065, sky=1.0).
    constexpr float kFocus = 0.0065f;
    constexpr float kSky = 1.0f;
    constexpr float kMaxBlur = 18.0f;
    Expect(Near(ComputeOpticalDofCoC(kFocus, kFocus, 1.4f, kMaxBlur), 0.0f, 1e-5f), "optics.dof_focus_plane_zero");
    const float coc14 = ComputeOpticalDofCoC(kSky, kFocus, 1.4f, kMaxBlur);
    const float coc28 = ComputeOpticalDofCoC(kSky, kFocus, 2.8f, kMaxBlur);
    const float coc56 = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur);
    const float coc80 = ComputeOpticalDofCoC(kSky, kFocus, 8.0f, kMaxBlur);
    const float coc16 = ComputeOpticalDofCoC(kSky, kFocus, 16.0f, kMaxBlur);
    const float coc22 = ComputeOpticalDofCoC(kSky, kFocus, 22.0f, kMaxBlur);
    Expect(coc14 > 12.0f && coc14 < kMaxBlur, "optics.dof_f14_strong_bokeh");
    Expect(coc14 > coc28 && coc28 > coc56 && coc56 > coc80 && coc80 > coc16 && coc16 > coc22,
           "optics.dof_monotonic_aperture");
    Expect(coc22 < 1.2f, "optics.dof_f22_deep_focus_no_saturation");
    const float cocFarFocus = ComputeOpticalDofCoC(kSky, 0.8f, 1.4f, kMaxBlur);
    Expect(cocFarFocus < coc14 * 0.5f, "optics.dof_infinity_focus_reduces_blur");

    std::cout << "[PASS] Optics math\n";
}

void TestFocalCoupledOpticalDof() {
    using namespace s6::optics;

    // 50 mm reference preserves baseline calibration identically.
    Expect(Near(FocalDofScale(50.0f), 1.0f, 1e-6f), "optics.dof_focal_scale_50mm_ref");

    // Invalid / non-finite focal lengths fall back safely to 50 mm (scale = 1.0).
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    const float infVal = std::numeric_limits<float>::infinity();
    Expect(Near(FocalDofScale(0.0f), 1.0f, 1e-6f) &&
               Near(FocalDofScale(-24.0f), 1.0f, 1e-6f) &&
               Near(FocalDofScale(nanVal), 1.0f, 1e-6f) &&
               Near(FocalDofScale(infVal), 1.0f, 1e-6f),
           "optics.dof_focal_scale_invalid_fallback");

    // Strictly monotonic scale across all 9 ShutterSix stops and clamped outside [12, 600].
    const float s12  = FocalDofScale(12.0f);
    const float s35  = FocalDofScale(35.0f);
    const float s50  = FocalDofScale(50.0f);
    const float s85  = FocalDofScale(85.0f);
    const float s135 = FocalDofScale(135.0f);
    const float s300 = FocalDofScale(300.0f);
    const float s600 = FocalDofScale(600.0f);
    Expect(s12 < s35 && s35 < s50 && s50 < s85 && s85 < s135 && s135 < s300 && s300 < s600,
           "optics.dof_focal_scale_monotonic");
    Expect(Near(FocalDofScale(4.0f), s12, 1e-6f) && Near(FocalDofScale(1200.0f), s600, 1e-6f),
           "optics.dof_focal_scale_clamped_bounds");

    // Circle of Confusion scales monotonically with focal length (evaluated at f/5.6 so 12..300 mm stay unsaturated).
    constexpr float kFocus = 0.0065f; // 6.5 m
    constexpr float kSky = 1.0f;
    constexpr float kMaxBlur = 18.0f;
    const float c12  = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 12.0f);
    const float c35  = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 35.0f);
    const float c50  = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 50.0f);
    const float c85  = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 85.0f);
    const float c135 = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 135.0f);
    const float c300 = ComputeOpticalDofCoC(kSky, kFocus, 5.6f, kMaxBlur, 300.0f);
    Expect(c12 < c35 && c35 < c50 && c50 < c85 && c85 < c135 && c135 < c300,
           "optics.dof_coc_focal_monotonic");
    Expect(Near(ComputeOpticalDofCoC(kSky, kFocus, 2.8f, kMaxBlur, 50.0f),
                ComputeOpticalDofCoC(kSky, kFocus, 2.8f, kMaxBlur), 1e-6f),
           "optics.dof_coc_50mm_matches_default");

    // Focus plane stays razor sharp (0 px CoC) across all focal lengths, and maxBlur clamps telephoto extremes.
    bool allZeroAtFocus = true;
    for (float mm : {12.0f, 35.0f, 50.0f, 85.0f, 135.0f, 300.0f, 600.0f}) {
        if (!Near(ComputeOpticalDofCoC(kFocus, kFocus, 1.4f, kMaxBlur, mm), 0.0f, 1e-5f)) {
            allZeroAtFocus = false;
        }
    }
    Expect(allZeroAtFocus, "optics.dof_coc_focus_plane_zero_all_focals");

    const float cExtreme = ComputeOpticalDofCoC(kSky, kFocus, 1.2f, kMaxBlur, 600.0f);
    Expect(cExtreme >= 0.0f && cExtreme <= kMaxBlur && Near(cExtreme, kMaxBlur, 1e-5f),
           "optics.dof_coc_clamped_to_max_blur");

    // Close focus at 0.5 m (depth 0.0005) is preserved without clamping up to 1.0 m (0.001).
    Expect(Near(ComputeOpticalDofCoC(0.0005f, 0.0005f, 1.4f, kMaxBlur, 50.0f), 0.0f, 1e-5f) &&
               ComputeOpticalDofCoC(0.001f, 0.0005f, 1.4f, kMaxBlur, 50.0f) > 0.0f,
           "optics.dof_coc_close_focus_05m");

    std::cout << "[PASS] Focal-coupled Optical DoF\n";
}

void TestDofFocusDistanceMeters() {
    using namespace s6::optics;

    Expect(Near(kDofDepthFarPlane, 1000.0f, 1e-5f) &&
               Near(kDefaultDofNearClipMeters, 0.05f, 1e-5f),
           "optics.dof_far_plane_and_default_near_clip");

    // Live-calibrated GTA VI 1.0.2.1 Reverse-Z measurements at ~1.88 m across three near_clip values.
    const float m005 = NormalizedDepthToMeters(0.035289f, 0.05f);
    const float m015 = NormalizedDepthToMeters(0.011394f, 0.15f);
    const float m050 = NormalizedDepthToMeters(0.002750f, 0.50f);
    Expect(Near(m005, 1.879f, 0.002f) &&
               Near(m015, 1.879f, 0.002f) &&
               Near(m050, 1.879f, 0.002f) &&
               Near(m005, m015, 0.002f) &&
               Near(m015, m050, 0.002f),
           "optics.dof_reverse_z_calibrated_gtavi");

    // Default nearClip (0.05 m) matches explicit 0.05 m call.
    Expect(Near(NormalizedDepthToMeters(0.035289f), m005, 1e-6f),
           "optics.dof_default_near_clip_matches");

    // Round-trip meters -> depth -> meters across near_clip = 0.05, 0.15, 0.50 m.
    for (float nc : {0.05f, 0.15f, 0.50f}) {
        const float minM = MinDofFocusMetersForNearClip(nc);
        for (float m : {minM, 1.0f, 1.88f, 3.88f, 10.0f, 50.0f, 200.0f, 500.0f}) {
            const float d = MetersToNormalizedDepth(m, nc);
            const float rtM = NormalizedDepthToMeters(d, nc);
            Expect(Near(rtM, m, 1e-2f), "optics.dof_meters_roundtrip");
            const float rtD = MetersToNormalizedDepth(rtM, nc);
            Expect(Near(rtD, d, 1e-5f), "optics.dof_depth_roundtrip");
        }
    }

    // Clamping, singularity (d == 1.0), nearClip clamp, and NaN safety.
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    Expect(Near(NormalizedDepthToMeters(-1.0f, 0.05f), 0.2f, 1e-4f) &&
               Near(NormalizedDepthToMeters(0.0f, 0.05f), 0.2f, 1e-4f) &&
               Near(NormalizedDepthToMeters(1.0f, 0.05f), 500.0f, 1e-3f) &&
               Near(NormalizedDepthToMeters(2.5f, 0.05f), 500.0f, 1e-3f) &&
               Near(NormalizedDepthToMeters(nanVal, 0.05f), 0.2f, 1e-4f) &&
               Near(NormalizedDepthToMeters(0.035289f, nanVal), m005, 1e-5f),
           "optics.dof_depth_to_meters_clamping");
    Expect(MetersToNormalizedDepth(-5.0f, 0.05f) >= kMinDofFocusDepth &&
               Near(NormalizedDepthToMeters(MetersToNormalizedDepth(-5.0f, 0.05f), 0.05f), 0.2f, 1e-3f) &&
               Near(NormalizedDepthToMeters(MetersToNormalizedDepth(0.1f, 0.50f), 0.50f), 0.55f, 1e-3f) &&
               Near(NormalizedDepthToMeters(MetersToNormalizedDepth(5000.0f, 0.05f), 0.05f), 500.0f, 1e-2f) &&
               Near(NormalizedDepthToMeters(MetersToNormalizedDepth(nanVal, 0.05f), 0.05f), 0.2f, 1e-3f),
           "optics.dof_meters_to_depth_clamping");
    Expect(Near(ClampDofNearClip(0.001f), 0.01f, 1e-6f) &&
               Near(ClampDofNearClip(20.0f), 5.0f, 1e-6f) &&
               Near(ClampDofNearClip(nanVal), 0.05f, 1e-6f),
           "optics.dof_near_clip_clamping");

    std::cout << "[PASS] DoF focus distance in meters\n";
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
// 2b. Video shots
// ============================================================================
void TestShotPresets(const std::filesystem::path& tempDir) {
    using namespace s6::paths;

    // The subject stands 4 m in front of the camera, off-centre: the framing of the user must hold.
    PathNode cam{};
    cam.x = 100.0f; cam.y = 50.0f; cam.z = 10.0f;
    cam.yaw = 8.0f; cam.pitch = -3.0f; cam.roll = 4.0f; cam.vFovDeg = 40.0f;
    const float subject[3]{ 100.0f, 54.0f, 10.5f };

    const auto same = [](const EvaluatedCameraSample& s, const PathNode& n) {
        return Near(s.x, n.x, 1e-3f) && Near(s.y, n.y, 1e-3f) && Near(s.z, n.z, 1e-3f) &&
               std::fabs(ShortestAngleDeltaDeg(s.yaw, n.yaw)) < 0.01f && Near(s.pitch, n.pitch, 0.01f) &&
               Near(s.roll, n.roll, 0.01f) && Near(s.vFovDeg, n.vFovDeg, 0.01f);
    };
    const auto distance = [&](const EvaluatedCameraSample& s) {
        return std::hypot(s.x - subject[0], s.y - subject[1], s.z - subject[2]);
    };
    // Angle between the view and the subject, around the vertical axis.
    const auto aimOffset = [&](const EvaluatedCameraSample& s) {
        const float aim = std::atan2(-(subject[0] - s.x), subject[1] - s.y) * 180.0f / 3.14159265f;
        return ShortestAngleDeltaDeg(aim, s.yaw);
    };

    Shot shot{};
    Expect(!ShotReady(shot), "shots.not_ready_without_start");
    SetShotStart(shot, cam, subject);
    Expect(ShotReady(shot) && Near(shot.target[1], 54.0f), "shots.subject_is_target");
    shot.durationSec = 8.0f;
    shot.angleDeg = 360.0f;
    shot.distanceM = 2.0f;

    for (int i = 1; i < kShotTypeCount; ++i) {
        shot.type = static_cast<ShotType>(i);
        const CameraPath path = BuildShot(shot);
        const std::string id = kShotTypes[static_cast<std::size_t>(i)].id;
        Expect(same(PathManager::Evaluate(path, 0.0, false), cam), ("shots.first_camera." + id).c_str());
        Expect(Near(PathManager::TotalDuration(path), 8.0f, 0.01f), ("shots.duration." + id).c_str());
        float worst = 0.0f;
        for (double t = 0.0; t <= 8.0; t += 0.05) {
            const auto s = PathManager::Evaluate(path, t, false);
            worst = std::max(worst, std::fabs(ShortestAngleDeltaDeg(aimOffset(s), 8.0f)));
        }
        Expect(worst < 0.5f, ("shots.framing_holds." + id).c_str(), "deg=" + std::to_string(worst));
    }

    // Directions
    const auto last = [&](ShotType type) {
        shot.type = type;
        return PathManager::Evaluate(BuildShot(shot), 99.0, false);
    };
    const float d0 = std::hypot(4.0f, 0.5f);
    Expect(Near(distance(last(ShotType::PushIn)), d0 - 2.0f, 1e-3f), "shots.push_in_distance");
    Expect(Near(distance(last(ShotType::PullOut)), d0 + 2.0f, 1e-3f), "shots.pull_out_distance");
    Expect(last(ShotType::TruckLeft).x < 98.1f && last(ShotType::TruckRight).x > 101.9f, "shots.truck_sides");
    Expect(Near(last(ShotType::CraneUp).z, 12.0f, 1e-3f) && Near(last(ShotType::CraneDown).z, 8.0f, 1e-3f), "shots.crane");
    shot.angleDeg = 90.0f;
    Expect(last(ShotType::OrbitRight).x > 103.9f && last(ShotType::OrbitLeft).x < 96.1f, "shots.orbit_sides");
    shot.distanceM = 20.0f;
    Expect(Near(distance(last(ShotType::PushIn)), 0.5f, 1e-3f), "shots.push_in_stops_before_subject");

    // The orbit keeps its distance, the dolly zoom keeps the size of the subject.
    shot.angleDeg = 360.0f;
    for (const ShotType type : { ShotType::OrbitLeft, ShotType::DollyZoomIn, ShotType::DollyZoomOut }) {
        shot.type = type;
        const CameraPath path = BuildShot(shot);
        const auto measure = [&](const EvaluatedCameraSample& s) {
            return type == ShotType::OrbitLeft ? distance(s) : distance(s) * std::tan(s.vFovDeg * 3.14159265f / 360.0f);
        };
        const float want = measure(PathManager::Evaluate(path, 0.0, false));
        float worst = 0.0f;
        for (double t = 0.0; t <= 8.0; t += 0.05) {
            worst = std::max(worst, std::fabs(measure(PathManager::Evaluate(path, t, false)) / want - 1.0f));
        }
        Expect(worst < 0.02f, "shots.constant_measure", "error=" + std::to_string(worst));
    }

    // An eased shot is slow at both ends only: with an ease on each node it would stop 16 times.
    shot.type = ShotType::TruckRight;
    shot.distanceM = 8.0f;
    const CameraPath truck = BuildShot(shot);
    const auto speed = [&](double t) {
        return (PathManager::Evaluate(truck, t + 0.01, false).x - PathManager::Evaluate(truck, t - 0.01, false).x) / 0.02f;
    };
    Expect(speed(0.1) < 0.2f && speed(7.9) < 0.2f, "shots.soft_ends");
    float slowest = 99.0f;
    for (double t = 3.0; t <= 5.0; t += 0.02) {
        slowest = std::min(slowest, speed(t));
    }
    Expect(slowest > 1.2f, "shots.no_stop_in_the_middle", "m/s=" + std::to_string(slowest));

    // Free move: both cameras of the user, untouched, with a straight line between them.
    PathNode end = cam;
    end.x += 6.0f; end.yaw = -170.0f; end.vFovDeg = 20.0f;
    shot.type = ShotType::Free;
    Expect(!ShotReady(shot), "shots.free_needs_an_end");
    shot.end = end;
    shot.hasEnd = true;
    const CameraPath freeMove = BuildShot(shot);
    Expect(same(PathManager::Evaluate(freeMove, 0.0, false), cam) &&
               same(PathManager::Evaluate(freeMove, 99.0, false), end), "shots.free_ends_exact");

    // Nobody in front of the camera: turn around a point 5 m ahead.
    const float behind[3]{ 100.0f, 40.0f, 10.0f };
    SetShotStart(shot, cam, behind);
    Expect(shot.target[1] > 54.5f && shot.target[1] < 55.0f, "shots.target_ahead_without_subject");

    // The kept path survives the file, and a file of an older version keeps an ease on each node.
    const auto jsonPath = tempDir / "test_shot.json";
    std::vector<CameraPath> loaded;
    Expect(SavePathsJson(jsonPath, { truck }) && LoadPathsJson(jsonPath, loaded) && loaded.size() == 1 &&
               loaded[0].singleMove && loaded[0].nodes.size() == truck.nodes.size(), "shots.json_roundtrip");
    std::ofstream(jsonPath, std::ios::trunc) << R"({"schemaVersion":1,"paths":[{"name":"Old","nodes":[{"x":1.0}]}]})";
    Expect(LoadPathsJson(jsonPath, loaded) && loaded.size() == 1 && !loaded[0].singleMove, "shots.old_json");

    std::cout << "[PASS] Video shots\n";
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
void TestScenes(const std::filesystem::path& tempDir) {
    using namespace s6::world;

    // The character looks north (+Y). The camera stands 3 m in front, looks back at them, a lamp stands on their right.
    Scene s{};
    s.name = "Beach \"sunset\"";
    s.hasPlayer = true;
    s.playerPos[0] = 10.0f; s.playerPos[1] = 20.0f; s.playerPos[2] = 5.0f;
    s.camera.x = 10.0f; s.camera.y = 23.0f; s.camera.z = 6.0f;
    s.camera.yaw = 180.0f; s.camera.pitch = -4.0f; s.camera.roll = 2.0f; s.camera.vFovDeg = 33.0f;
    s.timeOfDayHours = 18.25f; s.timeCycleSpeed = 0.5f;
    s.weather = "fog"; s.wetness = 0.4f; s.puddles = 0.2f;
    s.photoFilter = "photo_07"; s.photoFilterStrength = 0.6f;
    s.fisheyeMode = 2; s.fisheyeStrength = 0.3f; s.fisheyeCircular = true; s.fisheyeChromatic = 0.1f;
    s.dofEnabled = true; s.dofFocusDist = 3.0f; s.dofAperture = 1.8f; s.dofFocusUv[0] = 0.25f; s.dofFocusUv[1] = 0.75f;
    s.lut = "Neon Night"; s.lutIntensity = 0.7f; s.grain = 0.05f; s.vignette = 0.3f;
    s6::lights::StudioLight lamp{};
    lamp.pos[0] = 12.0f; lamp.pos[1] = 20.0f; lamp.pos[2] = 7.0f; lamp.dirYawDeg = 90.0f;
    s6::lights::StudioLight follow = lamp;
    follow.attachMode = s6::lights::LightAttachMode::SubjectRelative;
    s.rig.lights = { lamp, follow };
    s.playerPose = "arms_crossed";
    s.playerFace = "smile";
    s.playerMarks = { "black_eye", "mud" };
    s.playerRightHand = s.playerLeftHand = "pistol";
    s.cast = { { "dj", { 11.0f, 20.0f, 5.0f }, 0.5f, "dance_techno", "excited", { "burnt" }, "none", "bat" } };
    s.stage.count = 1;
    s.stage.elements[0].pos[0] = 10.0f; s.stage.elements[0].pos[1] = 18.0f; s.stage.elements[0].pos[2] = 4.0f;
    s.stage.elements[0].headingDeg = 180.0f; s.stage.elements[0].hue = 210.0f; s.stage.darkWorld = true;

    const auto file = tempDir / "scenes" / "scenes.json";
    std::string err;
    std::vector<Scene> loaded{ s };
    Expect(LoadScenesJson(file, loaded, &err) && loaded.empty(), "scenes.missing_file_is_empty", err);
    Expect(SaveScenesJson(file, { s, Scene{} }, &err), "scenes.save", err);
    Expect(LoadScenesJson(file, loaded, &err) && loaded.size() == 2, "scenes.load", err);
    const Scene r = loaded.empty() ? Scene{} : loaded[0];
    Expect(r.name == s.name && r.hasPlayer && Near(r.playerPos[1], 20.0f) && Near(r.camera.y, 23.0f) &&
               Near(r.camera.yaw, 180.0f) && Near(r.camera.pitch, -4.0f) && Near(r.camera.roll, 2.0f) &&
               Near(r.camera.vFovDeg, 33.0f), "scenes.roundtrip_camera");
    Expect(Near(r.timeOfDayHours, 18.25f) && Near(r.timeCycleSpeed, 0.5f) && r.weather == "fog" &&
               Near(r.wetness, 0.4f) && Near(r.puddles, 0.2f), "scenes.roundtrip_sky");
    Expect(r.photoFilter == "photo_07" && Near(r.photoFilterStrength, 0.6f) && r.fisheyeMode == 2 &&
               Near(r.fisheyeStrength, 0.3f) && r.fisheyeCircular && Near(r.fisheyeChromatic, 0.1f) && r.dofEnabled &&
               Near(r.dofFocusDist, 3.0f) && Near(r.dofAperture, 1.8f) && Near(r.dofFocusUv[0], 0.25f) &&
               Near(r.dofFocusUv[1], 0.75f) && r.lut == "Neon Night" && Near(r.lutIntensity, 0.7f) &&
               Near(r.grain, 0.05f) && Near(r.vignette, 0.3f), "scenes.roundtrip_look");
    Expect(r.rig.lights.size() == 2 && Near(r.rig.lights[0].pos[0], 12.0f), "scenes.roundtrip_lights");
    Expect(r.playerPose == "arms_crossed" && r.playerFace == "smile" && r.cast.size() == 1 && r.cast[0].model == "dj" &&
               Near(r.cast[0].pos[0], 11.0f) && Near(r.cast[0].headingRad, 0.5f) && r.cast[0].pose == "dance_techno" &&
               r.cast[0].face == "excited", "scenes.roundtrip_cast");
    Expect(r.playerMarks == s.playerMarks && r.cast.size() == 1 && r.cast[0].marks == s.cast[0].marks && loaded[1].playerMarks.empty(),
           "scenes.roundtrip_marks");
    Expect(r.playerRightHand == "pistol" && r.playerLeftHand == "pistol" && r.cast.size() == 1 && r.cast[0].rightHand == "none" &&
               r.cast[0].leftHand == "bat" && loaded[1].playerRightHand == "none", "scenes.roundtrip_hands");
    Expect(r.stage.count == 1 && r.stage.darkWorld && Near(r.stage.elements[0].pos[1], 18.0f) &&
               Near(r.stage.elements[0].hue, 210.0f) && loaded.size() == 2 && loaded[1].stage.count == 0, "scenes.roundtrip_stage");
    Expect(loaded.size() == 2 && !loaded[1].hasPlayer && loaded[1].weather == "game" && loaded[1].wetness < 0.0f,
           "scenes.game_values_stay_game_values");

    // The character moved and now looks west (heading +90 deg): in front is -X, on the right is +Y.
    const float pos[3]{ 100.0f, 200.0f, 50.0f };
    const Scene moved = MoveSceneTo(s, pos, 1.57079633f);
    Expect(Near(moved.camera.x, 97.0f, 1e-3f) && Near(moved.camera.y, 200.0f, 1e-3f) && Near(moved.camera.z, 51.0f, 1e-3f) &&
               Near(moved.camera.yaw, -90.0f, 1e-2f) && Near(moved.camera.pitch, -4.0f), "scenes.here_moves_camera");
    Expect(Near(moved.rig.lights[0].pos[0], 100.0f, 1e-3f) && Near(moved.rig.lights[0].pos[1], 202.0f, 1e-3f) &&
               Near(moved.rig.lights[0].pos[2], 52.0f, 1e-3f) &&
               Near(std::fabs(moved.rig.lights[0].dirYawDeg), 180.0f, 1e-2f), "scenes.here_moves_world_lights");
    Expect(Near(moved.rig.lights[1].pos[0], 12.0f) && Near(moved.rig.lights[1].dirYawDeg, 90.0f),
           "scenes.here_keeps_attached_lights");
    Expect(Near(moved.cast[0].pos[0], 100.0f, 1e-3f) && Near(moved.cast[0].pos[1], 201.0f, 1e-3f) &&
               Near(moved.cast[0].headingRad, 0.5f + 1.57079633f, 1e-3f), "scenes.here_moves_cast");
    Expect(Near(moved.stage.elements[0].pos[0], 102.0f, 1e-3f) && Near(moved.stage.elements[0].pos[1], 200.0f, 1e-3f) &&
               Near(moved.stage.elements[0].pos[2], 49.0f, 1e-3f) &&
               Near(std::remainder(moved.stage.elements[0].headingDeg - 270.0f, 360.0f), 0.0f, 1e-2f), "scenes.here_moves_stage");

    // Staged situations: each name exists, the camera sees every actor, and the look of the user stays.
    for (int i = 0; i < kSituationCount; ++i) {
        const Situation& situation = kSituations[static_cast<std::size_t>(i)];
        Scene staged = s;
        ApplySituation(situation, staged);
        bool ok = FindById(kSituations, situation.id) == i && FindPose(staged.playerPose) >= 0 &&
                  FindFace(staged.playerFace) >= 0 && FindWeather(staged.weather).has_value() && !staged.cast.empty() &&
                  staged.lut == "Neon Night" && staged.photoFilter == "photo_07";
        staged.cast.push_back({}); // the character, at (0, 0)
        for (const SceneActor& a : staged.cast) {
            ok = ok && (a.model.empty() || FindPedModel(a.model) >= 0) && FindPose(a.pose) >= 0 && FindFace(a.face) >= 0;
            const float dx = a.pos[0] - staged.camera.x;
            const float dy = a.pos[1] - staged.camera.y;
            const float yaw = s6::optics::DegToRad(staged.camera.yaw);
            const float ahead = -std::sin(yaw) * dx + std::cos(yaw) * dy;
            const float side = std::cos(yaw) * dx + std::sin(yaw) * dy;
            const float halfWidth = std::tan(s6::optics::DegToRad(staged.camera.vFovDeg) * 0.5f) * 16.0f / 9.0f * ahead;
            ok = ok && ahead > 1.0f && std::fabs(side) + 0.25f < halfWidth;
        }
        Expect(ok, "situations.names_and_framing", situation.id);
    }

    Expect(UniqueSceneName({ s }, "") == "Scene" && UniqueSceneName({ s }, s.name) == s.name + " 2", "scenes.unique_name");

    // A damaged file is reported, and the list in memory does not change.
    std::ofstream(file, std::ios::trunc) << "{ \"scenes\": [ { \"name\": ";
    Expect(!LoadScenesJson(file, loaded, &err) && loaded.size() == 2, "scenes.damaged_file_is_reported");

    std::cout << "[PASS] Saved scenes\n";
}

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

    // Parse ShutterSixPLUS LUTs and verify all 40 have unique stem display names
    // (never generic exporter TITLE banners like "Generated by 3D LUT Creator Pro..." or "ColorFinale Export").
    const auto plusDir = repoRoot / "assets" / "luts" / "ShutterSixPLUS";
    const auto plusEntries = ScanLutDirectory(plusDir, "ShutterSixPLUS", false);
    Expect(plusEntries.size() == 40, "lut.plus_count_40", "got=" + std::to_string(plusEntries.size()));
    std::vector<std::string> uniquePlusNames;
    uniquePlusNames.reserve(plusEntries.size());
    for (const auto& entry : plusEntries) {
        Expect(entry.displayName == entry.path.stem().string(), "lut.plus_name_is_stem", entry.displayName);
        Expect(entry.displayName.find("3D LUT Creator") == std::string::npos &&
                   entry.displayName.find("ColorFinale") == std::string::npos,
               "lut.plus_no_generator_banner", entry.displayName);
        uniquePlusNames.push_back(entry.displayName);
    }
    std::sort(uniquePlusNames.begin(), uniquePlusNames.end());
    uniquePlusNames.erase(std::unique(uniquePlusNames.begin(), uniquePlusNames.end()), uniquePlusNames.end());
    Expect(uniquePlusNames.size() == plusEntries.size(), "lut.plus_all_names_unique",
           "unique=" + std::to_string(uniquePlusNames.size()));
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
    ParsedTiff16 grayTiff;
    std::string parseErr;
    const bool parsedGray = ParseTiff16(tiffBytes, grayTiff, &parseErr);
    Expect(parsedGray && grayTiff.width == kW && grayTiff.height == kH && grayTiff.bitsPerSample == 16 &&
               grayTiff.samplesPerPixel == 1 && grayTiff.photometric == 1 && grayTiff.compression == 1 &&
               grayTiff.planarConfiguration == 1 && grayTiff.pixels == gray16,
           "capture.tiff16_gray_content", parseErr);

    std::vector<uint16_t> rgb16(kW * kH * 3u, 50000u);
    for (std::size_t i = 0; i < kW * kH; ++i) {
        rgb16[i * 3u + 0] = static_cast<uint16_t>(1000u + (i % 256u));
        rgb16[i * 3u + 1] = static_cast<uint16_t>(20000u + (i % 256u));
        rgb16[i * 3u + 2] = static_cast<uint16_t>(60000u - (i % 256u));
    }
    std::vector<uint8_t> tiffRgbBytes;
    Expect(EncodeTiff16Rgb(rgb16.data(), kW, kH, tiffRgbBytes, &err), "capture.tiff16_rgb", err);
    Expect(tiffRgbBytes.size() > kW * kH * 6u, "capture.tiff16_rgb_payload");
    ParsedTiff16 rgbTiff;
    std::string rgbParseErr;
    const bool parsedRgb = ParseTiff16(tiffRgbBytes, rgbTiff, &rgbParseErr);
    Expect(parsedRgb && rgbTiff.width == kW && rgbTiff.height == kH && rgbTiff.bitsPerSample == 16 &&
               rgbTiff.samplesPerPixel == 3 && rgbTiff.photometric == 2 && rgbTiff.pixels == rgb16,
           "capture.tiff16_rgb_content", rgbParseErr);

    // 16-bit depth TIFF: normalized quantization, clamping and non-finite values.
    const std::vector<float> depthSamples = {0.0f, 0.25f, 0.5f, 1.0f, 2.0f, std::nanf("")};
    const auto depthTiffPath = tempDir / "depth_quant.tif";
    Expect(WriteTiff16DepthFromFloat(depthTiffPath, depthSamples.data(), 3, 2, 0.0f, 1.0f, false, &err),
           "capture.tiff16_depth_write", err);
    ParsedTiff16 depthTiff;
    std::string depthParseErr;
    const bool parsedDepth = ParseTiff16(ReadAllBytes(depthTiffPath), depthTiff, &depthParseErr);
    Expect(parsedDepth && depthTiff.width == 3 && depthTiff.height == 2 && depthTiff.bitsPerSample == 16 &&
               depthTiff.samplesPerPixel == 1 && depthTiff.photometric == 1 && depthTiff.pixels.size() == 6 &&
               depthTiff.pixels[0] == 0u && depthTiff.pixels[1] == 16384u && depthTiff.pixels[2] == 32768u &&
               depthTiff.pixels[3] == 65535u && depthTiff.pixels[4] == 65535u && depthTiff.pixels[5] == 0u,
           "capture.tiff16_depth_content", depthParseErr);

    // Differential 2-frame cutout mask (speckle removal + feathering)
    std::vector<float> depthA(kW * kH, 0.8f);
    std::vector<float> depthB(kW * kH, 0.8f);
    // Nearer in B than in A: hiding an entity cannot do that (depth noise), so it is not foreground.
    for (uint32_t y = 12; y < 16; ++y) {
        for (uint32_t x = 12; x < 16; ++x) {
            depthB[y * kW + x] = 0.5f;
        }
    }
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

    Expect(mask.alphaU8[14 * kW + 14] == 0u, "capture.cutout_ignores_nearer_depth");
    Expect(mask.foregroundPixels == 32u, "capture.cutout_foreground_count",
           "got=" + std::to_string(mask.foregroundPixels));

    // Relative threshold: far depth needs a larger absolute delta to count as foreground.
    {
        constexpr uint32_t kSmall = 6;
        std::vector<float> relA(kSmall * kSmall, 10.0f);
        std::vector<float> relB(kSmall * kSmall, 10.5f); // delta 0.5
        DifferentialMaskParams params;
        params.epsilon = 0.01f;
        params.relative = 0.1f; // threshold max(0.01, 0.1*10.5) = 1.05 > 0.5
        params.specklePasses = 0;
        params.featherRadius = 0;
        CutoutMaskResult relOut;
        Expect(ComputeDifferentialMask(relA.data(), relB.data(), kSmall, kSmall, params, relOut, &err),
               "capture.cutout_relative_compute", err);
        Expect(relOut.foregroundPixels == 0u, "capture.cutout_relative_rejects_small_delta");

        params.relative = 0.01f; // threshold max(0.01, 0.01*10.5) = 0.105 < 0.5
        Expect(ComputeDifferentialMask(relA.data(), relB.data(), kSmall, kSmall, params, relOut, &err),
               "capture.cutout_relative_accept_compute", err);
        Expect(relOut.foregroundPixels == kSmall * kSmall, "capture.cutout_relative_accepts_delta");

        // Unidirectional: depthB nearer than depthA is never foreground, even with relative=0.
        params.relative = 0.0f;
        Expect(ComputeDifferentialMask(relB.data(), relA.data(), kSmall, kSmall, params, relOut, &err),
               "capture.cutout_unidirectional_compute", err);
        Expect(relOut.foregroundPixels == 0u, "capture.cutout_unidirectional_b_nearer");
    }

    // Speckle filter: disabling passes keeps an isolated pixel, one pass removes it.
    {
        constexpr uint32_t kSmall = 8;
        std::vector<float> spA(kSmall * kSmall, 1.0f);
        std::vector<float> spB(kSmall * kSmall, 1.0f);
        spA[3 * kSmall + 3] = 0.5f; // isolated 1px foreground sample (B is farther)
        DifferentialMaskParams params;
        params.epsilon = 0.01f;
        params.featherRadius = 0;
        params.specklePasses = 0;
        CutoutMaskResult spOut;
        Expect(ComputeDifferentialMask(spA.data(), spB.data(), kSmall, kSmall, params, spOut, &err),
               "capture.cutout_speckle_off", err);
        Expect(spOut.alphaU8[3 * kSmall + 3] == 255u, "capture.cutout_speckle_kept_without_filter");

        params.specklePasses = 1;
        Expect(ComputeDifferentialMask(spA.data(), spB.data(), kSmall, kSmall, params, spOut, &err),
               "capture.cutout_speckle_on", err);
        Expect(spOut.alphaU8[3 * kSmall + 3] == 0u, "capture.cutout_speckle_removed_with_filter");
    }

    // An SDR frame keeps its values in PNG and TIFF: 0.2140 linear is sRGB 0.5.
    const std::vector<float> sdrPixel = { 0.21404f, 1.0f, 0.0f, 1.0f };
    std::vector<uint16_t> srgb16;
    Expect(TonemapFloatToSrgbU16Rgb(sdrPixel.data(), 1, 1, TonemapMode::ClampSrgb, srgb16, 1.0f, &err) &&
               srgb16.size() == 3 && srgb16[0] > 32700 && srgb16[0] < 32840 && srgb16[1] == 65535 && srgb16[2] == 0,
           "capture.tiff16_srgb_values", err);

    // PNG SDR with ClampSrgb must carry source pixels directly (linear->sRGB once, no second tonemap).
    const std::vector<float> sdrFrame = {
        0.21404f, 1.0f, 0.0f, 1.0f,
        0.5f, 0.25f, 0.0f, 1.0f
    };
    std::vector<uint8_t> sdrRefRgba;
    Expect(TonemapFloatToSdrU8(sdrFrame.data(), 2, 1, TonemapMode::ClampSrgb, sdrRefRgba, 1.0f, &err),
           "capture.png_sdr_reference", err);
    const auto sdrClampPng = tempDir / "sdr_clamp.png";
    Expect(WritePngSdrFromFloatRgba(sdrClampPng, sdrFrame.data(), 2, 1, TonemapMode::ClampSrgb, 1.0f, false, &err),
           "capture.png_sdr_clamp_write", err);
    DecodedPng8 clampDecoded;
    std::string pngErr;
    const bool clampDecodedOk = DecodePng8(ReadAllBytes(sdrClampPng), clampDecoded, &pngErr);
    Expect(clampDecodedOk && clampDecoded.width == 2 && clampDecoded.height == 1 &&
               clampDecoded.channels == 3 && clampDecoded.pixels.size() == 6 &&
               clampDecoded.pixels[0] == sdrRefRgba[0] && clampDecoded.pixels[1] == sdrRefRgba[1] &&
               clampDecoded.pixels[2] == sdrRefRgba[2] && clampDecoded.pixels[3] == sdrRefRgba[4] &&
               clampDecoded.pixels[4] == sdrRefRgba[5] && clampDecoded.pixels[5] == sdrRefRgba[6] &&
               clampDecoded.pixels[0] == 127u && clampDecoded.pixels[1] == 255u && clampDecoded.pixels[2] == 0u,
           "capture.png_sdr_clamp_pixels", pngErr);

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

    // Decode the EXR and check FP16 HDR RGB, FP32 Z depth and A cutout mask channels.
    const std::string exrPathStr = exrPath.string();
    EXRVersion exrVersion{};
    const int versionRet = ParseEXRVersionFromFile(&exrVersion, exrPathStr.c_str());
    Expect(versionRet == TINYEXR_SUCCESS, "capture.exr_version");
    if (versionRet == TINYEXR_SUCCESS) {
        EXRHeader exrHeader;
        InitEXRHeader(&exrHeader);
        const char* exrErr = nullptr;
        const int headerRet = ParseEXRHeaderFromFile(&exrHeader, &exrVersion, exrPathStr.c_str(), &exrErr);
        Expect(headerRet == TINYEXR_SUCCESS, "capture.exr_header", exrErr != nullptr ? exrErr : "");
        if (headerRet == TINYEXR_SUCCESS) {
            Expect(exrHeader.num_channels == 5, "capture.exr_channel_count",
                   "got=" + std::to_string(exrHeader.num_channels));
            int idxA = -1;
            int idxB = -1;
            int idxG = -1;
            int idxR = -1;
            int idxZ = -1;
            bool namesOrdered = (exrHeader.num_channels == 5);
            const char* expectedNames[5] = {"A", "B", "G", "R", "Z"};
            for (int c = 0; c < exrHeader.num_channels; ++c) {
                const std::string name(exrHeader.channels[c].name);
                if (c < 5 && name != expectedNames[c]) {
                    namesOrdered = false;
                }
                if (name == "A") idxA = c;
                else if (name == "B") idxB = c;
                else if (name == "G") idxG = c;
                else if (name == "R") idxR = c;
                else if (name == "Z") idxZ = c;
            }
            Expect(namesOrdered && idxA >= 0 && idxB >= 0 && idxG >= 0 && idxR >= 0 && idxZ >= 0,
                   "capture.exr_channel_names");
            if (idxA >= 0 && idxB >= 0 && idxG >= 0 && idxR >= 0 && idxZ >= 0) {
                Expect(exrHeader.pixel_types[idxA] == TINYEXR_PIXELTYPE_HALF &&
                           exrHeader.pixel_types[idxB] == TINYEXR_PIXELTYPE_HALF &&
                           exrHeader.pixel_types[idxG] == TINYEXR_PIXELTYPE_HALF &&
                           exrHeader.pixel_types[idxR] == TINYEXR_PIXELTYPE_HALF &&
                           exrHeader.pixel_types[idxZ] == TINYEXR_PIXELTYPE_FLOAT,
                       "capture.exr_pixel_types");
                for (int c = 0; c < exrHeader.num_channels; ++c) {
                    exrHeader.requested_pixel_types[c] = TINYEXR_PIXELTYPE_FLOAT;
                }
                EXRImage exrImage;
                InitEXRImage(&exrImage);
                const int imageRet = LoadEXRImageFromFile(&exrImage, &exrHeader, exrPathStr.c_str(), &exrErr);
                Expect(imageRet == TINYEXR_SUCCESS, "capture.exr_decode", exrErr != nullptr ? exrErr : "");
                if (imageRet == TINYEXR_SUCCESS) {
                    Expect(exrImage.width == static_cast<int>(kW) && exrImage.height == static_cast<int>(kH),
                           "capture.exr_dimensions");
                    const auto* r = reinterpret_cast<const float*>(exrImage.images[idxR]);
                    const auto* g = reinterpret_cast<const float*>(exrImage.images[idxG]);
                    const auto* b = reinterpret_cast<const float*>(exrImage.images[idxB]);
                    const auto* a = reinterpret_cast<const float*>(exrImage.images[idxA]);
                    const auto* z = reinterpret_cast<const float*>(exrImage.images[idxZ]);
                    Expect(Near(r[0], 3.5f, 0.01f) && r[0] > 1.0f && Near(g[0], 1.25f, 0.01f) &&
                               Near(b[0], 0.4f, 0.01f),
                           "capture.exr_fp16_hdr_values");
                    Expect(Near(z[0], depthA[0], 1e-5f) && Near(z[8 * kW + 8], depthA[8 * kW + 8], 1e-5f),
                           "capture.exr_depth_channel");
                    Expect(Near(a[0], mask.alphaF32[0], 1e-3f) && Near(a[8 * kW + 8], 1.0f, 1e-3f) &&
                               Near(a[14 * kW + 14], 0.0f, 1e-3f),
                           "capture.exr_alpha_override");
                    FreeEXRImage(&exrImage);
                }
            }
            FreeEXRHeader(&exrHeader);
        }
        if (exrErr != nullptr) {
            FreeEXRErrorMessage(exrErr);
        }
    }

    // AsyncCaptureWriter bundle + JSON sidecar
    const auto sessionDir = tempDir / "session";
    {
        AsyncCaptureWriter writer(2, tempDir);
        const auto firstSession = writer.SessionDir();
        Expect(firstSession.parent_path() == tempDir, "capture.session_under_root");
        writer.SetCustomRootDir(tempDir);
        Expect(writer.SessionDir() == firstSession, "capture.same_root_keeps_session");
        const auto otherRoot = tempDir / "other_root";
        writer.SetCustomRootDir(otherRoot);
        Expect(writer.SessionDir() != firstSession &&
                   writer.SessionDir().parent_path() == otherRoot,
               "capture.new_root_changes_session");
        writer.SetCustomRootDir(tempDir);
        Expect(writer.SessionDir().parent_path() == tempDir, "capture.root_returns");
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
        job.metadata.missing.push_back("depth: test reason");
        job.metadata.missing.push_back("dlss 5: test note");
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
    Expect(sidecarText.find("\"missing\"") != std::string::npos &&
               sidecarText.find("depth: test reason") != std::string::npos &&
               sidecarText.find("dlss 5: test note") != std::string::npos,
           "capture.bundle_json_missing");
    Expect(sidecarText.find("\"files\"") != std::string::npos &&
               sidecarText.find("shot_0001.exr") != std::string::npos &&
               sidecarText.find("shot_0001_depth.tif") != std::string::npos &&
               sidecarText.find("shot_0001_mask.png") != std::string::npos &&
               sidecarText.find("shot_0001.json") != std::string::npos,
           "capture.bundle_json_files");

    // Missing metadata notes are omitted when empty and written at top level when present.
    ShotMetadata quietMeta;
    const std::string quietJson = SerializeShotMetadataJson(quietMeta);
    Expect(quietJson.find("\"missing\"") == std::string::npos, "capture.sidecar_no_missing_when_empty");
    ShotMetadata notedMeta;
    notedMeta.missing.push_back("tiff: beauty TIFF not requested");
    const auto notedJsonPath = tempDir / "noted.json";
    Expect(WriteShotMetadataJson(notedJsonPath, notedMeta, &err), "capture.sidecar_noted_write", err);
    const auto notedBytes = ReadAllBytes(notedJsonPath);
    const std::string notedJson(notedBytes.begin(), notedBytes.end());
    Expect(notedJson.find("\"missing\"") != std::string::npos &&
               notedJson.find("tiff: beauty TIFF not requested") != std::string::npos,
           "capture.sidecar_missing_note");

    std::cout << "[PASS] Capture I/O (TIFF, Cutout Mask, PNG, FP16 EXR, Async Bundle)\n";
}

// ============================================================================
// 7. DLSS 5 Neural Rendering Filter Studio (Presets, Multi-Pass, IPC, INI)
// ============================================================================
void TestDlss5NrFilters(const std::filesystem::path& tempDir) {
    using namespace s6::optics;

    // All 7 built-in presets are well-formed and bounded.
    Expect(kNrFilterPresets.size() == static_cast<std::size_t>(NrFilterPreset::Count), "nr.preset_count_7");
    for (std::size_t i = 0; i < kNrFilterPresets.size(); ++i) {
        const auto& meta = GetNrFilterPresetMeta(static_cast<uint8_t>(i));
        const auto d = MakePresetFilterSettings(meta.id);
        Expect(meta.uiLabel && meta.uiLabel[0] != '\0' && meta.shortId && meta.shortId[0] != '\0', "nr.preset_meta");
        Expect(d.passes >= 1u && d.passes <= static_cast<uint8_t>(kMaxNrPasses), "nr.preset_passes_range");
        Expect(d.intensity >= 0.0f && d.intensity <= 1.5f, "nr.preset_intensity_range");
        Expect(d.localStructure >= 0.0f && d.localStructure <= 2.0f, "nr.preset_struct_range");
        Expect(d.localTone >= 0.0f && d.localTone <= 2.0f, "nr.preset_tone_range");
    }

    // Standard is untouched VODKA passthrough; community recipes override tuning.
    const auto stdPreset = MakePresetFilterSettings(NrFilterPreset::Standard);
    Expect(!stdPreset.overrideTuning && stdPreset.passes == 1u, "nr.standard_passthrough");

    const auto natPreset = MakePresetFilterSettings(NrFilterPreset::NaturalFaithful);
    Expect(natPreset.overrideTuning && natPreset.style == static_cast<uint8_t>(NrStyle::Natural) &&
               natPreset.localStructure < 1.0f && natPreset.localTone < 0.7f,
           "nr.natural_faithful");

    const auto cinePreset = MakePresetFilterSettings(NrFilterPreset::CinematicClean);
    Expect(cinePreset.overrideTuning && cinePreset.style == static_cast<uint8_t>(NrStyle::Cinematic), "nr.cinematic_clean");

    const auto portPreset = MakePresetFilterSettings(NrFilterPreset::PortraitKeepFaces);
    Expect(portPreset.overrideTuning && portPreset.skinStructure > 0.0f && portPreset.skinStructure <= 0.5f &&
               portPreset.useAutoMask,
           "nr.portrait_keep_faces");

    // Photoreal 2-Pass Mix: Pass 1 Natural -> Pass 2 Cinematic.
    const auto p2Preset = MakePresetFilterSettings(NrFilterPreset::Photoreal2Pass);
    const auto p2Plan = BuildNrPassPlan(p2Preset, false, true);
    Expect(p2Plan.count == 2 && p2Plan.overrideTuning, "nr.photoreal_2pass_count");
    Expect(p2Plan.passes[0].style == static_cast<int32_t>(NrStyle::Natural) &&
               p2Plan.passes[1].style == static_cast<int32_t>(NrStyle::Cinematic),
           "nr.photoreal_2pass_styles");

    // Editorial 3-Pass defaults to Multi-Pass on Capture Only: 1 pass live, 3 passes on capture.
    const auto e3Preset = MakePresetFilterSettings(NrFilterPreset::Editorial3Pass);
    Expect(e3Preset.passes == 3u && e3Preset.multipassCaptureOnly, "nr.editorial_3pass_defaults");
    const auto e3Live = BuildNrPassPlan(e3Preset, false, true);
    const auto e3Cap = BuildNrPassPlan(e3Preset, true, true);
    Expect(e3Live.count == 1, "nr.editorial_3pass_live_1p");
    Expect(e3Cap.count == 3 &&
               e3Cap.passes[0].style == static_cast<int32_t>(NrStyle::Natural) &&
               e3Cap.passes[1].style == static_cast<int32_t>(NrStyle::Natural) &&
               e3Cap.passes[2].style == static_cast<int32_t>(NrStyle::Cinematic),
           "nr.editorial_3pass_capture_styles");

    // Custom 3-pass progressive attenuation and fallback when multipass is disallowed.
    NrFilterSettings custom{};
    custom.preset = static_cast<uint8_t>(NrFilterPreset::Custom);
    custom.passes = 3u;
    custom.style = static_cast<uint8_t>(NrStyle::Natural);
    custom.intensity = 1.0f;
    custom.localStructure = 0.80f;
    custom.localTone = 0.60f;
    custom.skinStructure = 0.35f;
    custom.useAutoMask = true;
    custom.multipassCaptureOnly = false;
    custom.overrideTuning = true;
    const auto cPlan = BuildNrPassPlan(custom, false, true);
    Expect(cPlan.count == 3 &&
               cPlan.passes[0].intensity > cPlan.passes[1].intensity &&
               cPlan.passes[1].intensity > cPlan.passes[2].intensity,
           "nr.custom_3pass_attenuation");
    const auto cFallback = BuildNrPassPlan(custom, true, false);
    Expect(cFallback.count == 1, "nr.multipass_disallowed_fallback");

    // 512-byte IPC Seqlock round-trip preserves all DLSS 5 filter fields.
    alignas(64) s6::ipc::ShutterSixIpcBlock shared{};
    s6::ipc::ShutterSixIpcBlock tx{};
    tx.nrFilterPreset = custom.preset;
    tx.nrPasses = custom.passes;
    tx.nrStyle = custom.style;
    tx.nrFilterFlags = PackNrFilterFlags(custom);
    tx.nrIntensity = custom.intensity;
    tx.nrLocalStructure = custom.localStructure;
    tx.nrLocalTone = custom.localTone;
    tx.nrSkinStructure = custom.skinStructure;
    tx.nrActivePasses = 3u;
    tx.nrHookState = 0x07u;
    s6::ipc::SeqlockWrite(&shared, tx);
    s6::ipc::ShutterSixIpcBlock rx{};
    Expect(s6::ipc::SeqlockRead(&shared, rx), "nr.ipc_seqlock_read");
    Expect(rx.nrFilterPreset == custom.preset && rx.nrPasses == 3u && rx.nrStyle == custom.style &&
               rx.nrFilterFlags == PackNrFilterFlags(custom) &&
               Near(rx.nrLocalStructure, 0.80f) && Near(rx.nrLocalTone, 0.60f) &&
               Near(rx.nrSkinStructure, 0.35f) && rx.nrActivePasses == 3u && rx.nrHookState == 0x07u,
           "nr.ipc_roundtrip");

    // INI persistence round-trip (custom explicit skin + auto skin).
    const auto iniDir = tempDir / "nr_ini_test";
    vc::SaveDlssNrFilter(iniDir, custom);
    const auto loaded = vc::LoadDlssNrFilter(iniDir);
    Expect(loaded.preset == custom.preset && loaded.passes == 3u && loaded.style == custom.style &&
               Near(loaded.intensity, 1.0f, 1e-2f) && Near(loaded.localStructure, 0.80f, 1e-2f) &&
               Near(loaded.localTone, 0.60f, 1e-2f) && Near(loaded.skinStructure, 0.35f, 1e-2f) &&
               loaded.useAutoMask && !loaded.multipassCaptureOnly && loaded.overrideTuning,
           "nr.ini_roundtrip_custom");

    vc::SaveDlssNrFilter(iniDir, e3Preset);
    const auto loadedE3 = vc::LoadDlssNrFilter(iniDir);
    Expect(loadedE3.preset == static_cast<uint8_t>(NrFilterPreset::Editorial3Pass) &&
               loadedE3.passes == 3u && loadedE3.skinStructure < 0.0f && loadedE3.multipassCaptureOnly &&
               loadedE3.allowStandalone,
           "nr.ini_roundtrip_auto_skin");

    // Standalone NR fallback routing, CreateFeature dimension filter, and INI opt-out persistence.
    Expect(!IsRealNrCreateDimensions(0u, 0u) && !IsRealNrCreateDimensions(3840u, 0u) &&
               IsRealNrCreateDimensions(3840u, 2160u),
           "nr.create_dimensions_filter");
    Expect(!ShouldRunStandaloneNr(true, false, true, true, 1, false), "nr.standalone_yields_to_vodka");
    Expect(!ShouldRunStandaloneNr(false, true, true, true, 1, false), "nr.standalone_yields_to_tech");
    Expect(!ShouldRunStandaloneNr(false, false, true, false, 1, false), "nr.standalone_respects_optout");
    Expect(!ShouldRunStandaloneNr(false, false, true, true, 0, false), "nr.standalone_off_mode");
    Expect(ShouldRunStandaloneNr(false, false, true, true, 1, false), "nr.standalone_live_active");
    Expect(!ShouldRunStandaloneNr(false, false, true, true, 2, false), "nr.standalone_caponly_idle");
    Expect(ShouldRunStandaloneNr(false, false, true, true, 2, true), "nr.standalone_caponly_capture");
    Expect(IsNrControlAvailable(false, true, true) && !IsNrControlAvailable(false, true, false) &&
               IsNrControlAvailable(true, false, false),
           "nr.control_available_routing");

    NrFilterSettings noStandalone = custom;
    noStandalone.allowStandalone = false;
    vc::SaveDlssNrFilter(iniDir, noStandalone);
    const auto loadedNoSt = vc::LoadDlssNrFilter(iniDir);
    Expect(!loadedNoSt.allowStandalone && (PackNrFilterFlags(loadedNoSt) & NrFilterFlags::kAllowStandalone) == 0u,
           "nr.ini_roundtrip_allow_standalone_off");

    // JSON sidecar records DLSS 5 filter metadata.
    shuttersix::capture::ShotMetadata meta{};
    meta.dlss5Nr.detected = true;
    meta.dlss5Nr.mode = "live";
    meta.dlss5Nr.activeForShot = true;
    meta.dlss5Nr.preset = "photoreal_2pass";
    meta.dlss5Nr.passes = 2;
    meta.dlss5Nr.style = "natural";
    meta.dlss5Nr.localStructure = 0.65f;
    meta.dlss5Nr.localTone = 0.50f;
    meta.dlss5Nr.skinStructure = -1.0f;
    meta.dlss5Nr.useAutoMask = true;
    meta.dlss5Nr.multipassCaptureOnly = false;
    const std::string json = shuttersix::capture::SerializeShotMetadataJson(meta);
    Expect(json.find("\"preset\": \"photoreal_2pass\"") != std::string::npos &&
               json.find("\"passes\": 2") != std::string::npos &&
               json.find("\"local_structure\"") != std::string::npos &&
               json.find("\"multipass_capture_only\": false") != std::string::npos,
           "nr.json_sidecar_fields");

    std::cout << "[PASS] DLSS 5 NR Filter Studio (Presets, Multi-Pass, IPC, INI)\n";
}

// ============================================================================
// 8. MCP Framing Math, Preview IPC, JPEG Writer & Opt-In Config
// ============================================================================
void TestMcpFramingAndPreviewIpc(const std::filesystem::path& tempDir) {
    using namespace s6::mcp;

    // LookAt cardinal directions (RAGE Z-up: yaw=0 -> +Y North, +90 -> -X West, -90 -> +X East)
    float pitch = 0.0f, yaw = 0.0f;
    const float origin[3] = { 0.0f, 0.0f, 0.0f };
    const float north[3] = { 0.0f, 5.0f, 0.0f };
    const float west[3] = { -5.0f, 0.0f, 0.0f };
    const float east[3] = { 5.0f, 0.0f, 0.0f };
    const float upNorth[3] = { 0.0f, 5.0f, 5.0f };

    ComputeLookAt(origin, north, pitch, yaw);
    Expect(Near(pitch, 0.0f, 1e-3f) && Near(yaw, 0.0f, 1e-3f), "mcp.lookat_north");
    ComputeLookAt(origin, west, pitch, yaw);
    Expect(Near(pitch, 0.0f, 1e-3f) && Near(yaw, 90.0f, 1e-3f), "mcp.lookat_west");
    ComputeLookAt(origin, east, pitch, yaw);
    Expect(Near(pitch, 0.0f, 1e-3f) && Near(yaw, -90.0f, 1e-3f), "mcp.lookat_east");
    ComputeLookAt(origin, upNorth, pitch, yaw);
    Expect(Near(pitch, 45.0f, 1e-2f) && Near(yaw, 0.0f, 1e-3f), "mcp.lookat_up_45");

    // Orbit pose: subject at (10, 20, 5) facing North (heading=0), azimuth=0 puts camera at (10, 23, 5.55) looking South (yaw=180 or -180)
    OrbitFrameRequest req{};
    req.subjectPos[0] = 10.0f;
    req.subjectPos[1] = 20.0f;
    req.subjectPos[2] = 5.0f;
    req.subjectHeadingRad = 0.0f;
    req.azimuthDeg = 0.0f;
    req.elevationDeg = 0.0f;
    req.distanceM = 3.0f;
    req.heightOffsetM = 0.55f;
    req.vFovDeg = s6::optics::FocalMmToVFovDeg(85.0f);
    const CameraPoseResult frontPose = ComputeOrbitPose(req);
    Expect(Near(frontPose.pos[0], 10.0f, 1e-3f) &&
               Near(frontPose.pos[1], 23.0f, 1e-3f) &&
               Near(frontPose.pos[2], 5.55f, 1e-3f) &&
               Near(frontPose.pitchDeg, 0.0f, 1e-3f) &&
               Near(std::fabs(frontPose.yawDeg), 180.0f, 1e-2f) &&
               Near(frontPose.focalMm, 85.0f, 0.1f),
           "mcp.orbit_front_portrait");

    // Orbit pose: high angle (+30 deg) places camera higher and pitches nose down (-30 deg).
    OrbitFrameRequest highReq = req;
    highReq.elevationDeg = 30.0f;
    const CameraPoseResult highPose = ComputeOrbitPose(highReq);
    Expect(highPose.pos[2] > 5.55f + 1.4f && Near(highPose.pitchDeg, -30.0f, 1e-2f), "mcp.orbit_high_angle");

    // Orbit pose: rule-of-thirds right (+0.333) shifts yaw positive (camera aims left -> subject appears right).
    OrbitFrameRequest thirdsReq = req;
    thirdsReq.azimuthDeg = 90.0f; // camera on East side looking West (yaw = +90)
    const CameraPoseResult centered = ComputeOrbitPose(thirdsReq);
    thirdsReq.ruleOfThirdsX = 0.333f;
    thirdsReq.ruleOfThirdsY = 0.25f;
    const CameraPoseResult shifted = ComputeOrbitPose(thirdsReq);
    Expect(shifted.yawDeg > centered.yawDeg && shifted.pitchDeg < centered.pitchDeg, "mcp.orbit_rule_of_thirds");

    // Relative move along camera forward (+Y when yaw=0, pitch=0) and focal delta.
    vc::CamState baseCam{};
    baseCam.pos[0] = 1.0f; baseCam.pos[1] = 2.0f; baseCam.pos[2] = 3.0f;
    baseCam.yaw = 0.0f; baseCam.pitch = 0.0f; baseCam.roll = 0.0f;
    baseCam.fov = s6::optics::FocalMmToVFovDeg(50.0f);
    const CameraPoseResult moved = ComputeRelativeMove(baseCam, 2.0f, -1.0f, 0.5f, 5.0f, -10.0f, 3.0f, 35.0f);
    Expect(Near(moved.pos[0], 0.0f, 1e-3f) && Near(moved.pos[1], 4.0f, 1e-3f) && Near(moved.pos[2], 3.5f, 1e-3f) &&
               Near(moved.pitchDeg, 5.0f, 1e-3f) && Near(moved.yawDeg, -10.0f, 1e-3f) &&
               Near(moved.rollDeg, 3.0f, 1e-3f) && Near(moved.focalMm, 85.0f, 0.2f),
           "mcp.relative_move");

    // IPC 512-byte preview handshake + MCP active flag round-trip.
    alignas(64) s6::ipc::ShutterSixIpcBlock shared{};
    s6::ipc::ShutterSixIpcBlock tx{};
    tx.uiFlags = s6::ipc::UiFlags::kMcpBridgeActive | s6::ipc::UiFlags::kMcpClientConnected;
    tx.pipeFlags = s6::ipc::PipeFlags::kPreviewBusy;
    tx.previewReqSeq = 7u;
    tx.previewAckSeq = 7u;
    s6::ipc::SeqlockWrite(&shared, tx);
    s6::ipc::ShutterSixIpcBlock rx{};
    Expect(s6::ipc::SeqlockRead(&shared, rx) &&
               (rx.uiFlags & s6::ipc::UiFlags::kMcpBridgeActive) != 0u &&
               (rx.uiFlags & s6::ipc::UiFlags::kMcpClientConnected) != 0u &&
               (rx.pipeFlags & s6::ipc::PipeFlags::kPreviewBusy) != 0u &&
               rx.previewReqSeq == 7u && rx.previewAckSeq == 7u,
           "mcp.ipc_preview_handshake");

    // Opt-in [mcp] config defaults OFF and persists ON/OFF cleanly.
    const auto mcpIniDir = tempDir / "mcp_ini_test";
    const vc::Config defCfg = vc::LoadOrCreateConfig(mcpIniDir);
    Expect(!defCfg.mcpEnabled, "mcp.ini_default_off");
    vc::SaveMcpEnabled(mcpIniDir, true);
    Expect(vc::LoadOrCreateConfig(mcpIniDir).mcpEnabled, "mcp.ini_persist_on");
    vc::SaveMcpEnabled(mcpIniDir, false);
    Expect(!vc::LoadOrCreateConfig(mcpIniDir).mcpEnabled, "mcp.ini_persist_off");

    // Fast JPEG writer produces valid SOI header (FF D8 FF).
    const std::vector<uint8_t> rgb(16u * 16u * 3u, 180u);
    const auto jpgPath = tempDir / "mcp_preview_test.jpg";
    std::string jpgErr;
    Expect(shuttersix::capture::WriteJpegRgb8(jpgPath, rgb.data(), 16, 16, 85, &jpgErr), "mcp.jpeg_write", jpgErr);
    const auto jpgBytes = ReadAllBytes(jpgPath);
    Expect(jpgBytes.size() > 32 && jpgBytes[0] == 0xFF && jpgBytes[1] == 0xD8 && jpgBytes[2] == 0xFF, "mcp.jpeg_magic");

    std::cout << "[PASS] MCP Framing Math, Preview IPC, JPEG & Config\n";
}

void TestPipeMultiSwapchainCompatibility() {
    using namespace s6::pipe;

    // 1. Primary 4K DX12 game runtime is adopted when no runtime is bound yet.
    const RuntimeCandidate game4k{ true, true, 3840u, 2160u };
    Expect(IsEligibleGameRuntime(game4k), "pipe.game_4k_eligible");
    Expect(ShouldAdoptEffectRuntime(false, 0u, 0u, game4k), "pipe.adopt_initial_game_4k");

    // 2. 1World-SpeedHUD (D3D11 DirectComposition 456x426, hwnd == nullptr) is NEVER adopted.
    const RuntimeCandidate speedHud{ false, false, 456u, 426u };
    Expect(!IsEligibleGameRuntime(speedHud), "pipe.reject_speedhud_d3d11_dcomp");
    Expect(!ShouldAdoptEffectRuntime(false, 0u, 0u, speedHud), "pipe.never_adopt_speedhud_even_first");
    Expect(!ShouldAdoptEffectRuntime(true, 3840u, 2160u, speedHud), "pipe.never_hijack_with_speedhud");

    // 3. Secondary DirectComposition surface (897x1159, hwnd == nullptr) — even if D3D12 — is rejected.
    const RuntimeCandidate dcompSurface{ true, false, 897u, 1159u };
    Expect(!IsEligibleGameRuntime(dcompSurface), "pipe.reject_d3d12_dcomp_no_hwnd");
    Expect(!ShouldAdoptEffectRuntime(true, 3840u, 2160u, dcompSurface), "pipe.never_hijack_with_dcomp");

    // 4. Small auxiliary DX12 HWND window cannot hijack an active 4K game runtime.
    const RuntimeCandidate auxWindow{ true, true, 800u, 600u };
    Expect(IsEligibleGameRuntime(auxWindow), "pipe.aux_window_eligible_alone");
    Expect(!ShouldAdoptEffectRuntime(true, 3840u, 2160u, auxWindow), "pipe.aux_cannot_hijack_4k");
    // Tiny dummy windows (<320x200) are never eligible.
    Expect(!IsEligibleGameRuntime(RuntimeCandidate{ true, true, 100u, 100u }), "pipe.reject_tiny_dummy");

    // 5. Larger main viewport CAN supersede a smaller splash viewport.
    Expect(ShouldAdoptEffectRuntime(true, 800u, 600u, game4k), "pipe.4k_supersedes_splash");

    // 6. Swapchain lifecycle filtering isolates secondary devices/overlays from resetting DX12 UI / DLSS NR.
    const int devGame = 1;
    const int devHud = 2;
    const int hwndGame = 10;
    Expect(SwapchainMatchesActiveRuntime(&devGame, &hwndGame, 0x1000u, &devGame, &hwndGame, 0x1000u),
           "pipe.sc_match_exact");
    Expect(SwapchainMatchesActiveRuntime(&devGame, &hwndGame, 0u, &devGame, &hwndGame, 0x1000u),
           "pipe.sc_match_when_native_zero");
    Expect(!SwapchainMatchesActiveRuntime(&devGame, &hwndGame, 0x1000u, &devHud, nullptr, 0x2000u),
           "pipe.sc_reject_speedhud_device_and_null_hwnd");
    Expect(!SwapchainMatchesActiveRuntime(&devGame, &hwndGame, 0x1000u, &devGame, nullptr, 0x2000u),
           "pipe.sc_reject_same_device_dcomp_null_hwnd");
    Expect(!SwapchainMatchesActiveRuntime(&devGame, &hwndGame, 0x1000u, &devGame, &hwndGame, 0x2000u),
           "pipe.sc_reject_different_native_swapchain");
    Expect(!SwapchainMatchesActiveRuntime(nullptr, nullptr, 0u, &devGame, &hwndGame, 0x1000u),
           "pipe.sc_reject_no_active");

    std::cout << "[PASS] Pipe Multi-Swapchain & Overlay Compatibility\n";
}

void TestUpdateChecker(const std::filesystem::path& tempDir) {
    using namespace s6::update;

    const SemVer v110 = ParseSemVer("0.11.0");
    const SemVer v120 = ParseSemVer("v0.12.0");
    const SemVer v121 = ParseSemVer("V0.12.1-rc1");
    const SemVer v200 = ParseSemVer("2.0");
    Expect(v110.valid && v110.major == 0 && v110.minor == 11 && v110.patch == 0, "update.parse_plain");
    Expect(v120.valid && v120.major == 0 && v120.minor == 12 && v120.patch == 0, "update.parse_v_prefix");
    Expect(v121.valid && v121.major == 0 && v121.minor == 12 && v121.patch == 1, "update.parse_prerelease");
    Expect(v200.valid && v200.major == 2 && v200.minor == 0 && v200.patch == 0, "update.parse_two_part");
    Expect(!ParseSemVer("").valid && !ParseSemVer("abc").valid && !ParseSemVer("300.0.0").valid, "update.parse_invalid");

    Expect(IsNewerVersion(v120, v110), "update.newer_minor");
    Expect(IsNewerVersion(v121, v120), "update.newer_patch");
    Expect(IsNewerVersion(v200, v121), "update.newer_major");
    Expect(!IsNewerVersion(v110, v110), "update.equal_not_newer");
    Expect(!IsNewerVersion(v110, v120), "update.older_not_newer");

    const SemVer fromUrl = ParseReleaseTagFromLocation("https://github.com/t12lve/ShutterSix/releases/tag/v0.12.3");
    Expect(fromUrl == SemVer{ 0, 12, 3, true }, "update.parse_github_location");
    const SemVer fromRel = ParseReleaseTagFromLocation("/t12lve/ShutterSix/releases/tag/v1.0.0?foo=1");
    Expect(fromRel == SemVer{ 1, 0, 0, true }, "update.parse_relative_location");
    Expect(!ParseReleaseTagFromLocation("https://github.com/t12lve/ShutterSix/releases").valid, "update.reject_non_tag");

    // Pack/unpack and IPC block round-trip.
    const UpdateInfo unpacked = UnpackVersion(PackVersion(0u, 12u, 3u));
    Expect(unpacked.Available() && unpacked.major == 0u && unpacked.minor == 12u && unpacked.patch == 3u, "update.pack_roundtrip");
    alignas(64) s6::ipc::ShutterSixIpcBlock shared{};
    s6::ipc::ShutterSixIpcBlock tx{};
    tx.updateMajor = 0u;
    tx.updateMinor = 12u;
    tx.updatePatch = 3u;
    s6::ipc::SeqlockWrite(&shared, tx);
    s6::ipc::ShutterSixIpcBlock rx{};
    Expect(s6::ipc::SeqlockRead(&shared, rx) && rx.updateMajor == 0u && rx.updateMinor == 12u && rx.updatePatch == 3u,
           "update.ipc_roundtrip");

    // INI opt-out ([updates] check_updates=0) works while default is ON.
    const auto updIniDir = tempDir / "update_ini_test";
    const vc::Config defCfg = vc::LoadOrCreateConfig(updIniDir);
    Expect(defCfg.checkUpdates, "update.ini_default_on");
    WritePrivateProfileStringW(L"updates", L"check_updates", L"0", (updIniDir / "ShutterSix.ini").c_str());
    Expect(!vc::LoadOrCreateConfig(updIniDir).checkUpdates, "update.ini_opt_out");

    std::cout << "[PASS] GitHub Update Checker Parsing, IPC & Config\n";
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
    TestFocalCoupledOpticalDof();
    TestDofFocusDistanceMeters();
    TestSplinePaths(tempDir);
    TestShotPresets(tempDir);
    TestLightRigs(tempDir);
    TestScenes(tempDir);
    TestIpcFraming();
    TestCubeLuts(repoRoot);
    TestCaptureIO(tempDir);
    TestDlss5NrFilters(tempDir);
    TestMcpFramingAndPreviewIpc(tempDir);
    TestPipeMultiSwapchainCompatibility();
    TestUpdateChecker(tempDir);

    std::filesystem::remove_all(tempDir, ec);

    std::cout << "ShutterSix unit tests: " << g_passed << " passed, " << g_failed << " failed.\n";
    return g_failed;
}

} // namespace shuttersix::tests
