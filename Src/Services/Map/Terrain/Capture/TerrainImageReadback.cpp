// Implements pitch-aware RGBA16F GPU acquisition with the existing native Building Map RHI primitives.
// Cancellation drains genuine GPU/callback work; no RHI submission fence substitutes for GPU completion.
#if defined(MODLOADER_CLIENT_BUILD)
#include <Windows.h>
#include <strsafe.h>
#undef Yield
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#define UBT_COMPILED_PLATFORM Windows
#define UBT_COMPILED_TARGET Game
#define PLATFORM_WINDOWS 1
#define PLATFORM_64BITS 1
#define UE_BUILD_SHIPPING 1
#define WITH_EDITOR 0
#define WITH_EDITORONLY_DATA 0
#define WITH_ENGINE 1
#define WITH_COREUOBJECT 1
#define WITH_SERVER_CODE 1
#define WITH_UNREAL_DEVELOPER_TOOLS 0
#define WITH_PLUGIN_SUPPORT 0
#define WITH_PERFCOUNTERS 0
#define IS_MONOLITHIC 1
#define IS_PROGRAM 0
#define STATS 0
#define CORE_API
#define TRACELOG_API
#define RHI_API
#define RENDERCORE_API
#define WITH_MGPU 1
#define WITH_RHI_BREADCRUMBS 0
#include <Templates/Function.h>
#include <Stats/Stats.h>
#include "TerrainImageReadback.h"
#include <MiniMapLib/Services/Map/Terrain/TerrainImage.h>
#include "Native/NativeApi.h"
#include "Native/RHITextureAcquisition.h"
#include "Services/Map/Buildings/Capture/ReadbackFenceAccessor.h"
#include <RHITransition.h>
#include <atomic>
#include <cstring>
#include <exception>
#include <limits>
#include <utility>
#include <Math/Float16.h>

namespace Services::Map::Terrain::Capture
{
    /** Callback-owned RHI references and raw HDR rows; completion never releases ownership early. */
    struct TerrainImageReadback::State final
    {
        std::atomic<Status> Current{Status::Pending};
        std::atomic<bool> Outstanding{false};
        std::atomic<bool> ResourcesRetired{false};
        std::atomic<bool> Discard{false};
        std::atomic<bool> RequireGpuCompletion{false};
        std::atomic<bool> WaitForGpuCompletion{false};
        std::atomic<bool> GpuCompletionAcknowledged{false};
        void* TargetResource = nullptr;
        FTextureRHIRef Texture;
        FRHIGPUTextureReadback* Readback = nullptr;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        std::chrono::steady_clock::time_point ObservedGpuCompletion;
        double ReadbackLockMs = 0.0;
        double RowCopyMs = 0.0;
        double ReadbackUnlockMs = 0.0;
        double NativeRetirementMs = 0.0;
#endif
        bool CopySubmitted = false; // Accessed only by serialized render callbacks.
        std::uint32_t Width = 0;
        std::uint32_t Height = 0;
        bool FloatDepth = false;
        std::uint32_t CommandSpec = 0;
        std::unique_ptr<std::uint16_t[]> Rgba16f;
        std::unique_ptr<float[]> DepthFloat;
        std::size_t ElementCount = 0;
    };

    /** Never abandons native or callable ownership when retirement cannot be acknowledged. */
    TerrainImageReadback::~TerrainImageReadback()
    {
        if (!IsRetired())
            std::terminate();
    }

    /** Matches Building Map's immutable GPU-count initialization used by inline RHI fence operations. */
    bool TerrainImageReadback::InitializeNativeCapture()
    {
        const auto* api = MiniMapNative::Get();
        if (!api || !api->texture.explicitGpuCount)
            return false;
        const auto count = *api->texture.explicitGpuCount;
        if (count == 0 || count > 8)
            return false;
        if (GNumExplicitGPUsForRendering == 0)
            GNumExplicitGPUsForRendering = count;
        return GNumExplicitGPUsForRendering == count;
    }

    /** Requires all allocation/copy/map/retirement operations before admitting asynchronous work. */
    bool TerrainImageReadback::HasNativeBindings()
    {
        const auto* api = MiniMapNative::Get();
        return api && api->texture.submitRenderCommand && api->texture.readbackConstruct &&
            api->texture.readbackDestroy && api->texture.readbackCopy && api->texture.readbackLock &&
            api->texture.readbackUnlock && api->texture.transitionResources && api->asset.memoryMalloc &&
            api->texture.memoryFree;
    }

    /** Allocates color or full-float depth storage and borrows the unchanged target on the game thread. */
    bool TerrainImageReadback::Start(SDK::UTextureRenderTarget2D* target,
        std::uint32_t width, std::uint32_t height, bool floatDepth, bool drainOnly)
    {
        if (state_ || !target || !TerrainImage::IsValidSourceDimensions(width, height) ||
            !HasNativeBindings() || !InitializeNativeCapture())
            return false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto targetAcquireStart = std::chrono::steady_clock::now();
#endif
        void* resource = MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetResourceOnGameThread(target);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        targetAcquireMs_ = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - targetAcquireStart).count();
#endif
        if (!resource)
            return false;
        auto state = std::make_shared<State>();
        state->Width = width;
        state->Height = height;
        state->FloatDepth = floatDepth;
        state->Discard.store(drainOnly, std::memory_order_relaxed);
        state->RequireGpuCompletion.store(drainOnly, std::memory_order_relaxed);
        if (!drainOnly)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            const auto allocationStart = std::chrono::steady_clock::now();
#endif
            const auto pixelCount = static_cast<std::size_t>(width) * height;
            if (floatDepth)
            {
                state->ElementCount = pixelCount;
                state->DepthFloat = std::make_unique_for_overwrite<float[]>(pixelCount);
            }
            else
            {
                if (pixelCount > (std::numeric_limits<std::size_t>::max)() / 4u)
                    return false;
                state->ElementCount = pixelCount * 4u;
                state->Rgba16f = std::make_unique_for_overwrite<std::uint16_t[]>(state->ElementCount);
            }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            cpuBufferAllocationMs_ = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - allocationStart).count();
#endif
        }
        state->TargetResource = resource;
        state_ = std::move(state);
        return true;
    }

    /** Enqueues one callback and retains all state on an uncertain native submission outcome. */
    TerrainImageReadback::Status TerrainImageReadback::Advance()
    {
        if (!state_)
            return Status::Idle;
        const auto current = state_->Current.load(std::memory_order_acquire);
        if (current != Status::Pending)
            return current;
        // A previous callable must also be destroyed before submitting another callback.
        if (state_.use_count() != 1 || state_->Outstanding.exchange(true, std::memory_order_acq_rel))
            return Status::Pending;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto submissionStart = std::chrono::steady_clock::now();
#endif
        try
        {
            const auto state = state_;
            MiniMapNative::Get()->texture.submitRenderCommand(MiniMapNative::Get()->texture.renderCommandPipe,
                L"TerrainImageReadback", state_->CommandSpec, TStatId{},
                TUniqueFunction<void(FRHICommandListImmediate&)>([state](FRHICommandListImmediate& commandList)
                {
                    Execute(state, commandList);
                }));
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            submissionCallMs_ += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - submissionStart).count();
#endif
        }
        catch (...)
        {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
            submissionCallMs_ += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - submissionStart).count();
#endif
            // The callback may have been accepted: neither retry nor release uncertain native ownership.
            return Status::Failed;
        }
        return Status::Pending;
    }

    /** Handles cancellation before copy, otherwise waits for the real copy fence before releasing resources. */
    void TerrainImageReadback::Execute(const std::shared_ptr<State>& state, FRHICommandListImmediate& commandList)
    {
        try
        {
            if (state->WaitForGpuCompletion.load(std::memory_order_acquire))
                ExecuteSynchronousRetirement(state, commandList);
            else if (!state->CopySubmitted)
            {
                if (state->Discard.load(std::memory_order_acquire) &&
                    !state->RequireGpuCompletion.load(std::memory_order_acquire))
                    Finish(state, Status::Failed);
                else
                    SubmitCopy(state, commandList);
            }
            else
            {
                auto& memory = static_cast<FRHIGPUMemoryReadback&>(*state->Readback);
                const auto& fence = Services::Map::Buildings::Capture::ReadbackFenceAccessor::GetFenceReference(memory);
                if (!fence)
                    state->Current.store(Status::Failed, std::memory_order_release);
                else if (state->Readback->IsReady())
                {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
                    state->ObservedGpuCompletion = std::chrono::steady_clock::now();
#endif
                    state->GpuCompletionAcknowledged.store(true, std::memory_order_release);
                    if (state->Discard.load(std::memory_order_acquire))
                        Finish(state, Status::Failed);
                    else
                        CopyCompletedPixels(state);
                }
            }
        }
        catch (...)
        {
            // Completion/unmapping may be uncertain; preserve native owners and report failure.
            state->Current.store(Status::Failed, std::memory_order_release);
        }
        state->Outstanding.store(false, std::memory_order_release);
    }

    /** Submits a drain-only copy if needed, waits for its GPU fence, and releases it without mapping pixels. */
    void TerrainImageReadback::ExecuteSynchronousRetirement(const std::shared_ptr<State>& state,
        FRHICommandListImmediate& commandList)
    {
        if (!state->CopySubmitted)
            SubmitCopy(state, commandList);
        if (!state->CopySubmitted)
            return;
        if (WaitForGpuCopy(state, commandList))
            Finish(state, Status::Failed);
        else
            state->Current.store(Status::Failed, std::memory_order_release);
    }

    /** Dispatches recorded RHI copy commands, waits on the GPU fence, then verifies IsReady(). */
    bool TerrainImageReadback::WaitForGpuCopy(const std::shared_ptr<State>& state,
        FRHICommandListImmediate& commandList)
    {
        if (state->GpuCompletionAcknowledged.load(std::memory_order_acquire))
            return true;
        if (!state->Readback)
            return false;
        auto& memory = static_cast<FRHIGPUMemoryReadback&>(*state->Readback);
        const auto& fence = Services::Map::Buildings::Capture::ReadbackFenceAccessor::GetFenceReference(memory);
        if (!fence)
            return false;
        const auto* nativeApi = MiniMapNative::Get();
        if (!nativeApi || !nativeApi->texture.immediateFlush)
            return false;
        nativeApi->texture.immediateFlush(
            &commandList,
            MiniMapNative::TextureApi::FlushRhiThreadArgument,
            MiniMapNative::TextureApi::NoSubmitFlagsArgument);
        state->Readback->Wait(commandList, state->Readback->GetLastCopyGPUMask());
        if (!state->Readback->IsReady())
            return false;
        state->GpuCompletionAcknowledged.store(true, std::memory_order_release);
        return true;
    }

    /** Validates the requested native pixel format before allocating GPU staging storage. */
    void TerrainImageReadback::SubmitCopy(const std::shared_ptr<State>& state, FRHICommandListImmediate& commandList)
    {
        const auto* api = MiniMapNative::Get();
        if (!MiniMapBuildingMapNative::RHITextureAcquisition::Acquire(state->TargetResource, state->Texture))
        {
            Finish(state, Status::Failed);
            return;
        }
        state->TargetResource = nullptr;
        const auto& description = state->Texture->GetDesc();
        const EPixelFormat expectedFormat = state->FloatDepth ? PF_R32_FLOAT : PF_FloatRGBA;
        if (description.Format != expectedFormat || description.NumSamples != 1 ||
            description.Extent.X != static_cast<int32>(state->Width) ||
            description.Extent.Y != static_cast<int32>(state->Height))
        {
            Finish(state, Status::Failed);
            return;
        }
        void* storage = api->asset.memoryMalloc(sizeof(FRHIGPUTextureReadback), alignof(FRHIGPUTextureReadback));
        if (!storage)
        {
            Finish(state, Status::Failed);
            return;
        }
        state->Readback = api->texture.readbackConstruct(static_cast<FRHIGPUTextureReadback*>(storage), FName{});
        if (!state->Readback)
        {
            api->texture.memoryFree(storage);
            Finish(state, Status::Failed);
            return;
        }
        CopyWithTransitions(state, commandList);
        state->CopySubmitted = true;
    }

    /** Reuses the proven native transitions and copy binding with this image's complete extent. */
    void TerrainImageReadback::CopyWithTransitions(const std::shared_ptr<State>& state,
        FRHICommandListImmediate& commandList)
    {
        const auto* api = MiniMapNative::Get();
        auto* texture = state->Texture.GetReference();
        const FRHITransitionInfo before(texture, ERHIAccess::SRVMask, ERHIAccess::CopySrc);
        api->texture.transitionResources(reinterpret_cast<FRHIComputeCommandList*>(&commandList),
            MakeArrayView(&before, 1), ERHITransitionCreateFlags::None);
        api->texture.readbackCopy(state->Readback, reinterpret_cast<FRHICommandList&>(commandList), texture,
            FIntVector(0, 0, 0), 0, FIntVector(state->Width, state->Height, 1));
        const FRHITransitionInfo after(texture, ERHIAccess::CopySrc, ERHIAccess::SRVMask);
        api->texture.transitionResources(reinterpret_cast<FRHIComputeCommandList*>(&commandList),
            MakeArrayView(&after, 1), ERHITransitionCreateFlags::None);
    }

    /** Locks only a GPU-completed copy and performs pitched row memcpy while staging is mapped. */
    void TerrainImageReadback::CopyCompletedPixels(const std::shared_ptr<State>& state)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        auto callStart = std::chrono::steady_clock::now();
#endif
        const auto* api = MiniMapNative::Get();
        int32 pitch = 0;
        int32 height = 0;
        const auto* mapped = static_cast<const std::uint8_t*>(api->texture.readbackLock(state->Readback, pitch, &height));
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        state->ReadbackLockMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - callStart).count();
#endif
        if (!mapped)
        {
            Finish(state, Status::Failed);
            return;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        callStart = std::chrono::steady_clock::now();
#endif
        const bool copied = CopyRows(state, mapped, pitch, height);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        state->RowCopyMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - callStart).count();
        callStart = std::chrono::steady_clock::now();
#endif
        api->texture.readbackUnlock(state->Readback);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        state->ReadbackUnlockMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - callStart).count();
#endif
        Finish(state, copied ? Status::Complete : Status::Failed);
    }

    /** Copies pitch-aware float depth or RGBA16F rows into tightly packed worker-owned storage. */
    bool TerrainImageReadback::CopyRows(const std::shared_ptr<State>& state, const std::uint8_t* mapped,
        std::int32_t pitchPixels, std::int32_t bufferHeight)
    {
        if (pitchPixels < static_cast<std::int32_t>(state->Width) ||
            bufferHeight < static_cast<std::int32_t>(state->Height) ||
            (state->FloatDepth ? !state->DepthFloat : !state->Rgba16f) ||
            state->ElementCount != static_cast<std::size_t>(state->Width) * state->Height *
                (state->FloatDepth ? 1u : 4u))
            return false;
        const auto bytesPerPixel = state->FloatDepth ? sizeof(float) : 4u * sizeof(std::uint16_t);
        const auto pitchBytes = static_cast<std::size_t>(pitchPixels) * bytesPerPixel;
        if (pitchBytes > (std::numeric_limits<std::size_t>::max)() / state->Height)
            return false;
        for (std::size_t row = 0; row < state->Height; ++row)
        {
            const auto* source = mapped + row * pitchBytes;
            if (state->FloatDepth)
            {
                std::memcpy(state->DepthFloat.get() + row * state->Width, source,
                    static_cast<std::size_t>(state->Width) * sizeof(float));
            }
            else
            {
                auto* destination = state->Rgba16f.get() + row * state->Width * 4u;
                std::memcpy(destination, source,
                    static_cast<std::size_t>(state->Width) * 4u * sizeof(std::uint16_t));
            }
        }
        return true;
    }

    /** Called only before a copy or after genuine GPU completion and unmapping, on the render thread. */
    void TerrainImageReadback::Finish(const std::shared_ptr<State>& state, Status result)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const auto retirementStart = std::chrono::steady_clock::now();
#endif
        const auto* api = MiniMapNative::Get();
        if (state->Readback)
        {
            api->texture.readbackDestroy(state->Readback);
            api->texture.memoryFree(state->Readback);
            state->Readback = nullptr;
        }
        state->Texture.SafeRelease();
        state->TargetResource = nullptr;
        state->ResourcesRetired.store(true, std::memory_order_release);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        state->NativeRetirementMs = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - retirementStart).count();
#endif
        state->Current.store(result, std::memory_order_release);
    }

    /** Signals cancellation without releasing native ownership or stopping completion polls. */
    void TerrainImageReadback::Cancel() noexcept
    {
        if (state_)
            state_->Discard.store(true, std::memory_order_release);
    }

    /** Requests actual GPU-copy completion before readback native owners can be released. */
    void TerrainImageReadback::RequestSynchronousRetirement() noexcept
    {
        RequestGpuCompletionRetirement();
        if (state_)
            state_->WaitForGpuCompletion.store(true, std::memory_order_release);
    }

    /** Keeps cancellation from treating a pre-copy resource release as GPU completion. */
    void TerrainImageReadback::RequestGpuCompletionRetirement() noexcept
    {
        if (!state_)
            return;
        state_->Discard.store(true, std::memory_order_release);
        state_->RequireGpuCompletion.store(true, std::memory_order_release);
    }

    /** Returns positive copy completion evidence, including evidence preserved across Reset. */
    bool TerrainImageReadback::HasGpuCompletionAcknowledgement() const noexcept
    {
        return gpuCompletionAcknowledged_ || (state_ &&
            state_->GpuCompletionAcknowledged.load(std::memory_order_acquire));
    }

    /** Includes callable destruction: callback-local completion flags alone do not establish this boundary. */
    bool TerrainImageReadback::IsRetired() const noexcept
    {
        return !state_ || (state_->ResourcesRetired.load(std::memory_order_acquire) &&
            !state_->Outstanding.load(std::memory_order_acquire) && state_.use_count() == 1);
    }

    /** Detects callback copies that remain alive after an ordered render-fence acknowledgement. */
    bool TerrainImageReadback::HasPendingCallbackOwner() const noexcept
    {
        return state_ && (state_->Outstanding.load(std::memory_order_acquire) || state_.use_count() != 1);
    }

    /** Returns the current immutable observation of asynchronous readback state. */
    TerrainImageReadback::Status TerrainImageReadback::GetStatus() const noexcept
    {
        return state_ ? state_->Current.load(std::memory_order_acquire) : Status::Idle;
    }

    /** Moves packed RGBA16F storage only after completion and native retirement are both acknowledged. */
    std::unique_ptr<std::uint16_t[]> TerrainImageReadback::TakePixels(std::size_t& elementCount) noexcept
    {
        elementCount = 0;
        if (!state_ || !IsRetired() || state_->Current.load(std::memory_order_acquire) != Status::Complete)
            return nullptr;
        elementCount = std::exchange(state_->ElementCount, 0);
        return std::move(state_->Rgba16f);
    }

    /** Transfers native float device depth only after completion and retirement are acknowledged. */
    std::unique_ptr<float[]> TerrainImageReadback::TakeDepthPixels(std::size_t& pixelCount) noexcept
    {
        pixelCount = 0;
        if (!state_ || !IsRetired() || state_->Current.load(std::memory_order_acquire) != Status::Complete ||
            !state_->FloatDepth)
            return nullptr;
        pixelCount = std::exchange(state_->ElementCount, 0);
        return std::move(state_->DepthFloat);
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Returns the timestamp of the successful GPU poll after the caller observes Complete and IsRetired. */
    std::chrono::steady_clock::time_point TerrainImageReadback::GetObservedGpuCompletion() const noexcept
    {
        return state_->ObservedGpuCompletion;
    }

    /** Reads callback-owned lock time after the result's release/acquire publication. */
    double TerrainImageReadback::GetReadbackLockMs() const noexcept
    {
        if (!state_)
            return 0.0;
        static_cast<void>(state_->Current.load(std::memory_order_acquire));
        return state_->ReadbackLockMs;
    }

    /** Reads callback-owned row-copy time after the result's release/acquire publication. */
    double TerrainImageReadback::GetRowCopyMs() const noexcept
    {
        if (!state_)
            return 0.0;
        static_cast<void>(state_->Current.load(std::memory_order_acquire));
        return state_->RowCopyMs;
    }

    /** Reads callback-owned unlock time after the result's release/acquire publication. */
    double TerrainImageReadback::GetReadbackUnlockMs() const noexcept
    {
        if (!state_)
            return 0.0;
        static_cast<void>(state_->Current.load(std::memory_order_acquire));
        return state_->ReadbackUnlockMs;
    }

    /** Reads callback-owned native release time after the result's release/acquire publication. */
    double TerrainImageReadback::GetNativeRetirementMs() const noexcept
    {
        if (!state_)
            return 0.0;
        static_cast<void>(state_->Current.load(std::memory_order_acquire));
        return state_->NativeRetirementMs;
    }
#endif

    /** Drops retired storage and optionally preserves this submission's completion acknowledgement. */
    bool TerrainImageReadback::Reset(bool preserveGpuCompletionAcknowledgement) noexcept
    {
        if (!IsRetired())
            return false;
        if (preserveGpuCompletionAcknowledgement && state_ &&
            state_->GpuCompletionAcknowledged.load(std::memory_order_acquire))
            gpuCompletionAcknowledged_ = true;
        else if (!preserveGpuCompletionAcknowledgement)
            gpuCompletionAcknowledged_ = false;
        state_.reset();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        submissionCallMs_ = 0.0;
        targetAcquireMs_ = 0.0;
        cpuBufferAllocationMs_ = 0.0;
#endif
        return true;
    }
}
#endif
