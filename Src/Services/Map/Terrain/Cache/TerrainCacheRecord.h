// Encodes generic v3 page records and stable filenames; never resolves application sources.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainCacheIdentity.h"
#include "../TerrainService.h"
#include <iosfwd>

namespace Services::Map::Terrain::Cache
{
    /** Stateless little-endian record codec; callers own file admission, locking and safe replacement. */
    class TerrainCacheRecord final
    {
    public:
        /** Validated positions and occupancy from one opened record. */
        struct Layout final
        {
            std::vector<std::uint8_t> Occupancy;
            std::uint64_t PayloadStart = 0;
            std::uint64_t PayloadBytes = 0;
        };
        /** Builds canonical v3 metadata for admission or persistence. */
        static bool Describe(const TerrainCacheIdentity& identity, std::vector<std::uint8_t>& metadata,
            std::uint64_t payloadBytes = 0);
        /** Validates page naming and constructs its configured stem or CollectionKey_X_Y.terrain. */
        static bool GetFilename(const TerrainPageIdentity& page, std::wstring& filename);
        /** Validates one open stream and positions it at the start of its packed payload. */
        static TerrainService::CacheStatus ReadLayout(std::istream& stream, const TerrainCacheIdentity& identity,
            Layout& layout);
        /** Reads the requested logical tile directly. An empty successful result carries no bytes. */
        static bool ReadTile(std::istream& stream, const TerrainCacheIdentity& identity,
            const Layout& layout, std::size_t index, std::vector<std::uint8_t>& tile);
        /** Reads and validates the occupied bytes of a page after successful layout admission. */
        static bool ReadPage(std::istream& stream, const TerrainCacheIdentity& identity,
            const Layout& layout, std::vector<std::uint8_t>& payload);
        /** Validates occupied payloads sequentially with one reusable tile buffer. */
        static bool CheckPayload(std::istream& stream, const TerrainCacheIdentity& identity,
            const Layout& layout, std::vector<std::uint8_t>& scratch);
        /** Writes canonical metadata, occupancy and packed bytes from a validated image. */
        static bool Write(std::ostream& stream, std::span<const std::uint8_t> metadata,
            const TerrainImage& image);

    private:
        /** Stable on-disk uint32 encoding identifiers; unsupported values never admit payload reads. */
        enum class Encoding : std::uint32_t
        {
            BC1 = 1,
            RGBA8 = 2
        };
        static constexpr std::uint32_t RecordVersion = 3;
        static constexpr std::uint64_t HeaderBytes = 88;
        static constexpr std::uint64_t MaximumIdentityBytes = 1024u * 1024u;
        static constexpr std::size_t MaximumCollectionKeyBytes = 128;
        /** Requires bounded ASCII component spelling and rejects traversal and Windows device names. */
        static bool IsValidCollectionKey(const std::string& key);
        /** Folds ASCII uppercase only, without locale rules or changing unsupported characters. */
        static std::string FoldCollectionKey(const std::string& key);
        /** Checks the case-folded stem before the first period against reserved Windows device names. */
        static bool IsReservedCollectionKey(const std::string& foldedKey);
        /** Formats every int32 value as locale-independent signed decimal without padding or a plus sign. */
        static std::string FormatPageIndex(std::int32_t index);
        /** Adds unsigned record lengths without overflow; leaves result unspecified on rejection. */
        static bool Add(std::uint64_t left, std::uint64_t right, std::uint64_t& result) noexcept;
        /** Multiplies unsigned layout values without overflow. */
        static bool Multiply(std::uint64_t left, std::uint64_t right, std::uint64_t& result) noexcept;
        /** Appends the requested low bytes in explicit little-endian order. */
        static void AppendInteger(std::vector<std::uint8_t>& bytes, std::uint64_t value, unsigned count);
        /** Appends a bounded byte string prefixed by its uint64 byte length; embedded NULs are preserved. */
        static bool AppendString(std::vector<std::uint8_t>& bytes, const std::string& value);
        /** Encodes strings, interpretation and canonical IEEE-754 affine registration in fixed field order. */
        static bool EncodeIdentity(const TerrainCacheIdentity& identity, std::vector<std::uint8_t>& bytes);
        /** Constructs the fixed 88-byte header from already checked layout sizes. */
        static void AppendHeader(const TerrainCacheIdentity& identity, std::uint64_t identityBytes,
            std::uint64_t payloadBytes, std::uint64_t fileBytes, std::uint64_t tileCount,
            std::vector<std::uint8_t>& bytes);
        /** Derives payload start and total record length from bounded expected metadata. */
        static bool GetRecordLength(const TerrainCacheIdentity& identity, std::uint64_t identityBytes,
            std::uint64_t payloadBytes, std::uint64_t& payloadStart, std::uint64_t& fileBytes) noexcept;
        /** Reads exactly the requested bytes into storage allocated from validated lengths. */
        static bool ReadBytes(std::istream& stream, std::span<std::uint8_t> bytes);
        /** Reads packed tiles and validates the encoding's pixel constraints without decoding. */
        static bool ReadPayload(std::istream& stream, TerrainImage::Encoding encoding,
            std::vector<std::uint8_t>& output, std::size_t byteCount);
        /** Writes a nonempty array without dereferencing empty payload storage. */
        static bool WriteBytes(std::ostream& stream, std::span<const std::uint8_t> bytes);

    };
}
#endif
