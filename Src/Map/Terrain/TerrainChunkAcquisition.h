// Shared synchronous BC1/CPU registered-image acquisition and RGBA texture upload.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainSource.h"
#include "../../Services/Textures.h"
#include "Native/TextureAccess.h"
#include <vector>

namespace MiniMapTerrainSource
{
    /** Borrows native data only during Load; the caller owns the final receipt slot. */
    class TerrainChunkAcquisition
    {
    public:
        /** Uploads one 256-square chunk from native BC1 or owned CPU pixels into the caller's receipt. */
        static MiniMapLib::Services::Texture Load(const SourceTile& tile, int x, int y,
            MiniMapLib::Services::OwnedTexture& owner, bool& uncertain);
        /** Waits through the existing native readiness operation. Game-thread only; the caller must
         * re-resolve its source/session after this potentially reentrant call before further native access.
         * Texture is borrowed only for this operation; no cache, conversion or upload is performed.
         */
        static bool WaitForTexture(SDK::UTexture2D* texture);
        /** Queries the existing BC1 platform/mip checks on an already-ready synchronous source borrow.
         * Caller establishes native lifetime/readiness; returned native metadata must not escape that
         * operation. This source-only helper does no waiting, cache IO, decoding or texture publication.
         */
        static bool ReadReadyMetadata(const SourceTile& tile, SDK::UTexture2D* texture,
            MiniMapNative::TextureAccess::PlatformData& platform,
            MiniMapNative::TextureAccess::MipData& mip);
    private:
        /** Waits for native readiness and re-resolves registered textures after reentrancy. */
        static bool ResolveReadyTexture(const SourceTile& tile, SDK::UTexture2D*& texture);
        /** Queries and validates BC1 platform/mip-zero metadata without retaining native pointers. */
        static bool ReadMetadata(const SourceTile& tile,
            MiniMapNative::TextureAccess::PlatformData& platform,
            MiniMapNative::TextureAccess::MipData& mip);
        /** Enforces existing full 2048-square BC1 platform requirements plus registration metadata. */
        static bool ValidPlatform(const SourceTile& tile,
            const MiniMapNative::TextureAccess::PlatformData& platform);
        /** Copies and extracts one registered native BC1 chunk without cache I/O. */
        static bool ReadCompressed(const SourceTile& tile, int x, int y,
            std::vector<uint8_t>& compressed);
        /** Extracts one owned RGBA/BGRA image chunk and pads incomplete edges by clamping pixels. */
        static bool ExtractCpuChunk(const RegisteredTerrainImage& image, int x, int y,
            std::vector<uint8_t>& rgba);
        /** Copies native BulkData and frees it through the paired allocator even on exceptions. */
        static bool CopyChunk(int x, int y,
            const MiniMapNative::TextureAccess::MipData& mip, std::vector<uint8_t>& compressed);
        /** Validates the upload receipt while preserving all uncertain/retained outcomes. */
        static MiniMapLib::Services::Texture FinishUpload(MiniMapLib::Services::UploadState result,
            MiniMapLib::Services::OwnedTexture& owner, bool& uncertain);
    };
}
#endif
