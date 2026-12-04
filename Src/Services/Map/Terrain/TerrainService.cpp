// Coordinates terrain selection, immutable encoded-image delivery and opaque private capture-session requests.
// Native capture and residency operations remain owned by the existing capture session classes.
#include "TerrainService.h"
#include "Map/Terrain/TerrainProfile.h"
#include "Acquisition/TerrainImageAcquisition.h"
#include "Processing/TerrainBc1Codec.h"
#include "Processing/TerrainImageProcessing.h"
#include "Services/Log.h"
#if defined(MODLOADER_CLIENT_BUILD)
#include "Cache/TerrainCacheRecord.h"
#include "Cache/TerrainFileCache.h"
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)
#include <chrono>
#include <string_view>
#endif

#include <limits>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace Services::Map::Terrain
{
    /** Creates inert metadata/cache ownership without touching the filesystem or constructing providers. */
    TerrainService::TerrainService() = default;

    /** Releases CPU state; the application first acknowledges private native shutdown and drains cache operations. */
    TerrainService::~TerrainService()
    {
#if defined(MODLOADER_CLIENT_BUILD)
        if (imageProcessing_)
            imageProcessing_->Stop();
#endif
        InvalidateImageRequests();
    }

#if defined(MODLOADER_CLIENT_BUILD)

    /** Copies one stable private-streaming admission rejection code and reports failure. */
    bool TerrainService::RejectPrivateStreaming(std::string* rejectionReason, const char* reason)
    {
        if (rejectionReason)
            *rejectionReason = reason;
        return false;
    }

    /** Keeps one DLL-lifetime native owner even when a failed native submission leaves retirement debt. */
    bool TerrainService::RequestPrivateStreaming(const ITerrainDataProvider::CaptureDefinition& definition,
        SDK::UWorld* gameplayWorld, MiniMap::Services::INativeHooks& hooks, std::string* rejectionReason)
    {
        if (rejectionReason)
            rejectionReason->clear();
        if (!session_)
            return RejectPrivateStreaming(rejectionReason, "gameplay-session-unavailable");
        if (!imageProcessing_)
            return RejectPrivateStreaming(rejectionReason, "image-processing-worker-unavailable");
        if (privateStreaming_)
            return RejectPrivateStreaming(rejectionReason, "private-streaming-session-already-owned");
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running && !advancingCaptureBatch_)
            return RejectPrivateStreaming(rejectionReason, "capture-batch-submission-outside-advancement");
        const char* conversionRejection = nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto conversionStart = std::chrono::steady_clock::now();
#endif
        auto streaming = Capture::PrivateStreamingDefinition::FromCaptureDefinition(
            definition, &conversionRejection);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double conversionMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - conversionStart).count();
#endif
        if (!streaming)
            return RejectPrivateStreaming(rejectionReason, conversionRejection
                ? conversionRejection : "streaming-definition-conversion-failed");
        const bool accepted = SubmitPrivateStreaming(
            std::move(*streaming), definition, gameplayWorld, hooks, rejectionReason);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private streaming admission source=%s definitionConversionMs=%.2f "
                "sessionSubmitMs=%.2f accepted=%u rejection=%s",
                definition.Source.SourceId.c_str(), conversionMs,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - conversionStart).count() - conversionMs,
                accepted ? 1u : 0u, rejectionReason && !rejectionReason->empty()
                    ? rejectionReason->c_str() : "none");
#endif
        return accepted;
    }

    /** Submits the converted values and preserves both rejection details and any native retirement debt. */
    bool TerrainService::SubmitPrivateStreaming(Capture::PrivateStreamingDefinition definition,
        const ITerrainDataProvider::CaptureDefinition& residencyDefinition,
        SDK::UWorld* gameplayWorld, MiniMap::Services::INativeHooks& hooks, std::string* rejectionReason)
    {
        privateStreaming_ = std::make_unique<Capture::PrivateStreamingSession>();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        privateStreaming_->SetDevelopmentWorldObserver(
            privateCaptureBatch_.Status == CaptureBatchStatus::Running
                ? privateCaptureBatch_._worldObserver : nullptr);
#endif
        const char* submitRejection = nullptr;
        const bool accepted = privateStreaming_->Submit(std::move(definition), gameplayWorld, session_->Generation,
            residencyDefinition, hooks, &submitRejection);
        if (!accepted && rejectionReason)
        {
            const auto& sessionReason = privateStreaming_->GetReason();
            if (!sessionReason.empty())
                *rejectionReason = sessionReason;
            else if (submitRejection)
                *rejectionReason = submitRejection;
            else
                *rejectionReason = "private-session-submit-not-accepted";
        }
        if (!accepted && privateStreaming_->GetStatus() == Capture::PrivateStreamingSession::Status::Inactive &&
            privateStreaming_->TryShutdown())
        {
            privateStreaming_.reset();
        }
        return accepted;
    }

    /** Routes one capture through the current gameplay generation and retained session owner. */
    bool TerrainService::RequestPrivateCapture(const ITerrainDataProvider::CaptureDefinition& definition,
        const char** rejectionReason, bool* deferred)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (deferred)
            *deferred = false;
        if (!session_ || !imageProcessing_ || imageProcessing_->IsBusy() || !privateStreaming_ ||
            (privateCaptureBatch_.Status == CaptureBatchStatus::Running && !advancingCaptureBatch_))
        {
            if (rejectionReason)
                *rejectionReason = "terrain-service-capture-admission-unavailable";
            return false;
        }
        const bool batchSubmission = privateCaptureBatch_.Status == CaptureBatchStatus::Running;
        const auto batchContext = privateCaptureBatch_.Context;
        auto admittedDefinition = definition;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto admissionStart = std::chrono::steady_clock::now();
#endif
        const bool accepted = privateStreaming_->RequestCapture(
            definition, session_->Generation, rejectionReason, deferred);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private capture admission source=%s gameThreadCallMs=%.2f accepted=%u deferred=%u rejection=%s",
                definition.Source.SourceId.c_str(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - admissionStart).count(),
                accepted ? 1u : 0u, deferred && *deferred ? 1u : 0u,
                rejectionReason && *rejectionReason ? *rejectionReason : "none");
#endif
        if (!accepted)
            return false;
        if (batchSubmission && (privateCaptureBatch_.Status != CaptureBatchStatus::Running ||
            !session_ || *session_ != batchContext)) return false;
        privateCaptureDefinition_ = std::move(admittedDefinition);
        privateCaptureCacheResult_ = {};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        privateCaptureStart_ = std::chrono::steady_clock::now();
#endif
        return true;
    }

    /** Transfers immutable completed output without exposing the private capture world or native target. */
    std::shared_ptr<const TerrainImage> TerrainService::TakePrivateCaptureImage()
    {
        if (!privateStreaming_ ||
            (privateCaptureBatch_.Status == CaptureBatchStatus::Running && !advancingCaptureBatch_)) return nullptr;
        auto image = privateStreaming_->TakeCompletedImage();
        if (!image || !privateCaptureDefinition_) return image;
        const auto& definition = *privateCaptureDefinition_;
        if (!MatchesCaptureDefinition(*image, definition))
        {
            privateCaptureCacheResult_ = {CacheStatus::InvalidInput};
            privateCaptureDefinition_.reset();
            return image;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running &&
            privateCaptureBatch_.NextMissingIndex == 0)
        {
            if (auto* log = MiniMap::Services::TryLog())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                    "MiniMap: first immutable terrain image accepted source=%s admissionToImageMs=%.2f",
                    definition.Source.SourceId.c_str(), std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - privateCaptureBatch_.AdmissionStart).count());
        }
#endif
        privateCaptureDefinition_.reset();
        return image;
    }

    /** Returns the exact persistence result without changing capture or native ownership. */
    TerrainService::CacheResult TerrainService::GetPrivateCaptureCacheResult() const noexcept
    {
        return privateCaptureCacheResult_;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Applies application-owned Debug export configuration without performing file operations. */
    void TerrainService::ConfigureCaptureDiagnosticExport(bool enabled) noexcept
    {
        exportCaptureDiagnostics_ = enabled;
    }

    /** Retains pre-compression views only when they differ from lossless published RGBA8 pixels. */
    bool TerrainService::HasDistinctPreCompressionDiagnostic(
        const ITerrainDataProvider::CaptureDefinition& definition) noexcept
    {
        const bool identicalResolution = definition.CaptureWidthPixels == definition.WidthPixels &&
            definition.CaptureHeightPixels == definition.HeightPixels;
        return definition.OutputEncoding != TerrainImage::Encoding::Rgba8 || !identicalResolution;
    }
#endif

    /** Associates captures through stable output metadata and the provider's established page naming. */
    bool TerrainService::CreateCaptureCacheIdentity(
        const ITerrainDataProvider::CaptureDefinition& definition,
        Cache::TerrainCacheIdentity& identity) const
    {
        identity = {definition.Source, definition.Source.SourceId,
            definition.WidthPixels, definition.HeightPixels, definition.OutputEncoding,
            definition.SRgb, definition.ImageRegistration, definition.Page};
        return identity.IsValid();
    }

    /** Requires exact output, placement, interpretation, encoding and canonical payload length. */
    bool TerrainService::MatchesCaptureDefinition(const TerrainImage& image,
        const ITerrainDataProvider::CaptureDefinition& definition) const
    {
        const auto& actual = image.GetRegistration();
        const auto& expected = definition.ImageRegistration;
        return definition.Source.IsValid() && expected.IsValid() &&
            TerrainImage::IsValidSourceDimensions(definition.WidthPixels, definition.HeightPixels) &&
            image.GetIdentity() == definition.Source &&
            image.GetWidthPixels() == definition.WidthPixels && image.GetHeightPixels() == definition.HeightPixels &&
            image.IsSRgb() == definition.SRgb && actual.Origin.X == expected.Origin.X &&
            actual.Origin.Y == expected.Origin.Y && actual.U.X == expected.U.X && actual.U.Y == expected.U.Y &&
            actual.V.X == expected.V.X && actual.V.Y == expected.V.Y &&
            image.GetEncoding() == definition.OutputEncoding &&
            TerrainImage::CalculateByteCount(definition.WidthPixels, definition.HeightPixels,
                image.GetEncoding()) == std::optional<std::size_t>(image.GetPayloadBytes().size()) &&
            (image.GetEncoding() != TerrainImage::Encoding::Bc1 ||
                Processing::TerrainBc1Codec::Validate(image.GetPayloadBytes(), definition.WidthPixels,
                    definition.HeightPixels));
    }

    /** Rebuilds and compares cache ownership from the definition admitted for this capture. */
    bool TerrainService::MatchesCaptureCacheIdentity(const Cache::TerrainCacheIdentity& identity,
        const ITerrainDataProvider::CaptureDefinition& definition) const
    {
        Cache::TerrainCacheIdentity expected;
        if (!CreateCaptureCacheIdentity(definition, expected))
            return false;
        return identity.Source == expected.Source && identity.Locator == expected.Locator &&
            identity.Width == expected.Width && identity.Height == expected.Height &&
            identity.Encoding == expected.Encoding && identity.SRgb == expected.SRgb &&
            identity.Registration.Origin.X == expected.Registration.Origin.X &&
            identity.Registration.Origin.Y == expected.Registration.Origin.Y &&
            identity.Registration.U.X == expected.Registration.U.X &&
            identity.Registration.U.Y == expected.Registration.U.Y &&
            identity.Registration.V.X == expected.Registration.V.X &&
            identity.Registration.V.Y == expected.Registration.V.Y && identity.Page == expected.Page;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Resolves the existing diagnostics subtree and safe page basename on the game thread. */
    bool TerrainService::GetCaptureDiagnosticPath(
        const ITerrainDataProvider::CaptureDefinition& definition,
        std::filesystem::path& directory, std::wstring& baseName) const
    {
        std::filesystem::path terrainCacheRoot;
        if (!GetTerrainCacheRoot(terrainCacheRoot) ||
            !Cache::TerrainCacheRecord::GetFilename(definition.Page, baseName))
            return false;
        const std::wstring terrainSuffix = L".terrain";
        if (baseName.size() < terrainSuffix.size())
            return false;
        baseName.resize(baseName.size() - terrainSuffix.size());
        if (definition.Page.FilenameStem.empty() && definition.Page.X == 0 && definition.Page.Y == 0)
        {
            const std::wstring originSuffix = L"_0_0";
            if (baseName.size() < originSuffix.size())
                return false;
            baseName.resize(baseName.size() - originSuffix.size());
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition.IsPerspectiveReference)
            baseName += L"_PerspectiveReference";
#endif
        directory = terrainCacheRoot / L"Diagnostics";
        return true;
    }
#endif

    /** Admits a validated finite collection, probes every page, then creates one shared resident world if needed. */
    bool TerrainService::RequestPrivateCaptureBatch(
        const std::vector<ITerrainDataProvider::CaptureDefinition>& definitions,
        SDK::UWorld* gameplayWorld, MiniMap::Services::INativeHooks& hooks
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        , Capture::DevelopmentWorldObserver worldObserver
#endif
    )
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope timing(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::BatchRequest,
            definitions.empty() ? std::string_view{} : definitions.front().Page.CollectionKey,
            "batch_admission", "");
        const auto admissionStart = std::chrono::steady_clock::now();
#endif
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running) return false;
        std::string validationError;
        bool validBatch = false;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope validationTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::BatchValidation);
#endif
            validBatch = ValidatePrivateCaptureBatch(definitions, validationError);
        }
        if (!validBatch)
        {
            privateCaptureBatch_ = {};
            privateCaptureBatch_.Status = CaptureBatchStatus::Failed;
            privateCaptureBatch_.TotalImages = definitions.size();
            privateCaptureBatch_.Definitions = definitions;
            if (session_) privateCaptureBatch_.Context = *session_;
            privateCaptureBatch_.Error = std::move(validationError);
            if (auto* log = MiniMap::Services::TryLog())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Error,
                    "MiniMap: private terrain capture batch failed during validation: %s",
                    privateCaptureBatch_.Error.c_str());
            return false;
        }
        privateCaptureBatch_ = {};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        privateCaptureBatch_.AdmissionStart = admissionStart;
        privateCaptureBatch_._worldObserver = worldObserver;
#endif
        privateCaptureBatch_.Status = CaptureBatchStatus::Running;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        privateCaptureBatch_.TotalImages = 0;
#else
        privateCaptureBatch_.TotalImages = definitions.size();
#endif
        try
        {
            privateCaptureBatch_.Definitions = definitions;
            privateCaptureBatch_.Context = *session_;
            privateCaptureBatch_.GameplayWorld = gameplayWorld;
            bool cacheAccepted = false;
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope cacheTiming(
                    MiniMapTerrainProfile::CaptureAdvancement,
                    MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::CacheAdmission);
#endif
                cacheAccepted = CheckPrivateCaptureBatchCache();
            }
            if (!cacheAccepted) return false;
        }
        catch (const std::exception& error)
        {
            FailPrivateCaptureBatch(error.what());
            throw;
        }
        catch (...)
        {
            FailPrivateCaptureBatch("Capture batch cache admission threw an unknown exception.");
            throw;
        }
        LogPrivateCaptureBatchCacheSummary();
        if (privateCaptureBatch_.MissingDefinitionIndices.empty())
        {
            CompletePrivateCaptureBatchFromCache();
            return true;
        }
        if (privateStreaming_ || !gameplayWorld)
        {
            FailPrivateCaptureBatch("A current gameplay world and an unused private streaming slot are required.");
            return false;
        }
        privateCaptureBatch_.Phase = CaptureBatchPhase::PendingResidencyAdmission;
        privateCaptureBatch_.PendingHooks = &hooks;
        return SubmitPrivateCaptureResidency();
    }

    /** Validates page hits with the same complete record identity and exposes only copied batch state. */
    TerrainService::CaptureBatchDelivery TerrainService::GetPrivateCaptureBatchDelivery() const
    {
        return {privateCaptureBatch_.Status, privateCaptureBatch_.CompletedImages,
            privateCaptureBatch_.TotalImages, privateCaptureBatch_.MissingCacheImages,
            privateCaptureBatch_.InvalidCacheRecords, privateCaptureBatch_.Cache,
            privateCaptureBatch_.Error, privateCaptureBatch_.UnpersistedImage};
    }

    /** Checks one exact immutable definition against cache admission and completed batch progression. */
    TerrainService::CaptureOutputState TerrainService::GetPrivateCaptureOutputState(
        const ITerrainDataProvider::CaptureDefinition& definition) const noexcept
    {
        if (!session_ || !session_->IsValid())
            return CaptureOutputState::Unavailable;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition.IsPerspectiveReference)
            return CaptureOutputState::Unavailable;
#endif
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Idle ||
            privateCaptureBatch_.Context != *session_)
            return CaptureOutputState::AwaitingBatchAdmission;
        std::size_t definitionIndex = privateCaptureBatch_.Definitions.size();
        for (std::size_t index = 0; index < privateCaptureBatch_.Definitions.size(); ++index)
        {
            if (HasSameCaptureOutput(definition, privateCaptureBatch_.Definitions[index]))
            {
                definitionIndex = index;
                break;
            }
        }
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Failed ||
            privateCaptureBatch_.Status == CaptureBatchStatus::Cancelled)
            return definitionIndex < privateCaptureBatch_.Definitions.size() ||
                privateCaptureBatch_.Definitions.empty()
                ? CaptureOutputState::CacheReady
                : CaptureOutputState::Unavailable;
        if (definitionIndex >= privateCaptureBatch_.Definitions.size())
            return CaptureOutputState::Unavailable;
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Completed)
            return CaptureOutputState::CacheReady;
        const auto missing = std::find(privateCaptureBatch_.MissingDefinitionIndices.begin(),
            privateCaptureBatch_.MissingDefinitionIndices.end(), definitionIndex);
        if (missing == privateCaptureBatch_.MissingDefinitionIndices.end())
            return CaptureOutputState::CacheReady;
        const auto missingPosition = static_cast<std::size_t>(std::distance(
            privateCaptureBatch_.MissingDefinitionIndices.begin(), missing));
        return missingPosition < privateCaptureBatch_.NextMissingIndex
            ? CaptureOutputState::CacheReady
            : CaptureOutputState::Generating;
    }

    /** Marks the current generation terminal while keeping exact definitions available for one cache check. */
    void TerrainService::RejectPrivateCaptureBatchAdmission(
        const std::vector<ITerrainDataProvider::CaptureDefinition>& definitions, std::string reason)
    {
        if (!session_ || privateCaptureBatch_.Status == CaptureBatchStatus::Running ||
            (privateCaptureBatch_.Context == *session_ &&
                privateCaptureBatch_.Status != CaptureBatchStatus::Idle))
            return;
        privateCaptureBatch_ = {};
        privateCaptureBatch_.Status = CaptureBatchStatus::Failed;
        privateCaptureBatch_.Context = *session_;
        privateCaptureBatch_.TotalImages = definitions.size();
        privateCaptureBatch_.Definitions = definitions;
        privateCaptureBatch_.Error = std::move(reason);
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Error,
                "MiniMap: private terrain capture batch admission failed: %s",
                privateCaptureBatch_.Error.c_str());
    }

    /** Logs completed cache probe counts after the full output set was inspected successfully. */
    void TerrainService::LogPrivateCaptureBatchCacheSummary() const
    {
        if (auto* log = MiniMap::Services::TryLog())
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch admitted images=%zu cacheHits=%zu cacheMisses=%zu invalidRecords=%zu cacheLockWaitMs=%.2f",
                privateCaptureBatch_.TotalImages,
                privateCaptureBatch_.TotalImages - privateCaptureBatch_.MissingCacheImages,
                privateCaptureBatch_.MissingCacheImages,
                privateCaptureBatch_.InvalidCacheRecords, privateCaptureBatch_.CacheLockWaitMs);
#else
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch admitted images=%zu cacheHits=%zu cacheMisses=%zu invalidRecords=%zu",
                privateCaptureBatch_.TotalImages,
                privateCaptureBatch_.TotalImages - privateCaptureBatch_.MissingCacheImages,
                privateCaptureBatch_.MissingCacheImages,
                privateCaptureBatch_.InvalidCacheRecords);
#endif
    }

    /** Completes cache-only batches without creating private streaming ownership. */
    void TerrainService::CompletePrivateCaptureBatchFromCache()
    {
        privateCaptureBatch_.Status = CaptureBatchStatus::Completed;
        privateCaptureBatch_.Phase = CaptureBatchPhase::Idle;
        if (auto* log = MiniMap::Services::TryLog())
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch completed from cache images=%zu totalBatchMs=%.2f",
                privateCaptureBatch_.CompletedImages, std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - privateCaptureBatch_.AdmissionStart).count());
#else
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch completed from cache images=%zu",
                privateCaptureBatch_.CompletedImages);
#endif
    }

    /** Rejects unsupported definitions, duplicate output/page identities and divergent residency requirements. */
    bool TerrainService::ValidatePrivateCaptureBatch(
        const std::vector<ITerrainDataProvider::CaptureDefinition>& definitions, std::string& error) const
    {
        if (!session_ || !session_->IsValid() || definitions.empty())
        {
            error = "Capture batch requires a current gameplay session and at least one definition.";
            return false;
        }
        std::vector<std::wstring> filenames;
        filenames.reserve(definitions.size());
        for (std::size_t index = 0; index < definitions.size(); ++index)
        {
            Cache::TerrainCacheIdentity identity;
            std::wstring filename;
            if (!ValidatePrivateCaptureDefinition(definitions[index], identity, filename))
            {
                error = "Capture batch contains an unsupported image, identity or cache page.";
                return false;
            }
            if (index && !HasSameCaptureResidency(definitions.front(), definitions[index]))
            {
                error = "Capture batch definitions do not share identical residency requirements.";
                return false;
            }
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                if (definitions[previous].Source.SourceId == definitions[index].Source.SourceId)
                {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                    const bool perspectiveReferencePair =
                        definitions[previous].IsPerspectiveReference != definitions[index].IsPerspectiveReference &&
                        HasSameCaptureOutput(definitions[previous], definitions[index]);
                    if (perspectiveReferencePair)
                        continue;
#endif
                    error = "Capture batch output identities must be independent.";
                    return false;
                }
                if (SameCaptureCacheFilename(filenames[previous], filename))
                {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                    const bool perspectiveReferencePair =
                        definitions[previous].IsPerspectiveReference != definitions[index].IsPerspectiveReference &&
                        HasSameCaptureOutput(definitions[previous], definitions[index]);
                    if (perspectiveReferencePair)
                        continue;
#endif
                    error = "Capture batch page identities must name distinct cache records.";
                    return false;
                }
            }
            filenames.push_back(std::move(filename));
        }
        return true;
    }

    /** Uses capture geometry validation without resolving native names or preparing private streaming values. */
    bool TerrainService::ValidatePrivateCaptureDefinition(
        const ITerrainDataProvider::CaptureDefinition& definition,
        Cache::TerrainCacheIdentity& identity, std::wstring& filename) const
    {
        const auto exposureMode = definition.Exposure.ExposureMode;
        const bool validExposure =
            exposureMode == ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::SceneDefaults ||
            (exposureMode == ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::Manual &&
                std::isfinite(definition.Exposure.AutoExposureBias));
        if (!validExposure)
            return false;
        if (!std::isfinite(definition.AtmosphericSunlightIntensityMultiplier) ||
            definition.AtmosphericSunlightIntensityMultiplier < 0.0f)
            return false;
        for (std::size_t index = 0; index < definition.AdditionalPrivateWorldSubsystemClasses.size(); ++index)
        {
            const auto* subsystemClass = definition.AdditionalPrivateWorldSubsystemClasses[index];
            if (!subsystemClass)
                return false;
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                if (definition.AdditionalPrivateWorldSubsystemClasses[previous] == subsystemClass)
                    return false;
            }
        }
        std::vector<std::uint8_t> metadata;
        std::uint64_t fileBytes = 0;
        return definition.Source.IsValid() &&
            !definition.OriginalWorldPackage.empty() &&
            !definition.TargetGrids.empty() && definition.StreamingBounds.IsValid() &&
            Capture::TerrainImageCapture::IsGeometrySupported(definition) &&
            CreateCaptureCacheIdentity(definition, identity) &&
            Cache::TerrainCacheRecord::Describe(identity, metadata, fileBytes) &&
            Cache::TerrainCacheRecord::GetFilename(definition.Page, filename);
    }

    /** Applies the cache's existing ASCII case-insensitive Windows filename equivalence. */
    bool TerrainService::SameCaptureCacheFilename(std::wstring left, std::wstring right)
    {
        if (left.size() != right.size()) return false;
        for (std::size_t index = 0; index < left.size(); ++index)
        {
            if (left[index] >= L'A' && left[index] <= L'Z') left[index] += L'a' - L'A';
            if (right[index] >= L'A' && right[index] <= L'Z') right[index] += L'a' - L'A';
            if (left[index] != right[index]) return false;
        }
        return true;
    }

    /** Reads every tile until a complete page, a known bad record or an operational IO failure is established. */
    TerrainService::CacheResult TerrainService::CheckPrivateCapturePage(
        const Cache::TerrainCacheIdentity& identity, bool& complete, bool& invalidRecord,
        double& cacheLockWaitMs) const
    {
#if !MINIMAP_DEVELOPMENT_DIAGNOSTICS
        (void)cacheLockWaitMs;
#endif
        complete = true;
        invalidRecord = false;
        const auto tilesPerAxis = identity.Width / Cache::TerrainCacheIdentity::TileDimension;
        for (std::uint32_t tileY = 0; tileY < tilesPerAxis; ++tileY)
        {
            for (std::uint32_t tileX = 0; tileX < tilesPerAxis; ++tileX)
            {
                std::vector<std::uint8_t> tile;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                CacheLockWaitObservation lockWait;
                const CacheTrace trace{&lockWait, &TerrainService::ObserveCacheLockWait};
                const auto result = TryLoadCacheTile(identity, static_cast<int>(tileX),
                    static_cast<int>(tileY), tile, &trace);
                cacheLockWaitMs += lockWait.WaitMs;
#else
                const auto result = TryLoadCacheTile(identity, static_cast<int>(tileX),
                    static_cast<int>(tileY), tile);
#endif
                if (result.Status == CacheStatus::Hit) continue;
                complete = false;
                invalidRecord = result.Status == CacheStatus::InvalidFileSize ||
                    result.Status == CacheStatus::HeaderMismatch;
                return result;
            }
        }
        return {CacheStatus::Hit};
    }

    /** Separates genuine misses and invalid records from operational lookup failures for each output. */
    bool TerrainService::CheckPrivateCaptureBatchCache()
    {
        for (std::size_t index = 0; index < privateCaptureBatch_.Definitions.size(); ++index)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            if (privateCaptureBatch_.Definitions[index].IsPerspectiveReference)
            {
                privateCaptureBatch_.MissingDefinitionIndices.push_back(index);
                continue;
            }
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ++privateCaptureBatch_.TotalImages;
#endif
            Cache::TerrainCacheIdentity identity;
            CreateCaptureCacheIdentity(privateCaptureBatch_.Definitions[index], identity);
            bool complete = false;
            bool invalidRecord = false;
            double cacheLockWaitMs = 0.0;
            const auto result = CheckPrivateCapturePage(identity, complete, invalidRecord, cacheLockWaitMs);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            privateCaptureBatch_.CacheLockWaitMs += cacheLockWaitMs;
#endif
            privateCaptureBatch_.Cache = result;
            if (complete)
            {
                ++privateCaptureBatch_.CompletedImages;
                continue;
            }
            if (result.Status != CacheStatus::Miss && !invalidRecord)
            {
                FailPrivateCaptureBatch("Capture cache lookup failed; status " +
                    std::to_string(static_cast<int>(result.Status)) + ".", result);
                return false;
            }
            ++privateCaptureBatch_.MissingCacheImages;
            privateCaptureBatch_.MissingDefinitionIndices.push_back(index);
            if (invalidRecord) ++privateCaptureBatch_.InvalidCacheRecords;
        }
        return true;
    }

    /** Attempts native admission once and preserves the pending batch only for pre-ownership GC blocks. */
    bool TerrainService::SubmitPrivateCaptureResidency()
    {
        if (privateStreaming_)
        {
            FailPrivateCaptureBatch("An unused private streaming slot is required.");
            return false;
        }
        const auto submittedDefinition = privateCaptureBatch_.Definitions[
            privateCaptureBatch_.MissingDefinitionIndices.front()];
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope timing(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::RootRequest,
            submittedDefinition.Page.CollectionKey, "batch_admission", "");
#endif
        const auto batchContext = privateCaptureBatch_.Context;
        bool accepted = false;
        std::string submissionRejection;
        try
        {
            advancingCaptureBatch_ = true;
            accepted = RequestPrivateStreaming(submittedDefinition, privateCaptureBatch_.GameplayWorld,
                *privateCaptureBatch_.PendingHooks, &submissionRejection);
            advancingCaptureBatch_ = false;
        }
        catch (const std::exception& error)
        {
            advancingCaptureBatch_ = false;
            privateCaptureBatch_.OwnsStreamingSession = privateStreaming_ != nullptr;
            if (privateCaptureBatch_.Status == CaptureBatchStatus::Running &&
                session_ && *session_ == batchContext)
                FailPrivateCaptureBatch(error.what());
            throw;
        }
        catch (...)
        {
            advancingCaptureBatch_ = false;
            privateCaptureBatch_.OwnsStreamingSession = privateStreaming_ != nullptr;
            if (privateCaptureBatch_.Status == CaptureBatchStatus::Running &&
                session_ && *session_ == batchContext)
                FailPrivateCaptureBatch("Private capture streaming submission threw an unknown exception.");
            throw;
        }
        privateCaptureBatch_.OwnsStreamingSession = privateStreaming_ != nullptr;
        if (privateCaptureBatch_.Status != CaptureBatchStatus::Running ||
            !session_ || *session_ != batchContext) return false;
        return CompletePrivateCaptureResidencyAdmission(accepted, std::move(submissionRejection));
    }

    /** Advances to residency on success, leaves transient requests pending, or records terminal failure. */
    bool TerrainService::CompletePrivateCaptureResidencyAdmission(bool accepted, std::string rejection)
    {
        if (accepted)
        {
            privateCaptureBatch_.PendingHooks = nullptr;
            privateCaptureBatch_.Phase = CaptureBatchPhase::AwaitingResidency;
            return true;
        }
        if (!privateStreaming_ &&
            Capture::PrivateStreamingSession::IsTemporaryAdmissionBlock(rejection.c_str()))
            return true;
        FailPrivateCaptureBatch(rejection.empty()
            ? "Private capture streaming submission was rejected."
            : std::move(rejection));
        return false;
    }

    /** Advances the finite batch only when existing residency and capture-result contracts permit progress. */
    void TerrainService::AdvancePrivateCaptureBatch()
    {
        if (advancingCaptureBatch_ || privateCaptureBatch_.Status != CaptureBatchStatus::Running) return;
        if (!session_ || *session_ != privateCaptureBatch_.Context)
        {
            CancelPrivateCaptureBatch("Gameplay session changed during the capture batch.");
            return;
        }
        if (privateCaptureBatch_.Phase == CaptureBatchPhase::PendingResidencyAdmission)
        {
            SubmitPrivateCaptureResidency();
            return;
        }
        if (!privateStreaming_)
        {
            FailPrivateCaptureBatch("Private streaming ownership ended before the capture batch completed.");
            return;
        }
        if (privateCaptureBatch_.Phase == CaptureBatchPhase::AwaitingResidency)
        {
            AdvanceCaptureBatchResidency();
            return;
        }
        if (privateCaptureBatch_.Phase == CaptureBatchPhase::Capturing)
        {
            AdvanceCaptureBatchImage();
            return;
        }
        if (privateCaptureBatch_.Phase == CaptureBatchPhase::Processing)
        {
            AdvanceCaptureBatchImage();
            return;
        }
        if (privateCaptureBatch_.Phase == CaptureBatchPhase::AwaitingCaptureRetirement &&
            privateStreaming_->IsCaptureRetired())
        {
            ContinuePrivateCaptureBatch();
        }
    }

    /** Starts only after the retained session publishes positive Ready residency. */
    void TerrainService::AdvanceCaptureBatchResidency()
    {
        const auto status = privateStreaming_->GetStatus();
        if (status == Capture::PrivateStreamingSession::Status::Ready ||
            status == Capture::PrivateStreamingSession::Status::PreparationReady)
        {
            SubmitNextPrivateCapture();
            return;
        }
        if (status == Capture::PrivateStreamingSession::Status::Retiring ||
            status == Capture::PrivateStreamingSession::Status::Retired ||
            status == Capture::PrivateStreamingSession::Status::Inactive)
        {
            const auto reason = GetPrivateStreamingReason();
            FailPrivateCaptureBatch(reason.empty()
                ? "Private residency ended before required cells became ready."
                : reason);
        }
    }

    /** Waits for one existing capture result and consumes it exactly once. */
    void TerrainService::AdvanceCaptureBatchImage()
    {
        const auto status = privateStreaming_->GetCaptureResultStatus();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (AdvancePerspectiveReferenceExport())
            return;
#endif
        if (status == Capture::PrivateStreamingSession::CaptureResultStatus::Pending ||
            status == Capture::PrivateStreamingSession::CaptureResultStatus::Processing) return;
        if (status == Capture::PrivateStreamingSession::CaptureResultStatus::ImageAvailable)
        {
            ConsumePrivateCaptureBatchImage();
            return;
        }
        const auto reason = GetPrivateCaptureResultReason();
        FailPrivateCaptureBatch(reason.empty()
            ? "Private capture failed before producing a completed image."
            : reason);
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Completes one export-only perspective result without changing its ordinary page definition. */
    bool TerrainService::AdvancePerspectiveReferenceExport()
    {
        const auto status = privateStreaming_->GetCaptureResultStatus();
        if (privateCaptureBatch_.NextMissingIndex >= privateCaptureBatch_.MissingDefinitionIndices.size())
            return false;
        const auto definitionIndex = privateCaptureBatch_.MissingDefinitionIndices[
            privateCaptureBatch_.NextMissingIndex];
        if (definitionIndex >= privateCaptureBatch_.Definitions.size() ||
            !privateCaptureBatch_.Definitions[definitionIndex].IsPerspectiveReference ||
            (status != Capture::PrivateStreamingSession::CaptureResultStatus::PerspectiveReferenceExported &&
                status != Capture::PrivateStreamingSession::CaptureResultStatus::PerspectiveReferenceFailed))
            return false;
        if (!privateCaptureDefinition_)
        {
            FailPrivateCaptureBatch("Perspective reference result lost its active capture definition.");
            return true;
        }
        const auto& reason = GetPrivateCaptureResultReason();
        const bool exported = status ==
            Capture::PrivateStreamingSession::CaptureResultStatus::PerspectiveReferenceExported;
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, exported ? MiniMap::Services::Level::Info : MiniMap::Services::Level::Warn,
                "MiniMap: perspective reference capture reached terminal state result=%s reason=%s",
                exported ? "exported" : "failed", reason.c_str());
        if (!exported)
        {
            FailPrivateCaptureBatch(reason.empty()
                ? "Perspective reference diagnostic export failed."
                : reason);
            return true;
        }
        ++privateCaptureBatch_.NextMissingIndex;
        privateCaptureBatch_.Phase = CaptureBatchPhase::AwaitingCaptureRetirement;
        return true;
    }
#endif

    /** Submits one missing definition only after the preceding native capture has retired. */
    bool TerrainService::SubmitNextPrivateCapture()
    {
        if (imageProcessing_ && imageProcessing_->IsBusy())
            return true;
        if (privateCaptureBatch_.NextMissingIndex >= privateCaptureBatch_.MissingDefinitionIndices.size())
        {
            privateCaptureBatch_.Status = CaptureBatchStatus::Completed;
            privateCaptureBatch_.Phase = CaptureBatchPhase::Idle;
            RetirePrivateStreaming();
            return true;
        }
        const auto definitionIndex =
            privateCaptureBatch_.MissingDefinitionIndices[privateCaptureBatch_.NextMissingIndex];
        const auto definition = privateCaptureBatch_.Definitions[definitionIndex];
        const auto batchContext = privateCaptureBatch_.Context;
        bool accepted = false;
        bool deferred = false;
        const char* rejectionReason = nullptr;
        try
        {
            advancingCaptureBatch_ = true;
            accepted = RequestPrivateCapture(definition, &rejectionReason, &deferred);
            advancingCaptureBatch_ = false;
        }
        catch (...)
        {
            advancingCaptureBatch_ = false;
            throw;
        }
        if (privateCaptureBatch_.Status != CaptureBatchStatus::Running ||
            !session_ || *session_ != batchContext) return false;
        if (!accepted)
        {
            if (deferred)
                return true;
            const auto reason = GetPrivateCaptureResultReason();
            const std::string rejection = rejectionReason ? rejectionReason : "";
            FailPrivateCaptureBatch(!rejection.empty() ? rejection : !reason.empty()
                ? reason
                : "The next missing capture was rejected after residency readiness.");
            return false;
        }
        privateCaptureBatch_.Phase = CaptureBatchPhase::Capturing;
        return true;
    }

    /** Preserves a valid image when persistence fails and stops the batch before another capture is submitted. */
    void TerrainService::ConsumePrivateCaptureBatchImage()
    {
        const auto definitionIndex = privateCaptureBatch_.MissingDefinitionIndices[
            privateCaptureBatch_.NextMissingIndex];
        const auto& definition = privateCaptureBatch_.Definitions[definitionIndex];
        std::shared_ptr<const TerrainImage> image;
        try
        {
            advancingCaptureBatch_ = true;
            image = TakePrivateCaptureImage();
            advancingCaptureBatch_ = false;
        }
        catch (...)
        {
            advancingCaptureBatch_ = false;
            throw;
        }
        const auto cache = GetPrivateCaptureCacheResult();
        privateCaptureBatch_.Cache = cache;
        if (!image)
        {
            const auto reason = GetPrivateCaptureResultReason();
            FailPrivateCaptureBatch(reason.empty()
                ? "Private capture reported an image without returning immutable output."
                : reason, cache);
            return;
        }
        if (cache.Status != CacheStatus::Stored)
        {
            FailPrivateCaptureBatch("Completed capture persistence failed; cache status " +
                std::to_string(static_cast<int>(cache.Status)) + ".", cache, image);
            return;
        }
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture image persisted source=%s completed=%zu/%zu",
                definition.Source.SourceId.c_str(), privateCaptureBatch_.CompletedImages + 1,
                privateCaptureBatch_.TotalImages);
        ++privateCaptureBatch_.CompletedImages;
        ++privateCaptureBatch_.NextMissingIndex;
        privateCaptureBatch_.Phase = CaptureBatchPhase::AwaitingCaptureRetirement;
    }

    /** Continues only after the prior capture owner reached its native retirement boundary. */
    void TerrainService::ContinuePrivateCaptureBatch()
    {
        if (privateCaptureBatch_.NextMissingIndex < privateCaptureBatch_.MissingDefinitionIndices.size())
        {
            SubmitNextPrivateCapture();
            return;
        }
        privateCaptureBatch_.Status = CaptureBatchStatus::Completed;
        privateCaptureBatch_.Phase = CaptureBatchPhase::Idle;
        if (auto* log = MiniMap::Services::TryLog())
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch completed images=%zu cacheMisses=%zu totalBatchMs=%.2f",
                privateCaptureBatch_.CompletedImages, privateCaptureBatch_.MissingCacheImages,
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - privateCaptureBatch_.AdmissionStart).count());
#else
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain capture batch completed images=%zu cacheMisses=%zu",
                privateCaptureBatch_.CompletedImages, privateCaptureBatch_.MissingCacheImages);
#endif
        RetirePrivateStreaming();
    }

    /** Records terminal logical failure before requesting existing asynchronous session retirement. */
    void TerrainService::FailPrivateCaptureBatch(std::string reason, CacheResult cache,
        std::shared_ptr<const TerrainImage> unpersistedImage)
    {
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Failed)
            return;
        privateCaptureBatch_.Status = CaptureBatchStatus::Failed;
        privateCaptureBatch_.Phase = CaptureBatchPhase::Idle;
        privateCaptureBatch_.PendingHooks = nullptr;
        privateCaptureBatch_.Error = std::move(reason);
        if (cache.Status != CacheStatus::Unavailable || cache.Error)
            privateCaptureBatch_.Cache = cache;
        privateCaptureBatch_.UnpersistedImage = std::move(unpersistedImage);
        privateCaptureDefinition_.reset();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Error,
                "MiniMap: private terrain capture batch failed completed=%zu/%zu reason=%s",
                privateCaptureBatch_.CompletedImages, privateCaptureBatch_.TotalImages,
                privateCaptureBatch_.Error.c_str());
        if (privateCaptureBatch_.OwnsStreamingSession && privateStreaming_)
            privateStreaming_->RequestRetirement();
    }

    /** Withdraws logical batch progression without releasing any native session or capture owner. */
    void TerrainService::CancelPrivateCaptureBatch(std::string reason)
    {
        privateCaptureBatch_.Status = CaptureBatchStatus::Cancelled;
        privateCaptureBatch_.Phase = CaptureBatchPhase::Idle;
        privateCaptureBatch_.PendingHooks = nullptr;
        privateCaptureBatch_.Error = std::move(reason);
        privateCaptureDefinition_.reset();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                "MiniMap: private terrain capture batch cancelled completed=%zu/%zu reason=%s",
                privateCaptureBatch_.CompletedImages, privateCaptureBatch_.TotalImages,
                privateCaptureBatch_.Error.c_str());
    }

    /** Compares the exact copied world/cell/grid/layer/streaming-volume evidence used by the session. */
    bool TerrainService::HasSameCaptureResidency(
        const ITerrainDataProvider::CaptureDefinition& left,
        const ITerrainDataProvider::CaptureDefinition& right) noexcept
    {
        const auto& leftBounds = left.StreamingBounds;
        const auto& rightBounds = right.StreamingBounds;
        return left.OriginalWorldPackage == right.OriginalWorldPackage &&
            left.TargetGrids == right.TargetGrids &&
            left.ActivatedDataLayerAssets == right.ActivatedDataLayerAssets &&
            left.AdditionalPrivateWorldSubsystemClasses == right.AdditionalPrivateWorldSubsystemClasses &&
            left.AtmosphericSunlightIntensityMultiplier == right.AtmosphericSunlightIntensityMultiplier &&
            leftBounds.Minimum.X == rightBounds.Minimum.X && leftBounds.Minimum.Y == rightBounds.Minimum.Y &&
            leftBounds.Minimum.Z == rightBounds.Minimum.Z && leftBounds.Maximum.X == rightBounds.Maximum.X &&
            leftBounds.Maximum.Y == rightBounds.Maximum.Y && leftBounds.Maximum.Z == rightBounds.Maximum.Z;
    }

    /** Rejects a matching identity when any residency, clipping, registration or output setting differs. */
    bool TerrainService::HasSameCaptureOutput(
        const ITerrainDataProvider::CaptureDefinition& left,
        const ITerrainDataProvider::CaptureDefinition& right) noexcept
    {
        const auto& leftCapture = left.CaptureBounds;
        const auto& rightCapture = right.CaptureBounds;
        const auto& leftRegistration = left.ImageRegistration;
        const auto& rightRegistration = right.ImageRegistration;
        return left.Source.SourceId == right.Source.SourceId &&
            left.Source.ContentRevision == right.Source.ContentRevision && left.Page == right.Page &&
            HasSameCaptureResidency(left, right) &&
            left.InclusionBoxes == right.InclusionBoxes &&
            leftCapture.Minimum.X == rightCapture.Minimum.X && leftCapture.Minimum.Y == rightCapture.Minimum.Y &&
            leftCapture.Minimum.Z == rightCapture.Minimum.Z && leftCapture.Maximum.X == rightCapture.Maximum.X &&
            leftCapture.Maximum.Y == rightCapture.Maximum.Y && leftCapture.Maximum.Z == rightCapture.Maximum.Z &&
            leftRegistration.Origin.X == rightRegistration.Origin.X &&
            leftRegistration.Origin.Y == rightRegistration.Origin.Y && leftRegistration.U.X == rightRegistration.U.X &&
            leftRegistration.U.Y == rightRegistration.U.Y && leftRegistration.V.X == rightRegistration.V.X &&
            leftRegistration.V.Y == rightRegistration.V.Y &&
            left.CaptureWidthPixels == right.CaptureWidthPixels &&
            left.CaptureHeightPixels == right.CaptureHeightPixels && left.WidthPixels == right.WidthPixels &&
            left.HeightPixels == right.HeightPixels && left.SRgb == right.SRgb &&
            left.OutputEncoding == right.OutputEncoding &&
            left.OpaqueBackground == right.OpaqueBackground &&
            left.Exposure.ExposureMode == right.Exposure.ExposureMode &&
            left.Exposure.AutoExposureBias == right.Exposure.AutoExposureBias &&
            left.Exposure.ApplyPhysicalCameraExposure == right.Exposure.ApplyPhysicalCameraExposure &&
            left.Exposure.EnableEyeAdaptation == right.Exposure.EnableEyeAdaptation &&
            left.IsolateFloorBySceneDepth == right.IsolateFloorBySceneDepth;
    }

    /** Reads the retained logical capture outcome without advancing native capture retirement. */
    Capture::PrivateStreamingSession::CaptureResultStatus TerrainService::GetPrivateCaptureResultStatus() const noexcept
    {
        return privateStreaming_
            ? privateStreaming_->GetCaptureResultStatus()
            : Capture::PrivateStreamingSession::CaptureResultStatus::None;
    }

    /** Copies a terminal capture failure explanation without changing capture or session ownership. */
    std::string TerrainService::GetPrivateCaptureResultReason() const
    {
        return privateStreaming_ ? privateStreaming_->GetCaptureResultReason() : std::string{};
    }

    /** Remains inert during ordinary terrain use; retirement advances independently of provider/image admission. */
    void TerrainService::AdvancePrivateStreaming()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancement.ObserveServiceCallback();
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope timing(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::ServiceAdvance,
            privateStreaming_ && !privateStreaming_->GetDiagnosticCaptureLevel().empty()
                ? privateStreaming_->GetDiagnosticCaptureLevel()
                : GetCurrentCaptureDiagnosticLevel(),
            privateStreaming_ ? privateStreaming_->GetDiagnosticPhaseName() : "no_session", "");
#endif
        try
        {
            if (privateStreaming_) privateStreaming_->Advance();
            SubmitPendingImageProcessing();
            AcceptCompletedImageProcessing();
            AdvancePrivateCaptureBatch();
            if (privateStreaming_ && privateCaptureBatch_.Status != CaptureBatchStatus::Running &&
                privateStreaming_->GetStatus() == Capture::PrivateStreamingSession::Status::Retired &&
                privateStreaming_->TryShutdown())
            {
                privateStreaming_.reset();
                privateCaptureBatch_.OwnsStreamingSession = false;
            }
        }
        catch (const std::exception& error)
        {
            if (privateCaptureBatch_.Status == CaptureBatchStatus::Running)
                FailPrivateCaptureBatch(error.what());
            throw;
        }
        catch (...)
        {
            if (privateCaptureBatch_.Status == CaptureBatchStatus::Running)
                FailPrivateCaptureBatch("Private capture batch advancement threw an unknown exception.");
            throw;
        }
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Copies only the next requested page label; the diagnostics owner stores it in fixed memory. */
    std::string_view TerrainService::GetCurrentCaptureDiagnosticLevel() const noexcept
    {
        if (privateCaptureBatch_.Status != CaptureBatchStatus::Running)
            return {};
        if (privateCaptureBatch_.NextMissingIndex >= privateCaptureBatch_.MissingDefinitionIndices.size())
            return {};
        const auto definitionIndex = privateCaptureBatch_.MissingDefinitionIndices[
            privateCaptureBatch_.NextMissingIndex];
        if (definitionIndex >= privateCaptureBatch_.Definitions.size())
            return {};
        return privateCaptureBatch_.Definitions[definitionIndex].Page.CollectionKey;
    }
#endif

    /** Logical cancellation never destroys the native session or its callback owners. */
    void TerrainService::RetirePrivateStreaming()
    {
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running)
            CancelPrivateCaptureBatch("Private capture batch was cancelled by streaming retirement.");
        if (privateStreaming_)
            privateStreaming_->RequestRetirement();
    }

    /** Requires native unregistration acknowledgement before returning from the application before-EndPlay boundary. */
    bool TerrainService::BeforeGameplayWorldEnd(SDK::UWorld* world)
    {
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running &&
            privateCaptureBatch_.GameplayWorld == world)
            CancelPrivateCaptureBatch("Gameplay world ended before the capture batch completed.");
        return !privateStreaming_ || privateStreaming_->BeforeGameplayWorldEnd(world);
    }

    /** Keeps event advancement, hook ownership and NativeApi alive when any native acknowledgement is still missing. */
    bool TerrainService::ShutdownPrivateStreaming()
    {
        if (privateCaptureBatch_.Status == CaptureBatchStatus::Running)
            CancelPrivateCaptureBatch("Private capture batch was cancelled for shutdown.");
        if (privateStreaming_ && !privateStreaming_->TryShutdown())
            return false;
        if (privateStreaming_)
        {
            privateStreaming_.reset();
            privateCaptureBatch_.OwnsStreamingSession = false;
        }
        if (imageProcessing_)
            imageProcessing_->Stop();
        activeProcessingRequestId_ = 0;
        privateCaptureDefinition_.reset();
        return true;
    }

    /** Moves completed native readback pixels into the sole CPU job after existing retirement. */
    void TerrainService::SubmitPendingImageProcessing()
    {
        if (!privateStreaming_ || !imageProcessing_ || activeProcessingRequestId_ ||
            privateStreaming_->GetCaptureResultStatus() !=
                Capture::PrivateStreamingSession::CaptureResultStatus::Processing)
            return;
        std::size_t pixelCount = 0;
        auto pixels = privateStreaming_->TakeProcessingPixels(pixelCount);
        if (!pixels || pixelCount == 0 || !session_ || !privateCaptureDefinition_ ||
            nextProcessingRequestId_ == (std::numeric_limits<std::uint64_t>::max)())
        {
            privateStreaming_->CompleteImageProcessing(nullptr, "Terrain CPU work could not be admitted.");
            return;
        }
        std::size_t sceneDepthPixelCount = 0;
        std::unique_ptr<float[]> sceneDepthPixels;
        if (privateCaptureDefinition_->IsolateFloorBySceneDepth)
        {
            sceneDepthPixels = privateStreaming_->TakeProcessingDepthPixels(sceneDepthPixelCount);
            if (!sceneDepthPixels || sceneDepthPixelCount == 0)
            {
                privateStreaming_->CompleteImageProcessing(nullptr,
                    "Required terrain scene-depth readback was unavailable.");
                return;
            }
        }
        if (!TrySubmitImageProcessing(std::move(pixels), pixelCount,
            std::move(sceneDepthPixels), sceneDepthPixelCount))
            privateStreaming_->CompleteImageProcessing(nullptr,
                "Terrain CPU processing job could not be created or admitted.");
    }

    /** Copies stable request/cache/export values and admits one moved-pixel worker job. */
    bool TerrainService::TrySubmitImageProcessing(
        std::unique_ptr<std::uint16_t[]>&& pixels, std::size_t pixelCount,
        std::unique_ptr<float[]>&& sceneDepthPixels, std::size_t sceneDepthPixelCount)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto dispatchStart = std::chrono::steady_clock::now();
#endif
        try
        {
            Processing::TerrainImageProcessing::Job job;
            job.RequestId = ++nextProcessingRequestId_;
            job.WorldId = session_->WorldId;
            job.Generation = session_->Generation;
            job.Definition = *privateCaptureDefinition_;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            job.IsPerspectiveReference = job.Definition.IsPerspectiveReference;
            if (!job.IsPerspectiveReference)
                CreateCaptureCacheIdentity(job.Definition, job.CacheIdentity);
#else
            CreateCaptureCacheIdentity(job.Definition, job.CacheIdentity);
#endif
            job.CapturePixels = std::move(pixels);
            job.CapturePixelCount = pixelCount;
            job.SceneDepthPixels = std::move(sceneDepthPixels);
            job.SceneDepthPixelCount = sceneDepthPixelCount;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            job.FileCache = job.IsPerspectiveReference ? nullptr : fileCache_.get();
#else
            job.FileCache = fileCache_.get();
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            job.CaptureAdmissionAt = privateCaptureStart_;
            job.ExportDiagnostics = job.IsPerspectiveReference || exportCaptureDiagnostics_;
            job.RetainPreCompressionPixels = job.ExportDiagnostics &&
                HasDistinctPreCompressionDiagnostic(job.Definition);
            if (job.ExportDiagnostics && !GetCaptureDiagnosticPath(job.Definition,
                job.DiagnosticsDirectory, job.DiagnosticBaseName))
                job.DiagnosticPathUnavailable = true;
            job.GameThreadDispatchMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - dispatchStart).count();
            job.DispatchedAt = std::chrono::steady_clock::now();
#endif
            const auto requestId = job.RequestId;
            if (!imageProcessing_->TrySubmit(std::move(job)))
                return false;
            activeProcessingRequestId_ = requestId;
            if (privateCaptureBatch_.Status == CaptureBatchStatus::Running)
                privateCaptureBatch_.Phase = CaptureBatchPhase::Processing;
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    /** Polls the completion slot and publishes only the admitted image for the current generation. */
    void TerrainService::AcceptCompletedImageProcessing()
    {
        if (!imageProcessing_)
            return;
        Processing::TerrainImageProcessing::Result result;
        if (!imageProcessing_->TryTakeResult(result))
            return;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto acceptanceStart = std::chrono::steady_clock::now();
        const double completionToAcceptanceMs = std::chrono::duration<double, std::milli>(acceptanceStart - result.CompletedAt).count();
#endif
        const auto acceptedRequestId = activeProcessingRequestId_;
        activeProcessingRequestId_ = 0;
        if (result.RequestId != acceptedRequestId)
        {
            if (privateStreaming_ && privateStreaming_->GetCaptureResultStatus() ==
                Capture::PrivateStreamingSession::CaptureResultStatus::Processing)
                privateStreaming_->CompleteImageProcessing(nullptr,
                    "Terrain CPU processing returned an unexpected request identity.");
            return;
        }
        if (!IsCurrentImageProcessing(result.WorldId, result.Generation))
            return;
        const auto& definition = *privateCaptureDefinition_;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition.IsPerspectiveReference)
        {
            const bool exported = result.IsPerspectiveReference &&
                result.PerspectiveReferenceExported && !result.ProcessingFailed;
            const auto failureReason = result.ProcessingError.empty()
                ? std::string("Perspective reference export did not complete.")
                : result.ProcessingError;
            CompletePerspectiveReferenceProcessing(definition.Source.SourceId, exported,
                failureReason, result.DiagnosticErrors);
            return;
        }
#endif
        const bool imageMatches = result.Image && MatchesCaptureDefinition(*result.Image, definition);
        const bool cacheIdentityMatches = MatchesCaptureCacheIdentity(result.CacheIdentity, definition);
        if (!cacheIdentityMatches || (result.Image && !imageMatches))
        {
            result.Cache = {CacheStatus::InvalidInput};
            result.ProcessingError = "Terrain worker result did not match its admitted capture identity.";
        }
        privateCaptureCacheResult_ = result.Cache;
        const bool failed = result.ProcessingFailed || !imageMatches || !cacheIdentityMatches;
        if (failed && result.ProcessingError.empty())
            result.ProcessingError = "Terrain CPU image processing failed validation or conversion.";
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const std::string failureReasonForLog = result.ProcessingError;
#endif
        privateStreaming_->CompleteImageProcessing(failed ? nullptr : result.Image,
            failed ? std::move(result.ProcessingError) : std::string{});
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double acceptanceMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - acceptanceStart).count();
        LogImageProcessingResult(definition.Source.SourceId, failureReasonForLog,
            result.DiagnosticErrors, result.Timing.DispatchToStartMs, result.Timing.ConversionMs,
            result.Timing.InclusionMaskMs, result.Timing.OutputInitializationMs,
            result.Timing.MergedInclusionSpanCount,
            result.Timing.IncludedPixelCount, result.Timing.EncodeAndSealMs,
            result.Timing.CpuProcessingMs,
            completionToAcceptanceMs, result.Timing.GameThreadDispatchMs, acceptanceMs,
            result.Timing.CachePersistenceMs, result.Timing.CacheLockWaitMs,
            result.Timing.CacheLockHeldWorkMs, result.Timing.CacheFileOperationMs,
            result.Timing.DiagnosticExportMs, result.Timing.AdmissionToCompletionMs,
            result.Timing.WorkerExecutionMs);
#endif
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)
    /** Records a terminal export-only result through existing game-thread logging and capture ownership. */
    void TerrainService::CompletePerspectiveReferenceProcessing(const std::string& sourceId, bool exported,
        const std::string& failureReason, const std::vector<std::string>& diagnosticErrors)
    {
        privateStreaming_->CompletePerspectiveReference(exported,
            exported ? std::string{} : failureReason);
        if (auto* log = MiniMap::Services::TryLog())
        {
            MiniMap::Services::Logf(*log,
                exported ? MiniMap::Services::Level::Info : MiniMap::Services::Level::Warn,
                "MiniMap: perspective reference PNG source=%s result=%s reason=%s diagnosticErrors=%zu",
                sourceId.c_str(), exported ? "exported" : "failed",
                exported ? "" : failureReason.c_str(), diagnosticErrors.size());
            for (const auto& error : diagnosticErrors)
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                    "MiniMap: perspective reference diagnostic error: %s", error.c_str());
        }
    }
#endif

    /** Rejects obsolete or already-retired session work before examining its image/cache payload. */
    bool TerrainService::IsCurrentImageProcessing(const std::string& worldId,
        std::uint64_t generation) const noexcept
    {
        return session_ && session_->WorldId == worldId && session_->Generation == generation &&
            privateStreaming_ && privateCaptureDefinition_ &&
            privateStreaming_->GetCaptureResultStatus() ==
                Capture::PrivateStreamingSession::CaptureResultStatus::Processing;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Measures the existing game-thread cache mutex wait without retaining observer state. */
    void TerrainService::ObserveCacheLockWait(void* context, CacheActivity activity, bool entering) noexcept
    {
        if (activity != CacheActivity::FileLockWait)
            return;
        auto& observation = *static_cast<CacheLockWaitObservation*>(context);
        if (entering)
        {
            observation.StartedAt = std::chrono::steady_clock::now();
            observation.Active = true;
            return;
        }
        if (!observation.Active)
            return;
        observation.WaitMs += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - observation.StartedAt).count();
        observation.Active = false;
    }

    /** Emits returned worker diagnostics from the game thread and separates worker time from blocking time. */
    void TerrainService::LogImageProcessingResult(const std::string& sourceId,
        const std::string& processingError, const std::vector<std::string>& diagnosticErrors,
        double dispatchToStartMs,
        double conversionMs, double inclusionMaskMs, double outputInitializationMs,
        std::size_t mergedSpanCount,
        std::size_t includedPixelCount, double encodeAndSealMs,
        double cpuProcessingMs, double completionToAcceptanceMs, double dispatchMs,
        double acceptanceMs, double cachePersistenceMs, double cacheLockWaitMs,
        double cacheLockHeldWorkMs, double cacheFileOperationMs, double diagnosticExportMs,
        double admissionToWorkerCompletionMs,
        double workerExecutionMs) const
    {
        if (auto* log = MiniMap::Services::TryLog())
        {
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: terrain CPU processing source=%s gameThreadDispatchMs=%.2f workerStartDelayMs=%.2f halfFloatConversionDownsampleTransferMs=%.2f spanGenerationMergingMs=%.2f outputInitializationMs=%.2f mergedSpans=%zu includedPixels=%zu encodeSealMs=%.2f cpuProcessingMs=%.2f workerExecutionMs=%.2f completionToAcceptanceMs=%.2f gameThreadAcceptanceMs=%.2f admissionToWorkerCompletionMs=%.2f cachePersistenceMs=%.2f cacheLockWaitMs=%.2f cacheLockHeldWorkMs=%.2f cacheFileOperationMs=%.2f diagnosticExportMs=%.2f",
                sourceId.c_str(), dispatchMs, dispatchToStartMs, conversionMs, inclusionMaskMs,
                outputInitializationMs,
                mergedSpanCount, includedPixelCount,
                encodeAndSealMs, cpuProcessingMs, workerExecutionMs,
                completionToAcceptanceMs, acceptanceMs, admissionToWorkerCompletionMs, cachePersistenceMs,
                cacheLockWaitMs, cacheLockHeldWorkMs, cacheFileOperationMs, diagnosticExportMs);
            if (!processingError.empty())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Error,
                    "MiniMap: terrain CPU processing failed source=%s reason=%s",
                    sourceId.c_str(), processingError.c_str());
            for (const auto& error : diagnosticErrors)
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                    "MiniMap: terrain diagnostic export failed source=%s reason=%s",
                    sourceId.c_str(), error.c_str());
        }
    }
#endif

    /** Reads state without submitting work or consulting native objects. */
    Capture::PrivateStreamingSession::Status TerrainService::GetPrivateStreamingStatus() const noexcept
    {
        return privateStreaming_ ? privateStreaming_->GetStatus() : Capture::PrivateStreamingSession::Status::Inactive;
    }

    /** Returns copied failure evidence without changing native ownership. */
    std::string TerrainService::GetPrivateStreamingReason() const
    {
        return privateStreaming_ ? privateStreaming_->GetReason() : std::string{};
    }
#endif

    /** Shares only CPU availability/image ownership; this call never progresses acquisition. */
    TerrainImageDelivery TerrainService::ImageRequest::GetDelivery() const
    {
        return state_ ? state_->GetDelivery() : TerrainImageDelivery{};
    }

    /** Queues an exact selection-stamped demand without calling the provider or touching files. */
    TerrainService::ImageRequest TerrainService::RequestImage(ImageRequestParameters parameters)
    {
        auto state = std::make_shared<Acquisition::TerrainImageAcquisition>(std::move(parameters),
            GetProvider(selectedProvider_), physicalPosition_.value_or(ITerrainDataProvider::Position{}));
        const auto& context = state->parameters_.Context;
        if (!IsRequestCurrent(*state) || !state->parameters_.SamplePosition.IsFinite() ||
            !context.RequestGeneration || !TerrainImage::IsValidSourceDimensions(
                state->parameters_.WidthPixels, state->parameters_.HeightPixels) ||
            state->parameters_.PixelX % 4u || state->parameters_.PixelY % 4u ||
            (lastRequestStamp_ && context.RequestGeneration <= lastRequestStamp_->RequestGeneration))
        {
            state->Fail("Invalid, stale or reused terrain request identity or rectangle.");
            return ImageRequest(std::move(state));
        }
        auto admittedStamp = context;
        imageRequests_.push_back(state);
        try
        {
            pendingImageRequests_.push_back(state);
        }
        catch (...)
        {
            imageRequests_.pop_back();
            throw;
        }
        lastRequestStamp_ = std::move(admittedStamp);
        return ImageRequest(std::move(state));
    }

    /** Preserves old demand unless its replacement has been successfully admitted by this service. */
    TerrainService::ImageRequest TerrainService::ReplaceImageRequest(
        const ImageRequest& previous, ImageRequestParameters parameters)
    {
        if (!previous.state_ || std::find(imageRequests_.begin(), imageRequests_.end(), previous.state_) ==
            imageRequests_.end())
        {
            auto rejected = std::make_shared<Acquisition::TerrainImageAcquisition>(std::move(parameters),
                nullptr, ITerrainDataProvider::Position{});
            rejected->Fail("Cannot replace a foreign or withdrawn terrain request.");
            return ImageRequest(std::move(rejected));
        }
        auto replacement = RequestImage(std::move(parameters));
        if (replacement.state_->IsPending())
        {
            WithdrawImageRequest(previous);
            previous.state_->delivery_.Error = "Terrain request superseded.";
        }
        return replacement;
    }

    /** Withdrawal retains the exact original stamp/region on all copies of the observation handle. */
    TerrainImageDelivery TerrainService::WithdrawImageRequest(const ImageRequest& request)
    {
        const auto found = std::find(imageRequests_.begin(), imageRequests_.end(), request.state_);
        if (found == imageRequests_.end()) return request.GetDelivery();
        request.state_->Withdraw();
        imageRequests_.erase(found);
        std::erase(pendingImageRequests_, request.state_);
        request.state_->delivery_.Error = "Terrain request withdrawn.";
        return request.GetDelivery();
    }

    /** Completes available work for one queued request, without a phase cap or timing allowance. */
    void TerrainService::AdvanceImageRequests()
    {
        if (advancingImages_ || pendingImageRequests_.empty()) return;
        auto request = pendingImageRequests_.front();
        pendingImageRequests_.pop_front();
        if (!IsRequestCurrent(*request)) return;
        advancingImages_ = true;
        try
        {
            request->Advance(*this);
            if (request->IsPending() && IsRequestCurrent(*request)) pendingImageRequests_.push_back(request);
            advancingImages_ = false;
        }
        catch (const std::exception& error)
        {
            advancingImages_ = false;
            if (IsRequestCurrent(*request)) request->Fail(error.what());
            throw;
        }
        catch (...)
        {
            advancingImages_ = false;
            if (IsRequestCurrent(*request)) request->Fail("Terrain acquisition threw an unknown exception.");
            throw;
        }
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)
    /** Borrows one observer through the unchanged advancement, restoring it on every exception path. */
    void TerrainService::AdvanceImageRequests(const ImageRequestTrace& trace)
    {
        if (advancingImages_) return;
        imageRequestTrace_ = &trace;
        try
        {
            AdvanceImageRequests();
        }
        catch (...)
        {
            imageRequestTrace_ = nullptr;
            throw;
        }
        imageRequestTrace_ = nullptr;
    }
#endif

    /** Uses existing selection and delivery identity; no second native-world or generation registry exists. */
    bool TerrainService::IsRequestCurrent(const Acquisition::TerrainImageAcquisition& request) const noexcept
    {
        const auto& parameters = request.parameters_;
        return request.IsPending() && session_ && physicalPosition_ &&
            parameters.Context.WorldId == session_->WorldId &&
            parameters.Context.SessionGeneration == session_->Generation &&
            parameters.Context.SelectionRevision == selectionRevision_ &&
            parameters.Provider == selectedProvider_ && selectedProvider_.IsRegistered() &&
            parameters.RegionId == selectedRegionId_;
    }

    /** Invalidates even externally retained completed handles; no source operation or filesystem work occurs. */
    void TerrainService::InvalidateImageRequests() noexcept
    {
        for (const auto& request : imageRequests_) request->Withdraw();
        imageRequests_.clear();
        pendingImageRequests_.clear();
        retainedSource_ = {};
    }

    /** Validates metadata and transfers existing blocks without decompression or recompression. */
    std::optional<TerrainImage> TerrainService::IngestBc1(TerrainImage::Identity identity,
        std::uint32_t width, std::uint32_t height, TerrainImage::Registration registration,
        bool sRgb, std::vector<std::uint8_t>&& blocks)
    {
        if (!identity.IsValid() || !registration.IsValid() ||
            !TerrainImage::IsValidSourceDimensions(width, height) ||
            !Processing::TerrainBc1Codec::Validate(blocks, width, height)) return std::nullopt;
        return TerrainImage(std::move(identity), width, height, registration, sRgb, std::move(blocks));
    }

    /** Validates exact RGBA8 size and transfers the complete pixel allocation without copying. */
    std::optional<TerrainImage> TerrainService::IngestRgba8(TerrainImage::Identity identity,
        std::uint32_t width, std::uint32_t height, TerrainImage::Registration registration,
        bool sRgb, std::vector<std::uint8_t>&& pixels)
    {
        const auto requiredBytes = TerrainImage::CalculateByteCount(width, height, TerrainImage::Encoding::Rgba8);
        if (!identity.IsValid() || !registration.IsValid() ||
            !TerrainImage::IsValidSourceDimensions(width, height) || !requiredBytes ||
            pixels.size() != *requiredBytes) return std::nullopt;
        return TerrainImage(std::move(identity), width, height, registration, sRgb,
            TerrainImage::Encoding::Rgba8, std::move(pixels));
    }

    /** Encodes transient RGB8 into the sole immutable canonical image allocation. */
    std::optional<TerrainImage> TerrainService::IngestRgb(TerrainImage::Identity identity,
        std::uint32_t width, std::uint32_t height, TerrainImage::Registration registration,
        bool sRgb, std::span<const std::uint8_t> pixels, std::size_t rowStride)
    {
        if (!identity.IsValid() || !registration.IsValid() ||
            !TerrainImage::IsValidSourceDimensions(width, height)) return std::nullopt;
        std::vector<std::uint8_t> blocks;
        if (!Processing::TerrainBc1Codec::EncodeRgb(pixels, width, height, rowStride, blocks))
            return std::nullopt;
        return TerrainImage(std::move(identity), width, height, registration, sRgb, std::move(blocks));
    }

    /** Scales the affine basis by logical pixel ratios, excluding compressed block padding. */
    std::optional<TerrainImage> TerrainService::ExtractImage(const TerrainImage& image,
        std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height)
    {
        if (x == 0 && y == 0 && width == image.GetWidthPixels() && height == image.GetHeightPixels())
            return image;
        if (!TerrainImage::IsValidSourceDimensions(width, height) || x >= image.GetWidthPixels() || y >= image.GetHeightPixels() ||
            width > image.GetWidthPixels() - x || height > image.GetHeightPixels() - y || x % 4u || y % 4u)
            return std::nullopt;
        const auto& original = image.GetRegistration();
        const double u = static_cast<double>(width) / image.GetWidthPixels();
        const double v = static_cast<double>(height) / image.GetHeightPixels();
        TerrainImage::Registration registration{original.ImageToWorld(
            static_cast<double>(x) / image.GetWidthPixels(), static_cast<double>(y) / image.GetHeightPixels()),
            {original.U.X * u, original.U.Y * u}, {original.V.X * v, original.V.Y * v}};
        if (!registration.IsValid()) return std::nullopt;
        std::vector<std::uint8_t> payload;
        if (image.GetEncoding() == TerrainImage::Encoding::Bc1)
        {
            if (!Processing::TerrainBc1Codec::Extract(image.GetPayloadBytes(), image.GetWidthPixels(),
                image.GetHeightPixels(), x, y, width, height, payload)) return std::nullopt;
        }
        else if (image.GetEncoding() == TerrainImage::Encoding::Rgba8)
        {
            payload.resize(static_cast<std::size_t>(width) * height * 4u);
            for (std::uint32_t row = 0; row < height; ++row)
            {
                const auto sourceOffset = (static_cast<std::size_t>(y + row) * image.GetWidthPixels() + x) * 4u;
                const auto destinationOffset = static_cast<std::size_t>(row) * width * 4u;
                std::copy_n(image.GetPayloadBytes().data() + sourceOffset,
                    static_cast<std::size_t>(width) * 4u, payload.data() + destinationOffset);
            }
        }
        else return std::nullopt;
        return TerrainImage(image.GetIdentity(), width, height, registration, image.IsSRgb(),
            image.GetEncoding(), std::move(payload));
    }

#if defined(MODLOADER_CLIENT_BUILD)
    /** Installs immutable application settings before any concurrent file operation. */
    bool TerrainService::ConfigureTerrainCache(const CacheConfiguration& configuration)
    {
        if (fileCache_)
        {
            if (!fileCache_->HasConfiguration(configuration) ||
                (imageProcessing_ && imageProcessing_->IsBusy())) return false;
            fileCache_->Close();
        }
        else
        {
            if (configuration.Root.empty() || !configuration.Root.is_absolute()) return false;
            fileCache_ = std::make_unique<Cache::TerrainFileCache>(configuration);
        }
        if (!imageProcessing_)
            imageProcessing_ = std::make_unique<Processing::TerrainImageProcessing>();
        if (!imageProcessing_->Start())
            return false;
        return true;
    }

    /** Reports the configured subtree without creating it. */
    bool TerrainService::GetTerrainCacheRoot(std::filesystem::path& root) const
    {
        if (!fileCache_) return false;
        root = fileCache_->GetRoot();
        return true;
    }

    /** Opens only after root invalidation, without changing cache identity or configuration. */
    void TerrainService::OpenTerrainCache()
    {
        if (fileCache_) fileCache_->Open();
    }

    /** Closes the instance independently of application root-cache locks and metadata. */
    void TerrainService::CloseTerrainCache()
    {
        if (imageProcessing_)
            imageProcessing_->Stop();
        if (fileCache_) fileCache_->Close();
    }

    /** Delegates subtree clearing and concurrent IO exclusion to the cache owner. */
    bool TerrainService::ClearTerrainCache()
    {
        return fileCache_ && fileCache_->Clear();
    }

    /** Forwards complete generic page evidence to the sole file IO owner without source access. */
    TerrainService::CacheResult TerrainService::TryLoadCacheTile(const Cache::TerrainCacheIdentity& key,
        int chunkX, int chunkY, std::vector<std::uint8_t>& compressedChunk, const CacheTrace* trace) const
    {
        if (!fileCache_) return {};
        return fileCache_->TryLoadChunk(key, chunkX, chunkY, compressedChunk, trace);
    }

    /** Persists existing compressed source bytes without conversion or acquisition. */
    TerrainService::CacheResult TerrainService::StoreCachePage(const Cache::TerrainCacheIdentity& key,
        const std::uint8_t* sourceData, std::size_t sourceDataSize, const CacheTrace* trace) const
    {
        if (!fileCache_) return {};
        return fileCache_->StoreSourceTile(key, sourceData, sourceDataSize, trace);
    }
#endif

    /** Replaces prior session ownership only after copying/validating the next identity. */
    bool TerrainService::BeginSession(const Session& session)
    {
        if (!session.IsValid()) return false;
        if (session_ && *session_ == session) return true;
        Session nextSession = session;
#if defined(MODLOADER_CLIENT_BUILD)
        RetirePrivateStreaming();
#endif
        AdvanceSelectionRevision();
        ClearSession();
        session_ = std::move(nextSession);
        return true;
    }

    /** Clears only the expected active session, ignoring obsolete world-end notifications. */
    bool TerrainService::StopSession(const Session& session)
    {
        if (!session_ || *session_ != session) return false;
#if defined(MODLOADER_CLIENT_BUILD)
        RetirePrivateStreaming();
#endif
        AdvanceSelectionRevision();
        ClearSession();
        return true;
    }

    /** Validates/copies coverage before admitting externally constructed shared provider ownership. */
    TerrainService::Registration TerrainService::RegisterProvider(
        std::shared_ptr<ITerrainDataProvider> provider)
    {
        if (!session_ || !provider) return {};
        auto coverage = provider->DescribeCoverage();
        if (!coverage.IsValid() || coverage.WorldId != session_->WorldId ||
            !CanRegister(provider.get(), coverage)) return {};
        Entry entry{std::move(provider), std::move(coverage),
            std::make_shared<const RegistrationIdentity>()};
        Registration registration(entry.Identity);
        entries_.push_back(std::move(entry));
        try
        {
            RefreshSelection();
        }
        catch (...)
        {
            entries_.pop_back();
            throw;
        }
        return registration;
    }

    /** Withdraws a local registration immediately and selects any remaining applicable source. */
    bool TerrainService::UnregisterProvider(const Registration& registration)
    {
        for (auto entry = entries_.begin(); entry != entries_.end(); ++entry)
        {
            if (Registration(entry->Identity) != registration) continue;
            entries_.erase(entry);
            RefreshSelection();
            return true;
        }
        return false;
    }

    /** Provides explicit shared ownership for metadata/capability use, never an unowned durable provider pointer. */
    std::shared_ptr<ITerrainDataProvider> TerrainService::GetProvider(
        const Registration& registration) const
    {
        const auto* entry = FindEntry(registration);
        return entry ? entry->Provider : nullptr;
    }

    /** Records finite current-session physical position; stale notifications cannot replace current selection. */
    bool TerrainService::UpdatePlayerPosition(const PhysicalPlayerSample& sample)
    {
        if (!session_ || *session_ != sample.Context) return false;
        if (!sample.WorldPosition.IsFinite())
        {
            physicalPosition_.reset();
            RefreshSelection();
            return false;
        }
        physicalPosition_ = sample.WorldPosition;
        RefreshSelection();
        return true;
    }

    /** Returns copied observation identity without transferring service registration ownership. */
    std::optional<TerrainService::Selection> TerrainService::GetSelection() const
    {
        if (!session_ || !selectedProvider_.IsRegistered()) return std::nullopt;
        return Selection{*session_, selectedProvider_, selectedRegionId_, selectionRevision_};
    }

    /** Membership is not player selection: Default rejects any Alternate's retained marker positions. */
    bool TerrainService::SelectionCoverage::ContainsMarker(ITerrainDataProvider::Position position) const noexcept
    {
        if (!Current.Provider.IsRegistered() || !position.IsFinite()) return false;
        if (SelectedBounds) return SelectedBounds->Contains(position);
        for (const auto& bounds : AlternateBounds)
            if (bounds.Contains(position)) return false;
        return true;
    }

    /** Uses only the immutable coverage copied at registration, including unavailable image sources. */
    std::optional<TerrainService::SelectionCoverage> TerrainService::GetSelectionCoverage() const
    {
        const auto selection = GetSelection();
        if (!selection) return std::nullopt;
        SelectionCoverage observation;
        observation.Current = *selection;
        for (const auto& entry : entries_)
        {
            if (entry.Coverage.Role != ITerrainDataProvider::CoverageRole::Alternate) continue;
            for (const auto& region : entry.Coverage.Regions)
            {
                observation.AlternateBounds.push_back(region.SelectionBounds);
                if (Registration(entry.Identity) == selection->Provider && region.Id == selection->RegionId)
                    observation.SelectedBounds = region.SelectionBounds;
            }
        }
        return observation;
    }

    /** Locates an entry by its unique weak ownership identity, also rejecting foreign-service handles. */
    const TerrainService::Entry* TerrainService::FindEntry(
        const Registration& registration) const noexcept
    {
        for (const auto& entry : entries_)
        {
            if (Registration(entry.Identity) == registration) return &entry;
        }
        return nullptr;
    }

    /** Rejects duplicate objects/identifiers/defaults and ambiguous alternate-region coverage. */
    bool TerrainService::CanRegister(const ITerrainDataProvider* provider,
        const ITerrainDataProvider::Coverage& coverage) const noexcept
    {
        for (const auto& entry : entries_)
        {
            if (entry.Provider.get() == provider || entry.Coverage.ProviderId == coverage.ProviderId)
                return false;
            if (entry.Coverage.Role == ITerrainDataProvider::CoverageRole::Default &&
                coverage.Role == ITerrainDataProvider::CoverageRole::Default) return false;
            if (HasRegionConflict(entry.Coverage, coverage)) return false;
        }
        return true;
    }

    /** Detects duplicate region IDs and positive-volume intersections, including regions of one world session. */
    bool TerrainService::HasRegionConflict(const ITerrainDataProvider::Coverage& left,
        const ITerrainDataProvider::Coverage& right) noexcept
    {
        for (const auto& leftRegion : left.Regions)
        {
            for (const auto& rightRegion : right.Regions)
            {
                if (leftRegion.Id == rightRegion.Id ||
                    leftRegion.SelectionBounds.Overlaps(rightRegion.SelectionBounds)) return true;
            }
        }
        return false;
    }

    /** Uses mutually exclusive alternate boxes first; a lone default requires a valid physical sample too. */
    void TerrainService::RefreshSelection()
    {
        if (!session_ || !physicalPosition_)
        {
            SetSelection({}, {});
            return;
        }
        const Entry* defaultEntry = nullptr;
        for (const auto& entry : entries_)
        {
            if (entry.Coverage.Role == ITerrainDataProvider::CoverageRole::Default)
                defaultEntry = &entry;
            for (const auto& region : entry.Coverage.Regions)
            {
                if (!region.SelectionBounds.Contains(*physicalPosition_)) continue;
                SetSelection(Registration(entry.Identity), region.Id);
                return;
            }
        }
        SetSelection(defaultEntry ? Registration(defaultEntry->Identity) : Registration{}, {});
    }

    /** Preserves revision on same-region motion; changes carry a newly issued observation revision. */
    void TerrainService::SetSelection(Registration registration, const std::string& regionId)
    {
        if (selectedProvider_ == registration && selectedRegionId_ == regionId) return;
        std::string nextRegionId = regionId;
        AdvanceSelectionRevision();
        InvalidateImageRequests();
        selectedProvider_ = std::move(registration);
        selectedRegionId_.swap(nextRegionId);
    }

    /** Fails explicitly before observation identity could wrap and alias an older selection. */
    void TerrainService::AdvanceSelectionRevision()
    {
        if (selectionRevision_ == (std::numeric_limits<std::uint64_t>::max)())
            throw std::overflow_error("Terrain selection revision exhausted.");
        ++selectionRevision_;
    }

    /** Invalidates all handles before releasing providers; retains no synthetic async retirement state. */
    void TerrainService::ClearSession() noexcept
    {
        InvalidateImageRequests();
        lastRequestStamp_.reset();
        selectedProvider_ = {};
        selectedRegionId_.clear();
        physicalPosition_.reset();
        entries_.clear();
        session_.reset();
    }
}
