// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace shuttersix::tests {

/// Runs all ShutterSix unit tests across optics, paths, lights, IPC, LUTs, and capture I/O.
/// Prints PASS/FAIL lines to stdout and returns the number of failed assertions (0 on full pass).
int RunShutterSixUnitTests();

/// Data and geometry of ShutterSix Stage (stage_tests.cpp).
int RunStageTests();

} // namespace shuttersix::tests
