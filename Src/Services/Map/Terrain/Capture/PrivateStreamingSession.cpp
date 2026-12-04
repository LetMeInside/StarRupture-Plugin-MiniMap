// Orchestrates one retained private region using typed SDK ownership and isolated genuine ABI bridges.
// Submission is internal and explicit; this file adds no automatic request, scheduler or capture work.
#if defined(MODLOADER_CLIENT_BUILD)
#include "PrivateStreamingSession.h"
#include "PackageLoadOperation.h"
#include "WorldPartitionAdmissionScope.h"
#include "WorldPartitionUnregistration.h"
#include "Map/Terrain/TerrainProfile.h"
#include "Native/NativeApi.h"
#include "Services/Log.h"
#include "SDK/Engine_classes.hpp"
#include "SDK/Niagara_classes.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <string_view>
#include <utility>

namespace Services::Map::Terrain::Capture
{

    /** Owns the private manager's native return array; instances remain owned by the retained world graph. */
    struct PrivateStreamingSession::DataLayerList final
    {
        SDK::TArray<SDK::UDataLayerInstance*> Values;
        /** Uses the private manager's native enumeration without constructing SDK-owned native containers. */
        explicit DataLayerList(const SDK::UDataLayerManager* manager)
            : Values(manager->GetDataLayerInstances()) {}
        /** Balances the native return allocation even when layer validation rejects a requirement. */
        ~DataLayerList()
        {
            MiniMapNative::Get()->texture.memoryFree(const_cast<SDK::UDataLayerInstance**>(Values.GetDataPtr()));
        }
    };

    /** Keeps construction inert, including hook and render-fence state. */
    PrivateStreamingSession::PrivateStreamingSession() = default;

    /** Never converts failure to successful retirement by dropping pointers. */
    PrivateStreamingSession::~PrivateStreamingSession()
    {
        if ((status_ != Status::Inactive && status_ != Status::Retired) || hook_.HasRetirementDebt())
            std::terminate();
    }

    /** Writes a stable rejection code without allocating and returns false to the calling gate. */
    bool PrivateStreamingSession::RejectAdmission(const char** rejectionReason, const char* reason) noexcept
    {
        if (rejectionReason)
            *rejectionReason = reason;
        return false;
    }

    /** Defers only transient native GC/purge guards; missing bindings and identity failures stay terminal. */
    bool PrivateStreamingSession::IsTemporaryAdmissionBlock(const char* reason) noexcept
    {
        return reason && (std::strcmp(reason, "garbage-collection-locking-active") == 0 ||
            std::strcmp(reason, "incremental-purge-pending") == 0 ||
            std::strcmp(reason, "incremental-reachability-pending") == 0);
    }

    /** Requires game-thread ownership and complete native dependencies outside collection/purge work. */
    bool PrivateStreamingSession::CanAdvance(const char** rejectionReason) const
    {
        const auto* api = MiniMapNative::Get();
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (!api)
            return RejectAdmission(rejectionReason, "native-api-unavailable");
        if (!api->captureAdmission.IsComplete())
            return RejectAdmission(rejectionReason, "capture-admission-bindings-incomplete");
        if (!api->packageLoad.IsComplete())
            return RejectAdmission(rejectionReason, "package-load-bindings-incomplete");
        if (!api->player.isGameThread())
            return RejectAdmission(rejectionReason, "not-on-native-game-thread");
        if (!api->asset.exitPurge)
            return RejectAdmission(rejectionReason, "exit-purge-binding-unavailable");
        if (*api->asset.exitPurge)
            return RejectAdmission(rejectionReason, "exit-purge-active");
        if (api->world.isGarbageCollectingAndLocking())
            return RejectAdmission(rejectionReason, "garbage-collection-locking-active");
        if (api->world.isIncrementalPurgePending())
            return RejectAdmission(rejectionReason, "incremental-purge-pending");
        if (api->world.isIncrementalReachabilityPending())
            return RejectAdmission(rejectionReason, "incremental-reachability-pending");
        if (!api->texture.memoryFree)
            return RejectAdmission(rejectionReason, "native-memory-free-binding-unavailable");
        return true;
    }

    /** Rejects vacuous evidence, reused private package identities and invalid regional requirements. */
    bool PrivateStreamingSession::IsDefinitionValid(const PrivateStreamingDefinition& definition)
    {
        if (!definition.SourcePackage.IsValid() || !definition.DestinationPackage.IsValid() ||
            definition.SourcePackage == definition.DestinationPackage ||
            definition.TargetGrids.empty() || !std::isfinite(definition.Radius) || definition.Radius <= 0)
            return false;
        for (double position : definition.SourcePosition)
        {
            if (!std::isfinite(position))
                return false;
        }
        for (const auto& grid : definition.TargetGrids)
        {
            if (!grid.IsValid())
                return false;
        }
        for (std::size_t index = 0; index < definition.DataLayers.size(); ++index)
        {
            const auto& layer = definition.DataLayers[index];
            if (!layer.AssetPackage.IsValid() || !layer.AssetName.IsValid() || layer.State > 2)
                return false;
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                if (definition.DataLayers[previous].AssetPackage == layer.AssetPackage &&
                    definition.DataLayers[previous].AssetName == layer.AssetName)
                    return false;
            }
        }
        for (std::size_t index = 0; index < definition.RequiredCells.size(); ++index)
        {
            const auto& cell = definition.RequiredCells[index];
            if (!cell.SourcePackage.IsValid() || !cell.PrivatePackage.IsValid() ||
                cell.SourcePackage == cell.PrivatePackage)
                return false;
            for (std::size_t previous = 0; previous < index; ++previous)
            {
                const auto& existing = definition.RequiredCells[previous];
                if (existing.SourcePackage == cell.SourcePackage &&
                    existing.PrivatePackage == cell.PrivatePackage)
                    return false;
                if (existing.PrivatePackage == cell.PrivatePackage &&
                    existing.SourcePackage != cell.SourcePackage)
                    return false;
            }
        }
        return true;
    }

    /** Publishes ownership before any subsequent native call can remove the object from its world graph. */
    void PrivateStreamingSession::Retain(SDK::UObject* object)
    {
        if (object && std::find(owners_.begin(), owners_.end(), object) == owners_.end())
        {
            owners_.push_back(object);
            MiniMapNative::Get()->asset.retainObject(object);
        }
    }

    /** Checks admission invariants, installs the scoped hook and submits the genuine asynchronous root request. */
    bool PrivateStreamingSession::Submit(PrivateStreamingDefinition definition, SDK::UWorld* gameplayWorld,
        std::uint64_t generation, const ITerrainDataProvider::CaptureDefinition& residencyDefinition,
        MiniMap::Services::INativeHooks& hooks, const char** rejectionReason)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (status_ != Status::Inactive)
            return RejectAdmission(rejectionReason, "private-session-not-inactive");
        if (!CanAdvance(rejectionReason))
            return false;
        if (!gameplayWorld)
            return RejectAdmission(rejectionReason, "gameplay-world-unavailable");
        if (!generation)
            return RejectAdmission(rejectionReason, "gameplay-generation-invalid");
        const float atmosphericSunlightIntensityMultiplier =
            residencyDefinition.AtmosphericSunlightIntensityMultiplier;
        if (!std::isfinite(atmosphericSunlightIntensityMultiplier) || atmosphericSunlightIntensityMultiplier < 0.0f)
            return RejectAdmission(rejectionReason, "private-atmospheric-sunlight-multiplier-invalid");
        if (!IsDefinitionValid(definition))
            return RejectAdmission(rejectionReason, "converted-streaming-definition-invalid");
        auto originalWorldPackage = residencyDefinition.OriginalWorldPackage;
        auto targetGridNames = residencyDefinition.TargetGrids;
        auto activatedDataLayerAssets = residencyDefinition.ActivatedDataLayerAssets;
        auto additionalPrivateWorldSubsystemClasses = residencyDefinition.AdditionalPrivateWorldSubsystemClasses;
        const auto streamingBounds = residencyDefinition.StreamingBounds;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto hookInstallStart = std::chrono::steady_clock::now();
#endif
        const bool hookInstalled = hook_.Install(hooks, rejectionReason);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double hookInstallMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - hookInstallStart).count();
#endif
        if (!hookInstalled)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            if (auto* log = MiniMap::Services::TryLog())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                    "MiniMap: private streaming admission hookInstallMs=%.2f accepted=0 rejection=%s",
                    hookInstallMs, rejectionReason && *rejectionReason ? *rejectionReason : "unknown");
#endif
            return false;
        }
        definition_ = std::move(definition);
        originalWorldPackage_ = std::move(originalWorldPackage);
        targetGridNames_ = std::move(targetGridNames);
        activatedDataLayerAssets_ = std::move(activatedDataLayerAssets);
        additionalPrivateWorldSubsystemClasses_ = std::move(additionalPrivateWorldSubsystemClasses);
        streamingBounds_ = streamingBounds;
        _atmosphericSunlightIntensityMultiplier = atmosphericSunlightIntensityMultiplier;
        _atmosphericSunlightConfigured = _atmosphericSunlightIntensityMultiplier == 1.0f;
        gameplayWorld_ = gameplayWorld;
        generation_ = generation;
        status_ = Status::LoadingRoot;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress("loading_root_package");
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto rootSubmitStart = std::chrono::steady_clock::now();
#endif
        const bool accepted = SubmitRoot();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double rootSubmitCallMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - rootSubmitStart).count();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private streaming root submission hookInstallMs=%.2f rootSubmitCallMs=%.2f accepted=%u",
                hookInstallMs, rootSubmitCallMs, accepted ? 1u : 0u);
#endif
        if (!accepted && rejectionReason && !*rejectionReason)
            *rejectionReason = "root-package-submission-not-accepted";
        return accepted;
    }

    /** Compares exact stable residency metadata while ignoring output and generated private identities. */
    bool PrivateStreamingSession::HasCompatibleResidency(
        const ITerrainDataProvider::CaptureDefinition& definition) const noexcept
    {
        const auto& left = streamingBounds_;
        const auto& right = definition.StreamingBounds;
        return originalWorldPackage_ == definition.OriginalWorldPackage &&
            targetGridNames_ == definition.TargetGrids &&
            activatedDataLayerAssets_ == definition.ActivatedDataLayerAssets &&
            _atmosphericSunlightIntensityMultiplier == definition.AtmosphericSunlightIntensityMultiplier &&
            left.Minimum.X == right.Minimum.X && left.Minimum.Y == right.Minimum.Y &&
            left.Minimum.Z == right.Minimum.Z && left.Maximum.X == right.Maximum.X &&
            left.Maximum.Y == right.Maximum.Y && left.Maximum.Z == right.Maximum.Z;
    }

    /** Requires current ready residency and a debt-free slot before creating a fresh native capture owner. */
    bool PrivateStreamingSession::RequestCapture(
        const ITerrainDataProvider::CaptureDefinition& definition, std::uint64_t generation,
        const char** rejectionReason, bool* deferred)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (deferred)
            *deferred = false;
        if (!CheckCaptureRequest(definition, generation, rejectionReason, deferred))
            return false;
        return SubmitCapture(definition, rejectionReason, deferred);
    }

    /** Reports the first stable identity mismatch or temporary guard without creating native ownership. */
    bool PrivateStreamingSession::CheckCaptureRequest(
        const ITerrainDataProvider::CaptureDefinition& definition, std::uint64_t generation,
        const char** rejectionReason, bool* deferred)
    {
        if (advancing_)
            return RejectAdmission(rejectionReason, "capture-session-advancement-active");
        if (retirementRequested_)
            return RejectAdmission(rejectionReason, "private-session-retirement-requested");
        if (generation != generation_)
            return RejectAdmission(rejectionReason, "capture-gameplay-generation-mismatch");
        if (status_ != Status::Ready && status_ != Status::PreparationReady)
            return RejectAdmission(rejectionReason, "private-residency-not-ready");
        if (capture_ || completedImage_)
            return RejectAdmission(rejectionReason, "capture-slot-not-retired");

        const char* admissionBlock = nullptr;
        if (!CanAdvance(&admissionBlock))
        {
            if (rejectionReason)
                *rejectionReason = admissionBlock;
            if (deferred)
                *deferred = IsTemporaryAdmissionBlock(admissionBlock);
            return false;
        }
        if (!HasCompatibleResidency(definition))
            return RejectAdmission(rejectionReason, "capture-residency-definition-mismatch");
        if (!HasRequiredCells())
            return RejectAdmission(rejectionReason, "required-private-cells-no-longer-ready");
        if (!IsAtmosphericSunlightCurrent())
        {
            Fail("Configured private atmospheric sunlight changed before capture submission.");
            return RejectAdmission(rejectionReason, "private-atmospheric-sunlight-changed");
        }
        return true;
    }

    /** Transfers a fresh capture into the session and classifies failures before/after native ownership. */
    bool PrivateStreamingSession::SubmitCapture(
        const ITerrainDataProvider::CaptureDefinition& definition, const char** rejectionReason, bool* deferred)
    {
        const char* captureRejection = nullptr;
        captureResultReason_.clear();
        capture_ = std::make_unique<TerrainImageCapture>();
        advancing_ = true;
        bool accepted = false;
        try
        {
            accepted = capture_->Submit(world_, definition, &captureRejection);
        }
        catch (...)
        {
            advancing_ = false;
            if (capture_->GetStatus() == TerrainImageCapture::Status::Inactive)
                capture_.reset();
            throw;
        }
        advancing_ = false;
        if (!accepted && capture_->GetStatus() == TerrainImageCapture::Status::Inactive)
        {
            capture_.reset();
            if (rejectionReason)
                *rejectionReason = captureRejection;
            if (deferred)
                *deferred = IsTemporaryAdmissionBlock(captureRejection);
            if (captureRejection && !IsTemporaryAdmissionBlock(captureRejection))
            {
                captureResultStatus_ = CaptureResultStatus::Failed;
                captureResultReason_ = captureRejection;
            }
        }
        else if (!accepted)
        {
            captureResultStatus_ = CaptureResultStatus::Failed;
            captureResultReason_ = capture_->GetReason();
            if (captureResultReason_.empty())
                captureResultReason_ = "Capture submission failed after creating native retirement debt.";
            capture_->RequestRetirement();
        }
        if (accepted)
        {
            captureResultStatus_ = CaptureResultStatus::Pending;
            captureResultReason_.clear();
            if (status_ == Status::PreparationReady && niagara_.HasPendingGpuSteps())
                status_ = Status::PreparingNiagaraRendering;
        }
        return accepted;
    }

    /** Transfers immutable output only before session retirement closes image issuance. */
    std::shared_ptr<const TerrainImage> PrivateStreamingSession::TakeCompletedImage()
    {
        if (retirementRequested_)
            return nullptr;
        auto image = std::exchange(completedImage_, nullptr);
        if (image)
            captureResultStatus_ = CaptureResultStatus::Completed;
        return image;
    }

    /** Moves retired RGBA16F pixels out of the capture shell without copying their storage. */
    std::unique_ptr<std::uint16_t[]> PrivateStreamingSession::TakeProcessingPixels(std::size_t& elementCount) noexcept
    {
        elementCount = 0;
        if (captureResultStatus_ != CaptureResultStatus::Processing)
            return nullptr;
        elementCount = std::exchange(processingPixelCount_, 0);
        return std::exchange(processingPixels_, nullptr);
    }

    /** Moves paired scene-depth samples only after the capture owner transferred its complete result. */
    std::unique_ptr<float[]> PrivateStreamingSession::TakeProcessingDepthPixels(
        std::size_t& pixelCount) noexcept
    {
        pixelCount = 0;
        if (captureResultStatus_ != CaptureResultStatus::Processing)
            return nullptr;
        pixelCount = std::exchange(processingDepthPixelCount_, 0);
        return std::exchange(processingDepthPixels_, nullptr);
    }

    /** Delivers only a still-eligible worker result into the existing capture-result state. */
    bool PrivateStreamingSession::CompleteImageProcessing(
        std::shared_ptr<const TerrainImage> image, std::string failureReason)
    {
        if (retirementRequested_ || captureResultStatus_ != CaptureResultStatus::Processing)
            return false;
        if (!image)
        {
            captureResultReason_ = failureReason.empty()
                ? "Terrain CPU image processing failed."
                : std::move(failureReason);
            captureResultStatus_ = CaptureResultStatus::Failed;
            return true;
        }
        completedImage_ = std::move(image);
        captureResultStatus_ = CaptureResultStatus::ImageAvailable;
        captureResultReason_.clear();
        return true;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Completes an export-only perspective job without making terrain output available. */
    bool PrivateStreamingSession::CompletePerspectiveReference(bool exported, std::string failureReason)
    {
        if (retirementRequested_ || captureResultStatus_ != CaptureResultStatus::Processing)
            return false;
        captureResultReason_ = exported ? std::string{} : std::move(failureReason);
        captureResultStatus_ = exported ? CaptureResultStatus::PerspectiveReferenceExported
            : CaptureResultStatus::PerspectiveReferenceFailed;
        return true;
    }
#endif

    /** Advances the borrowed capture only after its existing deferred-work gates have completed. */
    void PrivateStreamingSession::AdvanceCapture()
    {
        if (!capture_)
            return;
        if (status_ == Status::SubmittingDeferredWork)
        {
            AdvanceDeferredWorldWork();
            return;
        }
        if (status_ == Status::PreparingNiagaraRendering)
        {
            AdvanceGpuNiagaraPreparation();
            return;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ObserveDevelopmentWorld(DevelopmentWorldObservation::Boundary::CaptureAdvance);
#endif
        if (!retirementRequested_ && capture_->IsFinalSubmissionPending() && !IsAtmosphericSunlightCurrent())
            Fail("Configured private atmospheric sunlight changed before final renderer submission.");
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!retirementRequested_ && capture_->IsFinalSubmissionPending())
            ObserveDevelopmentWorld(DevelopmentWorldObservation::Boundary::BeforeFinalSubmission);
#endif
        if (retirementRequested_)
            capture_->RequestRetirement();
        capture_->Advance();
        if (!retirementRequested_ && capture_->GetStatus() == TerrainImageCapture::Status::Processing)
        {
            const bool requiresDepthIsolation = capture_->RequiresDepthIsolation();
            processingPixels_ = capture_->TakeProcessingPixels(processingPixelCount_);
            if (requiresDepthIsolation)
                processingDepthPixels_ = capture_->TakeProcessingDepthPixels(processingDepthPixelCount_);
            if (!processingPixels_ || !processingPixelCount_ ||
                (requiresDepthIsolation && (!processingDepthPixels_ || !processingDepthPixelCount_)))
            {
                captureResultStatus_ = CaptureResultStatus::Failed;
                captureResultReason_ = requiresDepthIsolation
                    ? "Completed terrain color/depth readbacks did not transfer both owned CPU buffers."
                    : "Completed terrain readback did not transfer owned CPU pixels.";
            }
            else
            {
                captureResultStatus_ = CaptureResultStatus::Processing;
            }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            if (capture_->definition_.IsPerspectiveReference)
                ObserveDevelopmentWorld(DevelopmentWorldObservation::Boundary::AfterReadback);
#endif
            capture_->RequestRetirement();
        }
        if (capture_->GetStatus() == TerrainImageCapture::Status::Retired)
        {
            if (captureResultStatus_ == CaptureResultStatus::Pending)
            {
                captureResultStatus_ = CaptureResultStatus::Failed;
                captureResultReason_ = capture_->GetReason().empty()
                    ? "Capture retired before producing an image."
                    : capture_->GetReason();
            }
            capture_.reset();
        }
    }

    /** Requests asynchronous capture retirement and reports whether the operation released all native debt. */
    bool PrivateStreamingSession::RetireCapture()
    {
        if (!capture_)
            return true;
        capture_->RequestRetirement();
        if (capture_->GetStatus() != TerrainImageCapture::Status::Retired)
            return false;
        if (captureResultStatus_ == CaptureResultStatus::Pending)
        {
            captureResultStatus_ = CaptureResultStatus::Failed;
            captureResultReason_ = capture_->GetReason().empty()
                ? "Capture retired before producing an image."
                : capture_->GetReason();
        }
        capture_.reset();
        return true;
    }

    /** Uses the existing synchronous retirement only at safe lifecycle or explicit shutdown boundaries. */
    bool PrivateStreamingSession::RetireCaptureSynchronously()
    {
        if (!capture_)
            return true;
        if (advancing_ || !CanAdvance())
            return false;
        capture_->RequestRetirement();
        advancing_ = true;
        bool retired = false;
        try
        {
            retired = capture_->RetireSynchronously();
        }
        catch (...)
        {
            advancing_ = false;
            throw;
        }
        advancing_ = false;
        if (!retired)
        {
            reason_ = "Synchronous terrain capture retirement failed; capture ownership remains retained.";
            return false;
        }
        if (captureResultStatus_ == CaptureResultStatus::Pending)
        {
            captureResultStatus_ = CaptureResultStatus::Failed;
            captureResultReason_ = capture_->GetReason().empty()
                ? "Capture retired before producing an image."
                : capture_->GetReason();
        }
        capture_.reset();
        return true;
    }

    /** Defers logical cancellation through a synchronous loader reentry without changing native queues. */
    bool PrivateStreamingSession::SubmitRoot()
    {
        advancing_ = true;
        bool accepted = false;
        try
        {
            rootLoad_ = std::make_unique<PackageLoadOperation>();
            accepted = rootLoad_->Submit(definition_.SourcePackage.ComparisonIndex, definition_.SourcePackage.Number,
                definition_.DestinationPackage.ComparisonIndex, definition_.DestinationPackage.Number);
        }
        catch (...)
        {
            advancing_ = false;
            Fail("Native root submission threw; ownership remains retained.");
            throw;
        }
        advancing_ = false;
        if (!accepted)
        {
            Fail("Native root-package submission rejected; native ownership still requires retirement.");
            return false;
        }
        if (status_ == Status::Retiring)
            rootLoad_->Cancel();
        return status_ != Status::Retiring;
    }

    /** Consumes only a package whose callback and genuine delegate copies have all retired. */
    bool PrivateStreamingSession::AdoptRoot()
    {
        const auto* api = MiniMapNative::Get();
        auto* package = rootLoad_->GetRetainedPackage();
        if (!package || package->Name != SDK::FName(definition_.DestinationPackage.ComparisonIndex,
            definition_.DestinationPackage.Number))
            return false;
        auto* candidate = api->captureAdmission.findWorldInPackage(package);
        if (!candidate || candidate != rootLoad_->GetRetainedWorld() || candidate == gameplayWorld_ ||
            candidate->Outer != package ||
            !api->captureAdmission.isGameWorld(candidate) || !api->captureAdmission.isPreviewWorld(candidate) ||
            candidate->NetDriver || candidate->DemoNetDriver || candidate->OwningGameInstance)
            return false;
        auto* level = candidate->PersistentLevel;
        if (!level || level->Outer != candidate || level->OwningWorld != candidate || !level->WorldSettings ||
            level->WorldSettings->Outer != level || !level->WorldSettings->WorldPartition)
            return false;
        auto* partition = level->WorldSettings->WorldPartition;
        if (partition->Outer != level->WorldSettings || !partition->RuntimeHash ||
            partition->RuntimeHash->Outer != partition || api->captureAdmission.isPartitionInitialized(partition))
            return false;
        package_ = rootLoad_->TransferRetainedPackage(owners_);
        if (package_ != package)
            return false;
        world_ = candidate;
        partition_ = partition;
        Retain(candidate);
        Retain(level);
        Retain(level->WorldSettings);
        Retain(partition);
        Retain(partition->RuntimeHash);
        return true;
    }

    /** Applies private per-partition modes before native caches are populated; initializes the cooked graph once. */
    bool PrivateStreamingSession::InitializeWorld()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope initializationTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::WorldInitialization);
#endif
        const auto* api = MiniMapNative::Get();
        if (!partition_->bEnableStreaming)
            return false;
        partition_->ServerStreamingMode = SDK::EWorldPartitionServerStreamingMode::Enabled;
        partition_->ServerStreamingOutMode = SDK::EWorldPartitionServerStreamingOutMode::Enabled;
        {
            WorldPartitionAdmissionScope scope(world_, package_, generation_, gameplayWorld_,
                additionalPrivateWorldSubsystemClasses_);
            if (!scope.IsOpen())
                return false;
            initialized_ = true;
            unregistered_ = false;
            MiniMapNative::WorldInitializationValues initializationValues;
            // Create the scene and native FX interface before any authored particle component registers.
            initializationValues.Flags = 1u | (1u << 10);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope nativeInitializationTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::NativeWorldInit);
#endif
            api->world.initWorld(reinterpret_cast<std::uintptr_t>(world_), initializationValues);
        }
        if (!levels_.Observe(world_, owners_))
            return false;
        if (!api->captureAdmission.isGameWorld(world_) || !api->captureAdmission.isPreviewWorld(world_) ||
            world_->NetDriver || world_->DemoNetDriver || world_->OwningGameInstance ||
            world_->Outer != package_ || world_->PersistentLevel->OwningWorld != world_ ||
            world_->PersistentLevel->WorldSettings->WorldPartition != partition_)
            return false;
        subsystem_ = static_cast<SDK::UWorldPartitionSubsystem*>(SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(
            world_, SDK::UWorldPartitionSubsystem::StaticClass()));
        Retain(subsystem_);
        if (!subsystem_ || subsystem_->Class != SDK::UWorldPartitionSubsystem::StaticClass() ||
            subsystem_->Outer != world_ || !api->captureAdmission.isPartitionInitialized(partition_) ||
            !api->captureAdmission.canStream(partition_))
            return false;
        auto* streamingPolicy = PrivateWorldNative::ResolveStreamingPolicy(partition_,
            api->captureAdmission.streamingPolicyOffset);
        if (!streamingPolicy || streamingPolicy->Outer != partition_)
            return false;
        Retain(streamingPolicy);
        const bool serverStreaming = api->captureAdmission.serverStreamingEnabled(partition_);
        const bool serverStreamingOut = api->captureAdmission.serverStreamingOutEnabled(partition_);
        // Require effective regional modes without relying on how a particular build classifies standalone.
        if (!serverStreaming || !serverStreamingOut)
            return false;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope componentUpdateTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::WorldComponentUpdate);
#endif
            api->world.updateWorldComponents(reinterpret_cast<std::uintptr_t>(world_), false, false, nullptr);
        }
        return ConfigureDataLayers();
    }

    /** Copies private runtime layer names, queries the initialized hash and owns eligible package identities. */
    bool PrivateStreamingSession::DiscoverRequiredCells()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto discoveryStart = std::chrono::steady_clock::now();
#endif
        auto* manager = partition_ ? partition_->DataLayerManager : nullptr;
        if (!manager || manager->Outer != partition_)
            return false;
        std::vector<StreamingName> effectiveDataLayers;
        DataLayerList layers(manager);
        for (const auto* layer : layers.Values)
        {
            if (!layer)
                continue;
            if (!layer->IsRuntime())
                continue;
            if (layer->Name.ComparisonIndex <= 0)
                return false;
            effectiveDataLayers.push_back({layer->Name.ComparisonIndex, layer->Name.Number});
        }
        const auto levelStreamingPropertyName = PrivateStreamingDefinition::ResolveName("LevelStreaming");
        const auto levelStreamingClassName = PrivateStreamingDefinition::ResolveName(
            "WorldPartitionLevelStreamingDynamic");
        if (!levelStreamingPropertyName || !levelStreamingClassName)
            return false;
        PrivateWorldNative::CellDiscoveryResult result;
        if (!PrivateWorldNative::DiscoverRequiredCells(world_, partition_, streamingBounds_, definition_,
            effectiveDataLayers, *levelStreamingPropertyName, *levelStreamingClassName, result))
            return false;
        for (const auto& cell : result.RequiredCells)
        {
            if (!definition_.AddRequiredCellIdentity(cell.SourcePackage, cell.PrivatePackage))
                return false;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LogCellDiscovery(result, std::chrono::steady_clock::now() - discoveryStart);
#endif
        return !definition_.RequiredCells.empty();
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Emits one bounded summary of the successful, session-owned native discovery result. */
    void PrivateStreamingSession::LogCellDiscovery(const PrivateWorldNative::CellDiscoveryResult& result,
        std::chrono::steady_clock::duration duration) const
    {
        std::string grids;
        for (const auto& grid : targetGridNames_)
        {
            if (!grids.empty())
                grids += ",";
            grids += grid;
        }
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: runtime cell discovery bounds=[%.0f,%.0f,%.0f]-[%.0f,%.0f,%.0f] grids=[%s] candidates=%zu required=%zu excluded_data_layer=%zu excluded_bounds=%zu excluded_hlod=%zu durationMs=%.2f",
                streamingBounds_.Minimum.X, streamingBounds_.Minimum.Y, streamingBounds_.Minimum.Z,
                streamingBounds_.Maximum.X, streamingBounds_.Maximum.Y, streamingBounds_.Maximum.Z,
                grids.c_str(), result.CandidateCount, definition_.RequiredCells.size(),
                result.DataLayerExcluded, result.BoundsExcluded, result.HLODExcluded,
                std::chrono::duration<double, std::milli>(duration).count());
    }
#endif

    /** Keeps content-specific names external and observes the effective state after normal native state changes. */
    bool PrivateStreamingSession::ConfigureDataLayers()
    {
        auto* manager = partition_->DataLayerManager;
        if (!manager || manager->Outer != partition_)
            return false;
        Retain(manager);
        for (const auto& requirement : definition_.DataLayers)
        {
            const auto* layer = ResolveDataLayer(requirement);
            if (!layer || !layer->IsRuntime() || !layer->Outer ||
                !layer->Outer->IsA(SDK::AWorldDataLayers::StaticClass()) ||
                layer->Outer->Outer != world_->PersistentLevel)
                return false;
            Retain(const_cast<SDK::UDataLayerInstance*>(layer));
            dataLayers_.push_back(layer);
            const auto state = static_cast<SDK::EDataLayerRuntimeState>(requirement.State);
            manager->SetDataLayerInstanceRuntimeState(layer, state, false);
            if (manager->GetDataLayerInstanceEffectiveRuntimeState(layer) != state)
                return false;
        }
        return true;
    }

    /** Matches original package/object asset identity, then asks only the private manager for its instance. */
    const SDK::UDataLayerInstance* PrivateStreamingSession::ResolveDataLayer(const StreamingDataLayer& requirement) const
    {
        auto* manager = partition_->DataLayerManager;
        DataLayerList layers(manager);
        for (const auto* layer : layers.Values)
        {
            if (!layer)
                continue;
            const auto* asset = layer->GetAsset();
            if (asset && asset->Name == SDK::FName(requirement.AssetName.ComparisonIndex, requirement.AssetName.Number) &&
                asset->Outer && asset->Outer->IsA(SDK::UPackage::StaticClass()) &&
                asset->Outer->Name == SDK::FName(requirement.AssetPackage.ComparisonIndex, requirement.AssetPackage.Number) &&
                manager->GetDataLayerInstanceFromAsset(asset) == layer)
                return layer;
        }
        return nullptr;
    }

    /** Creates only generic engine actors/components; the private world never enters gameplay. */
    bool PrivateStreamingSession::CreateSource()
    {
        const auto* api = MiniMapNative::Get();
        if (!api || !api->asset.spawnObject || !api->asset.retainObject ||
            !api->player.registerComponent || !api->player.unregisterComponent)
        {
            Fail("Required native construction, retention or registration bindings are unavailable for the private streaming source.");
            return false;
        }
        SDK::FTransform identity{};
        identity.Rotation.W = 1;
        identity.Scale3D = SDK::FVector(1, 1, 1);
        auto* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(world_, SDK::AActor::StaticClass(),
            identity, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
            SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
        if (!actor)
        {
            Fail("BeginDeferredActorSpawnFromClass returned null for the private streaming actor.");
            return false;
        }
        Retain(actor);
        if (SDK::UGameplayStatics::FinishSpawningActor(actor, identity,
            SDK::ESpawnActorScaleMethod::MultiplyWithRoot) != actor)
        {
            Fail("FinishSpawningActor did not return the private streaming actor.");
            return false;
        }
        return CreateSourceRoot(actor) && ConfigureSource(actor);
    }

    /** Uses direct construction because actor reflection requires gameplay actor initialization. */
    bool PrivateStreamingSession::CreateSourceRoot(SDK::AActor* actor)
    {
        if (actor->RootComponent || !world_->PersistentLevel || actor->Outer != world_->PersistentLevel ||
            world_->PersistentLevel->OwningWorld != world_ || !PrivateWorldNative::CanCreateComponentInWorld(world_))
        {
            Fail("The private streaming actor does not have an empty root in the live private persistent level.");
            return false;
        }
        auto* rootClass = SDK::USceneComponent::StaticClass();
        if (!rootClass || rootClass->GetFullName() != "Class Engine.SceneComponent")
        {
            Fail("The SDK did not resolve the Engine.SceneComponent class for the private streaming actor.");
            return false;
        }
        const auto* api = MiniMapNative::Get();
        SDK::TSubclassOf<SDK::UObject> objectClass(rootClass);
        auto* root = static_cast<SDK::USceneComponent*>(api->asset.spawnObject(&objectClass, actor));
        Retain(root);
        if (!root)
        {
            Fail("Native object construction returned null for the private streaming actor root.");
            return false;
        }
        if (root->GetOwner() != actor)
        {
            Fail("The new root component is not owned by the private streaming actor.");
            return false;
        }
        actor->RootComponent = root;
        api->player.registerComponent(root, world_, nullptr);
        if (actor->RootComponent != root || !PrivateWorldNative::IsComponentRegistered(root))
        {
            Fail("The private streaming actor root was not assigned and registered.");
            return false;
        }
        SDK::FTransform placement{};
        placement.Rotation.W = 1;
        placement.Scale3D = SDK::FVector(1, 1, 1);
        placement.Translation = SDK::FVector(definition_.SourcePosition[0], definition_.SourcePosition[1],
            definition_.SourcePosition[2]);
        root->K2_SetWorldTransform(placement, false, nullptr, true);
        if (!(root->K2_GetComponentLocation() == placement.Translation))
        {
            Fail("The registered root did not reach the private streaming source position.");
            return false;
        }
        return true;
    }

    /** Constructs an actor-owned source and configures its native arrays before provider registration. */
    bool PrivateStreamingSession::ConfigureSource(SDK::AActor* actor)
    {
        if (!world_->PersistentLevel || actor->Outer != world_->PersistentLevel ||
            world_->PersistentLevel->OwningWorld != world_ || !PrivateWorldNative::CanCreateComponentInWorld(world_))
        {
            Fail("The private streaming actor is not in the live private world's PersistentLevel.");
            return false;
        }
        auto* sourceClass = SDK::UWorldPartitionStreamingSourceComponent::StaticClass();
        if (!sourceClass || sourceClass->GetFullName() != "Class Engine.WorldPartitionStreamingSourceComponent")
        {
            Fail("The SDK did not resolve the Engine.WorldPartitionStreamingSourceComponent class.");
            return false;
        }
        const auto* api = MiniMapNative::Get();
        SDK::TSubclassOf<SDK::UObject> objectClass(sourceClass);
        auto* source = static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(api->asset.spawnObject(&objectClass, actor));
        Retain(source);
        if (!source)
        {
            Fail("Native object construction returned null for the private streaming source component.");
            return false;
        }
        if (source->Outer != actor || source->GetOwner() != actor)
        {
            Fail("The streaming source component is not owned by its private actor.");
            return false;
        }
        source_ = source;
        source_->bStreamingSourceEnabled = false;
        source_->TargetState = SDK::EStreamingSourceTargetState::Activated;
        source_->TargetBehavior = SDK::EStreamingSourceTargetBehavior::Include;
        const char* configurationFailure = nullptr;
        if (!PrivateWorldNative::ConfigureSource(source_, definition_, &configurationFailure))
        {
            Fail(configurationFailure ? configurationFailure :
                "PrivateWorldNative::ConfigureSource failed without a detailed reason.");
            return false;
        }
        api->player.registerComponent(source_, world_, nullptr);
        if (!PrivateWorldNative::IsComponentRegistered(source_))
        {
            Fail("Native registration did not register the private streaming source component.");
            return false;
        }
        source_->EnableStreamingSource();
        if (source_->IsStreamingSourceEnabled())
            return true;
        Fail("EnableStreamingSource returned without enabling the private source.");
        return false;
    }

    /** Preserves asynchronous acquisition; only a later observed callback-destruction boundary permits adoption. */
    void PrivateStreamingSession::AdvanceRoot()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope rootTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::RootRequest);
#endif
        if (!rootLoad_->PollNativeRetirement())
            return;
        if (rootLoad_->GetResult() != PackageLoadOperation::Result::Succeeded || !AdoptRoot())
        {
            Fail("Native root load or independent package/world graph validation failed.");
            return;
        }
        if (status_ == Status::Retiring)
            return;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto initializationStart = std::chrono::steady_clock::now();
#endif
        const bool initialized = InitializeWorld();
        if (status_ == Status::Retiring)
            return;
        if (!initialized)
        {
            Fail("Private initialization, effective modes or Data Layer validation failed.");
            return;
        }
        auto* hlodClass = SDK::UWorldPartitionHLODRuntimeSubsystem::StaticClass();
        auto* hlodSubsystem = hlodClass ? SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(world_, hlodClass) : nullptr;
        if (!hlodSubsystem || hlodSubsystem->Class != hlodClass || hlodSubsystem->Outer != world_)
        {
            Fail("The private world did not initialize its World Partition HLOD runtime subsystem.");
            return;
        }
        Retain(hlodSubsystem);
        if (!DiscoverRequiredCells())
        {
            Fail("Native runtime cell discovery produced no valid exact-bounds residency set.");
            return;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto sourceSetupStart = std::chrono::steady_clock::now();
#endif
        bool sourceCreated = false;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope sourceTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::SourceSetup);
#endif
            sourceCreated = CreateSource();
        }
        if (!sourceCreated)
            return;
        if (status_ != Status::Retiring)
        {
            status_ = Status::Streaming;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            cellStreamingStart_ = std::chrono::steady_clock::now();
            using Milliseconds = std::chrono::duration<double, std::milli>;
            if (auto* log = MiniMap::Services::TryLog())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                    "MiniMap: private terrain setup timing generation=%llu worldInitializationMs=%.2f sourceSetupMs=%.2f",
                    static_cast<unsigned long long>(generation_),
                    Milliseconds(sourceSetupStart - initializationStart).count(),
                    Milliseconds(cellStreamingStart_ - sourceSetupStart).count());
            ReportProgress("streaming_private_levels");
#endif
        }
    }

    /** Proves required package/level ownership and completed native registration without diagnostic actors. */
    bool PrivateStreamingSession::HasCellEvidence(const RequiredStreamingCell& cell,
        const SDK::ULevelStreaming* stream) const
    {
        auto* level = stream->LoadedLevel;
        if (!level || level->OwningWorld != world_ || !PrivateWorldNative::IsLevelReady(level))
            return false;
        if (!level->Outer || !level->Outer->IsA(SDK::UWorld::StaticClass()))
            return false;
        auto* cellWorld = static_cast<SDK::UWorld*>(level->Outer);
        if (cellWorld == world_ ||
            !cellWorld->Outer || cellWorld->Outer->Name != SDK::FName(cell.PrivatePackage.ComparisonIndex,
                cell.PrivatePackage.Number) || cellWorld->PersistentLevel != level ||
            !MiniMapNative::Get()->captureAdmission.isPreviewWorld(cellWorld) ||
            MiniMapNative::Get()->captureAdmission.findWorldInPackage(
                static_cast<SDK::UPackage*>(cellWorld->Outer)) != cellWorld)
            return false;
        return true;
    }

    /** Checks every configured layer against its retained private-manager instance and effective state. */
    bool PrivateStreamingSession::AreDataLayersReady() const
    {
        if (dataLayers_.size() != definition_.DataLayers.size())
            return false;
        if (dataLayers_.empty())
            return true;
        if (!partition_ || !partition_->DataLayerManager)
            return false;
        for (std::size_t index = 0; index < dataLayers_.size(); ++index)
        {
            const auto* layer = dataLayers_[index];
            if (!layer || !layer->GetAsset() ||
                partition_->DataLayerManager->GetDataLayerInstanceFromAsset(layer->GetAsset()) != layer ||
                partition_->DataLayerManager->GetDataLayerInstanceEffectiveRuntimeState(layer) !=
                static_cast<SDK::EDataLayerRuntimeState>(definition_.DataLayers[index].State))
                return false;
        }
        return true;
    }

    /** Checks all streams sharing one source identity and requires the paired private destination to be ready. */
    bool PrivateStreamingSession::ObserveRequiredCell(const RequiredStreamingCell& cell,
        ResidencyDiagnostics& diagnostics) const
    {
        bool sourceMatched = false;
        bool loaded = false;
        bool visible = false;
        bool pending = false;
        bool privateMismatch = false;
        bool ready = false;
        const SDK::FName sourceName(cell.SourcePackage.ComparisonIndex, cell.SourcePackage.Number);
        for (auto* stream : world_->StreamingLevels)
        {
            if (!stream || stream->Outer != world_ || stream->PackageNameToLoad != sourceName)
                continue;
            sourceMatched = true;
            ready = ObserveRequiredStreamingObject(cell, stream, diagnostics, loaded, visible, pending,
                privateMismatch);
            if (ready)
                break;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!sourceMatched && diagnostics.IdentitySampleCount < diagnostics.IdentitySamples.size())
            AddResidencyIdentitySample(cell, nullptr, nullptr, diagnostics);
#endif
        if (sourceMatched)
            ++diagnostics.MatchedCells;
        else
            ++diagnostics.MissingSourceIdentities;
        if (loaded)
            ++diagnostics.LoadedCells;
        if (visible)
            ++diagnostics.VisibleCells;
        if (pending)
            ++diagnostics.PendingTransitions;
        if (privateMismatch && !ready)
            ++diagnostics.PrivateIdentityMismatches;
        if (ready)
            ++diagnostics.ReadyCells;
        return ready;
    }

    /** Checks one source-matched stream and copies mismatched package evidence without retaining it. */
    bool PrivateStreamingSession::ObserveRequiredStreamingObject(const RequiredStreamingCell& cell,
        SDK::ULevelStreaming* stream, ResidencyDiagnostics& diagnostics, bool& loaded, bool& visible,
        bool& pending, bool& privateMismatch) const
    {
        const bool streamLoaded = stream->IsLevelLoaded();
        loaded = loaded || streamLoaded;
        const bool streamVisible = streamLoaded && stream->IsLevelVisible();
        visible = visible || streamVisible;
        const bool transitionPending = stream->IsStreamingStatePending();
        pending = pending || transitionPending;
        auto* level = stream->LoadedLevel;
        bool destinationMatches = false;
        if (level && level->Outer && level->Outer->IsA(SDK::UWorld::StaticClass()))
        {
            auto* cellWorld = static_cast<SDK::UWorld*>(level->Outer);
            destinationMatches = cellWorld != world_ && cellWorld->Outer &&
                cellWorld->Outer->Name == SDK::FName(cell.PrivatePackage.ComparisonIndex,
                    cell.PrivatePackage.Number);
        }
        const bool streamPrivateMismatch = streamLoaded && !destinationMatches;
        privateMismatch = privateMismatch || streamPrivateMismatch;
        if (streamLoaded && streamVisible && !transitionPending && HasCellEvidence(cell, stream))
            return true;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (streamPrivateMismatch && diagnostics.IdentitySampleCount < diagnostics.IdentitySamples.size())
            AddResidencyIdentitySample(cell, stream, level, diagnostics);
#endif
        return false;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Chooses a stable reason for an incomplete required-cell observation. */
    const char* PrivateStreamingSession::GetResidencyCellBlocker(
        const ResidencyDiagnostics& diagnostics) noexcept
    {
        if (diagnostics.MissingSourceIdentities != 0)
            return "source_package_identity_missing";
        if (diagnostics.PrivateIdentityMismatches != 0)
            return "private_destination_identity_mismatch";
        if (diagnostics.ReadyCells != diagnostics.RequiredCells)
        {
            if (diagnostics.LoadedCells != diagnostics.RequiredCells)
                return "required_level_not_loaded";
            if (diagnostics.VisibleCells != diagnostics.RequiredCells)
                return "required_level_not_visible";
            if (diagnostics.PendingTransitions != 0)
                return "level_visibility_transition_pending";
            return "required_cell_registration_or_ownership_incomplete";
        }
        return "none";
    }
#endif

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Copies a small expected/observed FName pair without retaining either native UObject. */
    void PrivateStreamingSession::AddResidencyIdentitySample(const RequiredStreamingCell& expected,
        const SDK::ULevelStreaming* stream, const SDK::ULevel* level,
        ResidencyDiagnostics& diagnostics) const
    {
        if (diagnostics.IdentitySampleCount >= diagnostics.IdentitySamples.size())
            return;
        ResidencyIdentitySample& sample = diagnostics.IdentitySamples[diagnostics.IdentitySampleCount++];
        sample.Expected = expected;
        if (stream && stream->PackageNameToLoad.ComparisonIndex > 0)
            sample.ObservedSource = {stream->PackageNameToLoad.ComparisonIndex, stream->PackageNameToLoad.Number};
        if (level && level->Outer && level->Outer->IsA(SDK::UWorld::StaticClass()))
        {
            const auto* cellWorld = static_cast<const SDK::UWorld*>(level->Outer);
            if (cellWorld->Outer && cellWorld->Outer->Name.ComparisonIndex > 0)
            {
                sample.ObservedPrivate = {cellWorld->Outer->Name.ComparisonIndex, cellWorld->Outer->Name.Number};
                sample.HasObservedPrivate = true;
            }
        }
    }

    /** Converts one identity only when a changed diagnostic is about to be written. */
    std::string PrivateStreamingSession::FormatResidencyIdentity(StreamingName identity)
    {
        const auto path = PrivateStreamingDefinition::ResolvePackagePath(identity);
        if (!path)
            return "<unavailable>";
        constexpr std::size_t maximumPathLength = 128;
        if (path->size() <= maximumPathLength)
            return *path;
        return path->substr(0, maximumPathLength) + "...";
    }

    /** Emits one bounded identity sample so package paths cannot truncate the aggregate readiness line. */
    void PrivateStreamingSession::LogResidencyIdentitySample(const ResidencyIdentitySample& sample,
        std::size_t sampleIndex) const
    {
        const std::string expectedSource = FormatResidencyIdentity(sample.Expected.SourcePackage);
        const std::string expectedPrivate = FormatResidencyIdentity(sample.Expected.PrivatePackage);
        const std::string observedSource = sample.ObservedSource.IsValid()
            ? FormatResidencyIdentity(sample.ObservedSource) : "<none>";
        const std::string observedPrivate = sample.HasObservedPrivate && sample.ObservedPrivate.IsValid()
            ? FormatResidencyIdentity(sample.ObservedPrivate) : "<unavailable>";
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain residency identity sample=%zu expected_source=%s expected_private=%s observed_source=%s observed_private=%s",
                sampleIndex + 1, expectedSource.c_str(), expectedPrivate.c_str(), observedSource.c_str(),
                observedPrivate.c_str());
    }

    /** Logs readiness only when its gates, cell counts or bounded identity evidence change. */
    void PrivateStreamingSession::ReportResidencyDiagnostics(const ResidencyDiagnostics& diagnostics)
    {
        if (hasResidencyDiagnostics_ && diagnostics == lastResidencyDiagnostics_)
            return;
        lastResidencyDiagnostics_ = diagnostics;
        hasResidencyDiagnostics_ = true;
        const char* deferredState = !diagnostics.DeferredWorkChecked ? "unchecked" :
            diagnostics.DeferredWorkReady ? "ready" : "pending";
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain residency source=%u source_complete=%u level_requests=%zu data_layers_checked=%u data_layers_ready=%u cells_evaluated=%u required=%zu matched=%zu loaded=%zu visible=%zu ready=%zu missing_source=%zu private_identity_mismatch=%zu pending_transitions=%zu deferred=%s blocker=%s",
                diagnostics.SourceAvailable ? 1u : 0u, diagnostics.SourceComplete ? 1u : 0u,
                diagnostics.OutstandingLevelRequests, diagnostics.DataLayersChecked ? 1u : 0u,
                diagnostics.DataLayersReady ? 1u : 0u,
                diagnostics.CellsEvaluated ? 1u : 0u, diagnostics.RequiredCells, diagnostics.MatchedCells,
                diagnostics.LoadedCells, diagnostics.VisibleCells, diagnostics.ReadyCells,
                diagnostics.MissingSourceIdentities, diagnostics.PrivateIdentityMismatches,
                diagnostics.PendingTransitions, deferredState, diagnostics.BlockingPredicate);
        for (std::size_t index = 0; index < diagnostics.IdentitySampleCount; ++index)
            LogResidencyIdentitySample(diagnostics.IdentitySamples[index], index);
    }
#endif

    /** Checks actual private cell residency without treating deferred render work as missing cells. */
    bool PrivateStreamingSession::HasRequiredCellResidency()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope residencyTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::ResidencyCheck);
#endif
        ResidencyDiagnostics diagnostics;
        bool requiredCellResidencyReady = false;
        diagnostics.RequiredCells = definition_.RequiredCells.size();
        diagnostics.SourceAvailable = source_ != nullptr;
        diagnostics.SourceComplete = diagnostics.SourceAvailable && source_->IsStreamingCompleted();
        diagnostics.OutstandingLevelRequests = levels_.GetRequestIds().size();
        diagnostics.DataLayersChecked = true;
        diagnostics.DataLayersReady = AreDataLayersReady();
        if (diagnostics.RequiredCells == 0)
            diagnostics.BlockingPredicate = "empty_required_inventory";
        else if (!diagnostics.SourceAvailable)
            diagnostics.BlockingPredicate = "streaming_source_unavailable";
        else if (!diagnostics.SourceComplete)
            diagnostics.BlockingPredicate = "native_streaming_source_incomplete";
        else if (diagnostics.OutstandingLevelRequests != 0)
            diagnostics.BlockingPredicate = "level_requests_pending";
        else if (!diagnostics.DataLayersReady)
            diagnostics.BlockingPredicate = "data_layer_state_not_ready";
        else
        {
            diagnostics.CellsEvaluated = true;
            for (const auto& cell : definition_.RequiredCells)
                ObserveRequiredCell(cell, diagnostics);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            diagnostics.BlockingPredicate = GetResidencyCellBlocker(diagnostics);
#else
            diagnostics.BlockingPredicate = diagnostics.ReadyCells == diagnostics.RequiredCells
                ? "none" : "required_cell_residency_incomplete";
#endif
            requiredCellResidencyReady = std::string_view(diagnostics.BlockingPredicate) == "none";
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto& admission = MiniMapNative::Get()->captureAdmission;
        const bool visibilityPending = admission.visibilityPending(world_);
        diagnostics.DeferredWorkChecked = true;
        diagnostics.DeferredWorkReady = !visibilityPending && !admission.hasEndOfFrameUpdates(world_);
        if (!diagnostics.DeferredWorkReady && std::string_view(diagnostics.BlockingPredicate) == "none")
            diagnostics.BlockingPredicate = visibilityPending
                ? "world_partition_visibility_pending" : "end_of_frame_render_work_pending";
        ReportResidencyDiagnostics(diagnostics);
#endif
        return requiredCellResidencyReady;
    }

    /** Requires actual residency and an empty native deferred-work state before capture. */
    bool PrivateStreamingSession::HasRequiredCells()
    {
        return HasRequiredCellResidency() && !HasPendingDeferredWorldWork();
    }

    /** Observes the two native work queues serviced by the private-world end-of-frame boundary. */
    bool PrivateStreamingSession::HasPendingDeferredWorldWork()
    {
        const auto& admission = MiniMapNative::Get()->captureAdmission;
        const bool visibilityPending = admission.visibilityPending(world_);
        const bool deferredReady = !visibilityPending && !admission.hasEndOfFrameUpdates(world_);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (hasResidencyDiagnostics_)
        {
            ResidencyDiagnostics diagnostics = lastResidencyDiagnostics_;
            diagnostics.DeferredWorkChecked = true;
            diagnostics.DeferredWorkReady = deferredReady;
            if (!deferredReady && std::string_view(diagnostics.BlockingPredicate) == "none")
                diagnostics.BlockingPredicate = visibilityPending
                    ? "world_partition_visibility_pending" : "end_of_frame_render_work_pending";
            else if (deferredReady && (std::string_view(diagnostics.BlockingPredicate) ==
                "world_partition_visibility_pending" || std::string_view(diagnostics.BlockingPredicate) ==
                "end_of_frame_render_work_pending"))
                diagnostics.BlockingPredicate = "none";
            ReportResidencyDiagnostics(diagnostics);
        }
#endif
        return !deferredReady;
    }

    /** Separates world-partition visibility transitions from queued component render updates. */
    bool PrivateStreamingSession::HasPendingWorldPartitionVisibility() const
    {
        return MiniMapNative::Get()->captureAdmission.visibilityPending(world_);
    }

    /** Routes actors in the activated levels of the private world after streaming has settled. */
    bool PrivateStreamingSession::AdvanceResidentLevelActorInitialization()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!actorInitializationStartedValid_)
        {
            actorInitializationStarted_ = std::chrono::steady_clock::now();
            actorInitializationStartedValid_ = true;
            if (auto* log = MiniMap::Services::TryLog())
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                    "MiniMap: private terrain cell timing generation=%llu cellLoadAndActivationMs=%.2f",
                    static_cast<unsigned long long>(generation_),
                    std::chrono::duration<double, std::milli>(
                        actorInitializationStarted_ - cellStreamingStart_).count());
        }
#endif
        for (auto* level : world_->Levels)
        {
            if (!level || level->OwningWorld != world_ || !PrivateWorldNative::IsLevelReady(level))
                continue;
            if (!AdvanceLevelActorInitialization(level))
                return false;
        }
        return true;
    }

    /** Copies every current private-world level pointer without retaining the borrowed inventory. */
    std::vector<SDK::ULevel*> PrivateStreamingSession::GetResidentLevels() const
    {
        std::vector<SDK::ULevel*> residentLevels;
        if (!world_)
            return residentLevels;
        for (auto* level : world_->Levels)
        {
            if (level)
                residentLevels.push_back(level);
        }
        return residentLevels;
    }

    /** Skips native-complete levels and times actual calls for the activated level. */
    bool PrivateStreamingSession::AdvanceLevelActorInitialization(SDK::ULevel* level)
    {
        if (PrivateWorldNative::IsActorInitializationComplete(level))
            return status_ != Status::Retiring;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ++actorRoutingCalls_;
        const auto routingStarted = std::chrono::steady_clock::now();
#endif
        bool complete = false;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope actorRoutingTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::ActorRouting);
#endif
            complete = PrivateWorldNative::RouteActorInitialization(level);
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        actorRoutingDuration_ += std::chrono::steady_clock::now() - routingStarted;
        if (status_ != Status::Retiring)
            ReportProgress("native_actor_routing");
#endif
        return complete && status_ != Status::Retiring;
    }

    /** Applies the configured multiplier once to the uniquely validated private-world atmospheric sun. */
    bool PrivateStreamingSession::ConfigureAtmosphericSunlight()
    {
        const float notAvailable = (std::numeric_limits<float>::quiet_NaN)();
        const auto residentLevels = GetResidentLevels();
        const auto discovery = PrivateWorldNative::DiscoverAtmosphericSun(world_, residentLevels, true);
        float originalIntensity = notAvailable;
        float requestedIntensity = notAvailable;
        float observedIntensity = notAvailable;
        SDK::UDirectionalLightComponent* light = discovery.Candidate;
        bool visible = light && light->bVisible;
        const char* result = "candidate_missing_or_ambiguous";
        if (discovery.DirectionalLightTypeResolved && discovery.EligibleCandidateCount == 1 && light)
        {
            originalIntensity = light->Intensity;
            const double requested = static_cast<double>(originalIntensity) *
                static_cast<double>(_atmosphericSunlightIntensityMultiplier);
            if (!std::isfinite(originalIntensity) || originalIntensity < 0.0f || !std::isfinite(requested) ||
                requested < 0.0 || requested > static_cast<double>((std::numeric_limits<float>::max)()))
                result = "intensity_out_of_range";
            else
            {
                requestedIntensity = static_cast<float>(requested);
                if (_atmosphericSunlightIntensityMultiplier > 0.0f && !light->bVisible)
                    light->SetVisibility(true, false);
                light->SetIntensity(requestedIntensity);
                observedIntensity = light->Intensity;
                visible = light->bVisible;
                const bool visibilityAccepted = _atmosphericSunlightIntensityMultiplier == 0.0f || visible;
                if (observedIntensity == requestedIntensity && visibilityAccepted)
                {
                    _originalAtmosphericSunlightIntensity = originalIntensity;
                    _configuredAtmosphericSunlightIntensity = requestedIntensity;
                    _atmosphericSunlightConfigured = true;
                    result = "configured";
                }
                else
                    result = "setter_result_not_accepted";
            }
        }
        LogAtmosphericSunlightConfiguration(discovery.EligibleCandidateCount, originalIntensity,
            requestedIntensity, observedIntensity, visible, result);
        return _atmosphericSunlightConfigured;
    }

    /** Rechecks candidate uniqueness, private ownership, intensity and positive-multiplier visibility. */
    bool PrivateStreamingSession::IsAtmosphericSunlightCurrent()
    {
        if (_atmosphericSunlightIntensityMultiplier == 1.0f)
            return true;
        const float notAvailable = (std::numeric_limits<float>::quiet_NaN)();
        const auto residentLevels = GetResidentLevels();
        const auto discovery = PrivateWorldNative::DiscoverAtmosphericSun(world_, residentLevels,
            _configuredAtmosphericSunlightIntensity != 0.0f);
        auto* light = discovery.Candidate;
        const float observedIntensity = light ? light->Intensity : notAvailable;
        const bool visible = light && light->bVisible;
        const bool current = _atmosphericSunlightConfigured && discovery.DirectionalLightTypeResolved &&
            discovery.EligibleCandidateCount == 1 && light &&
            observedIntensity == _configuredAtmosphericSunlightIntensity &&
            (_atmosphericSunlightIntensityMultiplier == 0.0f || visible);
        if (!current)
            LogAtmosphericSunlightConfiguration(discovery.EligibleCandidateCount,
                _originalAtmosphericSunlightIntensity, _configuredAtmosphericSunlightIntensity,
                observedIntensity, visible, "configured_intensity_changed");
        return current;
    }

    /** Reports one compact initial result or the first unexpected pre-render change. */
    void PrivateStreamingSession::LogAtmosphericSunlightConfiguration(std::size_t candidateCount,
        float originalIntensity, float requestedIntensity, float observedIntensity, bool visible,
        const char* result) const
    {
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private atmospheric sunlight candidates=%llu originalLux=%.6g multiplier=%.6g "
                "requestedLux=%.6g observedLux=%.6g visible=%u result=%s",
                static_cast<unsigned long long>(candidateCount), originalIntensity,
                _atmosphericSunlightIntensityMultiplier, requestedIntensity, observedIntensity,
                visible ? 1u : 0u, result);
    }

    /** Resolves the generated SDK class for native resident-level Niagara traversal. */
    const SDK::UClass* PrivateWorldNative::ResolveNiagaraComponentClass()
    {
        static const auto* niagaraComponentClass = SDK::UNiagaraComponent::StaticClass();
        return niagaraComponentClass;
    }

    /** Resolves the generated directional-light class in the SDK-only session translation unit. */
    const SDK::UClass* PrivateWorldNative::ResolveDirectionalLightClass()
    {
        static const auto* directionalLightClass = SDK::UDirectionalLightComponent::StaticClass();
        return directionalLightClass;
    }

    /** Checks a borrowed SDK component against the generated directional-light class. */
    bool PrivateWorldNative::IsDirectionalLightComponent(const SDK::UActorComponent* component,
        const SDK::UClass* directionalLightClass)
    {
        return component && directionalLightClass && component->IsA(directionalLightClass);
    }

    /** Checks the generated SDK atmosphere-sun selection properties for a typed light component. */
    bool PrivateWorldNative::IsAtmosphericSunComponent(const SDK::UDirectionalLightComponent* light)
    {
        return light && light->bAtmosphereSunLight && light->AtmosphereSunLightIndex == 0;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Copies SDK identity and property values into the temporary diagnostic record. */
    void PrivateWorldNative::AppendDirectionalLightDiagnostic(
        ActorInitializationDiagnostics::DirectionalLightRecord& record, const SDK::UWorld* privateWorld,
        const SDK::ULevel* level, const SDK::AActor* actor, const SDK::UActorComponent* component,
        bool exclusivelyPrivate, bool registered, bool renderState)
    {
        const auto* light = reinterpret_cast<const SDK::UDirectionalLightComponent*>(component);
        AppendDirectionalLightIdentity(record.Detail, privateWorld, level, actor, component, light,
            exclusivelyPrivate, registered, renderState);
        AppendDirectionalLightProperties(record.Detail, light);
    }

    /** Formats object paths and copied native ownership, registration and render-state observations. */
    void PrivateWorldNative::AppendDirectionalLightIdentity(std::string& detail,
        const SDK::UWorld* privateWorld, const SDK::ULevel* level, const SDK::AActor* actor,
        const SDK::UActorComponent* component, const SDK::UDirectionalLightComponent* light,
        bool exclusivelyPrivate, bool registered, bool renderState)
    {
        detail = "MiniMap: private terrain directional light world=" + privateWorld->GetFullName();
        detail += " worldId=" + std::to_string(reinterpret_cast<std::uintptr_t>(privateWorld));
        detail += " worldPackage=" + (privateWorld->Outer ? privateWorld->Outer->GetFullName() : std::string("<none>"));
        detail += " level=" + level->GetName();
        detail += " levelPath=" + level->GetFullName();
        detail += " levelPackage=" + (level->Outer ? level->Outer->GetFullName() : std::string("<none>"));
        detail += " actor=" + actor->GetName();
        detail += " actorClass=" + actor->Class->GetFullName();
        detail += " actorPath=" + actor->GetFullName();
        detail += " component=" + component->GetName();
        detail += " componentClass=" + component->Class->GetFullName();
        detail += " componentPath=" + component->GetFullName();
        detail += " privateWorldOwned=" + std::to_string(exclusivelyPrivate);
        detail += " visible=" + std::to_string(light->bVisible);
        detail += " registered=" + std::to_string(registered);
        detail += " renderState=" + std::to_string(renderState);
    }

    /** Formats component transform, intensity, color, temperature and mobility values. */
    void PrivateWorldNative::AppendDirectionalLightPhotometricProperties(std::string& detail,
        const SDK::UDirectionalLightComponent* light)
    {
        const auto location = light->K2_GetComponentLocation();
        const auto rotation = light->K2_GetComponentRotation();
        const auto direction = light->GetForwardVector();
        detail += " location=" + std::to_string(location.X) + "," + std::to_string(location.Y) + "," +
            std::to_string(location.Z);
        detail += " rotation=" + std::to_string(rotation.Pitch) + "," + std::to_string(rotation.Yaw) + "," +
            std::to_string(rotation.Roll);
        detail += " direction=" + std::to_string(direction.X) + "," + std::to_string(direction.Y) + "," +
            std::to_string(direction.Z);
        detail += " intensity=" + std::to_string(light->Intensity);
        detail += " intensityUnits=" + std::string(GetDirectionalLightIntensityUnitName(light));
        detail += " color=" + std::to_string(light->LightColor.R) + "," + std::to_string(light->LightColor.G) +
            "," + std::to_string(light->LightColor.B) + "," + std::to_string(light->LightColor.A);
        detail += " temperatureEnabled=" + std::to_string(light->bUseTemperature);
        detail += " temperature=" + std::to_string(light->Temperature);
        detail += " mobility=" + std::string(GetDirectionalLightMobilityName(light));
    }

    /** Reports UE 5.6.1's fixed directional-light unit, documented as lux. */
    const char* PrivateWorldNative::GetDirectionalLightIntensityUnitName(
        const SDK::UDirectionalLightComponent*)
    {
        return "lux";
    }

    /** Maps SDK component mobility without invoking another engine operation. */
    const char* PrivateWorldNative::GetDirectionalLightMobilityName(
        const SDK::UDirectionalLightComponent* light)
    {
        switch (light->Mobility)
        {
        case SDK::EComponentMobility::Static:
            return "static";
        case SDK::EComponentMobility::Stationary:
            return "stationary";
        case SDK::EComponentMobility::Movable:
            return "movable";
        case SDK::EComponentMobility::EComponentMobility_MAX:
            return "unknown";
        }
        return "unknown";
    }

    /** Formats directional shadow, lighting-channel and atmosphere-sun settings. */
    void PrivateWorldNative::AppendDirectionalLightShadowProperties(std::string& detail,
        const SDK::UDirectionalLightComponent* light)
    {
        detail += " shadows=" + std::to_string(light->CastShadows) + "," +
            std::to_string(light->CastStaticShadows) + "," + std::to_string(light->CastDynamicShadows) + "," +
            std::to_string(light->bCastVolumetricShadow) + "," + std::to_string(light->CastTranslucentShadows);
        detail += " shadowCascades=" + std::to_string(light->DynamicShadowCascades);
        detail += " shadowDistance=" + std::to_string(light->DynamicShadowDistanceMovableLight) + "," +
            std::to_string(light->DynamicShadowDistanceStationaryLight);
        detail += " shadowCascadeSettings=" + std::to_string(light->CascadeDistributionExponent) + "," +
            std::to_string(light->CascadeTransitionFraction) + "," +
            std::to_string(light->ShadowDistanceFadeoutFraction) + "," +
            std::to_string(light->FarShadowCascadeCount) + "," + std::to_string(light->FarShadowDistance) + "," +
            std::to_string(light->DistanceFieldShadowDistance);
        detail += " atmosphereCloudShadows=" + std::to_string(light->bCastShadowsOnClouds) + "," +
            std::to_string(light->bCastShadowsOnAtmosphere) + "," + std::to_string(light->bCastCloudShadows);
        detail += " channels=" + std::to_string(light->LightingChannels.bChannel0) + "," +
            std::to_string(light->LightingChannels.bChannel1) + "," +
            std::to_string(light->LightingChannels.bChannel2);
        detail += " atmosphereSun=" + std::to_string(light->bAtmosphereSunLight);
        detail += " atmosphereSunIndex=" + std::to_string(light->AtmosphereSunLightIndex);
    }

    /** Formats the combined directional-light properties after type identification. */
    void PrivateWorldNative::AppendDirectionalLightProperties(std::string& detail,
        const SDK::UDirectionalLightComponent* light)
    {
        AppendDirectionalLightPhotometricProperties(detail, light);
        AppendDirectionalLightShadowProperties(detail, light);
    }

    /** Emits counts at phase changes and at most once per second while the same phase persists. */
    void PrivateStreamingSession::ReportProgress(std::string_view phase)
    {
        const auto now = std::chrono::steady_clock::now();
        if (phase == lastProgressPhase_ && now - lastProgressReport_ < std::chrono::seconds(1))
            return;
        lastProgressPhase_ = phase;
        lastProgressReport_ = now;
        const double elapsedMs = actorInitializationStartedValid_
            ? std::chrono::duration<double, std::milli>(now - actorInitializationStarted_).count() : 0.0;
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain progress generation=%llu phase=%.*s routeCalls=%llu nativeRoutingMs=%.2f elapsedSinceRoutingCheckMs=%.2f",
                static_cast<unsigned long long>(generation_), static_cast<int>(phase.size()), phase.data(),
                static_cast<unsigned long long>(actorRoutingCalls_),
                std::chrono::duration<double, std::milli>(actorRoutingDuration_).count(), elapsedMs);
    }

    /** Adds actor, component and directional-light observations for one retained private level. */
    void PrivateStreamingSession::AccumulateActorInitializationDiagnostics(SDK::ULevel* level,
        SDK::UWorld* privateWorld,
        PrivateWorldNative::ActorInitializationDiagnostics& totals) const
    {
        const auto values = PrivateWorldNative::GetActorInitializationDiagnostics(level, privateWorld);
        totals.ActorCount += values.ActorCount;
        totals.InitializedActorCount += values.InitializedActorCount;
        totals.ComponentCount += values.ComponentCount;
        totals.InitializedComponentCount += values.InitializedComponentCount;
        totals.DirectionalLightTypeResolved = values.DirectionalLightTypeResolved;
        totals.DirectionalLights.insert(totals.DirectionalLights.end(), values.DirectionalLights.begin(),
            values.DirectionalLights.end());
    }

    /** Emits one summary and all copied directional-light records after routing completes. */
    void PrivateStreamingSession::LogActorInitializationDiagnostics() const
    {
        PrivateWorldNative::ActorInitializationDiagnostics totals;
        for (auto* level : world_->Levels)
        {
            if (level && level->OwningWorld == world_ && PrivateWorldNative::IsLevelReady(level))
                AccumulateActorInitializationDiagnostics(level, world_, totals);
        }
        const auto elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - actorInitializationStarted_).count();
        if (auto* log = MiniMap::Services::TryLog())
        {
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: native level initialization complete generation=%llu actors=%u/%u components=%u/%u "
                "directionalLights=%u directionalTypeResolved=%u routeCalls=%llu nativeRoutingMs=%.2f elapsedMs=%.2f",
                static_cast<unsigned long long>(generation_), totals.InitializedActorCount, totals.ActorCount,
                totals.InitializedComponentCount, totals.ComponentCount,
                static_cast<unsigned>(totals.DirectionalLights.size()),
                static_cast<unsigned>(totals.DirectionalLightTypeResolved),
                static_cast<unsigned long long>(actorRoutingCalls_),
                std::chrono::duration<double, std::milli>(actorRoutingDuration_).count(), elapsed);
            for (const auto& directionalLight : totals.DirectionalLights)
                MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info, "%s",
                    directionalLight.Detail.c_str());
        }
    }

    /** Logs one copied per-session summary without component-level Niagara records. */
    void PrivateStreamingSession::LogNiagaraPreparationSummary() const
    {
        const auto& summary = niagara_.GetSummary();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain Niagara preparation complete discovered=%u registered=%u active=%u "
                "scriptReady=%u classified[cpu=%u gpu=%u mixed=%u] "
                "eligible[cpu=%u gpu=%u mixed=%u] "
                "plannedSteps[cpu=%u gpu=%u mixed=%u] requestedSteps[cpu=%u gpu=%u mixed=%u] "
                "advanceCalls[cpu=%u gpu=%u mixed=%u] progressionRounds=%u nativePreparationViews=%u "
                "skipped[inactive=%u unregistered=%u "
                "componentNotReady=%u asset=%u missingScriptData=%u stateless=%u unsupported=%u noTimebase=%u] "
                "preparationMs=%.2f advancementMs=%.2f orderingWaitMs=%.2f",
                summary.Discovered, summary.Registered, summary.Active, summary.ScriptReady,
                summary.Cpu, summary.Gpu, summary.Mixed,
                summary.EligibleCpuSystems, summary.EligibleGpuSystems, summary.EligibleMixedSystems,
                summary.PlannedCpuSteps, summary.PlannedGpuSteps, summary.PlannedMixedSteps,
                summary.RequestedCpuSteps, summary.RequestedGpuSteps, summary.RequestedMixedSteps,
                summary.CpuAdvanceCalls, summary.GpuAdvanceCalls, summary.MixedAdvanceCalls,
                summary.ProgressionRounds, summary.ProgressionRounds,
                summary.SkippedInactive, summary.SkippedUnregistered, summary.SkippedComponentNotReady,
                summary.SkippedAsset, summary.SkippedMissingScriptData, summary.SkippedStateless,
                summary.SkippedUnsupported, summary.SkippedNoTimebase,
                summary.PreparationMilliseconds, summary.AdvancementMilliseconds,
                summary.AsynchronousOrderingWaitMilliseconds);
    }

    /** Logs one concise census summary when the session enters Niagara preparation. */
    void PrivateStreamingSession::LogNiagaraPreparationStart() const
    {
        const auto& summary = niagara_.GetSummary();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain Niagara preparation started generation=%llu discovered=%u "
                "registered=%u active=%u classified[cpu=%u gpu=%u mixed=%u]",
                static_cast<unsigned long long>(generation_), summary.Discovered, summary.Registered,
                summary.Active, summary.Cpu, summary.Gpu, summary.Mixed);
    }

    /** Logs one aggregate cancellation record without per-system or per-round detail. */
    void PrivateStreamingSession::LogNiagaraPreparationCancellation(const char* reason) const
    {
        const auto& summary = niagara_.GetSummary();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                "MiniMap: private terrain Niagara preparation cancelled generation=%llu reason=%s "
                "requestedSteps[cpu=%u gpu=%u mixed=%u] advanceCalls[cpu=%u gpu=%u mixed=%u] "
                "progressionRounds=%u nativePreparationViews=%u",
                static_cast<unsigned long long>(generation_), reason,
                summary.RequestedCpuSteps, summary.RequestedGpuSteps, summary.RequestedMixedSteps,
                summary.CpuAdvanceCalls, summary.GpuAdvanceCalls, summary.MixedAdvanceCalls,
                summary.ProgressionRounds, summary.ProgressionRounds);
    }

    /** Identifies an actual residency loss that returns a prepared phase to streaming. */
    void PrivateStreamingSession::LogNiagaraPhaseFallback(const char* phase, const char* reason)
    {
        if (std::string_view(phase) == lastNiagaraFallbackPhase_ &&
            std::string_view(reason) == lastNiagaraFallbackReason_)
            return;
        lastNiagaraFallbackPhase_ = phase;
        lastNiagaraFallbackReason_ = reason;
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Warn,
                "MiniMap: private terrain phase fallback generation=%llu phase=%s reason=%s",
                static_cast<unsigned long long>(generation_), phase, reason);
    }
#endif

    /** Advances private streaming and actor routing, then submits a fence for a positively ready candidate. */
    void PrivateStreamingSession::AdvanceStreaming()
    {
        if (!levels_.Observe(world_, owners_))
        {
            Fail("Foreign private streaming-level ownership observed.");
            return;
        }
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope partitionTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::PartitionUpdate);
#endif
            PrivateWorldNative::AdvancePartition(subsystem_);
        }
        if (!levels_.Observe(world_, owners_))
        {
            Fail("Foreign streaming-level ownership after policy update.");
            return;
        }
        if (status_ == Status::Retiring)
            return;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope levelTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::LevelUpdate);
#endif
            PrivateWorldNative::AdvanceLevels(world_);
        }
        if (!levels_.Observe(world_, owners_))
        {
            Fail("Foreign cell-level ownership after level update.");
            return;
        }
        if (status_ == Status::Retiring)
            return;
        // This world is not engine-ticked: service deferred component work before testing render-state readiness.
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
        if (status_ != Status::Retiring)
            AdvanceResidencyReadiness();
    }

    /** Routes the settled private scene, advances native Niagara, then fences deferred render work. */
    void PrivateStreamingSession::AdvanceResidencyReadiness()
    {
        if (!HasRequiredCellResidency())
        {
            if (_niagaraCpuPreparationCompleted)
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                LogNiagaraPhaseFallback("streaming", "required_cell_residency_lost");
#endif
                niagara_.Clear();
                _niagaraCpuPreparationCompleted = false;
            }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("waiting_for_remaining_residency");
#endif
            return;
        }
        if (HasPendingDeferredWorldWork())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("waiting_for_deferred_world_work");
#endif
            return;
        }
        if (status_ == Status::Retiring || !AdvanceResidentLevelActorInitialization())
            return;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!actorInitializationReported_)
        {
            LogActorInitializationDiagnostics();
            actorInitializationReported_ = true;
        }
#endif
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
        if (status_ == Status::Retiring)
            return;
        if (_niagaraCpuPreparationCompleted)
        {
            SubmitDeferredWorldWork();
            return;
        }
        auto residentLevels = GetResidentLevels();
        auto candidates = PrivateWorldNative::FindResidentNiagaraComponents(world_, residentLevels,
            source_ ? source_->GetOwner() : nullptr);
        niagara_.Begin(std::move(candidates));
        _niagaraCpuPreparationCompleted = false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LogNiagaraPreparationStart();
#endif
        if (status_ != Status::Retiring)
            status_ = Status::PreparingNiagara;
    }

    /** Advances CPU-only systems once each before native GPU progression is admitted. */
    void PrivateStreamingSession::AdvanceNiagaraPreparation()
    {
        if (status_ != Status::PreparingNiagara || retirementRequested_ || !world_)
        {
            niagara_.Clear();
            _niagaraCpuPreparationCompleted = false;
            if (status_ != Status::Retiring)
                status_ = Status::Streaming;
            return;
        }
        auto* component = niagara_.GetNextCpuComponent();
        if (component)
        {
            if (retirementRequested_ || status_ == Status::Retiring)
                return;
            const auto* actorComponent = reinterpret_cast<const SDK::UActorComponent*>(component);
            if (!PrivateWorldNative::IsComponentReady(actorComponent))
                niagara_.SkipNextCpuSystem(false);
            else if (!niagara_.AdvanceNextCpuSystem())
                niagara_.SkipNextCpuSystem(true);
            if (retirementRequested_ || status_ == Status::Retiring)
                return;
        }
        if (!niagara_.IsCpuComplete())
            return;
        _niagaraCpuPreparationCompleted = true;
        if (!niagara_.HasPendingGpuSteps())
        {
            niagara_.CompletePreparation();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            LogNiagaraPreparationSummary();
#endif
        }
        SubmitDeferredWorldWork();
    }

    /** Polls the capture's ordering fence and completes preparation after all planned rounds. */
    void PrivateStreamingSession::AdvanceGpuNiagaraPreparation()
    {
        if (retirementRequested_ || !world_ || !capture_ || status_ != Status::PreparingNiagaraRendering)
            return;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ObserveDevelopmentWorld(DevelopmentWorldObservation::Boundary::CaptureAdvance);
#endif
        double orderingWaitMilliseconds = 0.0;
        if (!capture_->PollNiagaraPreparationFence(orderingWaitMilliseconds))
            return;
        niagara_.RecordOrderingWait(orderingWaitMilliseconds);
        if (niagara_.HasPendingGpuSteps())
        {
            AdvanceGpuNiagaraRound();
            return;
        }
        niagara_.CompletePreparation();
        SubmitDeferredWorldWork();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (status_ != Status::Retiring)
            LogNiagaraPreparationSummary();
#endif
    }

    /** Advances every eligible GPU-containing system once and submits one common render view. */
    void PrivateStreamingSession::AdvanceGpuNiagaraRound()
    {
        niagara_.BeginGpuRound();
        bool advancedAnySystem = false;
        SDK::UNiagaraComponent* component = nullptr;
        while (!retirementRequested_ && (component = niagara_.GetNextGpuComponent()))
        {
            const auto* actorComponent = reinterpret_cast<const SDK::UActorComponent*>(component);
            if (!PrivateWorldNative::IsComponentReady(actorComponent))
                niagara_.SkipNextGpuSystem(false);
            else if (!niagara_.AdvanceNextGpuSystem())
                niagara_.SkipNextGpuSystem(true);
            else
                advancedAnySystem = true;
            if (retirementRequested_ || status_ == Status::Retiring)
                return;
        }
        if (!advancedAnySystem)
            return;
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
        if (retirementRequested_ || status_ == Status::Retiring)
            return;
        if (!capture_->SubmitNiagaraPreparationView())
        {
            Fail("Native Niagara preparation renderer view submission failed.");
            return;
        }
        niagara_.RecordGpuProgressionRound();
    }

    /** Submits the native deferred-work boundary and fences the resulting render commands. */
    void PrivateStreamingSession::SubmitDeferredWorldWork()
    {
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
        if (status_ == Status::Retiring)
            return;
        native_.BeginFence();
        if (status_ != Status::Retiring)
            status_ = Status::SubmittingDeferredWork;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Maps the retained private streaming phase to a stable development label. */
    const char* PrivateStreamingSession::StatusName(Status status) noexcept
    {
        switch (status)
        {
        case Status::Inactive: return "inactive";
        case Status::LoadingRoot: return "loading_root";
        case Status::Streaming: return "streaming";
        case Status::PreparingNiagara: return "preparing_niagara";
        case Status::SubmittingDeferredWork: return "deferred_work";
        case Status::PreparationReady: return "preparation_ready";
        case Status::PreparingNiagaraRendering: return "preparing_niagara_rendering";
        case Status::Ready: return "ready";
        case Status::Retiring: return "retiring";
        case Status::Retired: return "retired";
        }
        return "unknown";
    }

    /** Returns the current phase without advancing or inspecting native state. */
    const char* PrivateStreamingSession::GetDiagnosticPhaseName() const noexcept
    {
        return StatusName(status_);
    }

    /** Returns the active output page label only while the capture owner is retained. */
    std::string_view PrivateStreamingSession::GetDiagnosticCaptureLevel() const noexcept
    {
        return capture_ ? std::string_view(capture_->definition_.Page.CollectionKey) : std::string_view{};
    }

    /** Installs an integration observer that receives only synchronous borrowed state. */
    void PrivateStreamingSession::SetDevelopmentWorldObserver(DevelopmentWorldObserver observer) noexcept
    {
        _developmentWorldObserver = observer;
    }

    /** Contains observer errors while its world and cell borrows remain valid for this call. */
    void PrivateStreamingSession::ObserveDevelopmentWorld(
        DevelopmentWorldObservation::Boundary boundary) noexcept
    {
        if (!_developmentWorldObserver || !capture_)
            return;
        try
        {
            const DevelopmentWorldObservation observation{
                boundary, gameplayWorld_, world_, &definition_.RequiredCells,
                generation_, GetDiagnosticCaptureLevel()};
            _developmentWorldObserver(observation);
        }
        catch (...)
        {
        }
    }
#endif

    /** Serializes engine progression and leaves all ownership intact if an exception interrupts it. */
    void PrivateStreamingSession::Advance()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope timing(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::SessionAdvance,
            capture_ ? std::string_view(capture_->definition_.Page.CollectionKey) : std::string_view{},
            GetDiagnosticPhaseName(), "");
#endif
        if (status_ == Status::Inactive || status_ == Status::Retired || advancing_ || !CanAdvance())
            return;
        advancing_ = true;
        try
        {
            AdvanceCurrentPhase();
        }
        catch (...)
        {
            advancing_ = false;
            Fail("Native private streaming advancement threw; ownership remains retained.");
            throw;
        }
        advancing_ = false;
        if (status_ == Status::Retiring)
        {
            niagara_.Clear();
            _niagaraCpuPreparationCompleted = false;
            if (rootLoad_)
                rootLoad_->Cancel();
        }
    }

    /** Preserves the one-phase-per-advance state machine without changing its admission or wait behavior. */
    void PrivateStreamingSession::AdvanceCurrentPhase()
    {
        if (capture_)
            AdvanceCapture();
        else if (status_ == Status::Retiring)
            AdvanceRetirement();
        else if (status_ == Status::LoadingRoot)
            AdvanceRoot();
        else if (status_ == Status::Streaming)
            AdvanceStreaming();
        else if (status_ == Status::PreparingNiagara)
            AdvanceNiagaraPreparation();
        else if (status_ == Status::SubmittingDeferredWork)
            AdvanceDeferredWorldWork();
        else if ((status_ == Status::Ready || status_ == Status::PreparationReady) &&
            status_ != Status::Retiring)
            AdvanceReadyPhase();
    }

    /** Polls the submitted render fence before making the private scene capture-ready. */
    void PrivateStreamingSession::AdvanceDeferredWorldWork()
    {
        bool fenceReady = false;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope fenceTiming(
                MiniMapTerrainProfile::CaptureAdvancement,
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::FencePoll);
#endif
            fenceReady = native_.PollFence();
        }
        if (!fenceReady || status_ == Status::Retiring)
            return;
        if (!HasRequiredCellResidency())
        {
            if (capture_)
            {
                Fail("Private required-cell residency was lost after Niagara preparation.");
                return;
            }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            LogNiagaraPhaseFallback("deferred_work", "required_cell_residency_lost");
#endif
            niagara_.Clear();
            _niagaraCpuPreparationCompleted = false;
            status_ = Status::Streaming;
            return;
        }
        if (HasPendingDeferredWorldWork())
        {
            if (HasPendingWorldPartitionVisibility())
            {
                if (capture_)
                {
                    Fail("World Partition visibility remained pending while capture resources were owned.");
                    return;
                }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                LogNiagaraPhaseFallback("deferred_work", "visibility_pending_requires_streaming_advance");
#endif
                status_ = Status::Streaming;
            }
            else
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                ReportProgress("waiting_for_deferred_world_work");
#endif
                SubmitDeferredWorldWork();
            }
            return;
        }
        if (_atmosphericSunlightIntensityMultiplier != 1.0f && !_atmosphericSunlightConfigured)
        {
            if (!ConfigureAtmosphericSunlight())
            {
                Fail("Private atmospheric sunlight configuration was not accepted.");
                return;
            }
            MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
            if (status_ == Status::Retiring)
                return;
            native_.BeginFence();
            status_ = Status::SubmittingDeferredWork;
            return;
        }
        if (!IsAtmosphericSunlightCurrent())
        {
            Fail("Private atmospheric sunlight changed before capture readiness.");
            return;
        }
        status_ = niagara_.HasPendingGpuSteps() ? Status::PreparationReady : Status::Ready;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress(status_ == Status::PreparationReady
            ? "niagara_renderer_preparation_ready" : "capture_ready_residency");
#endif
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain residency ready generation=%llu",
                static_cast<unsigned long long>(generation_));
    }

    /** Revalidates a ready scene and advances streaming when native visibility is unsettled. */
    void PrivateStreamingSession::AdvanceReadyPhase()
    {
        if (!HasRequiredCellResidency())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            LogNiagaraPhaseFallback("ready", "required_cell_residency_lost");
#endif
            niagara_.Clear();
            _niagaraCpuPreparationCompleted = false;
            status_ = Status::Streaming;
            return;
        }
        if (HasPendingWorldPartitionVisibility())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            LogNiagaraPhaseFallback("ready", "visibility_pending_requires_streaming_advance");
#endif
            status_ = Status::Streaming;
            return;
        }
        if (HasPendingDeferredWorldWork())
            SubmitDeferredWorldWork();
    }

    /** Separates logical cancellation from native unregistration, package completion and final cleanup. */
    void PrivateStreamingSession::RequestRetirement()
    {
        if (retirementRequested_ || status_ == Status::Inactive || status_ == Status::Retired)
            return;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (status_ == Status::PreparingNiagara || status_ == Status::PreparationReady ||
            status_ == Status::PreparingNiagaraRendering)
            LogNiagaraPreparationCancellation(reason_.empty()
                ? "private_session_retirement_requested" : reason_.c_str());
#endif
        retirementRequested_ = true;
        if (!advancing_)
        {
            niagara_.Clear();
            _niagaraCpuPreparationCompleted = false;
        }
        if (captureResultStatus_ == CaptureResultStatus::ImageAvailable)
            captureResultStatus_ = CaptureResultStatus::Completed;
        completedImage_.reset();
        processingPixels_.reset();
        processingPixelCount_ = 0;
        processingDepthPixels_.reset();
        processingDepthPixelCount_ = 0;
        if (captureResultStatus_ == CaptureResultStatus::Processing)
            captureResultStatus_ = CaptureResultStatus::Completed;
        RetireCapture();
        status_ = Status::Retiring;
        if (rootLoad_ && !advancing_)
            rootLoad_->Cancel();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress("retirement_requested");
#endif
    }

    /** Records failure without discarding native work or claiming readiness/retirement. */
    void PrivateStreamingSession::Fail(const char* reason)
    {
        reason_ = reason;
        RequestRetirement();
    }

    /** Retains the complete observed union before normal native uninitialization joins policy work and unregisters. */
    bool PrivateStreamingSession::CloseRegistration()
    {
        if (!RetireCapture())
            return false;
        if (unregistered_)
            return true;
        if (!world_ || WorldPartitionAdmissionScope::HasOpenScope() || !levels_.Observe(world_, owners_))
            return false;
        if (!WorldPartitionUnregistration::Unregister(world_, source_, owners_))
            return false;
        unregistered_ = true;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress("partition_unregistered");
#endif
        if (!levels_.Observe(world_, owners_))
            return false;
        levels_.RequestUnload();
        return true;
    }

    /** Must complete in the existing before-EndPlay notification, before gameplay's partition unregisters. */
    bool PrivateStreamingSession::BeforeGameplayWorldEnd(SDK::UWorld* world)
    {
        if (world != gameplayWorld_ || status_ == Status::Inactive || status_ == Status::Retired)
            return true;
        RequestRetirement();
        if (advancing_)
            return unregistered_;
        if (capture_ && !RetireCaptureSynchronously())
            return false;
        if (unregistered_)
            return true;
        return CanAdvance() && CloseRegistration();
    }

    /** Keeps all owners through real package, visibility, component and RHI-submission acknowledgement boundaries. */
    void PrivateStreamingSession::AdvanceRetirement()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope retirementTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::RetirementCleanup);
#endif
        if (capture_)
        {
            AdvanceCapture();
            if (capture_)
                return;
        }
        if (rootLoad_ && !rootLoad_->PollNativeRetirement())
            return;
        if (!initialized_)
        {
            FinishRetirement();
            return;
        }
        if (!CloseRegistration() || !native_.PollFence())
            return;
        if (cleaned_)
        {
            FinishRetirement();
            return;
        }
        if (!levels_.Observe(world_, owners_))
            return;
        levels_.RequestUnload();
        PrivateWorldNative::AdvanceLevels(world_);
        if (!levels_.Observe(world_, owners_) || !levels_.IsUnloaded() ||
            MiniMapNative::Get()->captureAdmission.visibilityPending(world_))
            return;
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
        MiniMapNative::Get()->world.cleanupWorld(reinterpret_cast<std::uintptr_t>(world_), true, true, 0);
        cleaned_ = true;
        native_.BeginFence();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress("world_cleanup_submitted");
#endif
    }

    /** Stops the admission hook before releasing owners after all native requests and cleanup have retired. */
    void PrivateStreamingSession::FinishRetirement()
    {
        if (capture_ || native_.HasFence() || !unregistered_ || (rootLoad_ && !rootLoad_->IsNativeRetired()))
            return;
        if (!hook_.Stop())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("waiting_for_admission_hook_retirement");
#endif
            return;
        }
        if (initialized_)
            levels_.ClearAfterRetirement();
        rootLoad_.reset();
        dataLayers_.clear();
        for (auto* owner : owners_)
            MiniMapNative::Get()->asset.releaseObject(owner);
        owners_.clear();
        world_ = nullptr;
        package_ = nullptr;
        partition_ = nullptr;
        subsystem_ = nullptr;
        source_ = nullptr;
        gameplayWorld_ = nullptr;
        initialized_ = false;
        status_ = Status::Retired;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ReportProgress("retired");
#endif
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: private terrain world retirement acknowledged generation=%llu",
                static_cast<unsigned long long>(generation_));
    }

    /** Blocks only on actual owned package IDs; unresolved native work or hook debt prevents shutdown success. */
    bool PrivateStreamingSession::TryShutdown()
    {
        if (advancing_)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("shutdown_blocked_by_native_reentry");
#endif
            return false;
        }
        if ((status_ == Status::Inactive || status_ == Status::Retired) && !capture_)
            return hook_.Stop();
        if (!CanAdvance())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("shutdown_blocked_by_native_context");
#endif
            return false;
        }
        RequestRetirement();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (capture_)
            ReportProgress("draining_capture");
#endif
        if (!RetireCaptureSynchronously())
            return false;
        if (!DrainOwnedRequests())
            return false;
        Advance();
        if (status_ != Status::Retired)
        {
            if (!DrainOwnedRequests())
                return false;
            Advance();
        }
        return (status_ == Status::Inactive || status_ == Status::Retired) && hook_.Stop();
    }

    /** Waits only at explicit shutdown and leaves every native owner alive when completion is not acknowledged. */
    bool PrivateStreamingSession::DrainOwnedRequests()
    {
        if (capture_ || !CanAdvance())
            return false;
        advancing_ = true;
        bool drained = false;
        try
        {
            drained = DrainStreamingRequests();
            if (drained && native_.HasFence())
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                ReportProgress("draining_render_fence");
#endif
                drained = native_.WaitFence();
            }
        }
        catch (...)
        {
            advancing_ = false;
            Fail("Native request-specific retirement wait threw; ownership remains retained.");
            throw;
        }
        advancing_ = false;
        return drained;
    }

    /** Closes registration, retires owned requests and waits for visibility before allowing CleanupWorld. */
    bool PrivateStreamingSession::DrainStreamingRequests()
    {
        if (!CloseRegistration())
            return false;
        if (rootLoad_ && !rootLoad_->IsNativeRetired())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            ReportProgress("draining_root_package");
#endif
            if (!rootLoad_->WaitForNativeRetirement())
                return false;
        }
        if (!initialized_)
            return true;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!cleaned_)
            ReportProgress("draining_cell_requests_and_visibility");
#endif
        if (!levels_.Observe(world_, owners_) || !levels_.WaitForRequests())
            return false;
        if (cleaned_)
            return true;
        levels_.RequestUnload();
        PrivateWorldNative::FlushVisibility(world_);
        return levels_.Observe(world_, owners_) && levels_.IsUnloaded() &&
            !MiniMapNative::Get()->captureAdmission.visibilityPending(world_);
    }
}
#endif
