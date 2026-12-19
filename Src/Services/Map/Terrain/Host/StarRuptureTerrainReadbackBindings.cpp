// Invokes genuine Unreal RHI readback functions resolved by MiniMap's SDK-side binding layer.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/ReadbackUEConfiguration.h>
#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0
#include "StarRuptureTerrainReadbackBindings.h"
#include <Math/IntVector.h>
#include <RHIResources.h>
#include <RHITransition.h>
#include <UObject/NameTypes.h>
#include <utility>

class FRHICommandList;
class FRHICommandListImmediate;
class FRHIComputeCommandList;
class FRHIGPUTextureReadback;

namespace MiniMapTerrainSource::Host
{
    /** Constructs a genuine UE GPU texture readback at the caller-provided native allocation. */
    void* StarRuptureTerrainReadbackBindings::Construct(void* function, void* storage)
    {
        using ConstructFunction = FRHIGPUTextureReadback* (*)(FRHIGPUTextureReadback*, FName);
        const auto construct = reinterpret_cast<ConstructFunction>(function);
        return construct(static_cast<FRHIGPUTextureReadback*>(storage), FName{});
    }

    /** Destroys one successfully constructed readback through its resolved native destructor. */
    void StarRuptureTerrainReadbackBindings::Destroy(void* function, void* readback)
    {
        using DestroyFunction = void (*)(FRHIGPUTextureReadback*);
        const auto destroy = reinterpret_cast<DestroyFunction>(function);
        destroy(static_cast<FRHIGPUTextureReadback*>(readback));
    }

    /** Invokes the resolved native copy with the library's original source and extent values. */
    void StarRuptureTerrainReadbackBindings::Copy(void* function, void* readback,
        void* commandList, void* texture, std::int32_t sourceX, std::int32_t sourceY,
        std::int32_t sourceZ, std::uint32_t mipIndex, std::int32_t width,
        std::int32_t height, std::int32_t depth)
    {
        using CopyFunction = void (*)(FRHIGPUTextureReadback*, FRHICommandList&, FRHITexture*,
            const UE::Math::TIntVector3<std::int32_t>&, std::uint32_t,
            const UE::Math::TIntVector3<std::int32_t>&);
        const auto copy = reinterpret_cast<CopyFunction>(function);
        copy(static_cast<FRHIGPUTextureReadback*>(readback),
            *static_cast<FRHICommandList*>(commandList), static_cast<FRHITexture*>(texture),
            UE::Math::TIntVector3<std::int32_t>(sourceX, sourceY, sourceZ), mipIndex,
            UE::Math::TIntVector3<std::int32_t>(width, height, depth));
    }

    /** Locks the readback staging buffer and reports its native pitch and height. */
    void* StarRuptureTerrainReadbackBindings::Lock(void* function, void* readback,
        std::int32_t& pitchPixels, std::int32_t* bufferHeight)
    {
        using LockFunction = void* (*)(FRHIGPUTextureReadback*, std::int32_t&, std::int32_t*);
        const auto lock = reinterpret_cast<LockFunction>(function);
        return lock(static_cast<FRHIGPUTextureReadback*>(readback), pitchPixels, bufferHeight);
    }

    /** Unlocks the staging buffer after the library has copied its pitched rows. */
    void StarRuptureTerrainReadbackBindings::Unlock(void* function, void* readback)
    {
        using UnlockFunction = void (*)(FRHIGPUTextureReadback*);
        const auto unlock = reinterpret_cast<UnlockFunction>(function);
        unlock(static_cast<FRHIGPUTextureReadback*>(readback));
    }

    /** Preserves the existing transition array, command list and no-extra-flags invocation. */
    void StarRuptureTerrainReadbackBindings::Transition(void* function, void* commandList,
        const void* transitionInfo, std::int32_t transitionCount)
    {
        using TransitionFunction = void (*)(FRHIComputeCommandList*,
            TArrayView<const FRHITransitionInfo, std::int32_t>, ERHITransitionCreateFlags);
        const auto transition = reinterpret_cast<TransitionFunction>(function);
        transition(static_cast<FRHIComputeCommandList*>(commandList),
            MakeArrayView(static_cast<const FRHITransitionInfo*>(transitionInfo), transitionCount),
            ERHITransitionCreateFlags::None);
    }

    /** Performs the same resolved RHI flush with the established native constants. */
    bool StarRuptureTerrainReadbackBindings::Flush(void* function, void* commandList,
        std::int32_t flushArgument, std::int32_t submitFlagsArgument)
    {
        using FlushFunction = void (__cdecl*)(FRHICommandListImmediate*, std::int32_t, std::int32_t);
        const auto flush = reinterpret_cast<FlushFunction>(function);
        flush(static_cast<FRHICommandListImmediate*>(commandList), flushArgument, submitFlagsArgument);
        return true;
    }

    /** Preserves the shared callback owner until native render-command invocation completes. */
    void StarRuptureTerrainReadbackBindings::Submit(void* function, void* commandPipe,
        const wchar_t* name, std::uint32_t& commandSpec, std::shared_ptr<void> owner,
        MiniMapLib::Services::Map::Terrain::Native::TerrainReadbackAccess::RenderCommand command)
    {
        using SubmitFunction = void (*)(void*, const wchar_t*, std::uint32_t&, TStatId,
            TUniqueFunction<void(FRHICommandListImmediate&)>&&);
        const auto submit = reinterpret_cast<SubmitFunction>(function);
        submit(commandPipe, name, commandSpec, TStatId{},
            TUniqueFunction<void(FRHICommandListImmediate&)>(
                [owner = std::move(owner), command](FRHICommandListImmediate& commandList)
                {
                    command(owner, &commandList);
                }));
    }
}
#endif
