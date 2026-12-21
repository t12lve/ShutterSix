// SPDX-License-Identifier: GPL-3.0-or-later
#include "pipe_capture.h"

#include "pipe_dlss_nr.h"
#include "../capture/capture_bundle.h"
#include "../capture/exr_writer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace s6::pipe::capture {

namespace {

std::unique_ptr<shuttersix::capture::AsyncCaptureWriter> g_writer;

shuttersix::capture::AsyncCaptureWriter& EnsureWriter(const std::filesystem::path& customDir) {
    if (!g_writer) {
        g_writer = std::make_unique<shuttersix::capture::AsyncCaptureWriter>(4, customDir);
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
                                uint32_t& outH) {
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

    cmd->barrier(backbuffer, reshade::api::resource_usage::present, reshade::api::resource_usage::copy_source);
    cmd->copy_texture_region(backbuffer, 0u, nullptr, staging, 0u, nullptr);
    cmd->barrier(backbuffer, reshade::api::resource_usage::copy_source, reshade::api::resource_usage::present);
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

bool CaptureDepthFloat(reshade::api::effect_runtime* /*runtime*/,
                       std::vector<float>& outDepth) {
    // ReShade's generic depth buffer is exposed via DEPTH semantic binding;
    // when unavailable or non-mappable, gracefully skip depth output.
    outDepth.clear();
    return false;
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

    job.metadata.dlss5Nr.detected = ctx.nr.detected;
    job.metadata.dlss5Nr.mode = NrModeName(ipc.nrMode);
    job.metadata.dlss5Nr.activeForShot = nrActiveForShot;
    job.metadata.dlss5Nr.intensity = ipc.nrIntensity;

    job.metadata.lut.name = ipc.activeLutName;
    job.metadata.lut.intensity = ipc.lutIntensity;

    job.metadata.fisheye.mode = FisheyeModeName(ipc.fisheyeMode);
    job.metadata.fisheye.strength = ipc.fisheyeStrength;
    job.metadata.fisheye.circular = ipc.fisheyeCircular != 0u;

    job.metadata.atmosphere.timeOfDay = ipc.timeOfDayHours;

    writer.Enqueue(std::move(job));
}

} // namespace

bool IsDepthAvailable(reshade::api::effect_runtime* runtime) {
    if (!runtime) {
        return false;
    }
    const auto tex = runtime->find_texture_variable("ShutterSix_Optics.fx", "S6_LutTex");
    (void)tex;
    // Generic depth availability depends on ReShade's built-in DepthBufferTex binding.
    const auto depthTex = runtime->find_texture_variable("ReShade.fxh", "DepthBufferTex");
    return depthTex.handle != 0u;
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

            const bool dualNr = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u && ctx.nr.detected;
            const bool needWarmup = !dualNr &&
                static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly &&
                ctx.nr.detected;

            if (dualNr) {
                dlss_nr::ApplyMode(runtime, ctx.nr, static_cast<int32_t>(s6::ipc::NrMode::Off), false, ioSnapshot.nrIntensity);
                ctx.captureWaitFrames = 2u;
                ctx.capturePhase = CapturePhase::NrWarmup;
            } else if (needWarmup) {
                dlss_nr::ApplyMode(runtime, ctx.nr, ioSnapshot.nrMode, true, ioSnapshot.nrIntensity);
                ctx.captureWaitFrames = std::max(1u, ioSnapshot.nrWarmupFrames);
                ctx.capturePhase = CapturePhase::NrWarmup;
            } else {
                ctx.capturePhase = CapturePhase::CaptureFrameA;
            }
        }
        return;
    }

    switch (ctx.capturePhase) {
        case CapturePhase::NrWarmup:
            if (ctx.captureWaitFrames > 0u) {
                --ctx.captureWaitFrames;
                return;
            }
            ctx.capturePhase = CapturePhase::CaptureFrameA;
            break;

        case CapturePhase::CaptureFrameA: {
            if (!CaptureBackbufferFloatRgba(runtime, ctx.frameABeautyRgba, ctx.frameAWidth, ctx.frameAHeight)) {
                ioSnapshot.captureErrorCode = -1;
                ioSnapshot.captureAckSeq = ctx.lastCaptureReqSeq;
                ioSnapshot.pipeFlags &= ~s6::ipc::PipeFlags::kCaptureBusy;
                ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
                ctx.capturePhase = CapturePhase::Idle;
                return;
            }
            (void)CaptureDepthFloat(runtime, ctx.frameADepth);

            const bool wantMask = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kMask) != 0u &&
                                  ioSnapshot.maskTarget != static_cast<uint32_t>(s6::ipc::MaskTarget::None) &&
                                  !ctx.frameADepth.empty();
            if (wantMask) {
                ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::HideEntity);
                ctx.captureWaitFrames = 5u;
                ctx.capturePhase = CapturePhase::WaitEntityHidden;
            } else {
                ctx.capturePhase = CapturePhase::SubmitBundle;
            }
            break;
        }

        case CapturePhase::WaitEntityHidden:
            if (ctx.captureWaitFrames > 0u) {
                --ctx.captureWaitFrames;
                return;
            }
            ctx.capturePhase = CapturePhase::CaptureFrameB;
            break;

        case CapturePhase::CaptureFrameB:
            (void)CaptureDepthFloat(runtime, ctx.frameBDepth);
            ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::RestoreEntity);
            ctx.capturePhase = CapturePhase::SubmitBundle;
            break;

        case CapturePhase::DualNrSecondPassWarmup:
            if (ctx.captureWaitFrames > 0u) {
                --ctx.captureWaitFrames;
                return;
            }
            ctx.capturePhase = CapturePhase::DualNrCaptureFrameB;
            break;

        case CapturePhase::DualNrCaptureFrameB: {
            std::vector<float> nrOnBeauty;
            uint32_t w = 0u, h = 0u;
            if (CaptureBackbufferFloatRgba(runtime, nrOnBeauty, w, h)) {
                ctx.frameABeautyRgba = std::move(nrOnBeauty);
                ctx.frameAWidth = w;
                ctx.frameAHeight = h;
                SubmitCaptureJob(ctx, ioSnapshot, "_NR_ON", true);
            }
            dlss_nr::ApplyMode(runtime, ctx.nr, ioSnapshot.nrMode, false, ioSnapshot.nrIntensity);
            ioSnapshot.captureAckSeq = ctx.lastCaptureReqSeq;
            ioSnapshot.pipeFlags &= ~s6::ipc::PipeFlags::kCaptureBusy;
            ioSnapshot.maskPhase = static_cast<uint32_t>(s6::ipc::MaskPhase::Idle);
            ctx.capturePhase = CapturePhase::Idle;
            break;
        }

        case CapturePhase::SubmitBundle: {
            const bool dualNr = (ioSnapshot.captureFlags & s6::ipc::CaptureFlags::kDualNr) != 0u && ctx.nr.detected;
            if (dualNr) {
                SubmitCaptureJob(ctx, ioSnapshot, "_NR_OFF", false);
                dlss_nr::ApplyMode(runtime, ctx.nr, static_cast<int32_t>(s6::ipc::NrMode::Live), true, ioSnapshot.nrIntensity);
                ctx.captureWaitFrames = std::max(1u, ioSnapshot.nrWarmupFrames);
                ctx.capturePhase = CapturePhase::DualNrSecondPassWarmup;
                return;
            }

            const bool nrActive = (static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::Live ||
                                   static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly) &&
                                  ctx.nr.detected;
            SubmitCaptureJob(ctx, ioSnapshot, {}, nrActive);

            if (static_cast<s6::ipc::NrMode>(ioSnapshot.nrMode) == s6::ipc::NrMode::CaptureOnly) {
                dlss_nr::ApplyMode(runtime, ctx.nr, ioSnapshot.nrMode, false, ioSnapshot.nrIntensity);
            }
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

void ShutdownWriter() {
    if (g_writer) {
        g_writer->Shutdown();
        g_writer.reset();
    }
}

} // namespace s6::pipe::capture
