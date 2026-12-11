#pragma once

// Declares the plugin entry points and plugin-owned shutdown coordination.
// Transitional include for existing loader-specific subsystem declarations.
// Services headers remain neutral; migrate these signatures in their own stages.
#include "Adapters/AlienX/Compatibility.h"

namespace MiniMap
{
    /** Reports whether shared loader bindings may be released after host cleanup. */
    class RuntimeLifecycle final
    {
    public:
        /** Defers loader teardown while a retained Building service still borrows its bindings. */
        static bool CanReleaseRuntime() noexcept;
    };

    bool Initialize();
    void Shutdown();
}
