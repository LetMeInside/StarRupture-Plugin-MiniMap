// Bridges private streaming and actor routing to genuine UE types and owns native render-fence operations.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include <memory>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "PrivateStreamingDefinition.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <string>
#endif
class AActor;
class FName;
class UActorComponent;
class ULevel;
class ULevelStreaming;
class UWorld;
class IWorldPartitionCell;
class UWorldPartitionRuntimeCell;
namespace SDK
{
    class UObject;
    class UWorld;
    class ULevel;
    class UActorComponent;
    class UWorldPartition;
    class UWorldPartitionSubsystem;
    class UWorldPartitionStreamingSourceComponent;
}
namespace SDK
{
    class AActor;
    class UClass;
    class UDirectionalLightComponent;
}

namespace Services::Map::Terrain::Capture
{
    /** Keeps ABI-sensitive engine work isolated from the SDK session. It never owns or ticks gameplay. */
    class PrivateWorldNative final
    {
    public:
        /** Carries an opaque SDK component borrowed from the native resident graph. */
        struct NiagaraComponentCandidate final
        {
            SDK::UActorComponent* Component = nullptr;
            bool Registered = false;
            bool RenderStateCreated = false;
        };
        /** Owns copied package-name identities and candidate counts from one synchronous runtime-hash query. */
        struct CellDiscoveryResult final
        {
            std::vector<RequiredStreamingCell> RequiredCells;
            std::size_t CandidateCount = 0;
            std::size_t DataLayerExcluded = 0;
            std::size_t BoundsExcluded = 0;
            std::size_t HLODExcluded = 0;
        };
        /** Carries a borrowed unique private atmospheric sun candidate from one synchronous native census. */
        struct AtmosphericSunDiscovery final
        {
            bool DirectionalLightTypeResolved = false;
            std::size_t EligibleCandidateCount = 0;
            SDK::UDirectionalLightComponent* Candidate = nullptr;
        };
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Summarizes native actor and component initialization for one level. */
        struct ActorInitializationDiagnostics final
        {
            /** Owns formatted values and retains no actor, component, or world pointers. */
            struct DirectionalLightRecord final
            {
                std::string Detail;
            };
            std::uint32_t ActorCount = 0;
            std::uint32_t InitializedActorCount = 0;
            std::uint32_t ComponentCount = 0;
            std::uint32_t InitializedComponentCount = 0;
            bool DirectionalLightTypeResolved = false;
            std::vector<DirectionalLightRecord> DirectionalLights;
        };
#endif
        /** Allocates inert fence storage using the genuine type's size/alignment. */
        PrivateWorldNative();
        /** Requires every submitted fence to have retired before destruction. */
        ~PrivateWorldNative();
        /** Keeps native fence ownership unique. */
        PrivateWorldNative(const PrivateWorldNative&) = delete;
        /** Prevents replacing outstanding native work. */
        PrivateWorldNative& operator=(const PrivateWorldNative&) = delete;
        /** Advances the retained private subsystem through the native streaming interface entry. */
        static void AdvancePartition(SDK::UWorldPartitionSubsystem* subsystem);
        /** Advances only level streaming with a genuine unset native timeout, without an arbitrary budget. */
        static void AdvanceLevels(SDK::UWorld* world);
        /** Retirement-only native visibility flush; never selects the global/full loading-flush mode. */
        static void FlushVisibility(SDK::UWorld* world);
        /** Requires registered components and native visibility after AddToWorld's registration completion boundary. */
        static bool IsLevelReady(const SDK::ULevel* level);
        /** Routes the borrowed level without an actor limit and returns its native completion state. */
        static bool RouteActorInitialization(SDK::ULevel* level);
        /** Returns this borrowed level's native routing completion state without changing initialization flags. */
        static bool IsActorInitializationComplete(const SDK::ULevel* level);
        /** Finds uniquely eligible atmospheric suns in the caller's full borrowed private-world level snapshot. */
        static AtmosphericSunDiscovery DiscoverAtmosphericSun(SDK::UWorld* privateWorld,
            const std::vector<SDK::ULevel*>& residentLevels, bool requireRenderState);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Returns borrowed components through native traversal; callers consume them within the observation lifetime. */
        static std::vector<SDK::UActorComponent*> GetActorComponentsForDiagnostics(const SDK::AActor* actor);
        /** Returns initialization counts and copied directional-light details for one private resident level. */
        static ActorInitializationDiagnostics GetActorInitializationDiagnostics(const SDK::ULevel* level,
            const SDK::UWorld* privateWorld);
#endif
        /** Preserves the native component creation guard for a missing or tearing-down world. */
        static bool CanCreateComponentInWorld(const SDK::UWorld* world);
        /** Observes native component registration when the neutral SDK omits the inline query. */
        static bool IsComponentRegistered(const SDK::UActorComponent* component);
        /** Observes real registration and render-state creation for a required representative component. */
        static bool IsComponentReady(const SDK::UActorComponent* component);
        /** Finds directly owned Niagara components using genuine UE traversal and class identity. */
        static std::vector<NiagaraComponentCandidate> FindResidentNiagaraComponents(
            const SDK::UWorld* world, const std::vector<SDK::ULevel*>& residentLevels,
            const SDK::AActor* excludedActor);
        /** Revalidates one borrowed Niagara component against the retained private resident graph. */
        static bool IsResidentNiagaraComponent(const SDK::UWorld* world, const SDK::AActor* excludedActor,
            const std::vector<SDK::ULevel*>& residentLevels, const SDK::UActorComponent* component);
        /** Writes genuine source arrays before registration; failureReason receives static rejection text on false. */
        static bool ConfigureSource(SDK::UWorldPartitionStreamingSourceComponent* source,
            const PrivateStreamingDefinition& definition, const char** failureReason);
        /** Copies exact-bound query results and retains no runtime cell UObject pointers. */
        static bool DiscoverRequiredCells(SDK::UWorld* world, SDK::UWorldPartition* partition,
            const ITerrainDataProvider::Bounds& bounds, const PrivateStreamingDefinition& definition,
            const std::vector<StreamingName>& effectiveDataLayers, StreamingName levelStreamingPropertyName,
            StreamingName levelStreamingClassName, CellDiscoveryResult& result);
        /** Returns the partition-owned streaming policy using the instruction-decoded member displacement. */
        static SDK::UObject* ResolveStreamingPolicy(SDK::UWorldPartition* partition, std::uint32_t offset);
        /** Starts an RHI-thread fence covering preceding native cleanup submissions. */
        void BeginFence();
        /** Returns true only after native fence completion and destruction; inactive is already complete. */
        bool PollFence();
        /** Explicit shutdown-only wait for this genuine native fence, followed by completion/destruction observation. */
        bool WaitFence();
        /** Reports native fence ownership, independently of logical readiness/cancellation. */
        bool HasFence() const noexcept;
    private:
        /** Resolves Niagara's SDK component class in the SDK-only session translation unit. */
        static const SDK::UClass* ResolveNiagaraComponentClass();
        /** Confirms a borrowed component still appears in its owner's native component set. */
        static bool IsComponentInOwnerSet(const AActor* actor, const UActorComponent* component);
        /** Appends an actor's native-owned components as opaque SDK identities. */
        static void AppendOwnedComponents(const AActor* actor,
            std::vector<SDK::UActorComponent*>& components);
        /** Appends Niagara candidates from actors directly owned by one initialized resident level. */
        static void AppendNiagaraComponentsFromLevel(const ULevel* level, const AActor* excludedActor,
            const SDK::UClass* niagaraClass,
            std::vector<SDK::UActorComponent*>& ownedComponents,
            std::vector<NiagaraComponentCandidate>& candidates);
        /** Resolves the typed SDK class once before the native component traversal. */
        static const SDK::UClass* ResolveDirectionalLightClass();
        /** Checks one borrowed SDK component against the pre-resolved directional class. */
        static bool IsDirectionalLightComponent(const SDK::UActorComponent* component,
            const SDK::UClass* directionalLightClass);
        /** Checks generated SDK atmosphere-sun properties after native ownership and readiness validation. */
        static bool IsAtmosphericSunComponent(const SDK::UDirectionalLightComponent* light);
        /** Counts eligible suns on one directly owned actor using its native component inventory. */
        static void CountAtmosphericSunComponents(const UWorld* privateWorld, const ULevel* level,
            const AActor* actor, const SDK::UClass* directionalLightClass,
            const std::vector<SDK::UActorComponent*>& components, bool requireRenderState,
            AtmosphericSunDiscovery& discovery);
        /** Checks the retained native ownership chain and excludes class defaults and archetypes. */
        static bool HasExclusivePrivateWorldOwnership(const UWorld* privateWorld, const ULevel* level,
            const AActor* actor, const UActorComponent* component);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Formats a matched light from borrowed SDK objects and copied native ownership observations. */
        static void AppendDirectionalLightDiagnostic(ActorInitializationDiagnostics::DirectionalLightRecord& record,
            const SDK::UWorld* privateWorld, const SDK::ULevel* level, const SDK::AActor* actor,
            const SDK::UActorComponent* component, bool exclusivelyPrivate, bool registered, bool renderState);
        /** Formats identifying object paths and copied native ownership observations. */
        static void AppendDirectionalLightIdentity(std::string& detail, const SDK::UWorld* privateWorld,
            const SDK::ULevel* level, const SDK::AActor* actor, const SDK::UActorComponent* component,
            const SDK::UDirectionalLightComponent* light, bool exclusivelyPrivate, bool registered,
            bool renderState);
        /** Formats copied lighting, transform, shadow and atmosphere properties. */
        static void AppendDirectionalLightProperties(std::string& detail,
            const SDK::UDirectionalLightComponent* light);
        /** Formats component transform and basic photometric values. */
        static void AppendDirectionalLightPhotometricProperties(std::string& detail,
            const SDK::UDirectionalLightComponent* light);
        /** Formats directional shadow, channel and atmosphere-sun settings. */
        static void AppendDirectionalLightShadowProperties(std::string& detail,
            const SDK::UDirectionalLightComponent* light);
        /** Returns the diagnostic label for one SDK light intensity unit. */
        static const char* GetDirectionalLightIntensityUnitName(const SDK::UDirectionalLightComponent* light);
        /** Returns the diagnostic label for one SDK component mobility. */
        static const char* GetDirectionalLightMobilityName(const SDK::UDirectionalLightComponent* light);
#endif
        /** Builds the native source query using provider grids, the conservative sphere and copied layer names. */
        static void ConfigureCellQuery(void* querySource, const PrivateStreamingDefinition& definition,
            const std::vector<StreamingName>& effectiveDataLayers);
        /** Runs the required policy query into a caller-owned native output array. */
        static bool QueryRuntimeHash(const void* policy, const void* querySources, void* candidates);
        /** Applies effective Data Layer, HLOD and exact 3D bounds filters before copying package FNames. */
        static bool CopyRequiredCells(const void* context, const void* candidates,
            const ITerrainDataProvider::Bounds& bounds, const FName& levelStreamingPropertyName,
            const FName& levelStreamingClassName, CellDiscoveryResult& result);
        /** Filters one borrowed native query candidate and copies its exact streaming identity pair. */
        static bool CopyRequiredCell(const void* context, const IWorldPartitionCell* candidate,
            const ITerrainDataProvider::Bounds& bounds, const FName& levelStreamingPropertyName,
            const FName& levelStreamingClassName, CellDiscoveryResult& result);
        /** Validates runtime data bounds and copies the native source/destination pair for an intersecting cell. */
        static bool CopyIntersectingCellIdentity(const IWorldPartitionCell* candidate,
            const UWorldPartitionRuntimeCell* cell, const ITerrainDataProvider::Bounds& bounds,
            const FName& levelStreamingPropertyName, const FName& levelStreamingClassName,
            CellDiscoveryResult& result);
        /** Reads a runtime cell's reflected streaming object without retaining the UObject pointer. */
        static ULevelStreaming* ResolveCellLevelStreaming(const UWorldPartitionRuntimeCell* cell,
            const FName& propertyName, const FName& className);
        /** Copies a native FName after validating the positive signed comparison-index contract. */
        static bool CopyPackageIdentity(const FName& nativeName, StreamingName& identity);
        /** Contains genuine-sized native placement storage, never a substitute fence representation. */
        struct State;
        std::unique_ptr<State> state_;
    };
}
#endif
