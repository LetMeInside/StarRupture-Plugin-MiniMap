// Implements immutable bitmap-indexed terrain chunks and lossless encoded row conversion.
#include "TerrainImage.h"
#include <algorithm>
#include <bit>

namespace Services::Map::Terrain
{
    TerrainImage::TerrainImage(Identity identity, std::uint32_t widthPixels, std::uint32_t heightPixels,
        Registration registration, bool sRgb, Encoding encoding, std::vector<std::uint8_t>&& rowMajorBytes)
        : TerrainImage(std::move(identity), widthPixels, heightPixels, registration, sRgb, encoding,
            FullOccupancy(widthPixels, heightPixels), PackRows(widthPixels, heightPixels, encoding,
                std::move(rowMajorBytes)))
    {
    }

    TerrainImage::TerrainImage(Identity identity, std::uint32_t widthPixels, std::uint32_t heightPixels,
        Registration registration, bool sRgb, Encoding encoding, std::vector<std::uint8_t>&& occupancy,
        std::vector<std::uint8_t>&& occupiedBytes)
        : identity_(std::move(identity))
        , widthPixels_(widthPixels)
        , heightPixels_(heightPixels)
        , registration_(registration)
        , sRgb_(sRgb)
        , encoding_(encoding)
    {
        ValidateStorage(occupancy, occupiedBytes);
        if (occupiedBytes.empty())
            occupiedBytes = std::vector<std::uint8_t>{};
        storage_ = std::make_shared<const Storage>(std::move(occupancy), std::move(occupiedBytes));
    }

    bool TerrainImage::IsValidOccupancy(std::span<const std::uint8_t> bitmap, std::size_t count) noexcept
    {
        const auto remaining = count % 8u;
        return bitmap.size() == count / 8u + (remaining != 0u) &&
            (!remaining || (bitmap.back() >> remaining) == 0u);
    }

    bool TerrainImage::IsChunkOccupied(std::span<const std::uint8_t> bitmap, std::size_t index) noexcept
    {
        return index / 8u < bitmap.size() && (bitmap[index / 8u] & (1u << (index % 8u)));
    }

    std::size_t TerrainImage::CountOccupied(std::span<const std::uint8_t> bitmap, std::size_t end) noexcept
    {
        std::size_t count = 0;
        const auto wholeBytes = end / 8u;
        for (const auto bits : bitmap.first(wholeBytes))
            count += std::popcount(bits);
        const auto remaining = end % 8u;
        if (remaining)
            count += std::popcount(bitmap[wholeBytes] & ((1u << remaining) - 1u));
        return count;
    }

    std::vector<std::uint8_t> TerrainImage::FullOccupancy(std::uint32_t width, std::uint32_t height)
    {
        if (!IsValidSourceDimensions(width, height))
            throw std::invalid_argument("Invalid terrain chunk dimensions.");
        const auto count = static_cast<std::size_t>(width / ChunkDimension) * (height / ChunkDimension);
        std::vector<std::uint8_t> occupancy((count + 7u) / 8u, 255);
        if (count % 8u)
            occupancy.back() = static_cast<std::uint8_t>((1u << (count % 8u)) - 1u);
        return occupancy;
    }

    void TerrainImage::ValidateStorage(std::span<const std::uint8_t> occupancy,
        std::span<const std::uint8_t> bytes) const
    {
        const auto fullBytes = CalculateByteCount(widthPixels_, heightPixels_, encoding_);
        if (!identity_.IsValid() || !registration_.IsValid() || !fullBytes ||
            !IsValidSourceDimensions(widthPixels_, heightPixels_))
            throw std::invalid_argument("Invalid terrain image metadata.");
        const auto count = GetChunkCount();
        if (!IsValidOccupancy(occupancy, count))
            throw std::invalid_argument("Invalid terrain chunk occupancy bitmap.");
        const auto occupiedCount = CountOccupied(occupancy, count);
        // Occupied count is at most count, so this product is bounded by the validated full size.
        if (bytes.size() != occupiedCount * (*fullBytes / count))
            throw std::invalid_argument("Terrain payload length does not match occupancy.");
        if (encoding_ == Encoding::Rgba8)
        {
            for (std::size_t offset = 3; offset < bytes.size(); offset += 4)
                if (bytes[offset] != 255)
                    throw std::invalid_argument("Terrain RGBA8 pixels must have opaque alpha.");
        }
    }

    std::uint32_t TerrainImage::RowHeight(Encoding encoding) noexcept
    {
        return encoding == Encoding::Bc1 ? 4u : 1u;
    }

    std::size_t TerrainImage::RowBytes(std::uint32_t width, Encoding encoding) noexcept
    {
        return encoding == Encoding::Bc1 ? static_cast<std::size_t>(width / 4u) * 8u :
            static_cast<std::size_t>(width) * 4u;
    }

    std::vector<std::uint8_t> TerrainImage::PackRows(std::uint32_t width, std::uint32_t height,
        Encoding encoding, std::vector<std::uint8_t> rows)
    {
        const auto size = CalculateByteCount(width, height, encoding);
        if (!IsValidSourceDimensions(width, height) || !size || rows.size() != *size)
            throw std::invalid_argument("Invalid dense terrain row storage.");
        if (width == ChunkDimension)
            return rows;
        std::vector<std::uint8_t> packed(*size);
        const auto columns = width / ChunkDimension;
        const auto tileStride = RowBytes(ChunkDimension, encoding);
        const auto imageStride = RowBytes(width, encoding);
        const auto rowsPerTile = ChunkDimension / RowHeight(encoding);
        for (std::size_t tile = 0; tile < packed.size() / (tileStride * rowsPerTile); ++tile)
        {
            const auto firstRow = (tile / columns) * rowsPerTile;
            const auto firstColumn = (tile % columns) * tileStride;
            for (std::size_t row = 0; row < rowsPerTile; ++row)
                std::copy_n(rows.data() + (firstRow + row) * imageStride + firstColumn, tileStride,
                    packed.data() + (tile * rowsPerTile + row) * tileStride);
        }
        return packed;
    }

    std::span<const std::uint8_t> TerrainImage::GetChunkBytes(std::size_t logicalIndex) const noexcept
    {
        const auto bitmap = GetOccupancy();
        if (logicalIndex >= GetChunkCount() || !IsChunkOccupied(bitmap, logicalIndex))
            return {};
        const auto chunkBytes = RowBytes(ChunkDimension, encoding_) * (ChunkDimension / RowHeight(encoding_));
        return GetOccupiedBytes().subspan(CountOccupied(bitmap, logicalIndex) * chunkBytes, chunkBytes);
    }

    void TerrainImage::SetBlackAlpha(std::span<std::uint8_t> bytes) const noexcept
    {
        if (encoding_ == Encoding::Rgba8)
            for (std::size_t offset = 3; offset < bytes.size(); offset += 4)
                bytes[offset] = 255;
    }

    std::vector<std::uint8_t> TerrainImage::ReconstructRows() const
    {
        const auto size = *CalculateByteCount(widthPixels_, heightPixels_, encoding_);
        // A zero BC1 block selects the opaque black endpoint for every pixel.
        std::vector<std::uint8_t> rows(size);
        if (GetOccupiedBytes().size() != size)
            SetBlackAlpha(rows);
        for (std::size_t index = 0; index < GetChunkCount(); ++index)
        {
            const auto tile = GetChunkBytes(index);
            if (!tile.empty())
                CopyChunkRows(index, tile, rows);
        }
        return rows;
    }

    void TerrainImage::CopyChunkRows(std::size_t index, std::span<const std::uint8_t> tile,
        std::span<std::uint8_t> rows) const
    {
        const auto tileStride = RowBytes(ChunkDimension, encoding_);
        const auto imageStride = RowBytes(widthPixels_, encoding_);
        const auto rowsPerTile = ChunkDimension / RowHeight(encoding_);
        const auto firstRow = (index / GetChunkColumns()) * rowsPerTile;
        const auto firstColumn = (index % GetChunkColumns()) * tileStride;
        for (std::size_t row = 0; row < rowsPerTile; ++row)
            std::copy_n(tile.data() + row * tileStride, tileStride,
                rows.data() + (firstRow + row) * imageStride + firstColumn);
    }

    TerrainImage TerrainImage::Extract(std::uint32_t x, std::uint32_t y, std::uint32_t width,
        std::uint32_t height, Registration registration) const
    {
        if (!IsValidSourceDimensions(width, height) || !CalculateByteCount(width, height, encoding_) ||
            x >= widthPixels_ || y >= heightPixels_ || width > widthPixels_ - x ||
            height > heightPixels_ - y || x % 4u || y % 4u)
            throw std::invalid_argument("Invalid terrain extraction extent.");
        const auto columns = width / ChunkDimension;
        const auto count = static_cast<std::size_t>(columns) * (height / ChunkDimension);
        std::vector<std::uint8_t> occupancy((count + 7u) / 8u);
        std::vector<std::uint8_t> bytes;
        if (GetOccupiedBytes().size() == *CalculateByteCount(widthPixels_, heightPixels_, encoding_))
            bytes.reserve(*CalculateByteCount(width, height, encoding_));
        for (std::size_t index = 0; index < count; ++index)
            AppendExtractedChunk(x + static_cast<std::uint32_t>(index % columns) * ChunkDimension,
                y + static_cast<std::uint32_t>(index / columns) * ChunkDimension, index, occupancy, bytes);
        return TerrainImage(identity_, width, height, registration, sRgb_, encoding_, std::move(occupancy),
            std::move(bytes));
    }

    void TerrainImage::AppendExtractedChunk(std::uint32_t x, std::uint32_t y, std::size_t index,
        std::vector<std::uint8_t>& occupancy, std::vector<std::uint8_t>& bytes) const
    {
        if (x % ChunkDimension || y % ChunkDimension)
        {
            AppendOverlappingChunk(x, y, index, occupancy, bytes);
            return;
        }
        const auto sourceIndex = static_cast<std::size_t>(y / ChunkDimension) * GetChunkColumns() +
            x / ChunkDimension;
        const auto tile = GetChunkBytes(sourceIndex);
        if (tile.empty()) return;
        occupancy[index / 8u] |= static_cast<std::uint8_t>(1u << (index % 8u));
        bytes.insert(bytes.end(), tile.begin(), tile.end());
    }

    void TerrainImage::AppendOverlappingChunk(std::uint32_t x, std::uint32_t y, std::size_t index,
        std::vector<std::uint8_t>& occupancy, std::vector<std::uint8_t>& bytes) const
    {
        const auto rowHeight = RowHeight(encoding_);
        const auto tileStride = RowBytes(ChunkDimension, encoding_);
        const auto initialSize = bytes.size();
        for (auto top = y; top < y + ChunkDimension;)
        {
            const auto sourceTop = top / ChunkDimension * ChunkDimension;
            const auto bottom = (std::min)(y + ChunkDimension, sourceTop + ChunkDimension);
            for (auto left = x; left < x + ChunkDimension;)
            {
                const auto sourceLeft = left / ChunkDimension * ChunkDimension;
                const auto right = (std::min)(x + ChunkDimension, sourceLeft + ChunkDimension);
                const auto sourceIndex = static_cast<std::size_t>(sourceTop / ChunkDimension) *
                    GetChunkColumns() + sourceLeft / ChunkDimension;
                const auto source = GetChunkBytes(sourceIndex);
                if (!source.empty())
                {
                    if (bytes.size() == initialSize)
                    {
                        bytes.resize(initialSize + source.size());
                        SetBlackAlpha(std::span<std::uint8_t>(bytes).subspan(initialSize));
                        occupancy[index / 8u] |= static_cast<std::uint8_t>(1u << (index % 8u));
                    }
                    for (auto row = top; row < bottom; row += rowHeight)
                        std::copy_n(source.data() + (row - sourceTop) / rowHeight * tileStride +
                            RowBytes(left - sourceLeft, encoding_), RowBytes(right - left, encoding_),
                            bytes.data() + initialSize + (row - y) / rowHeight * tileStride +
                            RowBytes(left - x, encoding_));
                }
                left = right;
            }
            top = bottom;
        }
    }
}
