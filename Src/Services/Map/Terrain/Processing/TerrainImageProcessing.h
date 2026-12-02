// Owns one sleeping CPU worker for terrain image processing, cache persistence and optional diagnostics.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "../TerrainService.h"
#include "../Cache/TerrainCacheIdentity.h"
#include "../ITerrainDataProvider.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace Services::Map::Terrain::Cache { class TerrainFileCache; }

namespace Services::Map::Terrain::Processing
{
    /** Owns one worker thread and exchanges at most one terrain processing job and result.
     * Jobs own all CPU inputs; the cache pointer is borrowed from TerrainService and must outlive Stop.
     */
    class TerrainImageProcessing final
    {
    public:
        /** Owns the admitted capture identity and CPU data without retaining gameplay or native objects. */
        struct Job final
        {
            std::uint64_t RequestId = 0;
            std::string WorldId;
            std::uint64_t Generation = 0;
            ITerrainDataProvider::CaptureDefinition Definition;
            Cache::TerrainCacheIdentity CacheIdentity;
            bool DiagnosticPathUnavailable = false;
            std::unique_ptr<std::uint16_t[]> CapturePixels;
            std::size_t CapturePixelCount = 0;
            std::unique_ptr<float[]> SceneDepthPixels;
            std::size_t SceneDepthPixelCount = 0;
            Cache::TerrainFileCache* FileCache = nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            bool IsPerspectiveReference = false;
            bool ExportDiagnostics = false;
            bool RetainPreCompressionPixels = false;
            std::filesystem::path DiagnosticsDirectory;
            std::wstring DiagnosticBaseName;
            std::chrono::steady_clock::time_point DispatchedAt{};
            std::chrono::steady_clock::time_point CaptureAdmissionAt{};
            double GameThreadDispatchMs = 0.0;
#endif
        };

        /** Returns worker measurements for game-thread logging without invoking any logger on the worker. */
        struct Timings final
        {
            double DispatchToStartMs = 0.0;
            double ConversionMs = 0.0;
            double InclusionMaskMs = 0.0;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            double OutputInitializationMs = 0.0;
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            std::size_t MergedInclusionSpanCount = 0;
            std::size_t IncludedPixelCount = 0;
#endif
            double EncodeAndSealMs = 0.0;
            double CpuProcessingMs = 0.0;
            double CachePersistenceMs = 0.0;
            double CacheLockWaitMs = 0.0;
            double CacheLockHeldWorkMs = 0.0;
            double CacheFileOperationMs = 0.0;
            double DiagnosticExportMs = 0.0;
            double AdmissionToCompletionMs = 0.0;
            double WorkerExecutionMs = 0.0;
            double CompletionToAcceptanceMs = 0.0;
            double GameThreadDispatchMs = 0.0;
            double GameThreadAcceptanceMs = 0.0;
        };

        /** Owns one immutable output or a processing failure, exact cache result, and diagnostic outcomes. */
        struct Result final
        {
            std::uint64_t RequestId = 0;
            std::string WorldId;
            std::uint64_t Generation = 0;
            Cache::TerrainCacheIdentity CacheIdentity;
            std::shared_ptr<const TerrainImage> Image;
            TerrainService::CacheResult Cache;
            bool ProcessingFailed = false;
            std::string ProcessingError;
            std::vector<std::string> DiagnosticErrors;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            bool IsPerspectiveReference = false;
            bool PerspectiveReferenceExported = false;
#endif
            Timings Timing;
            std::chrono::steady_clock::time_point CompletedAt{};
        };

        /** Starts the single worker explicitly outside static DLL initialization. */
        TerrainImageProcessing() = default;
        /** Stops and joins the worker before dependent cache/runtime state can be destroyed. */
        ~TerrainImageProcessing();
        /** Prevents duplicating worker, job, or completion ownership. */
        TerrainImageProcessing(const TerrainImageProcessing&) = delete;
        /** Prevents replacing the thread owner. */
        TerrainImageProcessing& operator=(const TerrainImageProcessing&) = delete;

        /** Starts the dormant worker and allows a later restart after a completed Stop. */
        bool Start();
        /** Accepts one owned job only when no job or result occupies the exchange slot. */
        bool TrySubmit(Job&& job);
        /** Moves a completed result without waiting; false means the worker has not completed. */
        bool TryTakeResult(Result& result);
        /** Reports whether the job/result exchange slot is occupied. */
        bool IsBusy() const;
        /** Completes any accepted job, joins the worker, and discards an unobserved result. */
        void Stop();

    private:
        static constexpr double kDepthIsolationRenderingRangeCm = 2097152.0;
        /** Identifies one half-open included pixel run on a single image row. */
        struct InclusionSpan final
        {
            std::uint32_t Y = 0;
            std::uint32_t BeginX = 0;
            std::uint32_t EndX = 0;
        };

        /** Waits while idle, processes one unlocked job, and publishes one completed result. */
        void Run();
        /** Converts one moved CPU buffer and performs its persistence/diagnostic side effects. */
        static Result Process(Job&& job);
        /** Converts one steady-clock duration to milliseconds for diagnostic result values. */
        static double ElapsedMilliseconds(std::chrono::steady_clock::duration duration) noexcept;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Exports one perspective reference result without terrain conversion or cache persistence. */
        static void ProcessPerspectiveReference(Job& job, Result& result,
            std::chrono::steady_clock::time_point workerStart);
        /** Seals wall-clock measurements after processing, persistence and optional exports have finished. */
        static void FinalizeWorkerTimings(const Job& job, Result& result,
            std::chrono::steady_clock::time_point workerStart);
#endif
        /** Converts owned pixels or only included spans, then seals the provider-selected immutable image. */
        static std::shared_ptr<const TerrainImage> CreateImage(Job& job, Result& result,
            std::vector<std::uint8_t>& finalPixels);
        /** Selects the full-image path or the inclusion-span path and records their separate timings. */
        static bool ConvertCapturePixels(Job& job, Result& result,
            std::vector<std::uint8_t>& finalPixels);
        /** Zeros color samples outside the original floor slab before any HDR filtering or downsampling. */
        static bool ApplySceneDepthFloorIsolation(Job& job);
        /** Generates spans, initializes black output, and converts only included output footprints. */
        static bool ConvertMaskedCapturePixels(Job& job, Result& result,
            std::vector<std::uint8_t>& finalPixels);
        /** Converts each integer HDR footprint using the existing transfer and output channel semantics. */
        static bool DownsamplePixels(std::span<const std::uint16_t> capturePixels,
            const ITerrainDataProvider::CaptureDefinition& definition,
            std::vector<std::uint8_t>& finalPixels);
        /** Validates capture/output layout and returns the integer source footprint ratio. */
        static bool ValidateCapturePixelLayout(std::span<const std::uint16_t> capturePixels,
            const ITerrainDataProvider::CaptureDefinition& definition, std::uint32_t& ratio,
            bool& rgba8);
        /** Converts an equal-resolution input without spatial averaging. */
        static void ConvertEqualResolutionPixels(std::span<const std::uint16_t> capturePixels,
            std::size_t pixelCount, bool sRgb, bool rgba8, std::vector<std::uint8_t>& finalPixels);
        /** Averages each integer footprint in linear HDR before the existing output transfer. */
        static void DownsampleIntegerFootprints(std::span<const std::uint16_t> capturePixels,
            std::uint32_t captureWidth, std::uint32_t finalWidth, std::uint32_t finalHeight,
            std::uint32_t ratio, bool sRgb, bool rgba8, std::vector<std::uint8_t>& finalPixels);
        /** Converts only the included spans, preserving the complete HDR footprint per output pixel. */
        static void DownsampleIncludedPixels(std::span<const std::uint16_t> capturePixels,
            std::uint32_t captureWidth, std::uint32_t finalWidth,
            std::uint32_t ratio, bool sRgb, bool rgba8, const std::vector<InclusionSpan>& spans,
            std::vector<std::uint8_t>& finalPixels);
        /** Converts included equal-resolution pixels in span order without searching for their spans. */
        static void ConvertEqualResolutionSpans(std::span<const std::uint16_t> capturePixels,
            std::uint32_t width, bool sRgb, std::size_t outputChannels,
            const std::vector<InclusionSpan>& spans, std::vector<std::uint8_t>& outputPixels);
        /** Averages complete integer HDR footprints for each output pixel in each span. */
        static void DownsampleIntegerFootprintSpans(std::span<const std::uint16_t> capturePixels,
            std::uint32_t captureWidth, std::uint32_t finalWidth, std::uint32_t ratio,
            bool sRgb, bool rgba8, const std::vector<InclusionSpan>& spans,
            std::vector<std::uint8_t>& finalPixels);
        /** Decodes one IEEE binary16 sample with the same finite-value handling as the prior readback. */
        static float DecodeHalfFloat(std::uint16_t sample) noexcept;
        /** Expands binary16 while preserving NaN and infinity for geometric validity checks. */
        static float DecodeHalfFloatIncludingNonfinite(std::uint16_t sample) noexcept;
        /** Generates and merges the exact inclusion union at this image's pixel centers. */
        static bool GenerateInclusionSpans(std::uint32_t width, std::uint32_t height,
            const TerrainImage::Registration& registration,
            std::span<const ITerrainDataProvider::CaptureDefinition::InclusionBox> boxes,
            std::vector<InclusionSpan>& spans,
            std::size_t* mergedSpanCount = nullptr, std::size_t* includedPixelCount = nullptr);
        /** Transforms one box once and appends its exact pixel-center interval for each intersecting row. */
        static bool MarkInclusionBox(const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            const TerrainImage::Registration& registration, std::uint32_t width, std::uint32_t height,
            std::vector<InclusionSpan>& spans);
        /** Finds conservative clipped row bounds for an image-space convex quadrilateral. */
        static bool TryGetInclusionBoxPixelBounds(
            const std::array<TerrainImage::Point, 4>& corners, std::uint32_t height,
            std::uint32_t& minimumY, std::uint32_t& maximumY);
        /** Maps all four oriented box corners through the registration exactly once. */
        static bool GetInclusionBoxImageCorners(
            const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            const TerrainImage::Registration& registration, double cosine, double sine,
            std::array<TerrainImage::Point, 4>& corners);
        /** Finds a conservative horizontal intersection interval for one pixel-center scanline. */
        static bool TryGetInclusionBoxScanlineBounds(
            const std::array<TerrainImage::Point, 4>& corners, std::uint32_t y,
            std::uint32_t width, std::uint32_t height, std::uint32_t& minimumX,
            std::uint32_t& maximumX);
        /** Validates a boundary candidate with the original pixel-center membership predicate. */
        static bool TryGetInclusionBoxRowSpan(
            const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            const TerrainImage::Registration& registration, double cosine, double sine,
            std::uint32_t width, std::uint32_t height, std::uint32_t y, std::uint32_t minimumX,
            std::uint32_t maximumX, InclusionSpan& span);
        /** Initializes contiguous RGB or opaque RGBA output storage to black before span conversion. */
        static void InitializeBlackPixels(std::vector<std::uint8_t>& pixels, std::size_t pixelCount,
            std::size_t outputChannels);
        /** Tests the established half-open local-axis predicate for one output pixel center. */
        static bool IsInsideInclusionBox(TerrainImage::Point worldPoint,
            const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            double cosine, double sine) noexcept;
        /** Encodes or moves the final masked bytes into the canonical output payload. */
        static bool EncodePayload(Job& job, std::vector<std::uint8_t>& finalPixels,
            std::vector<std::uint8_t>& payload, Result& result);
        /** Converts one tone-curved linear channel using the provider's existing transfer. */
        static std::uint8_t EncodeOutputChannel(double linear, bool sRgb) noexcept;
        /** Persists a completed immutable payload and returns the exact cache operation outcome. */
        static void PersistImage(Job& job, Result& result);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Exports optional native/final pre-compression views and records failures as result data. */
        static void ExportPreCompression(Job& job, const TerrainImage& image,
            std::vector<std::uint8_t>& finalPixels, Result& result);
        /** Converts and masks the native-resolution HDR samples for the opt-in diagnostic PNG. */
        static void ExportCaptureResolution(Job& job, Result& result);
        /** Copies RGB channels from an existing opaque RGBA8 diagnostic representation. */
        static std::vector<std::uint8_t> CreateRgbPixels(
            std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);
        /** Exports canonical payload bytes and their exact opaque presentation PNG. */
        static void ExportCompletedCapture(const Job& job, const TerrainImage& image, Result& result);
        /** Writes the direct RGBA8 or decoded BC1 presentation PNG. */
        static bool WriteImagePng(const std::filesystem::path& path, const TerrainImage& image);
        /** Converts packed RGB to opaque RGBA and writes it using the existing WIC codec. */
        static bool WriteRgbPng(const std::filesystem::path& path, std::span<const std::uint8_t> rgb,
            std::uint32_t width, std::uint32_t height);
        /** Encodes and writes one opaque RGBA PNG using the existing per-call WIC codec. */
        static bool WriteRgbaPng(const std::filesystem::path& path, std::span<const std::uint8_t> rgba,
            std::uint32_t width, std::uint32_t height);
        /** Writes one complete diagnostic byte sequence and returns failure without logging. */
        static bool WriteDiagnosticFile(const std::filesystem::path& path,
            std::span<const std::uint8_t> bytes);
        /** Adds a diagnostic failure without changing image or persistence outcome. */
        static void RecordDiagnosticError(Result& result, const char* message) noexcept;
#endif

        mutable std::mutex mutex_;
        std::condition_variable wake_;
        std::optional<Job> job_;
        std::optional<Result> result_;
        std::thread thread_;
        bool started_ = false;
        bool stopping_ = false;
        bool occupied_ = false;
    };
}
#endif
