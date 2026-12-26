// Declares the StarRupture adapter for engine-specific GPU readback facts.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/NativeGpuReadbackBindings.h>

namespace MiniMapNative::Host
{
    /** Supplies qualified native facts and host GPU initialization to the reusable readback producer. */
    class StarRuptureNativeGpuReadbackBindings final
    {
    public:
        /** Creates the shared readback table from the published NativeApi context. */
        static MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings Create(void* context);

    private:
        /** Checks the admitted GPU functions and published NativeApi identity. */
        static bool IsReadbackAvailable(void* context);

        /** Preserves the host explicit GPU count initialization policy. */
        static bool InitializeNativeCapture(void* context);

        /** Validates and initializes Unreal's explicit GPU count once. */
        static bool InitializeGpuCount(void* context);

    };
}
#endif
