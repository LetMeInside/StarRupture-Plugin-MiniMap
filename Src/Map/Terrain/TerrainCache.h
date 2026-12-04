// Declares game-facing cache-root lookup and clearing through TerrainService.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)

#include <filesystem>
#include "Services/Map/Terrain/TerrainService.h"

namespace MiniMapTerrainCache
{
    /** Compatibility bridge to the stationary application-owned service; never owns files or cache policy. */
    class TerrainCache final
    {
    public:
        using Service = Services::Map::Terrain::TerrainService;
        /** Binds before callbacks/admission; the service must outlive all bridge calls, including exit clearing. */
        static void BindService(Service& service) noexcept;

    private:
        friend bool GetCacheRoot(std::filesystem::path&);
        friend bool Clear();
        static Service* service_;
    };

    /** Copies the configured service root; performs no IO. */
    bool GetCacheRoot(std::filesystem::path&);
    /** Clears through the service's own subtree exclusion; application decides when invalidation is required. */
    bool Clear();
}

#endif
