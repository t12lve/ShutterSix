// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend.h"
#include "pev_identity.hpp"
#include "rage/photo_cam.h"
#include "rage/photo_pause.h"
#include "tick_arbiter.h"

#include "version.h"

#include <Windows.h>

#include <atomic>

namespace vc {

namespace {

// Set by vise_plugin_init (VISE's loader thread), read by the render and script threads.
std::atomic<const vise_host_api_v1*> g_viseHost{ nullptr };
std::atomic<rage::ScriptTickCallback> g_viseOnTick{ nullptr };
std::atomic<uint64_t> g_viseTicks{ 0u };
vise_handle_t g_viseTick{};
TickArbiter g_tickArbiter;

void DeliverTick(bool own, rage::ScriptTickCallback onTick, const vise_host_api_v1* host, float dtSeconds) {
    g_tickArbiter.Deliver(own, GetTickCount64(), [&] {
        onTick(host, dtSeconds);
        g_viseTicks.fetch_add(1u, std::memory_order_relaxed);
    });
}

// Our own hook under VISE: host is our runtime's native table.
void OnOwnTick(const vise_host_api_v1* host, float dtSeconds) {
    if (const rage::ScriptTickCallback onTick = g_viseOnTick.load(std::memory_order_acquire)) {
        DeliverTick(true, onTick, host, dtSeconds);
    } else {
        rage::photo_cam::Release(); // plugin shut down: a tick still running then may have taken the camera again
    }
}

void VISE_CALL OnViseTick(void* /*user*/, double dtSeconds) {
    const vise_host_api_v1* host = g_viseHost.load(std::memory_order_acquire);
    const rage::ScriptTickCallback onTick = g_viseOnTick.load(std::memory_order_acquire);
    if (host && onTick) {
        DeliverTick(false, onTick, host, static_cast<float>(dtSeconds));
    }
}

class StandaloneBackend final : public IGameBackend {
public:
    const char* Name() const noexcept override { return "Standalone ASI"; }
    void Start(rage::ScriptTickCallback onTick) override { rage::Start(onTick); }
    rage::RuntimeStatus Status() const override { return rage::GetStatus(); }
    void ShutdownForProcessExit() noexcept override { rage::ShutdownForProcessExit(); }
};

class ViseBackend final : public IGameBackend {
public:
    const char* Name() const noexcept override { return "VISE"; }

    void Start(rage::ScriptTickCallback onTick) override {
        g_viseOnTick.store(onTick, std::memory_order_release);
        // VISE's tick stops in native Photo Mode, so our own hook runs too (chained on VISE's).
        rage::Start(&OnOwnTick);
    }

    rage::RuntimeStatus Status() const override {
        rage::RuntimeStatus s = rage::GetStatus();
        // VISE's tick keeps us attached even when our own hook is not.
        s.state = rage::RuntimeStatus::State::Attached;
        // The own count shows in the log whether our hook really runs, not only whether it is installed.
        s.statusText = (s.hookInstalled ? "VISE + own script hook (" + std::to_string(s.scriptTicks) + " own ticks): "
                                        : std::string("VISE ticks only: ")) + s.statusText;
        s.scriptTicks = g_viseTicks.load(std::memory_order_relaxed);
        return s;
    }

    void ShutdownForProcessExit() noexcept override {
        g_viseOnTick.store(nullptr, std::memory_order_release);
        rage::ShutdownForProcessExit();
    }
};

StandaloneBackend g_standalone;
ViseBackend g_vise;

} // namespace

IGameBackend& DetectRuntime() noexcept {
    if (g_viseHost.load(std::memory_order_acquire)) {
        return g_vise;
    }
    return g_standalone;
}

void WaitForViseHost(unsigned long timeoutMs) noexcept {
    if (!GetModuleHandleW(L"vise_core.dll")) {
        return;
    }
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (!g_viseHost.load(std::memory_order_acquire) && GetTickCount64() < deadline) {
        Sleep(50);
    }
}

} // namespace vc

// VISE plugin entry points. A host without natives or ticks is ignored, leaving Standalone mode.
VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    if (!info) {
        return VISE_ERR_INVALID_ARG;
    }
    if (!vise_host_compatible(host)) {
        return VISE_ERR_ABI_MISMATCH;
    }
    static constexpr char kName[] = "ViceCam";
    static constexpr char kAuthor[] = "PEVsufferer";
    static constexpr char kVersion[] = VICECAM_VERSION_STRING;
    info->size = sizeof(*info);
    info->abi_major = VISE_ABI_MAJOR;
    info->abi_minor = VISE_ABI_MINOR;
    info->name = { kName, sizeof(kName) - 1 };
    info->version = { kVersion, sizeof(kVersion) - 1 };
    info->author = { kAuthor, sizeof(kAuthor) - 1 };
    if (host->log) {
        host->log(host->ctx, VISE_LOG_INFO, { pev::kBanner, sizeof(pev::kBanner) - 1 });
    }

    if (host->invoke_native && host->register_tick &&
        host->register_tick(host->ctx, &vc::OnViseTick, nullptr, &vc::g_viseTick) == VISE_OK) {
        vc::g_viseHost.store(host, std::memory_order_release);
    }
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    vc::g_viseOnTick.store(nullptr, std::memory_order_release);
    if (vc::g_viseHost.exchange(nullptr) && host && host->unregister_tick) {
        host->unregister_tick(host->ctx, vc::g_viseTick);
    }
    // Nothing ticks the session any more: give the native Photo Mode camera back to the game.
    vc::rage::photo_cam::Release();
    vc::rage::photo_pause::Uninstall();
}
