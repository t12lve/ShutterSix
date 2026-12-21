#include "png_writer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <limits>

#pragma warning(push, 0)
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#pragma warning(pop)

namespace shuttersix::capture {
namespace {

void SetError(std::string* error, const std::string& msg) {
    if (error != nullptr) {
        *error = msg;
    }
}

void StbStreamWriteCallback(void* context, void* data, int size) {
    auto* stream = static_cast<std::ofstream*>(context);
    if (stream != nullptr && data != nullptr && size > 0 && stream->good()) {
        stream->write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
}

bool WritePngGeneric(const std::filesystem::path& path,
                     const uint8_t* pixels,
                     uint32_t width,
                     uint32_t height,
                     int channels,
                     std::string* error) {
    if (pixels == nullptr) {
        SetError(error, "PNG pixel buffer is null.");
        return false;
    }
    if (width == 0 || height == 0) {
        SetError(error, "PNG dimensions must be non-zero.");
        return false;
    }
    if (channels != 1 && channels != 3 && channels != 4) {
        SetError(error, "PNG writer only supports 1, 3, or 4 channels.");
        return false;
    }
    if (width > static_cast<uint32_t>(std::numeric_limits<int>::max() / channels) ||
        height > static_cast<uint32_t>(std::numeric_limits<int>::max())) {
        SetError(error, "PNG dimensions exceed stb_image_write limits.");
        return false;
    }

    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(error, "Failed to create PNG output directory: " + ec.message());
            return false;
        }
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        SetError(error, "Failed to open PNG file for writing: " + path.string());
        return false;
    }

    const int stride = static_cast<int>(width) * channels;
    const int ok = stbi_write_png_to_func(
        &StbStreamWriteCallback,
        &ofs,
        static_cast<int>(width),
        static_cast<int>(height),
        channels,
        pixels,
        stride);
    ofs.flush();

    if (ok == 0 || !ofs.good()) {
        SetError(error, "Failed to encode/write PNG file: " + path.string());
        return false;
    }
    return true;
}

float ApplyTonemapCurve(float x, TonemapMode mode) {
    if (!std::isfinite(x) || x <= 0.0f) {
        return 0.0f;
    }
    switch (mode) {
        case TonemapMode::ClampSrgb:
            return std::clamp(x, 0.0f, 1.0f);
        case TonemapMode::Reinhard:
            return x / (1.0f + x);
        case TonemapMode::AcesFilmic: {
            // Krzysztof Narkowicz ACES filmic approximation
            constexpr float a = 2.51f;
            constexpr float b = 0.03f;
            constexpr float c = 2.43f;
            constexpr float d = 0.59f;
            constexpr float e = 0.14f;
            const float num = x * (a * x + b);
            const float den = x * (c * x + d) + e;
            return std::clamp(num / den, 0.0f, 1.0f);
        }
    }
    return std::clamp(x, 0.0f, 1.0f);
}

float LinearToSrgb(float linearVal) {
    if (!std::isfinite(linearVal) || linearVal <= 0.0f) {
        return 0.0f;
    }
    const float c = std::clamp(linearVal, 0.0f, 1.0f);
    const float srgb = (c <= 0.0031308f)
        ? (c * 12.92f)
        : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    return std::clamp(srgb, 0.0f, 1.0f);
}

} // namespace

uint8_t LinearToSrgbU8(float linearVal) {
    return static_cast<uint8_t>(std::lround(LinearToSrgb(linearVal) * 255.0f));
}

bool TonemapFloatToSrgbU16Rgb(const float* rgba,
                              uint32_t width,
                              uint32_t height,
                              TonemapMode mode,
                              std::vector<uint16_t>& outRgb,
                              float exposure,
                              std::string* error) {
    if (rgba == nullptr || width == 0 || height == 0) {
        SetError(error, "Invalid buffer for 16-bit RGB TIFF quantization.");
        return false;
    }
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    outRgb.resize(count * 3);
    for (size_t i = 0; i < count; ++i) {
        for (size_t c = 0; c < 3; ++c) {
            const float v = LinearToSrgb(ApplyTonemapCurve(rgba[i * 4 + c] * exposure, mode));
            outRgb[i * 3 + c] = static_cast<uint16_t>(std::lround(v * 65535.0f));
        }
    }
    return true;
}

bool TonemapFloatToSdrU8(const float* rgba,
                         uint32_t width,
                         uint32_t height,
                         TonemapMode mode,
                         std::vector<uint8_t>& outRgba,
                         float exposure,
                         std::string* error) {
    if (rgba == nullptr) {
        SetError(error, "Tonemap input buffer is null.");
        return false;
    }
    if (width == 0 || height == 0) {
        SetError(error, "Tonemap dimensions must be non-zero.");
        return false;
    }
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float expScale = (std::isfinite(exposure) && exposure > 0.0f) ? exposure : 1.0f;

    outRgba.resize(count * 4);
    for (size_t i = 0; i < count; ++i) {
        const float r = ApplyTonemapCurve(rgba[i * 4 + 0] * expScale, mode);
        const float g = ApplyTonemapCurve(rgba[i * 4 + 1] * expScale, mode);
        const float b = ApplyTonemapCurve(rgba[i * 4 + 2] * expScale, mode);
        const float a = std::isfinite(rgba[i * 4 + 3])
            ? std::clamp(rgba[i * 4 + 3], 0.0f, 1.0f)
            : 1.0f;

        outRgba[i * 4 + 0] = LinearToSrgbU8(r);
        outRgba[i * 4 + 1] = LinearToSrgbU8(g);
        outRgba[i * 4 + 2] = LinearToSrgbU8(b);
        outRgba[i * 4 + 3] = static_cast<uint8_t>(std::lround(a * 255.0f));
    }
    return true;
}

bool WritePngGray8(const std::filesystem::path& path,
                   const uint8_t* gray,
                   uint32_t width,
                   uint32_t height,
                   std::string* error) {
    return WritePngGeneric(path, gray, width, height, 1, error);
}

bool WritePngRgb8(const std::filesystem::path& path,
                  const uint8_t* rgb,
                  uint32_t width,
                  uint32_t height,
                  std::string* error) {
    return WritePngGeneric(path, rgb, width, height, 3, error);
}

bool WritePngRgba8(const std::filesystem::path& path,
                   const uint8_t* rgba,
                   uint32_t width,
                   uint32_t height,
                   std::string* error) {
    return WritePngGeneric(path, rgba, width, height, 4, error);
}

bool WriteJpegRgb8(const std::filesystem::path& path,
                   const uint8_t* rgb,
                   uint32_t width,
                   uint32_t height,
                   int quality,
                   std::string* error) {
    if (rgb == nullptr || width == 0 || height == 0) {
        SetError(error, "Invalid JPEG pixel buffer or dimensions.");
        return false;
    }
    if (width > static_cast<uint32_t>(std::numeric_limits<int>::max() / 3) ||
        height > static_cast<uint32_t>(std::numeric_limits<int>::max())) {
        SetError(error, "JPEG dimensions exceed stb_image_write limits.");
        return false;
    }
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(error, "Failed to create JPEG output directory: " + ec.message());
            return false;
        }
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        SetError(error, "Failed to open JPEG file for writing: " + path.string());
        return false;
    }
    const int clampedQ = std::clamp(quality, 10, 100);
    const int ok = stbi_write_jpg_to_func(
        &StbStreamWriteCallback,
        &ofs,
        static_cast<int>(width),
        static_cast<int>(height),
        3,
        rgb,
        clampedQ);
    ofs.flush();
    if (ok == 0 || !ofs.good()) {
        SetError(error, "Failed to encode/write JPEG file: " + path.string());
        return false;
    }
    return true;
}

bool WritePngSdrFromFloatRgba(const std::filesystem::path& path,
                              const float* rgba,
                              uint32_t width,
                              uint32_t height,
                              TonemapMode mode,
                              float exposure,
                              bool writeAlpha,
                              std::string* error) {
    std::vector<uint8_t> sdrRgba;
    if (!TonemapFloatToSdrU8(rgba, width, height, mode, sdrRgba, exposure, error)) {
        return false;
    }
    if (writeAlpha) {
        return WritePngRgba8(path, sdrRgba.data(), width, height, error);
    }
    const size_t count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<uint8_t> sdrRgb(count * 3);
    for (size_t i = 0; i < count; ++i) {
        sdrRgb[i * 3 + 0] = sdrRgba[i * 4 + 0];
        sdrRgb[i * 3 + 1] = sdrRgba[i * 4 + 1];
        sdrRgb[i * 3 + 2] = sdrRgba[i * 4 + 2];
    }
    return WritePngRgb8(path, sdrRgb.data(), width, height, error);
}

} // namespace shuttersix::capture
