// Builds a game-quality normal UE view for the private Terrain Service scene and submits it off-screen.
#if defined(MODLOADER_CLIENT_BUILD)
#include "ReadbackUEConfiguration.h"
#include "NativeOrthographicRenderer.h"
#include "Fingerprints.h"
#include "NativeApi.h"
#if defined(WITH_MGPU) && WITH_MGPU != 1
#error The Win64 desktop renderer requires WITH_MGPU=1.
#endif
#ifndef WITH_MGPU
#define WITH_MGPU 1
#endif
// Keep UE's shader-parameter API annotations intact during its first transitive inclusion.
#undef ENGINE_API
#define ENGINE_API __declspec(dllimport)
#include <Components/ActorComponent.h>
#include <Components/SceneComponent.h>
#include <CanvasTypes.h>
#include <Engine/Engine.h>
#include <Engine/World.h>
#include <EngineModule.h>
#include <LegacyScreenPercentageDriver.h>
#include <GameFramework/WorldSettings.h>
#include <RendererInterface.h>
#include <ScreenPass.h>
#include <SceneManagement.h>
#include <ShowFlags.h>
#include <SceneView.h>
#include <UObject/GCObject.h>
#include <SceneViewExtension.h>
#include <TextureResource.h>
#include <RenderGraphBuilder.h>
#include <RenderTargetPool.h>
#include <Math/RotationMatrix.h>
#undef ENGINE_API
#define ENGINE_API
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <atomic>
#include <utility>

namespace MiniMapNative
{
    static_assert(sizeof(FScreenPassViewInfo) == 0x10);
    static_assert(sizeof(FIntPoint) == 0x8);
    static_assert(sizeof(TRefCountPtr<IPooledRenderTarget>) == 0x8);
    static_assert(alignof(TRefCountPtr<IPooledRenderTarget>) == alignof(void*));
    static_assert(sizeof(ERDGTextureFlags) == 1);

    class NativeCaptureResolutionGuard;
    class NativeOrthographicRendererState;

    /** Owns one capture's native view state and reports its complete UObject reference contract. */
    class NativeSceneViewStateOwner final : public FGCObject
    {
    public:
        /** Defers registration until the fully initialized native state is attached. */
        NativeSceneViewStateOwner() noexcept
            : FGCObject(EFlags::RegisterLater)
        {
        }

        NativeSceneViewStateOwner(const NativeSceneViewStateOwner&) = delete;
        NativeSceneViewStateOwner& operator=(const NativeSceneViewStateOwner&) = delete;
        NativeSceneViewStateOwner(NativeSceneViewStateOwner&&) = delete;
        NativeSceneViewStateOwner& operator=(NativeSceneViewStateOwner&&) = delete;

        /** Forwards all UObject references held by the native view-state implementation. */
        void AddReferencedObjects(FReferenceCollector& collector) override
        {
            if (_viewState)
                _viewState->AddReferencedObjects(collector);
        }

        /** Returns an empty name without allocating or calling unrelated engine services. */
        FString GetReferencerName() const override
        {
            return FString();
        }

    private:
        friend class NativeOrthographicRendererState;

        /** Attaches the initialized state before registration; only the renderer can change it. */
        void AttachViewState(FSceneViewStateInterface* viewState) noexcept
        {
            _viewState = viewState;
        }

        /** Borrows the attached state for a renderer submission. */
        FSceneViewStateInterface* GetViewState() const noexcept
        {
            return _viewState;
        }

        /** Detaches and returns the state after renderer-driven unregistration. */
        FSceneViewStateInterface* DetachViewState() noexcept
        {
            return std::exchange(_viewState, nullptr);
        }

        FSceneViewStateInterface* _viewState = nullptr;
    };

    /** Stores only verified Shipping entry points; all native UE types remain inside this translation unit. */
    class NativeOrthographicRendererState final
    {
        friend class NativeCaptureResolutionGuard;
    public:
        using GetRendererModuleFn = IRendererModule& (*)();
        using FamilyValuesConstructFn = void (*)(FSceneViewFamily::ConstructionValues*,
            const FRenderTarget*, FSceneInterface*, const FEngineShowFlags&);
        using FamilyConstructFn = void (*)(FSceneViewFamilyContext*,
            const FSceneViewFamily::ConstructionValues&);
        using FamilyDestroyFn = void (*)(FSceneViewFamilyContext*);
        using ViewConstructFn = void (*)(FSceneView*, const FSceneViewInitOptions&);
        using CanvasConstructFn = void (*)(FCanvas*, FRenderTarget*, FHitProxyConsumer*, UWorld*,
            ERHIFeatureLevel::Type, FCanvas::ECanvasDrawMode, float);
        using CanvasDestroyFn = void (*)(FCanvas*);
        using FixedScreenPercentageConstructFn = void (*)(FLegacyScreenPercentageDriver*,
            const FSceneViewFamily&, float, float);
        using ShowFlagOverrideFn = void (*)(EShowFlagInitMode, EViewModeIndex, FEngineShowFlags&, bool);
        using GatherExtensionsFn = void (*)(const FSceneViewExtensions*,
            TArray<FSceneViewExtensionRef>*, const FSceneViewExtensionContext&);
        using GetComponentSceneFn = FSceneInterface* (*)(const UActorComponent*);
        using GetWorldSettingsFn = AWorldSettings* (*)(const UWorld*, bool, bool);
        using StartPostProcessFn = void (*)(FSceneView*, FVector);
        using EndPostProcessFn = void (*)(FSceneView*, const FSceneViewInitOptions&);
        using ViewInitOptionsConstructFn = void (*)(FSceneViewInitOptions*);
        using ViewInitOptionsDestroyFn = void (*)(FSceneViewInitOptions*);
        using ShowFlagsConstructFn = void (*)(FEngineShowFlags*, EShowFlagInitMode);
        using WideNameConstructFn = void (*)(FName*, const WIDECHAR*, EFindName);
        using AddDrawTexturePassFn = void (*)(FRDGBuilder&, FScreenPassViewInfo,
            FRDGTextureRef, FRDGTextureRef, FIntPoint, FIntPoint, FIntPoint);
        using CreateRenderTargetFn = TRefCountPtr<IPooledRenderTarget> (*)(FRHITexture*, const TCHAR*);
        using RegisterExternalTextureFn = FRDGTextureRef (*)(FRDGBuilder*,
            const TRefCountPtr<IPooledRenderTarget>&, const TCHAR*, ERDGTextureFlags);
        using GCObjectRegistrationFn = void (*)(FGCObject*);

        struct Functions
        {
            MiniMapFingerprints::RendererAbiLayout Abi;
            GetRendererModuleFn GetRendererModule = nullptr;
            FamilyValuesConstructFn ConstructFamilyValues = nullptr;
            FamilyConstructFn ConstructFamily = nullptr;
            FamilyDestroyFn DestroyFamily = nullptr;
            ViewConstructFn ConstructView = nullptr;
            CanvasConstructFn ConstructCanvas = nullptr;
            CanvasDestroyFn DestroyCanvas = nullptr;
            FixedScreenPercentageConstructFn ConstructFixedScreenPercentage = nullptr;
            ShowFlagOverrideFn OverrideShowFlags = nullptr;
            GatherExtensionsFn GatherExtensions = nullptr;
            GetComponentSceneFn GetComponentScene = nullptr;
            GetWorldSettingsFn GetWorldSettings = nullptr;
            StartPostProcessFn StartPostProcess = nullptr;
            EndPostProcessFn EndPostProcess = nullptr;
            ViewInitOptionsConstructFn ConstructViewInitOptions = nullptr;
            ViewInitOptionsDestroyFn DestroyViewInitOptions = nullptr;
            ShowFlagsConstructFn ConstructShowFlags = nullptr;
            WideNameConstructFn ConstructWideName = nullptr;
            AddDrawTexturePassFn AddDepthDrawPass = nullptr;
            CreateRenderTargetFn CreatePooledRenderTarget = nullptr;
            RegisterExternalTextureFn RegisterExternalTexture = nullptr;
            UEngine** EngineGlobal = nullptr;
            GCObjectRegistrationFn RegisterGCObject = nullptr;
            GCObjectRegistrationFn UnregisterGCObject = nullptr;
            const bool* EngineExitRequested = nullptr;
        };

        /** Publishes the complete function set atomically so no partial renderer call is possible. */
        static bool Initialize(const MiniMapFingerprints::ResolvedAddresses& addresses,
            const char** failureReason) noexcept;
        /** Validates borrowed objects and submits one ordinary non-capture view to the resident scene. */
        static bool Submit(void* worldAddress, void* sceneComponentAddress, void* targetAddress,
            const NativeOrthographicRenderRequest& request) noexcept;
        /** Allocates, GC-registers and returns the opaque owner for the scene feature level. */
        static void* AllocateViewState(void* sceneComponentAddress) noexcept;
        /** Unregisters and detaches the owner before requesting deferred native view-state destruction. */
        static void DestroyViewState(void* viewStateAddress) noexcept;
        /** Forwards the FGCObject member calls to the fingerprint-resolved engine methods. */
        static void RegisterGCObject(FGCObject* owner) noexcept;
        static void UnregisterGCObject(FGCObject* owner) noexcept;
        /** Clears function pointers only after the native API shutdown lifecycle begins. */
        static void Shutdown() noexcept;
        /** Constructs storage with UE semantics using the validated wide name and find policy. */
        static void ConstructWideName(FName* storage, const WIDECHAR* name, EFindName findType);

    private:
        /** Constructs and submits the native view after all input and scene prerequisites pass. */
        static bool SubmitView(UWorld* world, USceneComponent* sceneComponent,
            FRenderTarget* renderTarget, const NativeOrthographicRenderRequest& request);
        /** Constructs the normal family and submits its single private orthographic view. */
        static bool ConstructAndSubmitView(UWorld* world, USceneComponent* sceneComponent,
            FSceneInterface* scene, FRenderTarget* renderTarget,
            const NativeOrthographicRenderRequest& request,
            FSceneViewFamily::ConstructionValues* familyValues, FSceneViewFamilyContext* family,
            FCanvas* canvas, UEngine* engine);
        /** Gathers extensions, creates the view, and submits the completed normal-renderer family. */
        static bool BuildAndSubmitFamily(UWorld* world, USceneComponent* sceneComponent,
            FSceneInterface* scene, FRenderTarget* renderTarget,
            const NativeOrthographicRenderRequest& request,
            FSceneViewFamilyContext* family, FCanvas* canvas, UEngine* engine);
        /** Obtains the private scene's ordinary extensions and applies their family setup callbacks. */
        static void GatherAndSetupExtensions(UEngine* engine, FSceneInterface* scene,
            FSceneViewFamily& family);
        /** Checks the native view and family objects allocated or constructed by this bridge. */
        static bool IsNativeRendererStorageSupported(
            const MiniMapFingerprints::RendererAbiLayout& layout,
            char* failureDetails, std::size_t failureDetailsCapacity) noexcept;
        /** Checks every derived view-options member written by this bridge. */
        static bool AreViewOptionsMembersSupported(
            const MiniMapFingerprints::RendererAbiLayout& layout) noexcept;
        /** Checks the borrowed Engine shared-pointer representation and field extent. */
        static bool IsViewExtensionManagerLayoutSupported(
            const MiniMapFingerprints::RendererAbiLayout& layout) noexcept;
        /** Checks a member's exact extent, size, and alignment against its native object. */
        static bool IsMemberLayoutSupported(const MiniMapFingerprints::RendererMemberLayout& member,
            std::size_t objectSize, std::size_t expectedSize, std::size_t expectedAlignment) noexcept;
        /** Copies one typed value into a validated target-native member without using local offsets. */
        static bool WriteNativeMember(void* object, std::size_t objectSize,
            const MiniMapFingerprints::RendererMemberLayout& member,
            const void* value, std::size_t valueSize) noexcept;
        /** Borrows the Engine-owned view-extension manager from the target shared-pointer field. */
        static FSceneViewExtensions* GetViewExtensionManager(const UEngine* engine) noexcept;
        /** Builds a matching camera view and applies the active scene extensions. */
        static FSceneView* CreateView(UWorld* world, const NativeOrthographicRenderRequest& request,
            FSceneViewStateInterface* viewState, FSceneViewFamily& family,
            const FIntRect& targetRect, FSceneViewInitOptions& options);
        /** Allocates the view through UE memory before its native family assumes delete ownership. */
        static FSceneView* AllocateAndConstructView(const FSceneViewInitOptions& options);
    /** Builds the requested projection from capture-local orthographic coefficients or FOV. */
        static FMatrix CreateProjectionMatrix(const NativeOrthographicRenderRequest& request);
        /** Invokes the matched ConstructionValues constructor and sets normal submission time flags. */
        static FSceneViewFamily::ConstructionValues* ConstructFamilyValues(
            FSceneViewFamily::ConstructionValues* storage, const FRenderTarget* renderTarget,
            FSceneInterface* scene, const FEngineShowFlags& showFlags);
        /** Adds the component-owned final post-process settings to the resolved scene-volume result. */
        static void ResolvePostProcess(FSceneView* view,
            const FSceneViewInitOptions& options, const NativeOrthographicRenderRequest& request);
        /** Applies capture resolution fractions after view setup extensions run. */
        static bool ApplyCaptureResolution(FSceneViewFamily& family, FSceneView& view);
        /** Replaces any extension-provided screen policy with the capture-owned fixed 100% driver. */
        static FLegacyScreenPercentageDriver* InstallFixedScreenPercentage(
            FSceneViewFamily& family);
        /** Appends the capture policy and optional same-submission depth-copy callback. */
        static void AppendResolutionGuard(FSceneViewFamily& family,
            const NativeOrthographicRenderRequest& request);
        /** Multiplies UE row-major 4x4 matrices using the native scalar summation order. */
        static FMatrix MultiplyMatrices(const FMatrix& left, const FMatrix& right);
        /** Builds the matrix layout used by the game viewport for a normal UE view. */
        static FMatrix CreateViewRotationMatrix(const FRotator& viewRotation);
        /** Returns the current immutable binding table. */
        static const Functions& GetFunctions() noexcept;
        /** Returns writable binding state only to startup publication and shutdown. */
        static Functions& GetMutableFunctions() noexcept;
    };

    /** Restores capture resolution policy and converts current-view depth into optional float storage. */
    class NativeCaptureResolutionGuard final : public ISceneViewExtension
    {
    public:
        /** Retains the optional depth destination and completion receipt through renderer retirement. */
        NativeCaptureResolutionGuard(FTextureRHIRef depthTarget, std::atomic<std::uint8_t>* receipt,
            std::uint32_t width, std::uint32_t height)
            : depthTarget_(std::move(depthTarget)), receipt_(receipt), width_(width), height_(height)
        {
        }

        /** Reasserts capture-local family resolution fractions after ordinary extensions run. */
        void BeginRenderViewFamily(FSceneViewFamily& family) override
        {
            family.EngineShowFlags.SetScreenPercentage(false);
            family.SecondaryViewFraction = 1.0f;
            NativeOrthographicRendererState::InstallFixedScreenPercentage(family);
        }

        /** Schedules the engine's depth-to-float draw pass inside the current view's render graph. */
        void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& graphBuilder, FSceneView& view,
            const FRenderTargetBindingSlots& renderTargets,
            TRDGUniformBufferRef<FSceneTextureUniformParameters>) override
        {
            if (!receipt_)
                return;
            FRDGTextureRef source = renderTargets.DepthStencil.GetResolveTexture();
            if (!source || source->Desc.NumSamples != 1)
                source = renderTargets.DepthStencil.GetTexture();
            const FIntRect& sourceRect = view.UnscaledViewRect;
            if (!depthTarget_.IsValid() || !source || source->Desc.Format != PF_DepthStencil ||
                !(source->Desc.Flags & TexCreate_ShaderResource) ||
                source->Desc.NumSamples != 1 || source->Desc.Extent.X != static_cast<int32>(width_) ||
                source->Desc.Extent.Y != static_cast<int32>(height_) || sourceRect.Min.X != 0 ||
                sourceRect.Min.Y != 0 || sourceRect.Width() != static_cast<int32>(width_) ||
                sourceRect.Height() != static_cast<int32>(height_))
            {
                receipt_->store(2, std::memory_order_release);
                return;
            }
            if (depthTarget_->GetDesc().Format != PF_R32_FLOAT ||
                depthTarget_->GetDesc().NumSamples != 1 ||
                depthTarget_->GetDesc().Extent.X != static_cast<int32>(width_) ||
                depthTarget_->GetDesc().Extent.Y != static_cast<int32>(height_))
            {
                receipt_->store(2, std::memory_order_release);
                return;
            }
            const auto& functions = NativeOrthographicRendererState::GetFunctions();
            TRefCountPtr<IPooledRenderTarget> pooledTarget =
                functions.CreatePooledRenderTarget(depthTarget_.GetReference(), TEXT("MiniMapTerrainDepth"));
            if (!pooledTarget.IsValid() || pooledTarget->GetRHI() != depthTarget_.GetReference())
            {
                receipt_->store(2, std::memory_order_release);
                return;
            }
            FRDGTextureRef destination = functions.RegisterExternalTexture(&graphBuilder, pooledTarget,
                TEXT("MiniMapTerrainDepth"), ERDGTextureFlags::None);
            if (!destination)
            {
                receipt_->store(2, std::memory_order_release);
                return;
            }
            const FScreenPassViewInfo viewInfo(view);
            functions.AddDepthDrawPass(graphBuilder, viewInfo, source, destination, sourceRect.Min,
                FIntPoint::ZeroValue, FIntPoint(static_cast<int32>(width_), static_cast<int32>(height_)));
            receipt_->store(1, std::memory_order_release);
        }

    private:
        FTextureRHIRef depthTarget_;
        std::atomic<std::uint8_t>* receipt_ = nullptr;
        std::uint32_t width_ = 0;
        std::uint32_t height_ = 0;
    };

    /** Returns the published engine-function table. */
    const NativeOrthographicRendererState::Functions& NativeOrthographicRendererState::GetFunctions() noexcept
    {
        static Functions functions{};
        return functions;
    }

    /** Returns the process-lifetime function table used by startup and shutdown. */
    NativeOrthographicRendererState::Functions& NativeOrthographicRendererState::GetMutableFunctions() noexcept
    {
        return const_cast<Functions&>(GetFunctions());
    }

    /** Publishes the complete function set atomically so no partial renderer call is possible. */
    bool NativeOrthographicRendererState::Initialize(
        const MiniMapFingerprints::ResolvedAddresses& addresses, const char** failureReason) noexcept
    {
        if (failureReason)
            *failureReason = nullptr;
        thread_local char storageLayoutFailure[192]{};
        if (!IsNativeRendererStorageSupported(addresses.rendererAbi,
            storageLayoutFailure, sizeof(storageLayoutFailure)))
        {
            if (failureReason) *failureReason = storageLayoutFailure;
            return false;
        }
        if (!AreViewOptionsMembersSupported(addresses.rendererAbi))
        {
            if (failureReason) *failureReason = "renderer-view-options-layout-unverified";
            return false;
        }
        if (!IsViewExtensionManagerLayoutSupported(addresses.rendererAbi))
        {
            if (failureReason) *failureReason = "renderer-engine-extensions-layout-unverified";
            return false;
        }
        if (!addresses.rendererGetRendererModule || !addresses.rendererFamilyValuesConstruct ||
            !addresses.rendererFamilyConstruct || !addresses.rendererFamilyDestroy ||
            !addresses.rendererViewConstruct || !addresses.rendererCanvasConstruct ||
            !addresses.rendererCanvasDestroy || !addresses.rendererFixedScreenPercentageConstruct ||
            !addresses.rendererShowFlagOverride || !addresses.rendererGatherExtensions ||
            !addresses.rendererGetComponentScene ||
            !addresses.rendererGetWorldSettings ||
            !addresses.rendererStartPostProcess || !addresses.rendererEndPostProcess ||
            !addresses.rendererViewInitOptionsConstruct || !addresses.rendererViewInitOptionsDestroy ||
            !addresses.rendererShowFlagsConstruct || !addresses.rendererWideNameConstruct ||
            !addresses.rendererEngineGlobal || !addresses.rendererAddDrawTexturePass ||
            !addresses.rendererCreateRenderTarget || !addresses.rendererRegisterExternalTexture ||
            !addresses.rendererRegisterGCObject || !addresses.rendererUnregisterGCObject ||
            !addresses.rendererEngineExitRequested)
        {
            if (failureReason) *failureReason = "renderer-native-function-binding-missing";
            return false;
        }
        Functions functions{};
        functions.Abi = addresses.rendererAbi;
        functions.GetRendererModule = reinterpret_cast<GetRendererModuleFn>(addresses.rendererGetRendererModule);
        functions.ConstructFamilyValues = reinterpret_cast<FamilyValuesConstructFn>(addresses.rendererFamilyValuesConstruct);
        functions.ConstructFamily = reinterpret_cast<FamilyConstructFn>(addresses.rendererFamilyConstruct);
        functions.DestroyFamily = reinterpret_cast<FamilyDestroyFn>(addresses.rendererFamilyDestroy);
        functions.ConstructView = reinterpret_cast<ViewConstructFn>(addresses.rendererViewConstruct);
        functions.ConstructCanvas = reinterpret_cast<CanvasConstructFn>(addresses.rendererCanvasConstruct);
        functions.DestroyCanvas = reinterpret_cast<CanvasDestroyFn>(addresses.rendererCanvasDestroy);
        functions.ConstructFixedScreenPercentage = reinterpret_cast<FixedScreenPercentageConstructFn>(
            addresses.rendererFixedScreenPercentageConstruct);
        functions.OverrideShowFlags = reinterpret_cast<ShowFlagOverrideFn>(addresses.rendererShowFlagOverride);
        functions.GatherExtensions = reinterpret_cast<GatherExtensionsFn>(addresses.rendererGatherExtensions);
        functions.GetComponentScene = reinterpret_cast<GetComponentSceneFn>(
            addresses.rendererGetComponentScene);
        functions.GetWorldSettings = reinterpret_cast<GetWorldSettingsFn>(addresses.rendererGetWorldSettings);
        functions.StartPostProcess = reinterpret_cast<StartPostProcessFn>(addresses.rendererStartPostProcess);
        functions.EndPostProcess = reinterpret_cast<EndPostProcessFn>(addresses.rendererEndPostProcess);
        functions.ConstructViewInitOptions = reinterpret_cast<ViewInitOptionsConstructFn>(
            addresses.rendererViewInitOptionsConstruct);
        functions.DestroyViewInitOptions = reinterpret_cast<ViewInitOptionsDestroyFn>(
            addresses.rendererViewInitOptionsDestroy);
        functions.ConstructShowFlags = reinterpret_cast<ShowFlagsConstructFn>(addresses.rendererShowFlagsConstruct);
        functions.ConstructWideName = reinterpret_cast<WideNameConstructFn>(addresses.rendererWideNameConstruct);
        functions.AddDepthDrawPass = reinterpret_cast<AddDrawTexturePassFn>(addresses.rendererAddDrawTexturePass);
        functions.CreatePooledRenderTarget = reinterpret_cast<CreateRenderTargetFn>(
            addresses.rendererCreateRenderTarget);
        functions.RegisterExternalTexture = reinterpret_cast<RegisterExternalTextureFn>(
            addresses.rendererRegisterExternalTexture);
        functions.EngineGlobal = reinterpret_cast<UEngine**>(addresses.rendererEngineGlobal);
        functions.RegisterGCObject = reinterpret_cast<GCObjectRegistrationFn>(
            addresses.rendererRegisterGCObject);
        functions.UnregisterGCObject = reinterpret_cast<GCObjectRegistrationFn>(
            addresses.rendererUnregisterGCObject);
        functions.EngineExitRequested = reinterpret_cast<const bool*>(
            addresses.rendererEngineExitRequested);
        GetMutableFunctions() = functions;
        return true;
    }

    /** Clears function pointers only after the native API shutdown lifecycle begins. */
    void NativeOrthographicRendererState::Shutdown() noexcept
    {
        GetMutableFunctions() = {};
    }

    /** Constructs storage from the supplied name and policy, aborting if capture binding lifetime ended. */
    void NativeOrthographicRendererState::ConstructWideName(
        FName* storage, const WIDECHAR* name, EFindName findType)
    {
        const auto construct = GetFunctions().ConstructWideName;
        if (!construct)
            std::abort();
        construct(storage, name, findType);
    }

    /** Validates borrowed objects and submits one ordinary non-capture view to the resident scene. */
    bool NativeOrthographicRendererState::Submit(void* worldAddress, void* sceneComponentAddress,
        void* targetAddress, const NativeOrthographicRenderRequest& request) noexcept
    {
        if (!worldAddress || !sceneComponentAddress || !targetAddress || !request.ViewState ||
            !request.Width || !request.Height)
            return false;
        auto* renderTargetResource = static_cast<FTextureRenderTargetResource*>(targetAddress);
        auto* renderTarget = static_cast<FRenderTarget*>(renderTargetResource);
        auto* owner = static_cast<NativeSceneViewStateOwner*>(request.ViewState);
        if (!owner->GetViewState())
            return false;
        NativeOrthographicRenderRequest nativeRequest = request;
        nativeRequest.ViewState = owner->GetViewState();
        return SubmitView(static_cast<UWorld*>(worldAddress),
            static_cast<USceneComponent*>(sceneComponentAddress), renderTarget, nativeRequest);
    }

    /** Allocates and registers one stable owner around the existing renderer state for this capture. */
    void* NativeOrthographicRendererState::AllocateViewState(void* sceneComponentAddress) noexcept
    {
        const auto& functions = GetFunctions();
        if (!functions.EngineExitRequested || !functions.RegisterGCObject ||
            !functions.UnregisterGCObject)
            return nullptr;
        if (*functions.EngineExitRequested)
            return nullptr;
        auto* component = static_cast<USceneComponent*>(sceneComponentAddress);
        if (!component || !component->IsRegistered() || !functions.GetComponentScene ||
            !functions.GetRendererModule)
            return nullptr;
        FSceneInterface* scene = functions.GetComponentScene(component);
        if (!scene)
            return nullptr;
        auto* owner = new (std::nothrow) NativeSceneViewStateOwner();
        if (!owner)
            return nullptr;
        FSceneViewStateInterface* viewState =
            functions.GetRendererModule().AllocateViewState(scene->GetFeatureLevel());
        if (!viewState)
        {
            delete owner;
            return nullptr;
        }
        owner->AttachViewState(viewState);
        if (*functions.EngineExitRequested)
        {
            DestroyViewState(owner);
            return nullptr;
        }
        owner->RegisterGCObject();
        if (*functions.EngineExitRequested)
        {
            DestroyViewState(owner);
            return nullptr;
        }
        return owner;
    }

    /** Unregisters and detaches any capture owner before requesting UE's deferred renderer cleanup. */
    void NativeOrthographicRendererState::DestroyViewState(void* viewStateAddress) noexcept
    {
        auto* owner = static_cast<NativeSceneViewStateOwner*>(viewStateAddress);
        if (!owner)
            return;
        owner->UnregisterGCObject();
        FSceneViewStateInterface* viewState = owner->DetachViewState();
        if (viewState)
            viewState->Destroy();
        delete owner;
    }

    /** Calls the fingerprint-resolved engine registration method through the approved Win64 ABI. */
    void NativeOrthographicRendererState::RegisterGCObject(FGCObject* owner) noexcept
    {
        const auto function = GetFunctions().RegisterGCObject;
        if (!function)
            std::abort();
        function(owner);
    }

    /** Calls the fingerprint-resolved engine unregistration method through the approved Win64 ABI. */
    void NativeOrthographicRendererState::UnregisterGCObject(FGCObject* owner) noexcept
    {
        const auto function = GetFunctions().UnregisterGCObject;
        if (!function)
            std::abort();
        function(owner);
    }

    /** Constructs and submits the native view after all input and scene prerequisites pass. */
    bool NativeOrthographicRendererState::SubmitView(UWorld* world, USceneComponent* sceneComponent,
        FRenderTarget* renderTarget, const NativeOrthographicRenderRequest& request)
    {
        const auto& functions = GetFunctions();
        if (!functions.GetRendererModule || !functions.GetWorldSettings ||
            !functions.GetComponentScene || !functions.EngineGlobal ||
            !*functions.EngineGlobal || !sceneComponent->IsRegistered() || !renderTarget)
            return false;
        FSceneInterface* scene = functions.GetComponentScene(sceneComponent);
        if (!scene)
            return false;
        alignas(FSceneViewFamily::ConstructionValues)
            std::byte familyValuesStorage[sizeof(FSceneViewFamily::ConstructionValues)];
        alignas(FSceneViewFamilyContext) std::byte familyStorage[sizeof(FSceneViewFamilyContext)];
        alignas(FCanvas) std::byte canvasStorage[sizeof(FCanvas)];
        auto* familyValues = reinterpret_cast<FSceneViewFamily::ConstructionValues*>(familyValuesStorage);
        auto* family = reinterpret_cast<FSceneViewFamilyContext*>(familyStorage);
        auto* canvas = reinterpret_cast<FCanvas*>(canvasStorage);
        return ConstructAndSubmitView(world, sceneComponent, scene, renderTarget, request,
            familyValues, family, canvas, *functions.EngineGlobal);
    }

    /** Initializes view-family extensions and native owners, submits them, then retires stack state in order. */
    bool NativeOrthographicRendererState::ConstructAndSubmitView(UWorld* world,
        USceneComponent* sceneComponent, FSceneInterface* scene,
        FRenderTarget* renderTarget,
        const NativeOrthographicRenderRequest& request,
        FSceneViewFamily::ConstructionValues* familyValues, FSceneViewFamilyContext* family,
        FCanvas* canvas, UEngine* engine)
    {
        using ConstructionValues = FSceneViewFamily::ConstructionValues;
        const auto& functions = GetFunctions();
        alignas(FEngineShowFlags) std::byte showFlagsStorage[sizeof(FEngineShowFlags)];
        auto* showFlags = reinterpret_cast<FEngineShowFlags*>(showFlagsStorage);
        functions.ConstructShowFlags(showFlags, ESFIM_Game);
        FSceneViewFamily::ConstructionValues* values = ConstructFamilyValues(
            familyValues, renderTarget, scene, *showFlags);
        showFlags->~FEngineShowFlags();
        if (!values)
            return false;
        functions.ConstructFamily(family, *values);
        const bool submitted = BuildAndSubmitFamily(world, sceneComponent, scene, renderTarget, request,
            family, canvas, engine);
        familyValues->~ConstructionValues();
        return submitted;
    }

    /** Constructs view extensions, camera inputs and post-processing before handing the family to UE. */
    bool NativeOrthographicRendererState::BuildAndSubmitFamily(UWorld* world,
        USceneComponent*, FSceneInterface* scene,
        FRenderTarget* renderTarget,
        const NativeOrthographicRenderRequest& request,
        FSceneViewFamilyContext* family, FCanvas* canvas, UEngine* engine)
    {
        const auto& functions = GetFunctions();
        FSceneViewFamily& viewFamily = *family;
        viewFamily.ViewMode = VMI_Lit;
        viewFamily.bIsMainViewFamily = true;
        viewFamily.SceneCaptureSource = SCS_FinalToneCurveHDR;
        viewFamily.SecondaryViewFraction = 1.0f;
        viewFamily.bRealtimeUpdate = true;
        GatherAndSetupExtensions(engine, scene, viewFamily);
        functions.OverrideShowFlags(ESFIM_Game, viewFamily.ViewMode, viewFamily.EngineShowFlags, false);
        if (request.EnableEyeAdaptation)
            viewFamily.EngineShowFlags.SetEyeAdaptation(true);
        if (!InstallFixedScreenPercentage(viewFamily))
        {
            functions.DestroyFamily(family);
            return false;
        }
        const FIntRect targetRect(0, 0, static_cast<int32>(request.Width), static_cast<int32>(request.Height));
        AppendResolutionGuard(viewFamily, request);
        alignas(FSceneViewInitOptions) std::byte optionsStorage[sizeof(FSceneViewInitOptions)];
        auto* options = reinterpret_cast<FSceneViewInitOptions*>(optionsStorage);
        functions.ConstructViewInitOptions(options);
        FSceneView* view = CreateView(world, request,
            static_cast<FSceneViewStateInterface*>(request.ViewState), viewFamily, targetRect, *options);
        if (!view)
        {
            functions.DestroyViewInitOptions(options);
            functions.DestroyFamily(family);
            return false;
        }
        if (!InstallFixedScreenPercentage(viewFamily))
        {
            functions.DestroyFamily(family);
            functions.DestroyViewInitOptions(options);
            return false;
        }
        if (!ApplyCaptureResolution(viewFamily, *view))
        {
            functions.DestroyFamily(family);
            functions.DestroyViewInitOptions(options);
            return false;
        }
        ResolvePostProcess(view, *options, request);
        functions.ConstructCanvas(canvas, renderTarget, nullptr, world, scene->GetFeatureLevel(),
            FCanvas::CDM_DeferDrawing, 1.0f);
        functions.GetRendererModule().BeginRenderingViewFamily(canvas, &viewFamily);
        functions.DestroyCanvas(canvas);
        functions.DestroyFamily(family);
        functions.DestroyViewInitOptions(options);
        return true;
    }

    /** Gathers and sets up ordinary active extensions for the same private scene as the view. */
    void NativeOrthographicRendererState::GatherAndSetupExtensions(UEngine* engine,
        FSceneInterface* scene, FSceneViewFamily& family)
    {
        const auto& functions = GetFunctions();
        FSceneViewExtensionContext extensionContext(scene);
        using ExtensionArray = TArray<FSceneViewExtensionRef>;
        alignas(ExtensionArray) std::byte extensionStorage[sizeof(ExtensionArray)];
        auto* extensions = reinterpret_cast<ExtensionArray*>(extensionStorage);
        FSceneViewExtensions* manager = GetViewExtensionManager(engine);
        if (manager)
        {
            functions.GatherExtensions(manager, extensions, extensionContext);
        }
        else
        {
            new (extensions) ExtensionArray();
        }
        family.ViewExtensions = MoveTemp(*extensions);
        extensions->~ExtensionArray();
        for (const FSceneViewExtensionRef& extension : family.ViewExtensions)
            extension->SetupViewFamily(family);
    }

    /** Verifies sizes and alignments for native renderer storage owners. */
    bool NativeOrthographicRendererState::IsNativeRendererStorageSupported(
        const MiniMapFingerprints::RendererAbiLayout& layout,
        char* failureDetails, std::size_t failureDetailsCapacity) noexcept
    {
        struct StorageTypeLayout
        {
            const char* TypeName;
            std::size_t ExpectedSize;
            std::size_t ActualSize;
            std::size_t ExpectedAlignment;
            std::size_t ActualAlignment;
        };
        const StorageTypeLayout layouts[] =
        {
            {"FSceneViewInitOptions", layout.SceneViewInitOptionsSize,
                sizeof(FSceneViewInitOptions), layout.SceneViewInitOptionsAlignment,
                alignof(FSceneViewInitOptions)},
            {"FSceneView", layout.SceneViewSize, sizeof(FSceneView),
                layout.SceneViewAlignment, alignof(FSceneView)},
            {"FSceneViewFamily", layout.SceneViewFamilySize, sizeof(FSceneViewFamily),
                layout.SceneViewFamilyAlignment, alignof(FSceneViewFamily)},
            {"FSceneViewFamilyContext", layout.SceneViewFamilyContextSize,
                sizeof(FSceneViewFamilyContext), layout.SceneViewFamilyContextAlignment,
                alignof(FSceneViewFamilyContext)},
            {"FSceneViewFamily::ConstructionValues", layout.ConstructionValuesSize,
                sizeof(FSceneViewFamily::ConstructionValues), layout.ConstructionValuesAlignment,
                alignof(FSceneViewFamily::ConstructionValues)},
            {"FEngineShowFlags", layout.EngineShowFlagsSize, sizeof(FEngineShowFlags),
                layout.EngineShowFlagsAlignment, alignof(FEngineShowFlags)},
            {"FCanvas", layout.CanvasSize, sizeof(FCanvas), layout.CanvasAlignment,
                alignof(FCanvas)},
            {"FLegacyScreenPercentageDriver", layout.ScreenPercentageDriverSize,
                sizeof(FLegacyScreenPercentageDriver), layout.ScreenPercentageDriverAlignment,
                alignof(FLegacyScreenPercentageDriver)},
            {"FSceneViewExtensionContext", layout.ViewExtensionContextSize,
                sizeof(FSceneViewExtensionContext), layout.ViewExtensionContextAlignment,
                alignof(FSceneViewExtensionContext)}
        };
        for (const StorageTypeLayout& typeLayout : layouts)
        {
            if (typeLayout.ExpectedSize == typeLayout.ActualSize &&
                typeLayout.ExpectedAlignment == typeLayout.ActualAlignment)
                continue;
            if (failureDetails && failureDetailsCapacity)
                std::snprintf(failureDetails, failureDetailsCapacity,
                    "renderer-storage-layout-mismatch type=%s expected-size=0x%zx actual-size=0x%zx expected-align=0x%zx actual-align=0x%zx",
                    typeLayout.TypeName, typeLayout.ExpectedSize, typeLayout.ActualSize,
                    typeLayout.ExpectedAlignment, typeLayout.ActualAlignment);
            return false;
        }
        return true;
    }

    /** Validates every derived view-options member written by this renderer. */
    bool NativeOrthographicRendererState::AreViewOptionsMembersSupported(
        const MiniMapFingerprints::RendererAbiLayout& layout) noexcept
    {
        const std::size_t optionsSize = layout.SceneViewInitOptionsSize;
        const std::size_t viewSize = layout.SceneViewSize;
        const std::size_t familySize = layout.SceneViewFamilySize;
        return IsMemberLayoutSupported(layout.OptionsViewFamily, optionsSize,
                sizeof(const FSceneViewFamily*), alignof(const FSceneViewFamily*)) &&
            IsMemberLayoutSupported(layout.OptionsSceneViewState, optionsSize,
                sizeof(FSceneViewStateInterface*), alignof(FSceneViewStateInterface*)) &&
            IsMemberLayoutSupported(layout.OptionsExposureSceneViewState, optionsSize,
                sizeof(FSceneViewStateInterface*), alignof(FSceneViewStateInterface*)) &&
            IsMemberLayoutSupported(layout.OptionsBackgroundColor, optionsSize,
                sizeof(FLinearColor), alignof(FLinearColor)) &&
            IsMemberLayoutSupported(layout.OptionsWorldToMetersScale, optionsSize,
                sizeof(float), alignof(float)) &&
            IsMemberLayoutSupported(layout.OptionsViewLocation, optionsSize,
                sizeof(FVector), alignof(FVector)) &&
            IsMemberLayoutSupported(layout.OptionsViewRotation, optionsSize,
                sizeof(FRotator), alignof(FRotator)) &&
            IsMemberLayoutSupported(layout.OptionsLodDistanceFactor, optionsSize,
                sizeof(float), alignof(float)) &&
            IsMemberLayoutSupported(layout.OptionsFarClippingDistance, optionsSize,
                sizeof(float), alignof(float)) &&
            IsMemberLayoutSupported(layout.OptionsIsSceneCapture, optionsSize,
                sizeof(bool), alignof(bool)) &&
            IsMemberLayoutSupported(layout.OptionsPrimaryResolutionFraction, optionsSize,
                sizeof(float), alignof(float)) &&
            IsMemberLayoutSupported(layout.OptionsOverscanResolutionFraction, optionsSize,
                sizeof(float), alignof(float)) &&
            IsMemberLayoutSupported(layout.SceneViewOptions, viewSize, optionsSize,
                layout.SceneViewInitOptionsAlignment) &&
            IsMemberLayoutSupported(layout.MainViewFamilyFlag, familySize,
                sizeof(bool), alignof(bool));
    }

    /** Verifies the target shared-pointer representation before borrowing its object pointer. */
    bool NativeOrthographicRendererState::IsViewExtensionManagerLayoutSupported(
        const MiniMapFingerprints::RendererAbiLayout& layout) noexcept
    {
        using EngineViewExtensionsPtr = TSharedPtr<FSceneViewExtensions, ESPMode::ThreadSafe>;
        const std::size_t engineSize = layout.EngineSize;
        const std::size_t sharedPointerSize = layout.SharedPointerSize;
        return layout.EngineSize && layout.EngineAlignment == alignof(void*) &&
            layout.SharedPointerSize == sizeof(EngineViewExtensionsPtr) &&
            layout.SharedPointerAlignment == alignof(EngineViewExtensionsPtr) &&
            IsMemberLayoutSupported(layout.EngineViewExtensions, engineSize,
                sharedPointerSize, layout.SharedPointerAlignment) &&
            IsMemberLayoutSupported(layout.SharedPointerObject, sharedPointerSize,
                sizeof(FSceneViewExtensions*), alignof(FSceneViewExtensions*)) &&
            IsMemberLayoutSupported(layout.SharedPointerReferenceCount, sharedPointerSize,
                sizeof(void*), alignof(void*));
    }

    /** Checks one PDB-described member against the target object's bounded extent. */
    bool NativeOrthographicRendererState::IsMemberLayoutSupported(
        const MiniMapFingerprints::RendererMemberLayout& member, std::size_t objectSize,
        std::size_t expectedSize, std::size_t expectedAlignment) noexcept
    {
        return member.Size == expectedSize && member.Alignment == expectedAlignment &&
            member.Alignment && member.Offset % member.Alignment == 0 &&
            member.Offset <= objectSize && member.Size <= objectSize - member.Offset;
    }

    /** Copies a value only after its target member layout matches the source type and extent. */
    bool NativeOrthographicRendererState::WriteNativeMember(void* object, std::size_t objectSize,
        const MiniMapFingerprints::RendererMemberLayout& member, const void* value,
        std::size_t valueSize) noexcept
    {
        if (!object || !value || member.Size != valueSize || !member.Alignment ||
            member.Offset % member.Alignment || member.Offset > objectSize ||
            member.Size > objectSize - member.Offset)
            return false;
        auto* destination = static_cast<std::byte*>(object) + member.Offset;
        std::memcpy(destination, value, valueSize);
        return true;
    }

    /** Borrows only the Engine-owned object pointer; the temporary read does not alter shared ownership. */
    FSceneViewExtensions* NativeOrthographicRendererState::GetViewExtensionManager(
        const UEngine* engine) noexcept
    {
        if (!engine)
            return nullptr;
        const auto& layout = GetFunctions().Abi;
        const auto* engineBytes = reinterpret_cast<const std::byte*>(engine);
        const auto* pointerBytes = engineBytes + layout.EngineViewExtensions.Offset +
            layout.SharedPointerObject.Offset;
        FSceneViewExtensions* manager = nullptr;
        std::memcpy(&manager, pointerBytes, sizeof(manager));
        return manager;
    }

    /** Creates the matching orthographic view and retains it under the native family destructor. */
    FSceneView* NativeOrthographicRendererState::CreateView(UWorld* world,
        const NativeOrthographicRenderRequest& request, FSceneViewStateInterface* viewState,
        FSceneViewFamily& family, const FIntRect& targetRect, FSceneViewInitOptions& options)
    {
        const auto& functions = GetFunctions();
        AWorldSettings* worldSettings = functions.GetWorldSettings(world, false, true);
        if (!worldSettings)
            return nullptr;
        options.SetViewRectangle(targetRect);
        const FVector viewOrigin(request.ViewOrigin[0], request.ViewOrigin[1], request.ViewOrigin[2]);
        const FRotator viewRotation(request.ViewRotationDegrees[0], request.ViewRotationDegrees[1],
            request.ViewRotationDegrees[2]);
        const FLinearColor backgroundColor(request.BackgroundColor[0], request.BackgroundColor[1],
            request.BackgroundColor[2], request.BackgroundColor[3]);
        const FSceneViewFamily* familyPointer = &family;
        const float worldToMetersScale = worldSettings->WorldToMeters;
        const float lodDistanceFactor = request.LodDistanceFactor;
        const float farClippingDistance = request.FarViewDistance;
        const bool isSceneCapture = false;
        const float primaryResolutionFraction = 1.0f;
        const auto& layout = functions.Abi;
        options.ViewOrigin = viewOrigin;
        options.ViewRotationMatrix = CreateViewRotationMatrix(viewRotation);
        options.ProjectionMatrix = CreateProjectionMatrix(request);
        if (!viewState ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsViewFamily,
                &familyPointer, sizeof(familyPointer)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsSceneViewState,
                &viewState, sizeof(viewState)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsExposureSceneViewState,
                &viewState, sizeof(viewState)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsBackgroundColor,
                &backgroundColor, sizeof(backgroundColor)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsWorldToMetersScale,
                &worldToMetersScale, sizeof(worldToMetersScale)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsViewLocation,
                &viewOrigin, sizeof(viewOrigin)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsViewRotation,
                &viewRotation, sizeof(viewRotation)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsLodDistanceFactor,
                &lodDistanceFactor, sizeof(lodDistanceFactor)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsFarClippingDistance,
                &farClippingDistance, sizeof(farClippingDistance)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsIsSceneCapture,
                &isSceneCapture, sizeof(isSceneCapture)) ||
            !WriteNativeMember(&options, sizeof(options), layout.OptionsPrimaryResolutionFraction,
                &primaryResolutionFraction, sizeof(primaryResolutionFraction)))
            return nullptr;
        FSceneView* view = AllocateAndConstructView(options);
        if (!view)
            return nullptr;
        family.Views.Add(view);
        for (const FSceneViewExtensionRef& extension : family.ViewExtensions)
            extension->SetupView(family, *view);
        return view;
    }

    /** Allocates the view with UE's allocator because the native family destructor owns its delete. */
    FSceneView* NativeOrthographicRendererState::AllocateAndConstructView(const FSceneViewInitOptions& options)
    {
        const auto* api = Get();
        if (!api || !api->asset.memoryMalloc)
            return nullptr;
        void* storage = api->asset.memoryMalloc(sizeof(FSceneView), alignof(FSceneView));
        if (!storage)
            return nullptr;
        auto* view = static_cast<FSceneView*>(storage);
        GetFunctions().ConstructView(view, options);
        return view;
    }

    /** Applies the provider's manual exposure profile after private-scene volume blending. */
    void NativeOrthographicRendererState::ResolvePostProcess(FSceneView* view,
        const FSceneViewInitOptions& options,
        const NativeOrthographicRenderRequest& request)
    {
        const FVector viewLocation(request.ViewOrigin[0], request.ViewOrigin[1], request.ViewOrigin[2]);
        const auto& functions = GetFunctions();
        functions.StartPostProcess(view, viewLocation);
        if (request.OverrideManualExposure)
        {
            auto& settings = view->FinalPostProcessSettings;
            settings.bOverride_AutoExposureMethod = true;
            settings.AutoExposureMethod = AEM_Manual;
            settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
            settings.AutoExposureApplyPhysicalCameraExposure = request.ApplyPhysicalCameraExposure;
            settings.bOverride_AutoExposureBiasCurve = true;
            settings.AutoExposureBiasCurve = nullptr;
            settings.bOverride_AutoExposureBias = true;
            settings.AutoExposureBias = request.AutoExposureBias;
        }
        functions.EndPostProcess(view, options);
    }

    /** Applies the fixed family and view resolution policy after view setup extensions run. */
    bool NativeOrthographicRendererState::ApplyCaptureResolution(FSceneViewFamily& family,
        FSceneView& view)
    {
        family.EngineShowFlags.SetScreenPercentage(false);
        family.SecondaryViewFraction = 1.0f;
        const auto& layout = GetFunctions().Abi;
        auto* options = reinterpret_cast<std::byte*>(&view) + layout.SceneViewOptions.Offset;
        const float primaryResolutionFraction = 1.0f;
        const float overscanResolutionFraction = 1.0f;
        return WriteNativeMember(options, layout.SceneViewInitOptionsSize,
            layout.OptionsPrimaryResolutionFraction, &primaryResolutionFraction,
            sizeof(primaryResolutionFraction)) &&
            WriteNativeMember(options, layout.SceneViewInitOptionsSize,
                layout.OptionsOverscanResolutionFraction, &overscanResolutionFraction,
                sizeof(overscanResolutionFraction));
    }

    /** Replaces any extension-provided screen policy with the capture-owned fixed 100% driver. */
    FLegacyScreenPercentageDriver* NativeOrthographicRendererState::InstallFixedScreenPercentage(
        FSceneViewFamily& family)
    {
        const auto* api = Get();
        if (!api || !api->asset.memoryMalloc)
            return nullptr;
        void* storage = api->asset.memoryMalloc(sizeof(FLegacyScreenPercentageDriver),
            alignof(FLegacyScreenPercentageDriver));
        if (!storage)
            return nullptr;
        auto* fixedDriver = static_cast<FLegacyScreenPercentageDriver*>(storage);
        GetFunctions().ConstructFixedScreenPercentage(fixedDriver, family, 1.0f, 1.0f);
        if (family.GetScreenPercentageInterface())
        {
            delete family.GetScreenPercentageInterface();
            family.SetScreenPercentageInterface_Unchecked(fixedDriver);
        }
        else
        {
            family.SetScreenPercentageInterface(fixedDriver);
        }
        return fixedDriver;
    }

    /** Appends capture policy and optional depth output after ordinary active extensions. */
    void NativeOrthographicRendererState::AppendResolutionGuard(FSceneViewFamily& family,
        const NativeOrthographicRenderRequest& request)
    {
        FTextureRHIRef depthTarget;
        if (request.DepthTargetResource)
        {
            auto* targetResource = static_cast<FTextureRenderTargetResource*>(request.DepthTargetResource);
            depthTarget = targetResource->GetRenderTargetTexture();
        }
        auto* receipt = static_cast<std::atomic<std::uint8_t>*>(request.DepthConversionReceipt);
        TSharedRef<NativeCaptureResolutionGuard, ESPMode::ThreadSafe> guard =
            MakeShared<NativeCaptureResolutionGuard, ESPMode::ThreadSafe>(
                std::move(depthTarget), receipt, request.Width, request.Height);
        family.ViewExtensions.Add(guard);
    }

    /** Multiplies UE row-major 4x4 matrices using the native scalar summation order. */
    FMatrix NativeOrthographicRendererState::MultiplyMatrices(const FMatrix& left, const FMatrix& right)
    {
        FMatrix result(EForceInit::ForceInitToZero);
        for (int32 row = 0; row < 4; ++row)
        {
            for (int32 column = 0; column < 4; ++column)
            {
                result.M[row][column] = left.M[row][0] * right.M[0][column] +
                    left.M[row][1] * right.M[1][column] +
                    left.M[row][2] * right.M[2][column] +
                    left.M[row][3] * right.M[3][column];
            }
        }
        return result;
    }

    /** Reproduces UE inverse-rotation yaw, pitch, roll, then camera-axis multiplication in double precision. */
    FMatrix NativeOrthographicRendererState::CreateViewRotationMatrix(const FRotator& viewRotation)
    {
        const double yawCos = FMath::Cos(viewRotation.Yaw * UE_PI / 180.f);
        const double yawSin = FMath::Sin(viewRotation.Yaw * UE_PI / 180.f);
        const double pitchCos = FMath::Cos(viewRotation.Pitch * UE_PI / 180.f);
        const double pitchSin = FMath::Sin(viewRotation.Pitch * UE_PI / 180.f);
        const double rollCos = FMath::Cos(viewRotation.Roll * UE_PI / 180.f);
        const double rollSin = FMath::Sin(viewRotation.Roll * UE_PI / 180.f);
        const FMatrix yaw(FPlane(+yawCos, -yawSin, 0.0, 0.0),
            FPlane(+yawSin, +yawCos, 0.0, 0.0), FPlane(0.0, 0.0, 1.0, 0.0),
            FPlane(0.0, 0.0, 0.0, 1.0));
        const FMatrix pitch(FPlane(+pitchCos, 0.0, -pitchSin, 0.0),
            FPlane(0.0, 1.0, 0.0, 0.0), FPlane(+pitchSin, 0.0, +pitchCos, 0.0),
            FPlane(0.0, 0.0, 0.0, 1.0));
        const FMatrix roll(FPlane(1.0, 0.0, 0.0, 0.0),
            FPlane(0.0, +rollCos, +rollSin, 0.0), FPlane(0.0, -rollSin, +rollCos, 0.0),
            FPlane(0.0, 0.0, 0.0, 1.0));
        const FMatrix axisConversion(FPlane(0.0, 0.0, 1.0, 0.0),
            FPlane(1.0, 0.0, 0.0, 0.0), FPlane(0.0, 1.0, 0.0, 0.0),
            FPlane(0.0, 0.0, 0.0, 1.0));
        return MultiplyMatrices(MultiplyMatrices(MultiplyMatrices(yaw, pitch), roll), axisConversion);
    }

    /** Copies the exact four nonzero entries of the orthographic projection. */
    FMatrix NativeOrthographicRendererState::CreateProjectionMatrix(
        const NativeOrthographicRenderRequest& request)
    {
        FMatrix projection(EForceInit::ForceInitToZero);
        projection.M[0][0] = request.OrthoProjection[0];
        projection.M[1][1] = request.OrthoProjection[1];
        projection.M[2][2] = request.OrthoProjection[2];
        projection.M[3][2] = 1.0;
        projection.M[3][3] = 1.0;
        return projection;
    }

    /** Builds a real family-values object by invoking its matched Shipping constructor. */
    FSceneViewFamily::ConstructionValues* NativeOrthographicRendererState::ConstructFamilyValues(
        FSceneViewFamily::ConstructionValues* storage, const FRenderTarget* renderTarget,
        FSceneInterface* scene, const FEngineShowFlags& showFlags)
    {
        GetFunctions().ConstructFamilyValues(storage, renderTarget, scene, showFlags);
        storage->SetRealtimeUpdate(true);
        storage->SetResolveScene(true);
        return storage;
    }

    /** Adapts the opaque public address contract to the genuine UE-only bridge. */
    bool NativeOrthographicRenderer::Initialize(
        const MiniMapFingerprints::ResolvedAddresses& addresses, const char** failureReason) noexcept
    {
        return NativeOrthographicRendererState::Initialize(addresses, failureReason);
    }

    /** Submits one finite normal orthographic view into the retained render target resource. */
    void* NativeOrthographicRenderer::AllocateViewState(void* sceneComponent) noexcept
    {
        return NativeOrthographicRendererState::AllocateViewState(sceneComponent);
    }

    /** Retires the opaque capture owner after existing render and readback receipts are complete. */
    void NativeOrthographicRenderer::DestroyViewState(void* viewState) noexcept
    {
        NativeOrthographicRendererState::DestroyViewState(viewState);
    }

    bool NativeOrthographicRenderer::Submit(void* world, void* sceneComponent,
        void* renderTargetResource, const NativeOrthographicRenderRequest& request) noexcept
    {
        return NativeOrthographicRendererState::Submit(world, sceneComponent,
            renderTargetResource, request);
    }

    /** Clears callable state when the process native API is shut down. */
    void NativeOrthographicRenderer::Shutdown() noexcept
    {
        NativeOrthographicRendererState::Shutdown();
    }
}

/** Supplies the engine constructor symbol through its capture-admission-validated Shipping binding. */
FName::FName(const WIDECHAR* name, EFindName findType)
{
    MiniMapNative::NativeOrthographicRendererState::ConstructWideName(this, name, findType);
}

/** Forwards the inline FGCObject lifetime call through MiniMap's validated native method binding. */
void FGCObject::RegisterGCObject()
{
    MiniMapNative::NativeOrthographicRendererState::RegisterGCObject(this);
}

/** Forwards the inline FGCObject lifetime call through MiniMap's validated native method binding. */
void FGCObject::UnregisterGCObject()
{
    MiniMapNative::NativeOrthographicRendererState::UnregisterGCObject(this);
}

#endif
