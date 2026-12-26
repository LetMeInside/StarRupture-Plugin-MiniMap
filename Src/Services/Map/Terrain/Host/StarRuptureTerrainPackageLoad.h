// Creates the reusable external package request from StarRupture's qualified native facts.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/ExternalPackageLoadBindings.h>
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>
#include <memory>

namespace MiniMapTerrainSource::Host
{
    /** Supplies stable StarRupture facts to the Library-owned external carrier. */
    class StarRuptureTerrainPackageLoad final
    {
    public:
        /** Configures immutable native facts and creates one inert Library-owned request. */
        static std::unique_ptr<MiniMapLib::Services::Map::Terrain::Native::IPackageLoadRequest> Create();

    private:
        /** Reads the current game-thread state using the supplied NativeApi context. */
        static bool IsGameThread(void* context);

        /** Reads the host collection guard needed by preload-map access. */
        static bool IsGarbageCollectingAndLocking(void* context);

        /** Preserves package-scoped world discovery from the host capture-admission API. */
        static void* FindWorldInPackage(void* context, void* package);

        /** Retains a completion object through the existing NativeApi ownership contract. */
        static void RetainObject(void* context, void* object);

        /** Releases a completion object through the existing NativeApi ownership contract. */
        static void ReleaseObject(void* context, void* object);

        /** Ignores context and returns the logger selected by StarRupture's existing diagnostic architecture. */
        static MiniMapLib::Services::ILog* GetDiagnosticLog(void* context);

        /** Configures the reusable carrier without permitting later fact replacement. */
        static bool ConfigureExternalPackageLoad(void* context);
    };
}
#endif