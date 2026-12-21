// SPDX-License-Identifier: GPL-3.0-or-later
// Rebindable keyboard shortcuts: one table shared by the standalone drawer, the ReShade drawer and the tests.
// Bindings live in ShutterSix.ini; ShutterSix.asi hot-reloads that file, so a change applies within 500 ms.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace s6::keys {

struct Row {
    const char* group = "";
    const char* label = "";
    std::string prefix;   // fixed modifiers of the bind, e.g. "Ctrl+Shift+" (set in the .ini, not rebindable here)
    std::string name;     // key name for display
    uint32_t vk = 0u;
    bool conflict = false; // another action uses the same key with the same modifiers
};

size_t BindingCount() noexcept;

// Reads the current bindings, in table order, with defaults applied for keys the .ini does not set.
std::vector<Row> LoadRows(const std::filesystem::path& dataDir);

// Writes one binding to ShutterSix.ini. False when the index or key is not valid or the write fails.
bool SetBinding(const std::filesystem::path& dataDir, size_t index, uint32_t vk);

// Removes every binding from the .ini so the layout defaults (AZERTY or QWERTY) apply again.
void ResetAll(const std::filesystem::path& dataDir);

// Keys that can be bound: not the mouse, not the generic Shift/Ctrl/Alt (use the left or right one), not Esc.
bool IsBindableVk(uint32_t vk) noexcept;

} // namespace s6::keys
