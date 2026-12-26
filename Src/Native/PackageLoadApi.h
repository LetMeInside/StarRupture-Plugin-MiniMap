// Preserves the StarRupture NativeApi name for reusable external package ABI facts.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/ExternalPackageLoadBindings.h>

namespace MiniMapNative
{
    using PackageLoadApi = MiniMapLib::Services::Map::Terrain::Native::ExternalPackageLoadBindings;
}
#endif
