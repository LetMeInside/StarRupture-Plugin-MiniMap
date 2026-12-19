// Passes the game-thread-managed target resource to render-thread RHI acquisition.
#if defined(MODLOADER_CLIENT_BUILD)
#define WIN32_LEAN_AND_MEAN
#define NOGDI
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <Windows.h>
#include <strsafe.h>
#undef Yield
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#include "NativeApi.h"
#include "RHITextureAcquisition.h"

// Returns the borrowed target resource pointer without dereferencing it.
// The renderer must retain and avoid reinitializing the target until the render callback acquires its RHI reference.
void* MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetResourceOnGameThread(
    SDK::UTextureRenderTarget2D* renderTarget)
{
    const auto* api = MiniMapNative::Get();
    if (!renderTarget || !api || !api->player.isGameThread || !api->player.isGameThread() ||
        !api->texture.getRenderTargetResource)
    {
        return nullptr;
    }

    return api->texture.getRenderTargetResource(renderTarget);
}

#endif
