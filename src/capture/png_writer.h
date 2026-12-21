#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace shuttersix::capture {

enum class TonemapMode {
    ClampSrgb = 0,
    Reinhard = 1,
    AcesFilmic = 2,
};

// Encodes a single linear channel value to 8-bit sRGB (clamped [0, 1]).
uint8_t LinearToSrgbU8(float linearVal);

// Converts linear/HDR float RGBA to tone-mapped 8-bit sRGB RGBA.
bool TonemapFloatToSdrU8(const float* rgba,
                         uint32_t width,
                         uint32_t height,
                         TonemapMode mode,
                         std::vector<uint8_t>& outRgba,
                         float exposure = 1.0f,
                         std::string* error = nullptr);

// Same curve as TonemapFloatToSdrU8, as 16-bit sRGB RGB (for the beauty TIFF).
bool TonemapFloatToSrgbU16Rgb(const float* rgba,
                              uint32_t width,
                              uint32_t height,
                              TonemapMode mode,
                              std::vector<uint16_t>& outRgb,
                              float exposure = 1.0f,
                              std::string* error = nullptr);

// Lossless 8-bit PNG writers via stb_image_write (handles Windows Unicode paths).
bool WritePngGray8(const std::filesystem::path& path,
                   const uint8_t* gray,
                   uint32_t width,
                   uint32_t height,
                   std::string* error = nullptr);

bool WritePngRgb8(const std::filesystem::path& path,
                  const uint8_t* rgb,
                  uint32_t width,
                  uint32_t height,
                  std::string* error = nullptr);

bool WritePngRgba8(const std::filesystem::path& path,
                   const uint8_t* rgba,
                   uint32_t width,
                   uint32_t height,
                   std::string* error = nullptr);

// Fast 8-bit RGB JPEG writer via stb_image_write (handles Windows Unicode paths).
bool WriteJpegRgb8(const std::filesystem::path& path,
                   const uint8_t* rgb,
                   uint32_t width,
                   uint32_t height,
                   int quality = 85,
                   std::string* error = nullptr);

// Convenience helper: writes a lossless 8-bit SDR PNG from a linear/HDR float RGBA buffer.
bool WritePngSdrFromFloatRgba(const std::filesystem::path& path,
                              const float* rgba,
                              uint32_t width,
                              uint32_t height,
                              TonemapMode mode = TonemapMode::AcesFilmic,
                              float exposure = 1.0f,
                              bool writeAlpha = false,
                              std::string* error = nullptr);

} // namespace shuttersix::capture
