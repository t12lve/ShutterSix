#include "cutout_mask.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace shuttersix::capture {
namespace {

void SetError(std::string* error, const std::string& msg) {
    if (error != nullptr) {
        *error = msg;
    }
}

void ApplyMajority3x3Pass(const std::vector<uint8_t>& src,
                          std::vector<uint8_t>& dst,
                          uint32_t width,
                          uint32_t height) {
    dst.resize(src.size());
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            int votes = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                const int sy = std::clamp(static_cast<int>(y) + dy, 0, static_cast<int>(height) - 1);
                const size_t row = static_cast<size_t>(sy) * width;
                for (int dx = -1; dx <= 1; ++dx) {
                    const int sx = std::clamp(static_cast<int>(x) + dx, 0, static_cast<int>(width) - 1);
                    votes += (src[row + static_cast<size_t>(sx)] != 0) ? 1 : 0;
                }
            }
            dst[static_cast<size_t>(y) * width + x] = (votes >= 5) ? 1u : 0u;
        }
    }
}

void SeparableBoxFeather(const std::vector<float>& src,
                         std::vector<float>& tmp,
                         std::vector<float>& dst,
                         uint32_t width,
                         uint32_t height,
                         int radius) {
    const size_t count = src.size();
    tmp.resize(count);
    dst.resize(count);

    const float norm = 1.0f / static_cast<float>(2 * radius + 1);

    // Horizontal pass
    for (uint32_t y = 0; y < height; ++y) {
        const size_t row = static_cast<size_t>(y) * width;
        for (uint32_t x = 0; x < width; ++x) {
            float acc = 0.0f;
            for (int dx = -radius; dx <= radius; ++dx) {
                const int sx = std::clamp(static_cast<int>(x) + dx, 0, static_cast<int>(width) - 1);
                acc += src[row + static_cast<size_t>(sx)];
            }
            tmp[row + x] = acc * norm;
        }
    }

    // Vertical pass
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            float acc = 0.0f;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int sy = std::clamp(static_cast<int>(y) + dy, 0, static_cast<int>(height) - 1);
                acc += tmp[static_cast<size_t>(sy) * width + x];
            }
            dst[static_cast<size_t>(y) * width + x] = std::clamp(acc * norm, 0.0f, 1.0f);
        }
    }
}

} // namespace

bool ComputeDifferentialMask(const float* depthA,
                             const float* depthB,
                             uint32_t width,
                             uint32_t height,
                             const DifferentialMaskParams& params,
                             CutoutMaskResult& out,
                             std::string* error) {
    if (depthA == nullptr || depthB == nullptr) {
        SetError(error, "Differential mask depth buffers must not be null.");
        return false;
    }
    if (width == 0 || height == 0) {
        SetError(error, "Differential mask dimensions must be non-zero.");
        return false;
    }
    const uint64_t count64 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (count64 > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
        SetError(error, "Differential mask pixel count overflows size_t.");
        return false;
    }
    const size_t count = static_cast<size_t>(count64);
    const float eps = std::max(0.0f, params.epsilon);

    // 1. Raw difference threshold.
    std::vector<uint8_t> binaryA(count, 0);
    for (size_t i = 0; i < count; ++i) {
        const float a = depthA[i];
        const float b = depthB[i];
        const bool finA = std::isfinite(a);
        const bool finB = std::isfinite(b);
        bool diff = false;
        if (finA && finB) {
            diff = (b - a) > std::max(eps, params.relative * b);
        } else {
            diff = finA && !finB;
        }
        binaryA[i] = diff ? 1u : 0u;
    }

    // 2. Morphological 3x3 median/majority speckle cleanup.
    const int passes = std::clamp(params.specklePasses, 0, 8);
    if (passes > 0) {
        std::vector<uint8_t> binaryB;
        for (int p = 0; p < passes; ++p) {
            ApplyMajority3x3Pass(binaryA, binaryB, width, height);
            binaryA.swap(binaryB);
        }
    }

    // 3. Convert to float [0, 1] and apply optional edge feathering.
    std::vector<float> floatMask(count);
    for (size_t i = 0; i < count; ++i) {
        floatMask[i] = (binaryA[i] != 0) ? 1.0f : 0.0f;
    }

    const int radius = std::clamp(params.featherRadius, 0, 16);
    if (radius > 0) {
        std::vector<float> tmp;
        std::vector<float> smoothed;
        SeparableBoxFeather(floatMask, tmp, smoothed, width, height, radius);
        floatMask.swap(smoothed);
    }

    out.width = width;
    out.height = height;
    out.alphaF32.resize(count);
    out.alphaU8.resize(count);
    out.foregroundPixels = 0;

    for (size_t i = 0; i < count; ++i) {
        float v = std::clamp(floatMask[i], 0.0f, 1.0f);
        if (params.invert) {
            v = 1.0f - v;
        }
        out.alphaF32[i] = v;
        out.alphaU8[i] = static_cast<uint8_t>(std::lround(v * 255.0f));
        if (v >= 0.5f) {
            ++out.foregroundPixels;
        }
    }

    return true;
}

bool ComputeDifferentialMask(const float* depthA,
                             const float* depthB,
                             uint32_t width,
                             uint32_t height,
                             float eps,
                             int featherRadius,
                             CutoutMaskResult& out,
                             std::string* error) {
    DifferentialMaskParams params;
    params.epsilon = eps;
    params.specklePasses = 1;
    params.featherRadius = featherRadius;
    params.invert = false;
    return ComputeDifferentialMask(depthA, depthB, width, height, params, out, error);
}

bool ApplyMaskAlphaToRgba(float* rgba,
                          uint32_t width,
                          uint32_t height,
                          const float* alphaF32,
                          std::string* error) {
    if (rgba == nullptr || alphaF32 == nullptr) {
        SetError(error, "ApplyMaskAlphaToRgba buffers must not be null.");
        return false;
    }
    if (width == 0 || height == 0) {
        SetError(error, "ApplyMaskAlphaToRgba dimensions must be non-zero.");
        return false;
    }
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < count; ++i) {
        rgba[i * 4 + 3] = std::clamp(alphaF32[i], 0.0f, 1.0f);
    }
    return true;
}

} // namespace shuttersix::capture
