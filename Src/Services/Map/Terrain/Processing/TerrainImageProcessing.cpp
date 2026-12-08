// Runs the existing terrain pixel conversion, encoding, cache persistence and optional export off the game thread.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainImageProcessing.h"
#include <MiniMapLib/Services/Map/Terrain/Processing/TerrainBc1Codec.h>
#include <MiniMapLib/Services/Map/Terrain/Cache/TerrainFileCache.h>
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <MiniMapLib/Services/Map/Buildings/Cache/SpritePngCodec.h>
#include <fstream>
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace Services::Map::Terrain::Processing
{
    /** Joins only at owner teardown; ordinary result polling is nonblocking. */
    TerrainImageProcessing::~TerrainImageProcessing()
    {
        Stop();
    }

    /** Starts the dormant worker after plugin initialization, never during static DLL construction. */
    bool TerrainImageProcessing::Start()
    {
        std::lock_guard lock(mutex_);
        if (started_)
            return true;
        stopping_ = false;
        try
        {
            thread_ = std::thread(&TerrainImageProcessing::Run, this);
            started_ = true;
        }
        catch (...)
        {
            return false;
        }
        return true;
    }

    /** Admits exactly one owned job and wakes the sleeping worker. */
    bool TerrainImageProcessing::TrySubmit(Job&& job)
    {
        std::lock_guard lock(mutex_);
        if (!started_ || stopping_ || occupied_)
            return false;
        try
        {
            job_.emplace(std::move(job));
            occupied_ = true;
        }
        catch (...)
        {
            job_.reset();
            return false;
        }
        wake_.notify_one();
        return true;
    }

    /** Moves a ready result out of the slot without waiting for worker completion. */
    bool TerrainImageProcessing::TryTakeResult(Result& result)
    {
        std::lock_guard lock(mutex_);
        if (!result_)
            return false;
        result = std::move(*result_);
        result_.reset();
        occupied_ = false;
        return true;
    }

    /** Reads slot admission under the same short ownership mutex. */
    bool TerrainImageProcessing::IsBusy() const
    {
        std::lock_guard lock(mutex_);
        return occupied_;
    }

    /** Finishes accepted work, then releases the joined thread and any unobserved completion. */
    void TerrainImageProcessing::Stop()
    {
        {
            std::lock_guard lock(mutex_);
            if (!started_)
                return;
            stopping_ = true;
        }
        wake_.notify_one();
        if (thread_.joinable())
            thread_.join();
        std::lock_guard lock(mutex_);
        job_.reset();
        result_.reset();
        occupied_ = false;
        started_ = false;
        stopping_ = false;
    }

    /** Sleeps without a job, processes outside the mutex, and publishes one owned result. */
    void TerrainImageProcessing::Run()
    {
        for (;;)
        {
            std::optional<Job> job;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || job_.has_value(); });
                if (stopping_ && !job_)
                    return;
                job.emplace(std::move(*job_));
                job_.reset();
            }
            Result result;
            try
            {
                result = Process(std::move(*job));
            }
            catch (...)
            {
                result.RequestId = job->RequestId;
                result.WorldId = std::move(job->WorldId);
                result.Generation = job->Generation;
                result.PassIndex = job->PassIndex;
                result.CacheIdentity = std::move(job->CacheIdentity);
                result.ProcessingFailed = true;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                result.CompletedAt = std::chrono::steady_clock::now();
                result.Timing.DispatchToStartMs = ElapsedMilliseconds(result.CompletedAt - job->DispatchedAt);
                result.Timing.AdmissionToCompletionMs = ElapsedMilliseconds(
                    result.CompletedAt - job->CaptureAdmissionAt);
                result.Timing.WorkerExecutionMs = result.Timing.AdmissionToCompletionMs;
                result.Timing.GameThreadDispatchMs = job->GameThreadDispatchMs;
#endif
                try
                {
                    result.ProcessingError = "Terrain processing worker caught an exception.";
                }
                catch (...)
                {
                }
            }
            std::lock_guard lock(mutex_);
            result_.emplace(std::move(result));
        }
    }

    /** Converts one steady-clock duration to milliseconds without consulting shared state. */
    double TerrainImageProcessing::ElapsedMilliseconds(std::chrono::steady_clock::duration duration) noexcept
    {
        return std::chrono::duration<double, std::milli>(duration).count();
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Ends worker wall-clock measurements after every enabled CPU side effect. */
    void TerrainImageProcessing::FinalizeWorkerTimings(const Job& job, Result& result,
        std::chrono::steady_clock::time_point workerStart)
    {
        const auto workerEnd = std::chrono::steady_clock::now();
        result.Timing.AdmissionToCompletionMs = ElapsedMilliseconds(workerEnd - job.CaptureAdmissionAt);
        result.Timing.WorkerExecutionMs = ElapsedMilliseconds(workerEnd - workerStart);
        result.CompletedAt = workerEnd;
    }
#endif

    /** Contains all job exceptions and keeps processing, cache and diagnostic outcomes distinct. */
    TerrainImageProcessing::Result TerrainImageProcessing::Process(Job&& job)
    {
        Result result;
        result.RequestId = job.RequestId;
        result.Generation = job.Generation;
        result.PassIndex = job.PassIndex;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto workerStart = std::chrono::steady_clock::now();
        result.Timing.DispatchToStartMs = ElapsedMilliseconds(workerStart - job.DispatchedAt);
        result.Timing.GameThreadDispatchMs = job.GameThreadDispatchMs;
        if (job.DiagnosticPathUnavailable)
        {
            RecordDiagnosticError(result, "diagnostic path could not be resolved on the game thread");
            job.ExportDiagnostics = false;
        }
#endif
        std::vector<std::uint8_t> diagnosticRgb;
        try
        {
            result.Image = CreateImage(job, result, diagnosticRgb);
            if (!result.Image && !result.Composition)
            {
                result.ProcessingFailed = true;
                result.ProcessingError = "Terrain image conversion, masking or encoding rejected its input.";
            }
        }
        catch (const std::exception&)
        {
            result.ProcessingFailed = true;
            result.ProcessingError = "Terrain image processing raised an exception.";
        }
        catch (...)
        {
            result.ProcessingFailed = true;
            result.ProcessingError = "Terrain image processing raised an unknown exception.";
        }
        PersistImage(job, result);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (result.Image && job.ExportDiagnostics &&
            (!job.StoreAdmission || result.Cache.Status != TerrainService::CacheStatus::Unavailable))
        {
            const auto exportStart = std::chrono::steady_clock::now();
            std::vector<std::uint8_t> diagnosticRows;
            ExportPreCompression(job, *result.Image, diagnosticRgb, diagnosticRows, result);
            ExportCompletedCapture(job, *result.Image, diagnosticRows, result);
            result.Timing.DiagnosticExportMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - exportStart);
        }
        FinalizeWorkerTimings(job, result, workerStart);
#endif
        result.WorldId = std::move(job.WorldId);
        result.CacheIdentity = std::move(job.CacheIdentity);
        return result;
    }

    std::shared_ptr<const TerrainImage> TerrainImageProcessing::CreateImage(
        Job& job, Result& result, std::vector<std::uint8_t>& diagnosticRgb)
    {
        std::uint32_t ratio = 0;
        std::size_t channels = 0;
        if (!ValidateCapturePixelLayout(job, ratio, channels) || job.PassIndex >= job.PassCount ||
            (job.PassIndex != 0 && !job.Composition))
            return nullptr;
        const bool finalPass = IsFinalPass(job);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (finalPass) PrepareDiagnosticRgb(job, result, diagnosticRgb);
        const auto processingStart = std::chrono::steady_clock::now();
#endif
        const auto& definition = job.Definition;
        const auto chunkCount = static_cast<std::size_t>(definition.WidthPixels / TerrainImage::ChunkDimension) *
            (definition.HeightPixels / TerrainImage::ChunkDimension);
        CaptureChunks chunks;
        if (finalPass)
            chunks.Occupancy.resize((chunkCount + 7u) / 8u);
        if (!finalPass && !job.Composition)
        {
            job.Composition = std::make_unique<TerrainCaptureComposition>();
            job.Composition->Tiles.resize(chunkCount);
        }
        if (!ConvertCapturePixels(job, result, chunks, diagnosticRgb, ratio, channels)) return nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (job.Composition && job.ExportDiagnostics && job.RetainPreCompressionPixels &&
            job.Definition.CaptureWidthPixels != definition.WidthPixels)
            AccumulateCaptureDiagnostic(job, result);
#endif
        if (!finalPass)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            result.Timing.CpuProcessingMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - processingStart);
#endif
            result.Composition = std::move(job.Composition);
            return nullptr;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto sealStart = std::chrono::steady_clock::now();
#endif
        auto image = std::make_shared<const TerrainImage>(definition.Source,
            definition.WidthPixels, definition.HeightPixels, definition.ImageRegistration,
            definition.SRgb, definition.OutputEncoding, std::move(chunks.Occupancy), std::move(chunks.Payload));
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto sealed = std::chrono::steady_clock::now();
        result.Timing.EncodeAndSealMs += ElapsedMilliseconds(sealed - sealStart);
        result.Timing.CpuProcessingMs = ElapsedMilliseconds(sealed - processingStart);
#endif
        return image;
    }

    bool TerrainImageProcessing::ConvertCapturePixels(Job& job, Result& result, CaptureChunks& chunks,
        std::vector<std::uint8_t>& diagnosticRgb, std::uint32_t ratio, std::size_t channels)
    {
        const auto& definition = job.Definition;
        std::vector<InclusionSpan> spans;
        if (!PreparePassSpans(job, result, spans)) return false;
#if !MINIMAP_DEVELOPMENT_DIAGNOSTICS
        static_cast<void>(diagnosticRgb);
#endif
        const bool finalPass = IsFinalPass(job);
        constexpr auto dimension = TerrainImage::ChunkDimension;
        const auto allSpans = std::span<const InclusionSpan>(spans);
        std::size_t rowBegin = 0;
        std::size_t index = 0;
        for (std::uint32_t top = 0; top < definition.HeightPixels; top += dimension)
        {
            auto rowEnd = rowBegin;
            while (rowEnd < spans.size() && spans[rowEnd].Y < top + dimension)
                ++rowEnd;
            const auto band = allSpans.subspan(rowBegin, rowEnd - rowBegin);
            for (std::uint32_t left = 0; left < definition.WidthPixels; left += dimension, ++index)
            {
                auto& pixels = job.Composition ? job.Composition->Tiles[index] : chunks.Pixels;
                ConvertCaptureChunk(job, result, band, left, top, ratio, channels, pixels, bool(job.Composition));
                if (!finalPass || pixels.empty()) continue;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                ++result.Timing.CandidateChunkCount;
                if (!diagnosticRgb.empty())
                    CopyDiagnosticChunk(pixels, definition.WidthPixels, left, top, diagnosticRgb);
                const auto encodeStart = std::chrono::steady_clock::now();
#endif
                if (!EncodePayload(definition.OutputEncoding, index, pixels, chunks)) return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                result.Timing.EncodeAndSealMs += ElapsedMilliseconds(std::chrono::steady_clock::now() - encodeStart);
#endif
            }
            rowBegin = rowEnd;
        }
        return true;
    }

    bool TerrainImageProcessing::PreparePassSpans(Job& job, Result& result,
        std::vector<InclusionSpan>& spans)
    {
        const auto& definition = job.Definition;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto spanStart = std::chrono::steady_clock::now();
        if (!BuildOutputSpans(definition, definition.WidthPixels, definition.HeightPixels, spans,
            &result.Timing.MergedInclusionSpanCount, &result.Timing.IncludedPixelCount)) return false;
        result.Timing.InclusionMaskMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - spanStart);
#else
        static_cast<void>(result);
        if (!BuildOutputSpans(definition, definition.WidthPixels, definition.HeightPixels, spans)) return false;
#endif
        if (job.Composition)
        {
            ClaimSpans(spans, job.Composition->Coverage);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            result.Timing.MergedInclusionSpanCount = job.Composition->Coverage.size();
            result.Timing.IncludedPixelCount = 0;
            for (const auto& span : job.Composition->Coverage)
                result.Timing.IncludedPixelCount += span.EndX - span.BeginX;
#endif
        }
        return true;
    }

    bool TerrainImageProcessing::BuildOutputSpans(const ITerrainDataProvider::CaptureDefinition& definition,
        std::uint32_t width, std::uint32_t height, std::vector<InclusionSpan>& spans,
        std::size_t* mergedSpanCount, std::size_t* includedPixelCount)
    {
        if (!definition.InclusionBoxes.empty())
            return GenerateInclusionSpans(width, height, definition.ImageRegistration, definition.InclusionBoxes,
                spans, mergedSpanCount, includedPixelCount);
        spans.reserve(height);
        for (std::uint32_t y = 0; y < height; ++y)
            spans.push_back({y, 0, width});
        return true;
    }

    void TerrainImageProcessing::ConvertCaptureChunk(Job& job, Result& result, std::span<const InclusionSpan> spans,
        std::uint32_t left, std::uint32_t top, std::uint32_t ratio, std::size_t channels,
        std::vector<std::uint8_t>& pixels, bool retainPixels)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto conversionStart = std::chrono::steady_clock::now();
        double initializationMs = 0.0;
#else
        static_cast<void>(result);
#endif
        constexpr auto dimension = TerrainImage::ChunkDimension;
        if (!retainPixels) pixels.clear();
        for (const auto& span : spans)
        {
            const auto begin = (std::max)(left, span.BeginX);
            const auto end = (std::min)(left + dimension, span.EndX);
            if (begin >= end) continue;
            if (pixels.empty())
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                const auto initializationStart = std::chrono::steady_clock::now();
#endif
                InitializeBlackPixels(pixels, dimension * dimension, channels);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                initializationMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - initializationStart);
#endif
            }
            const auto destination = (static_cast<std::size_t>(span.Y - top) * dimension + begin - left) * channels;
            ConvertCaptureSpan(job, {span.Y, begin, end}, ratio, channels, pixels.data() + destination);
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        result.Timing.OutputInitializationMs += initializationMs;
        result.Timing.ConversionMs += ElapsedMilliseconds(
            std::chrono::steady_clock::now() - conversionStart) - initializationMs;
#endif
    }

    bool TerrainImageProcessing::ValidateCapturePixelLayout(const Job& job, std::uint32_t& ratio,
        std::size_t& channels)
    {
        const auto& definition = job.Definition;
        const auto captureWidth = definition.CaptureWidthPixels;
        const auto captureHeight = definition.CaptureHeightPixels;
        const auto width = definition.WidthPixels;
        const auto height = definition.HeightPixels;
        if (!job.CapturePixels || !TerrainImage::IsValidSourceDimensions(width, height) ||
            !TerrainImage::IsValidSourceDimensions(captureWidth, captureHeight) ||
            !TerrainImage::CalculateByteCount(width, height, definition.OutputEncoding) ||
            captureWidth < width || captureHeight < height || captureWidth % width || captureHeight % height ||
            captureWidth / width != captureHeight / height)
            return false;
        const auto sourcePixels = static_cast<std::size_t>(captureWidth) * captureHeight;
        if (sourcePixels > (std::numeric_limits<std::size_t>::max)() / 4u ||
            job.CapturePixelCount != sourcePixels * 4u ||
            (definition.IsolateFloorBySceneDepth && (!job.SceneDepthPixels ||
                job.SceneDepthPixelCount != sourcePixels || !definition.CaptureBounds.IsValid())))
            return false;
        ratio = captureWidth / width;
        channels = definition.OutputEncoding == TerrainImage::Encoding::Rgba8 ? 4u : 3u;
        return true;
    }

    void TerrainImageProcessing::ApplySceneDepthFloorIsolation(Job& job, std::size_t first, std::size_t count)
    {
        const auto& bounds = job.Definition.CaptureBounds;
        for (std::size_t pixel = first; pixel < first + count; ++pixel)
        {
            const float deviceDepth = job.SceneDepthPixels[pixel];
            const double sceneDistanceCm = (1.0 - static_cast<double>(deviceDepth)) *
                kDepthIsolationRenderingRangeCm;
            const double worldZ = bounds.Maximum.Z - sceneDistanceCm;
            if (std::isfinite(deviceDepth) && deviceDepth > 0.0f && deviceDepth <= 1.0f &&
                std::isfinite(worldZ) && worldZ >= bounds.Minimum.Z && worldZ <= bounds.Maximum.Z)
                continue;
            const std::size_t colorSample = pixel * 4u;
            job.CapturePixels[colorSample] = 0;
            job.CapturePixels[colorSample + 1u] = 0;
            job.CapturePixels[colorSample + 2u] = 0;
        }
    }

    void TerrainImageProcessing::ConvertCaptureSpan(Job& job, const InclusionSpan& span, std::uint32_t ratio,
        std::size_t channels, std::uint8_t* output)
    {
        const auto width = job.Definition.CaptureWidthPixels;
        const auto first = static_cast<std::size_t>(span.Y * ratio) * width + span.BeginX * ratio;
        const auto length = span.EndX - span.BeginX;
        if (job.Definition.IsolateFloorBySceneDepth)
        {
            for (std::size_t row = 0; row < ratio; ++row)
                ApplySceneDepthFloorIsolation(job, first + row * width, length * ratio);
        }
        const auto* source = job.CapturePixels.get() + first * 4u;
        const double sampleWeight = 1.0 / static_cast<double>(ratio * ratio);
        for (std::uint32_t x = 0; x < length; ++x)
        {
            for (std::size_t channel = 0; channel < 3u; ++channel)
            {
                const double linear = ratio == 1u ? DecodeHalfFloat(source[channel]) :
                    AverageFootprint(source + channel, width, ratio, sampleWeight);
                output[channel] = EncodeOutputChannel(linear, job.Definition.SRgb);
            }
            source += ratio * 4u;
            output += channels;
        }
    }

    double TerrainImageProcessing::AverageFootprint(const std::uint16_t* source, std::uint32_t width,
        std::uint32_t ratio, double sampleWeight) noexcept
    {
        double total = 0.0;
        for (std::size_t y = 0; y < ratio; ++y)
            for (std::size_t x = 0; x < ratio; ++x)
                total += DecodeHalfFloat(source[(y * width + x) * 4u]);
        return total * sampleWeight;
    }

    /** Fills contiguous output bytes with black and sets opaque alpha for RGBA8. */
    void TerrainImageProcessing::InitializeBlackPixels(std::vector<std::uint8_t>& pixels,
        std::size_t pixelCount, std::size_t outputChannels)
    {
        pixels.assign(pixelCount * outputChannels, 0);
        if (outputChannels != 4u)
            return;
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
            pixels[pixel * outputChannels + 3u] = 255;
    }

    /** Expands one IEEE binary16 sample to float without changing nonfinite values. */
    float TerrainImageProcessing::DecodeHalfFloatIncludingNonfinite(std::uint16_t sample) noexcept
    {
        const std::uint32_t sign = static_cast<std::uint32_t>(sample & 0x8000u) << 16u;
        std::uint32_t exponent = (sample >> 10u) & 0x1fu;
        std::uint32_t mantissa = sample & 0x03ffu;
        std::uint32_t bits = sign;
        if (exponent == 0u)
        {
            if (mantissa != 0u)
            {
                std::int32_t unbiasedExponent = -14;
                while ((mantissa & 0x0400u) == 0u)
                {
                    mantissa <<= 1u;
                    --unbiasedExponent;
                }
                mantissa &= 0x03ffu;
                bits |= static_cast<std::uint32_t>(unbiasedExponent + 127) << 23u;
                bits |= mantissa << 13u;
            }
        }
        else if (exponent == 0x1fu)
        {
            bits |= 0x7f800000u | (mantissa << 13u);
        }
        else
        {
            bits |= (exponent + (127u - 15u)) << 23u;
            bits |= mantissa << 13u;
        }
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    /** Preserves the existing color conversion rule that nonfinite HDR samples contribute black. */
    float TerrainImageProcessing::DecodeHalfFloat(std::uint16_t sample) noexcept
    {
        const float value = DecodeHalfFloatIncludingNonfinite(sample);
        return std::isfinite(value) ? value : 0.0f;
    }

    bool TerrainImageProcessing::IsFinalPass(const Job& job) noexcept
    {
        return job.PassIndex + 1u == job.PassCount;
    }

    bool TerrainImageProcessing::SpanPrecedes(const InclusionSpan& left, const InclusionSpan& right) noexcept
    {
        return left.Y < right.Y || (left.Y == right.Y && left.BeginX < right.BeginX);
    }

    void TerrainImageProcessing::MergeSpans(std::vector<InclusionSpan>& spans)
    {
        std::size_t mergedCount = 0;
        for (const auto& span : spans)
        {
            if (mergedCount != 0 && spans[mergedCount - 1u].Y == span.Y &&
                span.BeginX <= spans[mergedCount - 1u].EndX)
            {
                spans[mergedCount - 1u].EndX = (std::max)(spans[mergedCount - 1u].EndX, span.EndX);
                continue;
            }
            spans[mergedCount++] = span;
        }
        spans.resize(mergedCount);
    }

    void TerrainImageProcessing::ClaimSpans(std::vector<InclusionSpan>& spans,
        std::vector<InclusionSpan>& coverage)
    {
        if (coverage.empty())
        {
            coverage = spans;
            return;
        }
        std::vector<InclusionSpan> uncovered;
        auto previous = coverage.begin();
        for (const auto& span : spans)
        {
            while (previous != coverage.end() && (previous->Y < span.Y ||
                (previous->Y == span.Y && previous->EndX <= span.BeginX)))
                ++previous;
            auto begin = span.BeginX;
            for (auto part = previous; part != coverage.end() && part->Y == span.Y &&
                part->BeginX < span.EndX && begin < span.EndX; ++part)
            {
                if (begin < part->BeginX)
                    uncovered.push_back({span.Y, begin, part->BeginX});
                begin = (std::max)(begin, part->EndX);
            }
            if (begin < span.EndX)
                uncovered.push_back({span.Y, begin, span.EndX});
        }
        if (!uncovered.empty())
        {
            std::vector<InclusionSpan> united;
            united.reserve(coverage.size() + uncovered.size());
            std::merge(coverage.begin(), coverage.end(), uncovered.begin(), uncovered.end(),
                std::back_inserter(united), SpanPrecedes);
            MergeSpans(united);
            coverage = std::move(united);
        }
        spans = std::move(uncovered);
    }

    /** Builds and merges the exact pixel-center union without a dense coverage image. */
    bool TerrainImageProcessing::GenerateInclusionSpans(std::uint32_t width, std::uint32_t height,
        const TerrainImage::Registration& registration,
        std::span<const ITerrainDataProvider::CaptureDefinition::InclusionBox> boxes,
        std::vector<InclusionSpan>& spans, std::size_t* mergedSpanCount,
        std::size_t* includedPixelCount)
    {
        if (boxes.empty())
            return true;
        if (!registration.IsValid() || width == 0 || height == 0 ||
            static_cast<std::size_t>(width) > (std::numeric_limits<std::size_t>::max)() / height)
            return false;
        spans.clear();
        for (const auto& box : boxes)
        {
            if (!box.IsValid())
                return false;
            if (!MarkInclusionBox(box, registration, width, height, spans))
                return false;
        }
        std::sort(spans.begin(), spans.end(), SpanPrecedes);
        MergeSpans(spans);
        std::size_t includedPixels = 0;
        for (const auto& span : spans)
            includedPixels += span.EndX - span.BeginX;
        if (mergedSpanCount)
            *mergedSpanCount = spans.size();
        if (includedPixelCount)
            *includedPixelCount = includedPixels;
        return true;
    }

    /** Transforms a box once, then appends at most one validated span for each intersecting row. */
    bool TerrainImageProcessing::MarkInclusionBox(
        const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
        const TerrainImage::Registration& registration, std::uint32_t width, std::uint32_t height,
        std::vector<InclusionSpan>& spans)
    {
        const double cosine = std::cos(box.OrientationRadians);
        const double sine = std::sin(box.OrientationRadians);
        std::array<TerrainImage::Point, 4> corners{};
        if (!GetInclusionBoxImageCorners(box, registration, cosine, sine, corners))
            return false;
        std::uint32_t minimumY = 0;
        std::uint32_t maximumY = 0;
        if (!TryGetInclusionBoxPixelBounds(corners, height, minimumY, maximumY))
            return false;
        for (std::uint32_t y = minimumY; y < maximumY; ++y)
        {
            std::uint32_t minimumX = 0;
            std::uint32_t maximumX = 0;
            if (!TryGetInclusionBoxScanlineBounds(corners, y, width, height, minimumX, maximumX))
                continue;
            InclusionSpan span{};
            if (TryGetInclusionBoxRowSpan(box, registration, cosine, sine, width, height, y,
                minimumX, maximumX, span))
                spans.push_back(span);
        }
        return true;
    }

    /** Maps the quadrilateral's vertical extent to a clipped conservative pixel-center row range. */
    bool TerrainImageProcessing::TryGetInclusionBoxPixelBounds(
        const std::array<TerrainImage::Point, 4>& corners, std::uint32_t height,
        std::uint32_t& minimumY, std::uint32_t& maximumY)
    {
        double minimumV = (std::numeric_limits<double>::max)();
        double maximumV = (std::numeric_limits<double>::lowest)();
        for (const auto& corner : corners)
        {
            minimumV = (std::min)(minimumV, corner.Y);
            maximumV = (std::max)(maximumV, corner.Y);
        }
        if (maximumV <= 0.0 || minimumV >= 1.0)
        {
            minimumY = maximumY = 0;
            return true;
        }
        const double firstRow = std::floor((std::max)(0.0, minimumV) * height - 0.5) - 1.0;
        const double endRow = std::ceil((std::min)(1.0, maximumV) * height - 0.5) + 2.0;
        minimumY = static_cast<std::uint32_t>((std::max)(0.0, firstRow));
        maximumY = static_cast<std::uint32_t>((std::min)(static_cast<double>(height), endRow));
        return true;
    }

    /** Maps each oriented corner through the inverse affine registration once. */
    bool TerrainImageProcessing::GetInclusionBoxImageCorners(
        const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
        const TerrainImage::Registration& registration, double cosine, double sine,
        std::array<TerrainImage::Point, 4>& corners)
    {
        for (std::uint32_t corner = 0; corner < 4; ++corner)
        {
            const double localX = corner & 1u ? box.HalfExtents.X : -box.HalfExtents.X;
            const double localY = corner & 2u ? box.HalfExtents.Y : -box.HalfExtents.Y;
            const TerrainImage::Point world{box.Center.X + cosine * localX - sine * localY,
                box.Center.Y + sine * localX + cosine * localY};
            const auto image = registration.WorldToImage(world);
            if (!image)
                return false;
            corners[corner] = *image;
        }
        return true;
    }

    /** Intersects one horizontal pixel-center scanline with the transformed convex quadrilateral. */
    bool TerrainImageProcessing::TryGetInclusionBoxScanlineBounds(
        const std::array<TerrainImage::Point, 4>& corners, std::uint32_t y,
        std::uint32_t width, std::uint32_t height, std::uint32_t& minimumX,
        std::uint32_t& maximumX)
    {
        const std::array<std::uint32_t, 4> perimeter{0, 1, 3, 2};
        const double scanV = (static_cast<double>(y) + 0.5) / height;
        double leftU = (std::numeric_limits<double>::max)();
        double rightU = (std::numeric_limits<double>::lowest)();
        bool intersects = false;
        for (std::size_t edge = 0; edge < perimeter.size(); ++edge)
        {
            const auto& first = corners[perimeter[edge]];
            const auto& second = corners[perimeter[(edge + 1u) % perimeter.size()]];
            if (first.Y == second.Y)
            {
                if (scanV == first.Y)
                {
                    leftU = (std::min)(leftU, (std::min)(first.X, second.X));
                    rightU = (std::max)(rightU, (std::max)(first.X, second.X));
                    intersects = true;
                }
                continue;
            }
            if (scanV < (std::min)(first.Y, second.Y) || scanV > (std::max)(first.Y, second.Y))
                continue;
            const double fraction = (scanV - first.Y) / (second.Y - first.Y);
            const double intersectionU = (1.0 - fraction) * first.X + fraction * second.X;
            if (!std::isfinite(intersectionU))
                return false;
            leftU = (std::min)(leftU, intersectionU);
            rightU = (std::max)(rightU, intersectionU);
            intersects = true;
        }
        if (!intersects || rightU < 0.0 || leftU > 1.0)
            return false;
        const double firstCenter = (std::max)(0.0, leftU) * width - 0.5;
        const double lastCenter = (std::min)(1.0, rightU) * width - 0.5;
        const double begin = (std::max)(0.0, std::floor(firstCenter) - 2.0);
        const double end = (std::min)(static_cast<double>(width), std::ceil(lastCenter) + 3.0);
        minimumX = static_cast<std::uint32_t>(begin);
        maximumX = static_cast<std::uint32_t>(end);
        return minimumX < maximumX;
    }

    /** Uses the legacy predicate on a fixed boundary neighborhood to settle half-open endpoints. */
    bool TerrainImageProcessing::TryGetInclusionBoxRowSpan(
        const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
        const TerrainImage::Registration& registration, double cosine, double sine,
        std::uint32_t width, std::uint32_t height, std::uint32_t y, std::uint32_t minimumX,
        std::uint32_t maximumX, InclusionSpan& span)
    {
        const std::uint32_t candidateWidth = maximumX - minimumX;
        const std::uint32_t firstSearchEnd = candidateWidth <= 16u
            ? maximumX : minimumX + 8u;
        const double normalizedY = (static_cast<double>(y) + 0.5) / height;
        std::uint32_t firstX = maximumX;
        for (std::uint32_t x = minimumX; x < firstSearchEnd; ++x)
        {
            const auto world = registration.ImageToWorld((static_cast<double>(x) + 0.5) / width,
                normalizedY);
            if (IsInsideInclusionBox(world, box, cosine, sine))
            {
                firstX = x;
                break;
            }
        }
        if (firstX == maximumX)
            return false;
        const std::uint32_t lastSearchBegin = candidateWidth <= 16u
            ? minimumX : maximumX - 8u;
        std::uint32_t lastX = minimumX;
        for (std::uint32_t x = maximumX; x > lastSearchBegin;)
        {
            --x;
            const auto world = registration.ImageToWorld((static_cast<double>(x) + 0.5) / width,
                normalizedY);
            if (IsInsideInclusionBox(world, box, cosine, sine))
            {
                lastX = x;
                break;
            }
        }
        if (lastX < firstX)
            return false;
        span = {y, firstX, lastX + 1u};
        return true;
    }

    /** Applies the existing half-open oriented local-axis predicate. */
    bool TerrainImageProcessing::IsInsideInclusionBox(TerrainImage::Point point,
        const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
        double cosine, double sine) noexcept
    {
        const double deltaX = point.X - box.Center.X;
        const double deltaY = point.Y - box.Center.Y;
        const double localX = cosine * deltaX + sine * deltaY;
        const double localY = -sine * deltaX + cosine * deltaY;
        return -box.HalfExtents.X <= localX && localX < box.HalfExtents.X &&
            -box.HalfExtents.Y <= localY && localY < box.HalfExtents.Y;
    }

    bool TerrainImageProcessing::EncodePayload(TerrainImage::Encoding encoding, std::size_t index,
        std::span<const std::uint8_t> pixels, CaptureChunks& chunks)
    {
        auto payload = pixels;
        if (encoding == TerrainImage::Encoding::Bc1)
        {
            constexpr auto dimension = TerrainImage::ChunkDimension;
            if (!TerrainBc1Codec::EncodeRgb(pixels, dimension, dimension, dimension * 3u, chunks.EncodedBc1))
                return false;
            payload = chunks.EncodedBc1;
            if (TerrainBc1Codec::IsOpaqueBlack(payload)) return true;
        }
        else
        {
            std::size_t pixel = 0;
            for (; pixel < payload.size(); pixel += 4u)
                if (payload[pixel] || payload[pixel + 1u] || payload[pixel + 2u])
                    break;
            if (pixel == payload.size()) return true;
        }
        chunks.Payload.insert(chunks.Payload.end(), payload.begin(), payload.end());
        chunks.Occupancy[index / 8u] |= static_cast<std::uint8_t>(1u << (index % 8u));
        return true;
    }

    /** Converts one bounded tone-curved linear channel to its canonical output byte. */
    std::uint8_t TerrainImageProcessing::EncodeOutputChannel(double linear, bool sRgb) noexcept
    {
        const double bounded = (std::clamp)(linear, 0.0, 1.0);
        const double encoded = !sRgb ? bounded : bounded <= 0.0031308
            ? bounded * 12.92 : 1.055 * std::pow(bounded, 1.0 / 2.4) - 0.055;
        return static_cast<std::uint8_t>(std::lround(encoded * 255.0));
    }

    /** Persists the immutable payload through the existing synchronized file-cache owner. */
    void TerrainImageProcessing::PersistImage(Job& job, Result& result)
    {
        if (!result.Image)
            return;
        try
        {
            if (!job.CacheIdentity.IsValid() || !job.FileCache)
            {
                result.Cache.Status = TerrainService::CacheStatus::InvalidInput;
                return;
            }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            Cache::TerrainFileCache::StoreTiming timing;
            const auto start = std::chrono::steady_clock::now();
            result.Cache = job.FileCache->StorePage(job.CacheIdentity, *result.Image, nullptr, job.StoreAdmission.get(),
                &timing);
            result.Timing.CachePersistenceMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - start);
            result.Timing.CacheLockWaitMs = timing.LockWaitMs;
            result.Timing.CacheLockHeldWorkMs = timing.LockHeldWorkMs;
            result.Timing.CacheFileOperationMs = timing.FileOperationMs;
#else
            result.Cache = job.FileCache->StorePage(job.CacheIdentity, *result.Image, nullptr, job.StoreAdmission.get());
#endif
        }
        catch (...)
        {
            result.Cache = {TerrainService::CacheStatus::WriteFailure};
        }
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    void TerrainImageProcessing::AccumulateCaptureDiagnostic(Job& job, Result& result) noexcept
    {
        auto& composition = *job.Composition;
        if (composition.DiagnosticFailed) return;
        try
        {
            const auto width = job.Definition.CaptureWidthPixels;
            const auto height = job.Definition.CaptureHeightPixels;
            std::vector<InclusionSpan> spans;
            if (!BuildOutputSpans(job.Definition, width, height, spans))
                throw std::runtime_error("invalid composition diagnostic mask");
            ClaimSpans(spans, composition.DiagnosticCoverage);
            if (composition.DiagnosticRgb.empty())
                composition.DiagnosticRgb.resize(static_cast<std::size_t>(width) * height * 3u);
            for (const auto& span : spans)
            {
                const auto offset = (static_cast<std::size_t>(span.Y) * width + span.BeginX) * 3u;
                ConvertCaptureSpan(job, span, 1u, 3u, composition.DiagnosticRgb.data() + offset);
            }
        }
        catch (...)
        {
            composition.DiagnosticFailed = true;
            RecordDiagnosticError(result, "composed capture-resolution diagnostic failed");
        }
    }

    void TerrainImageProcessing::PrepareDiagnosticRgb(const Job& job, Result& result,
        std::vector<std::uint8_t>& rgb)
    {
        if (!job.ExportDiagnostics || !job.RetainPreCompressionPixels ||
            job.Definition.OutputEncoding != TerrainImage::Encoding::Bc1)
            return;
        try
        {
            rgb.resize(static_cast<std::size_t>(job.Definition.WidthPixels) * job.Definition.HeightPixels * 3u);
        }
        catch (...)
        {
            RecordDiagnosticError(result, "pre-compression RGB diagnostic allocation failed");
        }
    }

    void TerrainImageProcessing::CopyDiagnosticChunk(std::span<const std::uint8_t> pixels,
        std::uint32_t width, std::uint32_t left, std::uint32_t top, std::vector<std::uint8_t>& rgb)
    {
        constexpr auto dimension = TerrainImage::ChunkDimension;
        constexpr auto rowBytes = dimension * 3u;
        for (std::size_t row = 0; row < dimension; ++row)
        {
            const auto destination = ((top + row) * width + left) * 3u;
            std::copy_n(pixels.data() + row * rowBytes, rowBytes, rgb.data() + destination);
        }
    }

    /** Exports the opt-in pre-compression views from the job's owned capture and final pixels. */
    void TerrainImageProcessing::ExportPreCompression(Job& job, const TerrainImage& image,
        const std::vector<std::uint8_t>& diagnosticRgb, std::vector<std::uint8_t>& diagnosticRows, Result& result)
    {
        if (!job.RetainPreCompressionPixels)
            return;
        try
        {
            std::filesystem::create_directories(job.DiagnosticsDirectory);
            std::vector<std::uint8_t> rgbaRgb;
            auto finalRgb = std::span<const std::uint8_t>(diagnosticRgb);
            if (image.GetEncoding() == TerrainImage::Encoding::Rgba8)
            {
                diagnosticRows = image.ReconstructRows();
                rgbaRgb = CreateRgbPixels(diagnosticRows, image.GetWidthPixels(), image.GetHeightPixels());
                finalRgb = rgbaRgb;
            }
            if (!finalRgb.empty() && !WriteRgbPng(job.DiagnosticsDirectory / (job.DiagnosticBaseName + L".png"), finalRgb,
                image.GetWidthPixels(), image.GetHeightPixels()))
                RecordDiagnosticError(result, "final pre-compression PNG export failed");
            if (!job.Composition)
                ExportCaptureResolution(job, result);
            else if (job.Composition->DiagnosticFailed)
                RecordDiagnosticError(result, "composed capture-resolution PNG unavailable");
            else if (!WriteRgbPng(job.DiagnosticsDirectory / (job.DiagnosticBaseName + L"_CaptureResolution.png"),
                    job.Definition.CaptureWidthPixels == image.GetWidthPixels() ?
                        finalRgb : std::span<const std::uint8_t>(job.Composition->DiagnosticRgb),
                    job.Definition.CaptureWidthPixels,
                    job.Definition.CaptureHeightPixels))
                RecordDiagnosticError(result, "composed capture-resolution PNG export failed");
        }
        catch (...)
        {
            RecordDiagnosticError(result, "pre-compression diagnostic export failed");
        }
    }

    /** Converts and exports owned HDR samples using the same floor inclusion mask as terrain processing. */
    void TerrainImageProcessing::ExportCaptureResolution(Job& job, Result& result)
    {
        try
        {
            const auto width = job.Definition.CaptureWidthPixels;
            const auto height = job.Definition.CaptureHeightPixels;
            std::vector<InclusionSpan> spans;
            if (!BuildOutputSpans(job.Definition, width, height, spans))
            {
                RecordDiagnosticError(result, "capture-resolution diagnostic mask failed");
                return;
            }
            // The input layout was validated before the successful image was sealed.
            std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3u);
            for (const auto& span : spans)
            {
                const auto destination = (static_cast<std::size_t>(span.Y) * width + span.BeginX) * 3u;
                ConvertCaptureSpan(job, span, 1u, 3u, rgb.data() + destination);
            }
            const auto path = job.DiagnosticsDirectory / (job.DiagnosticBaseName + L"_CaptureResolution.png");
            if (!WriteRgbPng(path, rgb, width, height))
                RecordDiagnosticError(result, "capture-resolution PNG export failed");
        }
        catch (...)
        {
            RecordDiagnosticError(result, "capture-resolution diagnostic export failed");
        }
    }

    /** Creates the retained RGB diagnostic representation without changing the canonical output. */
    std::vector<std::uint8_t> TerrainImageProcessing::CreateRgbPixels(
        std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height)
    {
        if (rgba.size() != static_cast<std::size_t>(width) * height * 4u)
            throw std::runtime_error("invalid diagnostic RGBA pixels");
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3u);
        for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel)
        {
            rgb[pixel * 3u] = rgba[pixel * 4u];
            rgb[pixel * 3u + 1u] = rgba[pixel * 4u + 1u];
            rgb[pixel * 3u + 2u] = rgba[pixel * 4u + 2u];
        }
        return rgb;
    }

    /** Exports canonical bytes and a presentation PNG, preserving separate diagnostic error outcomes. */
    void TerrainImageProcessing::ExportCompletedCapture(const Job& job, const TerrainImage& image,
        std::vector<std::uint8_t>& diagnosticRows, Result& result)
    {
        try
        {
            std::filesystem::create_directories(job.DiagnosticsDirectory);
            const bool bc1 = image.GetEncoding() == TerrainImage::Encoding::Bc1;
            const auto suffix = bc1 ? L".bc1" : L".rgba8";
            const auto rawPath = job.DiagnosticsDirectory / (job.DiagnosticBaseName + suffix);
            if (diagnosticRows.empty())
                diagnosticRows = image.ReconstructRows();
            if (!WriteDiagnosticFile(rawPath, diagnosticRows))
                RecordDiagnosticError(result, "canonical terrain diagnostic file write failed");
            if (!WriteImagePng(job.DiagnosticsDirectory / (job.DiagnosticBaseName + suffix + L".png"),
                image, diagnosticRows))
                RecordDiagnosticError(result, "canonical terrain diagnostic PNG export failed");
        }
        catch (...)
        {
            RecordDiagnosticError(result, "canonical terrain diagnostic export failed");
        }
    }

    /** Writes an opaque presentation PNG, decoding only the existing BC1 representation. */
    bool TerrainImageProcessing::WriteImagePng(const std::filesystem::path& path, const TerrainImage& image,
        std::span<const std::uint8_t> rows)
    {
        std::vector<std::uint8_t> decoded;
        std::span<const std::uint8_t> rgba;
        if (image.GetEncoding() == TerrainImage::Encoding::Bc1)
        {
            if (!TerrainBc1Codec::Decode(rows, image.GetWidthPixels(),
                image.GetHeightPixels(), decoded, true))
                return false;
            rgba = decoded;
        }
        else
            rgba = rows;
        return WriteRgbaPng(path, rgba, image.GetWidthPixels(), image.GetHeightPixels());
    }

    /** Converts RGB input to opaque RGBA and writes a PNG with the existing WIC encoder. */
    bool TerrainImageProcessing::WriteRgbPng(const std::filesystem::path& path,
        std::span<const std::uint8_t> rgb, std::uint32_t width, std::uint32_t height)
    {
        if (!TerrainImage::IsValidSourceDimensions(width, height) ||
            rgb.size() != static_cast<std::size_t>(width) * height * 3u)
            return false;
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4u);
        for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel)
        {
            rgba[pixel * 4u] = rgb[pixel * 3u];
            rgba[pixel * 4u + 1u] = rgb[pixel * 3u + 1u];
            rgba[pixel * 4u + 2u] = rgb[pixel * 3u + 2u];
            rgba[pixel * 4u + 3u] = 255;
        }
        return WriteRgbaPng(path, rgba, width, height);
    }

    /** Encodes opaque RGBA and writes the resulting PNG bytes without accessing the logger. */
    bool TerrainImageProcessing::WriteRgbaPng(const std::filesystem::path& path,
        std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height)
    {
        std::vector<std::uint8_t> png;
        const auto encoded = Services::Map::Buildings::Cache::SpritePngCodec::Encode(rgba, width, height, png);
        return encoded.Status == Services::Map::Buildings::Cache::SpritePngCodec::ResultStatus::Complete &&
            WriteDiagnosticFile(path, png);
    }

    /** Writes one complete diagnostic file with call-local stream ownership. */
    bool TerrainImageProcessing::WriteDiagnosticFile(const std::filesystem::path& path,
        std::span<const std::uint8_t> bytes)
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (!output)
            return false;
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.close();
        return static_cast<bool>(output);
    }

    /** Contains diagnostic-error allocation failures and never changes the canonical result. */
    void TerrainImageProcessing::RecordDiagnosticError(Result& result, const char* message) noexcept
    {
        try
        {
            result.DiagnosticErrors.emplace_back(message);
        }
        catch (...)
        {
        }
    }
#endif
}
#endif
