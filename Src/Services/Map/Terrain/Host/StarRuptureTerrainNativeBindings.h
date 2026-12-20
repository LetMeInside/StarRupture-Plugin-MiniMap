// Combines StarRupture host adapters for Terrain hooks and asynchronous package loading.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace SDK
{
    class UObject;
    class UWorldSubsystem;
}

namespace MiniMap::Services
{
    class INativeHooks;
}

namespace MiniMapTerrainSource::Host
{
    /** Owns one SDK-returned Data Layer array and frees it through the paired MiniMap allocator. */
    class DataLayerArrayOwner final
    {
    public:
        /** Takes ownership of the exact allocation returned by GetDataLayerInstances. */
        explicit DataLayerArrayOwner(void* allocation) noexcept;
        /** Frees the allocation through the existing native memoryFree binding. */
        ~DataLayerArrayOwner();
        DataLayerArrayOwner(const DataLayerArrayOwner&) = delete;
        DataLayerArrayOwner& operator=(const DataLayerArrayOwner&) = delete;
    private:
        void* _allocation = nullptr;
    };

    /** Publishes only the host capabilities required by the current private Terrain session. */
    class StarRuptureTerrainNativeBindings final
    {
    public:
        /** Borrows MiniMap's hook service and binds the existing package callback carrier factory. */
        static MiniMapLib::Services::Map::Terrain::Native::TerrainBindings Bind(
            MiniMap::Services::INativeHooks& hooks) noexcept;
        /** Creates the existing log binding for rejections before hook-backed capture admission. */
        static MiniMapLib::Services::Map::Terrain::Native::TerrainBindings DiagnosticBindings() noexcept;

        /** Supplies the SDK detour entry and opaque original-call adapter to the reusable hook owner. */
        static void* AdmissionDetourEntry() noexcept;
        static std::uintptr_t GetAdmissionHookTarget(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::SubsystemAdmissionOriginal AdmissionOriginalInvoker() noexcept;
        static void LogTerrainDiagnostic(void* context,
            MiniMapLib::Services::Map::Terrain::Native::DiagnosticSeverity severity, const char* message);
        static void LogPrivateStreamingDiagnostic(void* context, bool warning, const char* message);
        /** Resolves the generated actor, scene, source, world and HLOD subsystem classes. */
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveActorClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveSceneComponentClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveRenderTargetClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveStreamingSourceComponentClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveWorldClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveWorldPartitionHlodRuntimeSubsystemClass(
            void* context);
        /** Preserves the existing generated SDK full-class-name comparison. */
        static bool HasClassFullName(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle nativeClass, const char* fullName);
        /** Invokes deferred actor creation with the existing identity transform and spawn arguments. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase BeginDeferredActorSpawn(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle actorClass);
        /** Finishes the same deferred actor with its original identity transform and scale method. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase FinishActorSpawning(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor);
        /** Constructs an SDK object through the existing NativeApi allocator and outer argument. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase SpawnObject(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle nativeClass,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase outer);
        /** Reads and writes the generated actor root component property. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetActorRootComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor);
        static void SetActorRootComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase rootComponent);
        /** Applies and verifies the root's original world-position transform operation. */
        static void SetSceneComponentWorldPosition(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            const std::array<double, 3>& position);
        static bool IsSceneComponentAtWorldPosition(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            const std::array<double, 3>& position);
        /** Registers one component with the original world and null registration context. */
        static void RegisterComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        static bool CaptureBindingsAvailable(void* context);
        /** Advances World Partition through the resolved secondary-interface receiver. */
        static void AdvancePrivateWorldPartition(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle subsystem);
        /** Advances native level streaming with the genuine unset timeout value. */
        static void AdvancePrivateWorldLevels(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Flushes private-world visibility using the native visibility enum value. */
        static void FlushPrivateWorldVisibility(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Copies level registration, visibility and actor-routing completion observations. */
        static bool ReadPrivateWorldLevelState(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
            bool includeReadinessState, bool includeActorInitializationState,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::BasicLevelState& state);
        /** Routes all eligible actors using the original nonpositive-count native behavior. */
        static void RoutePrivateWorldActorInitialization(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reports the native world teardown bit for component-creation eligibility. */
        static bool IsPrivateWorldTearingDown(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Copies registration and render-state observations for one borrowed component. */
        static bool ReadPrivateWorldComponentState(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            bool includeRenderState, bool renderStateWhenUnregistered,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::BasicComponentState& state);
        /** Calls UActorComponent::GetOwner with the original UE inline implementation. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetNativeComponentOwner(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Calls AActor::IsActorInitialized with the original native inline method. */
        static bool IsNativeActorInitialized(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor);
        /** Calls UActorComponent::HasBeenInitialized with the original native inline method. */
        static bool HasNativeComponentBeenInitialized(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Checks the exact Unreal class-default-object and archetype flag combination. */
        static bool IsNativeTemplateOrArchetype(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Visits ULevel::Actors in native order using borrowed object identities. */
        static bool EnumeratePrivateWorldActors(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::ActorVisitor visitor,
            void* visitorContext);
        /** Visits AActor::GetComponents() in the native TSet iteration order. */
        static bool EnumeratePrivateActorComponents(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::ComponentVisitor visitor,
            void* visitorContext);
        static void SetObjectFlags(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object, std::uint32_t flags);
        static void SetRenderTargetProperties(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target, bool autoGenerateMips,
            bool supportsUav, float targetGamma, const std::array<float, 4>& clearColor);
        static void InitializeRenderTarget(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target, std::uint32_t width,
            std::uint32_t height, MiniMapLib::Services::Map::Terrain::Native::TerrainRenderTargetFormat format,
            bool forceLinearGamma);
        static void SetCaptureComponentTransform(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            const std::array<double, 3>& position);
        static void UnregisterCaptureComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        static void DestroyCaptureComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component, bool promoteChildren);
        static bool DestroyCaptureActor(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor, bool shouldModifyLevel,
            bool shouldDestroyComponents);
        /** Preserves source enablement, target selection and completion operations. */
        static void SetStreamingSourceEnabled(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source, bool enabled);
        static void SetStreamingSourceActivatedTarget(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        static void SetStreamingSourceIncludeBehavior(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        /** Replaces native target grids from a synchronously borrowed neutral name sequence. */
        static void ReplaceStreamingSourceTargetGrids(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source,
            const MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity* targetGrids,
            std::size_t targetGridCount);
        /** Replaces the native shape array with one default-constructed configured shape. */
        static void ReplaceStreamingSourceShape(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source,
            bool useGridLoadingRange, float radius);
        static void EnableStreamingSource(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        static bool IsStreamingSourceEnabled(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        static bool IsStreamingSourceComplete(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        /** Runs the native query under stack-owned context/arrays and synchronously visits borrowed candidates. */
        static bool QueryRuntimeCellCandidates(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
            const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
            void* visitorContext, std::size_t& candidateCount);
        /** Reads the native effective state while the query-owned context is still borrowed. */
        static MiniMapLib::Services::Map::Terrain::Native::RuntimeCellEffectiveState
            GetRuntimeCellEffectiveState(void* context,
                MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell, void* streamingContext);
        /** Reads the native HLOD subsystem flag for one candidate. */
        static bool IsRuntimeHlodEnabled(void* context);
        /** Reads the native runtime-cell HLOD flag. */
        static bool IsRuntimeCellHlod(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell);
        /** Reads runtime-cell bounds through the verified runtime-data field displacement. */
        static bool ReadRuntimeCellBounds(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell,
            MiniMapLib::Services::Map::Terrain::Native::RuntimeCellBounds& bounds);
        /** Visits native reflected fields in the original derived-first field-chain order. */
        static bool EnumerateRuntimeCellFields(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellFieldVisitor visitor,
            void* visitorContext);
        /** Copies object-property type facts without applying shared acceptance rules. */
        static bool ReadRuntimeCellPropertyFacts(void* context, void* field,
            MiniMapLib::Services::Map::Terrain::Native::RuntimeCellPropertyFacts& facts);
        /** Reads the object stored by an already accepted native object property. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetRuntimeCellPropertyObject(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell, void* property);
        /** Reads the source package name through the native cell interface virtual operation. */
        static MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity GetRuntimeCellPackageName(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase cell);
        /** Checks the original SDK spawn, retain and component registration bindings. */
        static bool SourceConstructionAvailable(void* context);
        /** Resolves generated SDK Terrain classes for the reusable UE resident-level traversal. */
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveNiagaraComponentClass(void* context);
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ResolveDirectionalLightClass(void* context);
        /** Checks SDK class identity without exposing generated SDK types to MiniMapLib. */
        static bool IsTerrainComponentA(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle baseClass);
        /** Reads the generated SDK atmosphere-sun selector fields from a borrowed light component. */
        static bool IsAtmosphericSun(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light);
        /** Reads the generated SDK directional-light intensity property. */
        static float GetDirectionalLightIntensity(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light);
        /** Reads the generated SDK directional-light visibility property. */
        static bool IsDirectionalLightVisible(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light);
        /** Calls the generated SDK visibility setter with the supplied propagation argument. */
        static void SetDirectionalLightVisibility(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light, bool visible, bool propagateToChildren);
        /** Calls the generated SDK intensity setter. */
        static void SetDirectionalLightIntensity(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase light, float intensity);
        /** Copies SDK object identity and directional-light properties into the existing diagnostic format. */
        static bool FormatDirectionalDiagnostic(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            bool exclusivelyPrivate, bool registered, bool renderState, std::string& detail);
        /** Reads Niagara activation and asset identity from one borrowed SDK component. */
        static bool IsNiagaraComponentActive(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetNiagaraComponentAsset(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Invokes the SDK Niagara component's existing native simulation advancement method. */
        static void AdvanceNiagaraComponent(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            std::int32_t stepCount, float tickDeltaSeconds);
        /** Copies system script readiness and per-emitter version facts from the generated SDK objects. */
        static bool HasNiagaraSystemScripts(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset);
        static std::uint32_t GetNiagaraEmitterCount(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset);
        static bool ReadNiagaraEmitterHandle(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset, std::uint32_t index,
            MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterHandleFacts& facts);
        static std::uint32_t GetNiagaraVersionDataCount(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase emitter);
        static bool ReadNiagaraVersionData(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase emitter, std::uint32_t index,
            MiniMapLib::Services::Map::Terrain::Native::NiagaraEmitterVersionFacts& facts);
        static void ReadNiagaraTickSettings(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase asset,
            MiniMapLib::Services::Map::Terrain::Native::NiagaraTickSettings& settings);
        /** Invokes the resolved native FRenderCommandFence constructor on genuine UE-sized storage. */
        static void ConstructPrivateWorldFence(void* context, void* storage);
        /** Invokes the matching native fence destructor after completion. */
        static void DestroyPrivateWorldFence(void* context, void* storage);
        /** Begins the native fence at the supplied genuine UE synchronization depth. */
        static void BeginPrivateWorldFence(void* context, void* storage);
        /** Polls native fence completion without waiting. */
        static bool PollPrivateWorldFence(void* context, const void* storage);
        /** Performs only the existing explicit-shutdown fence wait. */
        static void WaitPrivateWorldFence(void* context, const void* storage, bool flush);
        /** Returns MiniMap's current NativeApi so one initialization pass reuses the same host context. */
        static void* GetCurrentWorldNativeContext(void* context);
        /** Invokes the existing native world initializer with its original flags. */
        static void InitializePrivateWorld(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, std::uint32_t flags);
        /** Invokes the existing world component update with the caller's original arguments. */
        static void UpdatePrivateWorldComponents(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool updateAllComponents,
            bool prioritize, void* view);

    private:
        /** Converts native SDK object arguments to handles before entering MiniMapLib dispatch. */
        static bool ShouldCreateSubsystem(const SDK::UWorldSubsystem* subsystemDefault, SDK::UObject* outer);
        /** Invokes the validated SDK continuation using its original generated signature. */
        static bool InvokeAdmissionOriginal(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase subsystemDefault,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase outer);
        /** Checks the same published NativeApi and mandatory admission fingerprints as the original scope. */
        static bool IsAdmissionCurrent(void* context);
        /** Checks the same published NativeApi and mandatory admission fingerprints as the original scope. */
        static bool IsAdmissionAvailable(void* context);
        /** Reads the generated SDK class identity from a borrowed object. */
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle GetObjectClass(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Reads a class default object without retaining it. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetClassDefaultObject(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ClassHandle subsystemClass);
        /** Checks the generated SDK class-default-object flag. */
        static bool IsClassDefaultObject(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Uses the generated SDK IsA predicate for the supplied reflected base class. */
        static bool IsA(void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle baseClass);
        /** Checks the same resolved RHI and native allocator operations required by the existing readback. */
        static bool AreReadbackBindingsAvailable(void* context);
        /** Borrows the SDK render-target resource on the game thread while its target remains rooted. */
        static void* GetReadbackTargetResource(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase target);
        /** Reads an object's immediate SDK outer. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetOuter(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Checks whether the world's network-driver field is set. */
        static bool HasNetworkDriver(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Checks whether the world's demo-network-driver field is set. */
        static bool HasDemoNetworkDriver(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Checks whether the world's owning-game-instance field is set. */
        static bool HasOwningGameInstance(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Reads the world's persistent level as a borrowed opaque object. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetPersistentLevel(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Reads the world settings object from a borrowed level. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetWorldSettings(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reads the partition referenced by world settings. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle GetWorldPartition(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase settings);
        /** Queries a world subsystem by its generated SDK class. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetWorldSubsystem(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ClassHandle subsystemClass);
        /** Counts the world's resident streaming-level entries. */
        static std::int32_t GetStreamingLevelCount(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Counts the world's streaming consideration entries. */
        static std::int32_t GetConsiderationLevelCount(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Enumerates the world's existing Levels array synchronously in native order. */
        static bool EnumerateWorldLevels(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::WorldAccess::LevelVisitor visitor, void* visitorContext);
        /** Invokes native world cleanup with the supplied original arguments. */
        static void CleanupPrivateWorld(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool cleanupObjects,
            bool cleanupComponents, std::int32_t finalArgument);
        /** Reads the actor owner of a streaming-source component. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetComponentOwner(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Reads the partition's streaming policy object. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetStreamingPolicy(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Reads the partition's Data Layer manager object. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetDataLayerManager(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Reads the partition's external Data Layer manager object. */
        /** Copies Data Layer name/runtime facts and frees the SDK result array before returning. */
        static bool EnumerateDataLayers(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
            std::vector<MiniMapLib::Services::Map::Terrain::Native::NativeDataLayerIdentity>& layers);
        /** Finds the manager-owned instance matching the existing package and asset name identities. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase ResolveDataLayer(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
            MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity assetPackage,
            MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity assetName);
        /** Confirms the manager still resolves this instance from its current asset. */
        static bool IsDataLayerInstanceManaged(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer);
        /** Preserves the runtime-layer class and private persistent-level ownership checks. */
        static bool IsPrivateRuntimeDataLayer(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Applies one runtime state through the existing manager operation. */
        static void SetDataLayerRuntimeState(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer,
            std::uint8_t state, bool recursive);
        /** Reads the manager's effective runtime state for the borrowed instance. */
        static std::uint8_t GetDataLayerEffectiveRuntimeState(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase manager,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase layer);
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetPartitionRuntimeHash(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetExternalDataLayerManager(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Disables the existing streaming source before unregistering its component. */
        static void DisableStreamingSource(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);
        /** Calls the resolved MiniMap component-unregistration function for the same source. */
        static void UnregisterStreamingSource(
            void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase source);

        /** Bridges synchronous native partition enumeration without retaining its callback. */
        static void EnumerateWorldPartitions(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle subsystem,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionAccess::Visitor visitor,
            void* visitorContext);
        /** Queries existing partition initialization through its resolved native binding. */
        static bool IsPartitionInitialized(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Uninitializes one partition through the existing native function pointer. */
        static void UninitializePartition(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Queries the existing native streamability predicate. */
        static bool CanStream(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Reads the SDK's existing partition streaming eligibility field. */
        static bool IsPartitionStreamingEnabled(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Sets server streaming to the same enabled mode before world initialization. */
        static void EnablePartitionServerStreaming(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Sets server streaming-out to the same enabled mode before world initialization. */
        static void EnablePartitionServerStreamingOut(
            void* context, MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Queries the existing server-streaming mode. */
        static bool IsServerStreamingEnabled(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Queries the existing server-streaming-out mode. */
        static bool IsServerStreamingOutEnabled(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle partition);
        /** Uses the existing resolved UObject reference-count operations. */
        static void RetainObject(void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Balances a reference previously acquired through the host-native ownership API. */
        static void ReleaseObject(void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase object);
        /** Runs the host's existing game-world predicate. */
        static bool IsGameWorld(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Runs the host's existing preview-world predicate. */
        static bool IsPreviewWorld(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Resolves the world associated with a package through the host's existing binding. */
        static MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity GetPackageName(void* context,
            MiniMapLib::Services::Map::Terrain::Native::PackageHandle package);
        static MiniMapLib::Services::Map::Terrain::Native::WorldHandle FindWorldInPackage(
            void* context, MiniMapLib::Services::Map::Terrain::Native::PackageHandle package);
        /** Queries whether any required native level visibility transition remains pending. */
        static bool IsVisibilityPending(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Queries whether native end-of-frame component work is still pending. */
        static bool HasEndOfFrameUpdates(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Requests the existing forced unload operation without changing its native implementation. */
        static void ForceUnload(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool force);
        /** Submits the existing end-of-frame world work. */
        static void SendEndOfFrame(void* context, MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        /** Queries the existing native game-thread predicate. */
        static bool IsGameThread(void* context);
        static bool IsCaptureAdmissionComplete(void* context);
        static bool IsGameThreadBindingAvailable(void* context);
        static bool IsGarbageCollectionBindingAvailable(void* context);
        static bool IsIncrementalPurgeBindingAvailable(void* context);
        static bool IsIncrementalReachabilityBindingAvailable(void* context);
        /** Distinguishes an unavailable exit-purge binding from its active state. */
        static MiniMapLib::Services::Map::Terrain::Native::RuntimeStateAccess::ExitPurgeState GetExitPurgeState(
            void* context);
        static const char* GetNativeDependencyBlocker(void* context);
        /** Queries the existing synchronous GC-locking state. */
        static bool IsGarbageCollectingAndLocking(void* context);
        /** Queries the existing incremental-purge state. */
        static bool IsIncrementalPurgePending(void* context);
        /** Queries the existing incremental-reachability state. */
        static bool IsIncrementalReachabilityPending(void* context);
        /** Preserves the existing name conversion context guard and its rejection reason. */
        static bool CanResolveNames(void* context, const char** rejectionReason);
        /** Interns a UTF-8 name through the existing SDK wrapper without changing conversion limits. */
        static bool InternName(void* context, const std::string& text,
            std::int32_t& comparisonIndex, std::uint32_t& number);
        /** Formats the same native FName identity into validated owned UTF-8. */
        static bool FormatName(void* context, std::int32_t comparisonIndex,
            std::uint32_t number, std::string& text);
        /** Supplies the same SDK-generated GUID words used by the private package suffix. */
        static void CreateGuidWords(void* context, std::array<std::uint32_t, 4>& words);
        /** Enumerates the native stream lists without exposing their generated SDK fields to the library. */
        static bool CanObserveStreamingWorld(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world);
        static bool EnumerateStreamingLevels(void* context,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world, bool considerationList,
            MiniMapLib::Services::Map::Terrain::Native::WorldStreamingAccess::Visitor visitor, void* visitorContext);
        /** Copies verified request IDs and returns the existing native terminal-state predicate. */
        static bool ObserveLevelStreaming(void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
            std::vector<std::int32_t>& requestIds);
        /** Reads the streaming object's owning world before session retention begins. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldHandle GetStreamingOuterWorld(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reads the currently loaded level at the original retention point. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetLoadedLevel(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reads the pending-unload level after the loaded level has been retained. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase GetPendingUnloadLevel(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reads a level's owning world after the level has been retained. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldHandle GetLevelOwningWorld(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Copies the source package FName and observes loaded/visible state for residency checks. */
        static MiniMapLib::Services::Map::Terrain::Native::NativeNameIdentity GetPackageNameToLoad(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        static bool IsStreamingLevelLoaded(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        static bool IsStreamingLevelVisible(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Reads the genuine UE streaming transition predicate during retirement checks. */
        static bool IsStreamingStatePending(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Withdraws level demand using the same native setters and order as the original capturer. */
        static void RequestLevelUnload(void* context, MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level);
        /** Captures the current native API after game-thread and package-load admission checks. */
        static bool BeginLevelRequestWait(void* context, void** waitContext);
        /** Preserves the original post-observation package-loading suspension check. */
        static bool CanFlushLevelRequests(void* context, void* waitContext);
        /** Flushes one genuine native package request through the existing resolved binding. */
        static void FlushLevelRequest(void* context, void* waitContext, std::int32_t requestId);
        /** Formats identifying SDK object paths and copied native ownership observations. */
        static void AppendDirectionalDiagnosticIdentity(std::string& detail,
            MiniMapLib::Services::Map::Terrain::Native::WorldHandle world,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase level,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase actor,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component,
            bool exclusivelyPrivate, bool registered, bool renderState);
        /** Formats SDK light transform, photometric values, and mobility. */
        static void AppendDirectionalDiagnosticPhotometricProperties(std::string& detail,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Formats SDK light shadow, channel, and atmosphere properties. */
        static void AppendDirectionalDiagnosticShadowProperties(std::string& detail,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase component);
        /** Configures one native query source from the shared query description. */
        static void ConfigureRuntimeCellQuerySource(void* querySource,
            const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query);
        /** Constructs/configures native query storage before invoking the prepared-query operation. */
        static bool BuildAndRunRuntimeCellQuery(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
            const MiniMapLib::Services::Map::Terrain::Native::RuntimeCellQueryDescription& query,
            const void* streamingContext,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
            void* visitorContext, std::size_t& candidateCount);
        /** Executes a prepared native query and synchronously visits its borrowed cells. */
        static bool RunRuntimeCellQuery(void* context,
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase streamingPolicy,
            void* querySource, void* streamingContext,
            MiniMapLib::Services::Map::Terrain::Native::PrivateWorldAccess::RuntimeCellCandidateVisitor visitor,
            void* visitorContext, std::size_t& candidateCount);
    };
}
#endif
