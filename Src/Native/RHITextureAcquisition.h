#pragma once

// Native Unreal RHI boundary for passing a render-target resource from the
// game thread to render-thread acquisition of an independently owned RHI ref.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/NativeTextureReference.h>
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
        // Gets the game-thread-managed resource pointer without dereferencing it.
        // The caller must keep the render target rooted and unreinitialized until
        // the render thread has acquired its RHI reference.
        // Returns null when the target, API, or game-thread contract is unavailable.
        static void* GetRenderTargetResourceOnGameThread(
            SDK::UTextureRenderTarget2D* renderTarget);

        /** Acquires an engine-owned RHI reference on the render thread into an opaque host holder. */
        static bool AcquireRenderThreadTexture(void* context, void* renderTargetResource,
            MiniMapLib::Services::Map::Native::NativeTextureReference& reference) noexcept;

        /** Releases the host holder on the render thread after library GPU retirement. */
        static void ReleaseRenderThreadTexture(void* context,
            MiniMapLib::Services::Map::Native::NativeTextureReference& reference) noexcept;

    private:
        /** Keeps the engine smart reference in host-compiled storage with host-paired destruction. */
        struct OwnedTextureReference;

        // This utility type groups native acquisition and has no instances.
        RHITextureAcquisition() = delete;
    };
}
#endif
