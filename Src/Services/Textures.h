#pragma once
#include <MiniMapLib/Services/Textures.h>

namespace SDK { class UTexture2D; }

namespace MiniMap::Services
{
    class ITextures : public ITextureBackend
    {
    public:
        virtual UploadState CopyTexture2D(
            SDK::UTexture2D& borrowedSource,
            const TextureRequest& request,
            OwnedTexture& emptyOutput) noexcept = 0;
    };
}
