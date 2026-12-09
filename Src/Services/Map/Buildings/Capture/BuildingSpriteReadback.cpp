// Implements nonblocking GPU readback with typed RHI ownership and packed CPU rows.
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

#include "BuildingSpriteReadback.h"

#include "Native/NativeApi.h"
#include "Native/RHITextureAcquisition.h"
#include <MiniMapLib/Services/Map/Native/RHITextureAcquisition.h>
#include <MiniMapLib/Services/Map/Native/ReadbackFenceAccessor.h>

#include <RHIResources.h>
#include <RHITransition.h>
#include "Generated/Unreal/RHIGPUReadbackCompat.h"

#include <atomic>
#include <cstring>

namespace Services::Map::Buildings::Capture
{
	/** Owns callback readback state while borrowing the target resource until RHI acquisition.
	 * The renderer keeps the target rooted and unreinitialized through callback retirement.
	 */
	struct BuildingSpriteReadback::State final
	{
		std::atomic<Status> Current{Status::Pending};
		std::atomic<bool> CommandOutstanding{false};
		/** Tracks entry into native transitions separately from normal completion of copy submission. */
		enum class CopySubmission : std::uint8_t
		{
			NotAttempted,
			Attempted,
			Submitted
		};
		std::atomic<CopySubmission> Submission{CopySubmission::NotAttempted};
		std::atomic<bool> CallbackRetired{true};
		std::atomic<bool> ResourcesRetired{false};
		std::atomic<bool> Discard{false};
		std::atomic<bool> WaitForGpuCompletion{false};
		std::atomic<bool> GpuCompletionAcknowledged{false};
		void* RenderTargetResource = nullptr;
		FTextureRHIRef Texture;
		FRHIGPUTextureReadback* Readback = nullptr;
		std::vector<std::uint16_t> PackedPixels;
		std::uint32_t CommandSpec = 0;
	};

	/** Validates and snapshots the immutable native GPU count before BM-07 RHI work. */
	bool BuildingSpriteReadback::InitializeNativeCapture()
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->texture.explicitGpuCount)
		{
			return false;
		}
		const std::uint32_t gpuCount = *nativeApi->texture.explicitGpuCount;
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

	/** Gets the borrowed resource on the game thread while the renderer retains the target. */
	bool BuildingSpriteReadback::Start(SDK::UTextureRenderTarget2D* renderTarget, bool discardOnly)
	{
		if (state_ || !renderTarget)
		{
			return false;
		}
		gpuCompletionAcknowledged_ = false;
		void* renderTargetResource =
			MiniMapBuildingMapNative::RHITextureAcquisition::GetRenderTargetResourceOnGameThread(renderTarget);
		if (!renderTargetResource || !InitializeNativeCapture())
		{
			return false;
		}
		try
		{
			state_ = std::make_shared<State>();
			state_->RenderTargetResource = renderTargetResource;
			state_->Discard.store(discardOnly, std::memory_order_relaxed);
			if (!discardOnly)
			{
				state_->PackedPixels.reserve(256u * 256u * 4u);
			}
		}
		catch (...)
		{
			state_.reset();
			return false;
		}
		return true;
	}

	/** Submits one render callback that copies, polls, maps, packs, and retires the GPU data. */
	BuildingSpriteReadback::Status BuildingSpriteReadback::Advance()
	{
		if (!state_)
		{
			return Status::Idle;
		}
		if (state_->Current.load(std::memory_order_acquire) != Status::Pending)
		{
			return state_->Current.load(std::memory_order_acquire);
		}
		if (state_.use_count() != 1)
		{
			return Status::Pending;
		}
		bool expected = false;
		if (!state_->CommandOutstanding.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
		{
			return Status::Pending;
		}
		state_->CallbackRetired.store(false, std::memory_order_release);
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->texture.submitRenderCommand || !nativeApi->texture.readbackConstruct ||
			!nativeApi->texture.readbackDestroy || !nativeApi->texture.readbackCopy ||
			!nativeApi->texture.readbackLock || !nativeApi->texture.readbackUnlock ||
			!nativeApi->texture.transitionResources ||
			!nativeApi->asset.memoryMalloc ||
			!nativeApi->texture.memoryFree)
		{
			state_->RenderTargetResource = nullptr;
			state_->CommandOutstanding.store(false, std::memory_order_release);
			state_->CallbackRetired.store(true, std::memory_order_release);
			state_->ResourcesRetired.store(true, std::memory_order_release);
			state_->Current.store(Status::Failed, std::memory_order_release);
			return Status::Failed;
		}
		const std::shared_ptr<State> callbackState = state_;
		try
		{
			nativeApi->texture.submitRenderCommand(
				nativeApi->texture.renderCommandPipe,
				L"BuildingMapReadback",
				state_->CommandSpec,
				TStatId{},
				TUniqueFunction<void(FRHICommandListImmediate&)>([callbackState](FRHICommandListImmediate& commandList)
				{
					ExecuteReadbackCommand(callbackState, commandList);
				}));
		}
		catch (...)
		{
			// Acceptance is uncertain, so keep the outstanding state and every native owner.
			return Status::Failed;
		}
		return Status::Pending;
	}

	/** Runs the initial copy or one later completion poll on the render thread. */
	void BuildingSpriteReadback::ExecuteReadbackCommand(
		const std::shared_ptr<BuildingSpriteReadback::State>& state,
		FRHICommandListImmediate& commandList)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi)
		{
			state->Current.store(Status::Failed, std::memory_order_release);
			RetireCallback(state);
			return;
		}
		try
		{
			if (state->WaitForGpuCompletion.load(std::memory_order_acquire))
			{
				ExecuteSynchronousRetirement(state, commandList);
			}
			else if (state->Submission.load(std::memory_order_acquire) == State::CopySubmission::NotAttempted)
			{
				SubmitTextureCopy(state, commandList);
			}
			else if (state->Submission.load(std::memory_order_acquire) == State::CopySubmission::Submitted &&
				state->Readback)
			{
				if (!GetReadbackFence(state->Readback))
				{
					// An absent fence cannot prove copy completion; retain both native owners in failed state.
					state->Current.store(Status::Failed, std::memory_order_release);
				}
				else if (HasCompletedGpuCopy(state->Readback))
				{
					state->GpuCompletionAcknowledged.store(true, std::memory_order_release);
					if (state->Discard.load(std::memory_order_acquire))
					{
						RetireReadbackObjects(state);
						state->ResourcesRetired.store(true, std::memory_order_release);
						state->Current.store(Status::Failed, std::memory_order_release);
					}
					else
					{
						PollAndCopyPixels(state);
					}
				}
			}
		}
		catch (...)
		{
			state->Current.store(Status::Failed, std::memory_order_release);
		}
		RetireCallback(state);
	}

	/** Submits a drain-only copy if needed, waits for its real GPU fence, and releases without mapping. */
	void BuildingSpriteReadback::ExecuteSynchronousRetirement(
		const std::shared_ptr<State>& state,
		FRHICommandListImmediate& commandList)
	{
		state->Discard.store(true, std::memory_order_release);
		if (state->Submission.load(std::memory_order_acquire) == State::CopySubmission::NotAttempted)
		{
			SubmitTextureCopy(state, commandList);
		}
		if (state->Submission.load(std::memory_order_acquire) != State::CopySubmission::Submitted)
		{
			return;
		}
		if (!WaitForGpuCopy(state, commandList))
		{
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		state->GpuCompletionAcknowledged.store(true, std::memory_order_release);
		RetireReadbackObjects(state);
		state->ResourcesRetired.store(true, std::memory_order_release);
		state->Current.store(Status::Failed, std::memory_order_release);
	}

	/** Acquires the handed-off resource's typed RHI reference and issues its fenced copy. */
	void BuildingSpriteReadback::SubmitTextureCopy(
		const std::shared_ptr<State>& state,
		FRHICommandListImmediate& commandList)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (!Services::Map::Native::RHITextureAcquisition::Acquire(
			state->RenderTargetResource, state->Texture))
		{
			state->RenderTargetResource = nullptr;
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		state->RenderTargetResource = nullptr;
		FRHITexture* texture = state->Texture.GetReference();
		if (!IsCaptureTextureValid(texture))
		{
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		void* storage = nativeApi->asset.memoryMalloc(sizeof(FRHIGPUTextureReadback), alignof(FRHIGPUTextureReadback));
		if (!storage)
		{
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		state->Readback = nativeApi->texture.readbackConstruct(
			static_cast<FRHIGPUTextureReadback*>(storage), FName{});
		if (!state->Readback)
		{
			nativeApi->texture.memoryFree(storage);
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		SubmitCopyWithTransitions(state, commandList, texture);
		state->Submission.store(State::CopySubmission::Submitted, std::memory_order_release);
	}

	/** Validates the acquired float render target against the fixed 256-square capture contract. */
	bool BuildingSpriteReadback::IsCaptureTextureValid(const FRHITexture* texture)
	{
		if (texture == nullptr)
		{
			return false;
		}
		const FRHITextureDesc& description = texture->GetDesc();
		return description.Format == PF_FloatRGBA && description.NumSamples == 1 &&
			description.Extent.X == 256 && description.Extent.Y == 256;
	}

	/** Applies the demonstrated shader-resource/copy-source transitions around the GPU copy. */
	void BuildingSpriteReadback::SubmitCopyWithTransitions(
		const std::shared_ptr<State>& state,
		FRHICommandListImmediate& commandList,
		FRHITexture* texture)
	{
		const auto* nativeApi = MiniMapNative::Get();
		const FRHITransitionInfo before(texture, ERHIAccess::SRVMask, ERHIAccess::CopySrc);
		// A transition or copy may have been recorded even if the native call fails to return normally.
		state->Submission.store(State::CopySubmission::Attempted, std::memory_order_release);
		// PDB evidence records Immediate-to-CommandList at +0; UE 5.6.1 declares the public nonvirtual base chain through ComputeCommandList.
		nativeApi->texture.transitionResources(
			reinterpret_cast<FRHIComputeCommandList*>(&commandList), MakeArrayView(&before, 1), ERHITransitionCreateFlags::None);
		nativeApi->texture.readbackCopy(
			state->Readback, reinterpret_cast<FRHICommandList&>(commandList), texture,
			FIntVector(0, 0, 0), 0, FIntVector(256, 256, 1));
		const FRHITransitionInfo after(texture, ERHIAccess::CopySrc, ERHIAccess::SRVMask);
		nativeApi->texture.transitionResources(
			reinterpret_cast<FRHIComputeCommandList*>(&commandList), MakeArrayView(&after, 1), ERHITransitionCreateFlags::None);
	}

	/** Reads the protected fence through the member pointer declared by ReadbackFenceAccessor. */
	FRHIGPUFence* BuildingSpriteReadback::GetReadbackFence(FRHIGPUTextureReadback* readback)
	{
		if (!readback)
		{
			return nullptr;
		}
		FRHIGPUMemoryReadback& memoryReadback = *readback;
		return Services::Map::Native::ReadbackFenceAccessor::GetFenceReference(memoryReadback).GetReference();
	}

	/** Requires an existing native fence, then delegates pending-write and poll checks to UE IsReady(). */
	bool BuildingSpriteReadback::HasCompletedGpuCopy(FRHIGPUTextureReadback* readback)
	{
		return GetReadbackFence(readback) != nullptr && readback->IsReady();
	}

	/** Dispatches recorded RHI copy commands, waits on UE's GPU fence, then verifies IsReady(). */
	bool BuildingSpriteReadback::WaitForGpuCopy(
		const std::shared_ptr<State>& state,
		FRHICommandListImmediate& commandList)
	{
		if (!state->Readback || !GetReadbackFence(state->Readback))
		{
			return false;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->texture.immediateFlush)
		{
			return false;
		}
		nativeApi->texture.immediateFlush(
			&commandList,
			MiniMapNative::TextureApi::FlushRhiThreadArgument,
			MiniMapNative::TextureApi::NoSubmitFlagsArgument);
		state->Readback->Wait(commandList, state->Readback->GetLastCopyGPUMask());
		return state->Readback->IsReady();
	}

	/** Locks completed staging data, validates row geometry, copies pixels, and unmaps before retirement. */
	void BuildingSpriteReadback::PollAndCopyPixels(const std::shared_ptr<State>& state)
	{
		const auto* nativeApi = MiniMapNative::Get();
		int32_t rowPitchPixels = 0;
		int32_t bufferHeight = 0;
		const auto* mapped = static_cast<const std::uint8_t*>(
			nativeApi->texture.readbackLock(state->Readback, rowPitchPixels, &bufferHeight));
		if (!mapped)
		{
			// IsReady proved GPU copy completion; a null Lock result established that no mapping was acquired.
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		if (!CopyPackedRows(state, mapped, rowPitchPixels, bufferHeight))
		{
			nativeApi->texture.readbackUnlock(state->Readback);
			RetireReadbackObjects(state);
			state->ResourcesRetired.store(true, std::memory_order_release);
			state->Current.store(Status::Failed, std::memory_order_release);
			return;
		}
		nativeApi->texture.readbackUnlock(state->Readback);
		CompleteReadback(state);
	}

	/** Copies only the validated image rectangle from pitch-aware mapped storage. */
	bool BuildingSpriteReadback::CopyPackedRows(
		const std::shared_ptr<State>& state,
		const std::uint8_t* mapped,
		std::int32_t rowPitchPixels,
		std::int32_t bufferHeight)
	{
		if (rowPitchPixels < 256 || bufferHeight < 256 || rowPitchPixels > 16384 || bufferHeight > 16384)
		{
			return false;
		}
		try
		{
			state->PackedPixels.resize(256u * 256u * 4u);
		}
		catch (...)
		{
			return false;
		}
		for (std::size_t row = 0; row < 256; ++row)
		{
			std::memcpy(
				state->PackedPixels.data() + row * 256u * 4u,
				mapped + row * std::size_t(rowPitchPixels) * 8u,
				256u * 8u);
		}
		return true;
	}

	/** Retires completed GPU objects after unlock and publishes packed pixels to the game thread. */
	void BuildingSpriteReadback::CompleteReadback(const std::shared_ptr<State>& state)
	{
		RetireReadbackObjects(state);
		state->ResourcesRetired.store(true, std::memory_order_release);
		state->Current.store(Status::Complete, std::memory_order_release);
	}

	/** Destroys a mapped or completed readback and releases its retained RHI texture on the render thread. */
	void BuildingSpriteReadback::RetireReadbackObjects(const std::shared_ptr<State>& state)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (state->Readback)
		{
			void* storage = state->Readback;
			nativeApi->texture.readbackDestroy(state->Readback);
			nativeApi->texture.memoryFree(storage);
			state->Readback = nullptr;
		}
		state->Texture.SafeRelease();
	}

	/** Publishes callback completion after all callback reads and writes have ended. */
	void BuildingSpriteReadback::RetireCallback(const std::shared_ptr<State>& state)
	{
		state->CommandOutstanding.store(false, std::memory_order_release);
		state->CallbackRetired.store(true, std::memory_order_release);
	}

	/** Returns the owned packed samples only after the callback release-publishes completion. */
	const std::vector<std::uint16_t>& BuildingSpriteReadback::Pixels() const noexcept
	{
		static const std::vector<std::uint16_t> empty;
		return state_ ? state_->PackedPixels : empty;
	}

	/** Marks existing native readback work discard-only without changing callback progress. */
	void BuildingSpriteReadback::RequestDiscard() noexcept
	{
		if (state_)
		{
			state_->Discard.store(true, std::memory_order_release);
		}
	}

	/** Requests the callback to finish at the actual GPU fence without mapping its pixels. */
	void BuildingSpriteReadback::RequestSynchronousRetirement() noexcept
	{
		RequestDiscard();
		if (state_)
		{
			state_->WaitForGpuCompletion.store(true, std::memory_order_release);
		}
	}

	/** Reports native retirement only after callback destruction and GPU object release. */
	bool BuildingSpriteReadback::IsRetired() const noexcept
	{
		return !state_ || (state_->ResourcesRetired.load(std::memory_order_acquire) &&
			state_->CallbackRetired.load(std::memory_order_acquire) &&
			!state_->CommandOutstanding.load(std::memory_order_acquire) && state_.use_count() == 1);
	}

	/** Checks both callback-body state and destruction of the callable retaining its shared state. */
	bool BuildingSpriteReadback::HasPendingCallbackOwner() const noexcept
	{
		return state_ && (state_->CommandOutstanding.load(std::memory_order_acquire) ||
			state_.use_count() != 1);
	}

	/** Preserves GPU completion evidence after the callback state is released. */
	bool BuildingSpriteReadback::HasGpuCompletionAcknowledgement() const noexcept
	{
		return gpuCompletionAcknowledged_ || (state_ &&
			state_->GpuCompletionAcknowledged.load(std::memory_order_acquire));
	}

	/** Clears only the game-thread receipt after the preceding readback state has been reset. */
	void BuildingSpriteReadback::ClearGpuCompletionAcknowledgement() noexcept
	{
		gpuCompletionAcknowledged_ = false;
	}

	/** Requires a retired failed job and positive evidence that no RHI submission was attempted. */
	bool BuildingSpriteReadback::CanRetryBeforeSubmission() const noexcept
	{
		return state_ && IsRetired() &&
			state_->Current.load(std::memory_order_acquire) == Status::Failed &&
			state_->Submission.load(std::memory_order_acquire) == State::CopySubmission::NotAttempted;
	}

	/** Drops the completed per-pass job only after all native resource ownership is retired. */
	bool BuildingSpriteReadback::Reset() noexcept
	{
		if (!IsRetired())
		{
			return false;
		}
		if (state_)
		{
			gpuCompletionAcknowledged_ = gpuCompletionAcknowledged_ ||
				state_->GpuCompletionAcknowledged.load(std::memory_order_acquire);
		}
		state_.reset();
		return true;
	}
}

#endif // MODLOADER_CLIENT_BUILD
