#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace shuttersix::capture {

// Self-contained baseline uncompressed TIFF 6.0 writer (little-endian).
// Supports 16-bit single-channel grayscale (BlackIsZero) and 16-bit RGB.

bool EncodeTiff16Gray(const uint16_t* pixels,
                      uint32_t width,
                      uint32_t height,
                      std::vector<uint8_t>& outBytes,
                      std::string* error = nullptr);

bool EncodeTiff16Rgb(const uint16_t* pixels,
                     uint32_t width,
                     uint32_t height,
                     std::vector<uint8_t>& outBytes,
                     std::string* error = nullptr);

bool WriteTiff16Gray(const std::filesystem::path& path,
                     const uint16_t* pixels,
                     uint32_t width,
                     uint32_t height,
                     std::string* error = nullptr);

bool WriteTiff16Rgb(const std::filesystem::path& path,
                    const uint16_t* pixels,
                    uint32_t width,
                    uint32_t height,
                    std::string* error = nullptr);

// Convenience helper: maps normalized float depth (default [0, 1]) to 16-bit grayscale TIFF.
// Non-finite values are clamped to 0.
bool WriteTiff16DepthFromFloat(const std::filesystem::path& path,
                               const float* depth,
                               uint32_t width,
                               uint32_t height,
                               float minVal = 0.0f,
                               float maxVal = 1.0f,
                               bool invert = false,
                               std::string* error = nullptr);

} // namespace shuttersix::capture
