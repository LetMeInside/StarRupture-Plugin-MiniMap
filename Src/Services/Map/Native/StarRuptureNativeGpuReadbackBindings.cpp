// Supplies StarRupture native GPU facts to MiniMapLib's reusable external readback producer.
#if defined(MODLOADER_CLIENT_BUILD)
#include <Unreal/Compatibility/ReadbackUEConfiguration.h>

#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0

#include <Unreal/GpuReadback/UnrealGpuReadbackAdapter.h>
#include "StarRuptureNativeGpuReadbackBindings.h"
#include "Native/NativeApi.h"
#include "Services/Log.h"

extern std::uint32_t GNumExplicitGPUsForRendering;

static MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::ExternalBindingFacts
    externalBindingFacts{};

namespace MiniMapNative::Host
{
    /** Creates the callback table from admitted addresses while keeping facts in stable host storage. */
    MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings
        StarRuptureNativeGpuReadbackBindings::Create(void* context)
    {
        MiniMapLib::Services::Map::Native::NativeGpuReadbackBindings bindings{};
        if (context == nullptr || !IsReadbackAvailable(context))
        {
            return bindings;
        }

        const auto* api = static_cast<const MiniMapNative::NativeApi*>(context);
        externalBindingFacts.HostContext = context;
        externalBindingFacts.IsAvailable = &IsReadbackAvailable;
        externalBindingFacts.InitializeNativeCapture = &InitializeNativeCapture;
        externalBindingFacts.Allocate = api->asset.memoryMalloc;
        externalBindingFacts.Free = api->texture.memoryFree;
        externalBindingFacts.ConstructReadback = api->texture.readbackConstruct;
        externalBindingFacts.DestroyReadback = api->texture.readbackDestroy;
        externalBindingFacts.TransitionTexture = api->texture.transitionResources;
        externalBindingFacts.CopyReadback = api->texture.readbackCopy;
        externalBindingFacts.FlushImmediate = api->texture.immediateFlush;
        externalBindingFacts.LockReadback = api->texture.readbackLock;
        externalBindingFacts.UnlockReadback = api->texture.readbackUnlock;
        externalBindingFacts.SubmitRenderCommand = api->texture.submitRenderCommand;
        externalBindingFacts.CommandPipe = api->texture.renderCommandPipe;
        MiniMapLib::Services::Map::Native::UnrealGpuReadbackAdapter::PopulateExternalBindings(
            bindings, externalBindingFacts);
        return bindings;
    }

    /** Checks publication state and each qualified function needed by the producer. */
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

    /** Delegates native capture initialization to the existing host policy. */
    bool StarRuptureNativeGpuReadbackBindings::InitializeNativeCapture(void* context)
    {
        return InitializeGpuCount(context);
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
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap native GPU count validation failed, operation = InitializeGpuCount, observed = %u, expected = 1..8",
                gpuCount);
            return false;
        }

        if (GNumExplicitGPUsForRendering == 0)
        {
            GNumExplicitGPUsForRendering = gpuCount;
            return true;
        }

        if (GNumExplicitGPUsForRendering != gpuCount)
        {
            MiniMapLib::Services::Logf(MiniMapLib::Services::Level::Error,
                "MiniMap native GPU count mismatch, operation = InitializeGpuCount, observed = %u, existing = %u",
                gpuCount, GNumExplicitGPUsForRendering);
            return false;
        }
        return true;
    }
}
#endif
