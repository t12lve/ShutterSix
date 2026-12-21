// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_capture.h"

#include "pipe_dlss_nr.h"
#include "../capture/capture_bundle.h"
#include "../capture/exr_writer.h"
#include "../capture/png_writer.h"
#include "../optics/dlss_nr_presets.h"
#include "../ui/rangefinder_ui.h"
#include "../vicesuite.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::pipe::capture {

namespace {

std::unique_ptr<shuttersix::capture::AsyncCaptureWriter> g_writer;

void WriteTextAtomic(const std::filesystem::path& path, const std::string& content) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::filesystem::path tmp = path.wstring() + L".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return;
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good()) {
            return;
        }
    }
    (void)MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void WriteLastCaptureManifest(const shuttersix::capture::CaptureResult& r) {
    const auto dirU8 = r.directory.u8string();
    const std::string dirUtf8(reinterpret_cast<const char*>(dirU8.data()), dirU8.size());
    nlohmann::json j{};
    j["ok"] = r.ok;
    j["shot_number"] = r.shotNumber;
    j["base_name"] = r.baseName;
    j["directory"] = dirUtf8;
    j["files_written"] = r.filesWritten;
    j["missing"] = r.missing;
    j["error"] = r.error;
    j["timestamp"] = shuttersix::capture::CurrentIsoTimestamp();
    const std::filesystem::path outPath = vicesuite::DataDir(L"ShutterSix") / L"mcp_last_capture.json";
    WriteTextAtomic(outPath, j.dump(2));
}

shuttersix::capture::AsyncCaptureWriter& EnsureWriter(const std::filesystem::path& customDir) {
    if (!g_writer) {
        g_writer = std::make_unique<shuttersix::capture::AsyncCaptureWriter>(4, customDir);
        g_writer->SetCompletionCallback([](const shuttersix::capture::CaptureResult& r) {
            WriteLastCaptureManifest(r);
            if (!r.ok) {
                s6::ui::PushToast("SHUTTER", "WRITE FAILED", s6::ui::ToastTone::Neutral);
                reshade::log::message(reshade::log::level::error, ("ShutterSix_Pipe: capture: " + r.error).c_str());
                return;
            }
            const std::string files = std::to_string(r.filesWritten.size()) + " FILES SAVED";
            s6::ui::PushToast("SHUTTER", files.c_str(), s6::ui::ToastTone::Success);
            for (const std::string& m : r.missing) {
                const std::string what = m.substr(0, m.find(':'));
                s6::ui::PushToast("NOT SAVED", what.c_str(), s6::ui::ToastTone::Neutral, m.c_str());
                reshade::log::message(reshade::log::level::warning, ("ShutterSix_Pipe: not saved: " + m).c_str());
            }
        });
    } else if (!customDir.empty()) {
        g_writer->SetCustomRootDir(customDir);
    }
    return *g_writer;
}

float SrgbToLinear(float c) noexcept {
    if (c <= 0.04045f) {
        return c / 12.92f;
    }
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

bool CaptureBackbufferFloatRgba(reshade::api::effect_runtime* runtime,
                                std::vector<float>& outRgba,
                                uint32_t& outW,
                                uint32_t& outH,
                                bool& outIsHdr) {
    if (!runtime) {
        return false;
    }
    reshade::api::device* device = runtime->get_device();
    reshade::api::command_queue* queue = runtime->get_command_queue();
    if (!device || !queue) {
        return false;
    }

    const reshade::api::resource backbuffer = runtime->get_current_back_buffer();
    if (backbuffer.handle == 0u) {
        return false;
    }

    const reshade::api::resource_desc bbDesc = device->get_resource_desc(backbuffer);
    outW = bbDesc.texture.width;
    outH = bbDesc.texture.height;
    if (outW == 0u || outH == 0u) {
        return false;
    }

    reshade::api::resource_desc stagingDesc = bbDesc;
    stagingDesc.type = reshade::api::resource_type::texture_2d;
    stagingDesc.heap = reshade::api::memory_heap::readback;
    stagingDesc.usage = reshade::api::resource_usage::copy_dest;
    stagingDesc.flags = reshade::api::resource_flags::none;

    reshade::api::resource staging{};
    if (!device->create_resource(stagingDesc, nullptr, reshade::api::resource_usage::copy_dest, &staging)) {
        return false;
    }

    reshade::api::command_list* cmd = queue->get_immediate_command_list();
    if (!cmd) {
        device->destroy_resource(staging);
        return false;
    }

    // Called from reshade_finish_effects, where the back buffer is still a render target.
    cmd->barrier(backbuffer, reshade::api::resource_usage::render_target, reshade::api::resource_usage::copy_source);
    cmd->copy_texture_region(backbuffer, 0u, nullptr, staging, 0u, nullptr);
    cmd->barrier(backbuffer, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::render_target);
    queue->flush_immediate_command_list();
    queue->wait_idle();

    reshade::api::subresource_data mapped{};
    if (!device->map_texture_region(staging, 0u, nullptr, reshade::api::map_access::read_only, &mapped) || !mapped.data) {
        device->destroy_resource(staging);
        return false;
    }

    const auto* base = static_cast<const uint8_t*>(mapped.data);
    outRgba.assign(static_cast<std::size_t>(outW) * outH * 4u, 0.0f);
    bool converted = false;

    using Fmt = reshade::api::format;
    outIsHdr = bbDesc.texture.format == Fmt::r16g16b16a16_float || bbDesc.texture.format == Fmt::r10g10b10a2_unorm;
    if (bbDesc.texture.format == Fmt::r16g16b16a16_float) {
        std::vector<uint16_t> tight(static_cast<std::size_t>(outW) * outH * 4u);
        for (uint32_t y = 0; y < outH; ++y) {
            std::memcpy(tight.data() + static_cast<std::size_t>(y) * outW * 4u,
                        base + static_cast<std::size_t>(y) * mapped.row_pitch,
                        static_cast<std::size_t>(outW) * 4u * sizeof(uint16_t));
        }
        converted = shuttersix::capture::ConvertScRgbHalfToLinearRgba(tight.data(), outW, outH, outRgba);
    } else if (bbDesc.texture.format == Fmt::r10g10b10a2_unorm) {
        std::vector<uint32_t> tight(static_cast<std::size_t>(outW) * outH);
        for (uint32_t y = 0; y < outH; ++y) {
            std::memcpy(tight.data() + static_cast<std::size_t>(y) * outW,
                        base + static_cast<std::size_t>(y) * mapped.row_pitch,
                        static_cast<std::size_t>(outW) * sizeof(uint32_t));
        }
        converted = shuttersix::capture::ConvertHdr10R10G10A2ToLinearRgba(tight.data(), outW, outH, outRgba);
    } else if (bbDesc.texture.format == Fmt::r8g8b8a8_unorm ||
               bbDesc.texture.format == Fmt::r8g8b8a8_unorm_srgb ||
               bbDesc.texture.format == Fmt::b8g8r8a8_unorm ||
               bbDesc.texture.format == Fmt::b8g8r8a8_unorm_srgb) {
        const bool isBgra = (bbDesc.texture.format == Fmt::b8g8r8a8_unorm ||
                             bbDesc.texture.format == Fmt::b8g8r8a8_unorm_srgb);
        for (uint32_t y = 0; y < outH; ++y) {
            const uint8_t* row = base + static_cast<std::size_t>(y) * mapped.row_pitch;
            float* dst = outRgba.data() + static_cast<std::size_t>(y) * outW * 4u;
            for (uint32_t x = 0; x < outW; ++x) {
                const float r = row[x * 4u + (isBgra ? 2u : 0u)] / 255.0f;
                const float g = row[x * 4u + 1u] / 255.0f;
                const float b = row[x * 4u + (isBgra ? 0u : 2u)] / 255.0f;
                const float a = row[x * 4u + 3u] / 255.0f;
                dst[x * 4u + 0u] = SrgbToLinear(r);
                dst[x * 4u + 1u] = SrgbToLinear(g);
                dst[x * 4u + 2u] = SrgbToLinear(b);
                dst[x * 4u + 3u] = a;
            }
        }
        converted = true;
    }

    device->unmap_texture_region(staging, 0u);
    device->destroy_resource(staging);
    return converted;
}

// Reads S6_DepthTex (R32F, linear 0..1) that the last pass of ShutterSix_Optics wrote for this frame.
bool CaptureDepthFloat(reshade::api::effect_runtime* runtime,
                       const OpticsUniforms& uniforms,
                       std::vector<float>& outDepth) {
    outDepth.clear();
    if (!IsDepthAvailable(runtime, uniforms) || uniforms.depthTex.handle == 0u) {
        return false;
    }
    reshade::api::device* device = runtime->get_device();
    reshade::api::command_queue* queue = runtime->get_command_queue();
    reshade::api::resource_view srv{}, srvSrgb{};
    runtime->get_texture_binding(uniforms.depthTex, &srv, &srvSrgb);
    if (srv.handle == 0u) {
        return false;
    }
    const reshade::api::resource source = device->get_resource_from_view(srv);
    const reshade::api::resource_desc desc = device->get_resource_desc(source);
    const uint32_t w = desc.texture.width;
    const uint32_t h = desc.texture.height;

    reshade::api::resource staging{};
    if (!device->create_resource(
            reshade::api::resource_desc(w, h, 1, 1, reshade::api::format::r32_float, 1,
                                        reshade::api::memory_heap::readback, reshade::api::resource_usage::copy_dest),
            nullptr, reshade::api::resource_usage::copy_dest, &staging)) {
        return false;
    }
    reshade::api::command_list* cmd = queue->get_immediate_command_list();
    cmd->barrier(source, reshade::api::resource_usage::shader_resource, reshade::api::resource_usage::copy_source);
    cmd->copy_texture_region(source, 0u, nullptr, staging, 0u, nullptr);
    cmd->barrier(source, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::shader_resource);
    queue->flush_immediate_command_list();
    queue->wait_idle();

    reshade::api::subresource_data mapped{};
    const bool ok = device->map_texture_region(staging, 0u, nullptr, reshade::api::map_access::read_only, &mapped) &&
                    mapped.data != nullptr;
    if (ok) {
        outDepth.resize(static_cast<std::size_t>(w) * h);
        for (uint32_t y = 0; y < h; ++y) {
            std::memcpy(outDepth.data() + static_cast<std::size_t>(y) * w,
                        static_cast<const uint8_t*>(mapped.data) + static_cast<std::size_t>(y) * mapped.row_pitch,
                        static_cast<std::size_t>(w) * sizeof(float));
        }
        device->unmap_texture_region(staging, 0u);
    }
    device->destroy_resource(staging);
    return ok;
}

std::string FisheyeModeName(int32_t mode) {
    switch (static_cast<s6::ipc::FisheyeMode>(mode)) {
        case s6::ipc::FisheyeMode::Stereographic: return "stereographic";
        case s6::ipc::FisheyeMode::Equidistant: return "equidistant";
        case s6::ipc::FisheyeMode::Equisolid: return "equisolid";
        case s6::ipc::FisheyeMode::Off:
        default: return "off";
    }
}

std::string NrModeName(int32_t mode) {
    switch (static_cast<s6::ipc::NrMode>(mode)) {
        case s6::ipc::NrMode::Live: return "live";
        case s6::ipc::NrMode::CaptureOnly: return "capture_only";
        case s6::ipc::NrMode::Off:
        default: return "off";
    }
}

s6::optics::NrFilterSettings ExtractNrFilter(const s6::ipc::ShutterSixIpcBlock& ipc) noexcept {
    s6::optics::NrFilterSettings s{};
    s.preset = ipc.nrFilterPreset;
    s.passes = ipc.nrPasses;
    s.style = ipc.nrStyle;
    s.intensity = ipc.nrIntensity;
    s.localStructure = ipc.nrLocalStructure;
    s.localTone = ipc.nrLocalTone;
    s.skinStructure = ipc.nrSkinStructure;
    s6::optics::UnpackNrFilterFlags(ipc.nrFilterFlags, s);
    return s6::optics::SanitizeNrFilterSettings(s);
}

void SubmitCaptureJob(PipeContext& ctx,
                      const s6::ipc::ShutterSixIpcBlock& ipc,
                      const std::string& suffix,
                      bool nrActiveForShot) {
    const std::filesystem::path customDir = (ipc.captureDir[0] != '\0')
        ? std::filesystem::path(ipc.captureDir)
        : std::filesystem::path{};
    auto& writer = EnsureWriter(customDir);

    shuttersix::capture::CaptureJob job{};
    job.shotNumber = ctx.reservedShotNumber;
    job.suffix = suffix;
    job.sdrTonemap = ctx.frameAIsHdr ? shuttersix::capture::TonemapMode::AcesFilmic
                                     : shuttersix::capture::TonemapMode::ClampSrgb;
    job.maskParams.epsilon = 1e-6f; // depth is linear 0..1 over the whole view distance
    job.maskParams.relative = 0.02f;
    job.width = ctx.frameAWidth;
    job.height = ctx.frameAHeight;
    job.beautyRgba = ctx.frameABeautyRgba;
    job.depth = ctx.frameADepth;
    job.depthMaskB = ctx.frameBDepth;

    const uint32_t flags = ipc.captureFlags;
    job.writeExr = (flags & s6::ipc::CaptureFlags::kExr) != 0u || flags == 0u;
    job.writeBeautyTiff = (flags & s6::ipc::CaptureFlags::kTiff) != 0u;
    job.writeSdrPng = (flags & s6::ipc::CaptureFlags::kPng) != 0u;
    job.writeDepthTiff = ((flags & s6::ipc::CaptureFlags::kDepth) != 0u) && !job.depth.empty();
    job.writeMaskPng = ((flags & s6::ipc::CaptureFlags::kMask) != 0u) && !job.depthMaskB.empty();
    job.writeJsonSidecar = (flags & s6::ipc::CaptureFlags::kMetadataJson) != 0u || flags == 0u;

    if ((flags & s6::ipc::CaptureFlags::kDepth) != 0u && job.depth.empty()) {
        job.metadata.missing.push_back("depth: ReShade found no depth buffer");
    }
    if ((flags & s6::ipc::CaptureFlags::kMask) != 0u && job.depthMaskB.empty()) {
        job.metadata.missing.push_back(job.depth.empty() ? "mask: ReShade found no depth buffer"
                                                         : "mask: the game did not hide the target");
    }
    if (!ctx.captureNote.empty()) {
        job.metadata.missing.push_back(ctx.captureNote);
    }

    job.metadata.timestamp = shuttersix::capture::CurrentIsoTimestamp();
    job.metadata.width = ctx.frameAWidth;
    job.metadata.height = ctx.frameAHeight;
    job.metadata.hotsampleWidth = ipc.hotsampleW;
    job.metadata.hotsampleHeight = ipc.hotsampleH;
    job.metadata.focalMm = ipc.focalMm;
    job.metadata.vfovDeg = ipc.vFovDeg;
    job.metadata.rollDeg = ipc.rot[2];
    job.metadata.position = { ipc.pos[0], ipc.pos[1], ipc.pos[2] };
    job.metadata.rotation = { ipc.rot[0], ipc.rot[1], ipc.rot[2] };
    job.metadata.nearClip = ipc.nearClip;

    job.metadata.dof.nativeDisabled = (ipc.uiFlags & s6::ipc::UiFlags::kNativeDofDisabled) != 0u;
    job.metadata.dof.opticalEnabled = ipc.opticalDofEnabled != 0u;
    job.metadata.dof.focusDist = ipc.dofFocusDist;
    job.metadata.dof.apertureFStop = ipc.dofApertureFStop;

    const auto nrFilter = ExtractNrFilter(ipc);
    job.metadata.dlss5Nr.detected = ctx.nr.detected;
    job.metadata.dlss5Nr.mode = NrModeName(ipc.nrMode);
    job.metadata.dlss5Nr.activeForShot = nrActiveForShot;
    job.metadata.dlss5Nr.intensity = nrFilter.intensity;
    job.metadata.dlss5Nr.preset = s6::optics::GetNrFilterPresetMeta(nrFilter.preset).shortId;
    job.metadata.dlss5Nr.passes = static_cast<int>(nrFilter.passes);
    job.metadata.dlss5Nr.style = s6::optics::NrStyleName(nrFilter.style);
    job.metadata.dlss5Nr.localStructure = nrFilter.localStructure;
    job.metadata.dlss5Nr.localTone = nrFilter.localTone;
    job.metadata.dlss5Nr.skinStructure = nrFilter.skinStructure;
    job.metadata.dlss5Nr.useAutoMask = nrFilter.useAutoMask;
    job.metadata.dlss5Nr.multipassCaptureOnly = nrFilter.multipassCaptureOnly;

    job.metadata.lut.name = ipc.activeLutName;
    job.metadata.lut.intensity = ipc.lutIntensity;

    job.metadata.fisheye.mode = FisheyeModeName(ipc.fisheyeMode);
    job.metadata.fisheye.strength = ipc.fisheyeStrength;
    job.metadata.fisheye.circular = ipc.fisheyeCircular != 0u;

    job.metadata.atmosphere.timeOfDay = ipc.timeOfDayHours;
    job.metadata.atmosphere.weather = ctx.weather;
    job.metadata.atmosphere.wetness = ctx.wetness;
    job.metadata.atmosphere.puddles = ctx.puddles;

    if (!writer.Enqueue(std::move(job))) {
        s6::ui::PushToast("SHUTTER", "TOO MANY SHOTS WAITING", s6::ui::ToastTone::Neutral);
    }
}

constexpr uint32_t kNrSettleFrames = 4u;  // game frames before a new strength is on screen
constexpr uint64_t kMaskSettleMs = 150u;  // time for the depth of the next game frames

// Waits for game frames when the game runs Neural Rendering, or for presents when a ReShade technique does.
void BeginNrWait(PipeContext& ctx, uint32_t frames) {
    ctx.captureWaitFrames = ctx.nr.evaluating ? 0u : frames;
    ctx.captureWaitUntilEval = ctx.nr.evaluating ? dlss_nr::EvaluationCount() + frames : 0u;
    ctx.captureDeadlineMs = GetTickCount64() + 5000u;
}

bool NrWaitDone(PipeContext& ctx) {
    if (GetTickCount64() >= ctx.captureDeadlineMs) {
        return true;
    }
    if (ctx.captureWaitFrames > 0u) {
        --ctx.captureWaitFrames;
        return false;
    }
    return dlss_nr::EvaluationCount() >= ctx.captureWaitUntilEval;
}

} // namespace

bool IsDepthAvailable(reshade::api::effect_runtime* runtime, const OpticsUniforms& uniforms) {
    if (!runtime || uniforms.depthSourceTex.handle == 0u) {
        return false;
    }
    reshade::api::resource_view srv{}, srvSrgb{};
    runtime->get_texture_binding(uniforms.depthSourceTex, &srv, &srvSrgb);
    if (srv.handle == 0u) {
        return false;
    }
    // Without a depth buffer ReShade binds a 1x1 placeholder.
    reshade::api::device* device = runtime->get_device();
    const auto desc = device->get_resource_desc(device->get_resource_from_view(srv));
    return desc.texture.width > 1u && desc.texture.height > 1u;
}

void StepCaptureStateMachine(PipeContext& ctx,
                             reshade::api::effect_runtime* runtime,
                             s6::ipc::ShutterSixIpcBlock& ioSnapshot) {
    if (ctx.capturePhase == CapturePhase::Idle) {
        if (ioSnapshot.captureReqSeq != ctx.lastCaptureReqSeq && ioSnapshot.captureReqSeq != 0u) {
            ctx.lastCaptureReqSeq = ioSnapshot.captureReqSeq;
            ioSnapshot.captureErrorCode = 0;
            ioSnapshot.pipeFlags |= s6::ipc::PipeFlags::kCaptureBusy;

            const std::filesystem::path customDir = (ioSnapshot.captureDir[0] != '\0')
                ? std::filesystem::path(ioSnapshot.captureDir)
                : std::filesystem::path{};
            ctx.reservedShotNumber = EnsureWriter(customDir).ReserveShotNumber();
            ctx.dualNrPassIndex = 0u;
            ctx.frameABeautyRgba.clear();
            ctx.frameADepth.clear();
            ctx.frameBDepth.clear();
            ctx.captureNote.clear();
            if (((ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u ||
                 static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly) && !ctx.nr.detected) {
                ctx.captureNote = "dlss 5: the game does not run Neural Rendering";
            }

            const auto nrFilter = ExtractNrFilter(ioSnapshot);
            const bool dualNr = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u && ctx.nr.detected;
            const bool wantCaptureMultipass =
                static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::Live &&
                nrFilter.passes > 1u && nrFilter.multipassCaptureOnly && ctx.nr.detected;
            const bool needWarmup = !dualNr && ctx.nr.detected &&
                (static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly ||
                 wantCaptureMultipass);

            if (dualNr) {
                dlss_nr::ApplySettings(runtime, ctx.nr, static_cast<int32_t>(s6::ipc::NrMode::Off), false, true, nrFilter);
                BeginNrWait(ctx, kNrSettleFrames);
                ctx.capturePhase = CapturePhase::NrWarmup;
            } else if (needWarmup) {
                dlss_nr::ApplySettings(runtime, ctx.nr, ioSnapshot.nrMode, true, true, nrFilter);
                BeginNrWait(ctx, std::max(1u, ioSnapshot.nrWarmupFrames) + kNrSettleFrames);
                ctx.capturePhase = CapturePhase::NrWarmup;
            } else {
                dlss_nr::ApplySettings(runtime, ctx.nr, ioSnapshot.nrMode, false, true, nrFilter);
                ctx.capturePhase = CapturePhase::CaptureFrameA;
            }
        }
        return;
    }

    switch (ctx.capturePhase) {
        case CapturePhase::NrWarmup:
            if (!NrWaitDone(ctx)) {
                return;
            }
            ctx.capturePhase = CapturePhase::CaptureFrameA;
            break;

        case CapturePhase::CaptureFrameA: {
            if (!CaptureBackbufferFloatRgba(runtime, ctx.frameABeautyRgba, ctx.frameAWidth, ctx.frameAHeight,
                                            ctx.frameAIsHdr)) {
                s6::ui::PushToast("SHUTTER", "CAPTURE FAILED", s6::ui::ToastTone::Neutral);
                ioSnapshot.captureErrorCode = -1;
                ioSnapshot.captureAckSeq = ctx.lastCaptureReqSeq;
                ioSnapshot.pipeFlags &= ~s6::ipc::PipeFlags::kCaptureBusy;
                ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
                ctx.capturePhase = CapturePhase::Idle;
                return;
            }
            (void)CaptureDepthFloat(runtime, ctx.uniforms, ctx.frameADepth);

            const bool wantMask = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kMask) != 0u &&
                                  ioSnapshot.maskTarget != static_cast<uint32_t>(s6::ipc::MaskTarget::None) &&
                                  !ctx.frameADepth.empty();
            if (wantMask) {
                ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::HideEntity);
                ctx.captureDeadlineMs = GetTickCount64() + 1000u;
                ctx.captureHiddenAtMs = 0u;
                ctx.capturePhase = CapturePhase::WaitEntityHidden;
            } else {
                ctx.capturePhase = CapturePhase::SubmitBundle;
            }
            break;
        }

        case CapturePhase::WaitEntityHidden:
            // Frame generation presents many times per game frame: wait for the script thread, then for time.
            if (ctx.captureHiddenAtMs == 0u) {
                if (!ctx.asiAck || ctx.maskAck == static_cast<uint32_t>(s6::ipc::MaskPhase::HideEntity)) {
                    ctx.captureHiddenAtMs = GetTickCount64();
                } else if (GetTickCount64() >= ctx.captureDeadlineMs) {
                    ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::RestoreEntity);
                    ctx.capturePhase = CapturePhase::SubmitBundle; // reported as a missing mask
                }
                return;
            }
            if (GetTickCount64() - ctx.captureHiddenAtMs < kMaskSettleMs) {
                return;
            }
            ctx.capturePhase = CapturePhase::CaptureFrameB;
            break;

        case CapturePhase::CaptureFrameB:
            (void)CaptureDepthFloat(runtime, ctx.uniforms, ctx.frameBDepth);
            ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::RestoreEntity);
            ctx.capturePhase = CapturePhase::SubmitBundle;
            break;

        case CapturePhase::DualNrSecondPassWarmup:
            if (!NrWaitDone(ctx)) {
                return;
            }
            ctx.capturePhase = CapturePhase::DualNrCaptureFrameB;
            break;

        case CapturePhase::DualNrCaptureFrameB: {
            std::vector<float> nrOnBeauty;
            uint32_t w = 0u, h = 0u;
            if (CaptureBackbufferFloatRgba(runtime, nrOnBeauty, w, h, ctx.frameAIsHdr)) {
                ctx.frameABeautyRgba = std::move(nrOnBeauty);
                ctx.frameAWidth = w;
                ctx.frameAHeight = h;
                SubmitCaptureJob(ctx, ioSnapshot, "_NR_ON", true);
            }
            dlss_nr::ApplySettings(runtime, ctx.nr, ioSnapshot.nrMode, false, false, ExtractNrFilter(ioSnapshot));
            ioSnapshot.captureAckSeq = ctx.lastCaptureReqSeq;
            ioSnapshot.pipeFlags &= ~s6::ipc::PipeFlags::kCaptureBusy;
            ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
            ctx.capturePhase = CapturePhase::Idle;
            break;
        }

        case CapturePhase::SubmitBundle: {
            const auto nrFilter = ExtractNrFilter(ioSnapshot);
            const bool dualNr = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u && ctx.nr.detected;
            if (dualNr) {
                SubmitCaptureJob(ctx, ioSnapshot, "_NR_OFF", false);
                dlss_nr::ApplySettings(runtime, ctx.nr, static_cast<int32_t>(s6::ipc::NrMode::Live), true, true, nrFilter);
                BeginNrWait(ctx, std::max(1u, ioSnapshot.nrWarmupFrames) + kNrSettleFrames);
                ctx.capturePhase = CapturePhase::DualNrSecondPassWarmup;
                return;
            }

            const bool nrActive = (static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::Live ||
                                   static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly) &&
                                  ctx.nr.detected;
            SubmitCaptureJob(ctx, ioSnapshot, {}, nrActive);

            dlss_nr::ApplySettings(runtime, ctx.nr, ioSnapshot.nrMode, false, false, nrFilter);
            ioSnapshot.captureAckSeq = ctx.lastCaptureReqSeq;
            ioSnapshot.pipeFlags &= ~s6::ipc::PipeFlags::kCaptureBusy;
            ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
            ctx.capturePhase = CapturePhase::Idle;
            break;
        }

        case CapturePhase::Idle:
        default:
            break;
    }
}

namespace {

float MedianOf(std::vector<float>& vals) {
    if (vals.empty()) {
        return 1.0f;
    }
    const std::size_t mid = vals.size() / 2u;
    std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(mid), vals.end());
    return vals[mid];
}

void WriteDepthGridJson(const std::filesystem::path& outPath,
                        const std::vector<float>& depth,
                        uint32_t srcW,
                        uint32_t srcH) {
    nlohmann::json j{};
    if (depth.empty() || srcW == 0u || srcH == 0u ||
        depth.size() < static_cast<std::size_t>(srcW) * static_cast<std::size_t>(srcH)) {
        j["available"] = false;
        WriteTextAtomic(outPath, j.dump());
        return;
    }

    constexpr uint32_t kGridW = 64u;
    constexpr uint32_t kGridH = 36u;
    std::vector<double> grid;
    grid.reserve(static_cast<std::size_t>(kGridW) * kGridH);

    float dMin = 1.0f;
    float dMax = 0.0f;
    for (uint32_t gy = 0; gy < kGridH; ++gy) {
        const uint32_t sy = std::min(srcH - 1u, static_cast<uint32_t>(((gy + 0.5f) / kGridH) * srcH));
        for (uint32_t gx = 0; gx < kGridW; ++gx) {
            const uint32_t sx = std::min(srcW - 1u, static_cast<uint32_t>(((gx + 0.5f) / kGridW) * srcW));
            const float d = std::clamp(depth[static_cast<std::size_t>(sy) * srcW + sx], 0.0f, 1.0f);
            dMin = std::min(dMin, d);
            dMax = std::max(dMax, d);
            grid.push_back(std::round(static_cast<double>(d) * 1000000.0) / 1000000.0);
        }
    }

    // Compute 3x3 rule-of-thirds zone medians + center 5x5 patch median for instant autofocus.
    static constexpr const char* kZoneNames[9] = {
        "top_left", "top_center", "top_right",
        "mid_left", "center",     "mid_right",
        "bot_left", "bot_center", "bot_right",
    };
    nlohmann::json zones = nlohmann::json::object();
    std::vector<float> patch;
    patch.reserve(256u);
    for (int zy = 0; zy < 3; ++zy) {
        for (int zx = 0; zx < 3; ++zx) {
            patch.clear();
            const uint32_t x0 = (static_cast<uint32_t>(zx) * kGridW) / 3u;
            const uint32_t x1 = (static_cast<uint32_t>(zx + 1) * kGridW) / 3u;
            const uint32_t y0 = (static_cast<uint32_t>(zy) * kGridH) / 3u;
            const uint32_t y1 = (static_cast<uint32_t>(zy + 1) * kGridH) / 3u;
            for (uint32_t y = y0; y < y1; ++y) {
                for (uint32_t x = x0; x < x1; ++x) {
                    patch.push_back(static_cast<float>(grid[static_cast<std::size_t>(y) * kGridW + x]));
                }
            }
            zones[kZoneNames[zy * 3 + zx]] = std::round(static_cast<double>(MedianOf(patch)) * 1000000.0) / 1000000.0;
        }
    }

    patch.clear();
    const uint32_t cx = srcW / 2u;
    const uint32_t cy = srcH / 2u;
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const uint32_t sx = static_cast<uint32_t>(std::clamp(static_cast<int>(cx) + dx, 0, static_cast<int>(srcW) - 1));
            const uint32_t sy = static_cast<uint32_t>(std::clamp(static_cast<int>(cy) + dy, 0, static_cast<int>(srcH) - 1));
            patch.push_back(std::clamp(depth[static_cast<std::size_t>(sy) * srcW + sx], 0.0f, 1.0f));
        }
    }

    j["available"] = true;
    j["source_width"] = srcW;
    j["source_height"] = srcH;
    j["grid_width"] = kGridW;
    j["grid_height"] = kGridH;
    j["min"] = std::round(static_cast<double>(dMin) * 1000000.0) / 1000000.0;
    j["max"] = std::round(static_cast<double>(dMax) * 1000000.0) / 1000000.0;
    j["center"] = std::round(static_cast<double>(MedianOf(patch)) * 1000000.0) / 1000000.0;
    j["zones_3x3"] = zones;
    j["grid"] = grid;
    WriteTextAtomic(outPath, j.dump());
}

} // namespace

void StepPreviewRequest(PipeContext& ctx,
                        reshade::api::effect_runtime* runtime,
                        s6::ipc::ShutterSixIpcBlock& ioSnapshot) {
    if (ctx.capturePhase != CapturePhase::Idle) {
        return;
    }
    if (ioSnapshot.previewReqSeq == 0u || ioSnapshot.previewReqSeq == ctx.lastPreviewReqSeq) {
        return;
    }

    ctx.lastPreviewReqSeq = ioSnapshot.previewReqSeq;
    ctx.previewBusy = true;

    std::vector<float> rgba;
    uint32_t srcW = 0u, srcH = 0u;
    bool isHdr = false;
    const std::filesystem::path dataDir = vicesuite::DataDir(L"ShutterSix");
    const std::filesystem::path jpgPath = dataDir / L"mcp_preview.jpg";
    const std::filesystem::path depthPath = dataDir / L"mcp_depth_grid.json";

    if (CaptureBackbufferFloatRgba(runtime, rgba, srcW, srcH, isHdr) && srcW > 0u && srcH > 0u) {
        constexpr uint32_t kMaxPreviewW = 1280u;
        const float scale = (srcW > kMaxPreviewW) ? (static_cast<float>(kMaxPreviewW) / static_cast<float>(srcW)) : 1.0f;
        const uint32_t dstW = std::max(1u, static_cast<uint32_t>(std::lround(srcW * scale)));
        const uint32_t dstH = std::max(1u, static_cast<uint32_t>(std::lround(srcH * scale)));

        std::vector<float> smallRgba(static_cast<std::size_t>(dstW) * dstH * 4u, 0.0f);
        for (uint32_t y = 0; y < dstH; ++y) {
            const float fy = ((static_cast<float>(y) + 0.5f) / static_cast<float>(dstH)) * static_cast<float>(srcH) - 0.5f;
            const uint32_t y0 = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(srcH) - 1));
            const uint32_t y1 = std::min(srcH - 1u, y0 + 1u);
            const float ty = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
            for (uint32_t x = 0; x < dstW; ++x) {
                const float fx = ((static_cast<float>(x) + 0.5f) / static_cast<float>(dstW)) * static_cast<float>(srcW) - 0.5f;
                const uint32_t x0 = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(srcW) - 1));
                const uint32_t x1 = std::min(srcW - 1u, x0 + 1u);
                const float tx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

                const std::size_t i00 = (static_cast<std::size_t>(y0) * srcW + x0) * 4u;
                const std::size_t i10 = (static_cast<std::size_t>(y0) * srcW + x1) * 4u;
                const std::size_t i01 = (static_cast<std::size_t>(y1) * srcW + x0) * 4u;
                const std::size_t i11 = (static_cast<std::size_t>(y1) * srcW + x1) * 4u;
                const std::size_t dstIdx = (static_cast<std::size_t>(y) * dstW + x) * 4u;
                for (std::size_t c = 0; c < 4u; ++c) {
                    const float top = rgba[i00 + c] * (1.0f - tx) + rgba[i10 + c] * tx;
                    const float bot = rgba[i01 + c] * (1.0f - tx) + rgba[i11 + c] * tx;
                    smallRgba[dstIdx + c] = top * (1.0f - ty) + bot * ty;
                }
            }
        }

        std::vector<uint8_t> sdrRgba;
        const auto tm = isHdr ? shuttersix::capture::TonemapMode::AcesFilmic
                              : shuttersix::capture::TonemapMode::ClampSrgb;
        if (shuttersix::capture::TonemapFloatToSdrU8(smallRgba.data(), dstW, dstH, tm, sdrRgba, 1.0f)) {
            std::vector<uint8_t> rgb(static_cast<std::size_t>(dstW) * dstH * 3u);
            for (std::size_t i = 0; i < static_cast<std::size_t>(dstW) * dstH; ++i) {
                rgb[i * 3u + 0u] = sdrRgba[i * 4u + 0u];
                rgb[i * 3u + 1u] = sdrRgba[i * 4u + 1u];
                rgb[i * 3u + 2u] = sdrRgba[i * 4u + 2u];
            }
            const std::filesystem::path tmpJpg = jpgPath.wstring() + L".tmp";
            if (shuttersix::capture::WriteJpegRgb8(tmpJpg, rgb.data(), dstW, dstH, 85)) {
                (void)MoveFileExW(tmpJpg.c_str(), jpgPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            }
        }
    }

    std::vector<float> depth;
    (void)CaptureDepthFloat(runtime, ctx.uniforms, depth);
    WriteDepthGridJson(depthPath, depth, srcW, srcH);

    ctx.previewBusy = false;
    ioSnapshot.previewAckSeq = ioSnapshot.previewReqSeq;
}

void ShutdownWriter() {
    if (g_writer) {
        g_writer->Shutdown();
        g_writer.reset();
    }
}

} // namespace s6::pipe::capture
