// Selects Forgotten Engine infection visuals from development gameplay ticks and private pre-submission observations.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "Services/Map/Terrain/Capture/PrivateStreamingSession.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace SDK
{
    class AActor;
    class UActorComponent;
    class UDecalComponent;
    class ULightComponent;
    class ULevel;
    class ULocalLightComponent;
    class UMaterialInterface;
    class UMaterialInstanceDynamic;
    class UMeshComponent;
    class UNiagaraComponent;
    class UInstancedStaticMeshComponent;
    class UObject;
    class USceneComponent;
    class UStaticMeshComponent;
    class UWorld;
    struct FVector;
}

namespace MiniMapTerrainSource
{
    /** Owns integration-only infection observation policy without retaining borrowed engine objects. */
    class ForgottenEngineInfectionDiagnostics final
    {
    public:
        /** Resets private-world one-shot state before the integration requests a capture batch. */
        static void ResetOneShotState() noexcept;
        /** Filters a generic capture observation and logs the private snapshot at the Level 1 boundary. */
        static void Observe(const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation);
        /** Logs position, pitch/yaw/roll and FOV values copied from the submitted development camera definition. */
        static void LogPerspectiveCamera(double cameraX, double cameraY, double cameraZ,
            double pitch, double yaw, double roll, double fieldOfView) noexcept;
        /** Polls gameplay independently of capture progression and records its census once resident candidates exist. */
        static void ObserveGameplayTick(SDK::UWorld* world, std::uint64_t worldGeneration,
            float deltaSeconds);
    private:
        /** Counts selected visual families independently for each copied source-cell identity. */
        struct CellSelectionSummary final
        {
            std::string SourcePackage;
            std::size_t InfectionVisuals = 0;
            std::size_t Decals = 0;
            std::size_t NiagaraSystems = 0;
            std::size_t LocalLights = 0;
            std::size_t ExcludedCollision = 0;
            std::size_t ExcludedRootOrArrow = 0;
        };
        /** Holds bounded census totals and cell/category summaries for one synchronous scan. */
        struct CensusCounters final
        {
            std::size_t ActorsVisited = 0;
            std::size_t ActorsBoundsIntersecting = 0;
            std::size_t ComponentsReturned = 0;
            std::size_t SdkComponentsReturned = 0;
            std::size_t NativeComponentsReturned = 0;
            std::size_t ComponentsPassingSceneClass = 0;
            std::size_t ComponentsIntersecting = 0;
            std::size_t ComponentsBoundsIntersecting = 0;
            std::size_t ComponentsInfluenceIntersecting = 0;
            std::size_t ComponentsPassingVisualFilter = 0;
            std::size_t CandidateSamples = 0;
            std::size_t InfectionVisuals = 0;
            std::size_t Decals = 0;
            std::size_t NiagaraSystems = 0;
            std::size_t LocalLights = 0;
            std::size_t ExcludedCollision = 0;
            std::size_t ExcludedRootOrArrow = 0;
            std::vector<CellSelectionSummary> CellSummaries;
            bool RecordsTruncated = false;
        };
        /** Holds only synchronous borrowed components and copied names for one selection pass. */
        struct ComponentDescription final
        {
            SDK::UStaticMeshComponent* StaticMesh = nullptr;
            SDK::UMeshComponent* Mesh = nullptr;
            SDK::UDecalComponent* Decal = nullptr;
            SDK::UNiagaraComponent* Niagara = nullptr;
            SDK::ULightComponent* Light = nullptr;
            SDK::ULocalLightComponent* LocalLight = nullptr;
            std::string ActorClass;
            std::string ComponentClass;
            std::string Asset;
            bool InfectionMaterial = false;
        };
        /** Borrows one gameplay level and its copied source identity for the current tick only. */
        struct GameplaySourceCell final
        {
            SDK::ULevel* Level = nullptr;
            std::string SourcePackage;
        };
        /** Borrows selected objects only until the current synchronous census completes. */
        struct VisualCandidate final
        {
            SDK::AActor* Actor = nullptr;
            SDK::UActorComponent* Component = nullptr;
            SDK::USceneComponent* Scene = nullptr;
            std::string SourcePackage;
            std::string ActorName;
            std::string ComponentName;
            std::array<double, 3> Center{};
            std::array<double, 3> Extent{};
            std::array<double, 3> ActorBoundsCenter{};
            std::array<double, 3> ActorBoundsExtent{};
            ComponentDescription Description;
            double DistanceSquared = 0.0;
            double CenterDistanceSquared = 0.0;
            std::uint8_t Priority = 0;
        };
        /** Tests player admission independently from the Level 1 component-selection slab. */
        static bool IsPlayerWithinArea(const SDK::UWorld* world, SDK::FVector& playerLocation);
        /** Finds resident source cells containing an intersecting infection-named component. */
        static bool FindResidentGameplayCells(SDK::UWorld* world,
            std::vector<GameplaySourceCell>& residentCells);
        /** Tests currently loaded gameplay actors for a relevant component without logging or retaining them. */
        static bool HasRelevantInfectionVisual(SDK::ULevel* level);
        /** Resolves a gameplay level's source package from its live world/package ancestry. */
        static bool ResolveGameplaySourceCell(const SDK::ULevel* level,
            std::string& sourcePackage);
        /** Logs gameplay state for resident source cells using gameplay SDK component enumeration. */
        static bool LogGameplayWorldState(SDK::UWorld* world,
            const std::vector<GameplaySourceCell>& residentCells);
        /** Logs one bounded player admission or cell-readiness observation. */
        static void LogGameplayAdmission(SDK::UWorld* world,
            const SDK::FVector& playerLocation, bool relevantCellsResident);
        /** Identifies the existing Level 1 final-submission observation without changing capture behavior. */
        static bool IsLevelOneBoundary(
            const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation);
        /** Identifies only the integration-owned development reference page. */
        static bool IsPerspectiveReference(
            const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation);
        /** Records bounded nearby Niagara activation and readiness around the perspective readback. */
        static void ObservePerspectiveNiagara(
            const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation,
            std::string_view phase);
        /** Collects target-overlapping infection Niagara candidates from one admitted level and source cell. */
        static void CollectPerspectiveNiagaraCell(SDK::ULevel* level,
            std::string_view sourcePackage,
            std::vector<VisualCandidate>& candidates, std::size_t& totalCandidates);
        /** Tests a borrowed actor component and copies a matching nearby Niagara candidate for this observation. */
        static void CollectPerspectiveNiagaraComponent(std::string_view sourcePackage,
            SDK::AActor* actor, SDK::UActorComponent* component,
            std::vector<VisualCandidate>& candidates, std::size_t& totalCandidates);
        /** Emits one bounded activation/readiness record for a candidate borrowed during this synchronous call. */
        static void LogPerspectiveNiagaraCandidate(std::string_view phase,
            const VisualCandidate& candidate);
        /** Collects the one-shot private state at the existing Level 1 pre-submission point. */
        static void ObservePrivateAtLevelOne(
            const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation);
        /** Logs intersecting visual components in cells borrowed only for this observation call. */
        static void LogWorldState(std::string_view worldLabel, SDK::UWorld* world,
            const std::vector<::Services::Map::Terrain::Capture::RequiredStreamingCell>& requiredCells,
            bool privateWorld);
        /** Emits one bounded summary of selection stages and census completeness. */
        static void LogCensusSummary(std::string_view worldLabel, bool privateWorld,
            std::size_t requiredCells, std::size_t matchedCells, std::size_t emittedRecords,
            CensusCounters& counters);
        /** Sorts every selected cell's visual candidates before applying the shared detail budget. */
        static void EmitSelectedCandidates(std::string_view worldLabel,
            std::vector<VisualCandidate>& candidates, std::size_t& emittedRecords,
            CensusCounters& counters, bool privateWorld);
        /** Matches one loaded cell package to its original source identity. */
        static bool ResolveSourceCell(const SDK::ULevel* level,
            const std::vector<::Services::Map::Terrain::Capture::RequiredStreamingCell>& requiredCells,
            bool privateWorld,
            std::string& sourcePackage);
        /** Collects visual candidates and uncapped family counts for one matched cell. */
        static void LogCellActors(std::string_view worldLabel, SDK::ULevel* level,
            std::string_view sourcePackage, CensusCounters& counters, bool privateWorld,
            std::vector<VisualCandidate>& candidates, std::vector<VisualCandidate>& infectionSamples);
        /** Selects one scene component and updates its source-cell and category counts. */
        static void SelectComponent(std::string_view sourcePackage, SDK::AActor* actor,
            SDK::UActorComponent* component, const SDK::FVector& actorBoundsCenter,
            const SDK::FVector& actorBoundsExtent, CensusCounters& counters,
            CellSelectionSummary& cellSummary, std::vector<VisualCandidate>& candidates,
            std::vector<VisualCandidate>& infectionSamples);
        /** Filters visual eligibility, excludes nonvisual roots/arrows/collision and counts accepted categories. */
        static bool TrySelectVisualCategory(SDK::AActor* actor, SDK::USceneComponent* scene,
            std::string_view actorName, std::string_view componentName,
            ComponentDescription& description,
            CensusCounters& counters, CellSelectionSummary& cellSummary,
            std::uint8_t& priority);
        /** Copies stable identities and spatial ranking while borrowing objects through this census only. */
        static VisualCandidate MakeVisualCandidate(std::string_view sourcePackage,
            SDK::AActor* actor, SDK::UActorComponent* component, SDK::USceneComponent* scene,
            const std::string& actorName, const std::string& componentName,
            const SDK::FVector& center, const SDK::FVector& extent,
            const SDK::FVector& actorBoundsCenter, const SDK::FVector& actorBoundsExtent,
            const ComponentDescription& description, std::uint8_t priority);
        /** Counts selected infection, decal, Niagara and light categories at both census levels. */
        static void AddVisualCategoryCounts(bool infectionVisual,
            const ComponentDescription& description, CensusCounters& counters,
            CellSelectionSummary& cellSummary);
        /** Copies candidate identities and resolves relevant component types/material names. */
        static ComponentDescription DescribeComponent(SDK::AActor* actor,
            SDK::UActorComponent* component);
        /** Checks the small set of material slots only after the component bounds pass. */
        static bool HasInfectionMaterial(SDK::UMeshComponent* mesh);
        /** Emits already selected component state and its bounded secondary records. */
        static void LogSelectedComponent(std::string_view worldLabel, std::string_view identity,
            SDK::AActor* actor, SDK::USceneComponent* scene, SDK::UActorComponent* component,
            const SDK::FVector& center, const SDK::FVector& extent,
            const ComponentDescription& description, std::size_t& emittedRecords,
            CensusCounters& counters, bool privateWorld);
        /** Emits stable identity, transform, bounds and registration state for a selected component. */
        static void LogComponentState(std::string_view worldLabel, std::string_view identity,
            std::string_view actorClass, std::string_view componentClass,
            SDK::AActor* actor, SDK::USceneComponent* scene, SDK::UActorComponent* component,
            const SDK::FVector& center, const SDK::FVector& extent,
            std::size_t& emittedRecords, CensusCounters& counters, bool privateWorld);
        /** Emits selected mesh, decal, Niagara or local-light properties. */
        static void LogVisualProperties(std::string_view worldLabel, std::string_view identity,
            SDK::UStaticMeshComponent* staticMesh, SDK::UDecalComponent* decal,
            SDK::UNiagaraComponent* niagara, SDK::ULightComponent* light,
            std::string_view staticMeshAsset, std::size_t& emittedRecords,
            CensusCounters& counters);
        /** Emits effective and overridden materials, including bounded dynamic parameter values. */
        static void LogMeshMaterials(std::string_view worldLabel, std::string_view identity,
            SDK::UMeshComponent* mesh, std::size_t& emittedRecords, CensusCounters& counters);
        /** Emits bounded scalar/vector values for one dynamic material override. */
        static void LogDynamicMaterialParameters(std::string_view worldLabel,
            std::string_view identity, std::int32_t slot,
            SDK::UMaterialInstanceDynamic* instance, std::size_t& emittedRecords,
            CensusCounters& counters);
        /** Records only instanced mesh transforms whose world bounds overlap the diagnostic volume. */
        static void LogInstancedMeshTransforms(std::string_view worldLabel,
            std::string_view identity, SDK::UInstancedStaticMeshComponent* mesh,
            std::size_t& emittedRecords, CensusCounters& counters);
        /** Returns whether the component's world bounds overlap the diagnostic volume. */
        static bool IntersectsDiagnosticVolume(const SDK::FVector& center,
            const SDK::FVector& extent);
        /** Tests the local light's attenuation sphere against the diagnostic volume. */
        static bool LightInfluenceIntersectsDiagnosticVolume(
            const SDK::ULocalLightComponent* light);
        /** Returns squared distance from a local light's attenuation sphere to the target volume. */
        static double DistanceToLightInfluenceSquared(const SDK::ULocalLightComponent* light);
        /** Returns squared distance from a component bounds box to the Level 1 target point. */
        static double DistanceToDiagnosticVolumeSquared(const SDK::FVector& center,
            const SDK::FVector& extent);
        /** Matches authored object identities without case sensitivity. */
        static bool ContainsIgnoreCase(std::string_view value, std::string_view term);
        /** Emits the nearest bounded infection candidates after all source cells are scanned. */
        static void LogCandidateSamples(std::string_view worldLabel,
            std::vector<VisualCandidate>& infectionSamples, CensusCounters& counters);
        /** Orders pre-filter samples by target distance and stable copied identity. */
        static bool IsCandidateSampleBefore(const VisualCandidate& left,
            const VisualCandidate& right);
        /** Writes a bounded copied diagnostic line without allowing logger failure into capture progression. */
        static void WriteDiagnostic(const std::string& line);
        /** Returns a UObject's short stable name, or an explicit null marker. */
        static std::string ObjectName(const SDK::UObject* object);
        /** Resolves a stable material asset parent without emitting generated MID outer names. */
        static std::string MaterialReferenceName(const SDK::UMaterialInterface* material);
        /** Formats a world-space vector using fixed precision for direct gameplay/private comparison. */
        static std::string VectorText(const SDK::FVector& value);
        static std::uint64_t _privateObservedGeneration;
        static bool _gameplayStateReported;
        static bool _gameplayAdmissionReported;
        static std::uint64_t _gameplayWorldGeneration;
        static float _gameplayPollElapsedSeconds;
        static float _gameplayCellProbeElapsedSeconds;
        static bool _privateStateReported;
        static bool _perspectiveNiagaraBeforeReported;
        static bool _perspectiveNiagaraAfterReported;
    };
}
#endif
