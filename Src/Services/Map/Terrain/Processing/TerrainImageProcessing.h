// Owns one sleeping CPU worker for terrain image processing, cache persistence and optional diagnostics.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "../TerrainService.h"
#include <MiniMapLib/Services/Map/Terrain/Cache/TerrainCacheIdentity.h>
#include "../ITerrainDataProvider.h"
#include <array>
#include <atomic>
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
    /** Holds only CPU-owned coverage and uncompressed tiles between passes of one logical page. */
    struct TerrainCaptureComposition final
    {
        /** Identifies one half-open claimed run in registered image coordinates. */
        struct Span final
        {
            std::uint32_t Y = 0;
            std::uint32_t BeginX = 0;
            std::uint32_t EndX = 0;
        };
        std::vector<Span> Coverage;
        std::vector<std::vector<std::uint8_t>> Tiles;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        std::vector<Span> DiagnosticCoverage;
        std::vector<std::uint8_t> DiagnosticRgb;
        bool DiagnosticFailed = false;
#endif
    };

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
            std::size_t PassIndex = 0;
            std::unique_ptr<TerrainCaptureComposition> Composition;
            std::size_t PassCount = 1;
            std::shared_ptr<std::atomic_bool> StoreAdmission;
            ITerrainDataProvider::CaptureDefinition Definition;
            Cache::TerrainCacheIdentity CacheIdentity;
            bool DiagnosticPathUnavailable = false;
            std::unique_ptr<std::uint16_t[]> CapturePixels;
            std::size_t CapturePixelCount = 0;
            std::unique_ptr<float[]> SceneDepthPixels;
            std::size_t SceneDepthPixelCount = 0;
            Cache::TerrainFileCache* FileCache = nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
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
            std::size_t CandidateChunkCount = 0;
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

        /** Carries an intermediate composition, a completed immutable page, or a processing failure. */
        struct Result final
        {
            std::uint64_t RequestId = 0;
            std::string WorldId;
            std::uint64_t Generation = 0;
            std::size_t PassIndex = 0;
            std::unique_ptr<TerrainCaptureComposition> Composition;
            Cache::TerrainCacheIdentity CacheIdentity;
            std::shared_ptr<const TerrainImage> Image;
            TerrainService::CacheResult Cache;
            bool ProcessingFailed = false;
            std::string ProcessingError;
            std::vector<std::string> DiagnosticErrors;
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
        using InclusionSpan = TerrainCaptureComposition::Span;

        /** Holds one reusable chunk workspace and the final packed image under construction. */
        struct CaptureChunks final
        {
            std::vector<std::uint8_t> Pixels;
            std::vector<std::uint8_t> EncodedBc1;
            std::vector<std::uint8_t> Occupancy;
            std::vector<std::uint8_t> Payload;
        };

        /** Waits while idle, processes one unlocked job, and publishes one completed result. */
        void Run();
        /** Converts one moved CPU buffer and performs its persistence/diagnostic side effects. */
        static Result Process(Job&& job);
        /** Converts one steady-clock duration to milliseconds for diagnostic result values. */
        static double ElapsedMilliseconds(std::chrono::steady_clock::duration duration) noexcept;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Seals wall-clock measurements after processing, persistence and optional exports have finished. */
        static void FinalizeWorkerTimings(const Job& job, Result& result,
            std::chrono::steady_clock::time_point workerStart);
#endif
        /** Converts and seals the sparse capture, optionally retaining pre-compression RGB for diagnostics. */
        static std::shared_ptr<const TerrainImage> CreateImage(Job& job, Result& result,
            std::vector<std::uint8_t>& diagnosticRgb);
        /** Converts one row band of chunks at a time in Y-major/X-minor order. */
        static bool ConvertCapturePixels(Job& job, Result& result, CaptureChunks& chunks,
            std::vector<std::uint8_t>& diagnosticRgb, std::uint32_t ratio, std::size_t channels);
        /** Generates coverage and subtracts earlier claims before sample conversion. */
        static bool PreparePassSpans(Job& job, Result& result, std::vector<InclusionSpan>& spans);
        /** Builds full row spans for unmasked output or the existing merged inclusion spans. */
        static bool BuildOutputSpans(const ITerrainDataProvider::CaptureDefinition& definition,
            std::uint32_t width, std::uint32_t height, std::vector<InclusionSpan>& spans,
            std::size_t* mergedSpanCount = nullptr, std::size_t* includedPixelCount = nullptr);
        /** Initializes and converts only a chunk whose row band intersects its column range. */
        static void ConvertCaptureChunk(Job& job, Result& result, std::span<const InclusionSpan> spans,
            std::uint32_t left, std::uint32_t top, std::uint32_t ratio, std::size_t channels,
            std::vector<std::uint8_t>& pixels, bool retainPixels);
        /** Preserves established depth classification and clears RGB in the specified source range. */
        static void ApplySceneDepthFloorIsolation(Job& job, std::size_t first, std::size_t count);
        /** Validates HDR and depth layouts before any source sample access. */
        static bool ValidateCapturePixelLayout(const Job& job, std::uint32_t& ratio, std::size_t& channels);
        /** Converts one included output run from complete source footprints to contiguous output RGB(A). */
        static void ConvertCaptureSpan(Job& job, const InclusionSpan& span, std::uint32_t ratio,
            std::size_t channels, std::uint8_t* output);
        /** Averages one source channel in the established sample order before transfer. */
        static double AverageFootprint(const std::uint16_t* source, std::uint32_t width,
            std::uint32_t ratio, double sampleWeight) noexcept;
        /** Appends only encoded chunks with visible RGB, updating the bitmap on success. */
        static bool EncodePayload(TerrainImage::Encoding encoding, std::size_t index,
            std::span<const std::uint8_t> pixels, CaptureChunks& chunks);

        /** Replaces a pass's spans with the portion it owns and records the union for subsequent passes. */
        static void ClaimSpans(std::vector<InclusionSpan>& spans, std::vector<InclusionSpan>& coverage);
        /** Orders spans by row and starting column for coverage union and subtraction. */
        static bool SpanPrecedes(const InclusionSpan& left, const InclusionSpan& right) noexcept;
        /** Merges sorted overlapping or touching spans in place. */
        static void MergeSpans(std::vector<InclusionSpan>& spans);
        /** Determines whether this capture completes the logical page. */
        static bool IsFinalPass(const Job& job) noexcept;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Accumulates opt-in capture-resolution diagnostic pixels using the same coverage precedence. */
        static void AccumulateCaptureDiagnostic(Job& job, Result& result) noexcept;
#endif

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
        /** Converts one tone-curved linear channel using the provider's existing transfer. */
        static std::uint8_t EncodeOutputChannel(double linear, bool sRgb) noexcept;
        /** Persists a completed immutable payload and returns the exact cache operation outcome. */
        static void PersistImage(Job& job, Result& result);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Allocates RGB rows only when explicitly requested for pre-compression BC1 export. */
        static void PrepareDiagnosticRgb(const Job& job, Result& result, std::vector<std::uint8_t>& rgb);
        /** Copies candidate RGB before BC1 encoding or black omission can change its representation. */
        static void CopyDiagnosticChunk(std::span<const std::uint8_t> pixels, std::uint32_t width,
            std::uint32_t left, std::uint32_t top, std::vector<std::uint8_t>& rgb);
        /** Exports optional native/final pre-compression views and records failures as result data. */
        static void ExportPreCompression(Job& job, const TerrainImage& image,
            const std::vector<std::uint8_t>& diagnosticRgb, std::vector<std::uint8_t>& diagnosticRows, Result& result);
        /** Converts and masks the native-resolution HDR samples for the opt-in diagnostic PNG. */
        static void ExportCaptureResolution(Job& job, Result& result);
        /** Copies RGB channels from an existing opaque RGBA8 diagnostic representation. */
        static std::vector<std::uint8_t> CreateRgbPixels(
            std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);
        /** Exports canonical payload bytes and their exact opaque presentation PNG. */
        static void ExportCompletedCapture(const Job& job, const TerrainImage& image,
            std::vector<std::uint8_t>& diagnosticRows, Result& result);
        /** Writes the direct RGBA8 or decoded BC1 presentation PNG. */
        static bool WriteImagePng(const std::filesystem::path& path, const TerrainImage& image,
            std::span<const std::uint8_t> rows);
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
