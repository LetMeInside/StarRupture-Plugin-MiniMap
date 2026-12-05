// Defines immutable encoded terrain storage, content identity and affine world XY registration.
// This value has no acquisition, session, file-cache, GPU or native resource ownership.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Services::Map::Terrain
{
    /** Owns validated mip-zero chunks in either encoding; copies share immutable storage. */
    class TerrainImage final
    {
    public:
        /** Identifies the packed byte representation retained by an immutable image. */
        enum class Encoding : std::uint32_t
        {
            Bc1 = 1, // Stable .terrain record identifier and existing BC1 representation.
            Rgba8 = 2 // Stable .terrain record identifier for tightly packed row-major RGBA8.
        };
        /** Identifies source content independently of service sessions and requests. */
        struct Identity
        {
            std::string SourceId;
            std::string ContentRevision;

            /** Requires explicit nonempty source and content revision identifiers. */
            bool IsValid() const noexcept
            {
                return !SourceId.empty() && !ContentRevision.empty();
            }

            /** Compares content identifiers without comparing pixel owners or bytes. */
            bool operator==(const Identity&) const = default;
        };

        /** Represents native world XY or normalized image coordinates, according to the operation. */
        struct Point
        {
            double X = 0.0;
            double Y = 0.0;

            /** Reports whether both coordinate values can participate in finite mapping. */
            bool IsFinite() const noexcept
            {
                return std::isfinite(X) && std::isfinite(Y);
            }
        };

        /** Maps upper-left image-edge coordinates to world XY; U points right and V points down. */
        struct Registration
        {
            Point Origin;
            Point U;
            Point V;

            /** Requires a finite invertible basis, finite inverse coefficients and finite image corners. */
            bool IsValid() const noexcept
            {
                if (!Origin.IsFinite() || !U.IsFinite() || !V.IsFinite()) return false;
                const double determinant = U.X * V.Y - V.X * U.Y;
                return std::isfinite(determinant) && determinant != 0.0 &&
                    std::isfinite(U.X / determinant) && std::isfinite(U.Y / determinant) &&
                    std::isfinite(V.X / determinant) && std::isfinite(V.Y / determinant) &&
                    ImageToWorld(1.0, 0.0).IsFinite() && ImageToWorld(0.0, 1.0).IsFinite() &&
                    ImageToWorld(1.0, 1.0).IsFinite();
            }

            /** Maps normalized image-edge u/v to world XY; extrapolation may produce nonfinite results. */
            Point ImageToWorld(double u, double v) const noexcept
            {
                return {Origin.X + u * U.X + v * V.X, Origin.Y + u * U.Y + v * V.Y};
            }

            /** Inverts a finite world point; returns no value for invalid registration or overflow. */
            std::optional<Point> WorldToImage(Point world) const noexcept
            {
                if (!IsValid() || !world.IsFinite()) return std::nullopt;
                const double dx = world.X - Origin.X;
                const double dy = world.Y - Origin.Y;
                const double determinant = U.X * V.Y - V.X * U.Y;
                Point image{(dx * V.Y - dy * V.X) / determinant,
                    (U.X * dy - U.Y * dx) / determinant};
                if (!image.IsFinite()) return std::nullopt;
                return image;
            }

            /** Tests half-open logical image coverage without defining player-selection coverage. */
            bool ContainsWorld(Point world) const noexcept
            {
                const auto image = WorldToImage(world);
                return image && image->X >= 0.0 && image->X < 1.0 &&
                    image->Y >= 0.0 && image->Y < 1.0;
            }
        };

        static constexpr std::uint32_t ChunkDimension = 256;
        static constexpr std::uint32_t MaximumDimensionPixels = 16384;
        static constexpr std::size_t MaximumPayloadBytes = 64u * 1024u * 1024u;
        static constexpr std::size_t MaximumCompressedBytes = MaximumPayloadBytes;

        /** Validates content/placement and takes exclusive mutable access to moved BC1 bytes.
         * Throws invalid_argument for invalid identity, registration, dimensions or block length.
         * The caller must relinquish mutable aliases to compressedBytes after successful transfer.
         */
        TerrainImage(Identity identity, std::uint32_t widthPixels, std::uint32_t heightPixels,
            Registration registration, bool sRgb, std::vector<std::uint8_t>&& compressedBytes)
            : TerrainImage(std::move(identity), widthPixels, heightPixels, registration, sRgb,
                Encoding::Bc1, std::move(compressedBytes))
        {
        }

        /** Packs full row-major input into the common tile layout, moving it when already in tile order. */
        TerrainImage(Identity identity, std::uint32_t widthPixels, std::uint32_t heightPixels,
            Registration registration, bool sRgb, Encoding encoding, std::vector<std::uint8_t>&& rowMajorBytes);

        /** Takes ownership of a validated occupancy bitmap and its packed occupied tiles. */
        TerrainImage(Identity identity, std::uint32_t widthPixels, std::uint32_t heightPixels,
            Registration registration, bool sRgb, Encoding encoding, std::vector<std::uint8_t>&& occupancy,
            std::vector<std::uint8_t>&& occupiedBytes);

        /** Copies metadata and shares the same immutable encoded allocation. */
        TerrainImage(const TerrainImage&) = default;
        /** Replaces this value with another valid image, sharing its immutable encoded allocation. */
        TerrainImage& operator=(const TerrainImage&) = default;

        /** Requires canonical 256-pixel tile dimensions and the existing bounded source allocation. */
        static bool IsValidSourceDimensions(std::uint32_t width, std::uint32_t height) noexcept
        {
            return width > 0 && height > 0 && width % ChunkDimension == 0 && height % ChunkDimension == 0 &&
                CalculateByteCount(width, height).has_value();
        }

        /** Calculates exact packed BC1 length, rejecting invalid dimensions or memory-bound overflow. */
        static std::optional<std::size_t> CalculateByteCount(
            std::uint32_t widthPixels, std::uint32_t heightPixels) noexcept
        {
            return CalculateByteCount(widthPixels, heightPixels, Encoding::Bc1);
        }

        /** Calculates checked packed bytes for BC1 blocks or row-major RGBA8 pixels. */
        static std::optional<std::size_t> CalculateByteCount(std::uint32_t widthPixels,
            std::uint32_t heightPixels, Encoding encoding) noexcept
        {
            if (widthPixels == 0 || heightPixels == 0 ||
                widthPixels > MaximumDimensionPixels || heightPixels > MaximumDimensionPixels)
            {
                return std::nullopt;
            }
            if (encoding == Encoding::Rgba8)
            {
                const std::size_t pixels = static_cast<std::size_t>(widthPixels) * heightPixels;
                if (pixels > MaximumPayloadBytes / 4u) return std::nullopt;
                return pixels * 4u;
            }
            if (encoding != Encoding::Bc1) return std::nullopt;
            const std::size_t blocksX = (static_cast<std::size_t>(widthPixels) + 3u) / 4u;
            const std::size_t blocksY = (static_cast<std::size_t>(heightPixels) + 3u) / 4u;
            const std::size_t rowBytes = blocksX * 8u;
            if (blocksY > MaximumPayloadBytes / rowBytes) return std::nullopt;
            return rowBytes * blocksY;
        }

        /** Returns source/content identity, borrowed for this image value's lifetime. */
        const Identity& GetIdentity() const noexcept { return identity_; }
        /** Returns logical pixel width, excluding block padding. */
        std::uint32_t GetWidthPixels() const noexcept { return widthPixels_; }
        /** Returns logical pixel height, excluding block padding. */
        std::uint32_t GetHeightPixels() const noexcept { return heightPixels_; }
        /** Returns the retained encoding without interpreting its bytes. */
        Encoding GetEncoding() const noexcept { return encoding_; }
        /** Returns the number of logical chunk columns. */
        std::uint32_t GetChunkColumns() const noexcept { return widthPixels_ / ChunkDimension; }
        /** Returns the number of logical chunks, including absent chunks. */
        std::size_t GetChunkCount() const noexcept
        {
            return static_cast<std::size_t>(GetChunkColumns()) * (heightPixels_ / ChunkDimension);
        }
        /** Returns a bitmap with precisely the valid bits set for a full producer image. */
        static std::vector<std::uint8_t> FullOccupancy(std::uint32_t width, std::uint32_t height);
        /** Validates the exact bitmap length and requires unused high bits to be clear. */
        static bool IsValidOccupancy(std::span<const std::uint8_t> bitmap, std::size_t count) noexcept;
        /** Tests the occupancy bit at the requested logical index. */
        static bool IsChunkOccupied(std::span<const std::uint8_t> bitmap, std::size_t index) noexcept;
        /** Counts set bits in a bounded bitmap prefix, excluding the bit at end. */
        static std::size_t CountOccupied(std::span<const std::uint8_t> bitmap, std::size_t end) noexcept;
        /** Borrows the validated occupancy bits for this image's lifetime. */
        std::span<const std::uint8_t> GetOccupancy() const noexcept { return storage_->Occupancy; }
        /** Borrows the contiguous encoded occupied chunks in logical tile order. */
        std::span<const std::uint8_t> GetOccupiedBytes() const noexcept { return storage_->Bytes; }
        /** Reports whether every logical chunk is absent. */
        bool IsEmpty() const noexcept { return storage_->Bytes.empty(); }
        /** Returns no bytes for an absent or out-of-range logical chunk. */
        std::span<const std::uint8_t> GetChunkBytes(std::size_t logicalIndex) const noexcept;
        /** Builds a registered subimage, copying intersecting encoded blocks or pixels only. */
        TerrainImage Extract(std::uint32_t x, std::uint32_t y, std::uint32_t width,
            std::uint32_t height, Registration registration) const;
        /** Reconstructs dense encoded rows for diagnostics, with opaque black at absent chunks. */
        std::vector<std::uint8_t> ReconstructRows() const;
        /** Returns validated world registration, borrowed for this image value's lifetime. */
        const Registration& GetRegistration() const noexcept { return registration_; }
        /** Reports the image's color interpretation without changing its stored encoding. */
        bool IsSRgb() const noexcept { return sRgb_; }

    private:
        /** Holds the bitmap and packed payload shared by immutable image values. */
        struct Storage
        {
            /** Transfers both arrays into the shared immutable owner. */
            Storage(std::vector<std::uint8_t>&& occupancy, std::vector<std::uint8_t>&& bytes)
                : Occupancy(std::move(occupancy)), Bytes(std::move(bytes)) {}
            const std::vector<std::uint8_t> Occupancy;
            const std::vector<std::uint8_t> Bytes;
        };

        /** Converts row order to chunk order without changing encoding bytes. */
        static std::vector<std::uint8_t> PackRows(std::uint32_t width, std::uint32_t height,
            Encoding encoding, std::vector<std::uint8_t> rows);
        /** Validates layout and opaque RGBA8 alpha before accepting ownership. */
        void ValidateStorage(std::span<const std::uint8_t> occupancy,
            std::span<const std::uint8_t> bytes) const;
        /** Copies one logical destination chunk from its intersecting source chunks. */
        void AppendExtractedChunk(std::uint32_t x, std::uint32_t y, std::size_t index,
            std::vector<std::uint8_t>& occupancy, std::vector<std::uint8_t>& bytes) const;
        /** Assembles a nonaligned occupied chunk, using opaque black for missing source intersections. */
        void AppendOverlappingChunk(std::uint32_t x, std::uint32_t y, std::size_t index,
            std::vector<std::uint8_t>& occupancy, std::vector<std::uint8_t>& bytes) const;
        /** Returns one encoded row's byte count for a pixel extent aligned to the encoding. */
        static std::size_t RowBytes(std::uint32_t width, Encoding encoding) noexcept;
        /** Returns the encoding's pixel height per encoded row. */
        static std::uint32_t RowHeight(Encoding encoding) noexcept;
        /** Places an encoded chunk into its logical row-major destination. */
        void CopyChunkRows(std::size_t index, std::span<const std::uint8_t> tile,
            std::span<std::uint8_t> rows) const;
        /** Writes opaque alpha into a newly zero-initialized encoding buffer where applicable. */
        void SetBlackAlpha(std::span<std::uint8_t> bytes) const noexcept;

        Identity identity_;
        std::uint32_t widthPixels_;
        std::uint32_t heightPixels_;
        Registration registration_;
        bool sRgb_;
        Encoding encoding_;
        std::shared_ptr<const Storage> storage_;
    };
}
