#include "cube_lut.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace shuttersix::lut {

namespace {

std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty()) {
        const char ch = sv.front();
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            sv.remove_prefix(1);
        } else {
            break;
        }
    }
    while (!sv.empty()) {
        const char ch = sv.back();
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            sv.remove_suffix(1);
        } else {
            break;
        }
    }
    return sv;
}

std::string_view StripInlineComment(std::string_view line) noexcept {
    bool inQuotes = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"') {
            inQuotes = !inQuotes;
        } else if (line[i] == '#' && !inQuotes) {
            return line.substr(0, i);
        }
    }
    return line;
}

bool ParseFloatToken(std::string_view token, float& outValue) noexcept {
    if (token.empty()) {
        return false;
    }
    // Copy to null-terminated scratch buffer for locale-independent strtof/from_chars portability.
    char buf[64];
    if (token.size() >= sizeof(buf)) {
        return false;
    }
    std::memcpy(buf, token.data(), token.size());
    buf[token.size()] = '\0';

    float parsed = 0.0f;
    const auto [ptr, ec] = std::from_chars(buf, buf + token.size(), parsed);
    if (ec != std::errc{} || ptr != buf + token.size() || !std::isfinite(parsed)) {
        return false;
    }
    outValue = parsed;
    return true;
}

bool ParseIntToken(std::string_view token, int& outValue) noexcept {
    if (token.empty()) {
        return false;
    }
    int parsed = 0;
    const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), parsed);
    if (ec != std::errc{} || ptr != token.data() + token.size()) {
        return false;
    }
    outValue = parsed;
    return true;
}

std::vector<std::string_view> SplitWhitespace(std::string_view sv) {
    std::vector<std::string_view> tokens;
    std::size_t i = 0;
    while (i < sv.size()) {
        while (i < sv.size() && (sv[i] == ' ' || sv[i] == '\t' || sv[i] == '\r')) {
            ++i;
        }
        if (i >= sv.size()) {
            break;
        }
        const std::size_t start = i;
        while (i < sv.size() && sv[i] != ' ' && sv[i] != '\t' && sv[i] != '\r') {
            ++i;
        }
        tokens.push_back(sv.substr(start, i - start));
    }
    return tokens;
}

std::string UnquoteTitle(std::string_view raw) {
    raw = TrimAscii(raw);
    if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
        raw.remove_prefix(1);
        raw.remove_suffix(1);
    }
    return std::string(raw);
}

std::uint8_t FloatToUNorm8(float v) noexcept {
    const float clamped = std::clamp(v, 0.0f, 1.0f);
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0f));
}

ParseResult MakeError(int line, std::string msg) {
    ParseResult r;
    r.ok = false;
    r.errorLine = line;
    r.error = std::move(msg);
    return r;
}

std::pair<std::string, int> PeekCubeHeader(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return {{}, 0};
    }
    std::string title;
    int size = 0;
    std::string line;
    int scanned = 0;
    while (std::getline(in, line) && scanned < 64) {
        ++scanned;
        std::string_view sv = TrimAscii(StripInlineComment(line));
        if (sv.empty()) {
            continue;
        }
        if (sv.starts_with("TITLE")) {
            sv.remove_prefix(5);
            title = UnquoteTitle(sv);
        } else if (sv.starts_with("LUT_3D_SIZE")) {
            const auto toks = SplitWhitespace(sv);
            if (toks.size() == 2) {
                int n = 0;
                if (ParseIntToken(toks[1], n) && n >= kMinCubeSize && n <= kMaxCubeSize) {
                    size = n;
                }
            }
            if (!title.empty() && size > 0) {
                break;
            }
        }
    }
    return {title, size};
}

} // namespace

std::uint16_t FloatToHalf(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));

    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    std::uint32_t exp = (bits >> 23) & 0xFFu;
    std::uint32_t mant = bits & 0x007FFFFFu;

    if (exp == 0xFFu) {
        // Inf or NaN
        return static_cast<std::uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    }

    const int newExp = static_cast<int>(exp) - 127 + 15;
    if (newExp >= 31) {
        // Overflow to Inf
        return static_cast<std::uint16_t>(sign | 0x7C00u);
    }
    if (newExp <= 0) {
        if (newExp < -10) {
            return static_cast<std::uint16_t>(sign);
        }
        // Subnormal
        mant |= 0x00800000u;
        const int shift = 14 - newExp;
        const std::uint32_t rounded = (mant + (1u << (shift - 1))) >> shift;
        return static_cast<std::uint16_t>(sign | rounded);
    }

    // Normal number with round-to-nearest-even-ish rounding
    std::uint32_t halfMant = mant >> 13;
    const std::uint32_t rem = mant & 0x1FFFu;
    std::uint32_t outExp = static_cast<std::uint32_t>(newExp);
    if (rem > 0x1000u || (rem == 0x1000u && (halfMant & 1u))) {
        ++halfMant;
        if (halfMant >= 0x400u) {
            halfMant = 0;
            ++outExp;
            if (outExp >= 31u) {
                return static_cast<std::uint16_t>(sign | 0x7C00u);
            }
        }
    }
    return static_cast<std::uint16_t>(sign | (outExp << 10) | halfMant);
}

bool CubeLut3D::IsValid() const noexcept {
    if (size < kMinCubeSize || size > kMaxCubeSize) {
        return false;
    }
    const std::size_t expected = EntryCount() * 3u;
    if (data.size() != expected) {
        return false;
    }
    for (int i = 0; i < 3; ++i) {
        if (!(domainMax[static_cast<std::size_t>(i)] > domainMin[static_cast<std::size_t>(i)])) {
            return false;
        }
    }
    return true;
}

std::size_t CubeLut3D::EntryCount() const noexcept {
    if (size <= 0) {
        return 0;
    }
    const auto n = static_cast<std::size_t>(size);
    return n * n * n;
}

void CubeLut3D::SetEntry(int r, int g, int b, float outR, float outG, float outB) {
    const std::size_t n = static_cast<std::size_t>(size);
    const std::size_t idx = ((static_cast<std::size_t>(b) * n + static_cast<std::size_t>(g)) * n +
                             static_cast<std::size_t>(r)) *
                            3u;
    data[idx + 0] = outR;
    data[idx + 1] = outG;
    data[idx + 2] = outB;
}

std::array<float, 3> CubeLut3D::GetEntry(int r, int g, int b) const {
    const int maxIdx = size - 1;
    const int rc = std::clamp(r, 0, maxIdx);
    const int gc = std::clamp(g, 0, maxIdx);
    const int bc = std::clamp(b, 0, maxIdx);
    const std::size_t n = static_cast<std::size_t>(size);
    const std::size_t idx = ((static_cast<std::size_t>(bc) * n + static_cast<std::size_t>(gc)) * n +
                             static_cast<std::size_t>(rc)) *
                            3u;
    return {data[idx + 0], data[idx + 1], data[idx + 2]};
}

std::array<float, 3> CubeLut3D::SampleTrilinear(float r, float g, float b) const noexcept {
    if (!IsValid()) {
        return {r, g, b};
    }

    const auto normAxis = [](float v, float lo, float hi) noexcept -> float {
        return std::clamp((v - lo) / (hi - lo), 0.0f, 1.0f);
    };

    const float scale = static_cast<float>(size - 1);
    const float rf = normAxis(r, domainMin[0], domainMax[0]) * scale;
    const float gf = normAxis(g, domainMin[1], domainMax[1]) * scale;
    const float bf = normAxis(b, domainMin[2], domainMax[2]) * scale;

    const int r0 = static_cast<int>(std::floor(rf));
    const int g0 = static_cast<int>(std::floor(gf));
    const int b0 = static_cast<int>(std::floor(bf));
    const int r1 = std::min(r0 + 1, size - 1);
    const int g1 = std::min(g0 + 1, size - 1);
    const int b1 = std::min(b0 + 1, size - 1);

    const float rt = rf - static_cast<float>(r0);
    const float gt = gf - static_cast<float>(g0);
    const float bt = bf - static_cast<float>(b0);

    const std::size_t n = static_cast<std::size_t>(size);
    const auto fetch = [&](int ri, int gi, int bi) noexcept -> std::array<float, 3> {
        const std::size_t idx =
            ((static_cast<std::size_t>(bi) * n + static_cast<std::size_t>(gi)) * n +
             static_cast<std::size_t>(ri)) *
            3u;
        return {data[idx + 0], data[idx + 1], data[idx + 2]};
    };

    const auto lerp3 = [](const std::array<float, 3>& a,
                          const std::array<float, 3>& bVec,
                          float t) noexcept -> std::array<float, 3> {
        return {
            a[0] + (bVec[0] - a[0]) * t,
            a[1] + (bVec[1] - a[1]) * t,
            a[2] + (bVec[2] - a[2]) * t,
        };
    };

    const auto c000 = fetch(r0, g0, b0);
    const auto c100 = fetch(r1, g0, b0);
    const auto c010 = fetch(r0, g1, b0);
    const auto c110 = fetch(r1, g1, b0);
    const auto c001 = fetch(r0, g0, b1);
    const auto c101 = fetch(r1, g0, b1);
    const auto c011 = fetch(r0, g1, b1);
    const auto c111 = fetch(r1, g1, b1);

    const auto c00 = lerp3(c000, c100, rt);
    const auto c10 = lerp3(c010, c110, rt);
    const auto c01 = lerp3(c001, c101, rt);
    const auto c11 = lerp3(c011, c111, rt);

    const auto c0 = lerp3(c00, c10, gt);
    const auto c1 = lerp3(c01, c11, gt);
    return lerp3(c0, c1, bt);
}

std::vector<std::uint8_t> CubeLut3D::PackTo2DStripRGBA8(int dstWidth, int dstHeight) const {
    if (!IsValid()) {
        return {};
    }
    const int minW = size * size;
    const int minH = size;
    const int w = (dstWidth == 0) ? minW : dstWidth;
    const int h = (dstHeight == 0) ? minH : dstHeight;
    if (w < minW || h < minH) {
        return {};
    }

    std::vector<std::uint8_t> out(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
    const std::size_t n = static_cast<std::size_t>(size);
    const std::size_t wSz = static_cast<std::size_t>(w);

    for (int b = 0; b < size; ++b) {
        for (int g = 0; g < size; ++g) {
            const std::size_t rowOffset = static_cast<std::size_t>(g) * wSz;
            for (int r = 0; r < size; ++r) {
                const std::size_t srcIdx =
                    ((static_cast<std::size_t>(b) * n + static_cast<std::size_t>(g)) * n +
                     static_cast<std::size_t>(r)) *
                    3u;
                const std::size_t dstX =
                    static_cast<std::size_t>(b) * n + static_cast<std::size_t>(r);
                const std::size_t dstIdx = (rowOffset + dstX) * 4u;

                out[dstIdx + 0] = FloatToUNorm8(data[srcIdx + 0]);
                out[dstIdx + 1] = FloatToUNorm8(data[srcIdx + 1]);
                out[dstIdx + 2] = FloatToUNorm8(data[srcIdx + 2]);
                out[dstIdx + 3] = 255u;
            }
        }
    }
    return out;
}

std::vector<std::uint16_t> CubeLut3D::PackTo2DStripRGBA16F(int dstWidth, int dstHeight) const {
    if (!IsValid()) {
        return {};
    }
    const int minW = size * size;
    const int minH = size;
    const int w = (dstWidth == 0) ? minW : dstWidth;
    const int h = (dstHeight == 0) ? minH : dstHeight;
    if (w < minW || h < minH) {
        return {};
    }

    const std::uint16_t oneHalf = FloatToHalf(1.0f);
    std::vector<std::uint16_t> out(
        static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, 0);
    const std::size_t n = static_cast<std::size_t>(size);
    const std::size_t wSz = static_cast<std::size_t>(w);

    for (int b = 0; b < size; ++b) {
        for (int g = 0; g < size; ++g) {
            const std::size_t rowOffset = static_cast<std::size_t>(g) * wSz;
            for (int r = 0; r < size; ++r) {
                const std::size_t srcIdx =
                    ((static_cast<std::size_t>(b) * n + static_cast<std::size_t>(g)) * n +
                     static_cast<std::size_t>(r)) *
                    3u;
                const std::size_t dstX =
                    static_cast<std::size_t>(b) * n + static_cast<std::size_t>(r);
                const std::size_t dstIdx = (rowOffset + dstX) * 4u;

                out[dstIdx + 0] = FloatToHalf(data[srcIdx + 0]);
                out[dstIdx + 1] = FloatToHalf(data[srcIdx + 1]);
                out[dstIdx + 2] = FloatToHalf(data[srcIdx + 2]);
                out[dstIdx + 3] = oneHalf;
            }
        }
    }
    return out;
}

ParseResult ParseCubeString(std::string_view text) {
    // Strip UTF-8 BOM if present.
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }

    CubeLut3D lut;
    bool hasSize = false;
    bool has1DSize = false;
    bool sawData = false;
    std::size_t expectedFloats = 0;

    int lineNum = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        const std::string_view rawLine =
            (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? text.size() : nl + 1;
        ++lineNum;

        const std::string_view line = TrimAscii(StripInlineComment(rawLine));
        if (line.empty()) {
            continue;
        }

        const char first = line.front();
        const bool looksNumeric =
            (first >= '0' && first <= '9') || first == '-' || first == '+' || first == '.';

        if (!looksNumeric) {
            if (sawData) {
                return MakeError(lineNum, "Unexpected header keyword after LUT data started.");
            }
            const auto toks = SplitWhitespace(line);
            const std::string_view kw = toks[0];

            if (kw == "TITLE") {
                lut.title = UnquoteTitle(line.substr(5));
            } else if (kw == "LUT_3D_SIZE") {
                if (toks.size() != 2) {
                    return MakeError(lineNum, "LUT_3D_SIZE expects exactly one integer argument.");
                }
                int n = 0;
                if (!ParseIntToken(toks[1], n)) {
                    return MakeError(lineNum, "Invalid integer in LUT_3D_SIZE.");
                }
                if (n < kMinCubeSize || n > kMaxCubeSize) {
                    return MakeError(
                        lineNum,
                        "LUT_3D_SIZE out of supported range [" + std::to_string(kMinCubeSize) +
                            ".." + std::to_string(kMaxCubeSize) + "].");
                }
                lut.size = n;
                hasSize = true;
                expectedFloats = lut.EntryCount() * 3u;
                lut.data.reserve(expectedFloats);
            } else if (kw == "LUT_1D_SIZE") {
                has1DSize = true;
                return MakeError(lineNum, "1D .cube LUTs are not supported; expected LUT_3D_SIZE.");
            } else if (kw == "DOMAIN_MIN" || kw == "DOMAIN_MAX") {
                if (toks.size() != 4) {
                    return MakeError(lineNum, std::string(kw) + " expects exactly 3 float values.");
                }
                std::array<float, 3> vals{};
                for (int i = 0; i < 3; ++i) {
                    if (!ParseFloatToken(toks[static_cast<std::size_t>(i + 1)],
                                         vals[static_cast<std::size_t>(i)])) {
                        return MakeError(lineNum,
                                         "Invalid float value in " + std::string(kw) + ".");
                    }
                }
                if (kw == "DOMAIN_MIN") {
                    lut.domainMin = vals;
                } else {
                    lut.domainMax = vals;
                }
            } else if (kw == "LUT_1D_INPUT_RANGE" || kw == "LUT_3D_INPUT_RANGE") {
                // Non-standard Resolve extension; safely ignore header directive.
                continue;
            } else {
                return MakeError(lineNum, "Unrecognized .cube directive: " + std::string(kw));
            }
            continue;
        }

        if (!hasSize) {
            return MakeError(
                lineNum,
                has1DSize ? "1D .cube LUTs are not supported."
                          : "Encountered LUT data before LUT_3D_SIZE declaration.");
        }

        sawData = true;
        const auto toks = SplitWhitespace(line);
        if (toks.size() != 3) {
            return MakeError(
                lineNum,
                "Expected 3 RGB float values per row, got " + std::to_string(toks.size()) + ".");
        }

        float r = 0.0f;
        float g = 0.0f;
        float b = 0.0f;
        if (!ParseFloatToken(toks[0], r) || !ParseFloatToken(toks[1], g) ||
            !ParseFloatToken(toks[2], b)) {
            return MakeError(lineNum, "Invalid numeric value in LUT RGB triplet.");
        }

        if (lut.data.size() + 3u > expectedFloats) {
            return MakeError(
                lineNum,
                "Too many LUT entries; expected " + std::to_string(lut.EntryCount()) +
                    " rows for LUT_3D_SIZE " + std::to_string(lut.size) + ".");
        }

        lut.data.push_back(r);
        lut.data.push_back(g);
        lut.data.push_back(b);
    }

    if (!hasSize) {
        return MakeError(0, "Missing LUT_3D_SIZE header.");
    }

    for (int i = 0; i < 3; ++i) {
        if (!(lut.domainMax[static_cast<std::size_t>(i)] >
              lut.domainMin[static_cast<std::size_t>(i)])) {
            return MakeError(0, "DOMAIN_MAX must be strictly greater than DOMAIN_MIN on all axes.");
        }
    }

    if (lut.data.size() != expectedFloats) {
        return MakeError(
            0,
            "Truncated LUT data: got " + std::to_string(lut.data.size() / 3u) +
                " entries, expected " + std::to_string(lut.EntryCount()) + ".");
    }

    ParseResult result;
    result.ok = true;
    result.lut = std::move(lut);
    return result;
}

ParseResult ParseCubeFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return MakeError(0, "Failed to open .cube file: " + path.string());
    }
    const std::streampos endPos = in.tellg();
    if (endPos < 0) {
        return MakeError(0, "Failed to determine file size: " + path.string());
    }
    in.seekg(0, std::ios::beg);

    std::string contents(static_cast<std::size_t>(endPos), '\0');
    if (!contents.empty() && !in.read(contents.data(), endPos)) {
        return MakeError(0, "Failed to read .cube file: " + path.string());
    }

    ParseResult res = ParseCubeString(contents);
    if (res.ok && res.lut.title.empty()) {
        res.lut.title = path.stem().string();
    }
    return res;
}

std::string SerializeCube(const CubeLut3D& lut, int precision) {
    if (!lut.IsValid()) {
        return {};
    }

    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::fixed << std::setprecision(std::clamp(precision, 3, 9));

    if (!lut.title.empty()) {
        oss << "TITLE \"" << lut.title << "\"\n";
    }
    oss << "LUT_3D_SIZE " << lut.size << '\n';
    oss << "DOMAIN_MIN " << lut.domainMin[0] << ' ' << lut.domainMin[1] << ' ' << lut.domainMin[2]
        << '\n';
    oss << "DOMAIN_MAX " << lut.domainMax[0] << ' ' << lut.domainMax[1] << ' ' << lut.domainMax[2]
        << '\n';
    oss << '\n';

    const std::size_t total = lut.EntryCount();
    for (std::size_t i = 0; i < total; ++i) {
        const std::size_t base = i * 3u;
        oss << lut.data[base + 0] << ' ' << lut.data[base + 1] << ' ' << lut.data[base + 2] << '\n';
    }
    return oss.str();
}

bool WriteCubeFile(
    const CubeLut3D& lut,
    const std::filesystem::path& path,
    std::string* errorOut,
    int precision) {
    if (!lut.IsValid()) {
        if (errorOut) {
            *errorOut = "Cannot write invalid CubeLut3D.";
        }
        return false;
    }

    std::error_code ec;
    const auto parent = path.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            if (errorOut) {
                *errorOut = "Failed to create directory: " + parent.string();
            }
            return false;
        }
    }

    const std::string text = SerializeCube(lut, precision);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        if (errorOut) {
            *errorOut = "Failed to open output file: " + path.string();
        }
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out.good()) {
        if (errorOut) {
            *errorOut = "Failed to write LUT data to: " + path.string();
        }
        return false;
    }
    return true;
}

std::vector<LutEntryInfo> ScanLutDirectory(
    const std::filesystem::path& dir,
    std::string_view sourceTag,
    bool recursive) {
    std::vector<LutEntryInfo> results;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        return results;
    }

    auto processEntry = [&](const std::filesystem::directory_entry& entry) {
        if (!entry.is_regular_file(ec)) {
            return;
        }
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
            return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        });
        if (ext != ".cube") {
            return;
        }

        const auto [headerTitle, headerSize] = PeekCubeHeader(entry.path());
        (void)headerTitle;
        LutEntryInfo info;
        info.path = entry.path();
        // Always use the filename stem: many third-party .cube packs (e.g. 3D LUT Creator /
        // ColorFinale exports in ShutterSixPLUS) embed identical generator banners in TITLE.
        info.displayName = entry.path().stem().string();
        info.size = headerSize;
        info.sourceTag = std::string(sourceTag);
        results.push_back(std::move(info));
    };

    if (recursive) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            processEntry(entry);
        }
    } else {
        for (const auto& entry : std::filesystem::directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            processEntry(entry);
        }
    }

    std::sort(results.begin(), results.end(), [](const LutEntryInfo& a, const LutEntryInfo& b) {
        return a.displayName < b.displayName;
    });
    return results;
}

} // namespace shuttersix::lut
