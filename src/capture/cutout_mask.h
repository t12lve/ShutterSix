#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shuttersix::capture {

struct DifferentialMaskParams {
    float epsilon = 0.002f;   // Depth delta threshold for foreground detection
    int specklePasses = 1;    // 3x3 majority/median filter passes to remove 1px jitter
    int featherRadius = 1;    // Optional separable box feather radius (0 = hard binary)
    bool invert = false;      // Invert final mask polarity
};

struct CutoutMaskResult {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> alphaU8;  // 0..255 cutout mask
    std::vector<float> alphaF32;   // 0..1 cutout mask
    size_t foregroundPixels = 0;   // Count of pixels with alphaF32 >= 0.5f
};

// Computes a differential 2-frame cutout mask from depthA (entity visible)
// and depthB (entity hidden).
bool ComputeDifferentialMask(const float* depthA,
                             const float* depthB,
                             uint32_t width,
                             uint32_t height,
                             const DifferentialMaskParams& params,
                             CutoutMaskResult& out,
                             std::string* error = nullptr);

// Convenience overload matching simple parameter list.
bool ComputeDifferentialMask(const float* depthA,
                             const float* depthB,
                             uint32_t width,
                             uint32_t height,
                             float eps,
                             int featherRadius,
                             CutoutMaskResult& out,
                             std::string* error = nullptr);

// Multiplies or replaces the alpha channel of an interleaved float RGBA buffer
// with a computed mask (alphaF32).
bool ApplyMaskAlphaToRgba(float* rgba,
                          uint32_t width,
                          uint32_t height,
                          const float* alphaF32,
                          std::string* error = nullptr);

} // namespace shuttersix::capture
