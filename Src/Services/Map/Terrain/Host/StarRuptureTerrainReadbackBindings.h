#pragma once

// Invokes fingerprint-resolved Unreal readback functions without importing generated SDK declarations.
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>

namespace MiniMapTerrainSource::Host
{
    /** Keeps genuine Unreal RHI calls outside the SDK-dependent native binding translation unit. */
    class StarRuptureTerrainReadbackBindings final
    {
    public:
        /** Constructs the readback object at the native allocator's storage address. */
        static void* Construct(void* function, void* storage);
        /** Destroys one successfully constructed readback through its resolved native destructor. */
        static void Destroy(void* function, void* readback);
        /** Invokes the resolved copy operation with the existing source and extent values. */
        static void Copy(void* function, void* readback, void* commandList, void* texture,
            std::int32_t sourceX, std::int32_t sourceY, std::int32_t sourceZ,
            std::uint32_t mipIndex, std::int32_t width, std::int32_t height, std::int32_t depth);
        /** Maps the readback buffer and returns its reported pitch and height. */
        static void* Lock(void* function, void* readback, std::int32_t& pitchPixels,
            std::int32_t* bufferHeight);
        /** Unmaps one previously mapped readback buffer. */
        static void Unlock(void* function, void* readback);
        /** Invokes the native transition operation over the existing transition array. */
        static void Transition(void* function, void* commandList, const void* transitionInfo,
            std::int32_t transitionCount);
        /** Performs the existing synchronous retirement flush with the caller's established arguments. */
        static bool Flush(void* function, void* commandList, std::int32_t flushArgument,
            std::int32_t submitFlagsArgument);
        /** Submits the existing library callback through the native render-command queue. */
        static void Submit(void* function, void* commandPipe, const wchar_t* name,
            std::uint32_t& commandSpec, std::shared_ptr<void> owner,
            MiniMapLib::Services::Map::Terrain::Native::TerrainReadbackAccess::RenderCommand command);

    private:
        /** This adapter groups stateless native invocations and has no instances. */
        StarRuptureTerrainReadbackBindings() = delete;
    };
}
#endif
