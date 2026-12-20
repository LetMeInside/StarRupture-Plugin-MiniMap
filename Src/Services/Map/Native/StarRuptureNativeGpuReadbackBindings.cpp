// Binds admitted StarRupture GPU readback addresses to shared Unreal adapter operations.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/ReadbackUEConfiguration.h>

#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0

#include "StarRuptureNativeGpuReadbackBindings.h"
#include "Native/NativeApi.h"
#include <MiniMapLib/Services/Map/Native/UnrealGpuReadbackAdapter.h>
#include <utility>

extern std::uint32_t GNumExplicitGPUsForRendering;

namespace MiniMapNative::Host
{
    /** Creates the shared callback table from the published NativeApi context. */
    MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings
        StarRuptureNativeGpuReadbackBindings::Create(void* context)
    {
        MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings bindings{};
        if (context == nullptr || !IsReadbackAvailable(context))
        {
            return bindings;
        }

        bindings.Context = context;
        bindings.IsAvailable = &IsReadbackAvailable;
        bindings.InitializeNativeCapture = &InitializeNativeCapture;
        bindings.GetTextureDescription =
            &MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::GetTextureDescription;
        bindings.ReadbackStorageSize =
            MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::ReadbackStorageSize();
        bindings.ReadbackStorageAlignment =
            MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::ReadbackStorageAlignment();
        bindings.Allocate = &Allocate;
        bindings.Free = &Free;
        bindings.ConstructReadback = &ConstructReadback;
        bindings.DestroyReadback = &DestroyReadback;
        bindings.TransitionTexture = &TransitionTexture;
        bindings.CopyReadback = &CopyReadback;
        bindings.HasReadbackFence =
            &MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::HasReadbackFence;
        bindings.IsReadbackReady =
            &MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::IsReadbackReady;
        bindings.FlushImmediate = &FlushImmediate;
        bindings.WaitForGpuCopy =
            &MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::WaitForGpuCopy;
        bindings.LockReadback = &LockReadback;
        bindings.UnlockReadback = &UnlockReadback;
        bindings.SubmitRenderCommand = &SubmitRenderCommand;
        return bindings;
    }

    /** Checks publication state and every admitted address required by readback work. */
    bool StarRuptureNativeGpuReadbackBindings::IsReadbackAvailable(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api != nullptr && MiniMapNative::IsInitialized() && MiniMapNative::Get() == api &&
            api->asset.memoryMalloc != nullptr && api->texture.memoryFree != nullptr &&
            api->texture.explicitGpuCount != nullptr && api->texture.submitRenderCommand != nullptr &&
            api->texture.renderCommandPipe != nullptr && api->texture.readbackConstruct != nullptr &&
            api->texture.readbackDestroy != nullptr && api->texture.readbackCopy != nullptr &&
            api->texture.readbackLock != nullptr && api->texture.readbackUnlock != nullptr &&
            api->texture.transitionResources != nullptr && api->texture.immediateFlush != nullptr;
    }

    /** Initializes Unreal's fixed explicit GPU count using the existing host policy. */
    bool StarRuptureNativeGpuReadbackBindings::InitializeNativeCapture(void* context)
    {
        return InitializeGpuCount(context);
    }

    /** Forwards allocation to the shared adapter with the admitted engine allocator. */
    void* StarRuptureNativeGpuReadbackBindings::Allocate(void* context,
        std::size_t size, std::uint32_t alignment)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::Allocate(
            api->asset.memoryMalloc, size, alignment);
    }

    /** Forwards storage release to the shared adapter with the paired allocator. */
    void StarRuptureNativeGpuReadbackBindings::Free(void* context, void* allocation)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::Free(
            api->texture.memoryFree, allocation);
    }

    /** Forwards native construction with the admitted constructor address. */
    void* StarRuptureNativeGpuReadbackBindings::ConstructReadback(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::ConstructReadback(
            api->texture.readbackConstruct, storage);
    }

    /** Forwards native destruction with the admitted destructor address. */
    void StarRuptureNativeGpuReadbackBindings::DestroyReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::DestroyReadback(
            api->texture.readbackDestroy, readback);
    }

    /** Forwards transition intent and the admitted native function to the shared adapter. */
    void StarRuptureNativeGpuReadbackBindings::TransitionTexture(void* context,
        void* commandList, void* texture,
        MiniMapLib::Services::Map::Native::GpuReadbackTransition transition)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::TransitionTexture(
            api->texture.transitionResources, commandList, texture, transition);
    }

    /** Forwards the readback region and admitted copy address to the shared adapter. */
    void StarRuptureNativeGpuReadbackBindings::CopyReadback(void* context,
        void* readback, void* commandList, void* texture, std::int32_t sourceX,
        std::int32_t sourceY, std::int32_t sourceZ, std::uint32_t mipIndex,
        std::int32_t width, std::int32_t height, std::int32_t depth)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::CopyReadback(
            api->texture.readbackCopy, readback, commandList, texture, sourceX, sourceY,
            sourceZ, mipIndex, width, height, depth);
    }

    /** Forwards the immediate flush and existing native arguments to the shared adapter. */
    bool StarRuptureNativeGpuReadbackBindings::FlushImmediate(void* context,
        void* commandList, std::int32_t flushArgument, std::int32_t submitFlagsArgument)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        if (api == nullptr || api->texture.immediateFlush == nullptr)
        {
            return false;
        }

        return MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::FlushImmediate(
            api->texture.immediateFlush, commandList, flushArgument, submitFlagsArgument);
    }

    /** Forwards mapping to the shared adapter with the admitted native lock. */
    void* StarRuptureNativeGpuReadbackBindings::LockReadback(void* context,
        void* readback, std::int32_t& pitchPixels, std::int32_t* bufferHeight)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::LockReadback(
            api->texture.readbackLock, readback, pitchPixels, bufferHeight);
    }

    /** Forwards unmapping to the shared adapter with the admitted native unlock. */
    void StarRuptureNativeGpuReadbackBindings::UnlockReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::UnlockReadback(
            api->texture.readbackUnlock, readback);
    }

    /** Forwards submission facts so the shared adapter constructs the retained native callable. */
    void StarRuptureNativeGpuReadbackBindings::SubmitRenderCommand(void* context,
        const wchar_t* name, std::uint32_t& commandSpec, std::shared_ptr<void> owner,
        MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings::RenderCommand command)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::SubmitRenderCommand(
            api->texture.submitRenderCommand, api->texture.renderCommandPipe,
            name, commandSpec, std::move(owner), command);
    }

    /** Preserves the existing immutable GPU-count validation and one-time global initialization. */
    bool StarRuptureNativeGpuReadbackBindings::InitializeGpuCount(void* context)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        if (api == nullptr || api->texture.explicitGpuCount == nullptr)
        {
            return false;
        }

        const std::uint32_t gpuCount = *api->texture.explicitGpuCount;
        if (gpuCount == 0 || gpuCount > 8)
        {
            return false;
        }

        if (GNumExplicitGPUsForRendering == 0)
        {
            GNumExplicitGPUsForRendering = gpuCount;
            return true;
        }

        return GNumExplicitGPUsForRendering == gpuCount;
    }
}
#endif
