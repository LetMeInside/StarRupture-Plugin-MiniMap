#pragma once
#include <MiniMapLib/Services/Textures.h>

namespace SDK { class UTexture2D; }

namespace MiniMap::Services
{
    using MiniMapLib::Services::FreeSlots;
    using MiniMapLib::Services::ITextureBackend;
    using MiniMapLib::Services::OwnedTexture;
    using MiniMapLib::Services::ReleaseState;
    using MiniMapLib::Services::Texture;
    using MiniMapLib::Services::TextureRequest;
    using MiniMapLib::Services::TextureSize;
    using MiniMapLib::Services::UploadState;
    class ITextures : public ITextureBackend
    {
    public:
        virtual UploadState CopyTexture2D(
            SDK::UTexture2D& borrowedSource,
            const TextureRequest& request,
            OwnedTexture& emptyOutput) noexcept = 0;
    };
}
