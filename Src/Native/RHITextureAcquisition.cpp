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
#include <TextureResource.h>
#include <new>
#include <utility>

static_assert(sizeof(FTextureRHIRef) <= sizeof(MiniMapLib::Native::NativeOrthographicTextureStorage));
static_assert(alignof(FTextureRHIRef) <= alignof(MiniMapLib::Native::NativeOrthographicTextureStorage));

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

/** Adjusts the borrowed concrete render-target resource to the base consumed by native view-family APIs. */
void* MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetBase(
    void* renderTargetResource) noexcept
{
    if (!renderTargetResource)
        return nullptr;
    auto* textureResource = static_cast<FTextureRenderTargetResource*>(renderTargetResource);
    return static_cast<FRenderTarget*>(textureResource);
}

/** Constructs the same copied FTextureRHIRef directly in the renderer's aligned opaque storage. */
void MiniMapBuildingMapNative::RHITextureAcquisition::ConstructTextureReference(
    void* storage, void* renderTargetResource) noexcept
{
    auto* textureResource = static_cast<FTextureRenderTargetResource*>(renderTargetResource);
    new (storage) FTextureRHIRef(textureResource->GetRenderTargetTexture());
}

/** Destroys the in-place reference at the renderer extension's existing final release point. */
void MiniMapBuildingMapNative::RHITextureAcquisition::DestroyTextureReference(void* storage) noexcept
{
    static_cast<FTextureRHIRef*>(storage)->~FTextureRHIRef();
}

/** Reads whether the in-place native reference has a live RHI texture. */
bool MiniMapBuildingMapNative::RHITextureAcquisition::IsTextureReferenceValid(const void* storage) noexcept
{
    return static_cast<const FTextureRHIRef*>(storage)->IsValid();
}

/** Reports native descriptor facts without taking over the library's compatibility policy. */
bool MiniMapBuildingMapNative::RHITextureAcquisition::GetTextureReferenceDescription(
    const void* storage,
    MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription& description) noexcept
{
    const auto* textureReference = static_cast<const FTextureRHIRef*>(storage);
    const FRHITextureDesc& nativeDescription = (*textureReference)->GetDesc();
    description.PixelFormat = nativeDescription.Format == PF_R32_FLOAT ?
        MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription::Format::R32Float :
        MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription::Format::Other;
    description.Width = nativeDescription.Extent.X;
    description.Height = nativeDescription.Extent.Y;
    description.SampleCount = nativeDescription.NumSamples;
    return true;
}

/** Borrows the same native texture pointer previously read from FTextureRHIRef::GetReference. */
void* MiniMapBuildingMapNative::RHITextureAcquisition::GetTextureReferencePointer(
    const void* storage) noexcept
{
    return static_cast<const FTextureRHIRef*>(storage)->GetReference();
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
