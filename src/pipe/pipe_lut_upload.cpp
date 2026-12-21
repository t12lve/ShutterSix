// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_lut_upload.h"

#include "../lut/cube_lut.h"
#include "../vicesuite.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace s6::pipe::lut_upload {

namespace {

constexpr const char* kEffectName = "ShutterSix_Optics.fx";

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

void AppendScanned(std::vector<DiscoveredLut>& dst,
                   const std::filesystem::path& dir,
                   std::string_view category) {
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return;
    }
    const auto entries = shuttersix::lut::ScanLutDirectory(dir, category, true);
    for (const auto& e : entries) {
        DiscoveredLut d{};
        d.displayName = e.displayName;
        d.category = std::string(category);
        d.path = e.path;
        d.size = e.size;
        dst.push_back(std::move(d));
    }
}

struct FindTechCtx {
    reshade::api::effect_technique tech{};
};

void FindOpticsTechCallback(reshade::api::effect_runtime* runtime,
                            reshade::api::effect_technique tech,
                            void* userData) {
    auto* ctx = static_cast<FindTechCtx*>(userData);
    if (!ctx || ctx->tech.handle != 0u) {
        return;
    }
    char nameBuf[128]{};
    runtime->get_technique_name(tech, nameBuf);
    if (std::strcmp(nameBuf, "ShutterSix_Optics") == 0) {
        ctx->tech = tech;
    }
}

} // namespace

std::vector<DiscoveredLut> ScanAllLutFolders(const std::filesystem::path& gameDir) {
    std::vector<DiscoveredLut> out;
    const std::filesystem::path appDataRoot = vicesuite::DataDir(L"ShutterSix") / L"luts";
    AppendScanned(out, appDataRoot / L"starter", "Starter");
    AppendScanned(out, appDataRoot / L"ShutterSixPLUS", "ShutterSixPLUS");
    AppendScanned(out, appDataRoot / L"custom", "User");

    if (!gameDir.empty()) {
        const std::filesystem::path localRoot = gameDir / L"ShutterSix" / L"luts";
        AppendScanned(out, localRoot / L"starter", "Starter");
        AppendScanned(out, localRoot / L"ShutterSixPLUS", "ShutterSixPLUS");
        AppendScanned(out, localRoot / L"custom", "User");
    }
    return out;
}

void CacheOpticsUniforms(reshade::api::effect_runtime* runtime, OpticsUniforms& out) {
    out = {};
    if (!runtime) {
        return;
    }

    out.bypassAll = runtime->find_uniform_variable(kEffectName, "S6_BypassAll");
    out.fisheyeMode = runtime->find_uniform_variable(kEffectName, "S6_FisheyeMode");
    out.fisheyeStrength = runtime->find_uniform_variable(kEffectName, "S6_FisheyeStrength");
    out.fisheyeCircular = runtime->find_uniform_variable(kEffectName, "S6_FisheyeCircular");
    out.fisheyeChromatic = runtime->find_uniform_variable(kEffectName, "S6_FisheyeChromatic");
    out.dofEnabled = runtime->find_uniform_variable(kEffectName, "S6_DofEnabled");
    out.dofFocusDist = runtime->find_uniform_variable(kEffectName, "S6_DofFocusDist");
    out.dofAperture = runtime->find_uniform_variable(kEffectName, "S6_DofAperture");
    out.dofFocusPoint = runtime->find_uniform_variable(kEffectName, "S6_DofFocusPoint");
    out.dofUseClickFocus = runtime->find_uniform_variable(kEffectName, "S6_DofUseClickFocus");
    out.dofMaxBlur = runtime->find_uniform_variable(kEffectName, "S6_DofMaxBlur");
    out.lutEnabled = runtime->find_uniform_variable(kEffectName, "S6_LutEnabled");
    out.lutIntensity = runtime->find_uniform_variable(kEffectName, "S6_LutIntensity");
    out.lutSize = runtime->find_uniform_variable(kEffectName, "S6_LutSize");
    out.grainIntensity = runtime->find_uniform_variable(kEffectName, "S6_GrainIntensity");
    out.vignetteIntensity = runtime->find_uniform_variable(kEffectName, "S6_VignetteIntensity");
    out.lutTex = runtime->find_texture_variable(kEffectName, "S6_LutTex");

    FindTechCtx techCtx{};
    runtime->enumerate_techniques(kEffectName, &FindOpticsTechCallback, &techCtx);
    out.opticsTechnique = techCtx.tech;

    out.valid = (out.bypassAll.handle != 0u) || (out.lutTex.handle != 0u) || (out.opticsTechnique.handle != 0u);
}

void PushOpticsUniforms(reshade::api::effect_runtime* runtime,
                        const OpticsUniforms& u,
                        const s6::ipc::ShutterSixIpcBlock& ipc,
                        int activeLutSize,
                        bool lutLoaded,
                        bool bypassForCapture) {
    if (!runtime || !u.valid) {
        return;
    }

    const bool bypass = bypassForCapture || ((ipc.uiFlags & s6::ipc::UiFlags::kBypassAllShaders) != 0u);
    const bool circular = (ipc.fisheyeCircular != 0u);
    const bool dofOn = (ipc.opticalDofEnabled != 0u);
    const bool lutOn = lutLoaded && (ipc.lutIndex >= 0 || ipc.activeLutName[0] != '\0');
    const int32_t lutDim = std::clamp(activeLutSize, 2, shuttersix::lut::kMaxShaderLutDim);

    if (u.bypassAll.handle) {
        runtime->set_uniform_value_bool(u.bypassAll, &bypass, 1);
    }
    if (u.fisheyeMode.handle) {
        runtime->set_uniform_value_int(u.fisheyeMode, &ipc.fisheyeMode, 1);
    }
    if (u.fisheyeStrength.handle) {
        runtime->set_uniform_value_float(u.fisheyeStrength, &ipc.fisheyeStrength, 1);
    }
    if (u.fisheyeCircular.handle) {
        runtime->set_uniform_value_bool(u.fisheyeCircular, &circular, 1);
    }
    if (u.fisheyeChromatic.handle) {
        runtime->set_uniform_value_float(u.fisheyeChromatic, &ipc.fisheyeChromatic, 1);
    }
    if (u.dofEnabled.handle) {
        runtime->set_uniform_value_bool(u.dofEnabled, &dofOn, 1);
    }
    if (u.dofFocusDist.handle) {
        runtime->set_uniform_value_float(u.dofFocusDist, &ipc.dofFocusDist, 1);
    }
    if (u.dofAperture.handle) {
        runtime->set_uniform_value_float(u.dofAperture, &ipc.dofApertureFStop, 1);
    }
    if (u.dofFocusPoint.handle) {
        runtime->set_uniform_value_float(u.dofFocusPoint, ipc.dofFocusUv, 2);
    }
    if (u.dofUseClickFocus.handle) {
        const bool useClickFocus = (ipc.opticalDofEnabled != 0u) &&
            (ipc.dofFocusUv[0] != 0.5f || ipc.dofFocusUv[1] != 0.5f);
        runtime->set_uniform_value_bool(u.dofUseClickFocus, &useClickFocus, 1);
    }
    if (u.dofMaxBlur.handle) {
        const float maxBlur = std::clamp(8.0f / std::max(ipc.dofApertureFStop, 1.2f), 0.5f, 16.0f);
        runtime->set_uniform_value_float(u.dofMaxBlur, &maxBlur, 1);
    }
    if (u.lutEnabled.handle) {
        runtime->set_uniform_value_bool(u.lutEnabled, &lutOn, 1);
    }
    if (u.lutIntensity.handle) {
        runtime->set_uniform_value_float(u.lutIntensity, &ipc.lutIntensity, 1);
    }
    if (u.lutSize.handle) {
        runtime->set_uniform_value_int(u.lutSize, &lutDim, 1);
    }
    if (u.grainIntensity.handle) {
        runtime->set_uniform_value_float(u.grainIntensity, &ipc.grainIntensity, 1);
    }
    if (u.vignetteIntensity.handle) {
        runtime->set_uniform_value_float(u.vignetteIntensity, &ipc.vignetteIntensity, 1);
    }
}

bool LoadAndUploadLut(reshade::api::effect_runtime* runtime,
                      const OpticsUniforms& uniforms,
                      const std::filesystem::path& gameDir,
                      const std::string& requestedName,
                      int& outLutSize,
                      std::string* outError) {
    if (!runtime || uniforms.lutTex.handle == 0u || requestedName.empty()) {
        if (outError) *outError = "LUT texture handle or requested name is missing";
        return false;
    }

    const auto allLuts = ScanAllLutFolders(gameDir);
    std::filesystem::path matchPath;
    for (const auto& entry : allLuts) {
        const std::string fileName = entry.path.filename().string();
        const std::string stem = entry.path.stem().string();
        if (EqualsIgnoreCase(entry.displayName, requestedName) ||
            EqualsIgnoreCase(fileName, requestedName) ||
            EqualsIgnoreCase(stem, requestedName)) {
            matchPath = entry.path;
            break;
        }
    }

    if (matchPath.empty()) {
        std::error_code ec;
        const std::filesystem::path direct(requestedName);
        if (std::filesystem::is_regular_file(direct, ec)) {
            matchPath = direct;
        }
    }

    if (matchPath.empty()) {
        if (outError) *outError = "Requested .cube LUT not found: " + requestedName;
        return false;
    }

    const auto parsed = shuttersix::lut::ParseCubeFile(matchPath);
    if (!parsed.ok) {
        if (outError) *outError = parsed.error;
        return false;
    }

    if (parsed.lut.size > shuttersix::lut::kMaxShaderLutDim) {
        if (outError) *outError = "LUT size exceeds S6_LutTex maximum (65)";
        return false;
    }

    reshade::api::resource_view srv{};
    reshade::api::resource_view srvSrgb{};
    runtime->get_texture_binding(uniforms.lutTex, &srv, &srvSrgb);
    if (srv.handle == 0u) {
        if (outError) *outError = "S6_LutTex resource view is null";
        return false;
    }

    reshade::api::device* device = runtime->get_device();
    if (!device) {
        if (outError) *outError = "ReShade device is null";
        return false;
    }

    const reshade::api::resource texRes = device->get_resource_from_view(srv);
    if (texRes.handle == 0u) {
        if (outError) *outError = "S6_LutTex backing resource is null";
        return false;
    }

    const reshade::api::resource_desc desc = device->get_resource_desc(texRes);
    const bool isHalf = (desc.texture.format == reshade::api::format::r16g16b16a16_float);

    if (isHalf) {
        const auto pixels16 = parsed.lut.PackTo2DStripRGBA16F(
            shuttersix::lut::kShaderLutTexWidth,
            shuttersix::lut::kShaderLutTexHeight);
        reshade::api::subresource_data data{};
        data.data = const_cast<uint16_t*>(pixels16.data());
        data.row_pitch = static_cast<uint32_t>(shuttersix::lut::kShaderLutTexWidth * 4 * sizeof(uint16_t));
        data.slice_pitch = data.row_pitch * static_cast<uint32_t>(shuttersix::lut::kShaderLutTexHeight);
        device->update_texture_region(data, texRes, 0u, nullptr);
    } else {
        const auto pixels8 = parsed.lut.PackTo2DStripRGBA8(
            shuttersix::lut::kShaderLutTexWidth,
            shuttersix::lut::kShaderLutTexHeight);
        reshade::api::subresource_data data{};
        data.data = const_cast<uint8_t*>(pixels8.data());
        data.row_pitch = static_cast<uint32_t>(shuttersix::lut::kShaderLutTexWidth * 4);
        data.slice_pitch = data.row_pitch * static_cast<uint32_t>(shuttersix::lut::kShaderLutTexHeight);
        device->update_texture_region(data, texRes, 0u, nullptr);
    }

    outLutSize = parsed.lut.size;
    return true;
}

} // namespace s6::pipe::lut_upload
