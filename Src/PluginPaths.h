// Resolves plugin and process executable paths for the host adapter.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)

#include <filesystem>

namespace MiniMap::PluginPaths
{
    /** Keeps loader-specific module discovery outside reusable cache-root filesystem operations. */
    class PluginPaths final
    {
    public:
        /** Resolves the installed plugin module directory through its in-module anchor.
         * @param output Receives the normalized extended absolute module directory.
         * @param failure Receives a static host-path failure description when resolution fails.
         * @return True when the module path was found and normalized.
         */
        static bool GetPluginDirectory(std::filesystem::path& output,
            const char** failure = nullptr);

        /** Resolves the current host executable for explicit CacheRoot fingerprint input.
         * @param output Receives the normalized extended absolute executable path.
         * @param failure Receives a static host-path failure description when resolution fails.
         * @return True when the process executable path was found and normalized.
         */
        static bool GetExecutablePath(std::filesystem::path& output,
            const char** failure = nullptr);

    private:
        /** Supplies an address inside the plugin module to GetModuleHandleExW. */
        static inline const char _moduleAnchor = 0;
    };

}

#endif
