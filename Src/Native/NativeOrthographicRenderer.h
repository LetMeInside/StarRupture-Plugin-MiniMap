// Defines the opaque Terrain Service contract for a native off-screen orthographic view submission.
#pragma once

#include <cstdint>

namespace MiniMapFingerprints
{
    struct ResolvedAddresses;
}

namespace MiniMapNative
{
    /** Carries capture-local camera and output values without exposing Unreal types to service headers. */
    struct NativeOrthographicRenderRequest
    {
        std::uint32_t Width = 0;
        std::uint32_t Height = 0;
        double ViewOrigin[3]{};
        double ViewRotationDegrees[3]{};
        double OrthoProjection[4]{};
        bool UsePerspectiveProjection = false;
        float FieldOfViewDegrees = 90.0f;
        float BackgroundColor[4]{};
        float LodDistanceFactor = 1.0f;
        float FarViewDistance = 0.0f;
        bool EnableEyeAdaptation = false;
        bool OverrideManualExposure = false;
        bool ApplyPhysicalCameraExposure = false;
        float AutoExposureBias = 0.0f;
        void* ViewState = nullptr;
        void* DepthTargetResource = nullptr;
        void* DepthConversionReceipt = nullptr;
    };

    /** Bridges an isolated private scene to the Shipping renderer without exporting UE types. */
    class NativeOrthographicRenderer final
    {
    public:
        /** Resolves typed renderer calls inside the UE-only translation unit from startup bindings. */
        static bool Initialize(const MiniMapFingerprints::ResolvedAddresses& addresses,
            const char** failureReason = nullptr) noexcept;
        /** Allocates the renderer-owned persistent state for a registered scene component. */
        static void* AllocateViewState(void* sceneComponent) noexcept;
        /** Starts UE's deferred view-state cleanup after all submission fences have completed. */
        static void DestroyViewState(void* viewState) noexcept;
        /** Submits one finite normal orthographic view into the retained render target resource. */
        static bool Submit(void* world, void* sceneComponent, void* renderTargetResource,
            const NativeOrthographicRenderRequest& request) noexcept;
        /** Clears callable state when the process native API is shut down. */
        static void Shutdown() noexcept;
    };
}
