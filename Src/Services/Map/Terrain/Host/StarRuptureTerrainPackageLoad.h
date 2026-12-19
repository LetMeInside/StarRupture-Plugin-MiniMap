// Creates the existing StarRupture-backed Terrain package-load carrier through its neutral contract.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>

namespace MiniMapTerrainSource::Host
{
    /** Supplies the current checked-delegate carrier without exposing its SDK implementation type. */
    class StarRuptureTerrainPackageLoad final
    {
    public:
        /** Creates one inert request carrier; the caller owns its lifetime through native retirement. */
        static std::unique_ptr<MiniMapLib::Services::Map::Terrain::Native::IPackageLoadRequest> Create();
    };
}
#endif
