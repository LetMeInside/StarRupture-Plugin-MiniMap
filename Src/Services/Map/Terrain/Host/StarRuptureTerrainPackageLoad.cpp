// Instantiates the existing StarRupture package-load and callback-retirement implementation.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureTerrainPackageLoad.h"
#include "Services/Map/Terrain/Capture/PackageLoadOperation.h"

namespace MiniMapTerrainSource::Host
{
    /** Creates one inert request carrier; the caller owns its lifetime through native retirement. */
    std::unique_ptr<Services::Map::Terrain::Native::IPackageLoadRequest>
        StarRuptureTerrainPackageLoad::Create()
    {
        return std::make_unique<Services::Map::Terrain::Capture::PackageLoadOperation>();
    }
}
#endif
