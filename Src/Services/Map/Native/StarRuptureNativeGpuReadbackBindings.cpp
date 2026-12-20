// Supplies StarRupture's native ABI operations for shared GPU readback orchestration.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/ReadbackUEConfiguration.h>
#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0
#include "StarRuptureNativeGpuReadbackBindings.h"
#include "Native/NativeApi.h"
#include <Generated/Unreal/RHIGPUReadbackCompat.h>
#include <MiniMapLib/Services/Map/Native/ReadbackFenceAccessor.h>
#include <Math/IntVector.h>
#include <RHICommandList.h>
#include <RHIResources.h>
#include <RHITransition.h>
#include <Stats/Stats.h>
#include <Templates/Function.h>
#include <UObject/NameTypes.h>
#include <utility>

extern std::uint32_t GNumExplicitGPUsForRendering;

namespace MiniMapNative::Host
{
    /** Creates the shared opaque readback table using the existing native API context. */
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
        bindings.GetTextureDescription = &GetTextureDescription;
        bindings.ReadbackStorageSize = sizeof(FRHIGPUTextureReadback);
        bindings.ReadbackStorageAlignment = alignof(FRHIGPUTextureReadback);
        bindings.Allocate = &Allocate;
        bindings.Free = &Free;
        bindings.ConstructReadback = &ConstructReadback;
        bindings.DestroyReadback = &DestroyReadback;
        bindings.TransitionTexture = &TransitionTexture;
        bindings.CopyReadback = &CopyReadback;
        bindings.HasReadbackFence = &HasReadbackFence;
        bindings.IsReadbackReady = &IsReadbackReady;
        bindings.FlushImmediate = &FlushImmediate;
        bindings.WaitForGpuCopy = &WaitForGpuCopy;
        bindings.LockReadback = &LockReadback;
        bindings.UnlockReadback = &UnlockReadback;
        bindings.SubmitRenderCommand = &SubmitRenderCommand;
        return bindings;
    }

    /** Verifies that every resolved primitive remains present for pending readback work. */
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

    /** Initializes UE's fixed explicit GPU count before constructing readback objects. */
    bool StarRuptureNativeGpuReadbackBindings::InitializeNativeCapture(void* context)
    {
        return InitializeGpuCount(context);
    }

    /** Extracts format, extent and sample count without returning an Unreal descriptor. */
    bool StarRuptureNativeGpuReadbackBindings::GetTextureDescription(void*, void* texture,
        MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription& description)
    {
        if (texture == nullptr)
        {
            return false;
        }
        const FRHITextureDesc& nativeDescription = static_cast<FRHITexture*>(texture)->GetDesc();
        using Format = MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription::Format;
        if (nativeDescription.Format == PF_FloatRGBA)
        {
            description.PixelFormat = Format::Rgba16Float;
        }
        else if (nativeDescription.Format == PF_R32_FLOAT)
        {
            description.PixelFormat = Format::R32Float;
        }
        else
        {
            description.PixelFormat = Format::Other;
        }
        description.Width = nativeDescription.Extent.X;
        description.Height = nativeDescription.Extent.Y;
        description.SampleCount = nativeDescription.NumSamples;
        return true;
    }

    /** Executes one of the shared copy-source transitions using the established RHI call. */
    void StarRuptureNativeGpuReadbackBindings::TransitionTexture(void* context, void* commandList,
        void* texture, MiniMapLib::Services::Map::Native::GpuReadbackTransition transition)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        const ERHIAccess beforeAccess = transition ==
            MiniMapLib::Services::Map::Native::GpuReadbackTransition::ShaderResourceToCopySource ?
            ERHIAccess::SRVMask : ERHIAccess::CopySrc;
        const ERHIAccess afterAccess = transition ==
            MiniMapLib::Services::Map::Native::GpuReadbackTransition::ShaderResourceToCopySource ?
            ERHIAccess::CopySrc : ERHIAccess::SRVMask;
        const FRHITransitionInfo info(static_cast<FRHITexture*>(texture), beforeAccess, afterAccess);
        auto* immediateCommandList = static_cast<FRHICommandListImmediate*>(commandList);
        auto* computeCommandList = static_cast<FRHIComputeCommandList*>(immediateCommandList);
        api->texture.transitionResources(computeCommandList,
            MakeArrayView(&info, 1), ERHITransitionCreateFlags::None);
    }

    /** Tests the native readback base fence while keeping its protected member private to this adapter. */
    bool StarRuptureNativeGpuReadbackBindings::HasReadbackFence(void*, void* readback)
    {
        if (readback == nullptr)
        {
            return false;
        }
        auto& memory = *static_cast<FRHIGPUMemoryReadback*>(static_cast<FRHIGPUTextureReadback*>(readback));
        return MiniMapLib::Services::Map::Native::ReadbackFenceAccessor::GetFenceReference(memory).GetReference() != nullptr;
    }

    /** Calls Unreal's existing nonblocking pending-write, mask and fence readiness implementation. */
    bool StarRuptureNativeGpuReadbackBindings::IsReadbackReady(void*, void* readback)
    {
        return readback != nullptr && static_cast<FRHIGPUTextureReadback*>(readback)->IsReady();
    }

    /** Waits for the existing copy fence over its last-copy GPU mask, then checks UE readiness. */
    bool StarRuptureNativeGpuReadbackBindings::WaitForGpuCopy(void*, void* commandList, void* readback)
    {
        if (readback == nullptr)
        {
            return false;
        }
        auto* nativeReadback = static_cast<FRHIGPUTextureReadback*>(readback);
        auto* immediateCommandList = static_cast<FRHICommandListImmediate*>(commandList);
        nativeReadback->Wait(*immediateCommandList, nativeReadback->GetLastCopyGPUMask());
        return nativeReadback->IsReady();
    }

    /** Preserves the original immutable GPU-count validation and one-time global initialization. */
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

    /** Allocates the exact native storage size/alignment through the paired engine allocator. */
    void* StarRuptureNativeGpuReadbackBindings::Allocate(void* context,
        std::size_t size, std::uint32_t alignment)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->asset.memoryMalloc(size, alignment);
    }

    /** Frees readback storage through the original paired native function. */
    void StarRuptureNativeGpuReadbackBindings::Free(void* context, void* allocation)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.memoryFree(allocation);
    }

    /** Constructs FRHIGPUTextureReadback at the library-provided native allocation with an empty FName. */
    void* StarRuptureNativeGpuReadbackBindings::ConstructReadback(void* context, void* storage)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.readbackConstruct(
            static_cast<FRHIGPUTextureReadback*>(storage), FName{});
    }

    /** Invokes the existing native readback destructor for one constructed object. */
    void StarRuptureNativeGpuReadbackBindings::DestroyReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.readbackDestroy(static_cast<FRHIGPUTextureReadback*>(readback));
    }

    /** Marshals the existing source, mip and extent into the exact native RHI copy signature. */
    void StarRuptureNativeGpuReadbackBindings::CopyReadback(void* context,
        void* readback, void* commandList, void* texture, std::int32_t sourceX,
        std::int32_t sourceY, std::int32_t sourceZ, std::uint32_t mipIndex,
        std::int32_t width, std::int32_t height, std::int32_t depth)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        auto* immediateCommandList = static_cast<FRHICommandListImmediate*>(commandList);
        auto* rhiCommandList = static_cast<FRHICommandList*>(immediateCommandList);
        api->texture.readbackCopy(static_cast<FRHIGPUTextureReadback*>(readback),
            *rhiCommandList, static_cast<FRHITexture*>(texture),
            UE::Math::TIntVector3<std::int32_t>(sourceX, sourceY, sourceZ), mipIndex,
            UE::Math::TIntVector3<std::int32_t>(width, height, depth));
    }

    /** Maps the native staging buffer and returns its reported row pitch and height. */
    void* StarRuptureNativeGpuReadbackBindings::LockReadback(void* context,
        void* readback, std::int32_t& pitchPixels, std::int32_t* bufferHeight)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        return api->texture.readbackLock(static_cast<FRHIGPUTextureReadback*>(readback),
            pitchPixels, bufferHeight);
    }

    /** Unlocks the staging buffer after library CPU extraction. */
    void StarRuptureNativeGpuReadbackBindings::UnlockReadback(void* context, void* readback)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        api->texture.readbackUnlock(static_cast<FRHIGPUTextureReadback*>(readback));
    }
    /** Performs the original immediate flush with the binding-provided native constants. */
    bool StarRuptureNativeGpuReadbackBindings::FlushImmediate(void* context,
        void* commandList, std::int32_t flushArgument, std::int32_t submitFlagsArgument)
    {
        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        if (api == nullptr || api->texture.immediateFlush == nullptr)
        {
            return false;
        }
        api->texture.immediateFlush(static_cast<FRHICommandListImmediate*>(commandList),
            flushArgument, submitFlagsArgument);
        return true;
    }

    /** Moves owner retention into the actual native callable until callable destruction. */
    void StarRuptureNativeGpuReadbackBindings::SubmitRenderCommand(void* context,
        const wchar_t* name, std::uint32_t& commandSpec, std::shared_ptr<void> owner,
        MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings::RenderCommand command)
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

