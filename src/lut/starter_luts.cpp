#include "starter_luts.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace shuttersix::lut {

namespace {

inline constexpr int kStarterLutSize = 33;

float Clamp01(float x) noexcept {
    return std::clamp(x, 0.0f, 1.0f);
}

float Luma(float r, float g, float b) noexcept {
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

float SmoothStep(float edge0, float edge1, float x) noexcept {
    const float t = Clamp01((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

float SrgbToLinear(float c) noexcept {
    c = Clamp01(c);
    return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float LinearToSrgb(float c) noexcept {
    c = Clamp01(c);
    return (c <= 0.0031308f) ? (c * 12.92f) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
}

/// Apply classic filmic S-curve with gentle shoulder roll-off.
float FilmicSCurve(float x, float contrast, float shoulderStart, float toeLift) noexcept {
    x = Clamp01(x);
    // Mid-gray anchored power curve for balanced contrast.
    const float pivot = 0.45f;
    float curved = (x < pivot)
        ? pivot * std::pow(x / pivot, contrast)
        : 1.0f - (1.0f - pivot) * std::pow((1.0f - x) / (1.0f - pivot), contrast);
    // Gentle highlight compression above shoulderStart.
    if (curved > shoulderStart) {
        const float t = (curved - shoulderStart) / std::max(1.0f - shoulderStart, 1e-4f);
        curved = shoulderStart + (1.0f - shoulderStart) * (t / (1.0f + 0.35f * t)) * 1.18f;
    }
    return Clamp01(toeLift + curved * (1.0f - toeLift));
}

std::array<float, 3> TransformKodak2383Clean(float r, float g, float b) noexcept {
    // Print-film curve with subtle teal shadows, warm skin mids, soft highlight roll-off.
    const float lr = SrgbToLinear(r);
    const float lg = SrgbToLinear(g);
    const float lb = SrgbToLinear(b);

    float sr = LinearToSrgb(lr);
    float sg = LinearToSrgb(lg);
    float sb = LinearToSrgb(lb);

    // Subtle filmic print curve
    sr = FilmicSCurve(sr, 1.12f, 0.72f, 0.014f);
    sg = FilmicSCurve(sg, 1.12f, 0.73f, 0.015f);
    sb = FilmicSCurve(sb, 1.10f, 0.74f, 0.018f);

    const float lum = Luma(sr, sg, sb);
    const float shadowW = 1.0f - SmoothStep(0.05f, 0.48f, lum);
    const float midW = SmoothStep(0.18f, 0.50f, lum) * (1.0f - SmoothStep(0.55f, 0.90f, lum));
    const float hiW = SmoothStep(0.68f, 1.0f, lum);

    // Cool teal split in shadows
    sr -= 0.022f * shadowW;
    sg += 0.004f * shadowW;
    sb += 0.024f * shadowW;

    // Warm golden midtones (flattering skin tones)
    sr += 0.024f * midW;
    sg += 0.006f * midW;
    sb -= 0.018f * midW;

    // Gentle warm cream highlight roll-off
    sr += 0.008f * hiW;
    sg += 0.003f * hiW;
    sb -= 0.010f * hiW;

    // Subtle saturation polish (1.05x)
    const float outL = Luma(sr, sg, sb);
    const float sat = 1.05f;
    sr = outL + (sr - outL) * sat;
    sg = outL + (sg - outL) * sat;
    sb = outL + (sb - outL) * sat;

    return {Clamp01(sr), Clamp01(sg), Clamp01(sb)};
}

std::array<float, 3> TransformPortraNeutral(float r, float g, float b) noexcept {
    // Open shadows, soft pastel highlights, faithful natural Leonida daylight.
    float cr = Clamp01(r);
    float cg = Clamp01(g);
    float cb = Clamp01(b);

    // Gentle lifted shadow toe and soft pastel highlight ceiling
    const auto portraCurve = [](float x) noexcept -> float {
        const float lifted = 0.020f + x * 0.955f;
        const float soft = lifted - 0.032f * SmoothStep(0.70f, 1.0f, x) * x;
        return Clamp01(soft + 0.022f * SmoothStep(0.0f, 0.25f, x) * (1.0f - SmoothStep(0.25f, 0.65f, x)));
    };

    cr = portraCurve(cr);
    cg = portraCurve(cg);
    cb = portraCurve(cb);

    const float lum = Luma(cr, cg, cb);
    const float midW = SmoothStep(0.22f, 0.52f, lum) * (1.0f - SmoothStep(0.58f, 0.92f, lum));
    const float hiW = SmoothStep(0.65f, 1.0f, lum);

    // Slight warm natural bias in mids & highlights
    cr += 0.014f * midW + 0.008f * hiW;
    cg += 0.006f * midW + 0.004f * hiW;
    cb -= 0.012f * midW + 0.006f * hiW;

    // Gentle desaturation toward pastel naturalism (0.94x)
    const float outL = Luma(cr, cg, cb);
    const float sat = 0.94f;
    cr = outL + (cr - outL) * sat;
    cg = outL + (cg - outL) * sat;
    cb = outL + (cb - outL) * sat;

    return {Clamp01(cr), Clamp01(cg), Clamp01(cb)};
}

std::array<float, 3> TransformNoirHighContrast(float r, float g, float b) noexcept {
    // Classic monochrome silver-gelatin response (slightly red-filtered luminance for drama).
    const float lr = SrgbToLinear(r);
    const float lg = SrgbToLinear(g);
    const float lb = SrgbToLinear(b);

    // Panchromatic / orange-filter weighted monochrome mix for crisp skin & dark skies
    const float monoLin = Clamp01(0.32f * lr + 0.56f * lg + 0.12f * lb);
    float mono = LinearToSrgb(monoLin);

    // Crisp silver-gelatin S-curve: deep blacks, luminous highlights
    const float pivot = 0.46f;
    const float contrast = 1.48f;
    mono = (mono < pivot)
        ? pivot * std::pow(mono / pivot, contrast)
        : 1.0f - (1.0f - pivot) * std::pow((1.0f - mono) / (1.0f - pivot), contrast);

    // Slight black crush with smooth highlight shoulder
    mono = Clamp01((mono - 0.025f) / 0.96f);
    if (mono > 0.80f) {
        const float t = (mono - 0.80f) / 0.20f;
        mono = 0.80f + 0.195f * std::tanh(t * 1.15f) / std::tanh(1.15f);
    }

    // Barely perceptible silver-paper cool-neutral tone
    return {Clamp01(mono * 0.992f), Clamp01(mono), Clamp01(mono * 1.008f)};
}

std::array<float, 3> TransformNightNeonBalanced(float r, float g, float b) noexcept {
    // Protects saturated cyan/magenta/amber neon highlights from clipping while keeping shadows clean.
    float cr = Clamp01(r);
    float cg = Clamp01(g);
    float cb = Clamp01(b);

    const float maxC = std::max({cr, cg, cb});
    const float minC = std::min({cr, cg, cb});
    const float chroma = maxC - minC;
    const float lum = Luma(cr, cg, cb);

    // Compress intense neon peaks smoothly so cyan/magenta/amber hold hue separation
    const float hiRoll = SmoothStep(0.60f, 1.0f, maxC);
    const float compress = 1.0f - 0.14f * hiRoll * (0.4f + 0.6f * chroma);
    cr *= compress;
    cg *= compress;
    cb *= compress;

    // Roll extreme neon chroma gently toward luminance in brightest highlights to avoid clipping
    const float desatAmt = hiRoll * SmoothStep(0.35f, 1.0f, chroma) * 0.22f;
    cr = cr + (lum - cr) * desatAmt;
    cg = cg + (lum - cg) * desatAmt;
    cb = cb + (lum - cb) * desatAmt;

    // Clean, slightly deep midnight blue-slate shadow floor
    const float shadowW = 1.0f - SmoothStep(0.02f, 0.34f, lum);
    cr = std::max(0.0f, cr - 0.012f * shadowW);
    cg = std::max(0.0f, cg - 0.006f * shadowW);
    cb = Clamp01(cb + 0.014f * shadowW);

    // Gentle shadow lift floor so blacks never crush to dead zero
    cr = 0.010f + cr * 0.988f;
    cg = 0.011f + cg * 0.988f;
    cb = 0.015f + cb * 0.985f;

    return {Clamp01(cr), Clamp01(cg), Clamp01(cb)};
}

std::array<float, 3> TransformFlatLogEdit(float r, float g, float b) noexcept {
    // Gentle de-contrasted log-like base with protected highlight & shadow latitude for post grading.
    const float lr = SrgbToLinear(r);
    const float lg = SrgbToLinear(g);
    const float lb = SrgbToLinear(b);

    const auto logEncode = [](float x) noexcept -> float {
        // Normalized log curve mapping [0, 1] linear -> [0.095, 0.905] edit latitude
        const float k = 12.0f;
        const float mapped = std::log(1.0f + k * Clamp01(x)) / std::log(1.0f + k);
        return 0.095f + mapped * 0.810f;
    };

    float er = logEncode(lr);
    float eg = logEncode(lg);
    float eb = logEncode(lb);

    // Gentle desaturation (0.76x) for clean secondary color work in Photoshop/Luminar
    const float lum = Luma(er, eg, eb);
    const float sat = 0.76f;
    er = lum + (er - lum) * sat;
    eg = lum + (eg - lum) * sat;
    eb = lum + (eb - lum) * sat;

    return {Clamp01(er), Clamp01(eg), Clamp01(eb)};
}

const std::array<StarterLutMeta, 5> kStarterCatalog = {{
    {StarterLutId::Kodak2383Clean,
     "Kodak_2383_Clean.cube",
     "Kodak 2383 Clean",
     "Balanced cinema print curve with gentle highlight roll-off, subtle teal shadows, and warm skin mids."},
    {StarterLutId::PortraNeutral,
     "Portra_Neutral.cube",
     "Portra Neutral",
     "Soft pastel highlights, open shadows, and faithful natural skin and Leonida daylight tones."},
    {StarterLutId::NoirHighContrast,
     "Noir_HighContrast.cube",
     "Noir High Contrast",
     "Crisp monochrome silver-gelatin S-curve with deep blacks and luminous highlights."},
    {StarterLutId::NightNeonBalanced,
     "Night_Neon_Balanced.cube",
     "Night Neon Balanced",
     "Protects cyan, magenta, and amber neon highlights from clipping while keeping shadow floor clean."},
    {StarterLutId::FlatLogEdit,
     "Flat_Log_Edit.cube",
     "Flat Log Edit",
     "Gentle de-contrasted log-like grading base with protected highlight and shadow latitude."},
}};

} // namespace

const std::array<StarterLutMeta, 5>& GetStarterLutCatalog() noexcept {
    return kStarterCatalog;
}

CubeLut3D BuildStarterLut(StarterLutId id) {
    const auto index = static_cast<std::size_t>(id);
    const StarterLutMeta& meta = kStarterCatalog[index < kStarterCatalog.size() ? index : 0];

    CubeLut3D lut;
    lut.title = meta.title;
    lut.size = kStarterLutSize;
    lut.domainMin = {0.0f, 0.0f, 0.0f};
    lut.domainMax = {1.0f, 1.0f, 1.0f};
    lut.data.resize(lut.EntryCount() * 3u);

    const float denom = static_cast<float>(kStarterLutSize - 1);
    for (int bi = 0; bi < kStarterLutSize; ++bi) {
        const float b = static_cast<float>(bi) / denom;
        for (int gi = 0; gi < kStarterLutSize; ++gi) {
            const float g = static_cast<float>(gi) / denom;
            for (int ri = 0; ri < kStarterLutSize; ++ri) {
                const float r = static_cast<float>(ri) / denom;
                std::array<float, 3> out{};
                switch (id) {
                case StarterLutId::Kodak2383Clean:
                    out = TransformKodak2383Clean(r, g, b);
                    break;
                case StarterLutId::PortraNeutral:
                    out = TransformPortraNeutral(r, g, b);
                    break;
                case StarterLutId::NoirHighContrast:
                    out = TransformNoirHighContrast(r, g, b);
                    break;
                case StarterLutId::NightNeonBalanced:
                    out = TransformNightNeonBalanced(r, g, b);
                    break;
                case StarterLutId::FlatLogEdit:
                    out = TransformFlatLogEdit(r, g, b);
                    break;
                }
                lut.SetEntry(ri, gi, bi, out[0], out[1], out[2]);
            }
        }
    }
    return lut;
}

bool WriteAllStarterLuts(const std::filesystem::path& outputDir, std::string* errorOut) {
    for (const StarterLutMeta& meta : kStarterCatalog) {
        const CubeLut3D lut = BuildStarterLut(meta.id);
        if (!WriteCubeFile(lut, outputDir / meta.filename, errorOut, 6)) {
            return false;
        }
    }
    return true;
}

} // namespace shuttersix::lut
