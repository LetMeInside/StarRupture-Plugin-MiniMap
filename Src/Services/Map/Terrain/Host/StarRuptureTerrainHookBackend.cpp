// Implements Terrain hook bindings through the existing MiniMap NativeHooks service.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureTerrainHookBackend.h"
#include "Services/NativeHooks.h"

namespace MiniMapTerrainSource::Host
{
    /** Wraps the existing hook service; it remains owned by the caller. */
    Services::Map::Terrain::Native::HookBackend StarRuptureTerrainHookBackend::Bind(
        MiniMap::Services::INativeHooks& hooks) noexcept
    {
        return {&hooks, &Install, &Remove};
    }

    /** Forwards one detour request and preserves the backend's tri-state ownership result. */
    Services::Map::Terrain::Native::HookInstallResult StarRuptureTerrainHookBackend::Install(
        void* context, const Services::Map::Terrain::Native::DetourRequest& request)
    {
        const MiniMap::Services::NativeDetour detour{
            request.Target, request.Entry, request.PublishOriginal, request.Owner};
        const auto result = static_cast<MiniMap::Services::INativeHooks*>(context)->Install(detour);
        Services::Map::Terrain::Native::HookInstallState state =
            Services::Map::Terrain::Native::HookInstallState::BackendUnknown;
        if (result.state == MiniMap::Services::HookInstallState::Active)
            state = Services::Map::Terrain::Native::HookInstallState::Active;
        else if (result.state == MiniMap::Services::HookInstallState::Rejected)
            state = Services::Map::Terrain::Native::HookInstallState::Rejected;
        return {result.handle.id, state, result.status.error == MiniMap::Services::Error::None};
    }

    /** Forwards removal and preserves both status and registry acknowledgment. */
    Services::Map::Terrain::Native::HookRemovalResult StarRuptureTerrainHookBackend::Remove(
        void* context, std::uint64_t handle)
    {
        const auto result = static_cast<MiniMap::Services::INativeHooks*>(context)->Remove({handle});
        return {result.status.error == MiniMap::Services::Error::None,
            result.registry == MiniMap::Services::RegistryRemoval::RequestReturned};
    }
}
#endif
