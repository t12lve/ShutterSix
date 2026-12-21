#include "exr_writer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>

#pragma warning(push, 0)
#pragma warning(disable: 4702)
#ifndef TINYEXR_USE_MINIZ
#define TINYEXR_USE_MINIZ 1
#endif
#define TINYEXR_IMPLEMENTATION
#include <tinyexr.h>
#pragma warning(pop)

namespace shuttersix::capture {
namespace {

void SetError(std::string* error, const std::string& msg) {
    if (error != nullptr) {
        *error = msg;
    }
}

bool ValidateDimensions(uint32_t width, uint32_t height, size_t& outCount, std::string* error) {
    if (width == 0 || height == 0) {
        SetError(error, "EXR dimensions must be non-zero.");
        return false;
    }
    const uint64_t count64 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (count64 > static_cast<uint64_t>(std::numeric_limits<int>::max())) {
        SetError(error, "EXR pixel count exceeds supported int range.");
        return false;
    }
    outCount = static_cast<size_t>(count64);
    return true;
}

void CopyChannelName(char dst[256], const char* name) {
    std::memset(dst, 0, 256);
    if (name != nullptr) {
        const size_t len = std::min<size_t>(std::strlen(name), 255);
        std::memcpy(dst, name, len);
    }
}

} // namespace

uint16_t FloatToHalf(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));

    const uint32_t sign = (bits >> 16) & 0x8000u;
    int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = bits & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) {
            // Underflow to signed zero
            return static_cast<uint16_t>(sign);
        }
        // Subnormal half-float with round-to-nearest-even
        mant |= 0x00800000u;
        const uint32_t shift = static_cast<uint32_t>(14 - exp);
        const uint32_t roundBit = 1u << (shift - 1u);
        const uint32_t stickyMask = roundBit - 1u;
        uint32_t halfMant = mant >> shift;
        if (((mant & roundBit) != 0u) && (((mant & stickyMask) != 0u) || ((halfMant & 1u) != 0u))) {
            ++halfMant;
        }
        return static_cast<uint16_t>(sign | halfMant);
    }

    if (exp >= 31) {
        if ((bits & 0x7FFFFFFFu) > 0x7F800000u) {
            // Preserve quiet NaN
            return static_cast<uint16_t>(sign | 0x7C00u | 0x0200u);
        }
        // Overflow / Inf
        return static_cast<uint16_t>(sign | 0x7C00u);
    }

    // Normal half-float with round-to-nearest-even
    uint32_t halfMant = mant >> 13;
    const uint32_t rem = mant & 0x1FFFu;
    if (rem > 0x1000u || (rem == 0x1000u && (halfMant & 1u) != 0u)) {
        ++halfMant;
        if (halfMant == 0x0400u) {
            halfMant = 0;
            ++exp;
            if (exp >= 31) {
                return static_cast<uint16_t>(sign | 0x7C00u);
            }
        }
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | halfMant);
}

float HalfToFloat(uint16_t half) {
    const uint32_t sign = (static_cast<uint32_t>(half) & 0x8000u) << 16;
    uint32_t exp = (static_cast<uint32_t>(half) >> 10) & 0x1Fu;
    uint32_t mant = static_cast<uint32_t>(half) & 0x03FFu;

    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            // Normalize subnormal
            exp = 1;
            while ((mant & 0x0400u) == 0u) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
        }
    } else if (exp == 31) {
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
    }

    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

float PqToLinear(float pqSignal, float diffuseWhiteNits) {
    // SMPTE ST.2084 constants
    constexpr float m1 = 2610.0f / 16384.0f;
    constexpr float m2 = (2523.0f / 4096.0f) * 128.0f;
    constexpr float c1 = 3424.0f / 4096.0f;
    constexpr float c2 = (2413.0f / 4096.0f) * 32.0f;
    constexpr float c3 = (2392.0f / 4096.0f) * 32.0f;
    constexpr float kMaxNits = 10000.0f;

    const float v = std::clamp(pqSignal, 0.0f, 1.0f);
    if (v <= 0.0f) {
        return 0.0f;
    }
    const float vp = std::pow(v, 1.0f / m2);
    const float num = std::max(vp - c1, 0.0f);
    const float den = c2 - c3 * vp;
    if (den <= 0.0f) {
        return (diffuseWhiteNits > 0.0f) ? (kMaxNits / diffuseWhiteNits) : kMaxNits;
    }
    const float linear01 = std::pow(num / den, 1.0f / m1);
    const float nits = linear01 * kMaxNits;
    const float white = (diffuseWhiteNits > 1e-3f) ? diffuseWhiteNits : 203.0f;
    return nits / white;
}

bool ConvertHdr10R10G10A2ToLinearRgba(const uint32_t* packedPixels,
                                     uint32_t width,
                                     uint32_t height,
                                     std::vector<float>& outRgba,
                                     float diffuseWhiteNits,
                                     std::string* error) {
    if (packedPixels == nullptr) {
        SetError(error, "HDR10 input buffer is null.");
        return false;
    }
    size_t count = 0;
    if (!ValidateDimensions(width, height, count, error)) {
        return false;
    }

    outRgba.resize(count * 4);
    constexpr float kInv1023 = 1.0f / 1023.0f;
    constexpr float kInv3 = 1.0f / 3.0f;

    for (size_t i = 0; i < count; ++i) {
        const uint32_t p = packedPixels[i];
        const float rPq = static_cast<float>(p & 0x3FFu) * kInv1023;
        const float gPq = static_cast<float>((p >> 10) & 0x3FFu) * kInv1023;
        const float bPq = static_cast<float>((p >> 20) & 0x3FFu) * kInv1023;
        const float a = static_cast<float>((p >> 30) & 0x3u) * kInv3;

        outRgba[i * 4 + 0] = PqToLinear(rPq, diffuseWhiteNits);
        outRgba[i * 4 + 1] = PqToLinear(gPq, diffuseWhiteNits);
        outRgba[i * 4 + 2] = PqToLinear(bPq, diffuseWhiteNits);
        outRgba[i * 4 + 3] = a;
    }
    return true;
}

bool ConvertScRgbHalfToLinearRgba(const uint16_t* halfRgba,
                                  uint32_t width,
                                  uint32_t height,
                                  std::vector<float>& outRgba,
                                  std::string* error) {
    if (halfRgba == nullptr) {
        SetError(error, "scRGB half-float input buffer is null.");
        return false;
    }
    size_t count = 0;
    if (!ValidateDimensions(width, height, count, error)) {
        return false;
    }

    outRgba.resize(count * 4);
    const size_t total = count * 4;
    for (size_t i = 0; i < total; ++i) {
        outRgba[i] = HalfToFloat(halfRgba[i]);
    }
    return true;
}

bool WriteExrHalfRgba(const std::filesystem::path& path,
                      const float* rgba,
                      uint32_t width,
                      uint32_t height,
                      const ExrWriteOptions& options,
                      std::string* error) {
    if (rgba == nullptr) {
        SetError(error, "EXR RGBA buffer is null.");
        return false;
    }
    size_t count = 0;
    if (!ValidateDimensions(width, height, count, error)) {
        return false;
    }

    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(error, "Failed to create EXR output directory: " + ec.message());
            return false;
        }
    }

    const bool hasAlpha = options.writeAlpha || (options.alphaOverride != nullptr);
    const bool hasDepth = (options.depthChannel != nullptr);

    // Channel order in OpenEXR MUST be strictly alphabetical: A, B, G, R, Z.
    std::vector<uint16_t> chR(count);
    std::vector<uint16_t> chG(count);
    std::vector<uint16_t> chB(count);
    std::vector<uint16_t> chA;
    std::vector<float> chZ;

    if (hasAlpha) {
        chA.resize(count);
    }
    if (hasDepth) {
        chZ.resize(count);
    }

    for (size_t i = 0; i < count; ++i) {
        chR[i] = FloatToHalf(rgba[i * 4 + 0]);
        chG[i] = FloatToHalf(rgba[i * 4 + 1]);
        chB[i] = FloatToHalf(rgba[i * 4 + 2]);
        if (hasAlpha) {
            const float a = (options.alphaOverride != nullptr)
                ? std::clamp(options.alphaOverride[i], 0.0f, 1.0f)
                : rgba[i * 4 + 3];
            chA[i] = FloatToHalf(a);
        }
        if (hasDepth) {
            chZ[i] = std::isfinite(options.depthChannel[i]) ? options.depthChannel[i] : 0.0f;
        }
    }

    EXRHeader header;
    InitEXRHeader(&header);
    EXRImage image;
    InitEXRImage(&image);

    std::vector<unsigned char*> imagePtrs;
    std::vector<EXRChannelInfo> channels;
    std::vector<int> pixelTypes;
    std::vector<int> requestedPixelTypes;

    auto pushHalfChannel = [&](const char* name, std::vector<uint16_t>& buf) {
        EXRChannelInfo info{};
        CopyChannelName(info.name, name);
        channels.push_back(info);
        pixelTypes.push_back(TINYEXR_PIXELTYPE_HALF);
        requestedPixelTypes.push_back(TINYEXR_PIXELTYPE_HALF);
        imagePtrs.push_back(reinterpret_cast<unsigned char*>(buf.data()));
    };

    if (hasAlpha) {
        pushHalfChannel("A", chA);
    }
    pushHalfChannel("B", chB);
    pushHalfChannel("G", chG);
    pushHalfChannel("R", chR);
    if (hasDepth) {
        EXRChannelInfo info{};
        CopyChannelName(info.name, "Z");
        channels.push_back(info);
        pixelTypes.push_back(TINYEXR_PIXELTYPE_FLOAT);
        requestedPixelTypes.push_back(TINYEXR_PIXELTYPE_FLOAT);
        imagePtrs.push_back(reinterpret_cast<unsigned char*>(chZ.data()));
    }

    const int numChannels = static_cast<int>(channels.size());
    header.num_channels = numChannels;
    header.channels = channels.data();
    header.pixel_types = pixelTypes.data();
    header.requested_pixel_types = requestedPixelTypes.data();
    header.compression_type = options.zipCompression
        ? TINYEXR_COMPRESSIONTYPE_ZIP
        : TINYEXR_COMPRESSIONTYPE_NONE;

    image.num_channels = numChannels;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.images = imagePtrs.data();

    unsigned char* mem = nullptr;
    const char* errMsg = nullptr;
    const size_t bytesWritten = SaveEXRImageToMemory(&image, &header, &mem, &errMsg);

    if (bytesWritten == 0 || mem == nullptr) {
        std::string msg = "tinyexr failed to encode EXR";
        if (errMsg != nullptr) {
            msg += ": ";
            msg += errMsg;
            FreeEXRErrorMessage(errMsg);
        }
        SetError(error, msg);
        return false;
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    bool ok = false;
    if (!ofs.is_open()) {
        SetError(error, "Failed to open EXR file for writing: " + path.string());
    } else {
        ofs.write(reinterpret_cast<const char*>(mem), static_cast<std::streamsize>(bytesWritten));
        ofs.flush();
        if (!ofs.good()) {
            SetError(error, "Failed to write EXR data: " + path.string());
        } else {
            ok = true;
        }
    }

    std::free(mem);
    return ok;
}

} // namespace shuttersix::capture
