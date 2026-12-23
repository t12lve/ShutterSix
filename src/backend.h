// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Where game actions run. The overlay and input only talk to the FreeCam mailbox; a backend supplies
// the script-thread tick and the native host table the camera session calls through.

#include "rage/rage_runtime.h"

namespace vc {

class IGameBackend {
public:
    virtual const char* Name() const noexcept = 0;  // shown in Settings
    // Begins delivering script-thread ticks to onTick.
    virtual void Start(rage::ScriptTickCallback onTick) = 0;
    virtual rage::RuntimeStatus Status() const = 0;
    // DLL_PROCESS_DETACH: loader-lock safe.
    virtual void ShutdownForProcessExit() noexcept = 0;

protected:
    ~IGameBackend() = default;
};

// VISE when its host has initialised us through vise_plugin_init, otherwise Standalone ASI
// (own script-thread hook and native scan). VISE also starts our own hook, because VISE's tick stops in native
// Photo Mode; its tick is only the fallback while ours is not running.
IGameBackend& DetectRuntime() noexcept;

// While a VISE core is in the process, waits up to timeoutMs for it to call vise_plugin_init.
void WaitForViseHost(unsigned long timeoutMs) noexcept;

} // namespace vc
