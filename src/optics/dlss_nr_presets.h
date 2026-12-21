// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Pure C++20 DLSS 5 Neural Rendering filter presets and multi-pass recipe builder.
// Zero Windows / D3D12 / ImGui dependencies so ShutterSix.asi, ShutterSix_Pipe.addon64,
// and shuttersix_tests.exe share identical preset math and pass planning.
//
// Community tuning & multi-pass inspirations (credited in THIRD_PARTY_NOTICES.md):
//   - ghostinthecamera/GITC-Uplift (multi-pass virtual photography & Keep Faces portrait tuning)
//   - wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass & Dagherbou/OptiScaler_DLSSNR (1-3 pass chaining & styles)
//   - janblade/OptiScaler-F5-DLSSNR-Multipass (3-pass editorial workflow)
//   - zmodelerlover/OpenNR-ReShade (Natural / Cinematic local tone balancing)

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace s6::optics {

inline constexpr int kMaxNrPasses = 3;

enum class NrFilterPreset : uint8_t {
    Standard          = 0, // VODKA / NVIDIA native baseline
    NaturalFaithful   = 1, // Anti-"AI slop" faithful texture/lighting boost
    CinematicClean    = 2, // Filmic contrast with controlled local structure
    PortraitKeepFaces = 3, // Gentle skin & auto-mask tuning for close-ups
    Photoreal2Pass    = 4, // 2-pass Natural -> Cinematic mix
    Editorial3Pass    = 5, // 3-pass Natural -> Natural -> Cinematic virtual photography
    Custom            = 6, // User-defined sliders & pass count
    Count             = 7,
};

enum class NrStyle : uint8_t {
    Standard  = 0,
    Natural   = 1,
    Cinematic = 2,
    Count     = 3,
};

namespace NrFilterFlags {
inline constexpr uint8_t kUseAutoMask          = 1u << 0;
inline constexpr uint8_t kMultipassCaptureOnly = 1u << 1;
inline constexpr uint8_t kOverrideTuning       = 1u << 2;
inline constexpr uint8_t kAllowStandalone      = 1u << 3;
} // namespace NrFilterFlags

struct NrPassTuning {
    int32_t style = 0;               // DLSSNR.Style (0=Standard, 1=Natural, 2=Cinematic)
    float intensity = 1.0f;          // DLSSNR.Intensity (0.0..1.5)
    float localStructure = 1.0f;     // DLSSNR.LocalStructureStrength (0.0..2.0)
    float localTone = 1.0f;          // DLSSNR.LocalToneStrength (0.0..2.0)
    float skinStructure = -1.0f;     // DLSSNR.SkinStructureStrength (-1.0 = auto, or 0.0..2.0)
    bool useAutoMask = true;         // DLSSNR.UseAutoMask (0/1)
};

struct NrFilterSettings {
    uint8_t preset = static_cast<uint8_t>(NrFilterPreset::Standard);
    uint8_t passes = 1u;             // 1..3
    uint8_t style = 0u;              // 0=Standard, 1=Natural, 2=Cinematic
    float intensity = 1.0f;          // 0.0..1.5
    float localStructure = 1.0f;     // 0.0..2.0
    float localTone = 1.0f;          // 0.0..2.0
    float skinStructure = -1.0f;     // -1.0 = auto, or 0.0..2.0
    bool useAutoMask = true;
    bool multipassCaptureOnly = false;
    bool overrideTuning = false;     // false = Standard passthrough leaves VODKA sliders untouched
    bool allowStandalone = true;     // true = run DLSS 5 NR directly via _nvngx.dll when VODKA NR is off
};

struct NrFilterPresetMeta {
    NrFilterPreset id;
    const char* uiLabel;
    const char* shortId;
    const char* creditHint;
    NrFilterSettings defaults;
};

inline constexpr std::array<NrFilterPresetMeta, 7> kNrFilterPresets = {{
    {
        NrFilterPreset::Standard,
        "Standard (VODKA)",
        "standard",
        "Native VODKA / NVIDIA baseline (1 pass).",
        { 0u, 1u, 0u, 1.00f, 1.00f, 1.00f, -1.0f, true, false, false, true }
    },
    {
        NrFilterPreset::NaturalFaithful,
        "Natural Faithful  [1P]",
        "natural_faithful",
        "Natural style, low halo & true palette (OpenNR / OptiScaler consensus).",
        { 1u, 1u, 1u, 0.90f, 0.75f, 0.45f, -1.0f, true, false, true, true }
    },
    {
        NrFilterPreset::CinematicClean,
        "Cinematic Clean  [1P]",
        "cinematic_clean",
        "Cinematic contrast with clean edges (OptiScaler-DLSSNR tuning).",
        { 2u, 1u, 2u, 1.00f, 0.55f, 0.80f, -1.0f, true, false, true, true }
    },
    {
        NrFilterPreset::PortraitKeepFaces,
        "Portrait / Keep Faces  [1P]",
        "portrait_keep_faces",
        "Soft skin structure + AutoMask for 85-135mm portraits (GITC-Uplift style).",
        { 3u, 1u, 1u, 0.80f, 0.60f, 0.35f, 0.30f, true, false, true, true }
    },
    {
        NrFilterPreset::Photoreal2Pass,
        "Photoreal 2-Pass Mix  [2P]",
        "photoreal_2pass",
        "Pass 1 Natural -> Pass 2 Cinematic (GITC-Uplift / OptiScaler 2xPass).",
        { 4u, 2u, 1u, 0.90f, 0.65f, 0.50f, -1.0f, true, false, true, true }
    },
    {
        NrFilterPreset::Editorial3Pass,
        "Heavy Editorial 3-Pass  [3P]",
        "editorial_3pass",
        "Pass 1-2 Natural -> Pass 3 Cinematic (OptiScaler 3xPass / GITC-Uplift).",
        { 5u, 3u, 1u, 0.80f, 0.60f, 0.45f, -1.0f, true, true, true, true }
    },
    {
        NrFilterPreset::Custom,
        "Custom",
        "custom",
        "User-tuned style, structure, tone, skin & pass count (saved in ShutterSix.ini).",
        { 6u, 1u, 1u, 1.00f, 0.75f, 0.50f, -1.0f, true, false, true, true }
    },
}};

inline const NrFilterPresetMeta& GetNrFilterPresetMeta(uint8_t presetIndex) noexcept {
    const std::size_t idx = (presetIndex < kNrFilterPresets.size())
        ? static_cast<std::size_t>(presetIndex)
        : 0u;
    return kNrFilterPresets[idx];
}

inline const char* NrStyleName(uint8_t style) noexcept {
    switch (static_cast<NrStyle>(style)) {
        case NrStyle::Natural:   return "natural";
        case NrStyle::Cinematic: return "cinematic";
        case NrStyle::Standard:
        default:                 return "standard";
    }
}

inline NrFilterSettings SanitizeNrFilterSettings(NrFilterSettings s) noexcept {
    if (s.preset >= static_cast<uint8_t>(NrFilterPreset::Count)) {
        s.preset = static_cast<uint8_t>(NrFilterPreset::Standard);
    }
    s.passes = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(s.passes), 1, kMaxNrPasses));
    if (s.style >= static_cast<uint8_t>(NrStyle::Count)) {
        s.style = 0u;
    }
    s.intensity = std::clamp(s.intensity, 0.0f, 1.5f);
    s.localStructure = std::clamp(s.localStructure, 0.0f, 2.0f);
    s.localTone = std::clamp(s.localTone, 0.0f, 2.0f);
    if (s.skinStructure < 0.0f) {
        s.skinStructure = -1.0f; // Auto
    } else {
        s.skinStructure = std::clamp(s.skinStructure, 0.0f, 2.0f);
    }
    if (s.preset != static_cast<uint8_t>(NrFilterPreset::Standard)) {
        s.overrideTuning = true;
    }
    return s;
}

inline NrFilterSettings MakePresetFilterSettings(NrFilterPreset preset) noexcept {
    const std::size_t idx = (static_cast<std::size_t>(preset) < kNrFilterPresets.size())
        ? static_cast<std::size_t>(preset)
        : 0u;
    return SanitizeNrFilterSettings(kNrFilterPresets[idx].defaults);
}

inline uint8_t PackNrFilterFlags(const NrFilterSettings& s) noexcept {
    uint8_t flags = 0u;
    if (s.useAutoMask) flags |= NrFilterFlags::kUseAutoMask;
    if (s.multipassCaptureOnly) flags |= NrFilterFlags::kMultipassCaptureOnly;
    if (s.overrideTuning) flags |= NrFilterFlags::kOverrideTuning;
    if (s.allowStandalone) flags |= NrFilterFlags::kAllowStandalone;
    return flags;
}

inline void UnpackNrFilterFlags(uint8_t flags, NrFilterSettings& s) noexcept {
    s.useAutoMask = (flags & NrFilterFlags::kUseAutoMask) != 0u;
    s.multipassCaptureOnly = (flags & NrFilterFlags::kMultipassCaptureOnly) != 0u;
    s.overrideTuning = (flags & NrFilterFlags::kOverrideTuning) != 0u;
    s.allowStandalone = (flags & NrFilterFlags::kAllowStandalone) != 0u;
}

// Filters out non-NR NGX features (such as DLSS Ray Reconstruction id=11) that share a parameter block
// with uninitialized DLSSNR.* keys and report 0x0 NR dimensions.
inline constexpr bool IsRealNrCreateDimensions(unsigned int nrWidth, unsigned int nrHeight) noexcept {
    return nrWidth > 0u && nrHeight > 0u;
}

// True when the Standalone ReShade DLSS 5 NR backend should execute on the current frame.
// Always defers to VODKA's native pipeline (with real motion vectors) or a ReShade NR technique when active.
inline constexpr bool ShouldRunStandaloneNr(bool vodkaEvaluating,
                                            bool techniqueDetected,
                                            bool standaloneReady,
                                            bool allowStandalone,
                                            int32_t nrMode,
                                            bool forceEnabledForCapture) noexcept {
    if (vodkaEvaluating || techniqueDetected || !standaloneReady || !allowStandalone) {
        return false;
    }
    if (nrMode == 1) { // Live
        return true;
    }
    if (nrMode == 2 && forceEnabledForCapture) { // CaptureOnly during active capture warm-up/shot
        return true;
    }
    return false;
}

inline constexpr bool IsNrControlAvailable(bool vodkaOrTechniqueDetected,
                                           bool standaloneReady,
                                           bool allowStandalone) noexcept {
    return vodkaOrTechniqueDetected || (standaloneReady && allowStandalone);
}

struct NrPassPlan {
    int count = 1; // 1..3 effective passes for this frame
    bool overrideTuning = false;
    std::array<NrPassTuning, kMaxNrPasses> passes{};
};

// Computes the exact per-pass NGX parameters for the current frame.
// When `multipassCaptureOnly` is enabled and `isCaptureActive` is false, live framing
// stays at 1 pass to preserve FPS; capture warm-up & shutter run the full pass stack.
inline NrPassPlan BuildNrPassPlan(const NrFilterSettings& rawSettings,
                                  bool isCaptureActive,
                                  bool multipassAllowed = true) noexcept {
    const NrFilterSettings s = SanitizeNrFilterSettings(rawSettings);
    NrPassPlan plan{};
    plan.overrideTuning = s.overrideTuning;

    int targetPasses = static_cast<int>(s.passes);
    if (s.multipassCaptureOnly && !isCaptureActive) {
        targetPasses = 1;
    }
    if (!multipassAllowed) {
        targetPasses = 1;
    }
    plan.count = std::clamp(targetPasses, 1, kMaxNrPasses);

    // Base pass 1 always reflects the user's primary sliders.
    NrPassTuning p0{};
    p0.style = static_cast<int32_t>(s.style);
    p0.intensity = s.intensity;
    p0.localStructure = s.localStructure;
    p0.localTone = s.localTone;
    p0.skinStructure = s.skinStructure;
    p0.useAutoMask = s.useAutoMask;
    plan.passes[0] = p0;

    if (plan.count == 1) {
        return plan;
    }

    const auto presetId = static_cast<NrFilterPreset>(s.preset);
    const float defaultInt = std::max(0.1f, GetNrFilterPresetMeta(s.preset).defaults.intensity);
    const float intRatio = std::clamp(s.intensity / defaultInt, 0.0f, 2.0f);

    if (presetId == NrFilterPreset::Photoreal2Pass) {
        // Pass 1 Natural (from p0), Pass 2 Cinematic refinement, optional Pass 3 gentle polish.
        NrPassTuning p1{};
        p1.style = static_cast<int32_t>(NrStyle::Cinematic);
        p1.intensity = std::clamp(0.70f * intRatio, 0.0f, 1.5f);
        p1.localStructure = 0.50f;
        p1.localTone = 0.70f;
        p1.skinStructure = (s.skinStructure >= 0.0f) ? s.skinStructure : 0.40f;
        p1.useAutoMask = s.useAutoMask;
        plan.passes[1] = p1;

        NrPassTuning p2{};
        p2.style = static_cast<int32_t>(NrStyle::Cinematic);
        p2.intensity = std::clamp(0.45f * intRatio, 0.0f, 1.5f);
        p2.localStructure = 0.40f;
        p2.localTone = 0.55f;
        p2.skinStructure = 0.30f;
        p2.useAutoMask = s.useAutoMask;
        plan.passes[2] = p2;
    } else if (presetId == NrFilterPreset::Editorial3Pass) {
        // Pass 1 Natural (from p0), Pass 2 Natural detail, Pass 3 Cinematic finish.
        NrPassTuning p1{};
        p1.style = static_cast<int32_t>(NrStyle::Natural);
        p1.intensity = std::clamp(0.65f * intRatio, 0.0f, 1.5f);
        p1.localStructure = 0.50f;
        p1.localTone = 0.45f;
        p1.skinStructure = (s.skinStructure >= 0.0f) ? s.skinStructure : 0.35f;
        p1.useAutoMask = s.useAutoMask;
        plan.passes[1] = p1;

        NrPassTuning p2{};
        p2.style = static_cast<int32_t>(NrStyle::Cinematic);
        p2.intensity = std::clamp(0.60f * intRatio, 0.0f, 1.5f);
        p2.localStructure = 0.45f;
        p2.localTone = 0.65f;
        p2.skinStructure = (s.skinStructure >= 0.0f) ? s.skinStructure : 0.30f;
        p2.useAutoMask = s.useAutoMask;
        plan.passes[2] = p2;
    } else {
        // Generic progressive attenuation for 2x / 3x passes on Custom or single-pass presets
        // so compounding passes refine detail without halo blowout.
        NrPassTuning p1 = p0;
        p1.intensity = std::clamp(p0.intensity * 0.72f, 0.0f, 1.5f);
        p1.localStructure = std::clamp(p0.localStructure * 0.80f, 0.0f, 2.0f);
        p1.localTone = std::clamp(p0.localTone * 0.85f, 0.0f, 2.0f);
        plan.passes[1] = p1;

        NrPassTuning p2 = p0;
        p2.intensity = std::clamp(p0.intensity * 0.55f, 0.0f, 1.5f);
        p2.localStructure = std::clamp(p0.localStructure * 0.65f, 0.0f, 2.0f);
        p2.localTone = std::clamp(p0.localTone * 0.75f, 0.0f, 2.0f);
        plan.passes[2] = p2;
    }

    return plan;
}

} // namespace s6::optics
