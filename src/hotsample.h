// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Dynamic windowed/borderless hotsampling for ShutterSix.
// Records the original window style & rect on first resize so native
// resolution can always be restored cleanly with one click.

#include <Windows.h>

#include <cstdint>
#include <string>

namespace s6::hotsample {

enum class PresetId : int {
    IG_4x5 = 0,     // 1728 x 2160
    Poster_2x3 = 1, // 1440 x 2160
    Square_1x1 = 2, // 2160 x 2160
    Scope_21x9 = 3, // 3840 x 1646
    UHD_4K = 4,     // 3840 x 2160
    UHD_6K = 5,     // 5760 x 3240
    UHD_8K = 6,     // 7680 x 4320
};

struct PresetInfo {
    PresetId id;
    const char* label;
    uint32_t width;
    uint32_t height;
};

struct HotsampleState {
    bool saved = false;
    bool active = false;
    LONG_PTR origStyle = 0;
    LONG_PTR origExStyle = 0;
    RECT origRect{};
    uint32_t nativeW = 0;
    uint32_t nativeH = 0;
    uint32_t targetW = 0;
    uint32_t targetH = 0;
};

const PresetInfo* GetPresets(size_t& outCount) noexcept;

bool Apply(HWND hwnd, uint32_t width, uint32_t height, std::string* errorOut = nullptr);
bool ApplyPreset(HWND hwnd, PresetId preset, std::string* errorOut = nullptr);
bool RestoreNative(HWND hwnd, std::string* errorOut = nullptr);

HotsampleState GetState() noexcept;
void GetCurrentClientSize(HWND hwnd, uint32_t& outW, uint32_t& outH) noexcept;

} // namespace s6::hotsample
