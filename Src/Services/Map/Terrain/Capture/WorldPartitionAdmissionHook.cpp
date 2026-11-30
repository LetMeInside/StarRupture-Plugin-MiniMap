// Implements the narrow native admission hook lifecycle with the existing synchronous AlienX broker.
// Its game-thread serialization follows subsystem collection creation, not a general hook-drain abstraction.
#if defined(MODLOADER_CLIENT_BUILD)
#include "WorldPartitionAdmissionHook.h"
#include "WorldPartitionAdmissionScope.h"
#include "Native/NativeApi.h"
#include <cstdlib>
#include <exception>

namespace Services::Map::Terrain::Capture
{
    std::atomic<MiniMapNative::CaptureAdmissionApi::ShouldCreateSubsystem*>
        WorldPartitionAdmissionHook::original_ = nullptr;
    bool WorldPartitionAdmissionHook::installationActiveOrUncertain_ = false;
    thread_local unsigned WorldPartitionAdmissionHook::entryDepth_ = 0;

    /** Excludes detour/scope reentrancy and requires the native game-thread boundary. */
    bool WorldPartitionAdmissionHook::RejectInstall(const char** rejectionReason, const char* reason) noexcept
    {
        if (rejectionReason)
            *rejectionReason = reason;
        return false;
    }

    /** Excludes detour/scope reentrancy and requires the native game-thread boundary. */
    bool WorldPartitionAdmissionHook::CanChangeHook(const char** rejectionReason) noexcept
    {
        const auto* api = MiniMapNative::Get();
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (!api || !api->player.isGameThread)
            return RejectInstall(rejectionReason, "native-game-thread-binding-unavailable");
        if (!api->player.isGameThread())
            return RejectInstall(rejectionReason, "not-on-native-game-thread");
        if (entryDepth_)
            return RejectInstall(rejectionReason, "admission-hook-detour-reentrant");
        if (WorldPartitionAdmissionScope::HasOpenScope())
            return RejectInstall(rejectionReason, "admission-scope-already-open");
        return true;
    }

    /** Maps the existing hook backend result to one stable diagnostic without changing ownership. */
    const char* WorldPartitionAdmissionHook::FindInstallFailureReason(
        const MiniMap::Services::HookInstallation& installation,
        const MiniMap::Services::Hook& hook) noexcept
    {
        if (installation.state == MiniMap::Services::HookInstallState::Rejected)
            return "hook-backend-rejected-installation";
        if (installation.state == MiniMap::Services::HookInstallState::BackendUnknown)
            return "hook-backend-ownership-uncertain";
        if (installation.status.error != MiniMap::Services::Error::None)
            return "hook-backend-returned-error";
        if (installation.state != MiniMap::Services::HookInstallState::Active)
            return "hook-backend-not-active";
        if (!hook.id)
            return "hook-backend-returned-no-handle";
        return nullptr;
    }

    /** Makes the broker continuation callable before the serialized caller may create any world. */
    void WorldPartitionAdmissionHook::PublishOriginal(void* owner, void* original) noexcept
    {
        auto* self = static_cast<WorldPartitionAdmissionHook*>(owner);
        const auto* api = MiniMapNative::Get();
        if (!self || !api || !original || original == reinterpret_cast<void*>(&Dispatch) ||
            original == reinterpret_cast<void*>(api->captureAdmission.shouldCreateSubsystem))
            return;
        original_.store(reinterpret_cast<MiniMapNative::CaptureAdmissionApi::ShouldCreateSubsystem*>(original),
            std::memory_order_release);
        self->originalValidated_ = true;
    }

    /** Installs only without current/uncertain ownership; uncertainty remains retirement debt. */
    bool WorldPartitionAdmissionHook::Install(MiniMap::Services::INativeHooks& hooks,
        const char** rejectionReason)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        const auto* api = MiniMapNative::Get();
        if (!CanChangeHook(rejectionReason))
            return false;
        if (installationActiveOrUncertain_)
            return RejectInstall(rejectionReason, "admission-hook-already-active-or-uncertain");
        if (!api->captureAdmission.IsComplete())
            return RejectInstall(rejectionReason, "capture-admission-bindings-incomplete");
        installationActiveOrUncertain_ = true;
        originalValidated_ = false;
        hooks_ = &hooks;
        const MiniMap::Services::NativeDetour detour{
            reinterpret_cast<std::uintptr_t>(api->captureAdmission.shouldCreateSubsystem),
            reinterpret_cast<void*>(&Dispatch), &PublishOriginal, this};
        ownershipUncertain_ = true;
        MiniMap::Services::HookInstallation installation{};
        try
        {
            installation = hooks.Install(detour);
        }
        catch (...)
        {
            return RejectInstall(rejectionReason, "hook-backend-threw-during-installation");
        }
        hook_ = installation.handle;
        const bool rejectedWithoutOwnership =
            installation.state == MiniMap::Services::HookInstallState::Rejected &&
            !hook_.id && !originalValidated_;
        ownershipUncertain_ = installation.state == MiniMap::Services::HookInstallState::BackendUnknown ||
            (installation.state == MiniMap::Services::HookInstallState::Active && !hook_.id) ||
            (installation.state == MiniMap::Services::HookInstallState::Rejected && !rejectedWithoutOwnership);
        if (rejectedWithoutOwnership)
            installationActiveOrUncertain_ = false;
        const auto* installationFailure = FindInstallFailureReason(installation, hook_);
        if (installationFailure)
            return RejectInstall(rejectionReason, installationFailure);
        if (!originalValidated_)
        {
            const bool stopped = Stop();
            return RejectInstall(rejectionReason, stopped
                ? "hook-original-continuation-invalid"
                : "hook-original-continuation-invalid-retirement-unacknowledged");
        }
        return true;
    }

    /** Stops only at a nonreentrant game-thread boundary; the broker's continuation remains allocated. */
    bool WorldPartitionAdmissionHook::Stop()
    {
        if (!HasRetirementDebt())
            return true;
        if (!CanChangeHook() || !hooks_ || ownershipUncertain_)
            return false;
        const auto removal = hooks_->Remove(hook_);
        if (removal.status.error != MiniMap::Services::Error::None ||
            removal.registry != MiniMap::Services::RegistryRemoval::RequestReturned)
        {
            ownershipUncertain_ = true;
            return false;
        }
        hook_ = {};
        hooks_ = nullptr;
        installationActiveOrUncertain_ = false;
        return true;
    }

    /** Reports backend debt independently of whether exceptional admission is currently open. */
    bool WorldPartitionAdmissionHook::HasRetirementDebt() const noexcept
    {
        return hook_.id || ownershipUncertain_;
    }

    /** Tracks reentrancy on the engine admission thread and preserves original exceptions/return values. */
    bool WorldPartitionAdmissionHook::Dispatch(const SDK::UWorldSubsystem* subsystemDefault,
        SDK::UObject* outer)
    {
        const auto original = original_.load(std::memory_order_acquire);
        if (!original)
            std::abort();
        ++entryDepth_;
        try
        {
            const bool result = WorldPartitionAdmissionScope::Dispatch(subsystemDefault, outer, *original);
            --entryDepth_;
            return result;
        }
        catch (...)
        {
            --entryDepth_;
            throw;
        }
    }

    /** Does not silently discard an installed hook or claim that uncertain backend removal succeeded. */
    WorldPartitionAdmissionHook::~WorldPartitionAdmissionHook()
    {
        if (HasRetirementDebt())
            std::terminate();
    }
}
#endif
