#pragma once

#include "cutout_mask.h"
#include "png_writer.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace shuttersix::capture {

struct ShotDofMetadata {
    bool nativeDisabled = false;
    bool opticalEnabled = false;
    float focusDist = 5.0f;
    float apertureFStop = 2.8f;
};

struct ShotDlss5NrMetadata {
    bool detected = false;
    std::string mode = "off"; // "off", "live", "capture_only"
    bool activeForShot = false;
    float intensity = 1.0f;
    std::string preset = "standard";
    int passes = 1;
    std::string style = "standard";
    float localStructure = 1.0f;
    float localTone = 1.0f;
    float skinStructure = -1.0f;
    bool useAutoMask = true;
    bool multipassCaptureOnly = false;
};

struct ShotLutMetadata {
    std::string name;
    float intensity = 1.0f;
};

struct ShotFisheyeMetadata {
    std::string mode = "off"; // "off", "stereographic", "equidistant", "equisolid"
    float strength = 0.0f;
    bool circular = false;
};

struct ShotAtmosphereMetadata {
    float timeOfDay = 12.0f;
    std::string weather;
    float wetness = 0.0f;
    float puddles = 0.0f;
};

struct ShotMetadata {
    std::string timestamp; // ISO-8601
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t hotsampleWidth = 0;
    uint32_t hotsampleHeight = 0;
    float focalMm = 35.0f;
    float vfovDeg = 50.0f;
    float rollDeg = 0.0f;
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> rotation{0.0f, 0.0f, 0.0f}; // [pitch, yaw, roll]
    float nearClip = 0.1f;

    ShotDofMetadata dof;
    ShotDlss5NrMetadata dlss5Nr;
    ShotLutMetadata lut;
    ShotFisheyeMetadata fisheye;
    ShotAtmosphereMetadata atmosphere;

    std::vector<std::string> filesWritten;
    std::vector<std::string> missing; // requested outputs that this shot could not give, with the reason
};

std::string SerializeShotMetadataJson(const ShotMetadata& meta);

bool WriteShotMetadataJson(const std::filesystem::path& path,
                           const ShotMetadata& meta,
                           std::string* error = nullptr);

// Default root directory: %USERPROFILE%\Pictures\ShutterSix
std::filesystem::path DefaultCaptureRootDir();

// Returns rootDir / "YYYY-MM-DD_HHMMSS" (does not create until first write).
std::filesystem::path BuildSessionFolder(const std::filesystem::path& rootDir = {});

// Formats "shot_0001" .. "shot_9999" (or wider if >9999) + optional suffix (e.g. "_NR_OFF", "_NR_ON").
std::string FormatShotBaseName(uint32_t shotNumber, std::string_view suffix = {});

// Returns ISO-8601 local timestamp string.
std::string CurrentIsoTimestamp();

struct CaptureJob {
    uint32_t shotNumber = 0;                  // 0 = auto-assign sequential number
    std::filesystem::path sessionDir;         // Optional override; empty = writer session dir
    std::string suffix;                       // Optional suffix, e.g. "_NR_OFF" or "_NR_ON"

    uint32_t width = 0;
    uint32_t height = 0;

    std::vector<float> beautyRgba;            // Linear/scRGB float RGBA (w*h*4)
    std::vector<float> depth;                 // Optional float depth buffer (w*h)
    std::vector<float> depthMaskB;            // Optional 2nd frame depth for differential cutout mask
    DifferentialMaskParams maskParams;

    bool writeExr = true;
    bool writeDepthTiff = true;
    bool writeBeautyTiff = false;
    bool writeSdrPng = false;
    TonemapMode sdrTonemap = TonemapMode::AcesFilmic; // PNG and 16-bit TIFF; ClampSrgb keeps an SDR frame as it was
    float sdrExposure = 1.0f;
    bool writeMaskPng = true;
    bool embedMaskInExrAlpha = true;
    bool writeJsonSidecar = true;

    ShotMetadata metadata;
};

struct CaptureResult {
    bool ok = false;
    uint32_t shotNumber = 0;
    std::string baseName;
    std::filesystem::path directory;
    std::vector<std::string> filesWritten;
    std::vector<std::string> missing;
    std::string error;
};

// Synchronously writes a single CaptureJob to disk.
CaptureResult WriteCaptureJobSync(const CaptureJob& job,
                                  const std::filesystem::path& defaultSessionDir,
                                  uint32_t assignedShotNumber);

// Asynchronous off-render-thread capture writer with a bounded queue.
// Never blocks the render thread on Enqueue(); flushes pending jobs cleanly on Shutdown()/dtor.
class AsyncCaptureWriter {
public:
    using CompletionCallback = std::function<void(const CaptureResult&)>;

    explicit AsyncCaptureWriter(size_t maxPendingJobs = 4,
                                const std::filesystem::path& customRootDir = {});
    ~AsyncCaptureWriter();

    AsyncCaptureWriter(const AsyncCaptureWriter&) = delete;
    AsyncCaptureWriter& operator=(const AsyncCaptureWriter&) = delete;
    AsyncCaptureWriter(AsyncCaptureWriter&&) = delete;
    AsyncCaptureWriter& operator=(AsyncCaptureWriter&&) = delete;

    // Non-blocking enqueue. Returns false if the queue is full or writer is shutting down.
    bool Enqueue(CaptureJob&& job);

    // Reserves the next sequential shot number (useful for pairing _NR_OFF / _NR_ON shots).
    uint32_t ReserveShotNumber();

    // Sets a custom root folder. A new session folder starts only when the root changes.
    void SetCustomRootDir(const std::filesystem::path& rootDir);
    void SetSessionDir(const std::filesystem::path& sessionDir);
    std::filesystem::path SessionDir() const;

    void SetCompletionCallback(CompletionCallback cb);

    // Waits until all queued jobs have been written.
    void Flush();

    // Stops accepting new jobs, flushes all pending jobs, and joins the worker thread.
    void Shutdown();

    size_t PendingCount() const;
    uint64_t CompletedCount() const;
    uint64_t FailedCount() const;
    CaptureResult LastResult() const;

private:
    void WorkerLoop();

    const size_t maxPending_;
    mutable std::mutex mutex_;
    std::condition_variable cvWork_;
    std::condition_variable cvIdle_;
    std::deque<CaptureJob> queue_;
    bool stopping_ = false;
    bool activeJob_ = false;

    std::filesystem::path rootDir_;
    std::filesystem::path sessionDir_;
    std::atomic<uint32_t> nextShotNumber_{1};
    std::atomic<uint64_t> completedCount_{0};
    std::atomic<uint64_t> failedCount_{0};
    CaptureResult lastResult_;
    CompletionCallback callback_;

    std::thread worker_;
};

} // namespace shuttersix::capture
