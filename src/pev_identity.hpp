// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Who made this binary and where its source is, kept in a read-only PE section of its own
// (.pevinfo) so any PE viewer can read it.
#include "version.h"

#define PEV_BANNER "ShutterSix (fork of PEVsufferer/ViceCam)"

namespace pev {

inline constexpr char kBanner[] = PEV_BANNER;

#pragma section(".pevinfo", read)
__declspec(allocate(".pevinfo")) inline const char kIdentity[] =
    "Project: ShutterSix\n"
    "Version: " VICECAM_VERSION_STRING "\n"
    "Upstream: https://github.com/PEVsufferer/ViceCam\n"
    "License: GPL-3.0-or-later\n";

// Called at startup: a volatile read the optimizer must keep, so /O2 and /OPT:REF keep kIdentity.
inline char AnchorIdentity() noexcept {
    return *static_cast<const volatile char*>(kIdentity);
}

}  // namespace pev
