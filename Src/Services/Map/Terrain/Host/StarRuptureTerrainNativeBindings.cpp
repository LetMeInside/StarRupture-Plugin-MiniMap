// Publishes the current StarRupture-backed Terrain host capabilities as neutral bindings.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/PrivateStreamingUEConfiguration.h>
#include "StarRuptureTerrainNativeBindings.h"
#include "StarRuptureTerrainHookBackend.h"
#include "StarRuptureTerrainPackageLoad.h"
#include "StarRuptureTerrainHandleAdapter.h"
#include "Services/Map/Terrain/Capture/LevelStreamingRequests.h"
#include "Native/RHITextureAcquisition.h"
#include "Services/Map/Native/StarRuptureNativeGpuReadbackBindings.h"
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>
#include <MiniMapLib/Services/Map/Native/UnrealTextureReferenceAdapter.h>
#include "Native/NativeApi.h"
#include "Services/Log.h"
#include "SDK/Engine_classes.hpp"
#include "SDK/Niagara_classes.hpp"
#include "Components/ActorComponent.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Misc/Timeout.h"
#include "RenderCommandFence.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "WorldPartition/WorldPartitionRuntimeCellInterface.h"
#include "WorldPartition/WorldPartitionRuntimeHash.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "UObject/UnrealType.h"
#include "Misc/ScopeExit.h"
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <string>
#include <utility>

static_assert(sizeof(::ULevel) == 1008);
static_assert(offsetof(::ULevel, OwningWorld) == 192);
static_assert(offsetof(::ULevel, Actors) == 160);
static_assert(sizeof(::UActorComponent) == 184);
static_assert(sizeof(::UObject) == 0x28 && alignof(::UObject) == 8);
static_assert(sizeof(::IWorldPartitionCell) == 8 && alignof(::IWorldPartitionCell) == 8);
static_assert(sizeof(::IWorldPartitionCookPackageObject) == 8 &&
    alignof(::IWorldPartitionCookPackageObject) == 8);
static_assert(sizeof(TObjectPtr<::UWorldPartitionRuntimeCellData>) == 8 &&
    alignof(TObjectPtr<::UWorldPartitionRuntimeCellData>) == 8);
static_assert(sizeof(::FName) == 8);
static_assert(sizeof(::EDataLayerRuntimeState) == sizeof(std::uint8_t));
static_assert(sizeof(::FWorldPartitionStreamingContext) == 24);
static_assert(alignof(::FWorldPartitionStreamingContext) == 8);
static_assert(sizeof(::FWorldPartitionStreamingQuerySource) == 0x108);
static_assert(UE_WITH_REMOTE_OBJECT_HANDLE == 0 && UE_ENABLE_ARRAY_SLACK_TRACKING == 0);
static_assert(sizeof(::UWorldPartitionStreamingSourceComponent) == 280);
static_assert(offsetof(::UWorldPartitionStreamingSourceComponent, TargetGrids) == 200);
static_assert(offsetof(::UWorldPartitionStreamingSourceComponent, Shapes) == 256);
static_assert(sizeof(::FStreamingSourceShape) == 72);
static_assert(UE_WITH_REMOTE_OBJECT_HANDLE == 0 && UE_ENABLE_ARRAY_SLACK_TRACKING == 0);
static_assert(WITH_EDITOR == 0 && DO_GUARD_SLOW == 0);

namespace MiniMapTerrainSource::Host
{
    /** Takes ownership of the native allocation returned by the generated SDK array wrapper. */
    DataLayerArrayOwner::DataLayerArrayOwner(void* allocation) noexcept
        : _allocation(allocation)
    {
    }

    /** Balances the SDK array allocation through the same native allocator used by the original owner. */
    DataLayerArrayOwner::~DataLayerArrayOwner()
    {
        MiniMapNative::Get()->texture.memoryFree(_allocation);
    }

    /** Borrows MiniMap's hook service and binds the existing package callback carrier factory. */
    MiniMapLib::Services::Map::Terrain::Native::TerrainBindings StarRuptureTerrainNativeBindings::Bind(
        MiniMap::Services::INativeHooks& hooks) noexcept
    {
        MiniMapLib::Services::Map::Terrain::Native::TerrainBindings bindings;
        bindings.Hooks = StarRuptureTerrainHookBackend::Bind(hooks);
        bindings.CreatePackageLoadRequest = &StarRuptureTerrainPackageLoad::Create;
        bindings.LogDiagnostic = &LogTerrainDiagnostic;
        bindings.WorldPartitions.Context = nullptr;
        bindings.WorldPartitions.Enumerate = &EnumerateWorldPartitions;
        bindings.WorldPartitions.IsInitialized = &IsPartitionInitialized;
        bindings.WorldPartitions.Uninitialize = &UninitializePartition;
        bindings.WorldPartitions.CanStream = &CanStream;
        bindings.WorldPartitions.IsStreamingEnabled = &IsPartitionStreamingEnabled;
        bindings.WorldPartitions.EnableServerStreaming = &EnablePartitionServerStreaming;
        bindings.WorldPartitions.EnableServerStreamingOut = &EnablePartitionServerStreamingOut;
        bindings.WorldPartitions.IsServerStreamingEnabled = &IsServerStreamingEnabled;
        bindings.WorldPartitions.IsServerStreamingOutEnabled = &IsServerStreamingOutEnabled;
        bindings.WorldPartitions.GetStreamingPolicy = &GetStreamingPolicy;
        bindings.WorldPartitions.GetDataLayerManager = &GetDataLayerManager;
        bindings.WorldPartitions.EnumerateDataLayers = &EnumerateDataLayers;
        bindings.WorldPartitions.ResolveDataLayer = &ResolveDataLayer;
        bindings.WorldPartitions.IsDataLayerInstanceManaged = &IsDataLayerInstanceManaged;
        bindings.WorldPartitions.IsPrivateRuntimeDataLayer = &IsPrivateRuntimeDataLayer;
        bindings.WorldPartitions.SetDataLayerRuntimeState = &SetDataLayerRuntimeState;
        bindings.WorldPartitions.GetDataLayerEffectiveRuntimeState = &GetDataLayerEffectiveRuntimeState;
        bindings.WorldPartitions.GetRuntimeHash = &GetPartitionRuntimeHash;
        bindings.WorldPartitions.GetExternalDataLayerManager = &GetExternalDataLayerManager;
        bindings.WorldPartitions.DisableStreamingSource = &DisableStreamingSource;
        bindings.WorldPartitions.UnregisterStreamingSource = &UnregisterStreamingSource;
        bindings.Objects.Context = nullptr;
        bindings.Objects.Retain = &RetainObject;
        bindings.Objects.Release = &ReleaseObject;
        bindings.Worlds.Context = nullptr;
        bindings.Worlds.IsGameWorld = &IsGameWorld;
        bindings.Worlds.IsPreviewWorld = &IsPreviewWorld;
        bindings.Worlds.GetPackageName = &GetPackageName;
        bindings.Worlds.FindWorldInPackage = &FindWorldInPackage;
        bindings.Worlds.GetOuter = &GetOuter;
        bindings.Worlds.HasNetworkDriver = &HasNetworkDriver;
        bindings.Worlds.HasDemoNetworkDriver = &HasDemoNetworkDriver;
        bindings.Worlds.HasOwningGameInstance = &HasOwningGameInstance;
        bindings.Worlds.GetPersistentLevel = &GetPersistentLevel;
        bindings.Worlds.GetLevelOwningWorld = &GetLevelOwningWorld;
        bindings.Worlds.GetWorldSettings = &GetWorldSettings;
        bindings.Worlds.GetWorldPartition = &GetWorldPartition;
        bindings.Worlds.GetWorldSubsystem = &GetWorldSubsystem;
        bindings.Worlds.GetStreamingLevelCount = &GetStreamingLevelCount;
        bindings.Worlds.GetConsiderationLevelCount = &GetConsiderationLevelCount;
        bindings.Worlds.EnumerateLevels = &EnumerateWorldLevels;
        bindings.Worlds.CleanupWorld = &CleanupPrivateWorld;
        bindings.Worlds.GetComponentOwner = &GetComponentOwner;
        bindings.Worlds.IsVisibilityPending = &IsVisibilityPending;
        bindings.Worlds.HasEndOfFrameUpdates = &HasEndOfFrameUpdates;
        bindings.Worlds.ForceUnload = &ForceUnload;
        bindings.Worlds.SendEndOfFrame = &SendEndOfFrame;
        bindings.Runtime.Context = nullptr;
        bindings.Runtime.IsGameThread = &IsGameThread;
        bindings.Runtime.GetExitPurgeState = &GetExitPurgeState;
        bindings.Runtime.GetNativeDependencyBlocker = &GetNativeDependencyBlocker;
        bindings.Runtime.IsGarbageCollectingAndLocking = &IsGarbageCollectingAndLocking;
        bindings.Runtime.IsIncrementalPurgePending = &IsIncrementalPurgePending;
        bindings.Runtime.IsIncrementalReachabilityPending = &IsIncrementalReachabilityPending;
        bindings.Runtime.IsCaptureAdmissionComplete = &IsCaptureAdmissionComplete;
        bindings.Runtime.IsGameThreadBindingAvailable = &IsGameThreadBindingAvailable;
        bindings.Runtime.IsGarbageCollectionBindingAvailable = &IsGarbageCollectionBindingAvailable;
        bindings.Runtime.IsIncrementalPurgeBindingAvailable = &IsIncrementalPurgeBindingAvailable;
        bindings.Runtime.IsIncrementalReachabilityBindingAvailable = &IsIncrementalReachabilityBindingAvailable;
        bindings.Admission.Context = const_cast<MiniMapNative::NativeApi*>(MiniMapNative::Get());
        bindings.Admission.GetHookTarget = &GetAdmissionHookTarget;

        bindings.Admission.HookEntry = AdmissionDetourEntry();
        bindings.Admission.InvokeOriginal = AdmissionOriginalInvoker();
        bindings.Admission.IsCurrent = &IsAdmissionCurrent;
        bindings.Admission.IsCurrentAndComplete = &IsAdmissionAvailable;
        bindings.Admission.WorldPartitionSubsystemClass =
            StarRuptureTerrainHandleAdapter::ToHandle(SDK::UWorldPartitionSubsystem::StaticClass());
        bindings.Admission.WorldPartitionHlodRuntimeSubsystemClass =
            StarRuptureTerrainHandleAdapter::ToHandle(SDK::UWorldPartitionHLODRuntimeSubsystem::StaticClass());
        bindings.Admission.WorldSubsystemClass =
            StarRuptureTerrainHandleAdapter::ToHandle(SDK::UWorldSubsystem::StaticClass());
        bindings.Admission.GetClass = &GetObjectClass;
        bindings.Admission.GetClassDefaultObject = &GetClassDefaultObject;
        bindings.Admission.IsClassDefaultObject = &IsClassDefaultObject;
        bindings.Admission.IsA = &IsA;
        bindings.Readback.Context = const_cast<MiniMapNative::NativeApi*>(MiniMapNative::Get());
        bindings.Readback.IsAvailable = &AreReadbackBindingsAvailable;
        bindings.Readback.GetTargetResource = &GetReadbackTargetResource;
        bindings.Readback.Texture.Context = bindings.Readback.Context;
        bindings.Readback.Texture.Acquire =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::AcquireRenderThreadTexture;
        bindings.Readback.Texture.Release =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::ReleaseRenderThreadTexture;
        bindings.Readback.GpuReadback = MiniMapNative::Host::StarRuptureNativeGpuReadbackBindings::Create(
            bindings.Readback.Context);
        const auto* nativeApi = MiniMapNative::Get();
        bindings.PrivateWorld.Context = const_cast<MiniMapNative::NativeApi*>(nativeApi);
        bindings.PrivateWorld.GetNativeContext = &GetCurrentWorldNativeContext;
        bindings.PrivateWorld.InitializeWorld = &InitializePrivateWorld;
        bindings.PrivateWorld.UpdateWorldComponents = &UpdatePrivateWorldComponents;
        bindings.PrivateWorld.ResolveActorClass = &ResolveActorClass;
        bindings.PrivateWorld.ResolveSceneComponentClass = &ResolveSceneComponentClass;
        bindings.PrivateWorld.ResolveRenderTargetClass = &ResolveRenderTargetClass;
        bindings.PrivateWorld.ResolveStreamingSourceComponentClass = &ResolveStreamingSourceComponentClass;
        bindings.PrivateWorld.ResolveWorldClass = &ResolveWorldClass;
        bindings.PrivateWorld.ResolveWorldPartitionHlodRuntimeSubsystemClass =
            &ResolveWorldPartitionHlodRuntimeSubsystemClass;
        bindings.PrivateWorld.HasClassFullName = &HasClassFullName;
        bindings.PrivateWorld.BeginDeferredActorSpawn = &BeginDeferredActorSpawn;
        bindings.PrivateWorld.FinishActorSpawning = &FinishActorSpawning;
        bindings.PrivateWorld.SpawnObject = &SpawnObject;
        bindings.PrivateWorld.GetActorRootComponent = &GetActorRootComponent;
        bindings.PrivateWorld.SetActorRootComponent = &SetActorRootComponent;
        bindings.PrivateWorld.SetSceneComponentWorldPosition = &SetSceneComponentWorldPosition;
        bindings.PrivateWorld.IsSceneComponentAtWorldPosition = &IsSceneComponentAtWorldPosition;
        bindings.PrivateWorld.RegisterComponent = &RegisterComponent;
        bindings.PrivateWorld.CaptureBindingsAvailable = &CaptureBindingsAvailable;
        bindings.PrivateWorld.AdvancePartition = &AdvancePrivateWorldPartition;
        bindings.PrivateWorld.AdvanceLevels = &AdvancePrivateWorldLevels;
        bindings.PrivateWorld.FlushVisibility = &FlushPrivateWorldVisibility;
        bindings.PrivateWorld.ReadBasicLevelState = &ReadPrivateWorldLevelState;
        bindings.PrivateWorld.RouteActorInitialization = &RoutePrivateWorldActorInitialization;
        bindings.PrivateWorld.IsWorldTearingDown = &IsPrivateWorldTearingDown;
        bindings.PrivateWorld.ReadBasicComponentState = &ReadPrivateWorldComponentState;
        bindings.PrivateWorld.GetOuter = bindings.Worlds.GetOuter;
        bindings.PrivateWorld.GetLevelOwningWorld = bindings.Worlds.GetLevelOwningWorld;
        bindings.PrivateWorld.GetComponentOwner = &GetNativeComponentOwner;
        bindings.PrivateWorld.IsActorInitialized = &IsNativeActorInitialized;
        bindings.PrivateWorld.HasComponentBeenInitialized = &HasNativeComponentBeenInitialized;
        bindings.PrivateWorld.IsTemplateOrArchetype = &IsNativeTemplateOrArchetype;
        bindings.PrivateWorld.EnumerateLevelActors = &EnumeratePrivateWorldActors;
        bindings.PrivateWorld.EnumerateActorComponents = &EnumeratePrivateActorComponents;
        bindings.PrivateWorld.QueryRuntimeCellCandidates = &QueryRuntimeCellCandidates;
        bindings.PrivateWorld.GetRuntimeCellEffectiveState = &GetRuntimeCellEffectiveState;
        bindings.PrivateWorld.IsHlodEnabled = &IsRuntimeHlodEnabled;
        bindings.PrivateWorld.IsRuntimeCellHlod = &IsRuntimeCellHlod;
        bindings.PrivateWorld.ReadRuntimeCellBounds = &ReadRuntimeCellBounds;
        bindings.PrivateWorld.EnumerateRuntimeCellFields = &EnumerateRuntimeCellFields;
        bindings.PrivateWorld.ReadRuntimeCellPropertyFacts = &ReadRuntimeCellPropertyFacts;
        bindings.PrivateWorld.GetRuntimeCellPropertyObject = &GetRuntimeCellPropertyObject;
        bindings.PrivateWorld.GetRuntimeCellPackageName = &GetRuntimeCellPackageName;
        bindings.PrivateWorld.GetStreamingLevelPackageName = &GetPackageNameToLoad;
        bindings.PrivateWorld.SetObjectFlags = &SetObjectFlags;
        bindings.PrivateWorld.SetRenderTargetProperties = &SetRenderTargetProperties;
        bindings.PrivateWorld.InitializeRenderTarget = &InitializeRenderTarget;
        bindings.PrivateWorld.SetCaptureComponentTransform = &SetCaptureComponentTransform;
        bindings.PrivateWorld.UnregisterComponent = &UnregisterCaptureComponent;
        bindings.PrivateWorld.DestroyComponent = &DestroyCaptureComponent;
        bindings.PrivateWorld.DestroyActor = &DestroyCaptureActor;
        bindings.PrivateWorld.SetStreamingSourceEnabled = &SetStreamingSourceEnabled;
        bindings.PrivateWorld.SetStreamingSourceActivatedTarget = &SetStreamingSourceActivatedTarget;
        bindings.PrivateWorld.SetStreamingSourceIncludeBehavior = &SetStreamingSourceIncludeBehavior;
        bindings.PrivateWorld.ReplaceStreamingSourceTargetGrids = &ReplaceStreamingSourceTargetGrids;
        bindings.PrivateWorld.ReplaceStreamingSourceShape = &ReplaceStreamingSourceShape;
        bindings.PrivateWorld.EnableStreamingSource = &EnableStreamingSource;
        bindings.PrivateWorld.IsStreamingSourceEnabled = &IsStreamingSourceEnabled;
        bindings.PrivateWorld.IsStreamingSourceComplete = &IsStreamingSourceComplete;
        bindings.PrivateWorld.SourceConstructionAvailable = &SourceConstructionAvailable;
        bindings.PrivateWorld.ResolveNiagaraComponentClass = &ResolveNiagaraComponentClass;
        bindings.PrivateWorld.ResolveDirectionalLightClass = &ResolveDirectionalLightClass;
        bindings.PrivateWorld.IsA = &IsTerrainComponentA;
        bindings.PrivateWorld.IsAtmosphericSun = &IsAtmosphericSun;
        bindings.PrivateWorld.GetDirectionalLightIntensity = &GetDirectionalLightIntensity;
        bindings.PrivateWorld.IsDirectionalLightVisible = &IsDirectionalLightVisible;
        bindings.PrivateWorld.SetDirectionalLightVisibility = &SetDirectionalLightVisibility;
        bindings.PrivateWorld.SetDirectionalLightIntensity = &SetDirectionalLightIntensity;
        bindings.PrivateWorld.FormatDirectionalDiagnostic = &FormatDirectionalDiagnostic;
        bindings.PrivateWorld.IsNiagaraComponentActive = &IsNiagaraComponentActive;
        bindings.PrivateWorld.GetNiagaraComponentAsset = &GetNiagaraComponentAsset;
        bindings.PrivateWorld.AdvanceNiagaraComponent = &AdvanceNiagaraComponent;
        bindings.PrivateWorld.HasNiagaraSystemScripts = &HasNiagaraSystemScripts;
        bindings.PrivateWorld.GetNiagaraEmitterCount = &GetNiagaraEmitterCount;
        bindings.PrivateWorld.ReadNiagaraEmitterHandle = &ReadNiagaraEmitterHandle;
        bindings.PrivateWorld.GetNiagaraVersionDataCount = &GetNiagaraVersionDataCount;
        bindings.PrivateWorld.ReadNiagaraVersionData = &ReadNiagaraVersionData;
        bindings.PrivateWorld.ReadNiagaraTickSettings = &ReadNiagaraTickSettings;
        if (nativeApi)
        {
            const auto& admission = nativeApi->captureAdmission;
            bindings.PrivateWorld.ConstructFence = &ConstructPrivateWorldFence;
            bindings.PrivateWorld.DestroyFence = &DestroyPrivateWorldFence;
            bindings.PrivateWorld.BeginFence = &BeginPrivateWorldFence;
            bindings.PrivateWorld.PollFence = &PollPrivateWorldFence;
            bindings.PrivateWorld.WaitFence = &WaitPrivateWorldFence;
        }
        bindings.Names.Context = nullptr;
        bindings.Names.CanResolve = &CanResolveNames;
        bindings.Names.Intern = &InternName;
        bindings.Names.Format = &FormatName;
        bindings.Names.CreateGuidWords = &CreateGuidWords;
        bindings.WorldStreaming.Context = nullptr;
        bindings.WorldStreaming.CanObserve = &CanObserveStreamingWorld;
        bindings.WorldStreaming.Enumerate = &EnumerateStreamingLevels;
        bindings.LevelStreaming.Context = nullptr;
        bindings.LevelStreaming.Observe = &ObserveLevelStreaming;
        bindings.LevelStreaming.GetOuterWorld = &GetStreamingOuterWorld;
        bindings.LevelStreaming.GetLoadedLevel = &GetLoadedLevel;
        bindings.LevelStreaming.GetPendingUnloadLevel = &GetPendingUnloadLevel;
        bindings.LevelStreaming.GetLevelOwningWorld = &GetLevelOwningWorld;
        bindings.LevelStreaming.GetPackageNameToLoad = &GetPackageNameToLoad;
        bindings.LevelStreaming.IsLoaded = &IsStreamingLevelLoaded;
        bindings.LevelStreaming.IsVisible = &IsStreamingLevelVisible;
        bindings.LevelStreaming.IsStreamingStatePending = &IsStreamingStatePending;
        bindings.LevelStreaming.RequestUnload = &RequestLevelUnload;
        bindings.LevelStreaming.BeginRequestWait = &BeginLevelRequestWait;
        bindings.LevelStreaming.CanFlushRequests = &CanFlushLevelRequests;
        bindings.LevelStreaming.FlushRequest = &FlushLevelRequest;
        return bindings;
    }

    /** Supplies only the existing host log callback for rejections before hook-backed admission. */
    MiniMapLib::Services::Map::Terrain::Native::TerrainBindings
        StarRuptureTerrainNativeBindings::DiagnosticBindings() noexcept
    {
        MiniMapLib::Services::Map::Terrain::Native::TerrainBindings bindings;
        bindings.LogDiagnostic = &LogTerrainDiagnostic;
        return bindings;
    }

    /** Preserves terrain diagnostic severity through MiniMap's existing logger. */
    void StarRuptureTerrainNativeBindings::LogTerrainDiagnostic(
        void*, MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity severity, const char* message)
    {
        if (auto* log = MiniMap::Services::TryLog())
            MiniMapLib::Services::Logf(*log,
                severity == MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity::Error
                    ? MiniMapLib::Services::Level::Error
                    : severity == MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity::Warning
                        ? MiniMapLib::Services::Level::Warn
                        : MiniMapLib::Services::Level::Info,
                "%s", message);
    }

    /** Retains the profiling logger's original Info/Warning callback contract. */
    void StarRuptureTerrainNativeBindings::LogPrivateStreamingDiagnostic(
        void* context, bool warning, const char* message)
    {
        LogTerrainDiagnostic(context, warning
            ? MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity::Warning
            : MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity::Info, message);
    }

    /** Resolves the current admission fingerprint at the original session-submission point. */
    std::uintptr_t StarRuptureTerrainNativeBindings::GetAdmissionHookTarget(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->captureAdmission.shouldCreateSubsystem
            ? reinterpret_cast<std::uintptr_t>(api->captureAdmission.shouldCreateSubsystem) : 0;
    }
    /** Returns the SDK-signature detour entry while keeping its body at the MiniMap boundary. */
    void* StarRuptureTerrainNativeBindings::AdmissionDetourEntry() noexcept
    {
        return reinterpret_cast<void*>(&ShouldCreateSubsystem);
    }

    /** Resolves the generated actor class used by the existing deferred spawn operation. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveActorClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(SDK::AActor::StaticClass());
    }

    /** Resolves the generated scene component class used by the private actor root. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveSceneComponentClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(SDK::USceneComponent::StaticClass());
    }

    /** Resolves the generated color and depth render-target class. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveRenderTargetClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(SDK::UTextureRenderTarget2D::StaticClass());
    }

    /** Resolves the generated world-partition streaming source component class. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveStreamingSourceComponentClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(
            SDK::UWorldPartitionStreamingSourceComponent::StaticClass());
    }

    /** Resolves the generated UWorld class for copied residency identity checks. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveWorldClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(SDK::UWorld::StaticClass());
    }

    /** Resolves the generated HLOD runtime subsystem class after world initialization. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveWorldPartitionHlodRuntimeSubsystemClass(void*)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(
            SDK::UWorldPartitionHLODRuntimeSubsystem::StaticClass());
    }

    /** Preserves the existing generated SDK full-class-name comparison. */
    bool StarRuptureTerrainNativeBindings::HasClassFullName(void*,
        MiniMapLib::Services::Map::Terrain::Native::ClassHandle nativeClass, const char* fullName)
    {
        auto* sdkClass = StarRuptureTerrainHandleAdapter::ToSdk(nativeClass);
        return sdkClass && sdkClass->GetFullName() == fullName;
    }

    /** Invokes deferred actor creation with the original identity transform and spawn arguments. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::BeginDeferredActorSpawn(void*,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle actorClass)
    {
        SDK::FTransform identity{};
        identity.Rotation.W = 1;
        identity.Scale3D = SDK::FVector(1, 1, 1);
        auto* actor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
            StarRuptureTerrainHandleAdapter::ToSdk(world),
            StarRuptureTerrainHandleAdapter::ToSdk(actorClass), identity,
            SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
            SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
        return StarRuptureTerrainHandleAdapter::ToHandle(static_cast<SDK::UObject*>(actor));
    }

    /** Finishes deferred actor spawning with the original identity transform and scale method. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::FinishActorSpawning(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor)
    {
        SDK::FTransform identity{};
        identity.Rotation.W = 1;
        identity.Scale3D = SDK::FVector(1, 1, 1);
        auto* sdkActor = static_cast<SDK::AActor*>(StarRuptureTerrainHandleAdapter::ToSdk(actor));
        auto* result = SDK::UGameplayStatics::FinishSpawningActor(
            sdkActor, identity, SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
        return StarRuptureTerrainHandleAdapter::ToHandle(static_cast<SDK::UObject*>(result));
    }

    /** Spawns one SDK object through MiniMap's existing NativeApi function pointer. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::SpawnObject(void*,
        MiniMapLib::Services::Map::Terrain::Native::ClassHandle nativeClass,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase outer)
    {
        const auto* api = MiniMapNative::Get();
        SDK::TSubclassOf<SDK::UObject> objectClass(StarRuptureTerrainHandleAdapter::ToSdk(nativeClass));
        auto* object = api->asset.spawnObject(&objectClass, StarRuptureTerrainHandleAdapter::ToSdk(outer));
        return StarRuptureTerrainHandleAdapter::ToHandle(object);
    }

    /** Reads the generated actor root component property without retaining its object. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetActorRootComponent(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor)
    {
        auto* sdkActor = static_cast<SDK::AActor*>(
            StarRuptureTerrainHandleAdapter::ToSdk(actor));
        return StarRuptureTerrainHandleAdapter::ToHandle(
            static_cast<SDK::UObject*>(sdkActor->RootComponent));
    }

    /** Assigns the generated actor root component property. */
    void StarRuptureTerrainNativeBindings::SetActorRootComponent(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase rootComponent)
    {
        auto* sdkActor = static_cast<SDK::AActor*>(StarRuptureTerrainHandleAdapter::ToSdk(actor));
        sdkActor->RootComponent = static_cast<SDK::USceneComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(rootComponent));
    }

    /** Applies the original identity-orientation, unit-scale root placement at the requested position. */
    void StarRuptureTerrainNativeBindings::SetSceneComponentWorldPosition(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        const std::array<double, 3>& position)
    {
        SDK::FTransform placement{};
        placement.Rotation.W = 1;
        placement.Scale3D = SDK::FVector(1, 1, 1);
        placement.Translation = SDK::FVector(position[0], position[1], position[2]);
        auto* sdkComponent = static_cast<SDK::USceneComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(component));
        sdkComponent->K2_SetWorldTransform(placement, false, nullptr, true);
    }

    /** Compares the component's generated SDK world location with the same requested position. */
    bool StarRuptureTerrainNativeBindings::IsSceneComponentAtWorldPosition(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        const std::array<double, 3>& position)
    {
        const SDK::FVector expected(position[0], position[1], position[2]);
        auto* sdkComponent = static_cast<SDK::USceneComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(component));
        return sdkComponent->K2_GetComponentLocation() == expected;
    }

    /** Calls the existing native component-registration binding with the original null context. */
    void StarRuptureTerrainNativeBindings::RegisterComponent(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        MiniMapNative::Get()->player.registerComponent(
            static_cast<SDK::UActorComponent*>(StarRuptureTerrainHandleAdapter::ToSdk(component)),
            StarRuptureTerrainHandleAdapter::ToSdk(world), nullptr);
    }

    /** Checks the original capture setup, retirement, fence and renderer native entries. */
    bool StarRuptureTerrainNativeBindings::CaptureBindingsAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->asset.spawnObject && api->asset.setObjectFlags && api->asset.retainObject &&
            api->asset.releaseObject && api->player.registerComponent && api->player.unregisterComponent &&
            api->player.destroyComponent && api->world.destroyActor && api->texture.initRenderTarget &&
            api->texture.getRenderTargetResource && api->asset.memoryMalloc &&
            api->texture.renderFenceConstruct && api->texture.renderFenceBegin &&
            api->texture.renderFencePoll && api->texture.renderFenceDestroy &&
            api->captureAdmission.updatePartition && api->captureAdmission.updateLevels &&
            api->captureAdmission.flushVisibility && api->captureAdmission.routeActorInitialize &&
            api->captureAdmission.waitRenderFence;
    }

    /** Converts UWorldPartitionSubsystem to the resolved secondary-interface receiver before invocation. */
    void StarRuptureTerrainNativeBindings::AdvancePrivateWorldPartition(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle subsystem)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        auto* nativeSubsystem = static_cast<::UWorldPartitionSubsystem*>(subsystem.GetOpaque());
        auto* streamingInterface = static_cast<::IStreamingWorldSubsystemInterface*>(nativeSubsystem);
        api->captureAdmission.updatePartition(streamingInterface);
    }

    /** Constructs the genuine unset timeout and calls the resolved native UWorld overload. */
    void StarRuptureTerrainNativeBindings::AdvancePrivateWorldLevels(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        static_assert(sizeof(TOptional<const UE::FTimeout>) == 24);
        using NativeUpdate = void(::UWorld*, const TOptional<const UE::FTimeout>&);
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        const auto update = reinterpret_cast<NativeUpdate*>(api->captureAdmission.updateLevels);
        const TOptional<const UE::FTimeout> timeout;
        update(static_cast<::UWorld*>(world.GetOpaque()), timeout);
    }

    /** Translates the neutral visibility flush request to the native enum overload. */
    void StarRuptureTerrainNativeBindings::FlushPrivateWorldVisibility(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        using NativeFlush = void(::UWorld*, EFlushLevelStreamingType);
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        const auto flush = reinterpret_cast<NativeFlush*>(api->captureAdmission.flushVisibility);
        flush(static_cast<::UWorld*>(world.GetOpaque()), EFlushLevelStreamingType::Visibility);
    }

    /** Copies native level bits and the inline actor-routing completion observation. */
    bool StarRuptureTerrainNativeBindings::ReadPrivateWorldLevelState(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
        bool includeReadinessState, bool includeActorInitializationState,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::BasicLevelState& state)
    {
        const auto* nativeLevel = static_cast<const ::ULevel*>(level.GetOpaque());
        if (!nativeLevel)
            return false;
        if (includeReadinessState)
        {
            state.ComponentsRegistered = nativeLevel->bAreComponentsCurrentlyRegistered != 0;
            state.Visible = nativeLevel->bIsVisible != 0;
        }
        if (includeActorInitializationState)
            state.ActorInitializationComplete = nativeLevel->IsFinishedRouteActorInitialization();
        return true;
    }

    /** Invokes unrestricted native actor routing with the established zero actor limit. */
    void StarRuptureTerrainNativeBindings::RoutePrivateWorldActorInitialization(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        auto* nativeLevel = reinterpret_cast<SDK::ULevel*>(level.GetOpaque());
        api->captureAdmission.routeActorInitialize(nativeLevel, 0);
    }

    /** Reads the native teardown state used to gate component creation. */
    bool StarRuptureTerrainNativeBindings::IsPrivateWorldTearingDown(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* nativeWorld = static_cast<const ::UWorld*>(world.GetOpaque());
        return !nativeWorld || nativeWorld->bIsTearingDown != 0;
    }

    /** Copies native component registration and render-state predicates. */
    bool StarRuptureTerrainNativeBindings::ReadPrivateWorldComponentState(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        bool includeRenderState, bool renderStateWhenUnregistered,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::BasicComponentState& state)
    {
        const auto* nativeComponent = static_cast<const ::UActorComponent*>(component.GetOpaque());
        if (!nativeComponent)
            return false;
        state.Registered = nativeComponent->IsRegistered();
        if (includeRenderState && (renderStateWhenUnregistered || state.Registered))
            state.RenderStateCreated = nativeComponent->IsRenderStateCreated();
        return true;
    }

    /** Calls UActorComponent::GetOwner with the original UE inline implementation. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetNativeComponentOwner(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        const auto* nativeComponent = static_cast<const ::UActorComponent*>(component.GetOpaque());
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
            nativeComponent->GetOwner());
    }

    /** Calls AActor::IsActorInitialized with the original native inline method. */
    bool StarRuptureTerrainNativeBindings::IsNativeActorInitialized(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor)
    {
        const auto* nativeActor = static_cast<const ::AActor*>(actor.GetOpaque());
        return nativeActor->IsActorInitialized();
    }

    /** Calls UActorComponent::HasBeenInitialized with the original native inline method. */
    bool StarRuptureTerrainNativeBindings::HasNativeComponentBeenInitialized(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        const auto* nativeComponent = static_cast<const ::UActorComponent*>(component.GetOpaque());
        return nativeComponent->HasBeenInitialized();
    }

    /** Checks the exact Unreal class-default-object and archetype flag combination. */
    bool StarRuptureTerrainNativeBindings::IsNativeTemplateOrArchetype(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        const auto* nativeObject = static_cast<const ::UObject*>(object.GetOpaque());
        return nativeObject->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject);
    }

    /** Visits ULevel::Actors in native order using borrowed object identities. */
    bool StarRuptureTerrainNativeBindings::EnumeratePrivateWorldActors(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::ActorVisitor visitor,
        void* visitorContext)
    {
        const auto* nativeLevel = static_cast<const ::ULevel*>(level.GetOpaque());
        if (!nativeLevel || !visitor)
            return false;
        for (const auto& actorReference : nativeLevel->Actors)
        {
            const auto* nativeActor = actorReference.Get();
            if (!visitor(visitorContext,
                MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
                    const_cast<::AActor*>(nativeActor))))
                return false;
        }
        return true;
    }

    /** Visits AActor::GetComponents() in the native TSet iteration order. */
    bool StarRuptureTerrainNativeBindings::EnumeratePrivateActorComponents(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::ComponentVisitor visitor,
        void* visitorContext)
    {
        const auto* nativeActor = static_cast<const ::AActor*>(actor.GetOpaque());
        if (!nativeActor || !visitor)
            return false;
        for (::UActorComponent* nativeComponent : const_cast<::AActor*>(nativeActor)->GetComponents())
        {
            if (!visitor(visitorContext,
                MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(nativeComponent)))
                return false;
        }
        return true;
    }

    /** Preserves the original 0x40 object-flag operation. */
    void StarRuptureTerrainNativeBindings::SetObjectFlags(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object, std::uint32_t flags)
    {
        MiniMapNative::Get()->asset.setObjectFlags(
            StarRuptureTerrainHandleAdapter::ToSdk(object), flags);
    }

    /** Writes the existing render-target properties and clear color through generated SDK fields. */
    void StarRuptureTerrainNativeBindings::SetRenderTargetProperties(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target, bool autoGenerateMips,
        bool supportsUav, float targetGamma, const std::array<float, 4>& clearColor)
    {
        auto* renderTarget = static_cast<SDK::UTextureRenderTarget2D*>(
            StarRuptureTerrainHandleAdapter::ToSdk(target));
        renderTarget->bAutoGenerateMips = autoGenerateMips;
        renderTarget->bSupportsUAV = supportsUav;
        renderTarget->TargetGamma = targetGamma;
        renderTarget->ClearColor = SDK::FLinearColor(
            clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    }

    /** Invokes the existing native render-target initializer with its original force-linear argument. */
    void StarRuptureTerrainNativeBindings::InitializeRenderTarget(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target, std::uint32_t width,
        std::uint32_t height, MiniMapLib::Services::Map::Terrain::Native::TerrainRenderTargetFormat format,
        bool forceLinearGamma)
    {
        const auto pixelFormat = format == MiniMapLib::Services::Map::Terrain::Native::TerrainRenderTargetFormat::FloatRgba
            ? SDK::EPixelFormat::PF_FloatRGBA : SDK::EPixelFormat::PF_R32_FLOAT;
        MiniMapNative::Get()->texture.initRenderTarget(
            static_cast<SDK::UTextureRenderTarget2D*>(StarRuptureTerrainHandleAdapter::ToSdk(target)),
            width, height,
            static_cast<std::uint8_t>(pixelFormat), forceLinearGamma);
    }

    /** Preserves the existing downward capture transform and setter arguments. */
    void StarRuptureTerrainNativeBindings::SetCaptureComponentTransform(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        const std::array<double, 3>& position)
    {
        auto* sceneComponent = static_cast<SDK::USceneComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(component));
        sceneComponent->K2_SetWorldLocationAndRotation(
            SDK::FVector(position[0], position[1], position[2]),
            SDK::FRotator(-90, -90, 0), false, nullptr, true);
    }

    /** Unregisters the capture component through the original native entry. */
    void StarRuptureTerrainNativeBindings::UnregisterCaptureComponent(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        MiniMapNative::Get()->player.unregisterComponent(
            static_cast<SDK::UActorComponent*>(StarRuptureTerrainHandleAdapter::ToSdk(component)));
    }

    /** Destroys the component with the original false promotion argument. */
    void StarRuptureTerrainNativeBindings::DestroyCaptureComponent(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component, bool promoteChildren)
    {
        MiniMapNative::Get()->player.destroyComponent(
            static_cast<SDK::UActorComponent*>(StarRuptureTerrainHandleAdapter::ToSdk(component)),
            promoteChildren);
    }

    /** Preserves the original actor-destruction flags and pointer-sized native identity argument. */
    bool StarRuptureTerrainNativeBindings::DestroyCaptureActor(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor, bool shouldModifyLevel,
        bool shouldDestroyComponents)
    {
        return MiniMapNative::Get()->world.destroyActor(
            reinterpret_cast<std::uintptr_t>(StarRuptureTerrainHandleAdapter::ToSdk(actor)),
            shouldModifyLevel, shouldDestroyComponents);
    }

    /** Sets the generated streaming-source enabled field to the requested authored value. */
    void StarRuptureTerrainNativeBindings::SetStreamingSourceEnabled(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source, bool enabled)
    {
        auto* sdkSource = static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source));
        sdkSource->bStreamingSourceEnabled = enabled;
    }

    /** Sets the same Activated streaming-source target state. */
    void StarRuptureTerrainNativeBindings::SetStreamingSourceActivatedTarget(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        auto* sdkSource = static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source));
        sdkSource->TargetState = SDK::EStreamingSourceTargetState::Activated;
    }

    /** Sets the same Include streaming-source target behavior. */
    void StarRuptureTerrainNativeBindings::SetStreamingSourceIncludeBehavior(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        auto* sdkSource = static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source));
        sdkSource->TargetBehavior = SDK::EStreamingSourceTargetBehavior::Include;
    }

    /** Replaces native target grids in the supplied order using Unreal FName construction and TArray allocation. */
    void StarRuptureTerrainNativeBindings::ReplaceStreamingSourceTargetGrids(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source,
        const MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity* targetGrids,
        std::size_t targetGridCount)
    {
        auto* nativeSource = static_cast<::UWorldPartitionStreamingSourceComponent*>(source.GetOpaque());
        nativeSource->TargetGrids.Reset();
        for (std::size_t index = 0; index < targetGridCount; ++index)
        {
            const auto& grid = targetGrids[index];
            nativeSource->TargetGrids.Add(::FName::CreateFromDisplayId(
                ::FNameEntryId::FromUnstableInt(grid.ComparisonIndex), grid.Number));
        }
    }

    /** Resets native shapes and appends one default-constructed shape with the supplied portable settings. */
    void StarRuptureTerrainNativeBindings::ReplaceStreamingSourceShape(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source,
        bool useGridLoadingRange, float radius)
    {
        auto* nativeSource = static_cast<::UWorldPartitionStreamingSourceComponent*>(source.GetOpaque());
        nativeSource->Shapes.Reset();
        ::FStreamingSourceShape shape;
        shape.bUseGridLoadingRange = useGridLoadingRange;
        shape.Radius = radius;
        nativeSource->Shapes.Add(shape);
    }

    /** Invokes the existing SDK streaming-source enable method. */
    void StarRuptureTerrainNativeBindings::EnableStreamingSource(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source))->EnableStreamingSource();
    }

    /** Reads the existing SDK streaming-source enabled observation. */
    bool StarRuptureTerrainNativeBindings::IsStreamingSourceEnabled(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        return static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source))->IsStreamingSourceEnabled();
    }

    /** Reads native completion for the retained streaming-source component. */
    bool StarRuptureTerrainNativeBindings::IsStreamingSourceComplete(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        return static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source))->IsStreamingCompleted();
    }

    /** Creates native context/query storage and delegates each borrowed candidate back to shared policy. */
    bool StarRuptureTerrainNativeBindings::QueryRuntimeCellCandidates(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
        const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
        void* visitorContext, std::size_t& candidateCount)
    {
        auto* nativeApi = static_cast<MiniMapNative::NativeApi*>(context);
        if (!nativeApi || !world || !streamingPolicy || !visitor)
            return false;
        const auto& admission = nativeApi->captureAdmission;
        if (!admission.worldPartitionQuery || !admission.querySourceConstructor ||
            !admission.querySourceDestructor || !admission.createStreamingContext ||
            !admission.runtimeCellDataOffset || !admission.isHLODEnabled || !admission.effectiveCellState)
            return false;
        alignas(::FWorldPartitionStreamingContext)
            std::byte contextStorage[sizeof(::FWorldPartitionStreamingContext)]{};
        using CreateContext = ::FWorldPartitionStreamingContext*(__fastcall*)(
            ::FWorldPartitionStreamingContext*, const ::UWorld*);
        const auto createContext = reinterpret_cast<CreateContext>(admission.createStreamingContext);
        const auto* streamingContext = createContext(
            reinterpret_cast<::FWorldPartitionStreamingContext*>(contextStorage),
            static_cast<const ::UWorld*>(world.GetOpaque()));
        if (!streamingContext || !streamingContext->IsValid())
            return false;
        return BuildAndRunRuntimeCellQuery(context, streamingPolicy, query, streamingContext,
            visitor, visitorContext, candidateCount);
    }

    /** Owns the query-source constructor/destructor pair around native configuration and hash enumeration. */
    bool StarRuptureTerrainNativeBindings::BuildAndRunRuntimeCellQuery(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
        const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query,
        const void* streamingContext,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
        void* visitorContext, std::size_t& candidateCount)
    {
        const auto* nativeApi = static_cast<const MiniMapNative::NativeApi*>(context);
        const auto& admission = nativeApi->captureAdmission;
        TArray<::FWorldPartitionStreamingQuerySource> querySources;
        const int32 querySourceIndex = querySources.AddUninitialized(1);
        auto* querySource = &querySources[querySourceIndex];
        using QuerySourceConstructor = void*(void*);
        using QuerySourceDestructor = void(void*);
        const auto constructQuerySource =
            reinterpret_cast<QuerySourceConstructor*>(admission.querySourceConstructor);
        const auto destroyQuerySource =
            reinterpret_cast<QuerySourceDestructor*>(admission.querySourceDestructor);
        void* constructedQuerySource = constructQuerySource(querySource);
        ON_SCOPE_EXIT
        {
            destroyQuerySource(querySource);
            querySources.SetNumUnsafeInternal(0);
        };
        if (constructedQuerySource != querySource)
        {
            return false;
        }
        ConfigureRuntimeCellQuerySource(querySource, query);
        const auto* nativeStreamingContext =
            static_cast<const ::FWorldPartitionStreamingContext*>(streamingContext);
        return RunRuntimeCellQuery(context, streamingPolicy, &querySources,
            const_cast<::FWorldPartitionStreamingContext*>(nativeStreamingContext),
            visitor, visitorContext, candidateCount);
    }

    /** Configures the native query source without applying candidate eligibility or selection policy. */
    void StarRuptureTerrainNativeBindings::ConfigureRuntimeCellQuerySource(void* querySource,
        const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query)
    {
        auto& nativeQuery = *static_cast<::FWorldPartitionStreamingQuerySource*>(querySource);
        nativeQuery.Location = FVector(query.SourcePosition[0], query.SourcePosition[1], query.SourcePosition[2]);
        nativeQuery.Radius = query.Radius;
        nativeQuery.bUseGridLoadingRange = false;
        nativeQuery.bDataLayersOnly = false;
        nativeQuery.bSpatialQuery = true;
        nativeQuery.TargetBehavior = ::EStreamingSourceTargetBehavior::Include;
        for (std::size_t index = 0; index < query.TargetGridCount; ++index)
        {
            const auto& grid = query.TargetGrids[index];
            nativeQuery.TargetGrids.Add(::FName::CreateFromDisplayId(
                ::FNameEntryId::FromUnstableInt(grid.ComparisonIndex), grid.Number));
        }
        for (std::size_t index = 0; index < query.DataLayerCount; ++index)
        {
            const auto& layer = query.DataLayers[index];
            nativeQuery.DataLayers.Add(::FName::CreateFromDisplayId(
                ::FNameEntryId::FromUnstableInt(layer.ComparisonIndex), layer.Number));
        }
        ::FStreamingSourceShape shape;
        shape.bUseGridLoadingRange = false;
        shape.Radius = query.Radius;
        nativeQuery.Shapes.Add(shape);
    }

    /** Calls the matched policy query and visits its native result array before that array is destroyed. */
    bool StarRuptureTerrainNativeBindings::RunRuntimeCellQuery(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
        void* querySource, void* streamingContext,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
        void* visitorContext, std::size_t& candidateCount)
    {
        const auto* nativeApi = static_cast<const MiniMapNative::NativeApi*>(context);
        using Query = bool(__fastcall*)(const ::UWorldPartitionStreamingPolicy*,
            const TArray<::FWorldPartitionStreamingQuerySource>&, TArray<const ::IWorldPartitionCell*>&);
        const auto queryFunction = reinterpret_cast<Query>(nativeApi->captureAdmission.worldPartitionQuery);
        TArray<const ::IWorldPartitionCell*> candidates;
        if (!queryFunction(static_cast<const ::UWorldPartitionStreamingPolicy*>(streamingPolicy.GetOpaque()),
                *static_cast<const TArray<::FWorldPartitionStreamingQuerySource>*>(querySource), candidates))
            return false;
        candidateCount = static_cast<std::size_t>(candidates.Num());
        for (const ::IWorldPartitionCell* candidate : candidates)
        {
            if (!candidate || !visitor(visitorContext,
                    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
                        const_cast<::IWorldPartitionCell*>(candidate)), streamingContext))
                return false;
        }
        return true;
    }

    /** Reads effective state through the existing native function signature and translates only its enum value. */
    MiniMapLib::Services::Map::Terrain::Native::RuntimeCellEffectiveState
        StarRuptureTerrainNativeBindings::GetRuntimeCellEffectiveState(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell, void* streamingContext)
    {
        const auto* nativeApi = static_cast<const MiniMapNative::NativeApi*>(context);
        using EffectiveState = ::EDataLayerRuntimeState(__fastcall*)(
            const ::UWorldPartitionRuntimeCell*, const ::FWorldPartitionStreamingContext&);
        const auto effectiveState = reinterpret_cast<EffectiveState>(
            nativeApi->captureAdmission.effectiveCellState);
        const auto* interfaceCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const auto* nativeCell = static_cast<const ::UWorldPartitionRuntimeCell*>(interfaceCell);
        const auto& nativeContext = *static_cast<const ::FWorldPartitionStreamingContext*>(streamingContext);
        const auto state = effectiveState(nativeCell, nativeContext);
        if (state == ::EDataLayerRuntimeState::Activated)
            return MiniMapLib::Services::Map::Terrain::Native::RuntimeCellEffectiveState::Activated;
        if (state > ::EDataLayerRuntimeState::Activated)
            return MiniMapLib::Services::Map::Terrain::Native::RuntimeCellEffectiveState::Invalid;
        return MiniMapLib::Services::Map::Terrain::Native::RuntimeCellEffectiveState::NotActivated;
    }

    /** Reads the existing resolved native HLOD-enabled operation. */
    bool StarRuptureTerrainNativeBindings::IsRuntimeHlodEnabled(void* context)
    {
        const auto* nativeApi = static_cast<const MiniMapNative::NativeApi*>(context);
        using HLODEnabled = bool();
        return reinterpret_cast<HLODEnabled*>(nativeApi->captureAdmission.isHLODEnabled)();
    }

    /** Reads the runtime cell's source-declared HLOD flag through its UE inline accessor. */
    bool StarRuptureTerrainNativeBindings::IsRuntimeCellHlod(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell)
    {
        const auto* interfaceCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const auto* nativeCell = static_cast<const ::UWorldPartitionRuntimeCell*>(interfaceCell);
        return nativeCell->GetIsHLOD();
    }

    /** Copies actual runtime-cell streaming bounds while keeping the fingerprinted field displacement host-side. */
    bool StarRuptureTerrainNativeBindings::ReadRuntimeCellBounds(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell,
        MiniMapLib::Services::Map::Terrain::Native::RuntimeCellBounds& bounds)
    {
        bounds = {};
        const auto* nativeApi = static_cast<const MiniMapNative::NativeApi*>(context);
        const auto offset = nativeApi->captureAdmission.runtimeCellDataOffset;
        if (!offset || !cell)
            return false;
        const auto* interfaceCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const auto* nativeCell = static_cast<const ::UWorldPartitionRuntimeCell*>(interfaceCell);
        const auto* dataField = reinterpret_cast<const TObjectPtr<::UWorldPartitionRuntimeCellData>*>(
            reinterpret_cast<const std::byte*>(nativeCell) + offset);
        const auto* cellData = dataField->Get();
        if (!cellData)
            return false;
        const ::FBox nativeBounds = cellData->GetStreamingBounds();
        bounds.Valid = nativeBounds.IsValid != 0;
        bounds.Minimum = {nativeBounds.Min.X, nativeBounds.Min.Y, nativeBounds.Min.Z};
        bounds.Maximum = {nativeBounds.Max.X, nativeBounds.Max.Y, nativeBounds.Max.Z};
        return true;
    }

    /** Visits native fields in the exact class and linked-property order used by the original reflection walk. */
    bool StarRuptureTerrainNativeBindings::EnumerateRuntimeCellFields(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell,
        MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellFieldVisitor visitor,
        void* visitorContext)
    {
        if (!cell || !visitor)
            return false;
        const auto* interfaceCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const auto* nativeCell = static_cast<const ::UWorldPartitionRuntimeCell*>(interfaceCell);
        for (const ::UStruct* currentType = nativeCell->GetClass(); currentType;
            currentType = currentType->GetSuperStruct())
        {
            for (::FField* field = currentType->ChildProperties; field; field = field->Next)
            {
                const ::FName fieldName = field->NamePrivate;
                const auto comparisonIndex = fieldName.GetComparisonIndex().ToUnstableInt();
                const auto number = fieldName.GetNumber();
                MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity name;
                if (comparisonIndex <= static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)()) &&
                    number >= 0)
                    name = {static_cast<std::int32_t>(comparisonIndex), static_cast<std::uint32_t>(number)};
                if (!visitor(visitorContext, name, field))
                    return false;
            }
        }
        return true;
    }

    /** Copies object-property layout and type identity facts without deciding whether the property is acceptable. */
    bool StarRuptureTerrainNativeBindings::ReadRuntimeCellPropertyFacts(void*, void* field,
        MiniMapLib::Services::Map::Terrain::Native::RuntimeCellPropertyFacts& facts)
    {
        facts = {};
        if (!field)
            return false;
        auto* objectProperty = ::CastField<::FObjectPropertyBase>(static_cast<::FField*>(field));
        if (!objectProperty)
            return true;
        facts.IsObjectProperty = true;
        facts.ArrayDimension = objectProperty->ArrayDim;
        facts.ElementSize = static_cast<std::size_t>(objectProperty->GetElementSize());
        facts.Property = objectProperty;
        if (!objectProperty->PropertyClass)
            return true;
        facts.PropertyClass = MiniMapLib::Services::Map::Terrain::Native::ClassHandle::FromOpaque(
            objectProperty->PropertyClass);
        const ::FName propertyClassName = objectProperty->PropertyClass->GetFName();
        const auto comparisonIndex = propertyClassName.GetComparisonIndex().ToUnstableInt();
        const auto number = propertyClassName.GetNumber();
        if (comparisonIndex <= static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)()) &&
            number >= 0)
            facts.PropertyClassName = {static_cast<std::int32_t>(comparisonIndex),
                static_cast<std::uint32_t>(number)};
        return true;
    }

    /** Reads one property value after MiniMapLib has accepted its reflected property facts. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetRuntimeCellPropertyObject(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell, void* property)
    {
        const auto* interfaceCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const auto* nativeCell = static_cast<const ::UWorldPartitionRuntimeCell*>(interfaceCell);
        const auto* objectProperty = static_cast<const ::FObjectPropertyBase*>(property);
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
            objectProperty->GetObjectPropertyValue_InContainer(nativeCell));
    }

    /** Copies the native cell interface package identity without string conversion. */
    MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity
        StarRuptureTerrainNativeBindings::GetRuntimeCellPackageName(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell)
    {
        const auto* nativeCell = static_cast<const ::IWorldPartitionCell*>(cell.GetOpaque());
        const ::FName packageName = nativeCell->GetLevelPackageName();
        const auto comparisonIndex = packageName.GetComparisonIndex().ToUnstableInt();
        const auto number = packageName.GetNumber();
        if (comparisonIndex > static_cast<std::uint32_t>((std::numeric_limits<std::int32_t>::max)()) ||
            number < 0)
            return {};
        return {static_cast<std::int32_t>(comparisonIndex), static_cast<std::uint32_t>(number)};
    }

    /** Checks the original required NativeApi construction, retention and registration operations. */
    bool StarRuptureTerrainNativeBindings::SourceConstructionAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->asset.spawnObject && api->asset.retainObject &&
            api->player.registerComponent && api->player.unregisterComponent;
    }

    /** Returns the SDK Niagara class identity used by the UE-owned level traversal. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveNiagaraComponentClass(void*)
    {
        static const auto* niagaraComponentClass = SDK::UNiagaraComponent::StaticClass();
        return MiniMapLib::Services::Map::Terrain::Native::ClassHandle::FromOpaque(
            const_cast<SDK::UClass*>(niagaraComponentClass));
    }

    /** Returns the SDK directional-light class identity used by private sun discovery. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle
        StarRuptureTerrainNativeBindings::ResolveDirectionalLightClass(void*)
    {
        static const auto* directionalLightClass = SDK::UDirectionalLightComponent::StaticClass();
        return MiniMapLib::Services::Map::Terrain::Native::ClassHandle::FromOpaque(
            const_cast<SDK::UClass*>(directionalLightClass));
    }

    /** Evaluates SDK IsA using borrowed object and class identities. */
    bool StarRuptureTerrainNativeBindings::IsTerrainComponentA(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object,
        MiniMapLib::Services::Map::Terrain::Native::ClassHandle baseClass)
    {
        auto* nativeObject = static_cast<SDK::UObject*>(object.GetOpaque());
        auto* nativeClass = StarRuptureTerrainHandleAdapter::ToSdk(baseClass);
        return nativeObject && nativeClass && nativeObject->IsA(nativeClass);
    }

    /** Reads the generated SDK atmosphere-sun selector fields. */
    bool StarRuptureTerrainNativeBindings::IsAtmosphericSun(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light)
    {
        const auto* nativeLight =
            static_cast<const SDK::UDirectionalLightComponent*>(light.GetOpaque());
        return nativeLight && nativeLight->bAtmosphereSunLight &&
            nativeLight->AtmosphereSunLightIndex == 0;
    }

    /** Reads the generated SDK directional-light intensity property. */
    float StarRuptureTerrainNativeBindings::GetDirectionalLightIntensity(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light)
    {
        return static_cast<SDK::UDirectionalLightComponent*>(light.GetOpaque())->Intensity;
    }

    /** Reads the generated SDK directional-light visibility property. */
    bool StarRuptureTerrainNativeBindings::IsDirectionalLightVisible(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light)
    {
        return static_cast<SDK::UDirectionalLightComponent*>(light.GetOpaque())->bVisible;
    }

    /** Calls the generated SDK visibility setter with the supplied propagation argument. */
    void StarRuptureTerrainNativeBindings::SetDirectionalLightVisibility(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light, bool visible, bool propagateToChildren)
    {
        static_cast<SDK::UDirectionalLightComponent*>(light.GetOpaque())->SetVisibility(
            visible, propagateToChildren);
    }

    /** Calls the generated SDK intensity setter. */
    void StarRuptureTerrainNativeBindings::SetDirectionalLightIntensity(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light, float intensity)
    {
        static_cast<SDK::UDirectionalLightComponent*>(light.GetOpaque())->SetIntensity(intensity);
    }

    /** Preserves the existing development diagnostic fields and ordering at the SDK boundary. */
    bool StarRuptureTerrainNativeBindings::FormatDirectionalDiagnostic(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        bool exclusivelyPrivate, bool registered, bool renderState, std::string& detail)
    {
        if (!world || !level || !actor || !component)
            return false;
        AppendDirectionalDiagnosticIdentity(detail, world, level, actor, component,
            exclusivelyPrivate, registered, renderState);
        AppendDirectionalDiagnosticPhotometricProperties(detail, component);
        AppendDirectionalDiagnosticShadowProperties(detail, component);
        return true;
    }

    /** Reads whether one borrowed generated SDK Niagara component is active. */
    bool StarRuptureTerrainNativeBindings::IsNiagaraComponentActive(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        auto* nativeComponent = static_cast<SDK::UNiagaraComponent*>(component.GetOpaque());
        return nativeComponent->IsActive();
    }

    /** Copies the borrowed SDK asset identity from one generated Niagara component. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetNiagaraComponentAsset(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        const auto* nativeComponent =
            static_cast<const SDK::UNiagaraComponent*>(component.GetOpaque());
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(nativeComponent->Asset);
    }

    /** Invokes the existing SDK Niagara simulation method with its original arguments. */
    void StarRuptureTerrainNativeBindings::AdvanceNiagaraComponent(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        std::int32_t stepCount, float tickDeltaSeconds)
    {
        auto* nativeComponent = static_cast<SDK::UNiagaraComponent*>(component.GetOpaque());
        nativeComponent->AdvanceSimulation(stepCount, tickDeltaSeconds);
    }

    /** Reads the system spawn and update script pointers without retaining them. */
    bool StarRuptureTerrainNativeBindings::HasNiagaraSystemScripts(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset)
    {
        const auto* nativeAsset = static_cast<const SDK::UNiagaraSystem*>(asset.GetOpaque());
        return nativeAsset && nativeAsset->SystemSpawnScript && nativeAsset->SystemUpdateScript;
    }

    /** Returns the current number of generated SDK emitter handles in one system. */
    std::uint32_t StarRuptureTerrainNativeBindings::GetNiagaraEmitterCount(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset)
    {
        const auto* nativeAsset = static_cast<const SDK::UNiagaraSystem*>(asset.GetOpaque());
        return nativeAsset ? static_cast<std::uint32_t>(nativeAsset->EmitterHandles.Num()) : 0;
    }

    /** Copies one emitter's borrowed identity, selected GUID, enabled state and mode. */
    bool StarRuptureTerrainNativeBindings::ReadNiagaraEmitterHandle(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset, std::uint32_t index,
        MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterHandleFacts& facts)
    {
        const auto* nativeAsset = static_cast<const SDK::UNiagaraSystem*>(asset.GetOpaque());
        if (!nativeAsset || index >= static_cast<std::uint32_t>(nativeAsset->EmitterHandles.Num()))
            return false;
        const auto& handle = nativeAsset->EmitterHandles[static_cast<std::int32_t>(index)];
        const auto& selectedVersion = handle.VersionedInstance.Version;
        facts.Emitter = MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
            handle.VersionedInstance.Emitter);
        facts.SelectedVersion = {
            static_cast<std::uint32_t>(selectedVersion.A),
            static_cast<std::uint32_t>(selectedVersion.B),
            static_cast<std::uint32_t>(selectedVersion.C),
            static_cast<std::uint32_t>(selectedVersion.D)};
        facts.Enabled = handle.bIsEnabled;
        if (handle.EmitterMode == SDK::ENiagaraEmitterMode::Standard)
            facts.Mode = MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterMode::Standard;
        else if (handle.EmitterMode == SDK::ENiagaraEmitterMode::Stateless)
            facts.Mode = MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterMode::Stateless;
        else
            facts.Mode = MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterMode::Other;
        return true;
    }

    /** Returns the current generated version-data count for one borrowed emitter. */
    std::uint32_t StarRuptureTerrainNativeBindings::GetNiagaraVersionDataCount(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase emitter)
    {
        const auto* nativeEmitter = static_cast<const SDK::UNiagaraEmitter*>(emitter.GetOpaque());
        return nativeEmitter ? static_cast<std::uint32_t>(nativeEmitter->VersionData.Num()) : 0;
    }

    /** Copies one version GUID, script readiness and simulation target into SDK-neutral facts. */
    bool StarRuptureTerrainNativeBindings::ReadNiagaraVersionData(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase emitter, std::uint32_t index,
        MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterVersionFacts& facts)
    {
        const auto* nativeEmitter = static_cast<const SDK::UNiagaraEmitter*>(emitter.GetOpaque());
        if (!nativeEmitter || index >= static_cast<std::uint32_t>(nativeEmitter->VersionData.Num()))
            return false;
        const auto& data = nativeEmitter->VersionData[static_cast<std::int32_t>(index)];
        const auto& version = data.Version.VersionGuid;
        facts.Version = {
            static_cast<std::uint32_t>(version.A),
            static_cast<std::uint32_t>(version.B),
            static_cast<std::uint32_t>(version.C),
            static_cast<std::uint32_t>(version.D)};
        facts.HasSpawnScript = data.SpawnScriptProps.Script != nullptr;
        facts.HasUpdateScript = data.UpdateScriptProps.Script != nullptr;
        if (data.SimTarget == SDK::ENiagaraSimTarget::CPUSim)
            facts.Target = MiniMapLib::Services::Map::Terrain::Native::NiagaraSimulationTarget::Cpu;
        else if (data.SimTarget == SDK::ENiagaraSimTarget::GPUComputeSim)
            facts.Target = MiniMapLib::Services::Map::Terrain::Native::NiagaraSimulationTarget::Gpu;
        else
            facts.Target = MiniMapLib::Services::Map::Terrain::Native::NiagaraSimulationTarget::Other;
        return true;
    }

    /** Copies authored fixed-tick fields while leaving variable-tick fallback to MiniMapLib. */
    void StarRuptureTerrainNativeBindings::ReadNiagaraTickSettings(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset,
        MiniMapLib::Services::Map::Terrain::Native::NiagaraTickSettings& settings)
    {
        const auto* nativeAsset = static_cast<const SDK::UNiagaraSystem*>(asset.GetOpaque());
        settings.UsesFixedTickDelta = nativeAsset->bFixedTickDelta;
        settings.FixedTickDeltaSeconds = nativeAsset->FixedTickDeltaTime;
    }

    /** Formats the same SDK object paths and copied native ownership values as the original session method. */
    void StarRuptureTerrainNativeBindings::AppendDirectionalDiagnosticIdentity(std::string& detail,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
        bool exclusivelyPrivate, bool registered, bool renderState)
    {
        const auto* nativeWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        const auto* nativeLevel = static_cast<const SDK::ULevel*>(level.GetOpaque());
        const auto* nativeActor = static_cast<const SDK::AActor*>(actor.GetOpaque());
        const auto* nativeComponent = static_cast<const SDK::UActorComponent*>(component.GetOpaque());
        const auto* light = static_cast<const SDK::UDirectionalLightComponent*>(nativeComponent);
        detail = "MiniMap: private terrain directional light world=" + nativeWorld->GetFullName();
        detail += " worldId=" + std::to_string(reinterpret_cast<std::uintptr_t>(nativeWorld));
        detail += " worldPackage=" + (nativeWorld->Outer ? nativeWorld->Outer->GetFullName() : std::string("<none>"));
        detail += " level=" + nativeLevel->GetName();
        detail += " levelPath=" + nativeLevel->GetFullName();
        detail += " levelPackage=" + (nativeLevel->Outer ? nativeLevel->Outer->GetFullName() : std::string("<none>"));
        detail += " actor=" + nativeActor->GetName();
        detail += " actorClass=" + nativeActor->Class->GetFullName();
        detail += " actorPath=" + nativeActor->GetFullName();
        detail += " component=" + nativeComponent->GetName();
        detail += " componentClass=" + nativeComponent->Class->GetFullName();
        detail += " componentPath=" + nativeComponent->GetFullName();
        detail += " privateWorldOwned=" + std::to_string(exclusivelyPrivate);
        detail += " visible=" + std::to_string(light->bVisible);
        detail += " registered=" + std::to_string(registered);
        detail += " renderState=" + std::to_string(renderState);
    }

    /** Copies the original transform, photometric, temperature, unit, and mobility diagnostic fields. */
    void StarRuptureTerrainNativeBindings::AppendDirectionalDiagnosticPhotometricProperties(
        std::string& detail, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        const auto* light = static_cast<const SDK::UDirectionalLightComponent*>(component.GetOpaque());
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
        detail += " intensityUnits=lux";
        detail += " color=" + std::to_string(light->LightColor.R) + "," +
            std::to_string(light->LightColor.G) + "," + std::to_string(light->LightColor.B) + "," +
            std::to_string(light->LightColor.A);
        detail += " temperatureEnabled=" + std::to_string(light->bUseTemperature);
        detail += " temperature=" + std::to_string(light->Temperature);
        const char* mobility = "unknown";
        switch (light->Mobility)
        {
        case SDK::EComponentMobility::Static:
            mobility = "static";
            break;
        case SDK::EComponentMobility::Stationary:
            mobility = "stationary";
            break;
        case SDK::EComponentMobility::Movable:
            mobility = "movable";
            break;
        case SDK::EComponentMobility::EComponentMobility_MAX:
            mobility = "unknown";
            break;
        }
        detail += " mobility=" + std::string(mobility);
    }

    /** Copies the original shadow, lighting-channel, and atmosphere diagnostic fields. */
    void StarRuptureTerrainNativeBindings::AppendDirectionalDiagnosticShadowProperties(
        std::string& detail, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        const auto* light = static_cast<const SDK::UDirectionalLightComponent*>(component.GetOpaque());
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
    /** Constructs native-sized fence storage using the host's resolved Unreal constructor. */
    void StarRuptureTerrainNativeBindings::ConstructPrivateWorldFence(void* context, void* storage)
    {
        static_assert(sizeof(::FRenderCommandFence) == 8 && alignof(::FRenderCommandFence) == 8);
        static_assert(sizeof(::FRenderCommandFence) <= 32);
        static_assert(alignof(::FRenderCommandFence) <= alignof(std::max_align_t));
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceConstruct(storage);
    }

    /** Destroys one completed native fence through the matching resolved Unreal destructor. */
    void StarRuptureTerrainNativeBindings::DestroyPrivateWorldFence(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceDestroy(storage);
    }

    /** Begins native cleanup retirement at the verified RHI-thread synchronization depth. */
    void StarRuptureTerrainNativeBindings::BeginPrivateWorldFence(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceBegin(storage,
            static_cast<std::int32_t>(::FRenderCommandFence::ESyncDepth::RHIThread));
    }

    /** Polls the existing native fence without introducing a wait or alternate completion test. */
    bool StarRuptureTerrainNativeBindings::PollPrivateWorldFence(void* context, const void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.renderFencePoll(storage);
    }

    /** Uses the existing explicit-shutdown wait binding with its original flush argument. */
    void StarRuptureTerrainNativeBindings::WaitPrivateWorldFence(
        void* context, const void* storage, bool flush)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->captureAdmission.waitRenderFence(storage, flush);
    }

    /** Returns the current NativeApi used by the original world initialization sequence. */
    void* StarRuptureTerrainNativeBindings::GetCurrentWorldNativeContext(void*)
    {
        return const_cast<MiniMapNative::NativeApi*>(MiniMapNative::Get());
    }

    /** Invokes native world initialization with the original SDK world and flags. */
    void StarRuptureTerrainNativeBindings::InitializePrivateWorld(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, std::uint32_t flags)
    {
        auto* api = static_cast<MiniMapNative::NativeApi*>(context);
        MiniMapNative::WorldInitializationValues values;
        values.Flags = flags;
        api->world.initWorld(reinterpret_cast<std::uintptr_t>(world.GetOpaque()), values);
    }

    /** Updates components using the original false/false/null arguments. */
    void StarRuptureTerrainNativeBindings::UpdatePrivateWorldComponents(void* context,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
        bool updateAllComponents, bool prioritize, void* view)
    {
        auto* api = static_cast<MiniMapNative::NativeApi*>(context);
        api->world.updateWorldComponents(reinterpret_cast<std::uintptr_t>(world.GetOpaque()),
            updateAllComponents, prioritize, view);
    }

    /** Returns the opaque-call adapter for the validated generated-SDK continuation. */
    MiniMapLib::Services::Map::Terrain::Native::SubsystemAdmissionOriginal
        StarRuptureTerrainNativeBindings::AdmissionOriginalInvoker() noexcept
    {
        return &InvokeAdmissionOriginal;
    }

    /** Converts SDK detour arguments before entering the SDK-independent admission dispatcher. */
    bool StarRuptureTerrainNativeBindings::ShouldCreateSubsystem(
        const SDK::UWorldSubsystem* subsystemDefault, SDK::UObject* outer)
    {
        return MiniMapLib::Services::Map::Terrain::Native::TerrainAdmissionDispatcher::Dispatch(
            StarRuptureTerrainHandleAdapter::ToHandle(subsystemDefault),
            StarRuptureTerrainHandleAdapter::ToHandle(outer));
    }

    /** Invokes the validated original with its exact generated-SDK parameter types. */
    bool StarRuptureTerrainNativeBindings::InvokeAdmissionOriginal(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase subsystemDefault,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase outer)
    {
        auto* original = reinterpret_cast<MiniMapNative::CaptureAdmissionApi::ShouldCreateSubsystem*>(context);
        return (*original)(StarRuptureTerrainHandleAdapter::ToSdkWorldSubsystem(subsystemDefault),
            StarRuptureTerrainHandleAdapter::ToSdk(outer));
    }

    /** Confirms the same NativeApi instance still owns every required admission fingerprint. */
    bool StarRuptureTerrainNativeBindings::IsAdmissionCurrent(void* context)
    {
        const auto* api = MiniMapNative::Get();
        return api && api == context;
    }

    /** Confirms the same NativeApi instance still owns every required admission fingerprint. */
    bool StarRuptureTerrainNativeBindings::IsAdmissionAvailable(void* context)
    {
        const auto* api = MiniMapNative::Get();
        return IsAdmissionCurrent(context) && api->captureAdmission.IsComplete();
    }

    /** Reads one SDK UObject's reflected class identity. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle StarRuptureTerrainNativeBindings::GetObjectClass(
        void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        auto* sdkObject = StarRuptureTerrainHandleAdapter::ToSdk(object);
        return StarRuptureTerrainHandleAdapter::ToHandle(sdkObject->Class);
    }

    /** Reads the reflected class default object without taking an additional native reference. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetClassDefaultObject(void*,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle subsystemClass)
    {
        auto* sdkClass = StarRuptureTerrainHandleAdapter::ToSdk(subsystemClass);
        return StarRuptureTerrainHandleAdapter::ToHandle(sdkClass->ClassDefaultObject);
    }

    /** Checks the generated SDK class-default-object flag on a borrowed object. */
    bool StarRuptureTerrainNativeBindings::IsClassDefaultObject(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        const auto* sdkObject = StarRuptureTerrainHandleAdapter::ToSdk(object);
        return (sdkObject->Flags & SDK::EObjectFlags::ClassDefaultObject);
    }

    /** Uses the generated SDK IsA implementation for the supplied reflected base class. */
    bool StarRuptureTerrainNativeBindings::IsA(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object,
        MiniMapLib::Services::Map::Terrain::Native::ClassHandle baseClass)
    {
        const auto* sdkObject = StarRuptureTerrainHandleAdapter::ToSdk(object);
        auto* sdkBaseClass = StarRuptureTerrainHandleAdapter::ToSdk(baseClass);
        return sdkObject->IsA(sdkBaseClass);
    }

    /** Keeps readback admission tied to the same published NativeApi and mandatory fingerprints. */
    bool StarRuptureTerrainNativeBindings::AreReadbackBindingsAvailable(void* context)
    {
        const auto* api = MiniMapNative::Get();
        return api && api == context && api->texture.submitRenderCommand && api->texture.readbackConstruct &&
            api->texture.readbackDestroy && api->texture.readbackCopy && api->texture.readbackLock &&
            api->texture.readbackUnlock && api->texture.transitionResources && api->asset.memoryMalloc &&
            api->texture.memoryFree;
    }

    /** Borrows the SDK target resource only through MiniMap's existing game-thread adapter. */
    void* StarRuptureTerrainNativeBindings::GetReadbackTargetResource(void* context,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target)
    {
        if (!AreReadbackBindingsAvailable(context))
            return nullptr;
        auto* renderTarget = reinterpret_cast<SDK::UTextureRenderTarget2D*>(target.GetOpaque());
        return MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetResourceOnGameThread(renderTarget);
    }

    /** Reads the immediate outer of a borrowed SDK UObject. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::GetOuter(
        void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        const auto* sdkObject = StarRuptureTerrainHandleAdapter::ToSdk(object);
        return StarRuptureTerrainHandleAdapter::ToHandle(sdkObject->Outer);
    }

    /** Checks the generated network-driver field used by the private-world admission guard. */
    bool StarRuptureTerrainNativeBindings::HasNetworkDriver(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkWorld != nullptr && sdkWorld->NetDriver != nullptr;
    }

    /** Checks the generated demo-network-driver field used by the private-world admission guard. */
    bool StarRuptureTerrainNativeBindings::HasDemoNetworkDriver(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkWorld != nullptr && sdkWorld->DemoNetDriver != nullptr;
    }

    /** Checks the generated owning-game-instance field used by private-world validation. */
    bool StarRuptureTerrainNativeBindings::HasOwningGameInstance(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkWorld != nullptr && sdkWorld->OwningGameInstance != nullptr;
    }

    /** Reads the world's persistent level as a borrowed opaque object. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetPersistentLevel(
            void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return StarRuptureTerrainHandleAdapter::ToHandle(
            static_cast<SDK::UObject*>(sdkWorld->PersistentLevel));
    }

    /** Reads a level's existing WorldSettings field without retaining it. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetWorldSettings(
            void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* sdkLevel = static_cast<SDK::ULevel*>(StarRuptureTerrainHandleAdapter::ToSdk(level));
        return StarRuptureTerrainHandleAdapter::ToHandle(
            static_cast<SDK::UObject*>(sdkLevel->WorldSettings));
    }

    /** Reads the world partition pointer already exposed by generated world settings. */
    MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle
        StarRuptureTerrainNativeBindings::GetWorldPartition(
            void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase settings)
    {
        auto* sdkSettings = static_cast<SDK::AWorldSettings*>(StarRuptureTerrainHandleAdapter::ToSdk(settings));
        return StarRuptureTerrainHandleAdapter::ToHandle(sdkSettings->WorldPartition);
    }

    /** Queries the existing subsystem library with the supplied generated SDK class. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetWorldSubsystem(
            void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle subsystemClass)
    {
        auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        auto* sdkClass = StarRuptureTerrainHandleAdapter::ToSdk(subsystemClass);
        auto* subsystem = SDK::USubsystemBlueprintLibrary::GetWorldSubsystem(sdkWorld, sdkClass);
        return StarRuptureTerrainHandleAdapter::ToHandle(static_cast<SDK::UObject*>(subsystem));
    }

    /** Returns the count from the world's existing registered streaming-level array. */
    std::int32_t StarRuptureTerrainNativeBindings::GetStreamingLevelCount(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkWorld->StreamingLevels.Num();
    }

    /** Returns the count from the world's existing streaming consideration array. */
    std::int32_t StarRuptureTerrainNativeBindings::GetConsiderationLevelCount(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkWorld->StreamingLevelsToConsider.StreamingLevels.Num();
    }

    /** Enumerates every current world level in the generated array's original order. */
    bool StarRuptureTerrainNativeBindings::EnumerateWorldLevels(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
        MiniMapLib::Services::Map::Terrain::Native::WorldAccess::LevelVisitor visitor, void* visitorContext)
    {
        const auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        if (!sdkWorld || !visitor)
            return false;
        for (auto* level : sdkWorld->Levels)
        {
            if (!visitor(visitorContext,
                    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(level)))
                return false;
        }
        return true;
    }

    /** Reads the owner of a borrowed generated actor component through its common base class. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetComponentOwner(
            void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component)
    {
        auto* sdkComponent = static_cast<SDK::UActorComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(component));
        return StarRuptureTerrainHandleAdapter::ToHandle(
            static_cast<SDK::UObject*>(sdkComponent->GetOwner()));
    }

    /** Reads the partition's existing runtime-hash pointer without retaining it. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::GetPartitionRuntimeHash(
        void*, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        const auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        return StarRuptureTerrainHandleAdapter::ToHandle(
            static_cast<SDK::UObject*>(sdkPartition->RuntimeHash));
    }
    /** Reads the world partition's existing streaming policy pointer. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetStreamingPolicy(
            void*, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        const auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(sdkPartition->StreamingPolicy);
    }

    /** Reads the world partition's existing Data Layer manager pointer. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetDataLayerManager(
            void*, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        const auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(sdkPartition->DataLayerManager);
    }

    /** Copies native Data Layer names while the paired host owner holds the SDK array allocation. */
    bool StarRuptureTerrainNativeBindings::EnumerateDataLayers(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
        std::vector<MiniMapLib::Services::Map::Terrain::Native::NativeDataLayerIdentity>& layers)
    {
        auto* sdkManager = static_cast<SDK::UDataLayerManager*>(
            StarRuptureTerrainHandleAdapter::ToSdk(manager));
        if (!sdkManager)
            return false;
        const auto sdkLayers = sdkManager->GetDataLayerInstances();
        DataLayerArrayOwner allocation(const_cast<SDK::UDataLayerInstance**>(sdkLayers.GetDataPtr()));
        for (std::int32_t index = 0; index < sdkLayers.Num(); ++index)
        {
            const auto* layer = sdkLayers[index];
            if (!layer)
                continue;
            layers.push_back({{layer->Name.ComparisonIndex, layer->Name.Number}, layer->IsRuntime()});
        }
        return true;
    }

    /** Resolves the exact original asset package/name pair through the supplied private manager. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::ResolveDataLayer(
        void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
        MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity assetPackage,
        MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity assetName)
    {
        auto* sdkManager = static_cast<SDK::UDataLayerManager*>(
            StarRuptureTerrainHandleAdapter::ToSdk(manager));
        if (!sdkManager)
            return {};
        const auto sdkLayers = sdkManager->GetDataLayerInstances();
        DataLayerArrayOwner allocation(const_cast<SDK::UDataLayerInstance**>(sdkLayers.GetDataPtr()));
        const SDK::FName expectedAssetName(assetName.ComparisonIndex, assetName.Number);
        const SDK::FName expectedPackageName(assetPackage.ComparisonIndex, assetPackage.Number);
        for (std::int32_t index = 0; index < sdkLayers.Num(); ++index)
        {
            auto* layer = sdkLayers[index];
            const auto* asset = layer ? layer->GetAsset() : nullptr;
            if (asset && asset->Name == expectedAssetName && asset->Outer &&
                asset->Outer->IsA(SDK::UPackage::StaticClass()) &&
                asset->Outer->Name == expectedPackageName &&
                sdkManager->GetDataLayerInstanceFromAsset(asset) == layer)
                return StarRuptureTerrainHandleAdapter::ToHandle(static_cast<SDK::UObject*>(layer));
        }
        return {};
    }

    /** Confirms the same manager still resolves this instance from its current asset. */
    bool StarRuptureTerrainNativeBindings::IsDataLayerInstanceManaged(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer)
    {
        auto* sdkManager = static_cast<SDK::UDataLayerManager*>(
            StarRuptureTerrainHandleAdapter::ToSdk(manager));
        auto* sdkLayer = static_cast<SDK::UDataLayerInstance*>(
            StarRuptureTerrainHandleAdapter::ToSdk(layer));
        const auto* asset = sdkLayer ? sdkLayer->GetAsset() : nullptr;
        return sdkManager && asset && sdkManager->GetDataLayerInstanceFromAsset(asset) == sdkLayer;
    }

    /** Preserves the existing runtime, owner class and private persistent-level predicates. */
    bool StarRuptureTerrainNativeBindings::IsPrivateRuntimeDataLayer(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        auto* sdkLayer = static_cast<SDK::UDataLayerInstance*>(
            StarRuptureTerrainHandleAdapter::ToSdk(layer));
        auto* sdkWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        return sdkLayer && sdkLayer->IsRuntime() && sdkLayer->Outer &&
            sdkLayer->Outer->IsA(SDK::AWorldDataLayers::StaticClass()) && sdkWorld &&
            sdkWorld->PersistentLevel && sdkLayer->Outer->Outer == sdkWorld->PersistentLevel;
    }

    /** Applies the original non-recursive runtime state through the existing private manager. */
    void StarRuptureTerrainNativeBindings::SetDataLayerRuntimeState(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer, std::uint8_t state, bool recursive)
    {
        auto* sdkManager = static_cast<SDK::UDataLayerManager*>(
            StarRuptureTerrainHandleAdapter::ToSdk(manager));
        auto* sdkLayer = static_cast<SDK::UDataLayerInstance*>(
            StarRuptureTerrainHandleAdapter::ToSdk(layer));
        sdkManager->SetDataLayerInstanceRuntimeState(sdkLayer,
            static_cast<SDK::EDataLayerRuntimeState>(state), recursive);
    }

    /** Observes the same effective runtime state used by existing readiness checks. */
    std::uint8_t StarRuptureTerrainNativeBindings::GetDataLayerEffectiveRuntimeState(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer)
    {
        auto* sdkManager = static_cast<SDK::UDataLayerManager*>(
            StarRuptureTerrainHandleAdapter::ToSdk(manager));
        auto* sdkLayer = static_cast<SDK::UDataLayerInstance*>(
            StarRuptureTerrainHandleAdapter::ToSdk(layer));
        return static_cast<std::uint8_t>(sdkManager->GetDataLayerInstanceEffectiveRuntimeState(sdkLayer));
    }

    /** Reads the world partition's existing external Data Layer manager pointer. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase
        StarRuptureTerrainNativeBindings::GetExternalDataLayerManager(
            void*, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        const auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
            sdkPartition->ExternalDataLayerManager);
    }

    /** Disables the source through its existing generated SDK API. */
    void StarRuptureTerrainNativeBindings::DisableStreamingSource(
        void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
            StarRuptureTerrainHandleAdapter::ToSdk(source))->DisableStreamingSource();
    }

    /** Calls the same resolved native component-unregistration function after source disable. */
    void StarRuptureTerrainNativeBindings::UnregisterStreamingSource(
        void*, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source)
    {
        MiniMapNative::Get()->player.unregisterComponent(
            static_cast<SDK::UWorldPartitionStreamingSourceComponent*>(
                StarRuptureTerrainHandleAdapter::ToSdk(source)));
    }

    /** Queries the existing native partition predicate for the same borrowed identity. */
    bool StarRuptureTerrainNativeBindings::IsPartitionInitialized(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        return MiniMapNative::Get()->captureAdmission.isPartitionInitialized(
            StarRuptureTerrainHandleAdapter::ToSdk(partition));
    }

    /** Calls the existing native uninitialization entry without changing its ordering. */
    void StarRuptureTerrainNativeBindings::UninitializePartition(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        MiniMapNative::Get()->captureAdmission.uninitializePartition(
            StarRuptureTerrainHandleAdapter::ToSdk(partition));
    }

    /** Queries the existing native streamability predicate for the same partition. */
    bool StarRuptureTerrainNativeBindings::CanStream(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        return MiniMapNative::Get()->captureAdmission.canStream(
            StarRuptureTerrainHandleAdapter::ToSdk(partition));
    }

    /** Reads the SDK partition's original streaming eligibility field. */
    bool StarRuptureTerrainNativeBindings::IsPartitionStreamingEnabled(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        const auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        return sdkPartition->bEnableStreaming;
    }

    /** Sets the same server streaming mode before world initialization. */
    void StarRuptureTerrainNativeBindings::EnablePartitionServerStreaming(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        sdkPartition->ServerStreamingMode = SDK::EWorldPartitionServerStreamingMode::Enabled;
    }

    /** Sets the same server streaming-out mode before world initialization. */
    void StarRuptureTerrainNativeBindings::EnablePartitionServerStreamingOut(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        auto* sdkPartition = StarRuptureTerrainHandleAdapter::ToSdk(partition);
        sdkPartition->ServerStreamingOutMode = SDK::EWorldPartitionServerStreamingOutMode::Enabled;
    }

    /** Queries the existing native server-streaming mode. */
    bool StarRuptureTerrainNativeBindings::IsServerStreamingEnabled(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        return MiniMapNative::Get()->captureAdmission.serverStreamingEnabled(
            StarRuptureTerrainHandleAdapter::ToSdk(partition));
    }

    /** Queries the existing native server-streaming-out mode. */
    bool StarRuptureTerrainNativeBindings::IsServerStreamingOutEnabled(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition)
    {
        return MiniMapNative::Get()->captureAdmission.serverStreamingOutEnabled(
            StarRuptureTerrainHandleAdapter::ToSdk(partition));
    }

    /** Adds one existing SDK object reference without changing its lifetime contract. */
    void StarRuptureTerrainNativeBindings::RetainObject(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        MiniMapNative::Get()->asset.retainObject(StarRuptureTerrainHandleAdapter::ToSdk(object));
    }

    /** Releases one reference acquired through the existing SDK object-retention API. */
    void StarRuptureTerrainNativeBindings::ReleaseObject(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object)
    {
        MiniMapNative::Get()->asset.releaseObject(StarRuptureTerrainHandleAdapter::ToSdk(object));
    }

    /** Preserves the existing resolved native game-world classification. */
    bool StarRuptureTerrainNativeBindings::IsGameWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        return MiniMapNative::Get()->captureAdmission.isGameWorld(StarRuptureTerrainHandleAdapter::ToSdk(world));
    }

    /** Preserves the existing resolved native preview-world classification. */
    bool StarRuptureTerrainNativeBindings::IsPreviewWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        return MiniMapNative::Get()->captureAdmission.isPreviewWorld(StarRuptureTerrainHandleAdapter::ToSdk(world));
    }

    /** Copies a package's current FName identity into the neutral Terrain contract. */
    MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity StarRuptureTerrainNativeBindings::GetPackageName(
        void*, MiniMapLib::Services::Map::Terrain::Native::PackageHandle package)
    {
        const auto* sdkPackage = StarRuptureTerrainHandleAdapter::ToSdk(package);
        return {sdkPackage->Name.ComparisonIndex, sdkPackage->Name.Number};
    }
    /** Returns the same borrowed package-associated world pointer from the current host binding. */
    MiniMapLib::Services::Map::Terrain::Native::WorldHandle StarRuptureTerrainNativeBindings::FindWorldInPackage(void*,
        MiniMapLib::Services::Map::Terrain::Native::PackageHandle package)
    {
        return StarRuptureTerrainHandleAdapter::ToHandle(
            MiniMapNative::Get()->captureAdmission.findWorldInPackage(
                StarRuptureTerrainHandleAdapter::ToSdk(package)));
    }

    /** Preserves the existing native visibility-pending query. */
    bool StarRuptureTerrainNativeBindings::IsVisibilityPending(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        return MiniMapNative::Get()->captureAdmission.visibilityPending(
            StarRuptureTerrainHandleAdapter::ToSdk(world));
    }

    /** Preserves the existing native end-of-frame pending-work query. */
    bool StarRuptureTerrainNativeBindings::HasEndOfFrameUpdates(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        return MiniMapNative::Get()->captureAdmission.hasEndOfFrameUpdates(
            StarRuptureTerrainHandleAdapter::ToSdk(world));
    }

    /** Preserves the existing native forced-unload call and flag. */
    void StarRuptureTerrainNativeBindings::ForceUnload(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool force)
    {
        MiniMapNative::Get()->captureAdmission.forceUnload(
            StarRuptureTerrainHandleAdapter::ToSdk(world), force);
    }

    /** Preserves the existing native end-of-frame submission. */
    void StarRuptureTerrainNativeBindings::SendEndOfFrame(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world)
    {
        MiniMapNative::Get()->captureAdmission.sendEndOfFrame(
            StarRuptureTerrainHandleAdapter::ToSdk(world));
    }

    /** Invokes the existing native world cleanup entry with the caller's unchanged arguments. */
    void StarRuptureTerrainNativeBindings::CleanupPrivateWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool cleanupObjects,
        bool cleanupComponents, std::int32_t finalArgument)
    {
        MiniMapNative::Get()->world.cleanupWorld(
            reinterpret_cast<std::uintptr_t>(StarRuptureTerrainHandleAdapter::ToSdk(world)),
            cleanupObjects, cleanupComponents, finalArgument);
    }

    /** Preserves the existing host game-thread check. */
    bool StarRuptureTerrainNativeBindings::IsGameThread(void*)
    {
        return MiniMapNative::Get()->player.isGameThread();
    }

    /** Preserves the original initialization and complete-capture-admission requirement. */
    bool StarRuptureTerrainNativeBindings::IsCaptureAdmissionComplete(void*)
    {
        const auto* api = MiniMapNative::Get();
        return MiniMapNative::IsInitialized() && api && api->captureAdmission.IsComplete();
    }

    /** Reports availability of the existing game-thread function before invoking it. */
    bool StarRuptureTerrainNativeBindings::IsGameThreadBindingAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->player.isGameThread;
    }

    /** Reports availability of the existing GC-locking predicate. */
    bool StarRuptureTerrainNativeBindings::IsGarbageCollectionBindingAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->world.isGarbageCollectingAndLocking;
    }

    /** Reports availability of the existing incremental-purge predicate. */
    bool StarRuptureTerrainNativeBindings::IsIncrementalPurgeBindingAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->world.isIncrementalPurgePending;
    }

    /** Reports availability of the existing incremental-reachability predicate. */
    bool StarRuptureTerrainNativeBindings::IsIncrementalReachabilityBindingAvailable(void*)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->world.isIncrementalReachabilityPending;
    }

    /** Preserves both missing-binding and active exit-purge observations. */
    MiniMapLib::Services::Map::Terrain::Native::RuntimeStateAccess::ExitPurgeState
        StarRuptureTerrainNativeBindings::GetExitPurgeState(void*)
    {
        const auto* api = MiniMapNative::Get();
        if (!api->asset.exitPurge)
            return MiniMapLib::Services::Map::Terrain::Native::RuntimeStateAccess::ExitPurgeState::BindingUnavailable;
        return *api->asset.exitPurge
            ? MiniMapLib::Services::Map::Terrain::Native::RuntimeStateAccess::ExitPurgeState::Active
            : MiniMapLib::Services::Map::Terrain::Native::RuntimeStateAccess::ExitPurgeState::Inactive;
    }

    /** Reports the first unavailable mandatory NativeApi operation required by session admission. */
    const char* StarRuptureTerrainNativeBindings::GetNativeDependencyBlocker(void*)
    {
        const auto* api = MiniMapNative::Get();
        if (!api)
            return "native-api-unavailable";
        if (!api->captureAdmission.IsComplete())
            return "capture-admission-bindings-incomplete";
        if (!api->packageLoad.IsComplete())
            return "package-load-bindings-incomplete";
        if (!api->texture.memoryFree)
            return "native-memory-free-binding-unavailable";
        return nullptr;
    }

    /** Preserves the existing GC-locking observation. */
    bool StarRuptureTerrainNativeBindings::IsGarbageCollectingAndLocking(void*)
    {
        return MiniMapNative::Get()->world.isGarbageCollectingAndLocking();
    }

    /** Preserves the existing incremental-purge observation. */
    bool StarRuptureTerrainNativeBindings::IsIncrementalPurgePending(void*)
    {
        return MiniMapNative::Get()->world.isIncrementalPurgePending();
    }

    /** Preserves the existing incremental-reachability observation. */
    bool StarRuptureTerrainNativeBindings::IsIncrementalReachabilityPending(void*)
    {
        return MiniMapNative::Get()->world.isIncrementalReachabilityPending();
    }

    /** Identifies which existing native context guard prevented safe SDK name conversion. */
    bool StarRuptureTerrainNativeBindings::CanResolveNames(void*, const char** rejectionReason)
    {
        const auto* api = MiniMapNative::Get();
        if (!api)
        {
            if (rejectionReason) *rejectionReason = "native-api-unavailable";
            return false;
        }
        if (!api->captureAdmission.IsComplete())
        {
            if (rejectionReason) *rejectionReason = "capture-admission-bindings-incomplete";
            return false;
        }
        if (!api->player.isGameThread())
        {
            if (rejectionReason) *rejectionReason = "not-on-native-game-thread";
            return false;
        }
        if (!api->asset.exitPurge || *api->asset.exitPurge)
        {
            if (rejectionReason) *rejectionReason = "exit-purge-active-or-unavailable";
            return false;
        }
        if (api->world.isGarbageCollectingAndLocking())
        {
            if (rejectionReason) *rejectionReason = "garbage-collection-locking-active";
            return false;
        }
        if (api->world.isIncrementalPurgePending())
        {
            if (rejectionReason) *rejectionReason = "incremental-purge-pending";
            return false;
        }
        if (api->world.isIncrementalReachabilityPending())
        {
            if (rejectionReason) *rejectionReason = "incremental-reachability-pending";
            return false;
        }
        return true;
    }

    /** Preserves the existing UTF-8 validation, UTF-16 conversion and SDK name interning. */
    bool StarRuptureTerrainNativeBindings::InternName(void*, const std::string& text,
        std::int32_t& comparisonIndex, std::uint32_t& number)
    {
        if (text.empty() || text.find('\0') != std::string::npos || text.size() > 4096)
            return false;
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), nullptr, 0);
        if (length <= 0 || length >= 1024)
            return false;
        std::wstring wide(static_cast<std::size_t>(length), L'\0');
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), wide.data(), length) != length)
            return false;
        const auto name = SDK::UKismetStringLibrary::Conv_StringToName(SDK::FString(wide.c_str()));
        comparisonIndex = name.ComparisonIndex;
        number = name.Number;
        return true;
    }

    /** Preserves native FName reconstruction and the existing validated SDK string conversion. */
    bool StarRuptureTerrainNativeBindings::FormatName(void*, std::int32_t comparisonIndex,
        std::uint32_t number, std::string& package)
    {
        const SDK::FName name(comparisonIndex, number);
        const auto text = SDK::UKismetStringLibrary::Conv_NameToString(name);
        const auto count = text.Num();
        if (count < 2 || text.Max() < count || !text.CStr() || text.CStr()[count - 1] != 0)
            return false;
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            text.CStr(), count - 1, nullptr, 0, nullptr, nullptr);
        if (size <= 0)
            return false;
        package.assign(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            text.CStr(), count - 1, package.data(), size, nullptr, nullptr) != size)
        {
            package.clear();
            return false;
        }
        return true;
    }

    /** Returns the same four SDK GUID words consumed by the existing suffix formatter. */
    void StarRuptureTerrainNativeBindings::CreateGuidWords(void*, std::array<std::uint32_t, 4>& words)
    {
        const auto guid = SDK::UKismetGuidLibrary::NewGuid();
        words = {static_cast<std::uint32_t>(guid.A), static_cast<std::uint32_t>(guid.B),
            static_cast<std::uint32_t>(guid.C), static_cast<std::uint32_t>(guid.D)};
    }

    /** Preserves the original single API lookup and game-thread/GC admission order. */
    bool StarRuptureTerrainNativeBindings::CanObserveStreamingWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle)
    {
        const auto* api = MiniMapNative::Get();
        return api && api->player.isGameThread() && !api->world.isGarbageCollectingAndLocking();
    }

    /** Enumerates registered streams first, followed by the world's consideration list when requested. */
    bool StarRuptureTerrainNativeBindings::EnumerateStreamingLevels(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool considerationList,
        MiniMapLib::Services::Map::Terrain::Native::WorldStreamingAccess::Visitor visitor, void* visitorContext)
    {
        const auto* nativeWorld = StarRuptureTerrainHandleAdapter::ToSdk(world);
        if (!nativeWorld || !visitor)
            return false;
        const auto& levels = considerationList
            ? nativeWorld->StreamingLevelsToConsider.StreamingLevels
            : nativeWorld->StreamingLevels;
        for (auto* level : levels)
        {
            if (!visitor(visitorContext,
                MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(level)))
                return false;
        }
        return true;
    }

    /** Uses the existing verified getter and copies only SDK field observations into neutral handles. */
    bool StarRuptureTerrainNativeBindings::ObserveLevelStreaming(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
        std::vector<std::int32_t>& requestIds)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return MiniMap::Adapters::Terrain::Capture::LevelStreamingRequests::Observe(nativeLevel, requestIds);
    }

    /** Reads the native outer pointer before any session owner retention or streaming getter call. */
    MiniMapLib::Services::Map::Terrain::Native::WorldHandle StarRuptureTerrainNativeBindings::GetStreamingOuterWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return MiniMapLib::Services::Map::Terrain::Native::WorldHandle::FromOpaque(nativeLevel->Outer);
    }

    /** Reads the loaded level at the original session retention point. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::GetLoadedLevel(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(nativeLevel->LoadedLevel);
    }

    /** Reads the pending-unload level after the loaded level reference is retained. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainNativeBindings::GetPendingUnloadLevel(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(nativeLevel->PendingUnloadLevel);
    }

    /** Reads the owning world for one already-retained level object. */
    MiniMapLib::Services::Map::Terrain::Native::WorldHandle StarRuptureTerrainNativeBindings::GetLevelOwningWorld(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevel*>(level.GetOpaque());
        return StarRuptureTerrainHandleAdapter::ToHandle(nativeLevel->OwningWorld);
    }

    /** Copies the generated source package identity used by exact required-cell matching. */
    MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity
        StarRuptureTerrainNativeBindings::GetPackageNameToLoad(void*,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* sdkLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return {sdkLevel->PackageNameToLoad.ComparisonIndex, sdkLevel->PackageNameToLoad.Number};
    }

    /** Reads the existing SDK loaded-state predicate. */
    bool StarRuptureTerrainNativeBindings::IsStreamingLevelLoaded(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        return static_cast<SDK::ULevelStreaming*>(level.GetOpaque())->IsLevelLoaded();
    }

    /** Reads the existing SDK visible-state predicate. */
    bool StarRuptureTerrainNativeBindings::IsStreamingLevelVisible(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        return static_cast<SDK::ULevelStreaming*>(level.GetOpaque())->IsLevelVisible();
    }

    /** Reads the genuine UE transition state only during the explicit unloaded check. */
    bool StarRuptureTerrainNativeBindings::IsStreamingStatePending(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        return nativeLevel->IsStreamingStatePending();
    }

    /** Preserves the original level setter order used during private retirement. */
    void StarRuptureTerrainNativeBindings::RequestLevelUnload(void*,
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level)
    {
        auto* nativeLevel = static_cast<SDK::ULevelStreaming*>(level.GetOpaque());
        nativeLevel->SetShouldBeVisible(false);
        nativeLevel->SetShouldBeLoaded(false);
        nativeLevel->SetIsRequestingUnloadAndRemoval(true);
    }

    /** Captures the same native API after game-thread and package-load admission checks. */
    bool StarRuptureTerrainNativeBindings::BeginLevelRequestWait(void*, void** waitContext)
    {
        const auto* api = MiniMapNative::Get();
        if (!api || !api->player.isGameThread() || !api->packageLoad.IsComplete())
            return false;
        *waitContext = const_cast<MiniMapNative::NativeApi*>(api);
        return true;
    }

    /** Preserves the original post-observation suspension check before package request flushing. */
    bool StarRuptureTerrainNativeBindings::CanFlushLevelRequests(void*, void* waitContext)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(waitContext);
        const auto suspended = *api->packageLoad.loadingSuspended;
        return suspended && !suspended();
    }

    /** Flushes one existing package request ID without changing its native completion contract. */
    void StarRuptureTerrainNativeBindings::FlushLevelRequest(void*, void* waitContext, std::int32_t requestId)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(waitContext);
        api->packageLoad.flushRequest(requestId);
    }
}
#endif

