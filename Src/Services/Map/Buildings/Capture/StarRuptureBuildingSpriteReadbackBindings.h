// Declares the Building-specific texture and readback binding assembly.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Buildings/BuildingSpriteReadbackIntegration.h>

namespace MiniMapBuildingMapNative::Host
{
    /** Assembles Building texture ownership with the shared native readback table. */
    class StarRuptureBuildingSpriteReadbackBindings final
    {
    public:
        /** Creates Building callbacks using the renderer's stable NativeApi context. */
        static MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings Create(void* context);

    private:
        /** Applies Building renderer availability requirements to Building capture only. */
        static bool IsAvailable(void* context);
    };
}
#endif
