// Keeps the development capture hook inert after the temporary automatic PIX workflow was retired.
#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "PixTerrainCapture.h"

namespace MiniMapNative
{
    /** Intentionally does not start a GPU recording. */
    void PixTerrainCapture::Begin(std::string_view) noexcept
    {
    }

    /** Intentionally does not end a GPU recording. */
    void PixTerrainCapture::End(bool) noexcept
    {
    }
}
#endif
