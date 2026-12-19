// Adapts the AlienX-backed MiniMap native hook service to Terrain's neutral hook contract.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>

namespace MiniMap::Services
{
    class INativeHooks;
}

namespace MiniMapTerrainSource::Host
{
    /** Creates a borrowed binding over MiniMap's existing hook service. */
    class StarRuptureTerrainHookBackend final
    {
    public:
        /** Wraps the existing hook service; it remains owned by the caller. */
        static MiniMapLib::Services::Map::Terrain::Native::HookBackend Bind(MiniMap::Services::INativeHooks& hooks) noexcept;

    private:
        /** Forwards one detour request and preserves the backend's tri-state ownership result. */
        static MiniMapLib::Services::Map::Terrain::Native::HookInstallResult Install(
            void* context, const MiniMapLib::Services::Map::Terrain::Native::DetourRequest& request);

        /** Forwards removal and preserves both status and registry acknowledgment. */
        static MiniMapLib::Services::Map::Terrain::Native::HookRemovalResult Remove(void* context, std::uint64_t handle);
    };
}
#endif
