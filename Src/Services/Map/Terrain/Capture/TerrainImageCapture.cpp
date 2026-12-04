// Submits native warm-up and final renders of one gameplay-configured view into a borrowed private scene.
// Native references and RHI-thread fences protect capture resources independently of world ownership.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainImageCapture.h"
#include "Map/Terrain/TerrainProfile.h"
#include "Native/NativeApi.h"
#include "Services/Log.h"
#include "SDK/Engine_classes.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <atomic>
#include <limits>
#include <memory>
#include <utility>

namespace Services::Map::Terrain::Capture
{
    /** Leaves all native work deferred until explicit submission. */
    TerrainImageCapture::TerrainImageCapture() = default;

    /** Never silently discards outstanding scene work or cleanup debt. */
    TerrainImageCapture::~TerrainImageCapture()
    {
        if (status_ != Status::Inactive && status_ != Status::Retired)
            std::terminate();
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Maps capture progression state to a stable, non-owning diagnostic label. */
    const char* TerrainImageCapture::StatusName(Status status) noexcept
    {
        switch (status)
        {
        case Status::Inactive: return "inactive";
        case Status::Preparing: return "preparing";
        case Status::WarmingUp: return "warming_up";
        case Status::Submitted: return "submitted";
        case Status::ReadingBack: return "reading_back";
        case Status::ReadingBackDepth: return "reading_back_depth";
        case Status::Processing: return "processing";
        case Status::Ready: return "ready";
        case Status::Retiring: return "retiring";
        case Status::Retired: return "retired";
        }
        return "unknown";
    }
#endif

    /** Uses only typed native predicates; no arbitrary object-memory probing is performed. */
    bool TerrainImageCapture::CanAdvance(const char** rejectionReason)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        const auto* blocker = GetExecutionAdmissionBlocker();
        if (!blocker)
            blocker = GetNativeBindingBlocker();
        if (rejectionReason)
            *rejectionReason = blocker;
        return blocker == nullptr;
    }

    /** Checks only thread ownership and temporary garbage collection, purge and exit restrictions. */
    const char* TerrainImageCapture::GetExecutionAdmissionBlocker()
    {
        const auto* api = MiniMapNative::Get();
        if (!MiniMapNative::IsInitialized() || !api || !api->captureAdmission.IsComplete())
            return "capture-native-admission-unavailable";
        if (!api->player.isGameThread || !api->player.isGameThread())
            return "not-on-native-game-thread";
        if (!api->world.isGarbageCollectingAndLocking)
            return "gc-locking-binding-unavailable";
        if (api->world.isGarbageCollectingAndLocking())
            return "garbage-collection-locking-active";
        if (!api->world.isIncrementalPurgePending)
            return "incremental-purge-binding-unavailable";
        if (api->world.isIncrementalPurgePending())
            return "incremental-purge-pending";
        if (!api->world.isIncrementalReachabilityPending)
            return "incremental-reachability-binding-unavailable";
        if (api->world.isIncrementalReachabilityPending())
            return "incremental-reachability-pending";
        if (!api->asset.exitPurge)
            return "exit-purge-binding-unavailable";
        if (*api->asset.exitPurge)
            return "exit-purge-active";
        return nullptr;
    }

    /** Checks every native binding required by setup and ordered retirement before allocating native owners. */
    const char* TerrainImageCapture::GetNativeBindingBlocker()
    {
        const auto* api = MiniMapNative::Get();
        if (!api || !api->asset.spawnObject || !api->asset.setObjectFlags || !api->asset.retainObject ||
            !api->asset.releaseObject || !api->player.registerComponent || !api->player.unregisterComponent ||
            !api->player.destroyComponent || !api->world.destroyActor || !api->texture.initRenderTarget ||
            !api->texture.getRenderTargetResource || !api->asset.memoryMalloc ||
            !api->texture.renderFenceConstruct || !api->texture.renderFenceBegin ||
            !api->texture.renderFencePoll || !api->texture.renderFenceDestroy ||
            !api->renderer.submitOrthographic || !api->renderer.allocateViewState ||
            !api->renderer.destroyViewState)
            return "capture-native-bindings-incomplete";
        return nullptr;
    }

    /** Requires exact independent registration of this axis-aligned canvas and finite float projection scales. */
    bool TerrainImageCapture::IsGeometrySupported(const ITerrainDataProvider::CaptureDefinition& definition)
    {
        const auto& bounds = definition.CaptureBounds;
        const auto& registration = definition.ImageRegistration;
        std::uint32_t captureWidth = 0;
        std::uint32_t captureHeight = 0;
        if (!bounds.IsValid() || !registration.IsValid() ||
            !TerrainImage::CalculateByteCount(definition.WidthPixels, definition.HeightPixels,
                definition.OutputEncoding) ||
            !TerrainImage::IsValidSourceDimensions(definition.WidthPixels, definition.HeightPixels) ||
            !GetCaptureDimensions(definition, captureWidth, captureHeight))
            return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition.IsPerspectiveReference &&
            (!std::isfinite(definition.PerspectiveReference.FieldOfViewDegrees) ||
                definition.PerspectiveReference.FieldOfViewDegrees <= 0.0 ||
                definition.PerspectiveReference.FieldOfViewDegrees >= 180.0))
            return false;
#endif
        for (const auto& inclusionBox : definition.InclusionBoxes)
        {
            if (!inclusionBox.IsValid())
                return false;
        }
        const double width = bounds.Maximum.X - bounds.Minimum.X;
        const double height = bounds.Maximum.Y - bounds.Minimum.Y;
        const double depth = bounds.Maximum.Z - bounds.Minimum.Z;
        if (registration.Origin.X != bounds.Minimum.X || registration.Origin.Y != bounds.Minimum.Y ||
            registration.U.X != width || registration.U.Y != 0 ||
            registration.V.X != 0 || registration.V.Y != height)
            return false;
        // Match the ordinary orthographic frustum as well as the custom projection's XY aspect.
        if (width / height != double(definition.WidthPixels) / definition.HeightPixels)
            return false;
        const double renderDepth = definition.IsolateFloorBySceneDepth
            ? kDepthIsolationRenderingRangeCm
            : depth;
        for (double value : {width, height, depth, renderDepth,
            2.0 / width, 2.0 / height, 1.0 / renderDepth})
        {
            const float nativeValue = static_cast<float>(value);
            if (!std::isfinite(nativeValue) || nativeValue <= 0)
                return false;
        }
        return true;
    }

    /** Requires integer equal-axis downsampling and validates both encoded image extents. */
    bool TerrainImageCapture::GetCaptureDimensions(
        const ITerrainDataProvider::CaptureDefinition& definition,
        std::uint32_t& widthPixels, std::uint32_t& heightPixels) noexcept
    {
        if (!TerrainImage::IsValidSourceDimensions(definition.CaptureWidthPixels, definition.CaptureHeightPixels) ||
            definition.CaptureWidthPixels < definition.WidthPixels ||
            definition.CaptureHeightPixels < definition.HeightPixels ||
            !definition.WidthPixels || !definition.HeightPixels ||
            definition.CaptureWidthPixels % definition.WidthPixels ||
            definition.CaptureHeightPixels % definition.HeightPixels)
            return false;
        const auto horizontalRatio = definition.CaptureWidthPixels / definition.WidthPixels;
        const auto verticalRatio = definition.CaptureHeightPixels / definition.HeightPixels;
        if (horizontalRatio != verticalRatio)
            return false;
        widthPixels = definition.CaptureWidthPixels;
        heightPixels = definition.CaptureHeightPixels;
        return true;
    }

    /** Rejects unsupported metadata before allocation; setup failure preserves explicit cleanup ownership. */
    bool TerrainImageCapture::Submit(SDK::UWorld* residentWorld,
        const ITerrainDataProvider::CaptureDefinition& definition, const char** rejectionReason)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (status_ != Status::Inactive)
        {
            if (rejectionReason)
                *rejectionReason = "capture-operation-not-inactive";
            return false;
        }
        if (!definition.Source.IsValid() || !IsGeometrySupported(definition))
        {
            reason_ = "Unsupported terrain capture geometry, registration or dimensions.";
            if (rejectionReason)
                *rejectionReason = "unsupported-capture-definition";
            return false;
        }
        if (!CanAdvance(rejectionReason))
            return false;
        if (!residentWorld ||
            !MiniMapNative::Get()->captureAdmission.isGameWorld(residentWorld) ||
            !MiniMapNative::Get()->captureAdmission.isPreviewWorld(residentWorld) ||
            residentWorld->NetDriver || residentWorld->DemoNetDriver || residentWorld->OwningGameInstance ||
            !residentWorld->PersistentLevel || residentWorld->PersistentLevel->OwningWorld != residentWorld ||
            !residentWorld->PersistentLevel->WorldSettings ||
            !residentWorld->PersistentLevel->WorldSettings->WorldPartition ||
            !MiniMapNative::Get()->captureAdmission.isPartitionInitialized(
                residentWorld->PersistentLevel->WorldSettings->WorldPartition))
        {
            reason_ = "Capture requires an admitted, initialized resident private GamePreview world borrow.";
            if (rejectionReason)
                *rejectionReason = "resident-private-world-not-admitted";
            return false;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        preparationStart_ = std::chrono::steady_clock::now();
#endif
        definition_ = definition;
        world_ = residentWorld;
        status_ = Status::Preparing;
        reason_.clear();
        advancing_ = true;
        try
        {
            bool resourcesPrepared = false;
            {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope preparationTiming(
                    MiniMapTerrainProfile::CaptureAdvancement,
                    MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::CapturePreparation);
#endif
                resourcesPrepared = PrepareCaptureResources();
            }
            if (resourcesPrepared)
            {
                MiniMapNative::Get()->captureAdmission.sendEndOfFrame(world_);
                native_.BeginFence();
                _niagaraPreparationFenceStarted = std::chrono::steady_clock::now();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                preparationEnd_ = std::chrono::steady_clock::now();
#endif
                advancing_ = false;
                return true;
            }
        }
        catch (...)
        {
            // Native owners stay attached to this operation even when setup is interrupted.
        }
        reason_ = "Native terrain capture setup failed; retirement is required.";
        RequestRetirement();
        advancing_ = false;
        return false;
    }

    /** Polls this capture's native RHI ordering boundary and reports elapsed asynchronous wait time. */
    bool TerrainImageCapture::PollNiagaraPreparationFence(double& elapsedMilliseconds)
    {
        elapsedMilliseconds = 0.0;
        if (!native_.HasFence())
            return true;
        if (!PollFenceWithTiming())
            return false;
        elapsedMilliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - _niagaraPreparationFenceStarted).count();
        return true;
    }

    /** Uses this capture's normal non-capture renderer submission and RHI-thread ordering fence. */
    bool TerrainImageCapture::SubmitNiagaraPreparationView()
    {
        if (status_ != Status::Preparing || native_.HasFence())
            return false;
        if (!TerrainImageReadback::InitializeNativeCapture())
        {
            reason_ = "Native capture GPU configuration is unavailable for Niagara preparation.";
            RequestRetirement();
            return false;
        }
        SubmitRendererView();
        if (status_ == Status::Retiring)
            return false;
        _niagaraPreparationFenceStarted = std::chrono::steady_clock::now();
        return true;
    }

    /** Retains the spawned actor and constructs its capture root without actor reflection. */
    bool TerrainImageCapture::CreateResources()
    {
        const auto* api = MiniMapNative::Get();
        SDK::FTransform identity{};
        identity.Rotation.W = 1;
        identity.Scale3D = SDK::FVector(1, 1, 1);
        actor_ = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(world_, SDK::AActor::StaticClass(),
            identity, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
            SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
        if (!actor_)
            return false;
        api->asset.retainObject(actor_);
        if (SDK::UGameplayStatics::FinishSpawningActor(actor_, identity,
            SDK::ESpawnActorScaleMethod::MultiplyWithRoot) != actor_)
            return false;
        if (actor_->RootComponent || !world_->PersistentLevel || actor_->Outer != world_->PersistentLevel ||
            world_->PersistentLevel->OwningWorld != world_ || !PrivateWorldNative::CanCreateComponentInWorld(world_))
            return false;
        auto* sceneComponentClass = SDK::USceneComponent::StaticClass();
        if (!sceneComponentClass || sceneComponentClass->GetFullName() != "Class Engine.SceneComponent")
            return false;
        SDK::TSubclassOf<SDK::UObject> componentClass(sceneComponentClass);
        component_ = static_cast<SDK::USceneComponent*>(api->asset.spawnObject(&componentClass, actor_));
        if (!component_)
            return false;
        api->asset.retainObject(component_);
        if (component_->GetOwner() != actor_)
            return false;
        SDK::TSubclassOf<SDK::UObject> targetClass(SDK::UTextureRenderTarget2D::StaticClass());
        target_ = static_cast<SDK::UTextureRenderTarget2D*>(api->asset.spawnObject(&targetClass, world_));
        if (!target_)
            return false;
        api->asset.retainObject(target_);
        api->asset.setObjectFlags(target_, 0x40);
        ConfigureResources();
        api->texture.initRenderTarget(target_,
            definition_.CaptureWidthPixels,
            definition_.CaptureHeightPixels,
            static_cast<std::uint8_t>(SDK::EPixelFormat::PF_FloatRGBA), true);
        if (definition_.IsolateFloorBySceneDepth)
        {
            depthTarget_ = static_cast<SDK::UTextureRenderTarget2D*>(
                api->asset.spawnObject(&targetClass, world_));
            if (!depthTarget_)
                return false;
            api->asset.retainObject(depthTarget_);
            api->asset.setObjectFlags(depthTarget_, 0x40);
            depthTarget_->bAutoGenerateMips = false;
            depthTarget_->bSupportsUAV = false;
            depthTarget_->TargetGamma = 1.0f;
            depthTarget_->ClearColor = SDK::FLinearColor(0, 0, 0, 0);
            api->texture.initRenderTarget(depthTarget_, definition_.CaptureWidthPixels,
                definition_.CaptureHeightPixels,
                static_cast<std::uint8_t>(SDK::EPixelFormat::PF_R32_FLOAT), true);
        }
        actor_->RootComponent = component_;
        api->player.registerComponent(component_, world_, nullptr);
        registered_ = PrivateWorldNative::IsComponentRegistered(component_);
        if (!registered_)
            return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition_.IsPerspectiveReference)
        {
            if (!ConfigurePerspectiveReferenceTransform())
                return false;
        }
        else
#endif
        {
        const auto& bounds = definition_.CaptureBounds;
        component_->K2_SetWorldLocationAndRotation(
            SDK::FVector(bounds.Minimum.X + definition_.ImageRegistration.U.X * 0.5,
                bounds.Minimum.Y + definition_.ImageRegistration.V.Y * 0.5, bounds.Maximum.Z),
            SDK::FRotator(-90, -90, 0), false, nullptr, true);
        }
        if (actor_->RootComponent != component_ || component_->GetOwner() != actor_ ||
            actor_->Outer != world_->PersistentLevel)
            return false;
        viewState_ = api->renderer.allocateViewState(component_);
        return viewState_ != nullptr;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Applies the development camera pose while retaining the existing component ownership validation. */
    bool TerrainImageCapture::ConfigurePerspectiveReferenceTransform()
    {
        const auto& view = definition_.PerspectiveReference;
        component_->K2_SetWorldLocationAndRotation(
            SDK::FVector(view.CameraPosition.X, view.CameraPosition.Y, view.CameraPosition.Z),
            SDK::FRotator(view.PitchDegrees, view.YawDegrees, view.RollDegrees), false, nullptr, true);
        return actor_->RootComponent == component_ && component_->GetOwner() == actor_ &&
            actor_->Outer == world_->PersistentLevel;
    }
#endif

    /** Measures native capture actor/component/target setup without visiting resident world components. */
    bool TerrainImageCapture::PrepareCaptureResources()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto resourceStart = std::chrono::steady_clock::now();
#endif
        if (!CreateResources())
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            resourceCreationMs_ = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - resourceStart).count();
#endif
            return false;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        resourceCreationMs_ = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - resourceStart).count();
#endif
        return true;
    }

    /** Initializes an opaque non-mipped linear HDR target and optional depth readback target. */
    void TerrainImageCapture::ConfigureResources()
    {
        target_->bAutoGenerateMips = false;
        target_->bSupportsUAV = false;
        target_->TargetGamma = 1.0f;
        float channels[3]{};
        for (std::size_t index = 0; index < 3; ++index)
        {
            const float channel = definition_.OpaqueBackground[index] / 255.0f;
            channels[index] = definition_.SRgb
                ? (channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f))
                : channel;
        }
        target_->ClearColor = SDK::FLinearColor(channels[0], channels[1], channels[2], 1);
    }

    /** Keeps native retirement separate from logical eligibility and from genuine GPU readback completion. */
    void TerrainImageCapture::Advance()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope timing(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::CaptureAdvance,
            definition_.Page.CollectionKey, "", StatusName(status_));
#endif
        if (advancing_ || !CanAdvance())
            return;
        advancing_ = true;
        try
        {
            const bool fenceReady = PollFenceWithTiming();
            if (!fenceReady)
            {
                advancing_ = false;
                return;
            }
            if (status_ == Status::Retiring)
            {
                AdvanceRetirementWithTiming();
                advancing_ = false;
                return;
            }
            if (status_ == Status::Preparing || status_ == Status::WarmingUp || status_ == Status::Submitted)
                AdvanceSubmission();
            else if (status_ == Status::ReadingBack || status_ == Status::ReadingBackDepth)
                AdvanceReadback();
        }
        catch (...)
        {
            reason_ = "Terrain capture/readback/encoding failed; retirement is required.";
            RequestRetirement();
        }
        advancing_ = false;
    }

    /** Polls one game-thread native fence without confusing asynchronous wait with call duration. */
    bool TerrainImageCapture::PollFenceWithTiming()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope fenceTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::FencePoll);
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto start = std::chrono::steady_clock::now();
#endif
        const bool ready = native_.PollFence();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double elapsedMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        gameThreadFencePollTotalMs_ += elapsedMs;
        gameThreadFencePollMaxMs_ = (std::max)(gameThreadFencePollMaxMs_, elapsedMs);
#endif
        return ready;
    }

    /** Measures one nonblocking retirement advancement and reports its totals at final release. */
    void TerrainImageCapture::AdvanceRetirementWithTiming()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope retirementTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::RetirementCleanup);
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto start = std::chrono::steady_clock::now();
#endif
        AdvanceRetirement();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const double elapsedMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        gameThreadRetirementTotalMs_ += elapsedMs;
        gameThreadRetirementMaxMs_ = (std::max)(gameThreadRetirementMaxMs_, elapsedMs);
        if (status_ == Status::Retired)
            LogRetirementTiming();
#endif
    }

    /** Reuses the same scene and target for both submissions, then reads only the final image. */
    void TerrainImageCapture::AdvanceSubmission()
    {
        if (status_ == Status::Preparing)
        {
            if (!TerrainImageReadback::InitializeNativeCapture())
            {
                reason_ = "Native capture GPU configuration is unavailable.";
                RequestRetirement();
                return;
            }
            warmupSubmissions_ = 1;
            status_ = Status::WarmingUp;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            initialSubmissionStart_ = std::chrono::steady_clock::now();
#endif
            SubmitRendererView();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            initialSubmissionEnd_ = std::chrono::steady_clock::now();
#endif
            return;
        }
        if (status_ == Status::WarmingUp)
        {
            if (warmupSubmissions_ < kCaptureWarmupSubmissionCount)
            {
                ++warmupSubmissions_;
                SubmitRendererView();
                return;
            }
            status_ = Status::Submitted;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            finalSubmissionStart_ = std::chrono::steady_clock::now();
            if (definition_.IsPerspectiveReference)
                pixCapture_.Begin(definition_.Source.SourceId);
#endif
            SubmitRendererView();
            return;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        readbackStart_ = std::chrono::steady_clock::now();
#endif
        if (!readback_.Start(target_, definition_.CaptureWidthPixels, definition_.CaptureHeightPixels))
        {
            reason_ = "Native terrain render-target readback could not start.";
            RequestRetirement();
            return;
        }
        status_ = Status::ReadingBack;
    }

    /** Submits one native orthographic view; required depth is converted by its in-graph extension. */
    void TerrainImageCapture::SubmitRendererView()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope submissionTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::SceneSubmit);
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto submitStart = std::chrono::steady_clock::now();
#endif
        bool submitted = false;
        const bool includeDepth = status_ == Status::Submitted && definition_.IsolateFloorBySceneDepth;
        submitted = SubmitNormalView(includeDepth);
        if (!submitted)
        {
            reason_ = "Native terrain orthographic renderer submission failed.";
            RequestRetirement();
            return;
        }
        sceneRenderAttempted_ = true;
        native_.BeginFence();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (status_ == Status::Submitted)
            finalRendererSubmissionMs_ = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - submitStart).count();
#endif
    }

    /** Submits normal HDR color and, on the final view, optional same-submission depth. */
    bool TerrainImageCapture::SubmitNormalView(bool includeDepth)
    {
        const auto* api = MiniMapNative::Get();
        if (!api || !api->renderer.submitOrthographic || !api->texture.getRenderTargetResource)
            return false;
        void* renderTargetResource = api->texture.getRenderTargetResource(target_);
        if (!renderTargetResource)
            return false;
        MiniMapNative::NativeOrthographicRenderRequest request{};
        request.Width = definition_.CaptureWidthPixels;
        request.Height = definition_.CaptureHeightPixels;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (definition_.IsPerspectiveReference)
        {
            const auto& perspective = definition_.PerspectiveReference;
            request.ViewOrigin[0] = perspective.CameraPosition.X;
            request.ViewOrigin[1] = perspective.CameraPosition.Y;
            request.ViewOrigin[2] = perspective.CameraPosition.Z;
            request.ViewRotationDegrees[0] = perspective.PitchDegrees;
            request.ViewRotationDegrees[1] = perspective.YawDegrees;
            request.ViewRotationDegrees[2] = perspective.RollDegrees;
            request.UsePerspectiveProjection = true;
            request.FieldOfViewDegrees = static_cast<float>(perspective.FieldOfViewDegrees);
        }
        else
#endif
        {
        request.ViewOrigin[0] = definition_.CaptureBounds.Minimum.X +
            definition_.ImageRegistration.U.X * 0.5;
        request.ViewOrigin[1] = definition_.CaptureBounds.Minimum.Y +
            definition_.ImageRegistration.V.Y * 0.5;
        request.ViewOrigin[2] = definition_.CaptureBounds.Maximum.Z;
        request.ViewRotationDegrees[0] = -90.0;
        request.ViewRotationDegrees[1] = -90.0;
        request.ViewRotationDegrees[2] = 0.0;
        request.OrthoProjection[0] = 2.0 / definition_.ImageRegistration.U.X;
        request.OrthoProjection[1] = 2.0 / definition_.ImageRegistration.V.Y;
        const double renderDepth = definition_.IsolateFloorBySceneDepth
            ? kDepthIsolationRenderingRangeCm
            : definition_.CaptureBounds.Maximum.Z - definition_.CaptureBounds.Minimum.Z;
        request.OrthoProjection[2] = -1.0 / renderDepth;
        }
        request.BackgroundColor[0] = target_->ClearColor.R;
        request.BackgroundColor[1] = target_->ClearColor.G;
        request.BackgroundColor[2] = target_->ClearColor.B;
        request.BackgroundColor[3] = target_->ClearColor.A;
        request.LodDistanceFactor = 1.0f;
        request.FarViewDistance = 0.0f;
        request.EnableEyeAdaptation = definition_.Exposure.ExposureMode ==
            ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::Manual &&
            definition_.Exposure.EnableEyeAdaptation;
        request.OverrideManualExposure = definition_.Exposure.ExposureMode ==
            ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::Manual;
        request.ApplyPhysicalCameraExposure = definition_.Exposure.ApplyPhysicalCameraExposure;
        request.AutoExposureBias = static_cast<float>(definition_.Exposure.AutoExposureBias);
        request.ViewState = viewState_;
        request.DepthConversionReceipt = includeDepth ? &depthConversionReceipt_ : nullptr;
        if (includeDepth)
        {
            request.DepthTargetResource = api->texture.getRenderTargetResource(depthTarget_);
            if (!request.DepthTargetResource)
                return false;
            depthConversionReceipt_.store(0, std::memory_order_release);
        }
        return api->renderer.submitOrthographic(world_, component_, renderTargetResource, request);
    }

    /** Transfers owned pixels only after GPU completion and native readback retirement. */
    void TerrainImageCapture::AdvanceReadback()
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Scope readbackTiming(
            MiniMapTerrainProfile::CaptureAdvancement,
            MiniMapTerrainProfile::CaptureAdvancementDiagnostics::Node::ReadbackAdvance);
#endif
        const auto result = readback_.Advance();
        if (result == TerrainImageReadback::Status::Failed)
        {
            reason_ = status_ == Status::ReadingBackDepth
                ? "Native terrain scene-depth readback failed; outstanding ownership must still retire."
                : "Native terrain color readback failed; outstanding ownership must still retire.";
            RequestRetirement();
        }
        else if (result == TerrainImageReadback::Status::Complete && readback_.IsRetired())
        {
            CompleteReadback(status_ == Status::ReadingBackDepth);
        }
    }

    /** Moves one completed buffer and resets the reusable readback owner between submissions. */
    void TerrainImageCapture::CompleteReadback(bool readingDepth)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        readbackEnd_ = std::chrono::steady_clock::now();
#endif
        if (readingDepth)
        {
            auto depthPixels = readback_.TakeDepthPixels(processingDepthPixelCount_);
            if (!depthPixels || processingDepthPixelCount_ == 0)
            {
                reason_ = "Terrain float-depth readback completed without owned CPU pixels.";
                RequestRetirement();
                return;
            }
            processingDepthPixels_ = std::move(depthPixels);
        }
        else
        {
            auto colorPixels = readback_.TakePixels(processingPixelCount_);
            if (!colorPixels || processingPixelCount_ == 0)
            {
                reason_ = "Terrain HDR readback completed without owned CPU pixels.";
                RequestRetirement();
                return;
            }
            processingPixels_ = std::move(colorPixels);
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (!readingDepth)
        {
            LogReadbackTiming();
            pixCapture_.End(true);
        }
#endif
        const bool preserveGpuCompletionAcknowledgement = readingDepth ||
            !definition_.IsolateFloorBySceneDepth;
        if (!readback_.Reset(preserveGpuCompletionAcknowledgement))
        {
            reason_ = "Terrain render-target readback retirement was not acknowledged.";
            RequestRetirement();
            return;
        }
        if (readingDepth)
            CompleteDepthReadback();
        else if (definition_.IsolateFloorBySceneDepth)
            StartDepthReadback();
        else
            status_ = Status::Processing;
    }

    /** Logs successful same-view depth acquisition and marks both worker buffers ready. */
    void TerrainImageCapture::CompleteDepthReadback()
    {
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: terrain same-view depth readback completed source=%s width=%u height=%u "
                "renderDepthRangeCm=%.0f floorMinimumZ=%.2f floorMaximumZ=%.2f",
                definition_.Source.SourceId.c_str(), definition_.CaptureWidthPixels,
                definition_.CaptureHeightPixels,
                kDepthIsolationRenderingRangeCm, definition_.CaptureBounds.Minimum.Z,
                definition_.CaptureBounds.Maximum.Z);
        status_ = Status::Processing;
    }

    /** Reads float device depth after the final color submission's renderer fence completed. */
    void TerrainImageCapture::StartDepthReadback()
    {
        if (depthConversionReceipt_.load(std::memory_order_acquire) != 1)
        {
            reason_ = "Required same-submission terrain depth conversion is unavailable.";
            RequestRetirement();
            return;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        readbackStart_ = std::chrono::steady_clock::now();
#endif
        if (!readback_.Start(depthTarget_, definition_.CaptureWidthPixels,
            definition_.CaptureHeightPixels, true, false))
        {
            reason_ = "Native same-submission terrain depth readback could not start.";
            RequestRetirement();
            return;
        }
        status_ = Status::ReadingBackDepth;
    }

    /** Moves only fully retired CPU pixels to the TerrainService-owned worker handoff. */
    std::unique_ptr<std::uint16_t[]> TerrainImageCapture::TakeProcessingPixels(std::size_t& elementCount) noexcept
    {
        elementCount = 0;
        if (status_ != Status::Processing)
            return nullptr;
        elementCount = std::exchange(processingPixelCount_, 0);
        return std::move(processingPixels_);
    }

    /** Moves paired scene-depth samples only after both readbacks have completed and retired. */
    std::unique_ptr<float[]> TerrainImageCapture::TakeProcessingDepthPixels(
        std::size_t& pixelCount) noexcept
    {
        pixelCount = 0;
        if (status_ != Status::Processing || !definition_.IsolateFloorBySceneDepth)
            return nullptr;
        pixelCount = std::exchange(processingDepthPixelCount_, 0);
        return std::move(processingDepthPixels_);
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Logs native capture/readback intervals; CPU conversion now has independent worker timing. */
    void TerrainImageCapture::LogReadbackTiming() const
    {
        using Milliseconds = std::chrono::duration<double, std::milli>;
        const auto gpuCompletion = readback_.GetObservedGpuCompletion();
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: terrain capture timing source=%s gameThreadPreparationMs=%.2f initialSceneSubmitMs=%.2f "
                "warmUpElapsedMs=%.2f finalSceneSubmitMs=%.2f finalSubmitToReadbackMs=%.2f "
                "resourceCreationMs=%.2f "
                "gameThreadReadbackTargetAcquireMs=%.2f gameThreadCpuBufferAllocationMs=%.2f "
                "readbackCommandSubmitCallMs=%.2f gpuReadbackMs=%.2f readbackLockMs=%.2f rowCopyMs=%.2f "
                "readbackUnlockMs=%.2f nativeReadbackRetirementMs=%.2f retirementObservationMs=%.2f",
                definition_.Source.SourceId.c_str(),
                Milliseconds(preparationEnd_ - preparationStart_).count(),
                Milliseconds(initialSubmissionEnd_ - initialSubmissionStart_).count(),
                Milliseconds(finalSubmissionStart_ - initialSubmissionEnd_).count(),
                finalRendererSubmissionMs_,
                Milliseconds(readbackStart_ - finalSubmissionStart_).count(),
                resourceCreationMs_,
                readback_.GetTargetAcquireMs(),
                readback_.GetCpuBufferAllocationMs(),
                readback_.GetSubmissionCallMs(),
                Milliseconds(gpuCompletion - readbackStart_).count(),
                readback_.GetReadbackLockMs(),
                readback_.GetRowCopyMs(),
                readback_.GetReadbackUnlockMs(),
                readback_.GetNativeRetirementMs(),
                Milliseconds(readbackEnd_ - gpuCompletion).count());
    }

    /** Separates actual game-thread retirement and fence-call time from elapsed asynchronous retirement. */
    void TerrainImageCapture::LogRetirementTiming() const
    {
        if (auto* log = MiniMap::Services::TryLog())
            MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
                "MiniMap: terrain capture retirement source=%s gameThreadFencePollTotalMs=%.2f "
                "gameThreadFencePollMaxMs=%.2f gameThreadRetirementTotalMs=%.2f "
                "gameThreadRetirementMaxCallMs=%.2f",
                definition_.Source.SourceId.c_str(), gameThreadFencePollTotalMs_, gameThreadFencePollMaxMs_,
                gameThreadRetirementTotalMs_, gameThreadRetirementMaxMs_);
    }
#endif

    /** Withdraws output eligibility while retaining all scene resources and the borrowed-world obligation. */
    void TerrainImageCapture::RequestRetirement() noexcept
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        pixCapture_.End(false);
#endif
        readback_.Cancel();
        if (status_ != Status::Inactive && status_ != Status::Retired)
            status_ = Status::Retiring;
    }

    /** Retires capture work synchronously only from a safe game-thread lifecycle boundary. */
    bool TerrainImageCapture::RetireSynchronously()
    {
        if (status_ == Status::Inactive || status_ == Status::Retired)
            return true;
        if (advancing_ || !CanAdvance())
            return false;
        advancing_ = true;
        RequestRetirement();
        bool retired = false;
        try
        {
            if (!DrainCaptureRenderWork())
            {
                if (reason_.empty())
                    reason_ = "Synchronous terrain render/readback completion was not acknowledged.";
            }
            else if (!FinishSynchronousRetirement())
            {
                if (reason_.empty())
                    reason_ = "Synchronous terrain scene cleanup was not acknowledged.";
            }
            else
            {
                retired = true;
            }
        }
        catch (...)
        {
            reason_ = "Synchronous terrain capture retirement failed; native ownership remains retained.";
        }
        advancing_ = false;
        return retired && status_ == Status::Retired;
    }

    /** Drains the RHI submission and a real GPU readback fence before private scene teardown. */
    bool TerrainImageCapture::DrainCaptureRenderWork()
    {
        if (!native_.WaitFence())
            return false;
        if (sceneRenderAttempted_ && !readback_.HasGpuCompletionAcknowledgement() && readback_.IsRetired())
        {
            if (!readback_.Reset() || !readback_.Start(target_,
            definition_.CaptureWidthPixels, definition_.CaptureHeightPixels, false, true))
                return false;
        }
        readback_.RequestSynchronousRetirement();
        // Each pass submits or joins a callback and blocks on its ordered RHI fence; it never spins on readiness.
        while ((sceneRenderAttempted_ && !readback_.HasGpuCompletionAcknowledgement()) ||
            !readback_.IsRetired())
        {
            const auto status = readback_.Advance();
            if (status == TerrainImageReadback::Status::Failed && !readback_.IsRetired())
                return false;
            native_.BeginFence();
            if (!native_.WaitFence() || readback_.HasPendingCallbackOwner())
                return false;
            if (readback_.GetStatus() == TerrainImageReadback::Status::Failed &&
                readback_.IsRetired() && !readback_.HasGpuCompletionAcknowledgement())
                return false;
            if (readback_.GetStatus() == TerrainImageReadback::Status::Failed && !readback_.IsRetired())
                return false;
        }
        return readback_.Reset();
    }

    /** Uses the existing component cleanup operations and waits for their submitted RHI fence. */
    bool TerrainImageCapture::FinishSynchronousRetirement()
    {
        AdvanceRetirement();
        if (status_ == Status::Retired)
            return true;
        if (!cleanupSubmitted_ || !native_.WaitFence())
            return false;
        ReleaseResources();
        return status_ == Status::Retired;
    }

    /** Destroys capture-owned scene state once and retains its objects behind a second cleanup fence. */
    void TerrainImageCapture::AdvanceRetirement()
    {
        if (sceneRenderAttempted_ && !readback_.HasGpuCompletionAcknowledgement())
        {
            if (readback_.IsRetired())
            {
                if (!readback_.Reset() || !readback_.Start(target_,
                    definition_.CaptureWidthPixels, definition_.CaptureHeightPixels, false, true))
                    return;
            }
            readback_.RequestGpuCompletionRetirement();
            readback_.Advance();
            return;
        }
        readback_.Advance();
        if (!readback_.IsRetired())
            return;
        readback_.Reset();
        const auto* api = MiniMapNative::Get();
        if (cleanupSubmitted_)
        {
            ReleaseResources();
            return;
        }
        if (registered_)
        {
            api->player.unregisterComponent(component_);
            registered_ = false;
        }
        if (component_ && !componentDestroyed_)
        {
            api->player.destroyComponent(component_, false);
            componentDestroyed_ = true;
        }
        if (actor_ && !actorDestroyed_)
        {
            if (actorDestroyAttempted_)
                return;
            actorDestroyAttempted_ = true;
            actorDestroyed_ = api->world.destroyActor(reinterpret_cast<std::uintptr_t>(actor_), false, false);
            if (!actorDestroyed_)
            {
                reason_ = "Capture actor destruction failed; native ownership remains retained.";
                return;
            }
        }
        api->captureAdmission.sendEndOfFrame(world_);
        native_.BeginFence();
        cleanupSubmitted_ = true;
    }

    /** Releases only operation-owned roots; world residency and teardown remain with the session. */
    void TerrainImageCapture::ReleaseResources()
    {
        const auto* api = MiniMapNative::Get();
        if (viewState_)
            api->renderer.destroyViewState(std::exchange(viewState_, nullptr));
        if (depthTarget_)
            api->asset.releaseObject(depthTarget_);
        depthTarget_ = nullptr;
        if (target_)
            api->asset.releaseObject(target_);
        target_ = nullptr;
        if (component_)
            api->asset.releaseObject(component_);
        component_ = nullptr;
        if (actor_)
            api->asset.releaseObject(actor_);
        actor_ = nullptr;
        world_ = nullptr;
        status_ = Status::Retired;
    }

}
#endif
