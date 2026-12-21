#include "tiff_writer.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <limits>

namespace shuttersix::capture {
namespace {

constexpr uint16_t kTypeShort = 3;
constexpr uint16_t kTypeLong = 4;

constexpr uint16_t kTagNewSubfileType = 254;
constexpr uint16_t kTagImageWidth = 256;
constexpr uint16_t kTagImageLength = 257;
constexpr uint16_t kTagBitsPerSample = 258;
constexpr uint16_t kTagCompression = 259;
constexpr uint16_t kTagPhotometricInterpretation = 262;
constexpr uint16_t kTagStripOffsets = 273;
constexpr uint16_t kTagSamplesPerPixel = 277;
constexpr uint16_t kTagRowsPerStrip = 278;
constexpr uint16_t kTagStripByteCounts = 279;
constexpr uint16_t kTagPlanarConfiguration = 284;

constexpr uint16_t kCompressionNone = 1;
constexpr uint16_t kPhotometricBlackIsZero = 1;
constexpr uint16_t kPhotometricRgb = 2;
constexpr uint16_t kPlanarChunky = 1;

void SetError(std::string* error, const std::string& msg) {
    if (error != nullptr) {
        *error = msg;
    }
}

void AppendU16LE(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void AppendU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void AppendIfdEntry(std::vector<uint8_t>& buf,
                    uint16_t tag,
                    uint16_t type,
                    uint32_t count,
                    uint32_t valueOrOffset) {
    AppendU16LE(buf, tag);
    AppendU16LE(buf, type);
    AppendU32LE(buf, count);
    AppendU32LE(buf, valueOrOffset);
}

bool ComputeCheckedByteCount(uint32_t width,
                             uint32_t height,
                             uint32_t samplesPerPixel,
                             size_t& outPixelCount,
                             uint32_t& outByteCount,
                             std::string* error) {
    if (width == 0 || height == 0) {
        SetError(error, "TIFF dimensions must be non-zero.");
        return false;
    }
    const uint64_t pixels64 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (pixels64 > static_cast<uint64_t>(std::numeric_limits<size_t>::max()) / samplesPerPixel) {
        SetError(error, "TIFF pixel count overflows size_t.");
        return false;
    }
    const uint64_t samples64 = pixels64 * samplesPerPixel;
    const uint64_t bytes64 = samples64 * sizeof(uint16_t);
    if (bytes64 > std::numeric_limits<uint32_t>::max()) {
        SetError(error, "TIFF payload exceeds 32-bit baseline TIFF limit (4 GiB).");
        return false;
    }
    outPixelCount = static_cast<size_t>(samples64);
    outByteCount = static_cast<uint32_t>(bytes64);
    return true;
}

bool EncodeTiff16(const uint16_t* pixels,
                  uint32_t width,
                  uint32_t height,
                  uint16_t samplesPerPixel,
                  uint16_t photometric,
                  std::vector<uint8_t>& outBytes,
                  std::string* error) {
    if (pixels == nullptr) {
        SetError(error, "TIFF pixel buffer is null.");
        return false;
    }
    if (samplesPerPixel != 1 && samplesPerPixel != 3) {
        SetError(error, "TIFF writer only supports 1 (grayscale) or 3 (RGB) samples per pixel.");
        return false;
    }

    size_t sampleCount = 0;
    uint32_t stripBytes = 0;
    if (!ComputeCheckedByteCount(width, height, samplesPerPixel, sampleCount, stripBytes, error)) {
        return false;
    }

    constexpr uint16_t kNumEntries = 11;
    constexpr uint32_t kIfdOffset = 8;
    constexpr uint32_t kIfdSize = 2 + kNumEntries * 12 + 4; // 138 bytes
    constexpr uint32_t kExtraOffset = kIfdOffset + kIfdSize; // 146 bytes
    const uint32_t bpsExtraBytes = (samplesPerPixel == 3) ? 6u : 0u;
    const uint32_t pixelOffsetRaw = kExtraOffset + bpsExtraBytes;
    // Align pixel data to 2 bytes (146 and 152 are already even, keep safe for future changes).
    const uint32_t pixelOffset = (pixelOffsetRaw + 1u) & ~1u;

    if (static_cast<uint64_t>(pixelOffset) + static_cast<uint64_t>(stripBytes) >
        std::numeric_limits<uint32_t>::max()) {
        SetError(error, "TIFF total file size exceeds 32-bit baseline TIFF limit.");
        return false;
    }

    outBytes.clear();
    outBytes.reserve(static_cast<size_t>(pixelOffset) + static_cast<size_t>(stripBytes));

    // 8-byte little-endian TIFF header
    outBytes.push_back('I');
    outBytes.push_back('I');
    AppendU16LE(outBytes, 42);
    AppendU32LE(outBytes, kIfdOffset);

    // IFD entries strictly sorted by ascending tag ID per TIFF 6.0 spec.
    AppendU16LE(outBytes, kNumEntries);
    AppendIfdEntry(outBytes, kTagNewSubfileType, kTypeLong, 1, 0);
    AppendIfdEntry(outBytes, kTagImageWidth, kTypeLong, 1, width);
    AppendIfdEntry(outBytes, kTagImageLength, kTypeLong, 1, height);
    if (samplesPerPixel == 1) {
        AppendIfdEntry(outBytes, kTagBitsPerSample, kTypeShort, 1, 16);
    } else {
        AppendIfdEntry(outBytes, kTagBitsPerSample, kTypeShort, 3, kExtraOffset);
    }
    AppendIfdEntry(outBytes, kTagCompression, kTypeShort, 1, kCompressionNone);
    AppendIfdEntry(outBytes, kTagPhotometricInterpretation, kTypeShort, 1, photometric);
    AppendIfdEntry(outBytes, kTagStripOffsets, kTypeLong, 1, pixelOffset);
    AppendIfdEntry(outBytes, kTagSamplesPerPixel, kTypeShort, 1, samplesPerPixel);
    AppendIfdEntry(outBytes, kTagRowsPerStrip, kTypeLong, 1, height);
    AppendIfdEntry(outBytes, kTagStripByteCounts, kTypeLong, 1, stripBytes);
    AppendIfdEntry(outBytes, kTagPlanarConfiguration, kTypeShort, 1, kPlanarChunky);
    AppendU32LE(outBytes, 0); // Next IFD offset = 0

    if (samplesPerPixel == 3) {
        AppendU16LE(outBytes, 16);
        AppendU16LE(outBytes, 16);
        AppendU16LE(outBytes, 16);
    }

    while (outBytes.size() < pixelOffset) {
        outBytes.push_back(0);
    }

    const size_t dataStart = outBytes.size();
    outBytes.resize(dataStart + stripBytes);
    // Target platform is Windows x64 (little-endian), copy directly.
    std::memcpy(outBytes.data() + dataStart, pixels, stripBytes);
    return true;
}

bool WriteBytesToFile(const std::filesystem::path& path,
                      const std::vector<uint8_t>& bytes,
                      std::string* error) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(error, "Failed to create TIFF output directory: " + ec.message());
            return false;
        }
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        SetError(error, "Failed to open TIFF file for writing: " + path.string());
        return false;
    }

    ofs.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    ofs.flush();
    if (!ofs.good()) {
        SetError(error, "Failed to write TIFF file data: " + path.string());
        return false;
    }
    return true;
}

} // namespace

bool EncodeTiff16Gray(const uint16_t* pixels,
                      uint32_t width,
                      uint32_t height,
                      std::vector<uint8_t>& outBytes,
                      std::string* error) {
    return EncodeTiff16(pixels, width, height, 1, kPhotometricBlackIsZero, outBytes, error);
}

bool EncodeTiff16Rgb(const uint16_t* pixels,
                     uint32_t width,
                     uint32_t height,
                     std::vector<uint8_t>& outBytes,
                     std::string* error) {
    return EncodeTiff16(pixels, width, height, 3, kPhotometricRgb, outBytes, error);
}

bool WriteTiff16Gray(const std::filesystem::path& path,
                     const uint16_t* pixels,
                     uint32_t width,
                     uint32_t height,
                     std::string* error) {
    std::vector<uint8_t> bytes;
    if (!EncodeTiff16Gray(pixels, width, height, bytes, error)) {
        return false;
    }
    return WriteBytesToFile(path, bytes, error);
}

bool WriteTiff16Rgb(const std::filesystem::path& path,
                    const uint16_t* pixels,
                    uint32_t width,
                    uint32_t height,
                    std::string* error) {
    std::vector<uint8_t> bytes;
    if (!EncodeTiff16Rgb(pixels, width, height, bytes, error)) {
        return false;
    }
    return WriteBytesToFile(path, bytes, error);
}

bool WriteTiff16DepthFromFloat(const std::filesystem::path& path,
                               const float* depth,
                               uint32_t width,
                               uint32_t height,
                               float minVal,
                               float maxVal,
                               bool invert,
                               std::string* error) {
    if (depth == nullptr) {
        SetError(error, "Depth buffer is null.");
        return false;
    }
    size_t sampleCount = 0;
    uint32_t stripBytes = 0;
    if (!ComputeCheckedByteCount(width, height, 1, sampleCount, stripBytes, error)) {
        return false;
    }

    const float span = maxVal - minVal;
    const float invSpan = (std::fabs(span) > 1e-12f) ? (1.0f / span) : 0.0f;

    std::vector<uint16_t> quantized(sampleCount);
    for (size_t i = 0; i < sampleCount; ++i) {
        const float d = depth[i];
        float norm = 0.0f;
        if (std::isfinite(d) && invSpan != 0.0f) {
            norm = (d - minVal) * invSpan;
            norm = std::clamp(norm, 0.0f, 1.0f);
        }
        if (invert) {
            norm = 1.0f - norm;
        }
        quantized[i] = static_cast<uint16_t>(std::lround(norm * 65535.0f));
    }

    return WriteTiff16Gray(path, quantized.data(), width, height, error);
}

} // namespace shuttersix::capture
