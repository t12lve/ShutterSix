// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_dlss_nr.h"

#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace s6::pipe::dlss_nr {

namespace {

std::string ToLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string WideToUtf8Lower(const wchar_t* ws) {
    if (!ws || !ws[0]) {
        return {};
    }
    std::string out;
    for (const wchar_t* p = ws; *p; ++p) {
        const wchar_t c = *p;
        out.push_back((c < 128) ? static_cast<char>(std::tolower(static_cast<unsigned char>(c))) : '?');
    }
    return out;
}

bool DetectLoadedNrModule(std::string& outName) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) {
        return false;
    }

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;

    if (Module32FirstW(snap, &me)) {
        do {
            const std::string name = WideToUtf8Lower(me.szModule);
            if (name.find("nvngx_dlssnr") != std::string::npos ||
                name.find("gitc") != std::string::npos ||
                name.find("uplift") != std::string::npos ||
                name.find("renodx_dlss5") != std::string::npos ||
                name.find("dlss5nr") != std::string::npos) {
                outName = name;
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }

    CloseHandle(snap);
    return found;
}

struct TechScanCtx {
    bool found = false;
    reshade::api::effect_technique tech{};
    std::string techName;
};

void ScanTechniqueCallback(reshade::api::effect_runtime* runtime,
                           reshade::api::effect_technique tech,
                           void* userData) {
    auto* ctx = static_cast<TechScanCtx*>(userData);
    if (!ctx || ctx->found) {
        return;
    }
    char nameBuf[256]{};
    runtime->get_technique_name(tech, nameBuf);
    const std::string lower = ToLowerAscii(nameBuf);
    if (lower.find("dlss5") != std::string::npos ||
        lower.find("gitc") != std::string::npos ||
        lower.find("renodx_nr") != std::string::npos ||
        lower.find("neuralrender") != std::string::npos) {
        ctx->found = true;
        ctx->tech = tech;
        ctx->techName = nameBuf;
    }
}

} // namespace

NrStatus DetectRuntime(reshade::api::effect_runtime* runtime) {
    NrStatus status{};
    std::string modName;
    if (DetectLoadedNrModule(modName)) {
        status.moduleDetected = true;
        status.backendName = std::move(modName);
    }

    if (runtime) {
        TechScanCtx scan{};
        runtime->enumerate_techniques(nullptr, &ScanTechniqueCallback, &scan);
        if (scan.found) {
            status.techniqueDetected = true;
            status.nrTechnique = scan.tech;
            status.enabledNow = runtime->get_technique_state(scan.tech);
            if (status.backendName.empty()) {
                status.backendName = std::move(scan.techName);
            } else {
                status.backendName += " + " + scan.techName;
            }
        }
    }

    status.detected = status.moduleDetected || status.techniqueDetected;
    return status;
}

void ApplyMode(reshade::api::effect_runtime* runtime,
               NrStatus& status,
               int32_t nrMode,
               bool forceEnabledForCapture,
               float /*nrIntensity*/) {
    if (!runtime || !status.detected || status.nrTechnique.handle == 0u) {
        status.enabledNow = false;
        return;
    }

    bool shouldEnable = false;
    switch (static_cast<s6::ipc::NrMode>(nrMode)) {
        case s6::ipc::NrMode::Live:
            shouldEnable = true;
            break;
        case s6::ipc::NrMode::CaptureOnly:
            shouldEnable = forceEnabledForCapture;
            break;
        case s6::ipc::NrMode::Off:
        default:
            shouldEnable = false;
            break;
    }

    if (status.enabledNow != shouldEnable) {
        runtime->set_technique_state(status.nrTechnique, shouldEnable);
        status.enabledNow = shouldEnable;
    }
}

} // namespace s6::pipe::dlss_nr
