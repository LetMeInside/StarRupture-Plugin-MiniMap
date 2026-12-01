// Bridges private streaming, actor routing, diagnostics and render-fence ownership through genuine UE types.
#if defined(MODLOADER_CLIENT_BUILD)
#include "Native/PrivateStreamingUEConfiguration.h"
#include "CoreMinimal.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Components/ActorComponent.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "WorldPartition/WorldPartitionSubsystem.h"
#include "Misc/Timeout.h"
#include "RenderCommandFence.h"
#include "PrivateWorldNative.h"
#include "PrivateStreamingDefinition.h"
#include "Native/NativeApi.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <utility>
#endif
#include <exception>
#include <cstddef>
#include <chrono>
#include <cmath>

namespace Services::Map::Terrain::Capture
{

    /** Uses actual constructor/destructor bindings on storage for the genuine FRenderCommandFence type. */
    struct PrivateWorldNative::State final
    {
        alignas(FRenderCommandFence) std::byte Storage[sizeof(FRenderCommandFence)]{};
        bool Active = false;
        static_assert(sizeof(FRenderCommandFence) == 8 && alignof(FRenderCommandFence) == 8);
        static_assert(sizeof(ULevel) == 1008 && offsetof(ULevel, OwningWorld) == 192);
        static_assert(offsetof(ULevel, Actors) == 160 && sizeof(UActorComponent) == 184);
        static_assert(sizeof(TOptional<const UE::FTimeout>) == 24);
        static_assert(UE_WITH_REMOTE_OBJECT_HANDLE == 0 && UE_ENABLE_ARRAY_SLACK_TRACKING == 0);
    };

    /** Does not construct a native fence until submissions actually exist. */
    PrivateWorldNative::PrivateWorldNative() : state_(std::make_unique<State>()) {}

    /** Prevents silent release of an unretired native task/fence reference. */
    PrivateWorldNative::~PrivateWorldNative()
    {
        if (state_->Active)
            std::terminate();
    }

    /** Converts the validated complete subsystem to the receiver expected by the resolved virtual entry. */
    void PrivateWorldNative::AdvancePartition(SDK::UWorldPartitionSubsystem* subsystem)
    {
        auto* nativeSubsystem = reinterpret_cast<::UWorldPartitionSubsystem*>(subsystem);
        auto* streamingInterface = static_cast<::IStreamingWorldSubsystemInterface*>(nativeSubsystem);
        MiniMapNative::Get()->captureAdmission.updatePartition(streamingInterface);
    }

    /** Restores the exact native overload at the isolated ABI boundary. */
    void PrivateWorldNative::AdvanceLevels(SDK::UWorld* world)
    {
        using Update = void(::UWorld*, const TOptional<const UE::FTimeout>&);
        const TOptional<const UE::FTimeout> timeout;
        reinterpret_cast<Update*>(MiniMapNative::Get()->captureAdmission.updateLevels)(
            reinterpret_cast<::UWorld*>(world), timeout);
    }

    /** Requests only native per-world visibility drainage after observed private package requests were waited. */
    void PrivateWorldNative::FlushVisibility(SDK::UWorld* world)
    {
        using Flush = void(::UWorld*, EFlushLevelStreamingType);
        reinterpret_cast<Flush*>(MiniMapNative::Get()->captureAdmission.flushVisibility)(
            reinterpret_cast<::UWorld*>(world), EFlushLevelStreamingType::Visibility);
    }

    /** Visibility is checked together with completed registration, never as a completion-only shortcut. */
    bool PrivateWorldNative::IsLevelReady(const SDK::ULevel* level)
    {
        const auto* nativeLevel = reinterpret_cast<const ULevel*>(level);
        // Native AddToWorld destroys its async registration context before completing visibility.
        return nativeLevel && nativeLevel->bAreComponentsCurrentlyRegistered && nativeLevel->bIsVisible;
    }

    /** Runs unrestricted native actor routing for an eligible level and reads its completion state. */
    bool PrivateWorldNative::RouteActorInitialization(SDK::ULevel* level)
    {
        auto* nativeLevel = reinterpret_cast<ULevel*>(level);
        if (!nativeLevel)
            return false;
        if (nativeLevel->IsFinishedRouteActorInitialization())
            return true;
        using Route = void(::ULevel*, std::int32_t);
        const auto route = reinterpret_cast<Route*>(
            MiniMapNative::Get()->captureAdmission.routeActorInitialize);
        // UE treats a nonpositive count as full processing. BeginPlay remains gated by the owning world.
        route(nativeLevel, 0);
        return nativeLevel->IsFinishedRouteActorInitialization();
    }

    /** Reads only ULevel's native routing completion state. */
    bool PrivateWorldNative::IsActorInitializationComplete(const SDK::ULevel* level)
    {
        const auto* nativeLevel = reinterpret_cast<const ULevel*>(level);
        return nativeLevel && nativeLevel->IsFinishedRouteActorInitialization();
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Collects initialized-state counts and copied directional-light values without changing components. */
    PrivateWorldNative::ActorInitializationDiagnostics
        PrivateWorldNative::GetActorInitializationDiagnostics(const SDK::ULevel* level,
            const SDK::UWorld* privateWorld)
    {
        ActorInitializationDiagnostics diagnostics;
        const auto* nativeLevel = reinterpret_cast<const ULevel*>(level);
        if (!nativeLevel)
            return diagnostics;
        const auto* nativePrivateWorld = reinterpret_cast<const UWorld*>(privateWorld);
        const auto* directionalLightClass = ResolveDirectionalLightClass();
        diagnostics.DirectionalLightTypeResolved = directionalLightClass != nullptr;
        std::vector<SDK::UActorComponent*> ownedComponents;
        for (const auto& actorReference : nativeLevel->Actors)
        {
            const AActor* nativeActor = actorReference.Get();
            if (!nativeActor)
                continue;
            ++diagnostics.ActorCount;
            if (nativeActor->IsActorInitialized())
                ++diagnostics.InitializedActorCount;
            ownedComponents.clear();
            AppendOwnedComponents(nativeActor, ownedComponents);
            for (const auto* component : ownedComponents)
            {
                if (!component)
                    continue;
                ++diagnostics.ComponentCount;
                const auto* nativeComponent = reinterpret_cast<const UActorComponent*>(component);
                if (nativeComponent->HasBeenInitialized())
                    ++diagnostics.InitializedComponentCount;
                const auto* sdkComponent = reinterpret_cast<const SDK::UActorComponent*>(nativeComponent);
                if (!IsDirectionalLightComponent(sdkComponent, directionalLightClass))
                    continue;
                const bool exclusivelyPrivate = HasExclusivePrivateWorldOwnership(nativePrivateWorld, nativeLevel,
                    nativeActor, nativeComponent);
                ActorInitializationDiagnostics::DirectionalLightRecord record;
                AppendDirectionalLightDiagnostic(record,
                    reinterpret_cast<const SDK::UWorld*>(nativePrivateWorld),
                    reinterpret_cast<const SDK::ULevel*>(nativeLevel),
                    reinterpret_cast<const SDK::AActor*>(nativeActor), sdkComponent, exclusivelyPrivate,
                    nativeComponent->IsRegistered(), nativeComponent->IsRenderStateCreated());
                diagnostics.DirectionalLights.push_back(std::move(record));
            }
        }
        return diagnostics;
    }

    /** Rechecks the native ownership chain, registration and render state before changing a candidate. */
    bool PrivateWorldNative::IsDirectionalLightCandidateReadyInPrivateWorld(const SDK::UWorld* retainedWorld,
        const ActorInitializationDiagnostics::DirectionalLightRecord& candidate)
    {
        const auto* nativeRetainedWorld = reinterpret_cast<const UWorld*>(retainedWorld);
        const auto* nativeCandidateWorld = reinterpret_cast<const UWorld*>(candidate.CandidateWorld);
        const auto* nativeLevel = reinterpret_cast<const ULevel*>(candidate.CandidateLevel);
        const auto* nativeActor = reinterpret_cast<const AActor*>(candidate.CandidateActor);
        const auto* nativeComponent = reinterpret_cast<const UActorComponent*>(candidate.CandidateComponent);
        return nativeCandidateWorld == nativeRetainedWorld &&
            HasExclusivePrivateWorldOwnership(nativeCandidateWorld, nativeLevel, nativeActor, nativeComponent) &&
            nativeComponent->IsRegistered() && nativeComponent->IsRenderStateCreated();
    }

    /** Requires direct ownership by this private world's level and excludes templates and archetypes. */
    bool PrivateWorldNative::HasExclusivePrivateWorldOwnership(const UWorld* privateWorld, const ULevel* level,
        const AActor* actor, const UActorComponent* component)
    {
        return privateWorld && level && actor && component && level->OwningWorld == privateWorld &&
            actor->GetOuter() == level && component->GetOwner() == actor && component->GetOuter() == actor &&
            !actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) &&
            !component->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject);
    }
#endif

    /** Checks the native world state before direct component construction or registration. */
    bool PrivateWorldNative::CanCreateComponentInWorld(const SDK::UWorld* world)
    {
        const auto* nativeWorld = reinterpret_cast<const UWorld*>(world);
        return nativeWorld && !nativeWorld->bIsTearingDown;
    }

    /** Reads the genuine component registration state through the isolated Engine-header boundary. */
    bool PrivateWorldNative::IsComponentRegistered(const SDK::UActorComponent* component)
    {
        const auto* nativeComponent = reinterpret_cast<const UActorComponent*>(component);
        return nativeComponent && nativeComponent->IsRegistered();
    }

    /** Requires both registration and actual render-state creation for the configured scene component. */
    bool PrivateWorldNative::IsComponentReady(const SDK::UActorComponent* component)
    {
        const auto* nativeComponent = reinterpret_cast<const UActorComponent*>(component);
        return nativeComponent && nativeComponent->IsRegistered() && nativeComponent->IsRenderStateCreated();
    }

    /** Finds components of the loaded Niagara class in registered private resident levels. */
    std::vector<PrivateWorldNative::NiagaraComponentCandidate>
        PrivateWorldNative::FindResidentNiagaraComponents(const SDK::UWorld* world,
            const std::vector<SDK::ULevel*>& residentLevels, const SDK::AActor* excludedActor)
    {
        std::vector<NiagaraComponentCandidate> candidates;
        const auto* nativeWorld = reinterpret_cast<const UWorld*>(world);
        const auto* nativeExcludedActor = reinterpret_cast<const AActor*>(excludedActor);
        const SDK::UClass* niagaraClass = ResolveNiagaraComponentClass();
        if (!nativeWorld || !niagaraClass)
            return candidates;
        std::vector<SDK::UActorComponent*> ownedComponents;
        for (const SDK::ULevel* sdkLevel : residentLevels)
        {
            const ULevel* level = reinterpret_cast<const ULevel*>(sdkLevel);
            if (!level || level->OwningWorld != nativeWorld ||
                !IsLevelReady(reinterpret_cast<const SDK::ULevel*>(level)) ||
                !IsActorInitializationComplete(reinterpret_cast<const SDK::ULevel*>(level)))
                continue;
            AppendNiagaraComponentsFromLevel(level, nativeExcludedActor, niagaraClass,
                ownedComponents, candidates);
        }
        return candidates;
    }

    /** Revalidates one borrowed component's class and ownership chain immediately before SDK calls. */
    bool PrivateWorldNative::IsResidentNiagaraComponent(const SDK::UWorld* world,
        const SDK::AActor* excludedActor, const std::vector<SDK::ULevel*>& residentLevels,
        const SDK::UActorComponent* component)
    {
        const auto* nativeWorld = reinterpret_cast<const UWorld*>(world);
        const auto* nativeExcludedActor = reinterpret_cast<const AActor*>(excludedActor);
        const auto* nativeComponent = reinterpret_cast<const UActorComponent*>(component);
        const SDK::UClass* niagaraClass = ResolveNiagaraComponentClass();
        if (!nativeWorld || !nativeComponent || !niagaraClass || !nativeComponent->IsRegistered() ||
            !nativeComponent->IsRenderStateCreated() ||
            !nativeComponent->IsA(reinterpret_cast<const UClass*>(niagaraClass)))
            return false;
        const AActor* actor = nativeComponent->GetOwner();
        if (!actor || actor == nativeExcludedActor || nativeComponent->GetOuter() != actor ||
            actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
            return false;
        const UObject* actorOuter = actor->GetOuter();
        const ULevel* level = nullptr;
        for (const SDK::ULevel* residentLevel : residentLevels)
        {
            if (reinterpret_cast<const UObject*>(residentLevel) == actorOuter)
            {
                level = reinterpret_cast<const ULevel*>(residentLevel);
                break;
            }
        }
        if (!level || actor->GetOuter() != level || level->OwningWorld != nativeWorld)
            return false;
        if (!IsComponentInOwnerSet(actor, nativeComponent))
            return false;
        return IsLevelReady(reinterpret_cast<const SDK::ULevel*>(level)) &&
            IsActorInitializationComplete(reinterpret_cast<const SDK::ULevel*>(level));
    }

    /** Searches only the validated owning actor's native component set. */
    bool PrivateWorldNative::IsComponentInOwnerSet(const AActor* actor, const UActorComponent* component)
    {
        for (const UActorComponent* ownedComponent : const_cast<AActor*>(actor)->GetComponents())
        {
            if (ownedComponent == component)
                return true;
        }
        return false;
    }

    /** Adds one private level's matching component candidates using native actor-owned enumeration. */
    void PrivateWorldNative::AppendNiagaraComponentsFromLevel(const ULevel* level,
        const AActor* excludedActor, const SDK::UClass* niagaraClass,
        std::vector<SDK::UActorComponent*>& ownedComponents,
        std::vector<NiagaraComponentCandidate>& candidates)
    {
        for (const auto& actorReference : level->Actors)
        {
            const AActor* actor = actorReference.Get();
            if (!actor || actor == excludedActor || actor->GetOuter() != level ||
                actor->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
                continue;
            ownedComponents.clear();
            AppendOwnedComponents(actor, ownedComponents);
            for (const auto* sdkComponent : ownedComponents)
            {
                const auto* component = reinterpret_cast<const UActorComponent*>(sdkComponent);
                if (!component || component->GetOwner() != actor || component->GetOuter() != actor ||
                    component->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) ||
                    !component->IsA(reinterpret_cast<const UClass*>(niagaraClass)))
                    continue;
                candidates.push_back({const_cast<SDK::UActorComponent*>(sdkComponent),
                    component->IsRegistered(), component->IsRenderStateCreated()});
            }
        }
    }

    /** Reuses the native actor-owned component set and exposes only opaque SDK identities. */
    void PrivateWorldNative::AppendOwnedComponents(const AActor* actor,
        std::vector<SDK::UActorComponent*>& components)
    {
        if (!actor)
            return;
        for (UActorComponent* component : const_cast<AActor*>(actor)->GetComponents())
        {
            if (component)
                components.push_back(reinterpret_cast<SDK::UActorComponent*>(component));
        }
    }

    /** Allocates native-owned grid/shape arrays with the engine allocator, never an SDK container allocator. */
    bool PrivateWorldNative::ConfigureSource(SDK::UWorldPartitionStreamingSourceComponent* source,
        const PrivateStreamingDefinition& definition, const char** failureReason)
    {
        static_assert(sizeof(UWorldPartitionStreamingSourceComponent) == 280);
        static_assert(offsetof(UWorldPartitionStreamingSourceComponent, TargetGrids) == 200);
        static_assert(offsetof(UWorldPartitionStreamingSourceComponent, Shapes) == 256);
        static_assert(sizeof(FStreamingSourceShape) == 72);
        if (failureReason)
            *failureReason = nullptr;
        auto* nativeSource = reinterpret_cast<UWorldPartitionStreamingSourceComponent*>(source);
        if (!nativeSource)
        {
            if (failureReason)
                *failureReason = "PrivateWorldNative::ConfigureSource received a null source component.";
            return false;
        }
        if (nativeSource->IsRegistered())
        {
            if (failureReason)
                *failureReason = "PrivateWorldNative::ConfigureSource requires the source component to be unregistered.";
            return false;
        }
        if (definition.TargetGrids.empty())
        {
            if (failureReason)
                *failureReason = "PrivateWorldNative::ConfigureSource received no target grids.";
            return false;
        }
        nativeSource->TargetGrids.Reset();
        for (const auto& grid : definition.TargetGrids)
            nativeSource->TargetGrids.Add(FName::CreateFromDisplayId(
                FNameEntryId::FromUnstableInt(grid.ComparisonIndex), grid.Number));
        nativeSource->Shapes.Reset();
        FStreamingSourceShape shape;
        shape.bUseGridLoadingRange = false;
        shape.Radius = definition.Radius;
        nativeSource->Shapes.Add(shape);
        return true;
    }

    /** Reuses the existing native fence bindings and the genuine enum value for RHI submission retirement. */
    void PrivateWorldNative::BeginFence()
    {
        if (state_->Active)
            std::terminate();
        const auto& texture = MiniMapNative::Get()->texture;
        texture.renderFenceConstruct(state_->Storage);
        state_->Active = true;
        texture.renderFenceBegin(state_->Storage, static_cast<int32>(FRenderCommandFence::ESyncDepth::RHIThread));
    }

    /** Destroys the fence only following its real native completion acknowledgement. */
    bool PrivateWorldNative::PollFence()
    {
        if (!state_->Active)
            return true;
        const auto& texture = MiniMapNative::Get()->texture;
        if (!texture.renderFencePoll(state_->Storage))
            return false;
        texture.renderFenceDestroy(state_->Storage);
        state_->Active = false;
        return true;
    }

    /** Uses the engine's actual scoped fence wait rather than a fixed delay or polling loop. */
    bool PrivateWorldNative::WaitFence()
    {
        if (state_->Active)
            MiniMapNative::Get()->captureAdmission.waitRenderFence(state_->Storage, false);
        return PollFence();
    }

    /** Keeps native fence ownership separate from logical request state. */
    bool PrivateWorldNative::HasFence() const noexcept { return state_->Active; }
}
#endif
