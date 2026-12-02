// Runs the existing terrain pixel conversion, encoding, cache persistence and optional export off the game thread.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainImageProcessing.h"
#include "TerrainBc1Codec.h"
#include "../Cache/TerrainFileCache.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "Services/Map/Buildings/Cache/SpritePngCodec.h"
#include <fstream>
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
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
                result.CacheIdentity = std::move(job->CacheIdentity);
                result.ProcessingFailed = true;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                result.IsPerspectiveReference = job->IsPerspectiveReference;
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
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        result.IsPerspectiveReference = job.IsPerspectiveReference;
        const auto workerStart = std::chrono::steady_clock::now();
        result.Timing.DispatchToStartMs = ElapsedMilliseconds(workerStart - job.DispatchedAt);
        result.Timing.GameThreadDispatchMs = job.GameThreadDispatchMs;
        if (job.DiagnosticPathUnavailable)
        {
            RecordDiagnosticError(result, "diagnostic path could not be resolved on the game thread");
            job.ExportDiagnostics = false;
        }
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (job.IsPerspectiveReference)
        {
            ProcessPerspectiveReference(job, result, workerStart);
            result.WorldId = std::move(job.WorldId);
            result.CacheIdentity = std::move(job.CacheIdentity);
            return result;
        }
#endif
        std::vector<std::uint8_t> finalPixels;
        try
        {
            result.Image = CreateImage(job, result, finalPixels);
            if (!result.Image)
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
        if (result.Image && job.ExportDiagnostics)
        {
            const auto exportStart = std::chrono::steady_clock::now();
            ExportPreCompression(job, *result.Image, finalPixels, result);
            ExportCompletedCapture(job, *result.Image, result);
            result.Timing.DiagnosticExportMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - exportStart);
        }
        FinalizeWorkerTimings(job, result, workerStart);
#endif
        result.WorldId = std::move(job.WorldId);
        result.CacheIdentity = std::move(job.CacheIdentity);
        return result;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Writes the perspective PNG and completes worker timing without constructing a terrain image. */
    void TerrainImageProcessing::ProcessPerspectiveReference(Job& job, Result& result,
        std::chrono::steady_clock::time_point workerStart)
    {
        if (!job.DiagnosticPathUnavailable)
            ExportCaptureResolution(job, result);
        result.PerspectiveReferenceExported = result.DiagnosticErrors.empty();
        if (!result.PerspectiveReferenceExported)
        {
            result.ProcessingFailed = true;
            result.ProcessingError = "Perspective reference PNG export failed.";
        }
        FinalizeWorkerTimings(job, result, workerStart);
    }
#endif

    /** Processes only owned CPU pixels and constructs the provider-selected immutable image. */
    std::shared_ptr<const TerrainImage> TerrainImageProcessing::CreateImage(
        Job& job, Result& result, std::vector<std::uint8_t>& finalPixels)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto processingStart = std::chrono::steady_clock::now();
#endif
        if (!ConvertCapturePixels(job, result, finalPixels))
            return nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto encodeStart = std::chrono::steady_clock::now();
#endif
        std::vector<std::uint8_t> payload;
        if (!EncodePayload(job, finalPixels, payload, result))
            return nullptr;
        auto image = std::make_shared<const TerrainImage>(job.Definition.Source,
            job.Definition.WidthPixels, job.Definition.HeightPixels, job.Definition.ImageRegistration,
            job.Definition.SRgb, job.Definition.OutputEncoding, std::move(payload));
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto sealed = std::chrono::steady_clock::now();
        result.Timing.EncodeAndSealMs = ElapsedMilliseconds(sealed - encodeStart);
        result.Timing.CpuProcessingMs = ElapsedMilliseconds(sealed - processingStart);
#endif
        return image;
    }

    /** Selects the unchanged unmasked conversion or optimized included-span conversion. */
    bool TerrainImageProcessing::ConvertCapturePixels(Job& job, Result& result,
        std::vector<std::uint8_t>& finalPixels)
    {
        if (!job.CapturePixels)
            return false;
        if (job.Definition.IsolateFloorBySceneDepth && !ApplySceneDepthFloorIsolation(job))
            return false;
        const auto capturePixels = std::span<const std::uint16_t>(
            job.CapturePixels.get(), job.CapturePixelCount);
        if (job.Definition.InclusionBoxes.empty())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            const auto conversionStart = std::chrono::steady_clock::now();
#endif
            if (!DownsamplePixels(capturePixels, job.Definition, finalPixels))
                return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            result.Timing.ConversionMs = ElapsedMilliseconds(
                std::chrono::steady_clock::now() - conversionStart);
#endif
            return true;
        }
        return ConvertMaskedCapturePixels(job, result, finalPixels);
    }

    /** Rejects background and out-of-slab opaque surfaces before any color filtering or downsampling. */
    bool TerrainImageProcessing::ApplySceneDepthFloorIsolation(Job& job)
    {
        if (!job.Definition.IsolateFloorBySceneDepth || !job.CapturePixels || !job.SceneDepthPixels ||
            job.CapturePixelCount == 0 ||
            job.Definition.CaptureWidthPixels == 0 || job.Definition.CaptureHeightPixels == 0 ||
            !job.Definition.CaptureBounds.IsValid())
            return false;
        const std::size_t pixelCount = static_cast<std::size_t>(job.Definition.CaptureWidthPixels) *
            job.Definition.CaptureHeightPixels;
        if (pixelCount > (std::numeric_limits<std::size_t>::max)() / 4u ||
            job.CapturePixelCount != pixelCount * 4u || job.SceneDepthPixelCount != pixelCount)
            return false;
        const auto& bounds = job.Definition.CaptureBounds;
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
        {
            const float deviceDepth = job.SceneDepthPixels[pixel];
            const double sceneDistanceCm = (1.0 - static_cast<double>(deviceDepth)) *
                kDepthIsolationRenderingRangeCm;
            const double worldZ = bounds.Maximum.Z - sceneDistanceCm;
            if (std::isfinite(deviceDepth) && deviceDepth > 0.0f && deviceDepth <= 1.0f &&
                std::isfinite(worldZ) &&
                worldZ >= bounds.Minimum.Z && worldZ <= bounds.Maximum.Z)
                continue;
            const std::size_t colorSample = pixel * 4u;
            job.CapturePixels[colorSample] = 0;
            job.CapturePixels[colorSample + 1u] = 0;
            job.CapturePixels[colorSample + 2u] = 0;
        }
        return true;
    }

    /** Builds the image's own merged spans before initialization and HDR pixel conversion. */
    bool TerrainImageProcessing::ConvertMaskedCapturePixels(Job& job, Result& result,
        std::vector<std::uint8_t>& finalPixels)
    {
#if !MINIMAP_DEVELOPMENT_DIAGNOSTICS
        static_cast<void>(result);
#endif
        const auto capturePixels = std::span<const std::uint16_t>(
            job.CapturePixels.get(), job.CapturePixelCount);
        std::uint32_t ratio = 0;
        bool rgba8 = false;
        if (!ValidateCapturePixelLayout(capturePixels, job.Definition, ratio, rgba8))
            return false;
        std::vector<InclusionSpan> spans;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto spanStart = std::chrono::steady_clock::now();
        const bool spansGenerated = GenerateInclusionSpans(job.Definition.WidthPixels,
            job.Definition.HeightPixels, job.Definition.ImageRegistration,
            job.Definition.InclusionBoxes, spans, &result.Timing.MergedInclusionSpanCount,
            &result.Timing.IncludedPixelCount);
#else
        const bool spansGenerated = GenerateInclusionSpans(job.Definition.WidthPixels,
            job.Definition.HeightPixels, job.Definition.ImageRegistration,
            job.Definition.InclusionBoxes, spans);
#endif
        if (!spansGenerated)
            return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        result.Timing.InclusionMaskMs = ElapsedMilliseconds(
            std::chrono::steady_clock::now() - spanStart);
        const auto initializationStart = std::chrono::steady_clock::now();
#endif
        const std::size_t pixelCount = static_cast<std::size_t>(
            job.Definition.WidthPixels) * job.Definition.HeightPixels;
        InitializeBlackPixels(finalPixels, pixelCount, rgba8 ? 4u : 3u);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        result.Timing.OutputInitializationMs = ElapsedMilliseconds(
            std::chrono::steady_clock::now() - initializationStart);
        const auto conversionStart = std::chrono::steady_clock::now();
#endif
        DownsampleIncludedPixels(capturePixels, job.Definition.CaptureWidthPixels,
            job.Definition.WidthPixels, ratio,
            job.Definition.SRgb, rgba8, spans, finalPixels);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        result.Timing.ConversionMs = ElapsedMilliseconds(
            std::chrono::steady_clock::now() - conversionStart);
#endif
        return true;
    }

    /** Validates integer equal-axis dimensions and transfers/averages the owned linear HDR samples. */
    bool TerrainImageProcessing::DownsamplePixels(std::span<const std::uint16_t> capturePixels,
        const ITerrainDataProvider::CaptureDefinition& definition,
        std::vector<std::uint8_t>& finalPixels)
    {
        std::uint32_t ratio = 0;
        bool rgba8 = false;
        if (!ValidateCapturePixelLayout(capturePixels, definition, ratio, rgba8))
            return false;
        const auto captureWidth = definition.CaptureWidthPixels;
        const auto finalWidth = definition.WidthPixels;
        const auto finalHeight = definition.HeightPixels;
        finalPixels.resize(static_cast<std::size_t>(finalWidth) * finalHeight * (rgba8 ? 4u : 3u));
        if (ratio == 1u)
            ConvertEqualResolutionPixels(capturePixels, static_cast<std::size_t>(finalWidth) * finalHeight,
                definition.SRgb, rgba8, finalPixels);
        else
            DownsampleIntegerFootprints(capturePixels, captureWidth, finalWidth, finalHeight,
                ratio, definition.SRgb, rgba8, finalPixels);
        return true;
    }

    /** Validates both image dimensions and the complete owned RGBA16F capture allocation. */
    bool TerrainImageProcessing::ValidateCapturePixelLayout(
        std::span<const std::uint16_t> capturePixels,
        const ITerrainDataProvider::CaptureDefinition& definition, std::uint32_t& ratio,
        bool& rgba8)
    {
        const auto captureWidth = definition.CaptureWidthPixels;
        const auto captureHeight = definition.CaptureHeightPixels;
        const auto finalWidth = definition.WidthPixels;
        const auto finalHeight = definition.HeightPixels;
        if (!finalWidth || !finalHeight || captureWidth < finalWidth || captureHeight < finalHeight ||
            captureWidth % finalWidth || captureHeight % finalHeight ||
            captureWidth / finalWidth != captureHeight / finalHeight ||
            !TerrainImage::IsValidSourceDimensions(finalWidth, finalHeight) ||
            !TerrainImage::IsValidSourceDimensions(captureWidth, captureHeight))
            return false;
        const std::size_t capturePixelCount = static_cast<std::size_t>(captureWidth) * captureHeight;
        if (capturePixelCount > (std::numeric_limits<std::size_t>::max)() / 4u ||
            capturePixels.size() != capturePixelCount * 4u)
            return false;
        ratio = captureWidth / finalWidth;
        rgba8 = definition.OutputEncoding == TerrainImage::Encoding::Rgba8;
        return true;
    }

    /** Converts one source sample per output pixel using the established output transfer. */
    void TerrainImageProcessing::ConvertEqualResolutionPixels(std::span<const std::uint16_t> capturePixels,
        std::size_t pixelCount, bool sRgb, bool rgba8, std::vector<std::uint8_t>& finalPixels)
    {
        const std::size_t outputChannels = rgba8 ? 4u : 3u;
        for (std::size_t pixel = 0; pixel < pixelCount; ++pixel)
        {
            const auto source = pixel * 4u;
            const auto destination = pixel * outputChannels;
            for (std::uint32_t channel = 0; channel < 3; ++channel)
                finalPixels[destination + channel] = EncodeOutputChannel(
                    DecodeHalfFloat(capturePixels[source + channel]), sRgb);
            if (rgba8)
                finalPixels[destination + 3u] = 255;
        }
    }

    /** Averages each integer footprint in linear HDR before applying the existing output transfer. */
    void TerrainImageProcessing::DownsampleIntegerFootprints(std::span<const std::uint16_t> capturePixels,
        std::uint32_t captureWidth, std::uint32_t finalWidth, std::uint32_t finalHeight,
        std::uint32_t ratio, bool sRgb, bool rgba8, std::vector<std::uint8_t>& finalPixels)
    {
        const std::size_t outputChannels = rgba8 ? 4u : 3u;
        const double sampleWeight = 1.0 / static_cast<double>(ratio * ratio);
        for (std::uint32_t y = 0; y < finalHeight; ++y)
        {
            for (std::uint32_t x = 0; x < finalWidth; ++x)
            {
                const auto destination = (static_cast<std::size_t>(y) * finalWidth + x) * outputChannels;
                for (std::uint32_t channel = 0; channel < 3; ++channel)
                {
                    double total = 0.0;
                    for (std::uint32_t sampleY = 0; sampleY < ratio; ++sampleY)
                    {
                        for (std::uint32_t sampleX = 0; sampleX < ratio; ++sampleX)
                        {
                            const auto source = (static_cast<std::size_t>(y * ratio + sampleY) * captureWidth +
                                x * ratio + sampleX) * 4u + channel;
                            total += DecodeHalfFloat(capturePixels[source]);
                        }
                    }
                    finalPixels[destination + channel] = EncodeOutputChannel(total * sampleWeight, sRgb);
                }
                if (rgba8)
                    finalPixels[destination + 3u] = 255;
            }
        }
    }

    /** Chooses the unchanged equal-resolution or integer-footprint converter for merged spans. */
    void TerrainImageProcessing::DownsampleIncludedPixels(
        std::span<const std::uint16_t> capturePixels, std::uint32_t captureWidth,
        std::uint32_t finalWidth, std::uint32_t ratio,
        bool sRgb, bool rgba8, const std::vector<InclusionSpan>& spans,
        std::vector<std::uint8_t>& finalPixels)
    {
        if (ratio == 1u)
        {
            ConvertEqualResolutionSpans(capturePixels, finalWidth, sRgb,
                rgba8 ? 4u : 3u, spans, finalPixels);
            return;
        }
        DownsampleIntegerFootprintSpans(capturePixels, captureWidth, finalWidth, ratio,
            sRgb, rgba8, spans, finalPixels);
    }

    /** Converts only span pixels at equal resolution, preserving opaque RGBA8 alpha. */
    void TerrainImageProcessing::ConvertEqualResolutionSpans(
        std::span<const std::uint16_t> capturePixels, std::uint32_t width,
        bool sRgb, std::size_t outputChannels, const std::vector<InclusionSpan>& spans,
        std::vector<std::uint8_t>& outputPixels)
    {
        for (const auto& span : spans)
        {
            for (std::uint32_t x = span.BeginX; x < span.EndX; ++x)
            {
                const std::size_t pixel = static_cast<std::size_t>(span.Y) * width + x;
                const std::size_t source = pixel * 4u;
                const std::size_t destination = pixel * outputChannels;
                for (std::size_t channel = 0; channel < 3u; ++channel)
                    outputPixels[destination + channel] = EncodeOutputChannel(
                        DecodeHalfFloat(capturePixels[source + channel]), sRgb);
            }
        }
    }

    /** Converts complete linear HDR footprints for included pixels only, in row-span order. */
    void TerrainImageProcessing::DownsampleIntegerFootprintSpans(
        std::span<const std::uint16_t> capturePixels, std::uint32_t captureWidth,
        std::uint32_t finalWidth, std::uint32_t ratio, bool sRgb, bool rgba8,
        const std::vector<InclusionSpan>& spans, std::vector<std::uint8_t>& finalPixels)
    {
        const std::size_t outputChannels = rgba8 ? 4u : 3u;
        const double sampleWeight = 1.0 / static_cast<double>(ratio * ratio);
        for (const auto& span : spans)
        {
            for (std::uint32_t x = span.BeginX; x < span.EndX; ++x)
            {
                const std::size_t destination =
                    (static_cast<std::size_t>(span.Y) * finalWidth + x) * outputChannels;
                for (std::uint32_t channel = 0; channel < 3u; ++channel)
                {
                    double total = 0.0;
                    for (std::uint32_t sampleY = 0; sampleY < ratio; ++sampleY)
                    {
                        for (std::uint32_t sampleX = 0; sampleX < ratio; ++sampleX)
                        {
                            const std::size_t source =
                                (static_cast<std::size_t>(span.Y * ratio + sampleY) * captureWidth +
                                    x * ratio + sampleX) * 4u + channel;
                            total += DecodeHalfFloat(capturePixels[source]);
                        }
                    }
                    finalPixels[destination + channel] = EncodeOutputChannel(total * sampleWeight, sRgb);
                }
            }
        }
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
        std::sort(spans.begin(), spans.end(), [](const InclusionSpan& left, const InclusionSpan& right)
        {
            return left.Y < right.Y || (left.Y == right.Y && left.BeginX < right.BeginX);
        });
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
        std::size_t includedPixels = 0;
        for (const auto& span : spans)
            includedPixels += span.EndX - span.BeginX;
        if (mergedSpanCount)
            *mergedSpanCount = mergedCount;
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

    /** Encodes outdoor BC1 exactly as before or moves opaque RGBA8 bytes directly into the payload. */
    bool TerrainImageProcessing::EncodePayload(Job& job, std::vector<std::uint8_t>& finalPixels,
        std::vector<std::uint8_t>& payload, Result&)
    {
        if (job.Definition.OutputEncoding == TerrainImage::Encoding::Bc1)
        {
            const auto stride = static_cast<std::size_t>(job.Definition.WidthPixels) * 3u;
            return TerrainBc1Codec::EncodeRgb(finalPixels, job.Definition.WidthPixels,
                job.Definition.HeightPixels, stride, payload) &&
                TerrainBc1Codec::Validate(payload, job.Definition.WidthPixels, job.Definition.HeightPixels);
        }
        if (job.Definition.OutputEncoding != TerrainImage::Encoding::Rgba8)
            return false;
        payload = std::move(finalPixels);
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
            const auto payload = result.Image->GetPayloadBytes();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            Cache::TerrainFileCache::StoreTiming timing;
            const auto start = std::chrono::steady_clock::now();
            result.Cache = job.FileCache->StoreSourceTile(job.CacheIdentity, payload.data(), payload.size(), nullptr,
                &timing);
            result.Timing.CachePersistenceMs = ElapsedMilliseconds(std::chrono::steady_clock::now() - start);
            result.Timing.CacheLockWaitMs = timing.LockWaitMs;
            result.Timing.CacheLockHeldWorkMs = timing.LockHeldWorkMs;
            result.Timing.CacheFileOperationMs = timing.FileOperationMs;
#else
            result.Cache = job.FileCache->StoreSourceTile(job.CacheIdentity, payload.data(), payload.size(), nullptr);
#endif
        }
        catch (...)
        {
            result.Cache = {TerrainService::CacheStatus::WriteFailure};
        }
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Exports the opt-in pre-compression views from the job's owned capture and final pixels. */
    void TerrainImageProcessing::ExportPreCompression(Job& job, const TerrainImage& image,
        std::vector<std::uint8_t>& finalPixels, Result& result)
    {
        if (!job.RetainPreCompressionPixels)
            return;
        try
        {
            std::filesystem::create_directories(job.DiagnosticsDirectory);
            std::vector<std::uint8_t> finalRgb;
            if (image.GetEncoding() == TerrainImage::Encoding::Bc1)
                finalRgb = finalPixels;
            else
                finalRgb = CreateRgbPixels(image.GetPayloadBytes(), image.GetWidthPixels(), image.GetHeightPixels());
            if (!WriteRgbPng(job.DiagnosticsDirectory / (job.DiagnosticBaseName + L".png"), finalRgb,
                image.GetWidthPixels(), image.GetHeightPixels()))
                RecordDiagnosticError(result, "final pre-compression PNG export failed");
            ExportCaptureResolution(job, result);
        }
        catch (...)
        {
            RecordDiagnosticError(result, "pre-compression diagnostic export failed");
        }
    }

    /** Converts and exports owned HDR samples, optionally bypassing the terrain mask for one reference view. */
    void TerrainImageProcessing::ExportCaptureResolution(Job& job, Result& result)
    {
        try
        {
            if (job.IsPerspectiveReference)
                std::filesystem::create_directories(job.DiagnosticsDirectory);
            const auto width = job.Definition.CaptureWidthPixels;
            const auto height = job.Definition.CaptureHeightPixels;
            if (!job.CapturePixels || !TerrainImage::IsValidSourceDimensions(width, height))
            {
                RecordDiagnosticError(result, "capture-resolution diagnostic input was invalid");
                return;
            }
            const std::size_t pixelCount = static_cast<std::size_t>(width) * height;
            if (pixelCount > (std::numeric_limits<std::size_t>::max)() / 4u ||
                job.CapturePixelCount != pixelCount * 4u)
            {
                RecordDiagnosticError(result, "capture-resolution diagnostic input was invalid");
                return;
            }
            std::vector<std::uint8_t> rgb;
            if (job.IsPerspectiveReference || job.Definition.InclusionBoxes.empty())
            {
                rgb.resize(pixelCount * 3u);
                ConvertEqualResolutionPixels(std::span<const std::uint16_t>(
                    job.CapturePixels.get(), job.CapturePixelCount), pixelCount,
                    job.Definition.SRgb, false, rgb);
            }
            else
            {
                std::vector<InclusionSpan> spans;
                if (!GenerateInclusionSpans(width, height, job.Definition.ImageRegistration,
                    job.Definition.InclusionBoxes, spans))
                {
                    RecordDiagnosticError(result, "capture-resolution diagnostic mask failed");
                    return;
                }
                InitializeBlackPixels(rgb, pixelCount, 3u);
                ConvertEqualResolutionSpans(std::span<const std::uint16_t>(
                    job.CapturePixels.get(), job.CapturePixelCount), width,
                    job.Definition.SRgb, 3u, spans, rgb);
            }
            const auto path = job.DiagnosticsDirectory / (job.DiagnosticBaseName +
                (job.IsPerspectiveReference ? L".png" : L"_CaptureResolution.png"));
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
    void TerrainImageProcessing::ExportCompletedCapture(const Job& job, const TerrainImage& image, Result& result)
    {
        try
        {
            std::filesystem::create_directories(job.DiagnosticsDirectory);
            const bool bc1 = image.GetEncoding() == TerrainImage::Encoding::Bc1;
            const auto suffix = bc1 ? L".bc1" : L".rgba8";
            const auto rawPath = job.DiagnosticsDirectory / (job.DiagnosticBaseName + suffix);
            if (!WriteDiagnosticFile(rawPath, image.GetPayloadBytes()))
                RecordDiagnosticError(result, "canonical terrain diagnostic file write failed");
            if (!WriteImagePng(job.DiagnosticsDirectory / (job.DiagnosticBaseName + suffix + L".png"), image))
                RecordDiagnosticError(result, "canonical terrain diagnostic PNG export failed");
        }
        catch (...)
        {
            RecordDiagnosticError(result, "canonical terrain diagnostic export failed");
        }
    }

    /** Writes an opaque presentation PNG, decoding only the existing BC1 representation. */
    bool TerrainImageProcessing::WriteImagePng(const std::filesystem::path& path, const TerrainImage& image)
    {
        std::vector<std::uint8_t> decoded;
        std::span<const std::uint8_t> rgba;
        if (image.GetEncoding() == TerrainImage::Encoding::Bc1)
        {
            if (!TerrainBc1Codec::Decode(image.GetPayloadBytes(), image.GetWidthPixels(),
                image.GetHeightPixels(), decoded, true))
                return false;
            rgba = decoded;
        }
        else if (image.GetEncoding() == TerrainImage::Encoding::Rgba8)
            rgba = image.GetPayloadBytes();
        else
            return false;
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
