// Preserves the capture call surface while automatic development PIX recording is disabled.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <string_view>

namespace MiniMapNative
{
    /** Keeps old capture call sites linkable without owning process-wide PIX recording state. */
    class PixTerrainCapture final
    {
    public:
        /** Ignores sourceId and retains the old call site without starting a GPU recording. */
        void Begin(std::string_view sourceId) noexcept;

        /** Ignores readbackCompleted and retains the old call site without ending a GPU recording. */
        void End(bool readbackCompleted) noexcept;
    };
}
#endif
