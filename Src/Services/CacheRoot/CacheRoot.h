// Owns shared cache-root identity, compatibility, admission and lifecycle coordination.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace Services::CacheRoot
{
    inline constexpr std::uint32_t GraphicsRevision = 2;

    /** Coordinates root metadata and cache lifecycle without owning Terrain or Buildings files. */
    class CacheRoot final
    {
    public:
        using Digest = std::array<std::uint8_t, 32>;
        using ClearCaches = bool (*)();

        /** Validates compatibility, invalidates owned subtrees when needed, and admits later cache use.
         * @param applicationRoot Absolute shared MiniMap/Cache directory supplied by the plugin.
         * @param executablePath Absolute host application executable path supplied by the plugin.
         * @param forceClear Existing plugin configuration requesting startup invalidation.
         * @param clearCaches Callback that asks each service owner to clear its own subtree.
         * @param failure Receives a static failure description when initialization is rejected.
         * @return True only after cache owners have cleared when required and compatible metadata is ready.
         */
        bool Initialize(const std::filesystem::path& applicationRoot,
            const std::filesystem::path& executablePath, bool forceClear,
            ClearCaches clearCaches, const char*& failure);

        /** Closes cache admission and optionally clears owner subtrees after shutdown drains operations.
         * @param clearOnExit Existing plugin configuration requesting exit invalidation.
         * @param fileOperationsDrained Confirms plugin callbacks and service-owned file work have quiesced.
         * @param clearCaches Callback that asks each service owner to clear its own subtree.
         * @param clearAttempted Receives true only when this call invokes the owner clear callback.
         * @return The stored result after an earlier attempt, otherwise true for a no-op or a successful clear.
         */
        bool ClearOnExit(bool clearOnExit, bool fileOperationsDrained, ClearCaches clearCaches,
            bool& clearAttempted);

        /** Reports whether startup compatibility/invalidation succeeded for this plugin lifetime. */
        bool IsAdmitted() const noexcept;

        /** Resets lifecycle admission before plugin initialization or after failed initialization. */
        void Reset() noexcept;

        /** Normalizes an absolute filesystem path and applies the existing Windows extended-path form. */
        static bool MakeExtendedPath(const std::filesystem::path& absolute,
            std::filesystem::path& output);

        /** Reads file length from one Win32 handle without a second path-based attributes lookup. */
        static std::uintmax_t FileSize(const std::filesystem::path& path,
            std::error_code& error) noexcept;

    private:
        /** Preserves the exact packed root metadata stored by the existing cache format. */
#pragma pack(push, 1)
        struct CacheInfo final
        {
            char Magic[8];
            std::uint32_t FormatVersion;
            Digest ExecutableDigest;
            std::uint32_t GraphicsRevision;
        };
#pragma pack(pop)
        static_assert(sizeof(CacheInfo) == 48);

        /** Identifies one RT_VERSION leaf while its mapped executable remains alive. */
        struct VersionResource final
        {
            bool Named = false;
            std::uint16_t Id = 0;
            std::wstring Name;
            std::uint16_t Language = 0;
            std::uint32_t CodePage = 0;
            const std::uint8_t* Data = nullptr;
            std::uint32_t Size = 0;
        };

        /** Holds only resource directory fields needed by the portable traversal logic. */
        struct ResourceDirectoryEntry final
        {
            std::uint32_t Name = 0;
            std::uint32_t OffsetToData = 0;
            std::uint16_t Id = 0;
            bool NameIsString = false;
            bool DataIsDirectory = false;
        };

        /** Describes the mapped PE resource directory and section table. */
        struct ResourceImage final
        {
            const std::uint8_t* File = nullptr;
            std::size_t FileBytes = 0;
            std::size_t RootOffset = 0;
            std::size_t DirectoryBytes = 0;
            std::size_t SectionHeadersOffset = 0;
            std::uint16_t SectionCount = 0;
        };

        /** Holds validated block boundaries used by VERSIONINFO envelope traversal. */
        struct VersionBlock final
        {
            std::size_t Start = 0;
            std::size_t End = 0;
            std::size_t Value = 0;
            std::size_t ValueBytes = 0;
            std::uint16_t Type = 0;
        };

        /** Reads a bounded byte range from a mapped executable. */
        static bool ReadBytes(const std::uint8_t* data, std::size_t size,
            std::size_t offset, void* output, std::size_t bytes);

        /** Reads a little-endian word from one bounded VERSIONINFO offset. */
        static bool ReadWord(const std::uint8_t* data, std::size_t size,
            std::size_t offset, std::uint16_t& value);

        /** Validates one VERSIONINFO block and queues its child blocks for traversal. */
        static bool ValidateVersionBlock(const std::uint8_t* data, std::size_t size,
            std::size_t start, std::size_t limit, std::vector<std::pair<std::size_t, std::size_t>>& pending);

        /** Parses one bounded VERSIONINFO node, including key, value and null-terminated string rules. */
        static bool ReadVersionBlock(const std::uint8_t* data, std::size_t size,
            std::size_t start, std::size_t limit, VersionBlock& block);

        /** Validates and queues the child nodes covered by one parsed VERSIONINFO block. */
        static bool AppendVersionChildren(const std::uint8_t* data, std::size_t size,
            const VersionBlock& block, std::vector<std::pair<std::size_t, std::size_t>>& pending);

        /** Checks the fixed root key/value and permitted trailing alignment padding. */
        static bool ValidateRootVersionBlock(const std::uint8_t* data, std::size_t size,
            const VersionBlock& block);

        /** Validates the complete VERSIONINFO block envelope recursively through an explicit work list. */
        static bool ValidVersionInfo(const std::uint8_t* data, std::size_t size);

        /** Maps the executable headers and resource-directory envelope into a checked view. */
        static bool ReadResourceImage(const std::uint8_t* file, std::size_t size,
            ResourceImage& image);

        /** Resolves an RVA to a checked raw file range using the mapped section table. */
        static bool ResolveResourceOffset(const ResourceImage& image, std::uint32_t rva,
            std::size_t bytes, std::size_t& offset);

        /** Reads one resource directory's entries after validating its complete range. */
        static bool ReadResourceEntries(const ResourceImage& image, std::uint32_t offset,
            std::vector<ResourceDirectoryEntry>& entries);

        /** Resolves one named or numeric resource identifier without changing its identity. */
        static bool ReadVersionResourceName(const ResourceImage& image,
            const ResourceDirectoryEntry& nameEntry, VersionResource& resource);

        /** Validates one language leaf and appends its exact VERSIONINFO bytes. */
        static bool AppendVersionLanguage(const ResourceImage& image,
            const ResourceDirectoryEntry& languageEntry, VersionResource& resource,
            std::vector<VersionResource>& resources);

        /** Reads all language leaves for one resource name. */
        static bool AppendVersionName(const ResourceImage& image,
            const ResourceDirectoryEntry& nameEntry, std::vector<VersionResource>& resources);

        /** Walks only RT_VERSION directory leaves and rejects malformed resource trees. */
        static bool ReadVersionResources(const std::uint8_t* file, std::size_t size,
            std::vector<VersionResource>& resources);

        /** Hashes one bounded byte range into an open SHA-256 hash. */
        static bool HashBytes(void* hash, const void* data, std::uint32_t size);

        /** Hashes one integer using the existing little-endian framing. */
        static bool HashNumber(void* hash, std::uint32_t value);

        /** Hashes one version resource using the existing identity and byte framing. */
        static bool HashVersionResource(void* hash, const VersionResource& resource);

        /** Sorts resource identities and rejects duplicate named/numeric language records. */
        static bool SortAndValidateVersionResources(std::vector<VersionResource>& resources);

        /** Sorts resources and rejects duplicate identities before hashing their records. */
        static bool HashVersionResources(std::vector<VersionResource>& resources, Digest& digest);

        /** Calculates the existing VERSIONINFO fingerprint from the supplied executable path. */
        static bool CalculateExecutableFingerprint(const std::filesystem::path& executablePath,
            Digest& output);

        /** Builds CacheInfo without changing its historical magic, version or packed layout. */
        static CacheInfo MakeInfo(const Digest& digest);

        /** Reads and validates the exact root-level CacheInfo file. */
        static bool ReadInfo(const std::filesystem::path& path, CacheInfo& output);

        /** Publishes CacheInfo through the existing sibling-temp and replace/write-through path. */
        static bool WriteInfo(const std::filesystem::path& path, const CacheInfo& info);

        /** Clears both service-owned cache subtrees and reports the caller-specific failure reason. */
        static bool ClearOwnedCaches(ClearCaches clearCaches, const char* failureDescription,
            const char*& failure);

        /** Applies the prior fingerprint-failure behavior and removes stale root metadata. */
        static bool HandleFingerprintFailure(const std::filesystem::path& applicationRoot,
            ClearCaches clearCaches, const char*& failure);

        /** Clears owned subtrees before atomically publishing compatible root metadata. */
        static bool ReplaceIncompatibleCaches(const std::filesystem::path& applicationRoot,
            const CacheInfo& current, ClearCaches clearCaches, bool executableChanged,
            const char*& failure);

        std::atomic_bool _admitted{false};
        bool _exitClearAttempted = false;
        bool _exitClearSucceeded = false;
    };
}

#endif
