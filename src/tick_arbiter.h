// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>

namespace vc {

// Under VISE two sources can deliver the script tick: our own hook and VISE's. Only one may run at a time, and
// ours wins while it is alive: VISE stops ticking while the game's frame number is frozen (native Photo Mode).
struct TickArbiter {
    static constexpr uint64_t kOwnFreshMs = 250u;

    // an own tick was delivered less than kOwnFreshMs ago
    bool OwnFresh(uint64_t nowMs) const noexcept {
        const uint64_t last = lastOwnMs_.load(std::memory_order_acquire);
        // nowMs can be slightly older than last when the other thread read the clock first.
        return last != kNever && nowMs < last + kOwnFreshMs;
    }

    // false = dropped
    template <class Fn> bool Deliver(bool own, uint64_t nowMs, Fn&& tick) {
        // Never block: the session code is not thread-safe, so a second caller just skips its tick.
        if (busy_.test_and_set(std::memory_order_acquire)) {
            return false;
        }
        struct Release {
            std::atomic_flag& flag;
            ~Release() { flag.clear(std::memory_order_release); }
        } release{ busy_ };
        // Checked while holding the flag, so no own tick can slip in between.
        if (!own && OwnFresh(nowMs)) {
            return false;
        }
        if (own) {
            lastOwnMs_.store(nowMs, std::memory_order_release);
        }
        tick();
        return true;
    }

private:
    static constexpr uint64_t kNever = UINT64_MAX;
    std::atomic<uint64_t> lastOwnMs_{ kNever };
    std::atomic_flag busy_;
};

} // namespace vc
