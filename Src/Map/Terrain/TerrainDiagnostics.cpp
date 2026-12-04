// Preserves the existing F8 native terrain diagnostic.
#include "DiagnosticExports.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)

#include "TerrainDiagnostics.h"
#include "ForgottenEngineDiagnostics.h"
#include "ForgottenEngineInfectionDiagnostics.h"
#include "Map/Map.h"
#include "Map/RuntimeFieldAccess.h"
#include "TerrainChunks.h"
#include "TerrainSource.h"

#include "SDK/Chimera_classes.hpp"
#include "SDK/Engine_classes.hpp"
#include "SDK/ChimeraUI_classes.hpp"
#include "Native/NativeApi.h"
#include "Native/TextureAccess.h"

#include <cmath>

#include "plugin.h"
#include "plugin_helpers.h"
#include "Services/Runtime.h"
#include "Services/Textures.h"
#include "Services/RuntimeEvents.h"
#include "Services/Input.h"
#include "Native/MapMenuDevSettingsLookup.h"

#include <atomic>
#include <cstdint>
#include <chrono>
#include <optional>
#include <span>
#include <vector>

namespace
{
    MiniMap::Services::Registration g_tickRegistration{};
    bool g_pluginSelfAvailable = false;
    SDK::UCrMapMenuTerrainData* g_terrainData = nullptr;

    enum class DiagnosticTextureState
    {
        Empty,
        Ready,
        Latched
    };

    MiniMap::Services::OwnedTexture g_terrainTexture;
    MiniMap::Services::OwnedTexture g_referenceTerrainTexture;
    DiagnosticTextureState g_terrainTextureState = DiagnosticTextureState::Empty;
    DiagnosticTextureState g_referenceTerrainTextureState = DiagnosticTextureState::Empty;

    std::atomic<bool> g_diagnosticPending = false;

    bool g_diagnosticKeyRegistered = false;
    MiniMap::Services::Registration g_diagnosticBinding{};
    bool g_tickRegistered = false;

    constexpr const char* kDiagnosticTextureName =
        "MiniMap_Terrain_Current";

    constexpr const char* kDiagnosticChunkTextureName =
        "MiniMap_Terrain_Current_Chunk";

    constexpr const char* kDiagnosticKey = "F8";





    const char* GetPixelFormatName(
        uint8_t pixelFormat)
    {
        switch (pixelFormat)
        {
        case 2:
            return "PF_B8G8R8A8";

        case 5:
            return "PF_DXT1";

        case 7:
            return "PF_DXT5";

        case 23:
            return "PF_BC5";

        case 37:
            return "PF_R8G8B8A8";

        case 56:
            return "PF_BC7";

        default:
            return "<other>";
        }
    }


    void ProcessTerrainDiagnostic()
    {
        auto* self = GetSelf();
        LOG_INFO(
            "MiniMap: processing F8 terrain diagnostic "
            "on game-thread tick");

        if (!g_pluginSelfAvailable ||
            self == nullptr ||
            self->hooks == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "plugin hooks are unavailable");

            return;
        }

        if (!MiniMapMap::HasWorld())
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "active gameplay world is unavailable");

            return;
        }

        if (g_terrainTextureState == DiagnosticTextureState::Ready)
        {
            const auto texture = g_terrainTexture.View();
            LOG_INFO(
                "MiniMap: F8 diagnostic: "
                "terrain texture is already loaded: id=%llu",
                static_cast<unsigned long long>(texture.id));

            return;
        }

        auto* textures = MiniMap::Services::TryTextures();
        if (textures == nullptr || !textures->Available())
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "ImGui texture interface is unavailable");

            return;
        }

        const MiniMapNative::NativeApi* native =
            MiniMapNative::Get();

        if (native == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "native API is unavailable");

            return;
        }

        const auto& assetApi =
            native->asset;

        const auto& textureApi =
            native->texture;

        if (assetApi.loadSynchronous == nullptr ||
            textureApi.getBrushTexture == nullptr ||
            textureApi.getNumResidentMips == nullptr ||
            textureApi.getNumMipsAllowed == nullptr ||
            textureApi.getNumMips == nullptr ||
            textureApi.streamIn == nullptr ||
            textureApi.waitForPendingInitOrStreaming == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "native API is incomplete");

            return;
        }

        // ---------------------------------------------------------------------
        // Obtain the local pawn's physical world position.
        //
        // World ownership and player discovery are map-wide responsibilities.
        // Terrain consumes only the resulting physical world position.
        // ---------------------------------------------------------------------

        SDK::FVector playerLocation = {};

        if (!MiniMapMap::TryGetPlayerWorldPosition(
            playerLocation))
        {
            return;
        }

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "player world location=(%.3f, %.3f, %.3f)",
            playerLocation.X,
            playerLocation.Y,
            playerLocation.Z);

        // ---------------------------------------------------------------------
        // Load UCrMapMenuTerrainData.
        // ---------------------------------------------------------------------

        auto* devSettings = MiniMapNative::FindMapMenuDevSettingsCDO(true);

        if (devSettings == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "CrMapMenuDevSettings CDO was not found");

            return;
        }

        const MiniMapTerrainSource::FieldOffsets& fieldOffsets =
            MiniMapTerrainSource::GetFieldOffsets();
        auto* terrainDataSoftPtr =
            MiniMap::MapRuntimeAccess::Field<
                SDK::TSoftObjectPtr<SDK::UCrMapMenuTerrainData>>(
                    devSettings,
                    fieldOffsets.DevSettingsTerrainData);

        if (terrainDataSoftPtr == nullptr)
        {
            return;
        }

        SDK::UObject* loadedObject =
            assetApi.loadSynchronous(
                terrainDataSoftPtr);

        if (loadedObject == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "TerrainData could not be loaded");

            return;
        }

        auto* loadedTerrainData =
            static_cast<SDK::UCrMapMenuTerrainData*>(
                loadedObject);

        g_terrainData =
            loadedTerrainData;

        const SDK::FVector3f* pivot = MiniMap::MapRuntimeAccess::Field<SDK::FVector3f>(
            loadedTerrainData, fieldOffsets.TerrainDataPivot);
        const SDK::FVector3f* segmentSize = MiniMap::MapRuntimeAccess::Field<SDK::FVector3f>(
            loadedTerrainData, fieldOffsets.TerrainDataSegmentSize);
        const auto* segments = MiniMap::MapRuntimeAccess::Field<
            SDK::TArray<SDK::FCrTerrainSegmentData>>(
                loadedTerrainData, fieldOffsets.TerrainDataSegments);
        if (pivot == nullptr || segmentSize == nullptr || segments == nullptr)
        {
            return;
        }

        const int segmentCount = segments->Num();

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "TerrainData origin=(%.3f, %.3f, %.3f) "
            "segment-size=(%.3f, %.3f, %.3f) "
            "segments=%d",
            pivot->X,
            pivot->Y,
            pivot->Z,
            segmentSize->X,
            segmentSize->Y,
            segmentSize->Z,
            segmentCount);

        // ---------------------------------------------------------------------
        // Convert physical player world position to terrain-grid coordinates.
        //
        // Native StarRupture terrain placement establishes a factor of 100
        // between MapTerrainSegmentSize canvas units and world units.
        //
        // World X -> terrain horizontal -> TerrainSegmentGridIndex.Y
        // World Y -> terrain vertical   -> TerrainSegmentGridIndex.X
        // ---------------------------------------------------------------------

        const double worldTileWidth =
            100.0 *
            static_cast<double>(
                segmentSize->X);

        const double worldTileHeight =
            100.0 *
            static_cast<double>(
                segmentSize->Y);

        if (worldTileWidth <= 0.0 ||
            worldTileHeight <= 0.0)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "invalid terrain world tile size "
                "(%.3f x %.3f)",
                worldTileWidth,
                worldTileHeight);

            return;
        }

        const double horizontalTile =
            (playerLocation.X -
                static_cast<double>(pivot->X)) /
            worldTileWidth;

        const double verticalTile =
            (playerLocation.Y -
                static_cast<double>(pivot->Y)) /
            worldTileHeight;

        const int gridX =
            static_cast<int>(
                std::floor(
                    verticalTile));

        const int gridY =
            static_cast<int>(
                std::floor(
                    horizontalTile));

        const double localU =
            horizontalTile -
            static_cast<double>(gridY);

        const double localV =
            verticalTile -
            static_cast<double>(gridX);

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "player terrain grid=(%d, %d) "
            "local-uv=(%.6f, %.6f)",
            gridX,
            gridY,
            localU,
            localV);

        int chunkX = 0;
        int chunkY = 0;

        if (!MiniMapTerrainChunks::TryGetChunkCoordinates(
            localU,
            localV,
            chunkX,
            chunkY))
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "local UV maps outside 8x8 MiniMap chunk grid "
                "chunk=(%d, %d)",
                chunkX,
                chunkY);

            return;
        }

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "MiniMap chunk=(%d, %d) of 8x8 "
            "(125m x 125m)",
            chunkX,
            chunkY);

        // ---------------------------------------------------------------------
        // Find the actual terrain record by TerrainSegmentGridIndex.
        // Do not assume array order matches grid order.
        // ---------------------------------------------------------------------

        const std::uint8_t* diagnosticSegment =
            nullptr;

        for (int i = 0; i < segmentCount; ++i)
        {
            const std::uint8_t* segment = MiniMap::MapRuntimeAccess::ElementAt(
                segments->GetDataPtr(), segmentCount, i, fieldOffsets.TerrainSegmentStride);
            const SDK::FIntPoint* gridIndex = MiniMap::MapRuntimeAccess::Field<SDK::FIntPoint>(
                segment, fieldOffsets.SegmentGridIndex);

            if (gridIndex != nullptr && gridIndex->X ==
                gridX &&
                gridIndex->Y ==
                gridY)
            {
                diagnosticSegment =
                    segment;

                break;
            }
        }

        if (diagnosticSegment == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "player position maps outside available terrain "
                "or grid=(%d, %d) has no terrain record",
                gridX,
                gridY);

            return;
        }

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "selected terrain segment grid=(%d, %d)",
            MiniMap::MapRuntimeAccess::Field<SDK::FIntPoint>(
                diagnosticSegment, fieldOffsets.SegmentGridIndex)->X,
            MiniMap::MapRuntimeAccess::Field<SDK::FIntPoint>(
                diagnosticSegment, fieldOffsets.SegmentGridIndex)->Y);

        // ---------------------------------------------------------------------
        // Obtain the UTexture2D from the selected terrain brush.
        // ---------------------------------------------------------------------

        const SDK::FSlateBrush* diagnosticBrush =
            MiniMap::MapRuntimeAccess::Field<SDK::FSlateBrush>(
                diagnosticSegment, fieldOffsets.SegmentTexture);
        if (diagnosticBrush == nullptr)
        {
            return;
        }

        SDK::UTexture2D* sourceTexture =
            textureApi.getBrushTexture(
                *diagnosticBrush);

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "GetBrushResourceAsTexture2D returned %p",
            sourceTexture);

        if (sourceTexture == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "selected terrain brush did not provide "
                "a UTexture2D");

            return;
        }

        auto* streamableTexture =
            static_cast<SDK::UStreamableRenderAsset*>(
                sourceTexture);

        // ---------------------------------------------------------------------
        // First allow any initialization or streaming work already associated
        // with this texture to finish.
        //
        // StreamIn rejects a new request while pending work exists. This was
        // observed at runtime: the first F8 press returned false while the same
        // request succeeded shortly afterwards.
        // ---------------------------------------------------------------------

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "waiting for existing texture initialization/streaming");

        textureApi.waitForPendingInitOrStreaming(
            streamableTexture,
            true,
            true);

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "existing texture initialization/streaming completed");

        // ---------------------------------------------------------------------
        // Inspect the cooked texture metadata without requesting mip 0 or
        // copying bulk bytes yet.
        //
        // The generated SDK intentionally hides FTexturePlatformData.
        // Native layout knowledge is isolated in Native/TextureAccess.
        // ---------------------------------------------------------------------

        MiniMapNative::TextureAccess::PlatformData platformData = {};

        if (!MiniMapNative::TextureAccess::QueryPlatformData(
            sourceTexture,
            platformData))
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "UTexture2D::GetPlatformData returned null");

            return;
        }

        if (platformData.SizeX <= 0 ||
            platformData.SizeY <= 0)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "invalid platform texture dimensions %dx%d",
                platformData.SizeX,
                platformData.SizeY);

            return;
        }

        if (platformData.MipCount <= 0 ||
            platformData.MipCount > 64 ||
            !platformData.HasMipPointers)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "invalid platform mip array "
                "pointer=%p count=%d capacity=%d",
                platformData.MipPointers,
                platformData.MipCount,
                platformData.MipCapacity);

            return;
        }

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "terrain platform data: "
            "size=%dx%d packed=0x%08X "
            "pixelFormat=%u (%s) sRGB=%s "
            "mips=%d capacity=%d "
            "VTData=%p CPUCopy=%p",
            platformData.SizeX,
            platformData.SizeY,
            platformData.PackedData,
            static_cast<unsigned int>(
                platformData.PixelFormat),
            GetPixelFormatName(
                platformData.PixelFormat),
            platformData.SRGB ? "true" : "false",
            platformData.MipCount,
            platformData.MipCapacity,
            platformData.VTData,
            platformData.CPUCopy);

        if (platformData.VTData != nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "terrain texture uses virtual-texture data; "
                "this first bulk-data experiment does not support it");

            return;
        }

        MiniMapNative::TextureAccess::MipData mipZero = {};

        if (!MiniMapNative::TextureAccess::QueryMipData(
            platformData,
            0,
            mipZero))
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "platform mip zero pointer is null");

            return;
        }

        const void* bulkData =
            mipZero.BulkData;

        const int64_t mipZeroBulkSize =
            mipZero.BulkSize;

        const bool mipZeroCanLoadFromDisk =
            mipZero.CanLoadFromDisk;

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "mip0: size=%ux%ux%u "
            "bulk=%p bulkSize=%lld "
            "canLoadFromDisk=%s",
            static_cast<unsigned int>(
                mipZero.SizeX),
            static_cast<unsigned int>(
                mipZero.SizeY),
            static_cast<unsigned int>(
                mipZero.SizeZ),
            bulkData,
            static_cast<long long>(
                mipZeroBulkSize),
            mipZeroCanLoadFromDisk
            ? "true"
            : "false");

        if (mipZero.SizeX == 0 ||
            mipZero.SizeY == 0 ||
            mipZero.SizeZ == 0 ||
            mipZeroBulkSize <= 0)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "mip0 metadata is invalid");

            return;
        }


        // ---------------------------------------------------------------------
        // Obtain an independent owned copy of cooked mip zero and extract only
        // the current 8x8 MiniMap chunk from its BC1 block stream.
        //
        // PF_DXT1 stores 4x4 texel blocks in eight bytes. A 256x256 chunk is
        // therefore exactly 64x64 blocks = 32768 bytes.
        // ---------------------------------------------------------------------

        if (platformData.PixelFormat != 5)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "BC1 chunk experiment requires PF_DXT1; observed %u (%s)",
                static_cast<unsigned int>(
                    platformData.PixelFormat),
                GetPixelFormatName(
                    platformData.PixelFormat));

            return;
        }

        const int expectedSourceWidth =
            static_cast<int>(mipZero.SizeX);

        const int expectedSourceHeight =
            static_cast<int>(mipZero.SizeY);

        if (expectedSourceWidth != platformData.SizeX ||
            expectedSourceHeight != platformData.SizeY)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "mip0 dimensions do not match platform data "
                "(%dx%d vs %dx%d)",
                expectedSourceWidth,
                expectedSourceHeight,
                platformData.SizeX,
                platformData.SizeY);

            return;
        }

        const int64_t expectedBC1ByteCount =
            static_cast<int64_t>(expectedSourceWidth / 4) *
            static_cast<int64_t>(expectedSourceHeight / 4) *
            8;

        if (mipZeroBulkSize != expectedBC1ByteCount)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "unexpected PF_DXT1 mip0 byte count "
                "(actual=%lld expected=%lld)",
                static_cast<long long>(mipZeroBulkSize),
                static_cast<long long>(expectedBC1ByteCount));

            return;
        }

        void* ownedMipZero = nullptr;

        const auto copyStart =
            std::chrono::steady_clock::now();

        MiniMapNative::TextureAccess::CopyBulkData(
            mipZero,
            &ownedMipZero,
            false);

        const auto copyEnd =
            std::chrono::steady_clock::now();

        if (ownedMipZero == nullptr)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "FBulkData::GetCopy returned a null allocation");

            return;
        }

        const double copyMilliseconds =
            std::chrono::duration<double, std::milli>(
                copyEnd - copyStart).count();

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "mip0 GetCopy returned %p bytes=%lld time=%.3f ms",
            ownedMipZero,
            static_cast<long long>(mipZeroBulkSize),
            copyMilliseconds);

        std::vector<uint8_t> compressedChunk;
        std::vector<uint8_t> rgbaChunk;

        const auto extractStart =
            std::chrono::steady_clock::now();

        const bool extracted =
            MiniMapTerrainChunks::ExtractBC1Chunk(
                static_cast<const uint8_t*>(ownedMipZero),
                expectedSourceWidth,
                expectedSourceHeight,
                chunkX,
                chunkY,
                compressedChunk);

        MiniMapNative::TextureAccess::FreeBulkDataCopy(
            ownedMipZero);

        ownedMipZero = nullptr;

        const auto extractEnd =
            std::chrono::steady_clock::now();

        if (!extracted)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "failed to extract BC1 MiniMap chunk=(%d, %d)",
                chunkX,
                chunkY);

            return;
        }

        const auto decodeStart =
            std::chrono::steady_clock::now();

        const bool decoded =
            MiniMapTerrainChunks::DecodeBC1Chunk(
                compressedChunk,
                rgbaChunk);

        const auto decodeEnd =
            std::chrono::steady_clock::now();

        if (!decoded)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "failed to decode BC1 MiniMap chunk=(%d, %d)",
                chunkX,
                chunkY);

            return;
        }

        const double extractMilliseconds =
            std::chrono::duration<double, std::milli>(
                extractEnd - extractStart).count();

        const double decodeMilliseconds =
            std::chrono::duration<double, std::milli>(
                decodeEnd - decodeStart).count();

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "extracted BC1 chunk=(%d, %d) compressed=%zu bytes "
            "RGBA=%zu bytes extract=%.3f ms decode=%.3f ms",
            chunkX,
            chunkY,
            compressedChunk.size(),
            rgbaChunk.size(),
            extractMilliseconds,
            decodeMilliseconds);

        // ---------------------------------------------------------------------
        // Request exactly nine resident mips when possible.
        //
        // For the observed conventional 2048x2048 / 12-mip terrain textures:
        //
        //   9 resident mips -> 256x256 live GPU resource.
        //
        // StreamIn can only increase residency. It cannot reduce a texture that
        // already has more than the requested number of resident mips.
        // ---------------------------------------------------------------------

        constexpr int32_t targetResidentMips =
            9;

        const int32_t totalMipsBefore =
            textureApi.getNumMips(
                sourceTexture);

        const int32_t allowedMipsBefore =
            textureApi.getNumMipsAllowed(
                sourceTexture,
                false);

        const int32_t residentMipsBefore =
            textureApi.getNumResidentMips(
                sourceTexture);

        int32_t residentMips =
            residentMipsBefore;

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "texture mips before StreamIn: "
            "total=%d allowed=%d resident=%d target=%d",
            totalMipsBefore,
            allowedMipsBefore,
            residentMipsBefore,
            targetResidentMips);

        if (allowedMipsBefore < targetResidentMips)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "texture permits only %d mip(s); "
                "target is %d",
                allowedMipsBefore,
                targetResidentMips);

            return;
        }

        if (totalMipsBefore < targetResidentMips)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "texture contains only %d mip(s); "
                "target is %d",
                totalMipsBefore,
                targetResidentMips);

            return;
        }

        if (residentMips < targetResidentMips)
        {
            LOG_INFO(
                "MiniMap: F8 diagnostic: "
                "calling StreamIn(%d, true)",
                targetResidentMips);

            const bool streamAccepted =
                textureApi.streamIn(
                    sourceTexture,
                    targetResidentMips,
                    true);

            LOG_INFO(
                "MiniMap: F8 diagnostic: "
                "StreamIn returned %s",
                streamAccepted
                ? "true"
                : "false");

            if (!streamAccepted)
            {
                LOG_ERROR(
                    "MiniMap: F8 diagnostic: "
                    "StreamIn request was not accepted");

                return;
            }

            LOG_INFO(
                "MiniMap: F8 diagnostic: "
                "waiting for requested texture transition");

            textureApi.waitForPendingInitOrStreaming(
                streamableTexture,
                true,
                true);

            LOG_INFO(
                "MiniMap: F8 diagnostic: "
                "requested texture transition completed");

            residentMips =
                textureApi.getNumResidentMips(
                    sourceTexture);
        }
        else if (residentMips > targetResidentMips)
        {
            LOG_WARN(
                "MiniMap: F8 diagnostic: "
                "texture already has %d resident mips; "
                "StreamIn cannot reduce it to target %d",
                residentMips,
                targetResidentMips);
        }

        const int32_t totalMipsAfter =
            textureApi.getNumMips(
                sourceTexture);

        const int32_t allowedMipsAfter =
            textureApi.getNumMipsAllowed(
                sourceTexture,
                false);

        const int32_t residentMipsAfter =
            textureApi.getNumResidentMips(
                sourceTexture);

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "texture mips before AlienX copy: "
            "total=%d allowed=%d resident=%d target=%d",
            totalMipsAfter,
            allowedMipsAfter,
            residentMipsAfter,
            targetResidentMips);

        if (residentMipsAfter < targetResidentMips)
        {
            LOG_ERROR(
                "MiniMap: F8 diagnostic: "
                "texture did not reach requested residency "
                "(resident=%d target=%d)",
                residentMipsAfter,
                targetResidentMips);

            return;
        }

        if (residentMipsBefore <= targetResidentMips &&
            residentMipsAfter != targetResidentMips)
        {
            LOG_WARN(
                "MiniMap: F8 diagnostic: "
                "exact-nine diagnostic did not finish at target "
                "(resident=%d target=%d)",
                residentMipsAfter,
                targetResidentMips);
        }

        // ---------------------------------------------------------------------
        // Keep the existing whole-tile engine copy as a reference, then upload
        // the independently decoded 256x256 MiniMap chunk. The public getter
        // returns the neutral chunk identity for the existing CPU path.
        // ---------------------------------------------------------------------

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "copying current player terrain grid=(%d, %d) "
            "through AlienX as reference",
            gridX,
            gridY);

        if (g_referenceTerrainTextureState == DiagnosticTextureState::Empty)
        {
            MiniMap::Services::UploadState result = MiniMap::Services::UploadState::Unavailable;
            try
            {
                const MiniMap::Services::TextureRequest request{
                    kDiagnosticTextureName, std::nullopt };
                result = textures->CopyTexture2D(*sourceTexture, request, g_referenceTerrainTexture);
            }
            catch (...)
            {
                if (g_referenceTerrainTexture.HasRecord())
                {
                    g_referenceTerrainTextureState = DiagnosticTextureState::Latched;
                    LOG_ERROR("MiniMap: F8 diagnostic: reference texture acquisition threw after retaining ownership; name latched");
                }
                return;
            }

            const auto referenceView = g_referenceTerrainTexture.View();
            const auto referenceSize = g_referenceTerrainTexture.Size();
            const bool validComplete = result == MiniMap::Services::UploadState::Complete &&
                g_referenceTerrainTexture.HasRecord() && g_referenceTerrainTexture.IsValidated() &&
                referenceView.id != 0 && referenceSize && referenceSize->width != 0 && referenceSize->height != 0;
            if (validComplete)
            {
                g_referenceTerrainTextureState = DiagnosticTextureState::Ready;
            }
            else if (result == MiniMap::Services::UploadState::OwnershipUncertain ||
                g_referenceTerrainTexture.HasRecord() || result == MiniMap::Services::UploadState::Complete)
            {
                g_referenceTerrainTextureState = DiagnosticTextureState::Latched;
                LOG_ERROR(
                    "MiniMap: F8 diagnostic: reference terrain texture acquisition is uncertain or malformed; name latched");
            }
            else
            {
                LOG_WARN(
                    "MiniMap: F8 diagnostic: "
                    "AlienX reference terrain texture load returned null");
                return;
            }

            if (g_referenceTerrainTextureState != DiagnosticTextureState::Ready)
                return;
        }

        if (g_referenceTerrainTextureState != DiagnosticTextureState::Ready)
            return;

        const auto referenceView = g_referenceTerrainTexture.View();
        const auto referenceSize = g_referenceTerrainTexture.Size();

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "AlienX reference terrain texture loaded: "
            "grid=(%d, %d) id=%llu size=%ux%u",
            gridX,
            gridY,
            static_cast<unsigned long long>(referenceView.id),
            referenceSize->width,
            referenceSize->height);

        const auto uploadStart =
            std::chrono::steady_clock::now();

        MiniMap::Services::UploadState chunkResult = MiniMap::Services::UploadState::Unavailable;
        if (g_terrainTextureState == DiagnosticTextureState::Empty)
        {
            try
            {
                const MiniMap::Services::TextureRequest request{
                    kDiagnosticChunkTextureName, std::nullopt };
                chunkResult = textures->UploadRGBA(
                    std::span<const std::uint8_t>(rgbaChunk.data(), rgbaChunk.size()),
                    { 256, 256 },
                    request,
                    g_terrainTexture);
            }
            catch (...)
            {
                if (g_terrainTexture.HasRecord())
                {
                    g_terrainTextureState = DiagnosticTextureState::Latched;
                    LOG_ERROR("MiniMap: F8 diagnostic: decoded chunk texture acquisition threw after retaining ownership; name latched");
                }
                return;
            }

            const auto chunkView = g_terrainTexture.View();
            const auto chunkSize = g_terrainTexture.Size();
            const bool validComplete = chunkResult == MiniMap::Services::UploadState::Complete &&
                g_terrainTexture.HasRecord() && g_terrainTexture.IsValidated() &&
                chunkView.id != 0 && chunkSize && chunkSize->width == 256 && chunkSize->height == 256;
            if (validComplete)
            {
                g_terrainTextureState = DiagnosticTextureState::Ready;
            }
            else if (chunkResult == MiniMap::Services::UploadState::OwnershipUncertain ||
                g_terrainTexture.HasRecord() || chunkResult == MiniMap::Services::UploadState::Complete)
            {
                g_terrainTextureState = DiagnosticTextureState::Latched;
                LOG_ERROR(
                    "MiniMap: F8 diagnostic: decoded chunk texture acquisition is uncertain or malformed; name latched");
            }
            else
            {
                LOG_WARN(
                    "MiniMap: F8 diagnostic: "
                    "AlienX decoded chunk texture load returned null");
                return;
            }
        }

        const auto uploadEnd =
            std::chrono::steady_clock::now();

        if (g_terrainTextureState != DiagnosticTextureState::Ready)
            return;

        const auto chunkView = g_terrainTexture.View();
        const auto chunkSize = g_terrainTexture.Size();

        const double uploadMilliseconds =
            std::chrono::duration<double, std::milli>(
                uploadEnd - uploadStart).count();

        LOG_INFO(
            "MiniMap: F8 diagnostic: "
            "AlienX decoded chunk loaded: "
            "terrain-grid=(%d, %d) chunk=(%d, %d) "
            "id=%llu size=%ux%u upload=%.3f ms",
            gridX,
            gridY,
            chunkX,
            chunkY,
            static_cast<unsigned long long>(chunkView.id),
            chunkSize->width,
            chunkSize->height,
            uploadMilliseconds);
    }


    void OnDiagnosticKeyPressed(void*)
    {
        g_diagnosticPending.store(
            true,
            std::memory_order_release);

        LOG_INFO(
            "MiniMap: F8 terrain diagnostic requested");
    }


    void OnTick(
        float deltaSeconds)
    {
        if(!MiniMapMap::GameplayReady())return;
        MiniMapTerrainSource::ForgottenEngineInfectionDiagnostics::ObserveGameplayTick(
            MiniMapMap::GetWorld(), MiniMapMap::GetWorldGeneration(), deltaSeconds);
        MiniMapForgottenEngineDiagnostics::ConsumePendingSample();

        const bool diagnosticRequested =
            g_diagnosticPending.exchange(
                false,
                std::memory_order_acq_rel);

        if (!diagnosticRequested)
        {
            return;
        }

        ProcessTerrainDiagnostic();
    }
}


namespace MiniMapTerrainDiagnostics
{
    void CancelPendingDiagnostic()
    {
        g_diagnosticPending.store(
            false,
            std::memory_order_release);
    }

    bool Initialize(IPluginSelf* self)
    {
        g_pluginSelfAvailable = self != nullptr;
        g_terrainData = nullptr;

        g_diagnosticPending.store(
            false,
            std::memory_order_release);

        if (self == nullptr ||
            self->hooks == nullptr)
        {
            LOG_ERROR(
                "MiniMap: hooks are unavailable "
                "during terrain initialization");

            return false;
        }

        return true;
    }


    bool RegisterDiagnostics(IPluginSelf* self)
    {
        if (self == nullptr ||
            self->hooks == nullptr)
        {
            LOG_ERROR(
                "MiniMap: cannot register terrain diagnostics "
                "because plugin hooks are unavailable");

            return false;
        }

        if (!MiniMap::Services::TryInput() || !MiniMap::Adapters::AlienX::KeyInputAvailable())
        {
            LOG_ERROR(
                "MiniMap: cannot register terrain diagnostic key "
                "because input hooks are unavailable");

            return false;
        }

        if (MiniMap::Services::TryRuntimeEvents() == nullptr)
        {
            LOG_ERROR(
                "MiniMap: cannot register terrain diagnostic tick "
                "because engine hooks are unavailable");

            return false;
        }

        g_pluginSelfAvailable = true;

        g_diagnosticPending.store(
            false,
            std::memory_order_release);

        const auto tickReceipt = MiniMap::Services::TryRuntimeEvents()->OnTick(
            [](void*, float delta) { OnTick(delta); }, nullptr);
        if (tickReceipt.token.id) g_tickRegistration = tickReceipt.token;
        if (tickReceipt.acceptance == MiniMap::Services::Acceptance::Rejected ||
            tickReceipt.acceptance == MiniMap::Services::Acceptance::BackendUnknown)
        {
            if (g_tickRegistration.id) MiniMap::Services::TryRuntimeEvents()->Remove(g_tickRegistration);
            return false;
        }

        g_tickRegistered = true;

        const auto receipt = MiniMap::Services::TryInput()->BindDiagnostic(kDiagnosticKey, &OnDiagnosticKeyPressed, nullptr);
        g_diagnosticBinding = receipt.token;
        if (receipt.acceptance == MiniMap::Services::Acceptance::Rejected ||
            receipt.acceptance == MiniMap::Services::Acceptance::BackendUnknown)
        {
            if (g_diagnosticBinding.id) MiniMap::Services::TryInput()->Remove(g_diagnosticBinding);
            g_diagnosticBinding = {};
            if (auto* events = MiniMap::Services::TryRuntimeEvents())
            {
                const auto removal = events->Remove(g_tickRegistration);
                if (removal.registry == MiniMap::Services::RegistryRemoval::RequestReturned &&
                    removal.core == MiniMap::Services::CoreDrain::Quiescent) g_tickRegistration = {};
            }
            g_tickRegistered = false;
            return false;
        }

        g_diagnosticKeyRegistered = true;

        LOG_INFO(
            "MiniMap: registered terrain diagnostic key: %s",
            kDiagnosticKey);

        LOG_INFO(
            "MiniMap: registered terrain diagnostic game-thread tick");

        return true;
    }


    void UnregisterDiagnostics()
    {
        g_diagnosticPending.store(
            false,
            std::memory_order_release);

        if (g_pluginSelfAvailable)
        {
            if (g_diagnosticKeyRegistered &&
                MiniMap::Services::TryInput() != nullptr)
            {
                MiniMap::Services::TryInput()->Remove(g_diagnosticBinding);

                LOG_INFO(
                    "MiniMap: unregistered terrain diagnostic key: %s",
                    kDiagnosticKey);
            }

            if (g_tickRegistered &&
                MiniMap::Services::TryRuntimeEvents() != nullptr)
            {
                if (auto* events = MiniMap::Services::TryRuntimeEvents())
                {
                    const auto removal = events->Remove(g_tickRegistration);
                    if (removal.registry == MiniMap::Services::RegistryRemoval::RequestReturned &&
                        removal.core == MiniMap::Services::CoreDrain::Quiescent) g_tickRegistration = {};
                }

                LOG_INFO(
                    "MiniMap: unregistered terrain diagnostic "
                    "game-thread tick");
            }
        }

        g_diagnosticKeyRegistered = false;
        g_diagnosticBinding = {};
        g_tickRegistered = false;
    }


    void Shutdown()
    {
        g_diagnosticPending.store(
            false,
            std::memory_order_release);

        // Do not destroy diagnostic textures here. Shutdown can occur
        // immediately after they were referenced by ImGui, while AlienX may
        // still have CPU-side draw data or submitted GPU work using their
        // descriptors. AlienX's backend remains the owner of the registered
        // texture records until its synchronized backend cleanup.
        g_terrainData =
            nullptr;
        g_pluginSelfAvailable = false;
    }


    MiniMap::Services::Texture GetTerrainTexture()
    {
        if (g_terrainTextureState != DiagnosticTextureState::Ready)
            return {};

        return g_terrainTexture.View();
    }
}

#endif
