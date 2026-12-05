// Implements the single terrain cache IO owner; root identity and invalidation policy remain application-owned.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainFileCache.h"
#include "TerrainCacheRecord.h"
#include <windows.h>
#include <chrono>
#include <fstream>

namespace Services::Map::Terrain::Cache
{
    /** Copies the existing Terrain root; construction performs no file IO. */
    TerrainFileCache::TerrainFileCache(const TerrainService::CacheConfiguration& configuration)
        : configuration_(configuration)
    {
    }

    /** Rejects configuration replacement while supporting repeated identical startup. */
    bool TerrainFileCache::HasConfiguration(const TerrainService::CacheConfiguration& configuration) const
    {
        return configuration_ == configuration;
    }

    /** Starts a new application run using the same immutable subtree configuration. */
    void TerrainFileCache::Open()
    {
        std::lock_guard lock(fileMutex_);
        closed_ = false;
    }

    /** Drains preceding file operations before closing admission to any queued or later IO. */
    void TerrainFileCache::Close()
    {
        std::lock_guard lock(fileMutex_);
        closed_ = true;
    }

    /** Exposes only the configured terrain subtree, independent of source/session registrations. */
    const std::filesystem::path& TerrainFileCache::GetRoot() const noexcept
    {
        return configuration_.Root;
    }

    /** Uses only subtree exclusion, including when application root clearing already holds its own lock. */
    bool TerrainFileCache::Clear()
    {
        std::lock_guard lock(fileMutex_);
        std::error_code error;
        std::filesystem::remove_all(configuration_.Root, error);
        return !error;
    }

    /** Preserves lookup directory creation without consulting application root metadata or readiness. */
    TerrainService::CacheStatus TerrainFileCache::GetDirectory(std::filesystem::path& directory) const
    {
        using Status = TerrainService::CacheStatus;
        directory = configuration_.Root;
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        return error ? Status::DirectoryFailure : Status::Hit;
    }

    /** Names one complete page directly under the existing Terrain root; never creates subdirectories. */
    bool TerrainFileCache::GetFilePath(const std::filesystem::path& directory,
        const TerrainPageIdentity& page, std::filesystem::path& file) const
    {
        std::wstring filename;
        if (!TerrainCacheRecord::GetFilename(page, filename)) return false;
        file = directory / filename;
        return true;
    }

    TerrainService::CacheResult TerrainFileCache::TryLoadChunk(const TerrainCacheIdentity& key,
        int chunkX, int chunkY, std::vector<std::uint8_t>& chunk,
        const TerrainService::CacheTrace* trace) const
    {
        const auto columns = key.Width / TerrainCacheIdentity::TileDimension;
        const auto rows = key.Height / TerrainCacheIdentity::TileDimension;
        auto index = key.GetTileCount();
        if (chunkX >= 0 && chunkY >= 0 && static_cast<std::uint32_t>(chunkX) < columns &&
            static_cast<std::uint32_t>(chunkY) < rows)
            index = static_cast<std::size_t>(chunkY) * columns + static_cast<std::uint32_t>(chunkX);
        return Load(key, index, nullptr, chunk, trace);
    }

    TerrainService::CacheResult TerrainFileCache::TryLoadPage(const TerrainCacheIdentity& key,
        std::vector<std::uint8_t>& occupancy, std::vector<std::uint8_t>& payload,
        const TerrainService::CacheTrace* trace) const
    {
        return Load(key, std::nullopt, &occupancy, payload, trace);
    }

    TerrainService::CacheResult TerrainFileCache::CheckPage(const TerrainCacheIdentity& key,
        const TerrainService::CacheTrace* trace) const
    {
        std::vector<std::uint8_t> scratch;
        return Load(key, std::nullopt, nullptr, scratch, trace);
    }

    TerrainService::CacheResult TerrainFileCache::Load(const TerrainCacheIdentity& key,
        std::optional<std::size_t> index, std::vector<std::uint8_t>* occupancy,
        std::vector<std::uint8_t>& payload, const TerrainService::CacheTrace* trace) const
    {
        using Status = TerrainService::CacheStatus;
        Activity lockWait(trace, TerrainService::CacheActivity::FileLockWait);
        std::lock_guard lock(fileMutex_);
        lockWait.End();
        if (closed_) return {};
        Activity load(trace, TerrainService::CacheActivity::Load);
        Activity path(trace, TerrainService::CacheActivity::Path);
        payload.clear();
        if (occupancy) occupancy->clear();
        if (!key.IsValid() || (index && *index >= key.GetTileCount())) return {Status::InvalidInput};
        std::filesystem::path file;
        if (!GetFilePath(configuration_.Root, key.Page, file)) return {Status::InvalidInput};
        path.End();
        const auto result = ReadFile(file, key, index, occupancy, payload, trace);
        if (result.Status == Status::Hit) return result;
        std::filesystem::path directory;
        const Status status = GetDirectory(directory);
        return status == Status::Hit ? result : TerrainService::CacheResult{status};
    }

    /** Rejects malformed records without deleting, migrating or automatically rewriting them. */
    TerrainService::CacheResult TerrainFileCache::ReadFile(const std::filesystem::path& file,
        const TerrainCacheIdentity& key, std::optional<std::size_t> index,
        std::vector<std::uint8_t>* occupancy, std::vector<std::uint8_t>& payload,
        const TerrainService::CacheTrace* trace)
    {
        using Status = TerrainService::CacheStatus;
        Activity header(trace, TerrainService::CacheActivity::Header);
        std::error_code error;
        if (!std::filesystem::exists(file, error) || error)
            return {error ? Status::ExistenceFailure : Status::Miss, error};
        std::ifstream stream(file, std::ios::binary);
        if (!stream) return {Status::OpenFailure};
        TerrainCacheRecord::Layout layout;
        const auto status = TerrainCacheRecord::ReadLayout(stream, key, layout);
        if (status != Status::Hit) return {status};

        header.End();
        Activity read(trace, TerrainService::CacheActivity::Read);
        if (index)
            return {TerrainCacheRecord::ReadTile(stream, key, layout, *index, payload) ?
                Status::Hit : Status::ReadFailure};
        if (occupancy)
        {
            if (!TerrainCacheRecord::ReadPage(stream, key, layout, payload)) return {Status::ReadFailure};
            *occupancy = std::move(layout.Occupancy);
        }
        else if (!TerrainCacheRecord::CheckPayload(stream, key, layout, payload))
            return {Status::ReadFailure};
        return {Status::Hit};
    }

    /** Validates complete source bytes before any directory creation, preserving the original write contract. */
    TerrainService::CacheResult TerrainFileCache::StorePage(const TerrainCacheIdentity& key,
        const TerrainImage& image,
        const TerrainService::CacheTrace* trace,
        std::atomic_bool* admission
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        , StoreTiming* timing
#endif
    ) const
    {
        using Status = TerrainService::CacheStatus;
        const auto waitStart = std::chrono::steady_clock::now();
        std::lock_guard lock(fileMutex_);
        const auto lockStart = std::chrono::steady_clock::now();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (timing)
            timing->LockWaitMs = std::chrono::duration<double, std::milli>(lockStart - waitStart).count();
#endif
        const auto storeLocked = [&]() -> TerrainService::CacheResult
        {
            if (closed_) return {};
            Activity store(trace, TerrainService::CacheActivity::Store);
            std::vector<std::uint8_t> metadata;
            if (!key.MatchesImage(image) ||
                !TerrainCacheRecord::Describe(key, metadata, image.GetOccupiedBytes().size()))
                return {Status::InvalidInput};
            std::filesystem::path directory;
            const Status status = GetDirectory(directory);
            if (status != Status::Hit) return {status};
            std::filesystem::path file;
            if (!GetFilePath(directory, key.Page, file)) return {Status::InvalidInput};
            // The first successful claim starts the complete-page store under file exclusion.
            if (admission && !admission->exchange(false)) return {};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            const auto fileStart = std::chrono::steady_clock::now();
            const auto result = WriteFile(file, metadata, image);
            if (timing)
                timing->FileOperationMs = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - fileStart).count();
            return result;
#else
            return WriteFile(file, metadata, image);
#endif
        };
        const auto result = storeLocked();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (timing)
            timing->LockHeldWorkMs = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - lockStart).count();
#endif
        return result;
    }

    /** Preserves .tmp naming, close checking, Windows replacement flags and failure cleanup. */
    TerrainService::CacheResult TerrainFileCache::WriteFile(const std::filesystem::path& file,
        std::span<const std::uint8_t> metadata, const TerrainImage& image)
    {
        using Status = TerrainService::CacheStatus;
        const std::filesystem::path temporary = file.wstring() + L".tmp";
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        if (!stream) return {Status::OpenFailure};
        const bool written = TerrainCacheRecord::Write(stream, metadata, image);
        stream.close();
        if (written && stream && MoveFileExW(temporary.c_str(), file.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return {Status::Stored};
        std::error_code removeError;
        std::filesystem::remove(temporary, removeError);
        return {Status::WriteFailure};
    }
}
#endif
