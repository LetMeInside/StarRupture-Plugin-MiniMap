// Declares the StarRupture adapter for engine-specific GPU readback operations.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Native/NativeGpuReadbackBindings.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace MiniMapNative::Host
{
    /** Supplies native GPU readback primitives without depending on map capture subsystems. */
    class StarRuptureNativeGpuReadbackBindings final
    {
    public:
        /** Creates the shared readback table from the published NativeApi context. */
        static MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings Create(void* context);

    private:
        /** Checks only the NativeApi operations used by native GPU readback. */
        static bool IsReadbackAvailable(void* context);
        /** Initializes Unreal's explicit GPU count before constructing readback objects. */
        static bool InitializeNativeCapture(void* context);
        /** Copies native texture format, extent and sample count into neutral values. */
        static bool GetTextureDescription(void* context, void* texture,
            MiniMapLib::Services::Map::Native::GpuReadbackTextureDescription& description);
        /** Allocates exact native readback storage with its paired engine allocator. */
        static void* Allocate(void* context, std::size_t size, std::uint32_t alignment);
        /** Frees readback storage through its paired engine allocator. */
        static void Free(void* context, void* allocation);
        /** Constructs one native GPU readback object in supplied storage. */
        static void* ConstructReadback(void* context, void* storage);
        /** Destroys one constructed native GPU readback object. */
        static void DestroyReadback(void* context, void* readback);
        /** Executes a shared resource transition on the immediate RHI command list. */
        static void TransitionTexture(void* context, void* commandList, void* texture,
            MiniMapLib::Services::Map::Native::GpuReadbackTransition transition);
        /** Submits the selected texture region to the native readback staging resource. */
        static void CopyReadback(void* context, void* readback, void* commandList,
            void* texture, std::int32_t sourceX, std::int32_t sourceY,
            std::int32_t sourceZ, std::uint32_t mipIndex, std::int32_t width,
            std::int32_t height, std::int32_t depth);
        /** Reports whether the native readback base owns a GPU fence. */
        static bool HasReadbackFence(void* context, void* readback);
        /** Applies Unreal's existing nonblocking readiness predicate. */
        static bool IsReadbackReady(void* context, void* readback);
        /** Performs the existing immediate RHI flush with supplied native arguments. */
        static bool FlushImmediate(void* context, void* commandList,
            std::int32_t flushArgument, std::int32_t submitFlagsArgument);
        /** Waits for the last-copy GPU mask and returns Unreal's readiness result. */
        static bool WaitForGpuCopy(void* context, void* commandList, void* readback);
        /** Maps staging pixels and returns the native pitch and buffer height. */
        static void* LockReadback(void* context, void* readback,
            std::int32_t& pitchPixels, std::int32_t* bufferHeight);
        /** Unmaps staging pixels after shared CPU extraction. */
        static void UnlockReadback(void* context, void* readback);
        /** Retains the shared operation owner through native callable destruction. */
        static void SubmitRenderCommand(void* context, const wchar_t* name,
            std::uint32_t& commandSpec, std::shared_ptr<void> owner,
            MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings::RenderCommand command);
        /** Initializes Unreal's fixed explicit GPU count from the resolved native value. */
        static bool InitializeGpuCount(void* context);
    };
}
#endif
