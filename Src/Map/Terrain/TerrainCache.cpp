// Forwards cache-root lookup and clearing to the application-owned TerrainService.
#if defined(MODLOADER_CLIENT_BUILD)
#include "TerrainCache.h"
#include "plugin_helpers.h"

namespace MiniMapTerrainCache
{
    // The application binds its stationary plugin-lifetime service before cache admission.
    Services::Map::Terrain::TerrainService* TerrainCache::service_ = nullptr;

    /** Associates the plugin-lifetime owner at quiescent startup; never takes ownership or creates providers. */
    void TerrainCache::BindService(Services::Map::Terrain::TerrainService& service) noexcept
    {
        service_ = &service;
    }

    /** Resolves only the configured root; directory creation belongs exclusively to the service. */
    bool GetCacheRoot(std::filesystem::path& root)
    {
        return TerrainCache::service_ && TerrainCache::service_->GetTerrainCacheRoot(root);
    }

    /** Forwards clearing under service-owned exclusion without acquiring application root-cache locks. */
    bool Clear()
    {
        const bool cleared = TerrainCache::service_ && TerrainCache::service_->ClearTerrainCache();
        if (!cleared) LOG_ERROR("MiniMap: TerrainCache: failed to clear terrain cache");
        return cleared;
    }
}
#endif
