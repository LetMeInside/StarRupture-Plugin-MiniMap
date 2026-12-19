// Stores the single resolved native-address contract for common and capture prerequisites.
#pragma once

#include "../Services/RequiredScanner.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/NativeOrthographicRenderer.h>
#endif

namespace MiniMapFingerprints
{
#if defined(MODLOADER_CLIENT_BUILD)
    using RendererMemberLayout = MiniMapLib::Native::RendererMemberLayout;
    using RendererAbiLayout = MiniMapLib::Native::RendererAbiLayout;
#else
    /** Describes one native member required by the orthographic renderer contract. */
    struct RendererMemberLayout
    {
        uint16_t Offset = 0;
        uint16_t Size = 0;
        uint16_t Alignment = 0;
    };

    /** Carries binary-validated renderer layout facts only through capture admission. */
    struct RendererAbiLayout
    {
        uint16_t SceneViewInitOptionsSize = 0;
        uint16_t SceneViewInitOptionsAlignment = 0;
        uint16_t SceneViewSize = 0;
        uint16_t SceneViewAlignment = 0;
        uint16_t SceneViewFamilySize = 0;
        uint16_t SceneViewFamilyAlignment = 0;
        uint16_t SceneViewFamilyContextSize = 0;
        uint16_t SceneViewFamilyContextAlignment = 0;
        uint16_t ConstructionValuesSize = 0;
        uint16_t ConstructionValuesAlignment = 0;
        uint16_t EngineShowFlagsSize = 0;
        uint16_t EngineShowFlagsAlignment = 0;
        uint16_t CanvasSize = 0;
        uint16_t CanvasAlignment = 0;
        uint16_t ScreenPercentageDriverSize = 0;
        uint16_t ScreenPercentageDriverAlignment = 0;
        uint16_t ViewExtensionContextSize = 0;
        uint16_t ViewExtensionContextAlignment = 0;
        uint16_t EngineSize = 0;
        uint16_t EngineAlignment = 0;
        RendererMemberLayout OptionsViewFamily;
        RendererMemberLayout OptionsSceneViewState;
        RendererMemberLayout OptionsExposureSceneViewState;
        RendererMemberLayout OptionsBackgroundColor;
        RendererMemberLayout OptionsWorldToMetersScale;
        RendererMemberLayout OptionsViewLocation;
        RendererMemberLayout OptionsViewRotation;
        RendererMemberLayout OptionsLodDistanceFactor;
        RendererMemberLayout OptionsFarClippingDistance;
        RendererMemberLayout OptionsIsSceneCapture;
        RendererMemberLayout OptionsPrimaryResolutionFraction;
        RendererMemberLayout OptionsOverscanResolutionFraction;
        RendererMemberLayout SceneViewOptions;
        RendererMemberLayout MainViewFamilyFlag;
        RendererMemberLayout EngineViewExtensions;
        RendererMemberLayout SharedPointerObject;
        RendererMemberLayout SharedPointerReferenceCount;
        uint16_t SharedPointerSize = 0;
        uint16_t SharedPointerAlignment = 0;
    };
#endif

    struct ResolvedAddresses
    {
        uintptr_t commonUIWidgetNativeOnActivated = 0;
        uintptr_t commonUIWidgetNativeOnDeactivated = 0;
        uintptr_t buildingOnCreate = 0, buildingOnDestroy = 0;
        uintptr_t textureCreateTransient = 0, bulkLock = 0, bulkUnlock = 0;
        uintptr_t textureUpdateResource = 0, textureGetResource = 0;

        // Capture-admission-only normal-view renderer bridge entries.
        uintptr_t rendererGetRendererModule = 0;
        uintptr_t rendererFamilyValuesConstruct = 0;
        uintptr_t rendererFamilyConstruct = 0;
        uintptr_t rendererFamilyDestroy = 0;
        uintptr_t rendererViewConstruct = 0;
        uintptr_t rendererCanvasConstruct = 0;
        uintptr_t rendererCanvasDestroy = 0;
        uintptr_t rendererFixedScreenPercentageConstruct = 0;
        uintptr_t rendererShowFlagOverride = 0;
        uintptr_t rendererGatherExtensions = 0;
        uintptr_t rendererGetComponentScene = 0;
        uintptr_t rendererGetWorldSettings = 0;
        uintptr_t rendererStartPostProcess = 0;
        uintptr_t rendererEndPostProcess = 0;
        uintptr_t rendererEngineGlobal = 0;
        uintptr_t rendererAddDrawTexturePass = 0;
        uintptr_t rendererCreateRenderTarget = 0;
        uintptr_t rendererRegisterExternalTexture = 0;
        uintptr_t rendererEngineExtensionsAccess = 0;
        uintptr_t rendererRegisterGCObject = 0;
        uintptr_t rendererUnregisterGCObject = 0;
        uintptr_t rendererEngineExitRequested = 0;
        uintptr_t rendererViewInitOptionsConstruct = 0;
        uintptr_t rendererViewInitOptionsDestroy = 0;
        uintptr_t rendererShowFlagsConstruct = 0;
        uintptr_t rendererWideNameConstruct = 0;
        RendererAbiLayout rendererAbi;

        uintptr_t softObjectLoadSynchronous = 0;
        uintptr_t getBrushResourceAsTexture2D = 0;

        uintptr_t setForceMipLevelsToBeResident = 0;
        uintptr_t waitForStreaming = 0;
        uintptr_t getNumResidentMips = 0;
        uintptr_t getNumMipsAllowed = 0;
        uintptr_t getNumMips = 0;

        uintptr_t streamIn = 0;
        uintptr_t waitForPendingInitOrStreaming = 0;
        uintptr_t getFirstPlayerController = 0;
        uintptr_t getControlRotation = 0;
        uintptr_t isPlayerInForgottenEngine = 0;
        uintptr_t getComponentLocation = 0;

        uintptr_t getAllActorsOfClass = 0;
        uintptr_t pointOfInterestStaticClass = 0;
        uintptr_t findPOIMarkerCategoryData = 0;
        uintptr_t getMapMenuMarkerFilterStatus = 0;
        uintptr_t isAbandonBaseCompleted = 0;
        uintptr_t findFoundableMarkerCategoryData = 0;

        uintptr_t getMassEntitySubsystem = 0;
        uintptr_t massQueryConstruct = 0;
        uintptr_t massQueryDestruct = 0;
        uintptr_t massForEachEntityChunk = 0;
        uintptr_t massExecutionContextConstruct = 0;
        uintptr_t massExecutionContextDestruct = 0;
        uintptr_t addInventoryRequirement = 0;
        uintptr_t addTransformRequirement = 0;
        uintptr_t addSplineRequirement = 0;
        uintptr_t addAPRequirement = 0;
        uintptr_t addBuildingParametersRequirement = 0;
        uintptr_t addEnemyStateRequirement = 0;
        uintptr_t enemyStateFragmentStaticStruct = 0;
        uintptr_t enemyTagStaticStruct = 0;
        uintptr_t neutralTagStaticStruct = 0;
        uintptr_t addTagRequirement = 0;
        uintptr_t addFoundableParametersRequirement = 0;
        uintptr_t addFoundableTagRequirement = 0;
        uintptr_t getMatchingEntityHandles = 0;
        uintptr_t getMassFragmentDataPtr = 0;
        uintptr_t getMassConstSharedFragmentPtr = 0;
        uintptr_t transformFragmentStaticStruct = 0;
        uintptr_t inventoryFragmentStaticStruct = 0;
        uintptr_t foundableParametersStaticStruct = 0;
        // Mandatory Client spline-payload value-copy, cleanup and initialization metadata.
        uintptr_t getSplineActorData = 0;
        uintptr_t destroySplineActorPayloadData = 0;
        uintptr_t payloadHandleCopyConstruct = 0;
        uintptr_t payloadHandleDestruct = 0;
        uintptr_t splineActorPayloadStaticStruct = 0;

        uintptr_t getPlatformData = 0;
        uintptr_t getBulkDataSize = 0;
        uintptr_t canLoadFromDisk = 0;
        uintptr_t getBulkDataCopy = 0;
        uintptr_t memoryFree = 0;

        uintptr_t activeGarbageCollection = 0;
        uintptr_t exitPurge = 0;
        uintptr_t createWorld = 0;
        uintptr_t initWorld = 0;
        uintptr_t updateWorldComponents = 0;
        uintptr_t cleanupWorld = 0;
        uintptr_t isGarbageCollectingAndLocking = 0;
        uintptr_t isIncrementalPurgePending = 0;
        uintptr_t isIncrementalReachabilityPending = 0;
        uintptr_t destroyActor = 0;

        uintptr_t objectArray = 0;
        uintptr_t nameEqualsWide = 0;

        uintptr_t readbackFromValidEName = 0;
        uintptr_t readbackSubmit = 0;
        uintptr_t readbackConstruct = 0;
        uintptr_t readbackDestroy = 0;
        uintptr_t readbackCopy = 0;
        uintptr_t readbackLock = 0;
        uintptr_t readbackUnlock = 0;
        uintptr_t readbackMarkForDelete = 0;
        uintptr_t readbackMalloc = 0;
        uintptr_t readbackImmediateFlush = 0;
        uintptr_t readbackPipe = 0;
        uintptr_t readbackGpuCount = 0;

        uintptr_t spawnObject = 0;
        uintptr_t setObjectFlags = 0;
        uintptr_t retainObject = 0;
        uintptr_t releaseObject = 0;
        uintptr_t registerComponent = 0;
        uintptr_t unregisterComponent = 0;
        uintptr_t destroyComponent = 0;
        uintptr_t initRenderTarget = 0;
        uintptr_t getRenderTargetResource = 0;
        uintptr_t transitionResources = 0;
        uintptr_t isGameThread = 0;
        uintptr_t renderFenceConstruct = 0;
        uintptr_t renderFenceDestroy = 0;
        uintptr_t renderFenceBegin = 0;
        uintptr_t renderFencePoll = 0;

        // Published together by NativeApi initialization with all required plugin bindings.
        uintptr_t captureShouldCreateSubsystem = 0;
        uintptr_t captureIsGameWorld = 0;
        uintptr_t captureIsPreviewWorld = 0;
        uintptr_t captureFindWorldInPackage = 0;
        uintptr_t captureDelegateAllocate = 0;
        uintptr_t captureGenerateHandle = 0;
        uintptr_t captureReadersTls = 0;
        uintptr_t captureDestructionTls = 0;
        uintptr_t captureReallocate = 0;
        uintptr_t captureQuantizeSize = 0;
        uintptr_t captureResizeHeapAllocation = 0;
        uintptr_t captureResizeAlignedHeapAllocation = 0;
        uintptr_t captureUpdatePartition = 0;
        uintptr_t captureUpdateLevels = 0;
        uintptr_t captureSendEndOfFrame = 0;
        uintptr_t captureRouteActorInitialize = 0;
        uintptr_t captureVisibilityPending = 0;
        uintptr_t captureCanStream = 0;
        uintptr_t captureServerStreamingEnabled = 0;
        uintptr_t captureServerStreamingOutEnabled = 0;
        uintptr_t captureFlushVisibility = 0;
        uintptr_t captureWaitRenderFence = 0;
        uintptr_t captureWorldTypePreloadMap = 0;
        uintptr_t captureHasEndOfFrameUpdates = 0;
        uintptr_t captureWorldPartitionQuery = 0;
        uintptr_t captureQuerySourceConstructor = 0;
        uintptr_t captureQuerySourceDestructor = 0;
        uintptr_t captureStreamingPolicyOffset = 0;
        uintptr_t captureRuntimeCellDataOffset = 0;
        uintptr_t captureIsHLODEnabled = 0;
        uintptr_t captureCreateStreamingContext = 0;
        uintptr_t captureEffectiveCellState = 0;
        uintptr_t captureHashNameEntry = 0;
        uintptr_t captureInvalidSetCount = 0;
        uintptr_t captureCheckFailure = 0;
        uintptr_t captureInvalidArrayCount = 0;
        uintptr_t captureMakePackagePath = 0;
        uintptr_t captureLoadPackage = 0;
        uintptr_t captureFlushRequest = 0;
        uintptr_t captureLoadingSuspended = 0;
        uintptr_t captureIsPartitionInitialized = 0;
        uintptr_t captureUninitializePartition = 0;
        uintptr_t captureEnumeratePartitions = 0;
        uintptr_t captureForceUnload = 0;
    };

    bool Resolve(
        MiniMap::Services::IRequiredScanner& scanner,
        ResolvedAddresses& addresses);

    /** Resolves capture, package-load and renderer bindings through the plugin-wide required scanner.
     * No scanner or executable-address ownership survives the borrowed load callback.
     */
    class Fingerprints final
    {
    public:
        /** Borrows the keys paired with the required capture and renderer binding inventories. */
        static std::span<const char* const> CaptureBindingKeys();

        /** Resolves every required capture dependency; publishes no partial addresses on failure. */
        static bool ResolveCaptureBindings(MiniMap::Services::IRequiredScanner& scanner,
            ResolvedAddresses& addresses);

    private:
        using AddressField = uintptr_t ResolvedAddresses::*;
        /** Associates a capture renderer fingerprint with its resolved address destination. */
        struct RendererBinding
        {
            const char* Name;
            const char* Pattern;
            MiniMap::Services::AddressKind Kind;
            AddressField Field;
        };
        /** Borrows patterns paired with the required binding keys. */
        static std::span<const char* const> CaptureBindingPatterns() noexcept;
        /** Borrows destinations for atomic address publication. */
        static std::span<const AddressField> CaptureBindingFields() noexcept;
        /** Decodes the verified startup MOV's RIP-relative function-pointer destination. */
        static uintptr_t DecodeLoadingSuspendedGlobal(uintptr_t anchor);
        /** Decodes the StreamingPolicy displacement from the resolved native completion function. */
        static uintptr_t DecodeStreamingPolicyOffset(uintptr_t anchor);
        /** Decodes the runtime-cell data displacement before native virtual bounds dispatch. */
        static uintptr_t DecodeRuntimeCellDataOffset(uintptr_t anchor);
        /** Decodes the native PostLoad map-data load back to the genuine enclosing preload map. */
        static uintptr_t DecodeWorldTypePreloadMap(uintptr_t anchor);
        /** Resolves renderer-only entry points inside capture admission, including the validated GEngine storage. */
        static bool ResolveRendererBindings(MiniMap::Services::IRequiredScanner& scanner,
            ResolvedAddresses& addresses);
        /** Resolves the renderer's native functions as one capture-local prerequisite group. */
        static bool ResolveRendererFunctionBindings(MiniMap::Services::IRequiredScanner& scanner,
            ResolvedAddresses& addresses);
        /** Resolves one group of native renderer fingerprints without publishing partial output. */
        static bool ResolveRendererBindingGroup(MiniMap::Services::IRequiredScanner& scanner,
            ResolvedAddresses& addresses, std::span<const RendererBinding> bindings);
        /** Borrows the native renderer function fingerprints required by capture admission. */
        static std::span<const RendererBinding> RendererBindings() noexcept;
        /** Resolves the ABI facts consumed by the renderer from matched native instructions. */
        static bool ResolveRendererAbiLayout(MiniMap::Services::IRequiredScanner& scanner,
            const ResolvedAddresses& addresses, RendererAbiLayout& layout);
        /** Copies the fully resolved renderer group into capture admission's temporary address set. */
        static void CopyRendererBindings(ResolvedAddresses& destination,
            const ResolvedAddresses& source);
        /** Decodes and validates a typed RIP-relative global reference in the main executable. */
        static uintptr_t DecodeRendererGlobal(uintptr_t anchor, std::array<uint8_t, 4> opcode,
            uint8_t opcodeSize, uint8_t displacementOffset, uint8_t instructionSize,
            std::size_t storageSize, std::size_t alignment);
        /** Resolves a validated RIP-relative instruction to its in-image storage target. */
        static uintptr_t DecodeRendererGlobalTarget(uintptr_t image, uintptr_t imageEnd,
            uintptr_t anchor, std::array<uint8_t, 4> opcode, uint8_t opcodeSize,
            uint8_t displacementOffset, uint8_t instructionSize,
            std::size_t storageSize, std::size_t alignment);
        /** Creates the supported layout contract after renderer function fingerprints resolve. */
        static RendererAbiLayout CreateRendererAbiLayout() noexcept;
        /** Reads the native view constructor's derived options-member displacements. */
        static bool DecodeViewOptionsMembers(uintptr_t constructor,
            RendererAbiLayout& layout) noexcept;
        /** Reads the Engine manager displacement from a matched native gather call site. */
        static bool DecodeEngineExtensionsMember(uintptr_t instruction,
            RendererMemberLayout& member) noexcept;
        /** Confirms a RIP target lies in readable, non-executable main-image section data. */
        static bool IsReadableImageDataRange(uintptr_t image, uint32_t imageSize,
            uintptr_t sectionTable, uint16_t sectionCount, uintptr_t target, std::size_t byteCount);
    };
}
