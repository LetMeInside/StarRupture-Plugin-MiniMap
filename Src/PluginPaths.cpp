// Implements loader-specific module and host executable discovery.
#if defined(MODLOADER_CLIENT_BUILD)

#include "PluginPaths.h"
#include <MiniMapLib/Services/CacheRoot/CacheRoot.h>
#include "Services/Log.h"

#include <string>

#include <windows.h>

namespace MiniMap::PluginPaths
{
    /** Resolves and normalizes a path once without retaining a module reference. */
    bool PluginPaths::GetPluginDirectory(std::filesystem::path& output,
        const char** failure)
    {
        struct CachedResolution final
        {
            std::filesystem::path Directory;
            const char* Failure = "GetModuleHandleExW";
            bool Succeeded = false;
        };
        static const CachedResolution resolved = []
        {
            CachedResolution result;
            HMODULE module = nullptr;
            const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
            if (!GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(&PluginPaths::_moduleAnchor), &module))
            {
                const DWORD nativeError = GetLastError();
                MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                    "MiniMap plugin path resolution failed, operation = GetModuleHandleExW, nativeError = %lu",
                    static_cast<unsigned long>(nativeError));
                return result;
            }
            std::wstring path(32768, L'\0');
            result.Failure = "GetModuleFileNameW (missing/truncated module path)";
            const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
            if (length == 0 || length >= path.size())
            {
                const DWORD nativeError = length == 0 ? GetLastError() : 0;
                MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                    "MiniMap plugin path resolution failed, operation = GetModuleFileNameW, observedLength = %lu, capacity = %llu, nativeErrorAvailable = %u, nativeError = %lu",
                    static_cast<unsigned long>(length), static_cast<unsigned long long>(path.size()),
                    length == 0 ? 1u : 0u, static_cast<unsigned long>(nativeError));
                return result;
            }
            path.resize(length);
            result.Failure = "absolute extended plugin directory normalization";
            result.Succeeded = ::MiniMapLib::Services::CacheRoot::CacheRoot::MakeExtendedPath(
                std::filesystem::path(path).parent_path(), result.Directory);
            if (!result.Succeeded)
            {
                MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                    "MiniMap plugin path resolution failed, operation = MakeExtendedPath, target = plugin directory");
            }
            return result;
        }();
        if (failure != nullptr)
        {
            *failure = resolved.Failure;
        }
        if (!resolved.Succeeded)
        {
            return false;
        }
        output = resolved.Directory;
        return true;
    }

    /** Resolves the process executable in the plugin adapter for explicit service input. */
    bool PluginPaths::GetExecutablePath(std::filesystem::path& output,
        const char** failure)
    {
        if (failure != nullptr)
        {
            *failure = "GetModuleFileNameW (missing/truncated executable path)";
        }
        std::wstring path(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0 || length >= path.size())
        {
            const DWORD nativeError = length == 0 ? GetLastError() : 0;
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap executable path resolution failed, operation = GetModuleFileNameW, observedLength = %lu, capacity = %llu, nativeErrorAvailable = %u, nativeError = %lu",
                static_cast<unsigned long>(length), static_cast<unsigned long long>(path.size()),
                length == 0 ? 1u : 0u, static_cast<unsigned long>(nativeError));
            return false;
        }
        path.resize(length);
        if (!::MiniMapLib::Services::CacheRoot::CacheRoot::MakeExtendedPath(path, output))
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap executable path resolution failed, operation = MakeExtendedPath, target = host executable");
            if (failure != nullptr)
            {
                *failure = "absolute extended executable path normalization";
            }
            return false;
        }
        return true;
    }
}

#endif
