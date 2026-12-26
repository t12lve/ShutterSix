// SPDX-License-Identifier: GPL-3.0-or-later
#include "update_check.h"

#include "version.h"

#include <Windows.h>
#include <winhttp.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace s6::update {

namespace {

std::atomic<uint32_t> g_latestPacked{ 0u };
std::atomic<bool> g_started{ false };
LogFn g_logFn = nullptr;

void LogMsg(const char* msg) noexcept {
    if (g_logFn && msg) {
        g_logFn(msg);
    }
}

bool ParseUint8Part(std::string_view s, size_t& pos, uint8_t& out) noexcept {
    if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') {
        return false;
    }
    uint32_t val = 0u;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
        val = val * 10u + static_cast<uint32_t>(s[pos] - '0');
        if (val > 255u) {
            return false;
        }
        ++pos;
    }
    out = static_cast<uint8_t>(val);
    return true;
}

bool QueryLatestLocation(std::string& outLocation) noexcept {
    outLocation.clear();

    std::wstring userAgent = L"ShutterSix/";
    for (const char* p = VICECAM_VERSION_STRING; *p != '\0'; ++p) {
        userAgent.push_back(static_cast<wchar_t>(static_cast<unsigned char>(*p)));
    }

    HINTERNET hSession = WinHttpOpen(
        userAgent.c_str(),
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0);
    if (!hSession) {
        return false;
    }

    (void)WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 4000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"HEAD",
        L"/t12lve/ShutterSix/releases/latest",
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    // Do not follow the 302 redirect: the Location header already holds /releases/tag/vX.Y.Z.
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    (void)WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (WinHttpQueryHeaders(
                hRequest,
                WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                WINHTTP_HEADER_NAME_BY_INDEX,
                &statusCode,
                &statusSize,
                WINHTTP_NO_HEADER_INDEX) &&
            (statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308)) {
            DWORD locBytes = 0;
            WinHttpQueryHeaders(
                hRequest,
                WINHTTP_QUERY_LOCATION,
                WINHTTP_HEADER_NAME_BY_INDEX,
                WINHTTP_NO_OUTPUT_BUFFER,
                &locBytes,
                WINHTTP_NO_HEADER_INDEX);
            if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && locBytes > 0 && locBytes < 4096) {
                std::wstring locW(locBytes / sizeof(wchar_t), L'\0');
                if (WinHttpQueryHeaders(
                        hRequest,
                        WINHTTP_QUERY_LOCATION,
                        WINHTTP_HEADER_NAME_BY_INDEX,
                        locW.data(),
                        &locBytes,
                        WINHTTP_NO_HEADER_INDEX)) {
                    while (!locW.empty() && locW.back() == L'\0') {
                        locW.pop_back();
                    }
                    const int utf8Len = WideCharToMultiByte(
                        CP_UTF8, 0, locW.data(), static_cast<int>(locW.size()), nullptr, 0, nullptr, nullptr);
                    if (utf8Len > 0) {
                        outLocation.resize(static_cast<size_t>(utf8Len));
                        WideCharToMultiByte(
                            CP_UTF8, 0, locW.data(), static_cast<int>(locW.size()),
                            outLocation.data(), utf8Len, nullptr, nullptr);
                        ok = true;
                    }
                }
            }
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

DWORD WINAPI UpdateCheckThreadProc(LPVOID) {
    std::string location;
    if (!QueryLatestLocation(location)) {
        LogMsg("Update check skipped (offline or unavailable)");
        return 0;
    }

    const SemVer remote = ParseReleaseTagFromLocation(location);
    const SemVer current = ParseSemVer(VICECAM_VERSION_STRING);
    if (!remote.valid || !current.valid) {
        LogMsg("Update check skipped (unrecognized release tag)");
        return 0;
    }

    char buf[128]{};
    if (IsNewerVersion(remote, current)) {
        g_latestPacked.store(PackVersion(remote.major, remote.minor, remote.patch), std::memory_order_release);
        std::snprintf(buf, sizeof(buf), "Update available: v%u.%u.%u (installed: v%s)",
                      remote.major, remote.minor, remote.patch, VICECAM_VERSION_STRING);
        LogMsg(buf);
    } else {
        std::snprintf(buf, sizeof(buf), "Up to date (v%s, latest v%u.%u.%u)",
                      VICECAM_VERSION_STRING, remote.major, remote.minor, remote.patch);
        LogMsg(buf);
    }
    return 0;
}

} // namespace

SemVer ParseSemVer(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) {
        text.remove_prefix(1);
    }

    size_t pos = 0;
    SemVer v{};
    if (!ParseUint8Part(text, pos, v.major) || pos >= text.size() || text[pos] != '.') {
        return {};
    }
    ++pos;
    if (!ParseUint8Part(text, pos, v.minor)) {
        return {};
    }
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        if (!ParseUint8Part(text, pos, v.patch)) {
            return {};
        }
    }
    if (pos < text.size() && text[pos] != '-' && text[pos] != '+' && text[pos] != ' ' &&
        text[pos] != '\r' && text[pos] != '\n' && text[pos] != '?' && text[pos] != '#' && text[pos] != '/') {
        return {};
    }
    v.valid = true;
    return v;
}

bool IsNewerVersion(const SemVer& remote, const SemVer& current) noexcept {
    if (!remote.valid || !current.valid) {
        return false;
    }
    if (remote.major != current.major) return remote.major > current.major;
    if (remote.minor != current.minor) return remote.minor > current.minor;
    return remote.patch > current.patch;
}

SemVer ParseReleaseTagFromLocation(std::string_view location) noexcept {
    constexpr std::string_view kNeedle = "/releases/tag/";
    const size_t idx = location.find(kNeedle);
    if (idx == std::string_view::npos) {
        return {};
    }
    return ParseSemVer(location.substr(idx + kNeedle.size()));
}

void StartAsync(bool enabled, LogFn logFn) noexcept {
    if (g_started.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    g_logFn = logFn;
    if (!enabled) {
        LogMsg("Update check disabled (check_updates=0)");
        return;
    }
    if (HANDLE thread = CreateThread(nullptr, 0, UpdateCheckThreadProc, nullptr, 0, nullptr)) {
        CloseHandle(thread);
    }
}

UpdateInfo GetAvailableUpdate() noexcept {
    return UnpackVersion(g_latestPacked.load(std::memory_order_acquire));
}

} // namespace s6::update
