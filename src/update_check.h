// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string_view>

namespace s6::update {

inline constexpr const char* kReleasesUrl = "https://github.com/t12lve/ShutterSix/releases/latest";
inline constexpr const wchar_t* kReleasesUrlW = L"https://github.com/t12lve/ShutterSix/releases/latest";

struct SemVer {
    uint8_t major = 0u;
    uint8_t minor = 0u;
    uint8_t patch = 0u;
    bool valid = false;

    constexpr bool operator==(const SemVer& o) const noexcept {
        return valid == o.valid && major == o.major && minor == o.minor && patch == o.patch;
    }
};

struct UpdateInfo {
    uint8_t major = 0u;
    uint8_t minor = 0u;
    uint8_t patch = 0u;

    constexpr bool Available() const noexcept {
        return (major | minor | patch) != 0u;
    }
};

using LogFn = void (*)(const char* msg);

// Pure parsers (unit-tested without network).
SemVer ParseSemVer(std::string_view text) noexcept;
bool IsNewerVersion(const SemVer& remote, const SemVer& current) noexcept;
SemVer ParseReleaseTagFromLocation(std::string_view location) noexcept;

constexpr uint32_t PackVersion(uint8_t major, uint8_t minor, uint8_t patch) noexcept {
    return (static_cast<uint32_t>(major) << 16) |
           (static_cast<uint32_t>(minor) << 8) |
           static_cast<uint32_t>(patch);
}

constexpr UpdateInfo UnpackVersion(uint32_t packed) noexcept {
    return {
        static_cast<uint8_t>((packed >> 16) & 0xFFu),
        static_cast<uint8_t>((packed >> 8) & 0xFFu),
        static_cast<uint8_t>(packed & 0xFFu),
    };
}

// Starts a one-shot background HEAD check against github.com/t12lve/ShutterSix/releases/latest.
// Fails silently when offline or disabled via ShutterSix.ini ([updates] check_updates=0).
void StartAsync(bool enabled, LogFn logFn = nullptr) noexcept;

// Lock-free readout of the detected newer release (0.0.0 when none or still checking).
UpdateInfo GetAvailableUpdate() noexcept;

} // namespace s6::update
