// Declares the narrow StarRupture adapters for reusable Building capture operations.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Buildings/BuildingMapNativeIntegration.h>

#include <cstddef>
#include <cstdint>

namespace MiniMapBuildingMapNative::Host
{
    class StarRuptureBuildingSpriteReadbackBindings;

    /** Publishes callbacks that marshal renderer-owned operations to MiniMap's existing NativeApi and SDK. */
    class StarRuptureBuildingSpriteRendererBindings final
    {
    public:
        /** Returns a complete table only while its NativeApi context and required operations are available. */
        static MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteRendererBindings Create();

    private:
        friend class StarRuptureBuildingSpriteReadbackBindings;
        /** Checks the lifetime and completeness of the captured NativeApi table. */
        static bool IsAvailable(void* context);
        /** Checks the existing game-thread predicate without adding another thread source. */
        static bool IsGameThread(void* context);
        /** Resolves a resident SDK object synchronously through the current metadata table. */
        static bool FindResidentObject(void* context, void* classType,
            const wchar_t* objectPath, bool exact, void** object);
        /** Applies the generated SDK class ancestry wrapper to the supplied class values. */
        static bool IsClassChildOf(void* context, void* childClass, void* parentClass);
        /** Creates the private world with the original native initialization values. */
        static void* CreateWorld(void* context, std::int32_t worldType, bool transactional,
            bool nameIsNone, std::uintptr_t outer, bool shouldHandle,
            std::int32_t worldTypeForInitialization,
            const MiniMapLib::Services::Map::Buildings::Capture::BuildingWorldInitialization& values,
            bool createPhysicsScene);
        /** Initializes one created world with the original by-value native structure. */
        static void InitializeWorld(void* context, void* world,
            const MiniMapLib::Services::Map::Buildings::Capture::BuildingWorldInitialization& values);
        /** Forwards the renderer's existing world component update flags. */
        static void UpdateWorldComponents(void* context, void* world,
            bool reattach, bool updateCollision, void* contextObject);
        /** Cleans up the private world using its existing native arguments. */
        static void CleanupWorld(void* context, void* world, bool sessionEnded,
            bool cleanupResources, std::uintptr_t objectToModify);
        /** Spawns one object through the already resolved SDK-compatible wrapper. */
        static void* SpawnObject(void* context, void* objectClass, void* outer);
        /** Applies the renderer-selected flags to one SDK object. */
        static void SetObjectFlags(void* context, void* object, std::uint32_t flags);
        /** Adds the explicit native root required by the existing renderer ownership policy. */
        static void RetainObject(void* context, void* object);
        /** Releases one native root through the existing guarded wrapper. */
        static void ReleaseObject(void* context, void* object);
        /** Begins deferred actor spawning with the supplied transform and collision policy. */
        static void* BeginDeferredActorSpawn(void* context, void* world, void* actorClass,
            const MiniMapLib::Services::Map::Buildings::Capture::BuildingActorSpawnTransform& transform,
            bool alwaysSpawn, bool multiplyWithRoot);
        /** Finishes deferred actor spawning with the supplied transform policy. */
        static void* FinishActorSpawning(void* context, void* actor,
            const MiniMapLib::Services::Map::Buildings::Capture::BuildingActorSpawnTransform& transform,
            bool multiplyWithRoot);
        /** Calls the generated actor-bounds wrapper and copies its vector outputs. */
        static void GetActorBounds(void* context, const void* actor,
            double center[3], double extent[3]);
        /** Destroys one actor through the resolved native wrapper. */
        static bool DestroyActor(void* context, void* actor, bool netForce,
            bool shouldModifyLevel);
        /** Registers one component with the exact existing world and transform. */
        static void RegisterComponent(void* context, void* component, void* world,
            void* relativeTransform);
        /** Unregisters one component through the resolved native wrapper. */
        static void UnregisterComponent(void* context, void* component);
        /** Destroys one component while preserving the original child-promotion flag. */
        static void DestroyComponent(void* context, void* component, bool promoteChildren);
        /** Marshals neutral vector values to the generated location/rotation wrapper. */
        static void SetWorldLocationAndRotation(void* context, void* sceneComponent,
            const double location[3], const double rotationDegrees[3], bool sweep,
            void* sweepHitResult, bool teleport);
        /** Converts the selected show flags to generated SDK values for one synchronous call. */
        static void SetShowFlagSettings(void* context, void* captureComponent,
            const MiniMapLib::Services::Map::Buildings::Capture::BuildingShowFlagSetting* settings,
            std::size_t count);
        /** Initializes the target through the current resolved native function. */
        static void InitializeRenderTarget(void* context, void* renderTarget,
            std::uint32_t width, std::uint32_t height, std::uint8_t format,
            bool forceLinearGamma);
        /** Returns the game-thread borrowed resource used by the existing readback handoff. */
        static void* GetRenderTargetResource(void* context, void* renderTarget);
        /** Invokes the generated scene-capture wrapper; return does not imply GPU completion. */
        static void CaptureScene(void* context, void* captureComponent);
        /** Constructs the native renderer fence in library-owned storage. */
        static void ConstructRenderFence(void* context, void* storage);
        /** Begins the renderer fence with the original callsite argument. */
        static void BeginRenderFence(void* context, void* storage, std::int32_t callsite);
        /** Polls the native renderer fence without substituting readback completion. */
        static bool PollRenderFence(void* context, const void* storage);
        /** Waits on the native renderer fence only at the existing retirement boundary. */
        static void WaitRenderFence(void* context, void* storage, bool processGameThreadTasks);
        /** Destroys the native renderer fence after the library proves retirement. */
        static void DestroyRenderFence(void* context, void* storage);
        /** Borrows MiniMap's logger for a synchronous library logging operation. */
        static MiniMapLib::Services::ILog* GetLogger(void* context);
    };
}
#endif
