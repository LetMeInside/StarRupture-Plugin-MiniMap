// Passes the game-thread-managed target resource to render-thread RHI acquisition.
#if defined(MODLOADER_CLIENT_BUILD)
#include "NativeApi.h"
#include "RHITextureAcquisition.h"

// Returns the borrowed resource when renderTarget and the admitted game-thread accessor are available.
// The target owner must remain rooted and avoid reinitialization until render-thread acquisition completes.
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
