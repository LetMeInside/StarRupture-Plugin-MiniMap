// Marshals reusable Building capture operations through the validated MiniMap NativeApi and generated SDK.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureBuildingSpriteRendererBindings.h"
#include "StarRuptureBuildingSpriteReadbackBindings.h"
#include "Native/NativeApi.h"
#include "Native/ResidentMetadata.h"
#include "Native/RHITextureAcquisition.h"
#include "Services/Log.h"
#include <Engine_classes.hpp>
#include <Engine_parameters.hpp>

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <limits>
#include <type_traits>

namespace MiniMapBuildingMapNative::Host
{
static_assert(sizeof(void*) == 0x08);
	static_assert(sizeof(decltype(SDK::UActorComponent::PrimaryComponentTick)) == 0x30);
	static_assert(sizeof(decltype(SDK::UActorComponent::bReplicates)) == 0x01);
	static_assert(sizeof(decltype(SDK::UActorComponent::bAutoActivate)) == 0x01);
	static_assert(sizeof(decltype(SDK::UActorComponent::bCanEverAffectNavigation)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneComponent::Mobility)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::EComponentMobility>, uint8_t>);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::Intensity)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::ULightComponentBase::LightColor)) == 0x04);
	static_assert(std::is_same_v<decltype(SDK::ULightComponentBase::LightColor), SDK::FColor>);
	static_assert(sizeof(SDK::FColor) == 0x04);
	static_assert(alignof(SDK::FColor) == 0x04);
	static_assert(offsetof(SDK::FColor, B) == 0x00);
	static_assert(offsetof(SDK::FColor, G) == 0x01);
	static_assert(offsetof(SDK::FColor, R) == 0x02);
	static_assert(offsetof(SDK::FColor, A) == 0x03);
	static_assert(sizeof(decltype(SDK::FColor::B)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::G)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::R)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::A)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::ULightComponent::bUseTemperature)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::bAffectsWorld)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastStaticShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastDynamicShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::bAffectTranslucentLighting)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::ForwardShadingPriority)) == sizeof(int32_t));
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::LightSourceAngle)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bAtmosphereSunLight)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bPerPixelAtmosphereTransmittance)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastShadowsOnClouds)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastShadowsOnAtmosphere)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastCloudShadows)) == 0x01);
	static_assert(sizeof(SDK::FTickFunction) == 0x28);
	static_assert(alignof(SDK::FTickFunction) == 0x08);
	static_assert(sizeof(SDK::FActorComponentTickFunction) == 0x30);
	static_assert(alignof(SDK::FActorComponentTickFunction) == 0x08);
	static_assert(sizeof(decltype(SDK::FTickFunction::bCanEverTick)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::PrimitiveRenderMode)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::CaptureSource)) == 0x01);
	static_assert(std::is_same_v<
		std::underlying_type_t<SDK::ESceneCapturePrimitiveRenderMode>, uint8_t>);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ESceneCaptureSource>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bCaptureEveryFrame)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bCaptureOnMovement)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bAlwaysPersistRenderingState)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bUseRayTracingIfEnabled)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::ProjectionType)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ECameraProjectionMode>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::OrthoWidth)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bAutoCalculateOrthoPlanes)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUpdateOrthoPlanes)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUseCameraHeightAsViewTarget)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::TextureTarget)) == sizeof(void*));
	static_assert(std::is_same_v<
		decltype(SDK::USceneCaptureComponent2D::TextureTarget), SDK::UTextureRenderTarget2D*>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::CompositeMode)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ESceneCaptureCompositeMode>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::PostProcessBlendWeight)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUseCustomProjectionMatrix)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bEnableOrthographicTiling)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bEnableClipPlane)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bRenderInMainRenderer)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewFamily)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewResolution)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewCamera)) == 0x01);
	static_assert(sizeof(decltype(
		SDK::USceneCaptureComponent2D::bInheritMainViewCameraPostProcessSettings)) == 0x01);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget::TargetGamma)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::ClearColor)) == 0x10);
	static_assert(std::is_same_v<
		decltype(SDK::UTextureRenderTarget2D::ClearColor), SDK::FLinearColor>);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::bSupportsUAV)) == 0x01);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::bAutoGenerateMips)) == 0x01);
	static_assert(sizeof(SDK::FLinearColor) == 0x10);
	static_assert(alignof(SDK::FLinearColor) == 0x04);
	static_assert(offsetof(SDK::FLinearColor, R) == 0x00);
	static_assert(offsetof(SDK::FLinearColor, G) == 0x04);
	static_assert(offsetof(SDK::FLinearColor, B) == 0x08);
	static_assert(offsetof(SDK::FLinearColor, A) == 0x0C);
	static_assert(sizeof(decltype(SDK::FLinearColor::R)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::G)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::B)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::A)) == sizeof(float));
	static_assert(sizeof(SDK::FEngineShowFlagsSetting) == 0x18);
	static_assert(alignof(SDK::FEngineShowFlagsSetting) == 0x08);
	static_assert(offsetof(SDK::FEngineShowFlagsSetting, ShowFlagName) == 0x00);
	static_assert(sizeof(decltype(SDK::FEngineShowFlagsSetting::ShowFlagName)) == 0x10);
	static_assert(offsetof(SDK::FEngineShowFlagsSetting, Enabled) == 0x10);
	static_assert(sizeof(decltype(SDK::FEngineShowFlagsSetting::Enabled)) == 0x01);
	static_assert(sizeof(SDK::TArray<SDK::FEngineShowFlagsSetting>) == 0x10);
	static_assert(alignof(SDK::TArray<SDK::FEngineShowFlagsSetting>) == 0x08);
	static_assert(sizeof(SDK::Params::SceneCaptureComponent_SetShowFlagSettings) == 0x10);
	static_assert(offsetof(SDK::Params::SceneCaptureComponent_SetShowFlagSettings,
		InShowFlagSettings) == 0x00);
	static_assert(sizeof(decltype(
		SDK::Params::SceneCaptureComponent_SetShowFlagSettings::InShowFlagSettings)) == 0x10);



    static_assert(static_cast<std::uint8_t>(SDK::EComponentMobility::Movable) == 2);
    static_assert(static_cast<std::uint8_t>(SDK::ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives) == 1);
    static_assert(static_cast<std::uint8_t>(SDK::ESceneCaptureSource::SCS_SceneColorHDR) == 0);
    static_assert(static_cast<std::uint8_t>(SDK::ESceneCaptureSource::SCS_FinalColorLDR) == 2);
    static_assert(static_cast<std::uint8_t>(SDK::ECameraProjectionMode::Orthographic) == 1);
    static_assert(static_cast<std::uint8_t>(SDK::ESceneCaptureCompositeMode::SCCM_Overwrite) == 0);
    static_assert(std::is_same_v<decltype(SDK::USceneCaptureComponent2D::TextureTarget), SDK::UTextureRenderTarget2D*>);
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor) == sizeof(SDK::FColor));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor, B) == offsetof(SDK::FColor, B));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor, G) == offsetof(SDK::FColor, G));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor, R) == offsetof(SDK::FColor, R));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor, A) == offsetof(SDK::FColor, A));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor) == sizeof(SDK::FLinearColor));
    static_assert(alignof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor) == alignof(SDK::FLinearColor));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor, R) == offsetof(SDK::FLinearColor, R));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor, G) == offsetof(SDK::FLinearColor, G));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor, B) == offsetof(SDK::FLinearColor, B));
    static_assert(offsetof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor, A) == offsetof(SDK::FLinearColor, A));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor::B) == sizeof(decltype(SDK::FColor::B)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor::G) == sizeof(decltype(SDK::FColor::G)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor::R) == sizeof(decltype(SDK::FColor::R)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingColor::A) == sizeof(decltype(SDK::FColor::A)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor::R) == sizeof(decltype(SDK::FLinearColor::R)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor::G) == sizeof(decltype(SDK::FLinearColor::G)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor::B) == sizeof(decltype(SDK::FLinearColor::B)));
    static_assert(sizeof(MiniMapLib::Services::Map::Buildings::Capture::BuildingLinearColor::A) == sizeof(decltype(SDK::FLinearColor::A)));
    static_assert(std::is_same_v<MiniMapNative::TextureApi::InitRenderTargetFn,
        void (*)(SDK::UTextureRenderTarget2D*, std::uint32_t, std::uint32_t, std::uint8_t, bool)>);
    static_assert(std::is_same_v<std::underlying_type_t<SDK::EPixelFormat>, std::uint8_t>);
    static_assert(static_cast<std::uint8_t>(SDK::EPixelFormat::PF_FloatRGBA) == 10);

    /** Publishes only when every underlying native operation used by renderer/readback exists. */
    bool StarRuptureBuildingSpriteRendererBindings::IsAvailable(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api != nullptr && MiniMapNative::IsInitialized() && MiniMapNative::Get() == api &&
            api->player.isGameThread != nullptr &&
            api->world.createWorld != nullptr && api->world.initWorld != nullptr &&
            api->world.updateWorldComponents != nullptr && api->world.cleanupWorld != nullptr &&
            api->world.destroyActor != nullptr &&
            api->asset.spawnObject != nullptr && api->asset.setObjectFlags != nullptr &&
            api->asset.retainObject != nullptr && api->asset.releaseObject != nullptr &&
            api->asset.memoryMalloc != nullptr && api->texture.memoryFree != nullptr &&
            api->player.registerComponent != nullptr && api->player.unregisterComponent != nullptr &&
            api->player.destroyComponent != nullptr && api->texture.initRenderTarget != nullptr &&
            api->texture.getRenderTargetResource != nullptr && api->texture.renderFenceConstruct != nullptr &&
            api->texture.renderFenceBegin != nullptr && api->texture.renderFencePoll != nullptr &&
            api->texture.renderFenceDestroy != nullptr && api->captureAdmission.waitRenderFence != nullptr &&
            api->texture.explicitGpuCount != nullptr && api->texture.submitRenderCommand != nullptr &&
            api->texture.renderCommandPipe != nullptr && api->texture.readbackConstruct != nullptr &&
            api->texture.readbackDestroy != nullptr && api->texture.readbackCopy != nullptr &&
            api->texture.readbackLock != nullptr && api->texture.readbackUnlock != nullptr &&
            api->texture.transitionResources != nullptr && api->texture.immediateFlush != nullptr;
    }

    /** Builds both related callback tables against the same initialized NativeApi object. */
    MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteRendererBindings
        StarRuptureBuildingSpriteRendererBindings::Create()
    {
        MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteRendererBindings bindings{};
        const auto* api = MiniMapNative::Get();
        if (api == nullptr || !IsAvailable(const_cast<MiniMapNative::NativeApi*>(api)))
        {
            return bindings;
        }
        bindings.Context = const_cast<MiniMapNative::NativeApi*>(api);
        bindings.IsAvailable = &IsAvailable;
        bindings.IsGameThread = &IsGameThread;
        bindings.FindResidentObject = &FindResidentObject;
        bindings.IsClassChildOf = &IsClassChildOf;
        bindings.CreateWorld = &CreateWorld;
        bindings.InitializeWorld = &InitializeWorld;
        bindings.UpdateWorldComponents = &UpdateWorldComponents;
        bindings.CleanupWorld = &CleanupWorld;
        bindings.SpawnObject = &SpawnObject;
        bindings.SetObjectFlags = &SetObjectFlags;
        bindings.RetainObject = &RetainObject;
        bindings.ReleaseObject = &ReleaseObject;
        bindings.BeginDeferredActorSpawn = &BeginDeferredActorSpawn;
        bindings.FinishActorSpawning = &FinishActorSpawning;
        bindings.GetActorBounds = &GetActorBounds;
        bindings.DestroyActor = &DestroyActor;
        bindings.RegisterComponent = &RegisterComponent;
        bindings.UnregisterComponent = &UnregisterComponent;
        bindings.DestroyComponent = &DestroyComponent;
        bindings.SetWorldLocationAndRotation = &SetWorldLocationAndRotation;
        bindings.SetShowFlagSettings = &SetShowFlagSettings;
        bindings.InitializeRenderTarget = &InitializeRenderTarget;
        bindings.GetRenderTargetResource = &GetRenderTargetResource;
        bindings.CaptureScene = &CaptureScene;
        bindings.ConstructRenderFence = &ConstructRenderFence;
        bindings.BeginRenderFence = &BeginRenderFence;
        bindings.PollRenderFence = &PollRenderFence;
        bindings.WaitRenderFence = &WaitRenderFence;
        bindings.DestroyRenderFence = &DestroyRenderFence;
        bindings.Readback = StarRuptureBuildingSpriteReadbackBindings::Create(bindings.Context);
        return bindings;
    }

    /** Queries the same mandatory game-thread operation used by existing renderer admission. */
    bool StarRuptureBuildingSpriteRendererBindings::IsGameThread(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api != nullptr && api->player.isGameThread != nullptr && api->player.isGameThread();
    }

    /** Preserves the existing typed resident lookup and pointer-sized output representation. */
    bool StarRuptureBuildingSpriteRendererBindings::FindResidentObject(void* context,
        void* classType, const wchar_t* objectPath, bool exact, void** object)
    {
        if (context == nullptr || objectPath == nullptr || object == nullptr)
        {
            return false;
        }
        std::uintptr_t nativeObject = 0;
        const bool found = MiniMapResidentMetadata::FindResident(
            static_cast<SDK::UClass*>(classType), objectPath, exact, nativeObject);
        if (found)
        {
            *object = reinterpret_cast<void*>(nativeObject);
        }
        return found;
    }

    /** Calls the same generated class-ancestry wrapper with the original subclass arguments. */
    bool StarRuptureBuildingSpriteRendererBindings::IsClassChildOf(void* context,
        void* childClass, void* parentClass)
    {
        if (context == nullptr || childClass == nullptr || parentClass == nullptr)
        {
            return false;
        }
        return SDK::UKismetMathLibrary::ClassIsChildOf(
            SDK::TSubclassOf<SDK::UObject>(static_cast<SDK::UClass*>(childClass)),
            SDK::TSubclassOf<SDK::UObject>(static_cast<SDK::UClass*>(parentClass)));
    }

    /** Marshals the semantic world settings and preserves the exact empty FName/native argument order. */
    void* StarRuptureBuildingSpriteRendererBindings::CreateWorld(void* context,
        std::int32_t worldType, bool transactional, bool nameIsNone, std::uintptr_t outer,
        bool shouldHandle, std::int32_t worldTypeForInitialization,
        const MiniMapLib::Services::Map::Buildings::Capture::BuildingWorldInitialization& values,
        bool createPhysicsScene)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        (void)nameIsNone;
        if (api == nullptr || api->world.createWorld == nullptr)
        {
            return nullptr;
        }
        MiniMapNative::WorldInitializationValues nativeValues{};
        nativeValues.Flags = values.Flags;
        nativeValues.DefaultGameMode = values.DefaultGameMode;
        return reinterpret_cast<void*>(api->world.createWorld(worldType, transactional, SDK::FName{},
            outer, shouldHandle, worldTypeForInitialization, &nativeValues, createPhysicsScene));
    }

    /** Marshals the original initialization values into the resolved native by-value contract. */
    void StarRuptureBuildingSpriteRendererBindings::InitializeWorld(void* context,
        void* world, const MiniMapLib::Services::Map::Buildings::Capture::BuildingWorldInitialization& values)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapNative::WorldInitializationValues nativeValues{};
        nativeValues.Flags = values.Flags;
        nativeValues.DefaultGameMode = values.DefaultGameMode;
        api->world.initWorld(reinterpret_cast<std::uintptr_t>(world), nativeValues);
    }

    /** Forwards the original component update flags without taking world ownership. */
    void StarRuptureBuildingSpriteRendererBindings::UpdateWorldComponents(void* context,
        void* world, bool reattach, bool updateCollision, void* contextObject)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->world.updateWorldComponents(reinterpret_cast<std::uintptr_t>(world),
            reattach, updateCollision, contextObject);
    }

    /** Forwards the original private-world cleanup arguments. */
    void StarRuptureBuildingSpriteRendererBindings::CleanupWorld(void* context,
        void* world, bool sessionEnded, bool cleanupResources, std::uintptr_t objectToModify)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->world.cleanupWorld(reinterpret_cast<std::uintptr_t>(world),
            sessionEnded, cleanupResources, objectToModify);
    }

    /** Constructs the generated subclass wrapper expected by NativeApi::spawnObject. */
    void* StarRuptureBuildingSpriteRendererBindings::SpawnObject(void* context,
        void* objectClass, void* outer)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        SDK::TSubclassOf<SDK::UObject> objectType(static_cast<SDK::UClass*>(objectClass));
        return api->asset.spawnObject(&objectType, static_cast<SDK::UObject*>(outer));
    }

    /** Applies the renderer's original object flags through the resolved wrapper. */
    void StarRuptureBuildingSpriteRendererBindings::SetObjectFlags(void* context,
        void* object, std::uint32_t flags)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->asset.setObjectFlags(static_cast<SDK::UObject*>(object), flags);
    }

    /** Adds the explicit native root required by existing renderer ownership policy. */
    void StarRuptureBuildingSpriteRendererBindings::RetainObject(void* context, void* object)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->asset.retainObject(static_cast<SDK::UObject*>(object));
    }

    /** Uses the existing GExitPurge-guarded release wrapper, never direct ReleaseRef. */
    void StarRuptureBuildingSpriteRendererBindings::ReleaseObject(void* context, void* object)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->asset.releaseObject(static_cast<SDK::UObject*>(object));
    }

    /** Converts the neutral identity transform and preserves the original deferred-spawn arguments. */
    void* StarRuptureBuildingSpriteRendererBindings::BeginDeferredActorSpawn(void* context,
        void* world, void* actorClass,
        const MiniMapLib::Services::Map::Buildings::Capture::BuildingActorSpawnTransform& transform,
        bool alwaysSpawn, bool multiplyWithRoot)
    {
        (void)context;
        SDK::FTransform nativeTransform{};
        nativeTransform.Translation = SDK::FVector(transform.Location[0], transform.Location[1], transform.Location[2]);
        nativeTransform.Rotation.X = transform.RotationQuaternion[0];
        nativeTransform.Rotation.Y = transform.RotationQuaternion[1];
        nativeTransform.Rotation.Z = transform.RotationQuaternion[2];
        nativeTransform.Rotation.W = transform.RotationQuaternion[3];
        nativeTransform.Scale3D = SDK::FVector(transform.Scale[0], transform.Scale[1], transform.Scale[2]);
        const auto collisionHandling = alwaysSpawn
            ? SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn
            : SDK::ESpawnActorCollisionHandlingMethod::Undefined;
        const auto scaleMethod = multiplyWithRoot
            ? SDK::ESpawnActorScaleMethod::MultiplyWithRoot
            : SDK::ESpawnActorScaleMethod::OverrideRootScale;
        return SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
            static_cast<SDK::UObject*>(world),
            SDK::TSubclassOf<SDK::AActor>(static_cast<SDK::UClass*>(actorClass)),
            nativeTransform, collisionHandling, nullptr, scaleMethod);
    }

    /** Converts the same transform and returns the generated finish-spawn wrapper result unchanged. */
    void* StarRuptureBuildingSpriteRendererBindings::FinishActorSpawning(void* context,
        void* actor, const MiniMapLib::Services::Map::Buildings::Capture::BuildingActorSpawnTransform& transform,
        bool multiplyWithRoot)
    {
        (void)context;
        SDK::FTransform nativeTransform{};
        nativeTransform.Translation = SDK::FVector(transform.Location[0], transform.Location[1], transform.Location[2]);
        nativeTransform.Rotation.X = transform.RotationQuaternion[0];
        nativeTransform.Rotation.Y = transform.RotationQuaternion[1];
        nativeTransform.Rotation.Z = transform.RotationQuaternion[2];
        nativeTransform.Rotation.W = transform.RotationQuaternion[3];
        nativeTransform.Scale3D = SDK::FVector(transform.Scale[0], transform.Scale[1], transform.Scale[2]);
        const auto scaleMethod = multiplyWithRoot
            ? SDK::ESpawnActorScaleMethod::MultiplyWithRoot
            : SDK::ESpawnActorScaleMethod::OverrideRootScale;
        return SDK::UGameplayStatics::FinishSpawningActor(
            static_cast<SDK::AActor*>(actor), nativeTransform, scaleMethod);
    }

    /** Calls the original UKismetSystemLibrary wrapper and copies its FVector outputs to neutral XYZ. */
    bool StarRuptureBuildingSpriteRendererBindings::GetActorBounds(void* context,
        const void* actor, double center[3], double extent[3])
    {
        (void)context;
        if (!actor || !center || !extent)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "Building sprite visual bounds failed, operation = ResolveBoundsInputs, actorAvailable = %u, centerAvailable = %u, extentAvailable = %u",
                actor ? 1u : 0u, center ? 1u : 0u, extent ? 1u : 0u);
            return false;
        }
        SDK::FVector nativeCenter{};
        SDK::FVector nativeExtent{};
        SDK::UKismetSystemLibrary::GetActorBounds(
            static_cast<const SDK::AActor*>(actor), &nativeCenter, &nativeExtent);
        center[0] = nativeCenter.X;
        center[1] = nativeCenter.Y;
        center[2] = nativeCenter.Z;
        extent[0] = nativeExtent.X;
        extent[1] = nativeExtent.Y;
        extent[2] = nativeExtent.Z;
        const bool validBounds = std::isfinite(center[0]) && std::isfinite(center[1]) &&
            std::isfinite(center[2]) && std::isfinite(extent[0]) && std::isfinite(extent[1]) &&
            std::isfinite(extent[2]) && extent[0] > 0.0 && extent[1] > 0.0 && extent[2] >= 0.0;
        if (!validBounds)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "Building sprite visual bounds failed, operation = ValidateActorBounds, center = (%.9g, %.9g, %.9g), extent = (%.9g, %.9g, %.9g), expected = finite center and positive XY extents",
                center[0], center[1], center[2], extent[0], extent[1], extent[2]);
            return false;
        }
        return true;
    }

    /** Preserves the resolved actor-destruction arguments and success result. */
    bool StarRuptureBuildingSpriteRendererBindings::DestroyActor(void* context,
        void* actor, bool netForce, bool shouldModifyLevel)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->world.destroyActor(reinterpret_cast<std::uintptr_t>(actor), netForce, shouldModifyLevel);
    }

    /** Registers the exact SDK component/world pair through the existing NativeApi wrapper. */
    void StarRuptureBuildingSpriteRendererBindings::RegisterComponent(void* context,
        void* component, void* world, void* relativeTransform)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->player.registerComponent(static_cast<SDK::UActorComponent*>(component),
            static_cast<SDK::UWorld*>(world), relativeTransform);
    }

    /** Unregisters one component through the existing resolved operation. */
    void StarRuptureBuildingSpriteRendererBindings::UnregisterComponent(void* context, void* component)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->player.unregisterComponent(static_cast<SDK::UActorComponent*>(component));
    }

    /** Destroys one component with the original promote-children flag. */
    void StarRuptureBuildingSpriteRendererBindings::DestroyComponent(void* context,
        void* component, bool promoteChildren)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->player.destroyComponent(static_cast<SDK::UActorComponent*>(component), promoteChildren);
    }

    /** Marshals the original FVector/FRotator and preserves sweep, null hit result and teleport arguments. */
    void StarRuptureBuildingSpriteRendererBindings::SetWorldLocationAndRotation(void* context,
        void* sceneComponent, const double location[3], const double rotationDegrees[3],
        bool sweep, void* sweepHitResult, bool teleport)
    {
        (void)context;
        static_cast<SDK::USceneComponent*>(sceneComponent)->K2_SetWorldLocationAndRotation(
            SDK::FVector(location[0], location[1], location[2]),
            SDK::FRotator(rotationDegrees[0], rotationDegrees[1], rotationDegrees[2]),
            sweep, static_cast<SDK::FHitResult*>(sweepHitResult), teleport);
    }

    /** Builds the original SDK strings and non-owning TArray, then invokes the wrapper synchronously. */
    void StarRuptureBuildingSpriteRendererBindings::SetShowFlagSettings(void* context,
        void* captureComponent,
        const MiniMapLib::Services::Map::Buildings::Capture::BuildingShowFlagSetting* settings,
        std::size_t count)
    {
        (void)context;
        SDK::FEngineShowFlagsSetting nativeSettings[16]{};
        for (std::size_t index = 0; index < count; ++index)
        {
            nativeSettings[index].ShowFlagName = SDK::FString(settings[index].Name);
            nativeSettings[index].Enabled = settings[index].Enabled;
        }
        SDK::TArray<SDK::FEngineShowFlagsSetting> nativeArray(
            nativeSettings, static_cast<std::int32_t>(count), static_cast<std::int32_t>(count));
        static_cast<SDK::USceneCaptureComponent2D*>(captureComponent)->SetShowFlagSettings(nativeArray);
    }

    /** Preserves the exact uint8 native initialization argument supplied by reusable capture. */
    void StarRuptureBuildingSpriteRendererBindings::InitializeRenderTarget(void* context,
        void* renderTarget, std::uint32_t width, std::uint32_t height,
        std::uint8_t format, bool forceLinearGamma)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.initRenderTarget(static_cast<SDK::UTextureRenderTarget2D*>(renderTarget),
            width, height, format, forceLinearGamma);
    }

    /** Borrows the existing game-thread SDK render-target resource without taking another native reference. */
    void* StarRuptureBuildingSpriteRendererBindings::GetRenderTargetResource(void* context,
        void* renderTarget)
    {
        (void)context;
        return MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetResourceOnGameThread(
            static_cast<SDK::UTextureRenderTarget2D*>(renderTarget));
    }

    /** Calls the original SceneCaptureComponent2D wrapper; invocation is not GPU completion. */
    void StarRuptureBuildingSpriteRendererBindings::CaptureScene(void* context, void* captureComponent)
    {
        (void)context;
        static_cast<SDK::USceneCaptureComponent2D*>(captureComponent)->CaptureScene();
    }

    /** Constructs the original eight-byte renderer-owned native render fence. */
    void StarRuptureBuildingSpriteRendererBindings::ConstructRenderFence(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceConstruct(storage);
    }

    /** Begins the same renderer fence with the original callsite argument. */
    void StarRuptureBuildingSpriteRendererBindings::BeginRenderFence(void* context,
        void* storage, std::int32_t callsite)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceBegin(storage, callsite);
    }

    /** Polls the existing native render fence without substituting GPU-copy evidence. */
    bool StarRuptureBuildingSpriteRendererBindings::PollRenderFence(void* context, const void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.renderFencePoll(storage);
    }

    /** Invokes the separately resolved native wait with the renderer's existing boolean argument. */
    void StarRuptureBuildingSpriteRendererBindings::WaitRenderFence(void* context,
        void* storage, bool processGameThreadTasks)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->captureAdmission.waitRenderFence(storage, processGameThreadTasks);
    }

    /** Destroys the native fence only after the reusable renderer has observed its retirement. */
    void StarRuptureBuildingSpriteRendererBindings::DestroyRenderFence(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.renderFenceDestroy(storage);
    }

}
#endif
