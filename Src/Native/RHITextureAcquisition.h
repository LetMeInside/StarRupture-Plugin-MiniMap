#pragma once

// Native Unreal RHI boundary for passing a render-target resource from the
// game thread to render-thread acquisition of an independently owned RHI ref.
#if defined(MODLOADER_CLIENT_BUILD)
namespace SDK
{
    class UTextureRenderTarget2D;
}

namespace MiniMapBuildingMapNative
{
    // Separates game-thread resource lookup from render-thread RHI acquisition
    // without exposing Unreal layout assumptions to Building Map code.
    class RHITextureAcquisition final
    {
    public:
        /** Returns renderTarget's borrowed resource on the game thread while its owner stays rooted. */
        static void* GetRenderTargetResourceOnGameThread(
            SDK::UTextureRenderTarget2D* renderTarget);

    private:
        /** Groups the host target lookup operation and has no instances. */
        RHITextureAcquisition() = delete;
    };
}
#endif
