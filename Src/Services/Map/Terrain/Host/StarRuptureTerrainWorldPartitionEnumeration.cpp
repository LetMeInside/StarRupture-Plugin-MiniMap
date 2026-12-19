// Bridges the SDK-resolved partition entry to genuine Unreal TFunctionRef without generated SDK definitions.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/ReadbackUEConfiguration.h>
#include "Native/NativeApi.h"
#include "StarRuptureTerrainNativeBindings.h"
#include "StarRuptureTerrainHandleAdapter.h"

static_assert(sizeof(TFunctionRef<bool(::UWorldPartition*)>) == 16);
static_assert(alignof(TFunctionRef<bool(::UWorldPartition*)>) == 8);

namespace MiniMapTerrainSource::Host
{
    /** Keeps the callable and visitor context alive until synchronous native partition enumeration returns. */
    void StarRuptureTerrainNativeBindings::EnumerateWorldPartitions(void*,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle subsystemHandle,
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionAccess::Visitor visitor, void* visitorContext)
    {
        auto* subsystem = StarRuptureTerrainHandleAdapter::ToSdk(subsystemHandle);
        auto forward = [visitor, visitorContext](::UWorldPartition* partition)
        {
            return visitor(visitorContext,
                MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle::FromOpaque(partition));
        };
        MiniMapNative::Get()->captureAdmission.enumeratePartitions(subsystem, forward);
    }
}
#endif
