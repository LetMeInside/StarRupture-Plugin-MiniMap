// Assembles Building-specific texture ownership with neutral GPU readback bindings.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureBuildingSpriteReadbackBindings.h"
#include "StarRuptureBuildingSpriteRendererBindings.h"
#include "Services/Map/Native/StarRuptureNativeGpuReadbackBindings.h"
#include <MiniMapLib/Services/Map/Native/UnrealTextureReferenceAdapter.h>

namespace MiniMapBuildingMapNative::Host
{
    /** Creates Building callbacks while keeping renderer admission scoped to Building capture. */
    MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings
        StarRuptureBuildingSpriteReadbackBindings::Create(void* context)
    {
        MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings bindings{};
        if (context == nullptr || !IsAvailable(context))
        {
            return bindings;
        }
        bindings.Context = context;
        bindings.IsAvailable = &IsAvailable;
        bindings.Texture.Context = context;
        bindings.Texture.Acquire =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::AcquireRenderThreadTexture;
        bindings.Texture.Release =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::ReleaseRenderThreadTexture;
        bindings.Readback = MiniMapNative::Host::StarRuptureNativeGpuReadbackBindings::Create(context);
        return bindings;
    }

    /** Keeps Building capture admission tied to its renderer's required native operations. */
    bool StarRuptureBuildingSpriteReadbackBindings::IsAvailable(void* context)
    {
        return StarRuptureBuildingSpriteRendererBindings::IsAvailable(context);
    }
}
#endif
