#include "capture_bundle.h"

#include "exr_writer.h"
#include "tiff_writer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace shuttersix::capture {
namespace {

void SetError(std::string* error, const std::string& msg) {
    if (error != nullptr) {
        *error = msg;
    }
}

std::tm GetLocalTimeSafe(std::time_t t) {
    std::tm out{};
#if defined(_WIN32)
    localtime_s(&out, &t);
#else
    localtime_r(&t, &out);
#endif
    return out;
}

std::string FormatSessionTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    const std::tm tm = GetLocalTimeSafe(tt);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%d_%H%M%S");
    return oss.str();
}

std::string ReadEnvString(const char* name) {
#if defined(_WIN32)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr) {
        std::string result(buf);
        std::free(buf);
        return result;
    }
    return {};
#else
    const char* val = std::getenv(name);
    return (val != nullptr) ? std::string(val) : std::string{};
#endif
}

} // namespace

std::string CurrentIsoTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    const std::tm tm = GetLocalTimeSafe(tt);
    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S");
    return oss.str();
}

std::filesystem::path DefaultCaptureRootDir() {
    const std::string userProfile = ReadEnvString("USERPROFILE");
    if (!userProfile.empty()) {
        return std::filesystem::path(userProfile) / "Pictures" / "ShutterSix";
    }
    const std::string home = ReadEnvString("HOME");
    if (!home.empty()) {
        return std::filesystem::path(home) / "Pictures" / "ShutterSix";
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec) {
        return cwd / "ShutterSixCaptures";
    }
    return std::filesystem::path("ShutterSixCaptures");
}

std::filesystem::path BuildSessionFolder(const std::filesystem::path& rootDir) {
    const std::filesystem::path base = rootDir.empty() ? DefaultCaptureRootDir() : rootDir;
    return base / FormatSessionTimestamp();
}

std::string FormatShotBaseName(uint32_t shotNumber, std::string_view suffix) {
    std::ostringstream oss;
    oss << "shot_" << std::setw(4) << std::setfill('0') << shotNumber << suffix;
    return oss.str();
}

std::string SerializeShotMetadataJson(const ShotMetadata& meta) {
    nlohmann::ordered_json j;
    j["timestamp"] = meta.timestamp.empty() ? CurrentIsoTimestamp() : meta.timestamp;
    j["resolution"] = {meta.width, meta.height};
    j["hotsampling_resolution"] = {
        meta.hotsampleWidth > 0 ? meta.hotsampleWidth : meta.width,
        meta.hotsampleHeight > 0 ? meta.hotsampleHeight : meta.height
    };
    j["focal_mm"] = meta.focalMm;
    j["vfov_deg"] = meta.vfovDeg;
    j["roll_deg"] = meta.rollDeg;
    j["position"] = {meta.position[0], meta.position[1], meta.position[2]};
    j["rotation"] = {meta.rotation[0], meta.rotation[1], meta.rotation[2]};
    j["near_clip"] = meta.nearClip;

    j["dof"] = {
        {"native_disabled", meta.dof.nativeDisabled},
        {"optical_enabled", meta.dof.opticalEnabled},
        {"focus_dist", meta.dof.focusDist},
        {"aperture_fstop", meta.dof.apertureFStop}
    };
    j["dlss5_nr"] = {
        {"detected", meta.dlss5Nr.detected},
        {"mode", meta.dlss5Nr.mode},
        {"active_for_shot", meta.dlss5Nr.activeForShot},
        {"intensity", meta.dlss5Nr.intensity},
        {"preset", meta.dlss5Nr.preset},
        {"passes", meta.dlss5Nr.passes},
        {"style", meta.dlss5Nr.style},
        {"local_structure", meta.dlss5Nr.localStructure},
        {"local_tone", meta.dlss5Nr.localTone},
        {"skin_structure", meta.dlss5Nr.skinStructure},
        {"use_auto_mask", meta.dlss5Nr.useAutoMask},
        {"multipass_capture_only", meta.dlss5Nr.multipassCaptureOnly}
    };
    j["lut"] = {
        {"name", meta.lut.name},
        {"intensity", meta.lut.intensity}
    };
    j["fisheye"] = {
        {"mode", meta.fisheye.mode},
        {"strength", meta.fisheye.strength},
        {"circular", meta.fisheye.circular}
    };
    j["atmosphere"] = {
        {"time_of_day", meta.atmosphere.timeOfDay},
        {"weather", meta.atmosphere.weather},
        {"wetness", meta.atmosphere.wetness},
        {"puddles", meta.atmosphere.puddles}
    };
    j["files"] = meta.filesWritten;
    if (!meta.missing.empty()) {
        j["missing"] = meta.missing;
    }
    return j.dump(2);
}

bool WriteShotMetadataJson(const std::filesystem::path& path,
                           const ShotMetadata& meta,
                           std::string* error) {
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            SetError(error, "Failed to create sidecar output directory: " + ec.message());
            return false;
        }
    }

    const std::string text = SerializeShotMetadataJson(meta);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        SetError(error, "Failed to open JSON sidecar for writing: " + path.string());
        return false;
    }
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    ofs.put('\n');
    ofs.flush();
    if (!ofs.good()) {
        SetError(error, "Failed to write JSON sidecar: " + path.string());
        return false;
    }
    return true;
}

CaptureResult WriteCaptureJobSync(const CaptureJob& job,
                                  const std::filesystem::path& defaultSessionDir,
                                  uint32_t assignedShotNumber) {
    CaptureResult result;
    result.shotNumber = assignedShotNumber;
    result.baseName = FormatShotBaseName(assignedShotNumber, job.suffix);
    result.directory = job.sessionDir.empty() ? defaultSessionDir : job.sessionDir;
    result.missing = job.metadata.missing;

    if (job.width == 0 || job.height == 0) {
        result.error = "Capture job dimensions must be non-zero.";
        return result;
    }

    const size_t pixelCount = static_cast<size_t>(job.width) * static_cast<size_t>(job.height);
    const bool hasBeauty = (job.beautyRgba.size() == pixelCount * 4);
    const bool hasDepth = (job.depth.size() == pixelCount);
    const bool hasMaskB = (job.depthMaskB.size() == pixelCount);

    std::error_code ec;
    std::filesystem::create_directories(result.directory, ec);
    if (ec) {
        result.error = "Failed to create capture session folder: " + ec.message();
        return result;
    }

    // Optional differential cutout mask.
    CutoutMaskResult maskResult;
    bool hasComputedMask = false;
    if (hasDepth && hasMaskB && (job.writeMaskPng || job.embedMaskInExrAlpha)) {
        std::string maskErr;
        if (!ComputeDifferentialMask(job.depth.data(), job.depthMaskB.data(),
                                     job.width, job.height, job.maskParams,
                                     maskResult, &maskErr)) {
            result.error = maskErr;
            return result;
        }
        hasComputedMask = true;
        if (maskResult.foregroundPixels == 0) {
            result.missing.push_back("mask: the target is not in the picture");
        }
    }

    auto recordFile = [&](const std::filesystem::path& fullPath) {
        result.filesWritten.push_back(fullPath.filename().string());
    };

    std::string ioErr;

    // 1. Primary 16-bit Half-Float OpenEXR (with optional Z depth & A cutout mask)
    if (job.writeExr && hasBeauty) {
        const auto exrPath = result.directory / (result.baseName + ".exr");
        ExrWriteOptions opts;
        opts.zipCompression = true;
        opts.writeAlpha = true;
        opts.depthChannel = hasDepth ? job.depth.data() : nullptr;
        opts.alphaOverride = (job.embedMaskInExrAlpha && hasComputedMask)
            ? maskResult.alphaF32.data()
            : nullptr;
        if (!WriteExrHalfRgba(exrPath, job.beautyRgba.data(), job.width, job.height, opts, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(exrPath);
    }

    // 2. 16-bit single-channel depth TIFF
    if (job.writeDepthTiff && hasDepth) {
        const auto depthPath = result.directory / (result.baseName + "_depth.tif");
        if (!WriteTiff16DepthFromFloat(depthPath, job.depth.data(),
                                       job.width, job.height, 0.0f, 1.0f, false, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(depthPath);
    }

    // 3. Optional 16-bit RGB beauty TIFF
    if (job.writeBeautyTiff && hasBeauty) {
        std::vector<uint16_t> rgb16;
        if (!TonemapFloatToSrgbU16Rgb(job.beautyRgba.data(), job.width, job.height, job.sdrTonemap,
                                      rgb16, job.sdrExposure, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        const auto tiffPath = result.directory / (result.baseName + ".tif");
        if (!WriteTiff16Rgb(tiffPath, rgb16.data(), job.width, job.height, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(tiffPath);
    }

    // 4. Optional lossless 8-bit SDR PNG
    if (job.writeSdrPng && hasBeauty) {
        const auto pngPath = result.directory / (result.baseName + ".png");
        if (!WritePngSdrFromFloatRgba(pngPath, job.beautyRgba.data(), job.width, job.height,
                                      job.sdrTonemap, job.sdrExposure, false, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(pngPath);
    }

    // 5. Cutout mask PNG
    if (job.writeMaskPng && hasComputedMask) {
        const auto maskPath = result.directory / (result.baseName + "_mask.png");
        if (!WritePngGray8(maskPath, maskResult.alphaU8.data(), job.width, job.height, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(maskPath);
    }

    // 6. JSON sidecar metadata
    if (job.writeJsonSidecar) {
        ShotMetadata meta = job.metadata;
        if (meta.timestamp.empty()) {
            meta.timestamp = CurrentIsoTimestamp();
        }
        if (meta.width == 0) meta.width = job.width;
        if (meta.height == 0) meta.height = job.height;
        const auto jsonPath = result.directory / (result.baseName + ".json");
        meta.missing = result.missing;
        meta.filesWritten = result.filesWritten;
        meta.filesWritten.push_back(jsonPath.filename().string());
        if (!WriteShotMetadataJson(jsonPath, meta, &ioErr)) {
            result.error = ioErr;
            return result;
        }
        recordFile(jsonPath);
    }

    result.ok = true;
    return result;
}

AsyncCaptureWriter::AsyncCaptureWriter(size_t maxPendingJobs,
                                       const std::filesystem::path& customRootDir)
    : maxPending_(std::max<size_t>(1, maxPendingJobs)),
      rootDir_(customRootDir.empty() ? DefaultCaptureRootDir() : customRootDir),
      sessionDir_(BuildSessionFolder(rootDir_)),
      worker_(&AsyncCaptureWriter::WorkerLoop, this) {}

AsyncCaptureWriter::~AsyncCaptureWriter() {
    Shutdown();
}

bool AsyncCaptureWriter::Enqueue(CaptureJob&& job) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_ || queue_.size() >= maxPending_) {
            return false;
        }
        if (job.shotNumber == 0) {
            job.shotNumber = nextShotNumber_.fetch_add(1, std::memory_order_relaxed);
        }
        queue_.push_back(std::move(job));
    }
    cvWork_.notify_one();
    return true;
}

uint32_t AsyncCaptureWriter::ReserveShotNumber() {
    return nextShotNumber_.fetch_add(1, std::memory_order_relaxed);
}

void AsyncCaptureWriter::SetCustomRootDir(const std::filesystem::path& rootDir) {
    std::lock_guard<std::mutex> lock(mutex_);
    const std::filesystem::path root = rootDir.empty() ? DefaultCaptureRootDir() : rootDir;
    if (root == rootDir_) {
        return; // all shots of a session stay in one folder
    }
    rootDir_ = root;
    sessionDir_ = BuildSessionFolder(rootDir_);
}

void AsyncCaptureWriter::SetSessionDir(const std::filesystem::path& sessionDir) {
    std::lock_guard<std::mutex> lock(mutex_);
    sessionDir_ = sessionDir;
}

std::filesystem::path AsyncCaptureWriter::SessionDir() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return sessionDir_;
}

void AsyncCaptureWriter::SetCompletionCallback(CompletionCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = std::move(cb);
}

void AsyncCaptureWriter::Flush() {
    std::unique_lock<std::mutex> lock(mutex_);
    cvIdle_.wait(lock, [this]() { return queue_.empty() && !activeJob_; });
}

void AsyncCaptureWriter::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            // Already shutting down or shut down.
        } else {
            stopping_ = true;
        }
    }
    cvWork_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

size_t AsyncCaptureWriter::PendingCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size() + (activeJob_ ? 1u : 0u);
}

uint64_t AsyncCaptureWriter::CompletedCount() const {
    return completedCount_.load(std::memory_order_relaxed);
}

uint64_t AsyncCaptureWriter::FailedCount() const {
    return failedCount_.load(std::memory_order_relaxed);
}

CaptureResult AsyncCaptureWriter::LastResult() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastResult_;
}

void AsyncCaptureWriter::WorkerLoop() {
    for (;;) {
        CaptureJob job;
        std::filesystem::path defaultSession;
        CompletionCallback cb;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cvWork_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) {
                    break;
                }
                continue;
            }
            job = std::move(queue_.front());
            queue_.pop_front();
            defaultSession = sessionDir_;
            cb = callback_;
            activeJob_ = true;
        }

        const CaptureResult res = WriteCaptureJobSync(job, defaultSession, job.shotNumber);

        if (res.ok) {
            completedCount_.fetch_add(1, std::memory_order_relaxed);
        } else {
            failedCount_.fetch_add(1, std::memory_order_relaxed);
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            lastResult_ = res;
            activeJob_ = false;
            if (queue_.empty()) {
                cvIdle_.notify_all();
            }
        }

        if (cb) {
            cb(res);
        }
    }
}

} // namespace shuttersix::capture
