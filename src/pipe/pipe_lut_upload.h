// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pipe_state.h"

#include <filesystem>
#include <string>
#include <vector>

namespace s6::pipe::lut_upload {

struct DiscoveredLut {
    std::string displayName;
    std::string category;
    std::filesystem::path path;
    int size = 0;
};

// Scans %LOCALAPPDATA%\ShutterSix\luts\{starter,ShutterSixPLUS,custom} and optional game-local folder.
std::vector<DiscoveredLut> ScanAllLutFolders(const std::filesystem::path& gameDir);

// Caches uniform & texture variable handles from ShutterSix_Optics.fx.
void CacheOpticsUniforms(reshade::api::effect_runtime* runtime, OpticsUniforms& out);

// Pushes all S6_* shader uniforms from ShutterSixIpcBlock to ShutterSix_Optics.fx.
void PushOpticsUniforms(reshade::api::effect_runtime* runtime,
                        const OpticsUniforms& uniforms,
                        const s6::ipc::ShutterSixIpcBlock& ipc,
                        int activeLutSize,
                        bool lutLoaded,
                        bool bypassForCapture);

// Hot-loads a .cube LUT matching requestedName (filename or displayName) and uploads into S6_LutTex.
bool LoadAndUploadLut(reshade::api::effect_runtime* runtime,
                      const OpticsUniforms& uniforms,
                      const std::filesystem::path& gameDir,
                      const std::string& requestedName,
                      int& outLutSize,
                      std::string* outError = nullptr);

} // namespace s6::pipe::lut_upload
