// Typed native prerequisites for private streaming progression and early unregistration.
// This non-owning binding group is mandatory before any MiniMap plugin consumer is initialized.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <cstdint>
namespace SDK
{
    class UObject;
    class UPackage;
    class UWorld;
    class ULevel;
    class UWorldSubsystem;
    class UWorldPartition;
    class UWorldPartitionSubsystem;
}
class UWorldPartition;
class IStreamingWorldSubsystemInterface;
template<typename Signature> class TFunctionRef;

namespace MiniMapNative
{
    /** Borrows resolved engine entry points for one NativeApi binding lifetime.
     * Consumers own the session; completeness does not prove runtime readiness or resource retirement.
     */
    struct CaptureAdmissionApi final
    {
        using ShouldCreateSubsystem = bool(const SDK::UWorldSubsystem*, SDK::UObject*);
        using WorldPredicate = bool(const SDK::UWorld*);
        using FindWorldInPackage = SDK::UWorld*(SDK::UPackage*);
        using PartitionPredicate = bool(const SDK::UWorldPartition*);
        using UninitializePartition = void(SDK::UWorldPartition*);
        using EnumeratePartitions = void(SDK::UWorldPartitionSubsystem*, TFunctionRef<bool(::UWorldPartition*)>);
        using ForceUnload = void(SDK::UWorld*, bool);
        // The resolved virtual entry receives the secondary streaming interface subobject.
        using UpdatePartition = void(::IStreamingWorldSubsystemInterface*);
        using UpdateLevels = void(); // Transport only; the UE bridge restores the genuine TOptional signature.
        using WorldAction = void(SDK::UWorld*);
        using RouteActorInitialize = void(SDK::ULevel*, std::int32_t);
        using FlushVisibility = void(); // Restored to the genuine enum signature in the UE-only bridge.
        using WaitRenderFence = void(const void*, bool);
        using QuerySourceConstructor = void*(void*);
        using QuerySourceDestructor = void(void*);
        using HLODEnabled = bool();

        ShouldCreateSubsystem* shouldCreateSubsystem = nullptr;
        WorldPredicate* isGameWorld = nullptr;
        WorldPredicate* isPreviewWorld = nullptr;
        FindWorldInPackage* findWorldInPackage = nullptr;
        PartitionPredicate* isPartitionInitialized = nullptr;
        UninitializePartition* uninitializePartition = nullptr;
        EnumeratePartitions* enumeratePartitions = nullptr;
        ForceUnload* forceUnload = nullptr;
        UpdatePartition* updatePartition = nullptr;
        UpdateLevels* updateLevels = nullptr;
        WorldAction* sendEndOfFrame = nullptr;
        RouteActorInitialize* routeActorInitialize = nullptr;
        FlushVisibility* flushVisibility = nullptr;
        WaitRenderFence* waitRenderFence = nullptr;
        // These mandatory addresses are converted to UE-native signatures only in the UE-aware bridge.
        std::uintptr_t worldPartitionQuery = 0;
        QuerySourceConstructor* querySourceConstructor = nullptr;
        QuerySourceDestructor* querySourceDestructor = nullptr;
        std::uint32_t streamingPolicyOffset = 0;
        std::uint32_t runtimeCellDataOffset = 0;
        HLODEnabled* isHLODEnabled = nullptr;
        // Keep the hidden-return and native enum signatures out of this transport header.
        std::uintptr_t createStreamingContext = 0;
        std::uintptr_t effectiveCellState = 0;
        WorldPredicate* visibilityPending = nullptr;
        WorldPredicate* hasEndOfFrameUpdates = nullptr;
        PartitionPredicate* canStream = nullptr;
        PartitionPredicate* serverStreamingEnabled = nullptr;
        PartitionPredicate* serverStreamingOutEnabled = nullptr;

        /** Returns the first missing published admission function, or null when complete. */
        const char* FirstMissingBindingName() const noexcept
        {
            if (!shouldCreateSubsystem) return "shouldCreateSubsystem";
            if (!isGameWorld) return "isGameWorld";
            if (!isPreviewWorld) return "isPreviewWorld";
            if (!findWorldInPackage) return "findWorldInPackage";
            if (!isPartitionInitialized) return "isPartitionInitialized";
            if (!uninitializePartition) return "uninitializePartition";
            if (!enumeratePartitions) return "enumeratePartitions";
            if (!forceUnload) return "forceUnload";
            if (!updatePartition) return "updatePartition";
            if (!updateLevels) return "updateLevels";
            if (!sendEndOfFrame) return "sendEndOfFrame";
            if (!routeActorInitialize) return "routeActorInitialize";
            if (!visibilityPending) return "visibilityPending";
            if (!canStream) return "canStream";
            if (!serverStreamingEnabled) return "serverStreamingEnabled";
            if (!serverStreamingOutEnabled) return "serverStreamingOutEnabled";
            if (!flushVisibility) return "flushVisibility";
            if (!waitRenderFence) return "waitRenderFence";
            if (!hasEndOfFrameUpdates) return "hasEndOfFrameUpdates";
            if (!worldPartitionQuery) return "worldPartitionQuery";
            if (!querySourceConstructor) return "querySourceConstructor";
            if (!querySourceDestructor) return "querySourceDestructor";
            if (!streamingPolicyOffset) return "streamingPolicyOffset";
            if (!runtimeCellDataOffset) return "runtimeCellDataOffset";
            if (!isHLODEnabled) return "isHLODEnabled";
            if (!createStreamingContext) return "createStreamingContext";
            if (!effectiveCellState) return "effectiveCellState";
            return nullptr;
        }

        /** Reports whether every admission prerequisite was published together. */
        bool IsComplete() const noexcept
        {
            return FirstMissingBindingName() == nullptr;
        }
    };
}
#endif
