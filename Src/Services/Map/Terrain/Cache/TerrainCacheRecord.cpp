// Implements checked generic v3 metadata, provider page naming and encoding-aware tile persistence.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainCacheRecord.h"
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <istream>
#include <limits>
#include <ostream>

namespace Services::Map::Terrain::Cache
{
    /** Checks addition before evaluating it. */
    bool TerrainCacheRecord::Add(std::uint64_t left, std::uint64_t right, std::uint64_t& result) noexcept
    {
        if (right > (std::numeric_limits<std::uint64_t>::max)() - left) return false;
        result = left + right;
        return true;
    }

    /** Checks multiplication before evaluating it. */
    bool TerrainCacheRecord::Multiply(std::uint64_t left, std::uint64_t right, std::uint64_t& result) noexcept
    {
        if (left && right > (std::numeric_limits<std::uint64_t>::max)() / left) return false;
        result = left * right;
        return true;
    }

    /** Serializes integers without native packing or endianness assumptions. */
    void TerrainCacheRecord::AppendInteger(std::vector<std::uint8_t>& bytes, std::uint64_t value, unsigned count)
    {
        for (unsigned index = 0; index < count; ++index)
            bytes.push_back(static_cast<std::uint8_t>(value >> (index * 8u)));
    }

    /** Bounds identity allocations and checks both prefix and content sizes. */
    bool TerrainCacheRecord::AppendString(std::vector<std::uint8_t>& bytes, const std::string& value)
    {
        std::uint64_t length = 0;
        if (!Add(bytes.size(), 8, length) || !Add(length, value.size(), length) ||
            length > MaximumIdentityBytes) return false;
        AppendInteger(bytes, value.size(), 8);
        bytes.insert(bytes.end(), value.begin(), value.end());
        return true;
    }

    /** Normalizes signed zero so equal numeric registrations produce identical persistent names. */
    bool TerrainCacheRecord::EncodeIdentity(const TerrainCacheIdentity& identity, std::vector<std::uint8_t>& bytes)
    {
        static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
        if (!AppendString(bytes, identity.Source.SourceId) ||
            !AppendString(bytes, identity.Source.ContentRevision) || !AppendString(bytes, identity.Locator)) return false;
        std::uint64_t length = 0;
        if (!Add(bytes.size(), 64, length) || length > MaximumIdentityBytes) return false;
        AppendInteger(bytes, identity.Width, 4);
        AppendInteger(bytes, identity.Height, 4);
        AppendInteger(bytes, static_cast<std::uint32_t>(identity.Encoding == TerrainImage::Encoding::Bc1
            ? Encoding::BC1 : Encoding::RGBA8), sizeof(std::uint32_t));
        AppendInteger(bytes, identity.SRgb ? 1 : 0, 4);
        const auto& placement = identity.Registration;
        for (double value : {placement.Origin.X, placement.Origin.Y, placement.U.X,
            placement.U.Y, placement.V.X, placement.V.Y})
            AppendInteger(bytes, std::bit_cast<std::uint64_t>(value == 0.0 ? 0.0 : value), 8);
        if (!AppendString(bytes, FoldCollectionKey(identity.Page.CollectionKey))) return false;
        if (!Add(bytes.size(), 8, length) || length > MaximumIdentityBytes) return false;
        AppendInteger(bytes, static_cast<std::uint32_t>(identity.Page.X), 4);
        AppendInteger(bytes, static_cast<std::uint32_t>(identity.Page.Y), 4);
        return true;
    }

    /** Header values are derived from validated dimensions and checked sizes, never input disk fields. */
    void TerrainCacheRecord::AppendHeader(const TerrainCacheIdentity& identity, std::uint64_t identityBytes,
        std::uint64_t payloadBytes, std::uint64_t fileBytes, std::uint64_t tileCount,
        std::vector<std::uint8_t>& bytes)
    {
        constexpr char magic[] = "TRNCACHE";
        bytes.insert(bytes.end(), magic, magic + 8);
        AppendInteger(bytes, RecordVersion, 4);
        AppendInteger(bytes, HeaderBytes, 4);
        AppendInteger(bytes, identityBytes, 8);
        AppendInteger(bytes, payloadBytes, 8);
        AppendInteger(bytes, fileBytes, 8);
        AppendInteger(bytes, identity.Width, 4);
        AppendInteger(bytes, identity.Height, 4);
        AppendInteger(bytes, TerrainCacheIdentity::TileDimension, 4);
        AppendInteger(bytes, TerrainCacheIdentity::TileDimension, 4);
        AppendInteger(bytes, identity.Width / TerrainCacheIdentity::TileDimension, 4);
        AppendInteger(bytes, identity.Height / TerrainCacheIdentity::TileDimension, 4);
        AppendInteger(bytes, tileCount, 4);
        AppendInteger(bytes, static_cast<std::uint32_t>(identity.Encoding == TerrainImage::Encoding::Bc1
            ? Encoding::BC1 : Encoding::RGBA8), sizeof(std::uint32_t));
        AppendInteger(bytes, identity.SRgb ? 1 : 0, 4);
        AppendInteger(bytes, 1, 4); // Y-major/X-minor tiles in the declared encoding.
        AppendInteger(bytes, identity.GetTileBytes(), 8);
    }

    bool TerrainCacheRecord::GetRecordLength(const TerrainCacheIdentity& identity,
        std::uint64_t identityBytes, std::uint64_t payloadBytes, std::uint64_t& payloadStart,
        std::uint64_t& fileBytes) noexcept
    {
        const auto count = identity.GetTileCount();
        std::uint64_t maximumPayload = 0;
        return Multiply(count, identity.GetTileBytes(), maximumPayload) &&
            payloadBytes <= maximumPayload && payloadBytes % identity.GetTileBytes() == 0 &&
            Add(HeaderBytes, identityBytes, payloadStart) &&
            Add(payloadStart, (count + 7u) / 8u, payloadStart) &&
            Add(payloadStart, payloadBytes, fileBytes) &&
            fileBytes <= static_cast<std::uint64_t>((std::numeric_limits<std::streamoff>::max)()) &&
            fileBytes <= static_cast<std::uint64_t>((std::numeric_limits<std::streamsize>::max)());
    }

    bool TerrainCacheRecord::Describe(const TerrainCacheIdentity& identity,
        std::vector<std::uint8_t>& metadata, std::uint64_t payloadBytes)
    {
        metadata.clear();
        if (!identity.IsValid() || !IsValidCollectionKey(identity.Page.CollectionKey)) return false;
        std::vector<std::uint8_t> encodedIdentity;
        if (!EncodeIdentity(identity, encodedIdentity)) return false;
        std::uint64_t payloadStart = 0;
        std::uint64_t fileBytes = 0;
        if (!GetRecordLength(identity, encodedIdentity.size(), payloadBytes, payloadStart, fileBytes))
            return false;
        AppendHeader(identity, encodedIdentity.size(), payloadBytes, fileBytes, identity.GetTileCount(), metadata);
        metadata.insert(metadata.end(), encodedIdentity.begin(), encodedIdentity.end());
        return true;
    }

    /** Rejects invalid names rather than sanitizing/truncating them into another page's namespace. */
    bool TerrainCacheRecord::IsValidCollectionKey(const std::string& key)
    {
        if (key.empty() || key.size() > MaximumCollectionKeyBytes || key.front() == '.' ||
            key.back() == '.' || key.find("..") != std::string::npos) return false;
        for (const char character : key)
        {
            const bool letter = (character >= 'A' && character <= 'Z') ||
                (character >= 'a' && character <= 'z');
            const bool digit = character >= '0' && character <= '9';
            if (!letter && !digit && character != '_' && character != '-' && character != '.') return false;
        }
        return !IsReservedCollectionKey(FoldCollectionKey(key));
    }

    /** Defines case equivalence explicitly for the accepted ASCII alphabet, independent of locale. */
    std::string TerrainCacheRecord::FoldCollectionKey(const std::string& key)
    {
        std::string folded = key;
        for (char& character : folded)
        {
            if (character >= 'A' && character <= 'Z')
                character = static_cast<char>(character + ('a' - 'A'));
        }
        return folded;
    }

    /** Device-name extensions remain reserved; all other prohibited device spellings contain rejected characters. */
    bool TerrainCacheRecord::IsReservedCollectionKey(const std::string& foldedKey)
    {
        const auto stem = foldedKey.substr(0, foldedKey.find('.'));
        if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") return true;
        return stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
            stem[3] >= '1' && stem[3] <= '9';
    }

    /** Twelve bytes exceed the eleven characters needed by INT32_MIN, so to_chars cannot exhaust this buffer. */
    std::string TerrainCacheRecord::FormatPageIndex(std::int32_t index)
    {
        std::array<char, 12> digits{};
        const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), index);
        return {digits.data(), result.ptr};
    }

    /** Preserves configured filename casing; Windows aliases share the case-folded stored collection key. */
    bool TerrainCacheRecord::GetFilename(const TerrainPageIdentity& page, std::wstring& filename)
    {
        filename.clear();
        if (!IsValidCollectionKey(page.CollectionKey)) return false;
        const auto stem = page.FilenameStem.empty() ?
            page.CollectionKey + "_" + FormatPageIndex(page.X) + "_" + FormatPageIndex(page.Y) :
            page.FilenameStem;
        if (!IsValidCollectionKey(stem)) return false;
        const auto name = stem + ".terrain";
        filename.assign(name.begin(), name.end());
        return true;
    }

    TerrainService::CacheStatus TerrainCacheRecord::ReadLayout(std::istream& stream,
        const TerrainCacheIdentity& identity, Layout& layout)
    {
        using Status = TerrainService::CacheStatus;
        if (!identity.IsValid() || !IsValidCollectionKey(identity.Page.CollectionKey))
            return Status::InvalidInput;
        std::vector<std::uint8_t> expectedIdentity;
        if (!EncodeIdentity(identity, expectedIdentity)) return Status::InvalidInput;
        const auto count = identity.GetTileCount();
        const auto identityBytes = expectedIdentity.size();
        std::uint64_t minimumBytes = 0;
        if (!GetRecordLength(identity, identityBytes, 0, layout.PayloadStart, minimumBytes))
            return Status::InvalidInput;

        stream.seekg(0, std::ios::end);
        const auto size = stream.tellg();
        if (size == std::streampos(-1)) return Status::ReadFailure;
        const auto fileBytes = static_cast<std::uint64_t>(static_cast<std::streamoff>(size));
        if (fileBytes < minimumBytes) return Status::InvalidFileSize;

        stream.seekg(0, std::ios::beg);
        std::array<std::uint8_t, HeaderBytes> header{};
        if (!ReadBytes(stream, header)) return Status::ReadFailure;
        if (header[8] != RecordVersion || header[9] || header[10] || header[11])
            return Status::HeaderMismatch;
        std::vector<std::uint8_t> storedIdentity(identityBytes);
        layout.Occupancy.resize((count + 7u) / 8u);
        if (!ReadBytes(stream, storedIdentity) || !ReadBytes(stream, layout.Occupancy))
            return Status::ReadFailure;
        if (storedIdentity != expectedIdentity || !TerrainImage::IsValidOccupancy(layout.Occupancy, count))
            return Status::HeaderMismatch;

        std::uint64_t expectedFileBytes = 0;
        if (!Multiply(TerrainImage::CountOccupied(layout.Occupancy, count), identity.GetTileBytes(),
                layout.PayloadBytes) ||
            !GetRecordLength(identity, identityBytes, layout.PayloadBytes, layout.PayloadStart, expectedFileBytes))
            return Status::HeaderMismatch;
        std::vector<std::uint8_t> expectedHeader;
        AppendHeader(identity, identityBytes, layout.PayloadBytes, expectedFileBytes, count, expectedHeader);
        if (!std::ranges::equal(header, expectedHeader)) return Status::HeaderMismatch;
        return fileBytes == expectedFileBytes ? Status::Hit : Status::InvalidFileSize;
    }

    bool TerrainCacheRecord::ReadBytes(std::istream& stream, std::span<std::uint8_t> bytes)
    {
        return bytes.empty() || static_cast<bool>(
            stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    }

    bool TerrainCacheRecord::ReadPayload(std::istream& stream, TerrainImage::Encoding encoding,
        std::vector<std::uint8_t>& output, std::size_t byteCount)
    {
        output.resize(byteCount);
        if (!ReadBytes(stream, output))
        {
            output.clear();
            return false;
        }
        if (encoding == TerrainImage::Encoding::Rgba8)
        {
            for (std::size_t offset = 3; offset < output.size(); offset += 4)
            {
                if (output[offset] == 255) continue;
                output.clear();
                return false;
            }
        }
        return true;
    }

    bool TerrainCacheRecord::ReadTile(std::istream& stream, const TerrainCacheIdentity& identity,
        const Layout& layout, std::size_t index, std::vector<std::uint8_t>& tile)
    {
        tile.clear();
        if (index >= identity.GetTileCount()) return false;
        if (!TerrainImage::IsChunkOccupied(layout.Occupancy, index)) return true;

        std::uint64_t relativeOffset = 0;
        std::uint64_t relativeEnd = 0;
        std::uint64_t offset = 0;
        const auto tileBytes = identity.GetTileBytes();
        if (!Multiply(TerrainImage::CountOccupied(layout.Occupancy, index), tileBytes, relativeOffset) ||
            !Add(relativeOffset, tileBytes, relativeEnd) || relativeEnd > layout.PayloadBytes ||
            !Add(layout.PayloadStart, relativeOffset, offset)) return false;
        stream.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        return stream && ReadPayload(stream, identity.Encoding, tile, static_cast<std::size_t>(tileBytes));
    }

    bool TerrainCacheRecord::ReadPage(std::istream& stream, const TerrainCacheIdentity& identity,
        const Layout& layout, std::vector<std::uint8_t>& payload)
    {
        return ReadPayload(stream, identity.Encoding, payload, static_cast<std::size_t>(layout.PayloadBytes));
    }

    bool TerrainCacheRecord::CheckPayload(std::istream& stream, const TerrainCacheIdentity& identity,
        const Layout& layout, std::vector<std::uint8_t>& scratch)
    {
        const auto tileBytes = identity.GetTileBytes();
        for (std::uint64_t offset = 0; offset < layout.PayloadBytes; offset += tileBytes)
        {
            if (!ReadPayload(stream, identity.Encoding, scratch, static_cast<std::size_t>(tileBytes)))
                return false;
        }
        return true;
    }

    bool TerrainCacheRecord::WriteBytes(std::ostream& stream, std::span<const std::uint8_t> bytes)
    {
        return bytes.empty() || static_cast<bool>(
            stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())));
    }

    bool TerrainCacheRecord::Write(std::ostream& stream, std::span<const std::uint8_t> metadata,
        const TerrainImage& image)
    {
        return WriteBytes(stream, metadata) && WriteBytes(stream, image.GetOccupancy()) &&
            WriteBytes(stream, image.GetOccupiedBytes());
    }
}
#endif
