// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shuttersix_ipc.h"

namespace s6::ipc {

// Win32 shared-memory wrapper around Local\ShutterSix_IPC_v1.
class IpcChannel {
public:
    IpcChannel() noexcept = default;
    ~IpcChannel() noexcept;

    IpcChannel(const IpcChannel&) = delete;
    IpcChannel& operator=(const IpcChannel&) = delete;

    // Creates or opens the named shared memory block. If createIfMissing is false,
    // returns false when the peer has not created the mapping yet.
    bool Open(bool createIfMissing = true, const wchar_t* name = kSharedMemName) noexcept;
    void Close() noexcept;

    bool IsOpen() const noexcept { return view_ != nullptr; }
    ShutterSixIpcBlock* Raw() noexcept { return view_; }
    const ShutterSixIpcBlock* Raw() const noexcept { return view_; }

    void Write(const ShutterSixIpcBlock& snapshot) noexcept;
    bool Read(ShutterSixIpcBlock& out) const noexcept;

private:
    void* mapping_ = nullptr; // HANDLE
    ShutterSixIpcBlock* view_ = nullptr;
};

} // namespace s6::ipc
