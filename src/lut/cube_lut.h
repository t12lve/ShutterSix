#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace shuttersix::lut {

/// Maximum LUT dimension supported by S6_LutTex in ShutterSix_Optics.fx.
inline constexpr int kMaxShaderLutDim = 65;

/// Fixed 2D-unwrapped LUT texture dimensions matching S6_LutTex.
inline constexpr int kShaderLutTexWidth  = kMaxShaderLutDim * kMaxShaderLutDim; // 4225
inline constexpr int kShaderLutTexHeight = kMaxShaderLutDim;                    // 65

/// Arbitrary parser bounds for Adobe .cube LUT_3D_SIZE.
inline constexpr int kMinCubeSize = 2;
inline constexpr int kMaxCubeSize = 129;

/// Parsed 3D RGB lookup table in Adobe .cube order (R fastest, then G, then B).
struct CubeLut3D {
    std::string title;
    int size = 0; // N for an N^3 LUT
    std::array<float, 3> domainMin{0.0f, 0.0f, 0.0f};
    std::array<float, 3> domainMax{1.0f, 1.0f, 1.0f};
    /// Flattened RGB triplets of length size * size * size * 3.
    /// Index of (r, g, b) is ((b * size + g) * size + r) * 3.
    std::vector<float> data;

    [[nodiscard]] bool IsValid() const noexcept;
    [[nodiscard]] std::size_t EntryCount() const noexcept;

    /// Set or read a single lattice entry at integer coordinates [0, size-1].
    void SetEntry(int r, int g, int b, float outR, float outG, float outB);
    [[nodiscard]] std::array<float, 3> GetEntry(int r, int g, int b) const;

    /// Trilinear CPU evaluator mapping input [domainMin, domainMax] -> RGB.
    [[nodiscard]] std::array<float, 3> SampleTrilinear(float r, float g, float b) const noexcept;

    /// Pack LUT into a 2D-unwrapped strip matching ShutterSix_Optics.fx exact texel layout:
    ///   texel_x = b * size + r,  texel_y = g.
    /// If dstWidth == 0, uses size * size (tightly packed).
    /// If dstHeight == 0, uses size (tightly packed).
    /// To upload directly into S6_LutTex, pass kShaderLutTexWidth and kShaderLutTexHeight.
    [[nodiscard]] std::vector<std::uint8_t> PackTo2DStripRGBA8(
        int dstWidth  = kShaderLutTexWidth,
        int dstHeight = kShaderLutTexHeight) const;

    /// Same layout as PackTo2DStripRGBA8, encoded as IEEE-754 binary16 (FP16) half floats
    /// (4 uint16_t per pixel: R, G, B, A=1.0).
    [[nodiscard]] std::vector<std::uint16_t> PackTo2DStripRGBA16F(
        int dstWidth  = kShaderLutTexWidth,
        int dstHeight = kShaderLutTexHeight) const;
};

struct ParseResult {
    bool ok = false;
    CubeLut3D lut;
    std::string error;
    int errorLine = 0; // 1-based line number when applicable
};

struct LutEntryInfo {
    std::string displayName;
    std::filesystem::path path;
    int size = 0;          // Parsed LUT_3D_SIZE (0 if header missing/unreadable)
    std::string sourceTag; // e.g., "Starter", "ShutterSixPLUS", "User"
};

/// Convert float32 to IEEE-754 binary16 (FP16) representation.
[[nodiscard]] std::uint16_t FloatToHalf(float value) noexcept;

/// Parse an Adobe .cube 3D LUT from UTF-8 text (handles CRLF/LF, comments, blank lines).
[[nodiscard]] ParseResult ParseCubeString(std::string_view text);

/// Parse an Adobe .cube 3D LUT from disk.
[[nodiscard]] ParseResult ParseCubeFile(const std::filesystem::path& path);

/// Serialize a CubeLut3D to standard Adobe .cube format.
[[nodiscard]] std::string SerializeCube(const CubeLut3D& lut, int precision = 6);

/// Write a CubeLut3D to disk (creates parent directories if missing).
[[nodiscard]] bool WriteCubeFile(
    const CubeLut3D& lut,
    const std::filesystem::path& path,
    std::string* errorOut = nullptr,
    int precision = 6);

/// Scan a directory (optionally recursive) for valid .cube LUT files.
/// Zero network/telemetry; reads only headers to extract title and LUT_3D_SIZE.
[[nodiscard]] std::vector<LutEntryInfo> ScanLutDirectory(
    const std::filesystem::path& dir,
    std::string_view sourceTag = "User",
    bool recursive = true);

} // namespace shuttersix::lut
