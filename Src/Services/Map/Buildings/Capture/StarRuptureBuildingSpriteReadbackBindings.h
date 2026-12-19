// Declares the StarRupture host adapters for Building sprite GPU readback.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Buildings/BuildingSpriteReadbackIntegration.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace MiniMapBuildingMapNative::Host
{
    /** Publishes MiniMap's existing native/RHI readback operations to the library. */
    class StarRuptureBuildingSpriteReadbackBindings final
    {
    public:
        /** Builds a callback table borrowing the renderer adapter's stable NativeApi context. */
        static MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings Create(void* context);

    private:
        /** Shares the renderer adapter's NativeApi lifetime and completeness check. */
        static bool IsAvailable(void* context);
        /** Initializes the existing renderer GPU-count global from its resolved native value. */
        static bool InitializeGpuCount(void* context);
        /** Allocates exact native readback storage with the paired engine allocator. */
        static void* Allocate(void* context, std::size_t size, std::uint32_t alignment);
        /** Frees readback storage through the paired engine allocator. */
        static void Free(void* context, void* allocation);
        /** Constructs one native GPU readback object in library-provided storage. */
        static void* ConstructReadback(void* context, void* storage);
        /** Destroys one constructed native GPU readback object. */
        static void DestroyReadback(void* context, void* readback);
        /** Copies the selected texture region into the native readback staging resource. */
        static void CopyReadback(void* context, void* readback, void* commandList,
            void* texture, std::int32_t sourceX, std::int32_t sourceY,
            std::int32_t sourceZ, std::uint32_t mipIndex, std::int32_t width,
            std::int32_t height, std::int32_t depth);
        /** Locks staging pixels and returns the native pitch and buffer height. */
        static void* LockReadback(void* context, void* readback,
            std::int32_t& pitchPixels, std::int32_t* bufferHeight);
        /** Unlocks staging pixels after the library copies them. */
        static void UnlockReadback(void* context, void* readback);
        /** Applies the requested RHI transitions with the existing no-extra-flags value. */
        static void TransitionResources(void* context, void* commandList,
            const void* transitionInfo, std::int32_t transitionCount);
        /** Performs the immediate RHI flush with the binding-provided arguments. */
        static void FlushImmediate(void* context, void* commandList,
            std::int32_t flushArgument, std::int32_t submitFlagsArgument);
        /** Submits the native render callable and retains its owner through callable destruction. */
        static void SubmitRenderCommand(void* context, const wchar_t* name,
            std::uint32_t& commandSpec, std::shared_ptr<void> owner,
            MiniMapLib::Services::Map::Buildings::Capture::BuildingSpriteReadbackBindings::RenderCommand command);
    };
}
#endif
