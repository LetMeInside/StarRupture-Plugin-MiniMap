// Defines complete, provider-neutral evidence for one privately persisted terrain page.
#pragma once
#include "../ITerrainSourceRetrieval.h"

namespace Services::Map::Terrain::Cache
{
    /** Value-only page identity; contains no provider capability, native pointer or request lifetime. */
    struct TerrainCacheIdentity final
    {
        static constexpr std::uint32_t TileDimension = TerrainImage::ChunkDimension;
        static constexpr std::uint64_t TileBytes = TileDimension / 4u * (TileDimension / 4u) * 8u;

        TerrainImage::Identity Source;
        std::string Locator;
        std::uint32_t Width = 0;
        std::uint32_t Height = 0;
        TerrainImage::Encoding Encoding = TerrainImage::Encoding::Bc1;
        bool SRgb = false;
        TerrainImage::Registration Registration;
        TerrainPageIdentity Page;

        /** Requires supported square tiled image dimensions and complete finite identity/placement evidence. */
        bool IsValid() const noexcept
        {
            return Source.IsValid() && !Locator.empty() && Registration.IsValid() &&
                (Encoding == TerrainImage::Encoding::Bc1 || Encoding == TerrainImage::Encoding::Rgba8) &&
                Width == Height && (Width == TileDimension || Width == 512 || Width == 1024 || Width == 2048) &&
                TerrainImage::CalculateByteCount(Width, Height, Encoding).has_value();
        }

        /** Returns the logical grid count for validated cache dimensions. */
        std::size_t GetTileCount() const noexcept
        {
            return static_cast<std::size_t>(Width / TileDimension) * (Height / TileDimension);
        }

        /** Matches immutable image metadata to this record's source identity. */
        bool MatchesImage(const TerrainImage& image) const noexcept
        {
            const auto& placement = image.GetRegistration();
            return Source == image.GetIdentity() && Width == image.GetWidthPixels() &&
                Height == image.GetHeightPixels() && Encoding == image.GetEncoding() &&
                SRgb == image.IsSRgb() && Registration.Origin.X == placement.Origin.X &&
                Registration.Origin.Y == placement.Origin.Y && Registration.U.X == placement.U.X &&
                Registration.U.Y == placement.U.Y && Registration.V.X == placement.V.X &&
                Registration.V.Y == placement.V.Y;
        }

        /** Returns the exact packed byte count for one 256-square tile. */
        std::uint64_t GetTileBytes() const noexcept
        {
            return Encoding == TerrainImage::Encoding::Rgba8
                ? static_cast<std::uint64_t>(TileDimension) * TileDimension * 4u : TileBytes;
        }
    };
}
