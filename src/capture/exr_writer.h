#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace shuttersix::capture {

// IEEE-754 binary32 <-> binary16 conversion helpers.
uint16_t FloatToHalf(float value);
float HalfToFloat(uint16_t half);

// SMPTE ST.2084 (PQ / HDR10) EOTF -> linear scRGB value.
// Normalizes diffuse white (default 203 nits per ITU-R BT.2408) to 1.0f.
float PqToLinear(float pqSignal, float diffuseWhiteNits = 203.0f);

// Converts a DXGI_FORMAT_R10G10B10A2_UNORM HDR10 backbuffer (PQ-encoded)
// into linear scRGB float RGBA (4 floats per pixel).
bool ConvertHdr10R10G10A2ToLinearRgba(const uint32_t* packedPixels,
                                     uint32_t width,
                                     uint32_t height,
                                     std::vector<float>& outRgba,
                                     float diffuseWhiteNits = 203.0f,
                                     std::string* error = nullptr);

// Converts a DXGI_FORMAT_R16G16B16A16_FLOAT scRGB backbuffer
// into float32 RGBA (4 floats per pixel).
bool ConvertScRgbHalfToLinearRgba(const uint16_t* halfRgba,
                                  uint32_t width,
                                  uint32_t height,
                                  std::vector<float>& outRgba,
                                  std::string* error = nullptr);

struct ExrWriteOptions {
    bool zipCompression = true;          // true = ZIP scanline compression, false = NONE
    bool writeAlpha = true;              // Include 'A' channel (FP16)
    const float* depthChannel = nullptr; // Optional 'Z' depth channel (FP32, w*h floats)
    const float* alphaOverride = nullptr;// Optional cutout mask override for 'A' (w*h floats)
};

// Writes a linear/HDR/scRGB float RGBA buffer as a 16-bit half-float (FP16) OpenEXR
// with optional FP32 'Z' depth channel and optional 'A' cutout mask alpha.
bool WriteExrHalfRgba(const std::filesystem::path& path,
                      const float* rgba,
                      uint32_t width,
                      uint32_t height,
                      const ExrWriteOptions& options = {},
                      std::string* error = nullptr);

} // namespace shuttersix::capture
