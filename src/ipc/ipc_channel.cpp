// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipc_channel.h"

#include <Windows.h>

namespace s6::ipc {

IpcChannel::~IpcChannel() noexcept {
    Close();
}

bool IpcChannel::Open(bool createIfMissing, const wchar_t* name) noexcept {
    if (view_) {
        return true;
    }
    const wchar_t* mapName = (name && name[0]) ? name : kSharedMemName;
    HANDLE hMap = nullptr;
    bool created = false;

    if (createIfMissing) {
        hMap = CreateFileMappingW(
            INVALID_HANDLE_VALUE,
            nullptr,
            PAGE_READWRITE,
            0,
            static_cast<DWORD>(sizeof(ShutterSixIpcBlock)),
            mapName);
        if (hMap && GetLastError() != ERROR_ALREADY_EXISTS) {
            created = true;
        }
    } else {
        hMap = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, mapName);
    }

    if (!hMap) {
        return false;
    }

    void* ptr = MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(ShutterSixIpcBlock));
    if (!ptr) {
        CloseHandle(hMap);
        return false;
    }

    mapping_ = hMap;
    view_ = static_cast<ShutterSixIpcBlock*>(ptr);

    if (created) {
        ShutterSixIpcBlock initial{};
        std::memset(view_, 0, sizeof(ShutterSixIpcBlock));
        SeqlockWrite(view_, initial);
    } else if (view_->magic != kIpcMagic || view_->version != kIpcVersion) {
        ShutterSixIpcBlock initial{};
        SeqlockWrite(view_, initial);
    }

    return true;
}

void IpcChannel::Close() noexcept {
    if (view_) {
        UnmapViewOfFile(view_);
        view_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(static_cast<HANDLE>(mapping_));
        mapping_ = nullptr;
    }
}

void IpcChannel::Write(const ShutterSixIpcBlock& snapshot) noexcept {
    if (!view_) {
        return;
    }
    SeqlockWrite(view_, snapshot);
}

bool IpcChannel::Read(ShutterSixIpcBlock& out) const noexcept {
    if (!view_) {
        return false;
    }
    return SeqlockRead(view_, out);
}

} // namespace s6::ipc
