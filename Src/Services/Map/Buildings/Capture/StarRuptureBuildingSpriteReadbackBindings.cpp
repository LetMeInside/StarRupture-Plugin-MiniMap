// Adapts the existing MiniMap native RHI operations without taking ownership away from the library.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/ReadbackUEConfiguration.h>
#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0
#include "StarRuptureBuildingSpriteReadbackBindings.h"
#include "StarRuptureBuildingSpriteRendererBindings.h"
#include "Native/NativeApi.h"
#include <Math/IntVector.h>
#include <RHIResources.h>
#include <RHITransition.h>
#include <Stats/Stats.h>
#include <Templates/Function.h>
#include <UObject/NameTypes.h>
#include <utility>

extern std::uint32_t GNumExplicitGPUsForRendering;

namespace MiniMapBuildingMapNative::Host
{
    /** Publishes every Building readback operation against the renderer's same borrowed NativeApi context. */
    MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings
        StarRuptureBuildingSpriteReadbackBindings::Create(void* context)
    {
        MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings bindings{};
        if (context == nullptr || !IsAvailable(context))
        {
            return bindings;
        }
        bindings.Context = context;
        bindings.IsAvailable = &IsAvailable;
        bindings.InitializeGpuCount = &InitializeGpuCount;
        bindings.Allocate = &Allocate;
        bindings.Free = &Free;
        bindings.ConstructReadback = &ConstructReadback;
        bindings.DestroyReadback = &DestroyReadback;
        bindings.CopyReadback = &CopyReadback;
        bindings.LockReadback = &LockReadback;
        bindings.UnlockReadback = &UnlockReadback;
        bindings.TransitionResources = &TransitionResources;
        bindings.FlushImmediate = &FlushImmediate;
        bindings.SubmitRenderCommand = &SubmitRenderCommand;
        return bindings;
    }

    /** Shares renderer native-availability validation rather than duplicating required-operation admission. */
    bool StarRuptureBuildingSpriteReadbackBindings::IsAvailable(void* context)
    {
        return StarRuptureBuildingSpriteRendererBindings::IsAvailable(context);
    }

    /** Preserves the original immutable GPU-count validation and one-time global initialization. */
    bool StarRuptureBuildingSpriteReadbackBindings::InitializeGpuCount(void* context)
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

    /** Allocates the exact native storage size/alignment through the paired engine allocator. */
    void* StarRuptureBuildingSpriteReadbackBindings::Allocate(void* context,
        std::size_t size, std::uint32_t alignment)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->asset.memoryMalloc(size, alignment);
    }

    /** Frees readback storage through the original paired native function. */
    void StarRuptureBuildingSpriteReadbackBindings::Free(void* context, void* allocation)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.memoryFree(allocation);
    }

    /** Constructs FRHIGPUTextureReadback at the library-provided native allocation with an empty FName. */
    void* StarRuptureBuildingSpriteReadbackBindings::ConstructReadback(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.readbackConstruct(
            static_cast<FRHIGPUTextureReadback*>(storage), FName{});
    }

    /** Invokes the existing native readback destructor for one constructed object. */
    void StarRuptureBuildingSpriteReadbackBindings::DestroyReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.readbackDestroy(static_cast<FRHIGPUTextureReadback*>(readback));
    }

    /** Marshals the existing source, mip and extent into the exact native RHI copy signature. */
    void StarRuptureBuildingSpriteReadbackBindings::CopyReadback(void* context,
        void* readback, void* commandList, void* texture, std::int32_t sourceX,
        std::int32_t sourceY, std::int32_t sourceZ, std::uint32_t mipIndex,
        std::int32_t width, std::int32_t height, std::int32_t depth)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.readbackCopy(static_cast<FRHIGPUTextureReadback*>(readback),
            *static_cast<FRHICommandList*>(commandList), static_cast<FRHITexture*>(texture),
            UE::Math::TIntVector3<std::int32_t>(sourceX, sourceY, sourceZ), mipIndex,
            UE::Math::TIntVector3<std::int32_t>(width, height, depth));
    }

    /** Maps the native staging buffer and returns its reported row pitch and height. */
    void* StarRuptureBuildingSpriteReadbackBindings::LockReadback(void* context,
        void* readback, std::int32_t& pitchPixels, std::int32_t* bufferHeight)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.readbackLock(static_cast<FRHIGPUTextureReadback*>(readback),
            pitchPixels, bufferHeight);
    }

    /** Unlocks the staging buffer after library CPU extraction. */
    void StarRuptureBuildingSpriteReadbackBindings::UnlockReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.readbackUnlock(static_cast<FRHIGPUTextureReadback*>(readback));
    }

    /** Preserves the library transition array and exact native no-extra-flags argument. */
    void StarRuptureBuildingSpriteReadbackBindings::TransitionResources(void* context,
        void* commandList, const void* transitionInfo, std::int32_t transitionCount)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.transitionResources(static_cast<FRHIComputeCommandList*>(commandList),
            MakeArrayView(static_cast<const FRHITransitionInfo*>(transitionInfo), transitionCount),
            ERHITransitionCreateFlags::None);
    }

    /** Performs the original immediate flush with the binding-provided native constants. */
    void StarRuptureBuildingSpriteReadbackBindings::FlushImmediate(void* context,
        void* commandList, std::int32_t flushArgument, std::int32_t submitFlagsArgument)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.immediateFlush(static_cast<FRHICommandListImmediate*>(commandList),
            flushArgument, submitFlagsArgument);
    }

    /** Moves owner retention into the actual native callable until callable destruction. */
    void StarRuptureBuildingSpriteReadbackBindings::SubmitRenderCommand(void* context,
        const wchar_t* name, std::uint32_t& commandSpec, std::shared_ptr<void> owner,
        MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings::RenderCommand command)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.submitRenderCommand(api->texture.renderCommandPipe, name, commandSpec,
            TStatId{}, TUniqueFunction<void(FRHICommandListImmediate&)>(
                [owner = std::move(owner), command](FRHICommandListImmediate& commandList)
                {
                    command(owner, &commandList);
                }));
    }
}
#endif
