// Supplies StarRupture native facts to the reusable external package carrier.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureTerrainPackageLoad.h"
#include "Native/NativeApi.h"
#include <Services/Log.h>
#include <Unreal/PackageLoading/External/UnrealExternalPackageLoadRequest.h>

namespace MiniMapTerrainSource::Host
{
    /** Configures stable native facts and creates one inert Library-owned request. */
    std::unique_ptr<MiniMapLib::Services::Map::Terrain::Native::IPackageLoadRequest>
        StarRuptureTerrainPackageLoad::Create()
    {
        if (!ConfigureExternalPackageLoad(const_cast<MiniMapNative::NativeApi*>(MiniMapNative::Get())))
        {
            return nullptr;
        }
        return std::make_unique<
            MiniMapLib::Services::Map::Terrain::Native::UnrealExternalPackageLoadRequest>();
    }

    /** Queries the existing typed player API without moving it into MiniMapLib. */
    bool StarRuptureTerrainPackageLoad::IsGameThread(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api && api->player.isGameThread && api->player.isGameThread();
    }

    /** Queries the existing typed world API before touching the native preload map. */
    bool StarRuptureTerrainPackageLoad::IsGarbageCollectingAndLocking(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api && api->world.isGarbageCollectingAndLocking &&
            api->world.isGarbageCollectingAndLocking();
    }

    /** Preserves package-scoped world discovery from the host capture-admission API. */
    void* StarRuptureTerrainPackageLoad::FindWorldInPackage(void* context, void* package)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->captureAdmission.findWorldInPackage(
            static_cast<SDK::UPackage*>(package));
    }

    /** Retains the exact returned object through the existing NativeApi ownership function. */
    void StarRuptureTerrainPackageLoad::RetainObject(void* context, void* object)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->asset.retainObject(static_cast<SDK::UObject*>(object));
    }

    /** Releases the exact retained object through its existing NativeApi function. */
    void StarRuptureTerrainPackageLoad::ReleaseObject(void* context, void* object)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->asset.releaseObject(static_cast<SDK::UObject*>(object));
    }

    /** Installs immutable ABI facts once and rejects any later replacement. */
    bool StarRuptureTerrainPackageLoad::ConfigureExternalPackageLoad(void* context)
    {
        auto* api = static_cast<MiniMapNative::NativeApi*>(context);
        if (!api || !api->player.isGameThread || !api->world.isGarbageCollectingAndLocking ||
            !api->captureAdmission.findWorldInPackage || !api->asset.retainObject || !api->asset.releaseObject)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap external package load configuration missing callback, playerThread = %s, garbageCollection = %s, findWorld = %s, retain = %s, release = %s",
                api && api->player.isGameThread ? "available" : "missing",
                api && api->world.isGarbageCollectingAndLocking ? "available" : "missing",
                api && api->captureAdmission.findWorldInPackage ? "available" : "missing",
                api && api->asset.retainObject ? "available" : "missing",
                api && api->asset.releaseObject ? "available" : "missing");
            return false;
        }

        MiniMapLib::Services::Map::Terrain::Native::ExternalPackageLoadHostAccess host{};
        host.Context = api;
        host.IsGameThread = &IsGameThread;
        host.IsGarbageCollectingAndLocking = &IsGarbageCollectingAndLocking;
        host.FindWorld = &FindWorldInPackage;
        host.Retain = &RetainObject;
        host.Release = &ReleaseObject;
        const bool configured = MiniMapLib::Services::Map::Terrain::Native::UnrealExternalPackageLoadRequest::Configure(
            api->packageLoad, host);
        if (!configured)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap external package load configuration rejected immutable host binding");
        }
        return configured;
    }
}
#endif
