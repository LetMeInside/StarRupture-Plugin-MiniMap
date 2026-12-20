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
#include <RHIResources.h>
#include <RenderResource.h>
#include <new>
#include <utility>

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

/** Owns one copied FTextureRHIRef entirely inside the consumer module. */
struct MiniMapBuildingMapNative::RHITextureAcquisition::OwnedTextureReference final
{
    FTextureRHIRef Texture;
};

/** Copies the resource's engine smart reference into consumer-owned storage on the render thread. */
bool MiniMapBuildingMapNative::RHITextureAcquisition::AcquireRenderThreadTexture(void*,
    void* renderTargetResource,
    MiniMapLib::Services::Map::Native::NativeTextureReference& reference) noexcept
{
    if (reference.Owner || reference.Texture || !renderTargetResource)
    {
        return false;
    }

    // The target resource's verified first-base chain reaches FTexture at offset zero.
    auto* texture = reinterpret_cast<FTexture*>(renderTargetResource);
    FTextureRHIRef acquiredTexture = texture->GetTextureRHI();
    if (!acquiredTexture)
    {
        return false;
    }

    auto* owner = new (std::nothrow)
        MiniMapBuildingMapNative::RHITextureAcquisition::OwnedTextureReference{
            std::move(acquiredTexture)};
    if (!owner)
    {
        return false;
    }

    reference.Owner = owner;
    reference.Texture = owner->Texture.GetReference();
    return reference.Texture != nullptr;
}

/** Destroys the host-owned FTextureRHIRef after the library has retired its GPU use. */
void MiniMapBuildingMapNative::RHITextureAcquisition::ReleaseRenderThreadTexture(void*,
    MiniMapLib::Services::Map::Native::NativeTextureReference& reference) noexcept
{
    delete static_cast<OwnedTextureReference*>(reference.Owner);
    reference.Owner = nullptr;
    reference.Texture = nullptr;
}

#endif
