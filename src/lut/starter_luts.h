#pragma once

#include "cube_lut.h"

#include <array>
#include <filesystem>
#include <string>

namespace shuttersix::lut {

/// Identifies one of the 5 calibrated built-in 33^3 starter LUTs.
enum class StarterLutId {
    Kodak2383Clean = 0,
    PortraNeutral,
    NoirHighContrast,
    NightNeonBalanced,
    FlatLogEdit,
};

struct StarterLutMeta {
    StarterLutId id;
    const char* filename;
    const char* title;
    const char* description;
};

/// Metadata table for all 5 starter LUTs.
[[nodiscard]] const std::array<StarterLutMeta, 5>& GetStarterLutCatalog() noexcept;

/// Build a calibrated 33^3 starter LUT purely in memory (zero disk/network I/O).
[[nodiscard]] CubeLut3D BuildStarterLut(StarterLutId id);

/// Write all 5 calibrated 33^3 starter .cube files into outputDir.
[[nodiscard]] bool WriteAllStarterLuts(
    const std::filesystem::path& outputDir,
    std::string* errorOut = nullptr);

} // namespace shuttersix::lut
