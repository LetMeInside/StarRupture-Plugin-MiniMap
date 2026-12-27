// Acquires registered CPU images or native BC1 chunks and uploads their RGBA pixels.
// Native borrows never enter resident state.
#include "TerrainChunkAcquisition.h"
#include "../../Services/Textures.h"
#if defined(MODLOADER_CLIENT_BUILD)
#include "RegisteredTerrainSource.h"
#include "TerrainChunks.h"
#include <MiniMapLib/Services/Map/Terrain/TerrainProfile.h>
#include "Native/NativeApi.h"
#include "Map/Map.h"
#include "Services/Runtime.h"
#include "SDK/Engine_classes.hpp"
#include "plugin_helpers.h"
#include <algorithm>
#include <memory>

namespace MiniMapTerrainSource
{
    MiniMapLib::Services::Texture TerrainChunkAcquisition::Load(const SourceTile& tile, int x, int y,
        MiniMapLib::Services::OwnedTexture& owner, bool& uncertain)
    {
        auto* textures = MiniMap::Services::TryTextures();
        if (!textures || !textures->Available()) return {};
        std::vector<uint8_t> rgba;
        if (tile.RegisteredImage && tile.RegisteredImage->Type ==
            RegisteredTerrainImage::SourceType::CpuOwnedPixels)
        {
            if (!ExtractCpuChunk(*tile.RegisteredImage, x, y, rgba))
            {
                LOG_ERROR("MiniMap: terrain CPU chunk extraction failed radiationLevel = %d, grid = (%d, %d), chunk = (%d, %d), source = %s",
                    tile.RadiationLevel, tile.GridX, tile.GridY, x, y,
                    tile.RegisteredImage->SourceId.c_str());
                return {};
            }
        }
        else
        {
            std::vector<uint8_t> compressed;
            if (!ReadCompressed(tile, x, y, compressed)) return {};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::Decode);
#endif
            if (!MiniMapTerrainChunks::DecodeBC1Chunk(compressed, rgba))
            {
                LOG_ERROR("MiniMap: terrain BC1 chunk decode failed radiationLevel = %d, grid = (%d, %d), chunk = (%d, %d), compressedBytes = %llu",
                    tile.RadiationLevel, tile.GridX, tile.GridY, x, y,
                    static_cast<unsigned long long>(compressed.size()));
                return {};
            }
        }
        const MiniMapLib::Services::TextureSize size{256, 256};
        const MiniMapLib::Services::TextureRequest request{{}, size};
        MiniMapLib::Services::Texture texture;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::Upload);
            MiniMapLib::TerrainProfile::UploadResult result;
#endif
            texture = FinishUpload(textures->UploadRGBA(rgba, size, request, owner), owner, uncertain);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            result.Success = texture.id != 0 && !uncertain;
#endif
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (texture.id != 0 && !uncertain)
            LOG_INFO("MiniMap: terrain: loaded R%d grid=(%d, %d) chunk=(%d, %d) source=%s image=%s",
                tile.RadiationLevel, tile.GridX, tile.GridY, x, y,
                tile.RegisteredImage && tile.RegisteredImage->Type ==
                    RegisteredTerrainImage::SourceType::CpuOwnedPixels ? "cpu" : "mip0",
                tile.RegisteredImage ? tile.RegisteredImage->SourceId.c_str() : "game");
#endif
        return texture;
    }

    bool TerrainChunkAcquisition::ResolveReadyTexture(const SourceTile& tile, SDK::UTexture2D*& texture)
    {
        texture = tile.Texture;
        const auto generation = MiniMapMap::GetWorldGeneration();
        const auto selection = RegisteredTerrainSource::Revision();
        SourceTile resolved;
        if (tile.RegisteredImage)
        {
            if (!RegisteredTerrainSource::ResolveTexture(*tile.RegisteredImage, resolved)) return false;
            texture = resolved.Texture;
        }
        if (!WaitForTexture(texture)) return false;
        if (tile.RegisteredImage)
        {
            texture = nullptr;
            resolved = {};
            if (generation != MiniMapMap::GetWorldGeneration() ||
                selection != RegisteredTerrainSource::Revision() || !MiniMapMap::GameplayReady() ||
                !RegisteredTerrainSource::ResolveTexture(*tile.RegisteredImage, resolved)) return false;
            texture = resolved.Texture;
        }
        return true;
    }

    /** Waits for texture initialization and streaming with completion events enabled.
     * Visual mip interpolation depends on a render clock advanced by subsequent engine ticks.
     * Waiting for it here can prevent the game thread from reaching those ticks.
     */
    bool TerrainChunkAcquisition::WaitForTexture(SDK::UTexture2D* texture)
    {
        const auto* native = MiniMapNative::Get();
        if (!texture || !native || !native->texture.waitForPendingInitOrStreaming) return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::Readiness);
#endif
        native->texture.waitForPendingInitOrStreaming(texture, false, true);
        return true;
    }

    bool TerrainChunkAcquisition::ValidPlatform(const SourceTile& tile,
        const MiniMapNative::TextureAccess::PlatformData& platform)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::PlatformValidation);
#endif
        if (platform.PixelFormat != 5 || platform.VTData || platform.SizeX != 2048 ||
            platform.SizeY != 2048 || platform.MipCount <= 0 || !platform.HasMipPointers) return false;
        if (!tile.RegisteredImage) return true;
        const auto& image = *tile.RegisteredImage;
        return image.IsValid() && image.WidthPixels == platform.SizeX &&
            image.HeightPixels == platform.SizeY && image.SRGB == platform.SRGB;
    }

    /** Preserves legacy readiness then metadata ordering without copying registered-image owners. */
    bool TerrainChunkAcquisition::ReadMetadata(const SourceTile& tile,
        MiniMapNative::TextureAccess::PlatformData& platform,
        MiniMapNative::TextureAccess::MipData& mip)
    {
        SDK::UTexture2D* texture = nullptr;
        if (!ResolveReadyTexture(tile, texture)) return false;
        return ReadReadyMetadata(tile, texture, platform, mip);
    }

    /** Reuses the active metadata validation without coupling native inspection to cache/upload work. */
    bool TerrainChunkAcquisition::ReadReadyMetadata(const SourceTile& tile, SDK::UTexture2D* texture,
        MiniMapNative::TextureAccess::PlatformData& platform,
        MiniMapNative::TextureAccess::MipData& mip)
    {
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::PlatformQuery);
#endif
            if (!MiniMapNative::TextureAccess::QueryPlatformData(texture, platform))
            {
                LOG_ERROR("MiniMap: terrain platform metadata query failed radiationLevel = %d, grid = (%d, %d), texture = %p",
                    tile.RadiationLevel, tile.GridX, tile.GridY, static_cast<void*>(texture));
                return false;
            }
        }
        if (!ValidPlatform(tile, platform))
        {
            LOG_ERROR("MiniMap: terrain: unsupported terrain source size=%dx%d format=%u",
                platform.SizeX, platform.SizeY, static_cast<unsigned>(platform.PixelFormat));
            return false;
        }
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::MipQuery);
#endif
            if (!MiniMapNative::TextureAccess::QueryMipData(platform, 0, mip))
            {
                LOG_ERROR("MiniMap: terrain mip metadata query failed radiationLevel = %d, grid = (%d, %d), mip = 0, platformSize = %dx%d, mipCount = %d",
                    tile.RadiationLevel, tile.GridX, tile.GridY,
                    platform.SizeX, platform.SizeY, platform.MipCount);
                return false;
            }
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::MipValidation);
#endif
        const int64_t expectedBytes = static_cast<int64_t>(mip.SizeX / 4) * (mip.SizeY / 4) * 8;
        const bool validMip = mip.SizeX == platform.SizeX && mip.SizeY == platform.SizeY && mip.SizeZ != 0 &&
            mip.BulkData && mip.BulkSize == expectedBytes;
        if (!validMip)
        {
            LOG_ERROR("MiniMap: terrain mip metadata invalid radiationLevel = %d, grid = (%d, %d), mipSize = %dx%dx%d, bulkBytes = %lld, expectedBytes = %lld, bulkData = %s",
                tile.RadiationLevel, tile.GridX, tile.GridY, mip.SizeX, mip.SizeY, mip.SizeZ,
                static_cast<long long>(mip.BulkSize), static_cast<long long>(expectedBytes),
                mip.BulkData ? "available" : "missing");
        }
        return validMip;
    }

    bool TerrainChunkAcquisition::ReadCompressed(const SourceTile& tile, int x, int y,
        std::vector<uint8_t>& compressed)
    {
        MiniMapNative::TextureAccess::PlatformData platform;
        MiniMapNative::TextureAccess::MipData mip;
        return ReadMetadata(tile, platform, mip) && CopyChunk(x, y, mip, compressed);
    }

    bool TerrainChunkAcquisition::ExtractCpuChunk(const RegisteredTerrainImage& image,
        int chunkX, int chunkY, std::vector<uint8_t>& rgba)
    {
        if (image.Type != RegisteredTerrainImage::SourceType::CpuOwnedPixels || !image.IsValid()) return false;
        int pixelX = 0;
        int pixelY = 0;
        int validWidth = 0;
        int validHeight = 0;
        if (!image.GetChunkPixelBounds(chunkX, chunkY, pixelX, pixelY, validWidth, validHeight)) return false;
        constexpr size_t bytesPerPixel = 4;
        constexpr size_t chunkRowBytes = 256u * bytesPerPixel;
        rgba.resize(chunkRowBytes * 256u);
        for (int row = 0; row < 256; ++row)
        {
            const size_t sourceY = static_cast<size_t>(pixelY + (std::min)(row, validHeight - 1));
            const uint8_t* sourceRow = image.CpuPixels->Bytes.data() + sourceY * image.RowStrideBytes;
            uint8_t* destinationRow = rgba.data() + static_cast<size_t>(row) * chunkRowBytes;
            for (int column = 0; column < 256; ++column)
            {
                const size_t sourceX = static_cast<size_t>(pixelX + (std::min)(column, validWidth - 1));
                const uint8_t* sourcePixel = sourceRow + sourceX * bytesPerPixel;
                uint8_t* destinationPixel = destinationRow + static_cast<size_t>(column) * bytesPerPixel;
                if (image.PixelFormat == RegisteredTerrainImage::Format::BGRA8)
                {
                    destinationPixel[0] = sourcePixel[2];
                    destinationPixel[1] = sourcePixel[1];
                    destinationPixel[2] = sourcePixel[0];
                }
                else
                {
                    destinationPixel[0] = sourcePixel[0];
                    destinationPixel[1] = sourcePixel[1];
                    destinationPixel[2] = sourcePixel[2];
                }
                destinationPixel[3] = sourcePixel[3];
            }
        }
        return true;
    }

    bool TerrainChunkAcquisition::CopyChunk(int x, int y,
        const MiniMapNative::TextureAccess::MipData& mip, std::vector<uint8_t>& compressed)
    {
        void* copy = nullptr;
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::BulkCopy);
#endif
            if (!MiniMapNative::TextureAccess::CopyBulkData(mip, &copy, false) || !copy)
            {
                LOG_ERROR("MiniMap: terrain mip bulk copy failed chunk = (%d, %d), mipSize = %dx%d, bulkBytes = %lld",
                    x, y, mip.SizeX, mip.SizeY, static_cast<long long>(mip.BulkSize));
                return false;
            }
        }
        const std::unique_ptr<void, decltype(&MiniMapNative::TextureAccess::FreeBulkDataCopy)> owner(
            copy, &MiniMapNative::TextureAccess::FreeBulkDataCopy);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapLib::TerrainProfile::Scope profile(MiniMapLib::TerrainProfile::Phase::RequestedExtraction);
#endif
        const bool extracted = MiniMapTerrainChunks::ExtractBC1Chunk(static_cast<const uint8_t*>(copy),
            mip.SizeX, mip.SizeY, x, y, compressed);
        if (!extracted)
        {
            LOG_ERROR("MiniMap: terrain BC1 chunk extraction failed chunk = (%d, %d), mipSize = %dx%d",
                x, y, mip.SizeX, mip.SizeY);
        }
        return extracted;
    }

    MiniMapLib::Services::Texture TerrainChunkAcquisition::FinishUpload(
        MiniMapLib::Services::UploadState result, MiniMapLib::Services::OwnedTexture& owner, bool& uncertain)
    {
        using MiniMapLib::Services::UploadState;
        MiniMapLib::Services::Texture texture;
        switch (result)
        {
        case UploadState::Complete:
        {
            const auto size = owner.Size();
            texture = owner.View();
            uncertain = !owner.IsValidated() || texture.id == 0 || !size ||
                size->width != 256 || size->height != 256;
            break;
        }
        case UploadState::OwnershipUncertain:
            uncertain = true;
            break;
        case UploadState::Unavailable:
        case UploadState::Rejected:
            uncertain = owner.HasRecord();
            break;
        }
        return texture.id == 0 || uncertain ? MiniMapLib::Services::Texture{} : texture;
    }
}
#endif
