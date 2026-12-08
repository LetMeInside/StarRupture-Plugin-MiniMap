// Implements capturer lifecycle, persistent world/light ownership, sprite capture and asynchronous retirement.
#if defined(MODLOADER_CLIENT_BUILD)

#include "BuildingSpriteRenderer.h"

#include <MiniMapLib/Services/Map/Buildings/Cache/SpriteProcessing.h>
#include <MiniMapLib/Services/Map/Buildings/Scheduling/SpriteFeedbackQueue.h>
#include <MiniMapLib/Services/Map/Buildings/Scheduling/SpriteRequestQueue.h>
#include <MiniMapLib/Services/Map/Buildings/Capture/CaptureFeedback.h>
#include "Map/RuntimeFieldAccess.h"
#include "Native/NativeApi.h"
#include "Native/ResidentMetadata.h"
#include "Services/Log.h"

#include <Engine_classes.hpp>
#include <Engine_parameters.hpp>
#include <Windows.h>

#include <algorithm>
#include <cstddef>
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <chrono>
#endif
#include <cmath>
#include <limits>
#include <string>
#include <span>
#include <type_traits>
#include <utility>

namespace Services::Map::Buildings::Capture
{
	static CaptureFieldOffsets g_captureFieldOffsets{};

	bool BuildingSpriteRenderer::PublishCaptureFieldOffsets(const CaptureFieldOffsets& offsets) noexcept
	{
		if (!offsets.IsValid)
		{
			return false;
		}
		for (const std::int32_t offset : offsets.Properties)
		{
			if (offset < 0)
			{
				return false;
			}
		}
		for (const CaptureFieldOffsets::ResolvedBitField& field : offsets.BitFields)
		{
			if (field.Offset < 0 || field.Mask == 0 || (field.Mask & (field.Mask - 1)) != 0)
			{
				return false;
			}
		}
		g_captureFieldOffsets = offsets;
		return true;
	}

	void BuildingSpriteRenderer::ResetCaptureFieldOffsets() noexcept
	{
		g_captureFieldOffsets = {};
	}

	static_assert(sizeof(void*) == 0x08);
	static_assert(sizeof(decltype(SDK::UActorComponent::PrimaryComponentTick)) == 0x30);
	static_assert(sizeof(decltype(SDK::UActorComponent::bReplicates)) == 0x01);
	static_assert(sizeof(decltype(SDK::UActorComponent::bAutoActivate)) == 0x01);
	static_assert(sizeof(decltype(SDK::UActorComponent::bCanEverAffectNavigation)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneComponent::Mobility)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::EComponentMobility>, uint8_t>);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::Intensity)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::ULightComponentBase::LightColor)) == 0x04);
	static_assert(std::is_same_v<decltype(SDK::ULightComponentBase::LightColor), SDK::FColor>);
	static_assert(sizeof(SDK::FColor) == 0x04);
	static_assert(alignof(SDK::FColor) == 0x04);
	static_assert(offsetof(SDK::FColor, B) == 0x00);
	static_assert(offsetof(SDK::FColor, G) == 0x01);
	static_assert(offsetof(SDK::FColor, R) == 0x02);
	static_assert(offsetof(SDK::FColor, A) == 0x03);
	static_assert(sizeof(decltype(SDK::FColor::B)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::G)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::R)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::FColor::A)) == sizeof(uint8_t));
	static_assert(sizeof(decltype(SDK::ULightComponent::bUseTemperature)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::bAffectsWorld)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastStaticShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::CastDynamicShadows)) == 0x01);
	static_assert(sizeof(decltype(SDK::ULightComponentBase::bAffectTranslucentLighting)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::ForwardShadingPriority)) == sizeof(int32_t));
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::LightSourceAngle)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bAtmosphereSunLight)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bPerPixelAtmosphereTransmittance)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastShadowsOnClouds)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastShadowsOnAtmosphere)) == 0x01);
	static_assert(sizeof(decltype(SDK::UDirectionalLightComponent::bCastCloudShadows)) == 0x01);
	static_assert(sizeof(SDK::FTickFunction) == 0x28);
	static_assert(alignof(SDK::FTickFunction) == 0x08);
	static_assert(sizeof(SDK::FActorComponentTickFunction) == 0x30);
	static_assert(alignof(SDK::FActorComponentTickFunction) == 0x08);
	static_assert(sizeof(decltype(SDK::FTickFunction::bCanEverTick)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::PrimitiveRenderMode)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::CaptureSource)) == 0x01);
	static_assert(std::is_same_v<
		std::underlying_type_t<SDK::ESceneCapturePrimitiveRenderMode>, uint8_t>);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ESceneCaptureSource>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bCaptureEveryFrame)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bCaptureOnMovement)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bAlwaysPersistRenderingState)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent::bUseRayTracingIfEnabled)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::ProjectionType)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ECameraProjectionMode>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::OrthoWidth)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bAutoCalculateOrthoPlanes)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUpdateOrthoPlanes)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUseCameraHeightAsViewTarget)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::TextureTarget)) == sizeof(void*));
	static_assert(std::is_same_v<
		decltype(SDK::USceneCaptureComponent2D::TextureTarget), SDK::UTextureRenderTarget2D*>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::CompositeMode)) == 0x01);
	static_assert(std::is_same_v<std::underlying_type_t<SDK::ESceneCaptureCompositeMode>, uint8_t>);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::PostProcessBlendWeight)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bUseCustomProjectionMatrix)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bEnableOrthographicTiling)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bEnableClipPlane)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bRenderInMainRenderer)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewFamily)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewResolution)) == 0x01);
	static_assert(sizeof(decltype(SDK::USceneCaptureComponent2D::bMainViewCamera)) == 0x01);
	static_assert(sizeof(decltype(
		SDK::USceneCaptureComponent2D::bInheritMainViewCameraPostProcessSettings)) == 0x01);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget::TargetGamma)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::ClearColor)) == 0x10);
	static_assert(std::is_same_v<
		decltype(SDK::UTextureRenderTarget2D::ClearColor), SDK::FLinearColor>);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::bSupportsUAV)) == 0x01);
	static_assert(sizeof(decltype(SDK::UTextureRenderTarget2D::bAutoGenerateMips)) == 0x01);
	static_assert(sizeof(SDK::FLinearColor) == 0x10);
	static_assert(alignof(SDK::FLinearColor) == 0x04);
	static_assert(offsetof(SDK::FLinearColor, R) == 0x00);
	static_assert(offsetof(SDK::FLinearColor, G) == 0x04);
	static_assert(offsetof(SDK::FLinearColor, B) == 0x08);
	static_assert(offsetof(SDK::FLinearColor, A) == 0x0C);
	static_assert(sizeof(decltype(SDK::FLinearColor::R)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::G)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::B)) == sizeof(float));
	static_assert(sizeof(decltype(SDK::FLinearColor::A)) == sizeof(float));
	static_assert(sizeof(SDK::FEngineShowFlagsSetting) == 0x18);
	static_assert(alignof(SDK::FEngineShowFlagsSetting) == 0x08);
	static_assert(offsetof(SDK::FEngineShowFlagsSetting, ShowFlagName) == 0x00);
	static_assert(sizeof(decltype(SDK::FEngineShowFlagsSetting::ShowFlagName)) == 0x10);
	static_assert(offsetof(SDK::FEngineShowFlagsSetting, Enabled) == 0x10);
	static_assert(sizeof(decltype(SDK::FEngineShowFlagsSetting::Enabled)) == 0x01);
	static_assert(sizeof(SDK::TArray<SDK::FEngineShowFlagsSetting>) == 0x10);
	static_assert(alignof(SDK::TArray<SDK::FEngineShowFlagsSetting>) == 0x08);
	static_assert(sizeof(SDK::Params::SceneCaptureComponent_SetShowFlagSettings) == 0x10);
	static_assert(offsetof(SDK::Params::SceneCaptureComponent_SetShowFlagSettings,
		InShowFlagSettings) == 0x00);
	static_assert(sizeof(decltype(
		SDK::Params::SceneCaptureComponent_SetShowFlagSettings::InShowFlagSettings)) == 0x10);

	/** Stores sprite capture density without preparing native resources. */
	BuildingSpriteRenderer::BuildingSpriteRenderer(double spriteCaptureDensityPixelsPerMapUnit)
		: spriteCaptureDensityPixelsPerMapUnit_(spriteCaptureDensityPixelsPerMapUnit)
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		ResetDiagnosticsInterval();
#endif
	}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
	/** Starts one due-interval measurement at the existing method boundary. */
	BuildingSpriteRenderer::DurationScope::DurationScope(
		DiagnosticsSnapshot::Duration& duration) noexcept
		: duration_(duration)
		, started_(std::chrono::steady_clock::now())
	{
	}

	/** Adds elapsed steady-clock time when the measured operation exits. */
	BuildingSpriteRenderer::DurationScope::~DurationScope() noexcept
	{
		const double elapsedMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - started_).count();
		duration_.Add(elapsedMs);
	}

	/** Hands off a due interval while leaving active request lifetime state untouched. */
	bool BuildingSpriteRenderer::TakeDiagnosticsSnapshot(DiagnosticsSnapshot& output) noexcept
	{
		const auto now = std::chrono::steady_clock::now();
		const double intervalMs = std::chrono::duration<double, std::milli>(
			now - diagnosticsIntervalStart_).count();
		if (intervalMs < 10000.0 || !HasDiagnosticsActivity())
		{
			return false;
		}
		diagnostics_.IntervalMs = intervalMs;
		output = diagnostics_;
		ResetDiagnosticsInterval();
		return true;
	}

	/** Counts an actual admission result in the existing enum's declaration order. */
	void BuildingSpriteRenderer::RecordAcceptanceStatus(CaptureResult::Acceptance::Status status) noexcept
	{
		++diagnostics_.AcceptanceStatusCounts[static_cast<std::size_t>(status)];
	}

	/** Counts and measures one existing submission for its actual caller purpose. */
	bool BuildingSpriteRenderer::SubmitCaptureSceneForPurpose(CaptureSubmissionPurpose purpose)
	{
		const std::size_t purposeIndex = static_cast<std::size_t>(purpose);
		++diagnostics_.CaptureSubmissionAttempts[purposeIndex];
		const bool submitted = SubmitCaptureScene();
		if (submitted)
		{
			++diagnostics_.CaptureSubmissionSuccesses[purposeIndex];
		}
		return submitted;
	}

	/** Counts an actual readback status in its HDR or final-color category array. */
	void BuildingSpriteRenderer::RecordReadbackStatus(
		bool hdrPass,
		BuildingSpriteReadback::Status status) noexcept
	{
		if (hdrPass)
		{
			++diagnostics_.HdrReadbackStatusCounts[static_cast<std::size_t>(status)];
			return;
		}
		++diagnostics_.FinalReadbackStatusCounts[static_cast<std::size_t>(status)];
	}

	/** Records terminal evidence only after its accepted feedback value enters the FIFO. */
	void BuildingSpriteRenderer::RecordTerminalFeedback(
		CaptureFeedback::Outcome outcome,
		CaptureResult::Completion::Failure failure) noexcept
	{
		++diagnostics_.TerminalFeedbackOutcomeCounts[static_cast<std::size_t>(outcome)];
		if (outcome == CaptureFeedback::Outcome::Failed)
		{
			++diagnostics_.TerminalFailureCounts[static_cast<std::size_t>(failure)];
		}
		if (activeRequestLifetimeActive_)
		{
			const double lifetimeMs = std::chrono::duration<double, std::milli>(
				std::chrono::steady_clock::now() - activeRequestStartedAt_).count();
			diagnostics_.AcceptedRequestLifetime.Add(lifetimeMs);
		}
		activeRequestStartedAt_ = {};
		activeRequestLifetimeActive_ = false;
	}

	/** Times one existing Start invocation without changing when it is called. */
	bool BuildingSpriteRenderer::StartReadbackForDiagnostics(
		bool hdrPass,
		BuildingSpriteReadback& readback)
	{
		DurationScope durationScope(hdrPass
			? diagnostics_.HdrReadbackStart
			: diagnostics_.FinalReadbackStart);
		return readback.Start(renderTarget_);
	}

	/** Times and categorizes one existing nonblocking Advance invocation. */
	BuildingSpriteReadback::Status BuildingSpriteRenderer::AdvanceReadbackForDiagnostics(
		bool hdrPass,
		BuildingSpriteReadback& readback)
	{
		DurationScope durationScope(hdrPass
			? diagnostics_.HdrReadbackAdvance
			: diagnostics_.FinalReadbackAdvance);
		const BuildingSpriteReadback::Status status = readback.Advance();
		RecordReadbackStatus(hdrPass, status);
		return status;
	}

	/** Clears interval values and starts the next renderer-owned reporting window. */
	void BuildingSpriteRenderer::ResetDiagnosticsInterval() noexcept
	{
		diagnostics_ = {};
		diagnosticsIntervalStart_ = std::chrono::steady_clock::now();
	}

	/** Reports lifecycle progress using scalar state only; it never inspects a UObject. */
	void BuildingSpriteRenderer::ReportLifecycleDiagnostic(const char* event) const noexcept
	{
		auto* logger = MiniMap::Services::TryLog();
		if (!logger)
		{
			return;
		}
		MiniMap::Services::Logf(
			*logger,
			MiniMap::Services::Level::Info,
			"MiniMap: capture_lifecycle event=%s state=%u substate=%u activeRequest=%u phase=%u readbackStarted=%u readbackRetired={hdr:%u final:%u} sceneSubmitted=%u fence=%u world=%u",
			event,
			static_cast<unsigned int>(capturerState_.load()),
			static_cast<unsigned int>(capturerSubState_),
			hasActiveRequest_ ? 1u : 0u,
			static_cast<unsigned int>(phase_),
			readbackStarted_ ? 1u : 0u,
			hdrReadback_.IsRetired() ? 1u : 0u,
			finalReadback_.IsRetired() ? 1u : 0u,
			sceneWorkSubmitted_ ? 1u : 0u,
			static_cast<unsigned int>(fencePurpose_),
			privateWorld_ != nullptr ? 1u : 0u);
	}

	/** Detects numeric work without retaining request or native-object history. */
	bool BuildingSpriteRenderer::HasDiagnosticsActivity() const noexcept
	{
		if (diagnostics_.AcceptedRequestLifetime.Samples || diagnostics_.ActiveAdvance.Samples ||
			diagnostics_.PrivateWorldPreparation.Samples || diagnostics_.SubjectPreparation.Samples ||
			diagnostics_.CaptureSceneSubmission.Samples || diagnostics_.HdrReadbackStart.Samples ||
			diagnostics_.HdrReadbackAdvance.Samples || diagnostics_.FinalReadbackStart.Samples ||
			diagnostics_.FinalReadbackAdvance.Samples || diagnostics_.HdrReadbackCompletion.Samples ||
			diagnostics_.FinalReadbackCompletion.Samples || diagnostics_.FinalCaptureProcessing.Samples ||
			diagnostics_.SpriteProcessing.Samples || diagnostics_.AdvanceRetirement.Samples ||
			diagnostics_.SubmittedSceneRetirement.Samples || diagnostics_.RequestResourceRetirement.Samples)
		{
			return true;
		}
		for (const auto count : diagnostics_.AcceptanceStatusCounts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.CaptureSubmissionAttempts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.CaptureSubmissionSuccesses)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.HdrReadbackStatusCounts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.FinalReadbackStatusCounts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.SpriteProcessingStatusCounts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.TerminalFeedbackOutcomeCounts)
		{
			if (count != 0) return true;
		}
		for (const auto count : diagnostics_.TerminalFailureCounts)
		{
			if (count != 0) return true;
		}
		return false;
	}
#endif

	/** Requests one-time renderer initialization without creating lazy native resources. */
	bool BuildingSpriteRenderer::RequestInitialization() noexcept
	{
		CapturerLifecycleState expected = CapturerLifecycleState::Load;
		if (capturerState_.compare_exchange_strong(expected, CapturerLifecycleState::Init))
		{
			return true;
		}
		return expected == CapturerLifecycleState::Init || expected == CapturerLifecycleState::Start;
	}

	/** Requests Start only after initialization or when the same Start is already pending. */
	bool BuildingSpriteRenderer::RequestStart() noexcept
	{
		CapturerLifecycleState requestedState = capturerState_.load();
		while (requestedState == CapturerLifecycleState::Init ||
			requestedState == CapturerLifecycleState::Start)
		{
			if (requestedState == CapturerLifecycleState::Start)
			{
				return true;
			}
			if (capturerState_.compare_exchange_weak(requestedState, CapturerLifecycleState::Start))
			{
				return true;
			}
		}
		return false;
	}

	/** Requests Stop without advancing native retirement on the caller. */
	void BuildingSpriteRenderer::RequestStop() noexcept
	{
		CapturerLifecycleState requestedState = capturerState_.load();
		while (requestedState != CapturerLifecycleState::Exit &&
			requestedState != CapturerLifecycleState::Load &&
			requestedState != CapturerLifecycleState::Stop)
		{
			if (capturerState_.compare_exchange_weak(requestedState, CapturerLifecycleState::Stop))
			{
				return;
			}
		}
	}

	/** Permanently requests Exit, which takes priority over Start and Stop requests. */
	void BuildingSpriteRenderer::RequestExit() noexcept
	{
		capturerState_.store(CapturerLifecycleState::Exit);
	}

	/** Processes one requested lifecycle transition on the Unreal game thread. */
	void BuildingSpriteRenderer::ProcessLifecycle()
	{
		if (!IsGameThread())
		{
			return;
		}
		AdvanceLifecycleState(capturerState_.load(), false);
	}

	/** Advances the existing requested Stop or Exit state using scoped native completion waits. */
	bool BuildingSpriteRenderer::RetireLifecycleSynchronously()
	{
		if (!IsGameThread())
		{
			return false;
		}
		const CapturerLifecycleState requestedState = capturerState_.load();
		if (requestedState == CapturerLifecycleState::Exit)
		{
			return AdvanceExitLifecycle(true) && IsExitComplete();
		}
		if (requestedState == CapturerLifecycleState::Stop)
		{
			return AdvanceStopLifecycle(true) && IsStopComplete();
		}
		return IsStopComplete();
	}

	/** Reports whether the lifecycle state indicates completed Stop cleanup. */
	bool BuildingSpriteRenderer::IsStopComplete() const noexcept
	{
		const CapturerLifecycleState requestedState = capturerState_.load();
		const bool inertLoad = requestedState == CapturerLifecycleState::Load &&
			capturerSubState_ == CapturerSubState::None && !hasActiveRequest_ && !privateWorld_ &&
			fencePurpose_ == FencePurpose::None;
		const bool completedStop = requestedState == CapturerLifecycleState::Init &&
			capturerSubState_ != CapturerSubState::StopReleasing &&
			capturerSubState_ != CapturerSubState::ExitCleanup;
		return (inertLoad || completedStop) && !hasActiveRequest_ && !sceneWorkSubmitted_ &&
			!readbackStarted_ && hdrReadback_.IsRetired() && finalReadback_.IsRetired() &&
			!privateWorld_ && !directionalLights_[0] && !directionalLights_[1] && !subjectActor_ &&
			!captureComponent_ && !renderTarget_ && !actorClass_ && fencePurpose_ == FencePurpose::None;
	}

	/** Requires permanent ExitReady state and release of every renderer-owned native resource. */
	bool BuildingSpriteRenderer::IsExitComplete() const noexcept
	{
		return capturerState_.load() == CapturerLifecycleState::Exit &&
			capturerSubState_ == CapturerSubState::ExitReady && !hasActiveRequest_ &&
			!sceneWorkSubmitted_ && !readbackStarted_ && hdrReadback_.IsRetired() &&
			finalReadback_.IsRetired() && !privateWorld_ && !directionalLights_[0] &&
			!directionalLights_[1] && !subjectActor_ && !captureComponent_ && !renderTarget_ &&
			!actorClass_ && fencePurpose_ == FencePurpose::None;
	}

	/** Keeps request admission closed until the active request has safely retired. */
	bool BuildingSpriteRenderer::AdvanceLifecycleState(
		CapturerLifecycleState requestedState,
		bool synchronous)
	{
		if (requestedState == CapturerLifecycleState::Load ||
			capturerSubState_ == CapturerSubState::ExitReady)
		{
			return requestedState == CapturerLifecycleState::Load || IsExitComplete();
		}
		if (requestedState == CapturerLifecycleState::Init)
		{
			capturerSubState_ = CapturerSubState::InitCompleted;
			return true;
		}
		if (requestedState == CapturerLifecycleState::Start)
		{
			AdvanceStartLifecycle();
			return true;
		}
		if (requestedState == CapturerLifecycleState::Stop)
		{
			return AdvanceStopLifecycle(synchronous);
		}
		return AdvanceExitLifecycle(synchronous);
	}

	/** Activates the persistent renderer after its one-time initialization state. */
	void BuildingSpriteRenderer::AdvanceStartLifecycle()
	{
		const bool restartingAfterStop = capturerSubState_ == CapturerSubState::StopCompleted;
		if (capturerSubState_ == CapturerSubState::None)
		{
			capturerSubState_ = CapturerSubState::InitCompleted;
		}
		if (capturerSubState_ == CapturerSubState::InitCompleted ||
			capturerSubState_ == CapturerSubState::StopCompleted)
		{
			capturerSubState_ = CapturerSubState::Active;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (restartingAfterStop)
			{
				ReportLifecycleDiagnostic("restart_initiated");
			}
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			ResetDiagnosticsInterval();
#endif
		}
	}

	/** Retires request work and the private world before acknowledging restartable Stop. */
	bool BuildingSpriteRenderer::AdvanceStopLifecycle(bool synchronous)
	{
		const bool firstStopAdvance = capturerSubState_ != CapturerSubState::StopReleasing;
		if (firstStopAdvance)
		{
			capturerSubState_ = CapturerSubState::StopReleasing;
		#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			ReportLifecycleDiagnostic("stop_requested");
		#endif
			if (hasActiveRequest_)
			{
				Cancel(activeRequest_.RequestIdentity);
			}
		}
		if (!AdvanceLifecycleRetirement(synchronous))
		{
		#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (firstStopAdvance)
			{
				ReportLifecycleDiagnostic("stop_deferred");
			}
		#endif
			return false;
		}
		if (!CleanupPersistentWorld(synchronous))
		{
		#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (firstStopAdvance)
			{
				ReportLifecycleDiagnostic("stop_deferred");
			}
		#endif
			return false;
		}
		if (!hasActiveRequest_)
		{
			capturerSubState_ = CapturerSubState::StopCompleted;
			CapturerLifecycleState expected = CapturerLifecycleState::Stop;
			capturerState_.compare_exchange_strong(expected, CapturerLifecycleState::Init);
		}
		return IsStopComplete();
	}

	/** Retires request ownership and releases persistent native objects for Exit. */
	bool BuildingSpriteRenderer::AdvanceExitLifecycle(bool synchronous)
	{
		if (capturerSubState_ != CapturerSubState::ExitCleanup)
		{
			capturerSubState_ = CapturerSubState::ExitCleanup;
			if (hasActiveRequest_)
			{
				Cancel(activeRequest_.RequestIdentity);
			}
		}
		if (!AdvanceLifecycleRetirement(synchronous))
		{
			return false;
		}
		if (!hasActiveRequest_ && CleanupPersistentWorld(synchronous))
		{
			capturerSubState_ = CapturerSubState::ExitReady;
		}
		return IsExitComplete();
	}

	/** Validates one request and moves it into the renderer's existing retained request state. */
	CaptureResult::Acceptance BuildingSpriteRenderer::AcceptOwned(CaptureRequest&& request)
	{
		CaptureResult::Acceptance acceptance;
		acceptance.Correlation = request.RequestIdentity;
		if (capturerState_.load() != CapturerLifecycleState::Start ||
			capturerSubState_ != CapturerSubState::Active || hasActiveRequest_ ||
			!sharedWorldUsable_)
		{
			acceptance.Result = CaptureResult::Acceptance::Status::RejectedUnavailable;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			RecordAcceptanceStatus(acceptance.Result);
#endif
			return acceptance;
		}
		std::string spriteFileName;
		if (!request.SpriteRequirement.TryGetFileName(spriteFileName))
		{
			acceptance.Result = CaptureResult::Acceptance::Status::RejectedInvalidRequest;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			RecordAcceptanceStatus(acceptance.Result);
#endif
			return acceptance;
		}
		if (request.RequestIdentity.RequestSequence == 0)
		{
			acceptance.Result = CaptureResult::Acceptance::Status::RejectedInvalidRequest;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			RecordAcceptanceStatus(acceptance.Result);
#endif
			return acceptance;
		}
		if (request.RequestIdentity.RequestSequence <= lastAcceptedRequestSequence_)
		{
			acceptance.Result = CaptureResult::Acceptance::Status::RejectedStaleRequest;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			RecordAcceptanceStatus(acceptance.Result);
#endif
			return acceptance;
		}
		RetainAcceptedRequest(std::move(request));
		acceptance.Result = CaptureResult::Acceptance::Status::Accepted;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		RecordAcceptanceStatus(acceptance.Result);
#endif
		return acceptance;
	}

	/** Moves one validated request into the existing private active slot and resets request state. */
	void BuildingSpriteRenderer::RetainAcceptedRequest(CaptureRequest&& request)
	{
		activeRequest_ = std::move(request);
		completion_ = {};
		pendingFailure_ = CaptureResult::Completion::Failure::None;
		completion_.Correlation = activeRequest_.RequestIdentity;
		completion_.Result = CaptureResult::Completion::Status::Pending;
		phase_ = Phase::PreparingWorld;
		hasActiveRequest_ = true;
		lastAcceptedRequestSequence_ = activeRequest_.RequestIdentity.RequestSequence;
		resultEligible_ = true;
		finalColorPassSubmitted_ = false;
		readbackStarted_ = false;
		hdrReadback_.ClearGpuCompletionAcknowledgement();
		finalReadback_.ClearGpuCompletionAcknowledgement();
		requestSceneRetirementFenceComplete_ = false;
		pendingPayload_.reset();
		hdrPixels_.clear();
		preparedIteration_ = 0;
		hdrWarmupIteration_ = 0;
		requestRetirementFenceComplete_ = false;
		captureComponentRegistered_ = false;
		captureComponentDestroyed_ = false;
		subjectActorDestroyed_ = false;
		actorDestroyFailed_ = false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		activeRequestStartedAt_ = std::chrono::steady_clock::now();
		activeRequestLifetimeActive_ = true;
#endif
	}

	/** Advances active work or admits exactly one request without holding a queue lock in capture code. */
	void BuildingSpriteRenderer::AdvanceQueueDrivenCapture(
		Scheduling::SpriteRequestQueue& requestQueue,
		Scheduling::SpriteFeedbackQueue& feedbackQueue)
	{
		lifecycleFeedbackQueue_ = &feedbackQueue;
		if (!IsGameThread())
		{
			return;
		}
		if (capturerState_.load() != CapturerLifecycleState::Start ||
			capturerSubState_ != CapturerSubState::Active)
		{
			return;
		}
		if (hasActiveRequest_)
		{
			Advance();
			EmitTerminalFeedback(feedbackQueue);
			return;
		}
		if (!CanAdmitQueuedRequest())
		{
			return;
		}

		CaptureRequest request;
		if (!requestQueue.TryDequeue(request))
		{
			return;
		}

		const CaptureResult::Acceptance acceptance = AcceptOwned(std::move(request));
		if (acceptance.Result != CaptureResult::Acceptance::Status::Accepted)
		{
			EmitRejectedRequestFeedback(std::move(request), acceptance, feedbackQueue);
		}
	}

	/** Requires idle, game-thread admission with no outstanding native request retirement. */
	bool BuildingSpriteRenderer::CanAdmitQueuedRequest() const
	{
		return !hasActiveRequest_ && phase_ == Phase::Idle &&
			sharedWorldUsable_ &&
			!sceneWorkSubmitted_ && !readbackStarted_ &&
			fencePurpose_ == FencePurpose::None && hdrReadback_.IsRetired() && finalReadback_.IsRetired() &&
			!actorClass_ && !subjectActor_ && !captureComponent_ && !renderTarget_;
	}

	/** Converts a rejected dequeued request into one terminal owned feedback value.
	 * @param request Rejected request whose owned key and correlation enter the result.
	 * @param acceptance Existing reason the renderer did not retain the request.
	 * @param feedbackQueue Queue that takes ownership of the rejection result.
	 */
	void BuildingSpriteRenderer::EmitRejectedRequestFeedback(
		CaptureRequest&& request,
		const CaptureResult::Acceptance& acceptance,
		Scheduling::SpriteFeedbackQueue& feedbackQueue)
	{
		CaptureFeedback feedback;
		feedback.SpriteRequirement = std::move(request.SpriteRequirement);
		feedback.RequestIdentity = request.RequestIdentity;
		switch (acceptance.Result)
		{
		case CaptureResult::Acceptance::Status::RejectedStaleRequest:
			feedback.Result = CaptureFeedback::Outcome::Failed;
			feedback.Error = CaptureResult::Completion::Failure::StaleRequest;
			break;
		case CaptureResult::Acceptance::Status::RejectedUnavailable:
			feedback.Result = CaptureFeedback::Outcome::Failed;
			feedback.Error = CaptureResult::Completion::Failure::EngineOperationFailed;
			break;
		case CaptureResult::Acceptance::Status::RejectedInvalidRequest:
			feedback.Result = CaptureFeedback::Outcome::Failed;
			feedback.Error = CaptureResult::Completion::Failure::InvalidCapture;
			break;
		case CaptureResult::Acceptance::Status::Accepted:
			return;
		}
		feedbackQueue.Enqueue(std::move(feedback));
	}

	/** Advances world preparation, subject setup, or one admitted capture submission. */
	void BuildingSpriteRenderer::Advance()
	{
		if (!hasActiveRequest_ || !IsGameThread() || phase_ == Phase::Terminal)
		{
			return;
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.ActiveAdvance);
#endif
		if (phase_ == Phase::RetirementRequired)
		{
			AdvanceRetirement();
			return;
		}
		if (admittedServiceIterations_ == (std::numeric_limits<std::uint64_t>::max)())
		{
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		++admittedServiceIterations_;
		AdvanceCurrentPhase();
	}

	/** Retries pre-submission cleanup and records cancellation or failure after release. */
	bool BuildingSpriteRenderer::AdvanceRetirement(bool synchronous)
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.AdvanceRetirement);
#endif
		if (sceneWorkSubmitted_ && !RetireSubmittedSceneBehindFence(synchronous))
		{
			return false;
		}
		if (!RetireRequestResources(synchronous))
		{
			return false;
		}
		completion_.Error = pendingFailure_;
		if (pendingFailure_ != CaptureResult::Completion::Failure::None)
		{
			completion_.Result = CaptureResult::Completion::Status::Failed;
		}
		else if (resultEligible_ && pendingPayload_)
		{
			completion_.Payload = std::move(pendingPayload_);
			completion_.Result = CaptureResult::Completion::Status::Completed;
		}
		else
		{
			completion_.Result = CaptureResult::Completion::Status::Cancelled;
		}
		phase_ = Phase::Terminal;
		return true;
	}

	/** Advances the current engine setup or asynchronous capture phase. */
	void BuildingSpriteRenderer::AdvanceCurrentPhase()
	{
		if (phase_ == Phase::PreparingWorld)
		{
			PreparePrivateWorld();
			return;
		}
		if (phase_ == Phase::PreparingSubject)
		{
			PrepareSubject();
			return;
		}
		if (phase_ == Phase::WaitingForHdrWarmup)
		{
			SubmitHdrWarmupWhenAdmitted();
			return;
		}
		if (phase_ == Phase::HdrWarmupSubmitted)
		{
			SubmitHdrCaptureAfterWarmup();
			return;
		}
		if (phase_ == Phase::WaitingForFinalColor)
		{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (!SubmitCaptureSceneForPurpose(CaptureSubmissionPurpose::FinalColor))
#else
			if (!SubmitCaptureScene())
#endif
			{
				FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
				return;
			}
			finalColorPassSubmitted_ = true;
			phase_ = Phase::AwaitingFinalReadback;
			return;
		}
		if (phase_ == Phase::AwaitingHdrReadback || phase_ == Phase::AwaitingFinalReadback)
		{
			AdvanceReadbackPhase();
		}
	}

	/** Cancels only the correlated request and keeps submitted resources until BM-07 retires them. */
	void BuildingSpriteRenderer::Cancel(CaptureRequest::Correlation correlation)
	{
		if (!hasActiveRequest_ ||
			correlation.RequestSequence != activeRequest_.RequestIdentity.RequestSequence)
		{
			return;
		}
		if (phase_ == Phase::Terminal)
		{
			resultEligible_ = false;
			if (completion_.Result == CaptureResult::Completion::Status::Completed)
			{
				completion_.Payload.reset();
				completion_.Result = CaptureResult::Completion::Status::Cancelled;
			}
			return;
		}
		resultEligible_ = false;
		pendingFailure_ = CaptureResult::Completion::Failure::None;
		pendingPayload_.reset();
		if (readbackStarted_)
		{
			BuildingSpriteReadback& readback = finalColorPassSubmitted_ ? finalReadback_ : hdrReadback_;
			readback.RequestDiscard();
		}
		if (sceneWorkSubmitted_)
		{
			phase_ = Phase::RetirementRequired;
			return;
		}
		if (RetireRequestResources())
		{
			completion_.Result = CaptureResult::Completion::Status::Cancelled;
			phase_ = Phase::Terminal;
		}
		else
		{
			phase_ = Phase::RetirementRequired;
		}
	}

	/** Advances active-request cancellation and reports terminal feedback through the existing FIFO. */
	bool BuildingSpriteRenderer::AdvanceLifecycleRetirement(bool synchronous)
	{
		if (!hasActiveRequest_)
		{
			return true;
		}
		if (synchronous)
		{
			if (phase_ != Phase::Terminal && phase_ != Phase::RetirementRequired)
			{
				Cancel(activeRequest_.RequestIdentity);
			}
			if (phase_ != Phase::Terminal && !AdvanceRetirement(true))
			{
				return false;
			}
		}
		else
		{
			Advance();
		}
		if (lifecycleFeedbackQueue_ != nullptr)
		{
			EmitTerminalFeedback(*lifecycleFeedbackQueue_);
		}
		if (synchronous && hasActiveRequest_ && phase_ == Phase::Terminal)
		{
			AcknowledgeCompletion(activeRequest_.RequestIdentity);
		}
		return !hasActiveRequest_;
	}

	/** Reports whether the matching terminal request and every native owner are safely retired. */
	bool BuildingSpriteRenderer::CanAcknowledgeCompletion(CaptureRequest::Correlation correlation) const
	{
		return hasActiveRequest_ && phase_ == Phase::Terminal &&
			completion_.Result != CaptureResult::Completion::Status::Pending &&
			correlation.RequestSequence == activeRequest_.RequestIdentity.RequestSequence &&
			correlation.RequestSequence == completion_.Correlation.RequestSequence &&
			!sceneWorkSubmitted_ && !readbackStarted_ && hdrReadback_.IsRetired() && finalReadback_.IsRetired() &&
			!subjectActor_ && !captureComponent_ && !renderTarget_ && !actorClass_ &&
			fencePurpose_ == FencePurpose::None;
	}

	/** Releases a fully retired terminal result after correlation and resource checks pass. */
	void BuildingSpriteRenderer::AcknowledgeCompletion(CaptureRequest::Correlation correlation)
	{
		if (!CanAcknowledgeCompletion(correlation))
		{
			return;
		}
		hdrReadback_.Reset();
		finalReadback_.Reset();
		hdrPixels_.clear();
		pendingPayload_.reset();
		hasActiveRequest_ = false;
		activeRequest_ = {};
		completion_ = {};
		phase_ = Phase::Idle;
	}

	/** Enqueues one terminal feedback value only after native request retirement is complete. */
	void BuildingSpriteRenderer::EmitTerminalFeedback(Scheduling::SpriteFeedbackQueue& feedbackQueue)
	{
		const CaptureRequest::Correlation correlation = activeRequest_.RequestIdentity;
		if (!CanAcknowledgeCompletion(correlation))
		{
			return;
		}

		CaptureFeedback feedback;
		feedback.SpriteRequirement = std::move(activeRequest_.SpriteRequirement);
		feedback.RequestIdentity = correlation;
		if (completion_.Result == CaptureResult::Completion::Status::Cancelled)
		{
			feedback.Result = CaptureFeedback::Outcome::Cancelled;
		}
		else if (completion_.Result == CaptureResult::Completion::Status::Failed)
		{
			feedback.Result = CaptureFeedback::Outcome::Failed;
			feedback.Error = completion_.Error;
		}
		else if (completion_.Result == CaptureResult::Completion::Status::Completed && !resultEligible_)
		{
			feedback.Result = CaptureFeedback::Outcome::Cancelled;
		}
		else if (completion_.Result == CaptureResult::Completion::Status::Completed && completion_.Payload)
		{
			feedback.Result = CaptureFeedback::Outcome::Succeeded;
			feedback.Payload = std::move(completion_.Payload);
		}
		else if (completion_.Result == CaptureResult::Completion::Status::Completed)
		{
			feedback.Result = CaptureFeedback::Outcome::Failed;
			feedback.Error = CaptureResult::Completion::Failure::InvalidCapture;
		}
		else
		{
			return;
		}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		const CaptureFeedback::Outcome terminalOutcome = feedback.Result;
		const CaptureResult::Completion::Failure terminalFailure = feedback.Error;
#endif
		feedbackQueue.Enqueue(std::move(feedback));
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		RecordTerminalFeedback(terminalOutcome, terminalFailure);
#endif
		AcknowledgeCompletion(correlation);
	}

	/** Advances HDR cancellation or final-color setup only after BM-07 confirms retirement. */
	bool BuildingSpriteRenderer::AcknowledgeHdrPassRetirement(
		bool readbackWasSubmitted,
		bool readbackAndSceneRetired)
	{
		const bool hdrReadbackExpected = phase_ == Phase::AwaitingHdrReadback;
		if (!readbackAndSceneRetired || !sceneWorkSubmitted_ || !IsGameThread() ||
			(hdrReadbackExpected && !readbackWasSubmitted) ||
			(!hdrReadbackExpected && (phase_ != Phase::RetirementRequired || resultEligible_)))
		{
			return false;
		}
		sceneWorkSubmitted_ = false;
		if (!resultEligible_)
		{
			if (!RetireRequestResources())
			{
				return false;
			}
			completion_.Result = CaptureResult::Completion::Status::Cancelled;
			phase_ = Phase::Terminal;
			return true;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->texture.initRenderTarget || !ConfigureCapture(true))
		{
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return false;
		}
		nativeApi->texture.initRenderTarget(renderTarget_, 256, 256, 10, true);
		phase_ = Phase::WaitingForFinalColor;
		return true;
	}

	/** Converts the retained center and extent into owned capture-space XYZ bounds. */
	Visuals::SpriteCaptureBounds BuildingSpriteRenderer::GetCaptureBounds() const
	{
		return {
			{boundsCenter_[0] - boundsExtent_[0], boundsCenter_[1] - boundsExtent_[1], boundsCenter_[2] - boundsExtent_[2]},
			{boundsCenter_[0] + boundsExtent_[0], boundsCenter_[1] + boundsExtent_[1], boundsCenter_[2] + boundsExtent_[2]}};
	}

	/** Resolves and roots the generated class represented by the copied object path. */
	bool BuildingSpriteRenderer::ResolveAndRetainActorClass(std::string_view objectPath)
	{
		const auto reportFailure = [objectPath](const char* reason, bool includePath)
		{
			auto* logger = MiniMap::Services::TryLog();
			if (!logger)
			{
				return;
			}
			if (!includePath)
			{
				MiniMap::Services::Logf(*logger, MiniMap::Services::Level::Warn,
					"MiniMap: capture subject unavailable reason=%s", reason);
				return;
			}
			const std::size_t pathLength = (std::min)(objectPath.size(), std::size_t(240));
			MiniMap::Services::Logf(*logger, MiniMap::Services::Level::Warn,
				"MiniMap: capture subject unavailable reason=%s classPath='%.*s'%s",
				reason, static_cast<int>(pathLength), objectPath.data(),
				objectPath.size() > pathLength ? "..." : "");
		};

		std::wstring widePath;
		if (!ConvertObjectPath(objectPath, widePath))
		{
			reportFailure("InvalidClassPath", false);
			return false;
		}
		if (!IsGameThread())
		{
			reportFailure("WrongThread", true);
			return false;
		}
		std::uintptr_t blueprintGeneratedClassMetaObject = 0;
		constexpr wchar_t blueprintGeneratedClassMetaPath[] = L"/Script/Engine.BlueprintGeneratedClass";
		if (!MiniMapResidentMetadata::FindResident(
			nullptr, blueprintGeneratedClassMetaPath, false, blueprintGeneratedClassMetaObject))
		{
			reportFailure("BlueprintGeneratedClassMetaUnavailable", true);
			return false;
		}
		std::uintptr_t foundClass = 0;
		if (!MiniMapResidentMetadata::FindResident(
			reinterpret_cast<SDK::UClass*>(blueprintGeneratedClassMetaObject),
			widePath.c_str(), true, foundClass))
		{
			reportFailure("GeneratedClassLookupMiss", true);
			return false;
		}
		actorClass_ = reinterpret_cast<SDK::UClass*>(foundClass);
		if (!actorClass_)
		{
			reportFailure("GeneratedClassLookupMiss", true);
			return false;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->asset.retainObject)
		{
			actorClass_ = nullptr;
			reportFailure("NativeRetainUnavailable", true);
			return false;
		}
		nativeApi->asset.retainObject(actorClass_);
		SDK::UClass* actorBaseClass = FindResidentClass(L"/Script/Engine.Actor");
		if (!actorBaseClass || !SDK::UKismetMathLibrary::ClassIsChildOf(
			SDK::TSubclassOf<SDK::UObject>(actorClass_), SDK::TSubclassOf<SDK::UObject>(actorBaseClass)))
		{
			reportFailure("ClassNotActorDerived", true);
			return false;
		}
		return true;
	}

	/** Lazily creates, initializes, and retains the shared private world through NativeApi. */
	bool BuildingSpriteRenderer::CreatePrivateWorld()
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !MiniMapNative::IsInitialized() || !nativeApi->world.createWorld ||
			!nativeApi->world.initWorld || !nativeApi->world.updateWorldComponents ||
			!nativeApi->world.cleanupWorld || !nativeApi->asset.retainObject ||
			!nativeApi->asset.releaseObject || !nativeApi->texture.renderFenceConstruct ||
			!nativeApi->texture.renderFenceBegin || !nativeApi->texture.renderFencePoll ||
			!nativeApi->texture.renderFenceDestroy || !IsGameThread())
		{
			return false;
		}
		MiniMapNative::WorldInitializationValues initializationValues;
		const std::uintptr_t world = nativeApi->world.createWorld(
			5, false, SDK::FName{}, 0, false, 5, &initializationValues, true);
		if (!world)
		{
			return false;
		}
		privateWorld_ = reinterpret_cast<SDK::UWorld*>(world);
		privateWorldCleaned_ = false;
		exitCleanupFenceComplete_ = false;
		nativeApi->asset.retainObject(privateWorld_);
		nativeApi->world.initWorld(world, initializationValues);
		nativeApi->world.updateWorldComponents(world, false, false, nullptr);
		privateWorldInitialized_ = true;
		return true;
	}

	/** Creates the two shared lights once and waits asynchronously for their render state. */
	bool BuildingSpriteRenderer::EnsureLightingRigReady()
	{
		if (lightingRigReady_)
		{
			return true;
		}
		if (!lightingRigSetupStarted_)
		{
			lightingRigSetupStarted_ = true;
			if (!CreateDirectionalLight(0) || !CreateDirectionalLight(1) ||
				!StartFence(FencePurpose::LightingReadiness))
			{
				sharedWorldUsable_ = false;
				return false;
			}
			return true;
		}
		if (fencePurpose_ != FencePurpose::LightingReadiness)
		{
			return false;
		}
		if (!PollFence(FencePurpose::LightingReadiness))
		{
			return true;
		}
		lightingRigReady_ = true;
		sharedWorldUsable_ = true;
		return true;
	}

	/** Creates the requested actor through deferred spawn, finishes construction, and records bounds. */
	bool BuildingSpriteRenderer::SpawnSubjectAndAcquireBounds()
	{
		const auto reportFailure = [this](const char* reason)
		{
			auto* logger = MiniMap::Services::TryLog();
			if (!logger)
			{
				return;
			}
			const std::string_view objectPath = activeRequest_.SpriteRequirement.Bytes();
			const std::size_t pathLength = (std::min)(objectPath.size(), std::size_t(240));
			const char* pathText = objectPath.empty() ? "" : objectPath.data();
			MiniMap::Services::Logf(*logger, MiniMap::Services::Level::Warn,
				"MiniMap: capture subject unavailable reason=%s classPath='%.*s'%s",
				reason, static_cast<int>(pathLength), pathText,
				objectPath.size() > pathLength ? "..." : "");
		};

		if (!privateWorld_)
		{
			reportFailure("PrivateWorldUnavailable");
			return false;
		}
		if (!actorClass_)
		{
			reportFailure("ClassNotActorDerived");
			return false;
		}
		if (!IsGameThread())
		{
			reportFailure("WrongThread");
			return false;
		}
		SDK::FTransform transform{};
		transform.Rotation.W = 1.0;
		transform.Scale3D = SDK::FVector(1.0, 1.0, 1.0);
		SDK::AActor* deferredActor = SDK::UGameplayStatics::BeginDeferredActorSpawnFromClass(
			reinterpret_cast<SDK::UObject*>(privateWorld_), SDK::TSubclassOf<SDK::AActor>(actorClass_),
			transform, SDK::ESpawnActorCollisionHandlingMethod::AlwaysSpawn, nullptr,
			SDK::ESpawnActorScaleMethod::MultiplyWithRoot);
		if (!deferredActor)
		{
			reportFailure("DeferredSpawnFailed");
			return false;
		}
		subjectActor_ = deferredActor;
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->asset.retainObject)
		{
			reportFailure("NativeRetainUnavailable");
			return false;
		}
		nativeApi->asset.retainObject(subjectActor_);
		if (SDK::UGameplayStatics::FinishSpawningActor(
			subjectActor_, transform, SDK::ESpawnActorScaleMethod::MultiplyWithRoot) != subjectActor_)
		{
			reportFailure("FinishSpawnFailed");
			return false;
		}
		return AcquireSubjectBounds();
	}

	/** Stores finite subject bounds or the established fallback values for invalid bounds. */
	bool BuildingSpriteRenderer::AcquireSubjectBounds()
	{
		SDK::FVector center;
		SDK::FVector extent;
		SDK::UKismetSystemLibrary::GetActorBounds(subjectActor_, &center, &extent);
		const float orthographicWidth = float(2.0 * (std::max)(extent.X, extent.Y) * 1.1);
		const bool validBounds = std::isfinite(center.X) && std::isfinite(center.Y) && std::isfinite(center.Z) &&
			std::isfinite(extent.X) && std::isfinite(extent.Y) && std::isfinite(extent.Z) &&
			extent.X > 0.0 && extent.Y > 0.0 && extent.Z >= 0.0 &&
			std::isfinite(center.Z + extent.Z + 1000.0) && std::isfinite(orthographicWidth) && orthographicWidth > 0.0f;
		if (!validBounds)
		{
			center = SDK::FVector(0, 0, 0);
			extent = SDK::FVector(500, 500, 500);
		}
		boundsCenter_[0] = center.X;
		boundsCenter_[1] = center.Y;
		boundsCenter_[2] = center.Z;
		boundsExtent_[0] = extent.X;
		boundsExtent_[1] = extent.Y;
		boundsExtent_[2] = extent.Z;
		return true;
	}

	/** Creates request-owned capture component and 256-square float target. */
	bool BuildingSpriteRenderer::CreateCaptureResources()
	{
		if (!g_captureFieldOffsets.IsValid)
		{
			return false;
		}
		SDK::UClass* captureClass = FindResidentClass(L"/Script/Engine.SceneCaptureComponent2D");
		SDK::UClass* targetClass = FindResidentClass(L"/Script/Engine.TextureRenderTarget2D");
		if (!captureClass || !targetClass)
		{
			return false;
		}
		captureComponent_ = reinterpret_cast<SDK::USceneCaptureComponent2D*>(
			CreateRetainedObject(captureClass, reinterpret_cast<SDK::UObject*>(privateWorld_)));
		renderTarget_ = reinterpret_cast<SDK::UTextureRenderTarget2D*>(
			CreateRetainedObject(targetClass, reinterpret_cast<SDK::UObject*>(privateWorld_)));
		if (!captureComponent_ || !renderTarget_ || !ConfigureCapture(false))
		{
			return false;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->texture.initRenderTarget || !nativeApi->player.registerComponent)
		{
			return false;
		}
		nativeApi->texture.initRenderTarget(renderTarget_, 256, 256, 10, true);
		*MiniMap::MapRuntimeAccess::Field<SDK::UTextureRenderTarget2D*>(captureComponent_,
			g_captureFieldOffsets.Properties[static_cast<std::size_t>(CaptureFieldOffsets::Property::TextureTarget)]) =
			renderTarget_;
		captureComponent_->K2_SetWorldLocationAndRotation(
			SDK::FVector(boundsCenter_[0], boundsCenter_[1], boundsCenter_[2] + boundsExtent_[2] + 1000.0),
			SDK::FRotator(-90.0, -90.0, 0.0), false, nullptr, true);
		nativeApi->player.registerComponent(captureComponent_, privateWorld_, nullptr);
		captureComponentRegistered_ = true;
		return true;
	}

	/** Applies HDR inverse-opacity or final display-color capture settings and show flags. */
	bool BuildingSpriteRenderer::ConfigureCapture(bool finalColor)
	{
		if (!g_captureFieldOffsets.IsValid || !captureComponent_ || !renderTarget_)
		{
			return false;
		}
		ConfigureCaptureBaseSettings(finalColor);
		ConfigureCaptureViewSettings();
		return ConfigureShowFlagsAndTarget(finalColor);
	}

	/** Applies base capture values and packed flags in their established setup order. */
	void BuildingSpriteRenderer::ConfigureCaptureBaseSettings(bool finalColor)
	{
		const auto propertyOffset = [](CaptureFieldOffsets::Property property)
		{
			return g_captureFieldOffsets.Properties[static_cast<std::size_t>(property)];
		};
		const auto bit = [&](SDK::USceneCaptureComponent2D* object,
			CaptureFieldOffsets::BitField field, bool value)
		{
			const auto& resolved = g_captureFieldOffsets.BitFields[static_cast<std::size_t>(field)];
			int32_t offset = resolved.Offset;
			if (field == CaptureFieldOffsets::BitField::TickCanEverTick)
			{
				offset += propertyOffset(CaptureFieldOffsets::Property::PrimaryComponentTick);
			}
			MiniMap::MapRuntimeAccess::SetBit(object, offset, resolved.Mask, value);
		};
		bit(captureComponent_, CaptureFieldOffsets::BitField::TickCanEverTick, false);
		bit(captureComponent_, CaptureFieldOffsets::BitField::Replicates, false);
		bit(captureComponent_, CaptureFieldOffsets::BitField::AutoActivate, false);
		bit(captureComponent_, CaptureFieldOffsets::BitField::CanEverAffectNavigation, false);
		bit(captureComponent_, CaptureFieldOffsets::BitField::CaptureEveryFrame, false);
		bit(captureComponent_, CaptureFieldOffsets::BitField::CaptureOnMovement, false);
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::AlwaysPersistRenderingState)) = false;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::UseRayTracingIfEnabled)) = false;
		*MiniMap::MapRuntimeAccess::Field<SDK::ECameraProjectionMode>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::ProjectionType)) = SDK::ECameraProjectionMode::Orthographic;
		*MiniMap::MapRuntimeAccess::Field<SDK::ESceneCapturePrimitiveRenderMode>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::PrimitiveRenderMode)) =
			SDK::ESceneCapturePrimitiveRenderMode::PRM_RenderScenePrimitives;
		*MiniMap::MapRuntimeAccess::Field<SDK::ESceneCaptureSource>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::CaptureSource)) = finalColor
			? SDK::ESceneCaptureSource::SCS_FinalColorLDR
			: SDK::ESceneCaptureSource::SCS_SceneColorHDR;
		*MiniMap::MapRuntimeAccess::Field<SDK::ESceneCaptureCompositeMode>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::CompositeMode)) =
			SDK::ESceneCaptureCompositeMode::SCCM_Overwrite;
		*MiniMap::MapRuntimeAccess::Field<float>(captureComponent_, propertyOffset(CaptureFieldOffsets::Property::OrthoWidth)) =
			float(2.0 * (std::max)(boundsExtent_[0], boundsExtent_[1]) * 1.1);
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::AutoCalculateOrthoPlanes)) = true;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::UpdateOrthoPlanes)) = true;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::UseCameraHeightAsViewTarget)) = false;
	}

	/** Applies the remaining view isolation and post-processing capture settings. */
	void BuildingSpriteRenderer::ConfigureCaptureViewSettings()
	{
		const auto propertyOffset = [](CaptureFieldOffsets::Property property)
		{
			return g_captureFieldOffsets.Properties[static_cast<std::size_t>(property)];
		};
		const auto bit = [this](CaptureFieldOffsets::BitField field, bool value)
		{
			const auto& resolved = g_captureFieldOffsets.BitFields[static_cast<std::size_t>(field)];
			MiniMap::MapRuntimeAccess::SetBit(captureComponent_, resolved.Offset, resolved.Mask, value);
		};
		bit(CaptureFieldOffsets::BitField::MainViewFamily, false);
		bit(CaptureFieldOffsets::BitField::MainViewResolution, false);
		bit(CaptureFieldOffsets::BitField::MainViewCamera, false);
		bit(CaptureFieldOffsets::BitField::InheritMainViewCameraPostProcessSettings, false);
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::EnableOrthographicTiling)) = false;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::RenderInMainRenderer)) = false;
		*MiniMap::MapRuntimeAccess::Field<float>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::PostProcessBlendWeight)) = 0.0f;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::EnableClipPlane)) = false;
		*MiniMap::MapRuntimeAccess::Field<bool>(captureComponent_,
			propertyOffset(CaptureFieldOffsets::Property::UseCustomProjectionMatrix)) = false;
	}

	/** Keeps the existing wrapper name while retiring only request-owned resources. */
	bool BuildingSpriteRenderer::RetireWithoutSubmittedScene()
	{
		return RetireRequestResources();
	}

	/** Unregisters and destroys the actor/capture resources for the active request. */
	bool BuildingSpriteRenderer::DestroyRequestContents()
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (captureComponent_ && captureComponentRegistered_)
		{
			if (!nativeApi || !nativeApi->player.unregisterComponent)
			{
				return false;
			}
			nativeApi->player.unregisterComponent(captureComponent_);
			captureComponentRegistered_ = false;
		}
		if (captureComponent_ && !captureComponentDestroyed_)
		{
			if (!DestroyComponent(captureComponent_)) return false;
			captureComponentDestroyed_ = true;
		}
		if (subjectActor_ && !subjectActorDestroyed_)
		{
			if (!DestroyActor(subjectActor_)) return false;
			subjectActorDestroyed_ = true;
		}
		return true;
	}

	/** Retires request owners behind a fence without destroying the shared world or lights. */
	bool BuildingSpriteRenderer::RetireRequestResources(bool synchronous)
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.RequestResourceRetirement);
#endif
		if (sceneWorkSubmitted_ || !IsGameThread()) return false;
		if (fencePurpose_ == FencePurpose::LightingReadiness)
		{
			const bool fenceComplete = synchronous
				? WaitFence(FencePurpose::LightingReadiness)
				: PollFence(FencePurpose::LightingReadiness);
			if (!fenceComplete) return false;
			lightingRigReady_ = true;
		}
		if (fencePurpose_ != FencePurpose::None && fencePurpose_ != FencePurpose::RequestRetirement)
		{
			return false;
		}
		if (!DestroyRequestContents()) return false;
		const bool requestRenderResources = subjectActor_ || captureComponent_ || renderTarget_;
		if (requestRenderResources && !requestRetirementFenceComplete_)
		{
			if (fencePurpose_ == FencePurpose::None && !StartFence(FencePurpose::RequestRetirement)) return false;
			const bool fenceComplete = synchronous
				? WaitFence(FencePurpose::RequestRetirement)
				: PollFence(FencePurpose::RequestRetirement);
			if (!fenceComplete) return false;
			requestRetirementFenceComplete_ = true;
		}
		return ReleaseRequestRoots();
	}

	/** Releases request-specific retained objects after their fence and owner teardown. */
	bool BuildingSpriteRenderer::ReleaseRequestRoots()
	{
		if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(renderTarget_))) return false;
		renderTarget_ = nullptr;
		if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(captureComponent_))) return false;
		captureComponent_ = nullptr;
		if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(subjectActor_))) return false;
		subjectActor_ = nullptr;
		if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(actorClass_))) return false;
		actorClass_ = nullptr;
		return true;
	}

	/** Constructs and inserts one purpose-tagged render fence using existing NativeApi calls. */
	bool BuildingSpriteRenderer::StartFence(FencePurpose purpose)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (purpose == FencePurpose::None || fencePurpose_ != FencePurpose::None || !nativeApi ||
			!nativeApi->texture.renderFenceConstruct || !nativeApi->texture.renderFenceBegin || !IsGameThread())
		{
			return false;
		}
		fencePurpose_ = purpose;
		nativeApi->texture.renderFenceConstruct(retirementFenceStorage_);
		nativeApi->texture.renderFenceBegin(retirementFenceStorage_, 1);
		return true;
	}

	/** Polls without blocking and destroys the fence only after its ordered work completes. */
	bool BuildingSpriteRenderer::PollFence(FencePurpose purpose)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (purpose == FencePurpose::None || fencePurpose_ != purpose || !nativeApi ||
			!nativeApi->texture.renderFencePoll || !nativeApi->texture.renderFenceDestroy || !IsGameThread())
		{
			return false;
		}
		if (!nativeApi->texture.renderFencePoll(retirementFenceStorage_)) return false;
		nativeApi->texture.renderFenceDestroy(retirementFenceStorage_);
		fencePurpose_ = FencePurpose::None;
		return true;
	}

	/** Waits for the existing RHI-thread fence and consumes its ordinary completion receipt. */
	bool BuildingSpriteRenderer::WaitFence(FencePurpose purpose)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (purpose == FencePurpose::None || fencePurpose_ != purpose || !nativeApi ||
			!nativeApi->captureAdmission.waitRenderFence || !IsGameThread())
		{
			return false;
		}
		nativeApi->captureAdmission.waitRenderFence(retirementFenceStorage_, false);
		return PollFence(purpose);
	}

	/** Releases one retained UObject after its dependent Unreal operation has completed. */
	bool BuildingSpriteRenderer::ReleaseObject(SDK::UObject* object)
	{
		if (!object)
		{
			return true;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->asset.releaseObject || !IsGameThread())
		{
			return false;
		}
		nativeApi->asset.releaseObject(object);
		return true;
	}

	/** Checks that existing NativeApi facilities are initialized on the Unreal game thread. */
	bool BuildingSpriteRenderer::IsGameThread() const
	{
		const auto* nativeApi = MiniMapNative::Get();
		return MiniMapNative::IsInitialized() && nativeApi && nativeApi->player.isGameThread &&
			nativeApi->player.isGameThread();
	}

	/** Converts a copied UTF-8 path without retaining caller storage or accepting embedded NULs. */
	bool BuildingSpriteRenderer::ConvertObjectPath(std::string_view objectPath, std::wstring& widePath) const
	{
		if (objectPath.empty() || objectPath.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()) ||
			objectPath.find('\0') != std::string_view::npos)
		{
			return false;
		}
		const int inputLength = static_cast<int>(objectPath.size());
		const int wideLength = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, objectPath.data(), inputLength, nullptr, 0);
		if (wideLength <= 0)
		{
			return false;
		}
		widePath.resize(static_cast<std::size_t>(wideLength));
		return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, objectPath.data(), inputLength,
			widePath.data(), wideLength) == wideLength;
	}

	/** Finds a resident class through the existing typed object lookup; it never loads or scans. */
	SDK::UClass* BuildingSpriteRenderer::FindResidentClass(std::wstring_view objectPath) const
	{
		if (objectPath.empty() || !IsGameThread())
		{
			return nullptr;
		}
		std::uintptr_t classMetaObject = 0;
		constexpr wchar_t classMetaPath[] = L"/Script/CoreUObject.Class";
		if (!MiniMapResidentMetadata::FindResident(nullptr, classMetaPath, false, classMetaObject))
		{
			return nullptr;
		}
		const std::wstring ownedPath(objectPath);
		std::uintptr_t foundClass = 0;
		if (!MiniMapResidentMetadata::FindResident(reinterpret_cast<SDK::UClass*>(classMetaObject),
			ownedPath.c_str(), true, foundClass))
		{
			return nullptr;
		}
		return reinterpret_cast<SDK::UClass*>(foundClass);
	}

	/** Creates and retains a UObject using the established NativeApi spawn and root operations. */
	SDK::UObject* BuildingSpriteRenderer::CreateRetainedObject(SDK::UClass* objectClass, SDK::UObject* outer)
	{
		const auto* nativeApi = MiniMapNative::Get();
		if (!objectClass || !outer || !nativeApi || !nativeApi->asset.spawnObject ||
			!nativeApi->asset.setObjectFlags || !nativeApi->asset.retainObject)
		{
			return nullptr;
		}
		SDK::TSubclassOf<SDK::UObject> objectType(objectClass);
		SDK::UObject* object = nativeApi->asset.spawnObject(&objectType, outer);
		if (!object)
		{
			return nullptr;
		}
		nativeApi->asset.setObjectFlags(object, 0x40);
		nativeApi->asset.retainObject(object);
		return object;
	}

	/** Creates one configured directional key/fill light and registers it to the private world. */
	bool BuildingSpriteRenderer::CreateDirectionalLight(std::size_t lightIndex)
	{
		if (lightIndex >= directionalLights_.size() || !privateWorld_ || !IsGameThread())
		{
			return false;
		}
		SDK::UClass* lightClass = FindResidentClass(L"/Script/Engine.DirectionalLightComponent");
		SDK::UObject* object = CreateRetainedObject(lightClass, reinterpret_cast<SDK::UObject*>(privateWorld_));
		directionalLights_[lightIndex] = reinterpret_cast<SDK::UDirectionalLightComponent*>(object);
		directionalLightRegistered_[lightIndex] = false;
		directionalLightDestroyed_[lightIndex] = false;
		if (!object || !ConfigureDirectionalLight(lightIndex))
		{
			return false;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->player.registerComponent)
		{
			return false;
		}
		nativeApi->player.registerComponent(directionalLights_[lightIndex], privateWorld_, nullptr);
		directionalLightRegistered_[lightIndex] = true;
		return true;
	}

	/** Unregisters and destroys one persistent light while retaining its root for fence retirement. */
	bool BuildingSpriteRenderer::DestroyDirectionalLight(std::size_t lightIndex)
	{
		if (lightIndex >= directionalLights_.size() || !directionalLights_[lightIndex] ||
			directionalLightDestroyed_[lightIndex])
		{
			return true;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->player.unregisterComponent || !IsGameThread())
		{
			return false;
		}
		if (directionalLightRegistered_[lightIndex])
		{
			nativeApi->player.unregisterComponent(directionalLights_[lightIndex]);
			directionalLightRegistered_[lightIndex] = false;
		}
		if (!DestroyComponent(directionalLights_[lightIndex]))
		{
			return false;
		}
		directionalLightDestroyed_[lightIndex] = true;
		return true;
	}

	/** Releases the shared lighting rig and private world only after request retirement. */
	bool BuildingSpriteRenderer::CleanupPersistentWorld(bool synchronous)
	{
		if (!IsGameThread())
		{
			return false;
		}
		for (std::size_t lightIndex = 0; lightIndex < directionalLights_.size(); ++lightIndex)
		{
			if (!DestroyDirectionalLight(lightIndex))
			{
				return false;
			}
		}
		if (privateWorld_ && !exitCleanupFenceComplete_)
		{
			if (fencePurpose_ == FencePurpose::None && !StartFence(FencePurpose::RequestRetirement))
			{
				return false;
			}
			const bool fenceComplete = synchronous
				? WaitFence(FencePurpose::RequestRetirement)
				: PollFence(FencePurpose::RequestRetirement);
			if (!fenceComplete)
			{
				return false;
			}
			exitCleanupFenceComplete_ = true;
		}
		return ReleasePersistentWorldRoots();
	}

	/** Releases retained light roots and cleans the private-world root in dependency order. */
	bool BuildingSpriteRenderer::ReleasePersistentWorldRoots()
	{
		if (!ReleaseDirectionalLightRoots())
		{
			return false;
		}
		if (privateWorld_ && !privateWorldCleaned_)
		{
			const auto* nativeApi = MiniMapNative::Get();
			if (!nativeApi || !nativeApi->world.cleanupWorld)
			{
				return false;
			}
			nativeApi->world.cleanupWorld(reinterpret_cast<std::uintptr_t>(privateWorld_), true, true, 0);
			privateWorldCleaned_ = true;
		#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			ReportLifecycleDiagnostic("world_cleanup_completed");
		#endif
		}
		if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(privateWorld_)))
		{
			return false;
		}
		privateWorld_ = nullptr;
		privateWorldInitialized_ = false;
		lightingRigSetupStarted_ = false;
		lightingRigReady_ = false;
		sharedWorldUsable_ = true;
		return true;
	}

	/** Releases each light root after component destruction has completed. */
	bool BuildingSpriteRenderer::ReleaseDirectionalLightRoots()
	{
		for (std::size_t lightIndex = 0; lightIndex < directionalLights_.size(); ++lightIndex)
		{
			if (!ReleaseObject(reinterpret_cast<SDK::UObject*>(directionalLights_[lightIndex])))
			{
				return false;
			}
			directionalLights_[lightIndex] = nullptr;
		}
		return true;
	}

	/** Applies each resolved packed flag while preserving neighboring bits. */
	void BuildingSpriteRenderer::ConfigureDirectionalLightFlags(
		SDK::UDirectionalLightComponent* light,
		bool key)
	{
		const auto setBit = [](SDK::UDirectionalLightComponent* object,
			CaptureFieldOffsets::BitField field, bool value)
		{
			const auto& resolved = g_captureFieldOffsets.BitFields[static_cast<std::size_t>(field)];
			int32_t offset = resolved.Offset;
			if (field == CaptureFieldOffsets::BitField::TickCanEverTick)
			{
				offset += g_captureFieldOffsets.Properties[
					static_cast<std::size_t>(CaptureFieldOffsets::Property::PrimaryComponentTick)];
			}
			MiniMap::MapRuntimeAccess::SetBit(object, offset, resolved.Mask, value);
		};
		setBit(light, CaptureFieldOffsets::BitField::TickCanEverTick, false);
		setBit(light, CaptureFieldOffsets::BitField::Replicates, false);
		setBit(light, CaptureFieldOffsets::BitField::AutoActivate, false);
		setBit(light, CaptureFieldOffsets::BitField::CanEverAffectNavigation, false);
		setBit(light, CaptureFieldOffsets::BitField::UseTemperature, false);
		setBit(light, CaptureFieldOffsets::BitField::AffectsWorld, true);
		setBit(light, CaptureFieldOffsets::BitField::CastShadows, key);
		setBit(light, CaptureFieldOffsets::BitField::CastStaticShadows, false);
		setBit(light, CaptureFieldOffsets::BitField::CastDynamicShadows, key);
		setBit(light, CaptureFieldOffsets::BitField::AffectTranslucentLighting, true);
		setBit(light, CaptureFieldOffsets::BitField::AtmosphereSunLight, false);
		setBit(light, CaptureFieldOffsets::BitField::PerPixelAtmosphereTransmittance, false);
		setBit(light, CaptureFieldOffsets::BitField::CastCloudShadows, false);
		setBit(light, CaptureFieldOffsets::BitField::CastShadowsOnClouds, false);
		setBit(light, CaptureFieldOffsets::BitField::CastShadowsOnAtmosphere, false);
	}

	/** Applies the demonstrated key/fill direction, intensity, color, and shadow settings. */
	bool BuildingSpriteRenderer::ConfigureDirectionalLight(std::size_t lightIndex)
	{
		if (lightIndex >= directionalLights_.size() || !directionalLights_[lightIndex])
		{
			return false;
		}
		const bool key = lightIndex == 0;
		auto* light = directionalLights_[lightIndex];
		if (!g_captureFieldOffsets.IsValid)
		{
			return false;
		}
		const auto propertyOffset = [](CaptureFieldOffsets::Property property)
		{
			return g_captureFieldOffsets.Properties[static_cast<std::size_t>(property)];
		};
		ConfigureDirectionalLightFlags(light, key);
		*MiniMap::MapRuntimeAccess::Field<SDK::EComponentMobility>(light,
			propertyOffset(CaptureFieldOffsets::Property::Mobility)) = SDK::EComponentMobility::Movable;
		*MiniMap::MapRuntimeAccess::Field<float>(light,
			propertyOffset(CaptureFieldOffsets::Property::Intensity)) = key ? 6.0f : 2.0f;
		SDK::FColor* lightColor = MiniMap::MapRuntimeAccess::Field<SDK::FColor>(light,
			propertyOffset(CaptureFieldOffsets::Property::LightColor));
		lightColor->R = key ? 255 : 238;
		lightColor->G = key ? 248 : 245;
		lightColor->B = key ? 240 : 255;
		lightColor->A = 255;
		*MiniMap::MapRuntimeAccess::Field<float>(light,
			propertyOffset(CaptureFieldOffsets::Property::LightSourceAngle)) = key ? 3.0f : 6.0f;
		*MiniMap::MapRuntimeAccess::Field<int32_t>(light,
			propertyOffset(CaptureFieldOffsets::Property::ForwardShadingPriority)) = key ? 1 : 0;
		light->K2_SetWorldLocationAndRotation(SDK::FVector(0, 0, 0),
			SDK::FRotator(key ? -55.0 : -35.0, key ? -45.0 : 135.0, 0), false, nullptr, true);
		return true;
	}

	/** Submits HDR C0, which warms the capture scene before the later C10 submission. */
	void BuildingSpriteRenderer::SubmitHdrWarmupWhenAdmitted()
	{
		if (admittedServiceIterations_ <= preparedIteration_)
		{
			return;
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		if (!SubmitCaptureSceneForPurpose(CaptureSubmissionPurpose::HdrWarmup))
#else
		if (!SubmitCaptureScene())
#endif
		{
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		hdrWarmupIteration_ = admittedServiceIterations_;
		phase_ = Phase::HdrWarmupSubmitted;
	}

	/** Submits HDR C10 after ten later admitted service iterations and waits for asynchronous readback. */
	void BuildingSpriteRenderer::SubmitHdrCaptureAfterWarmup()
	{
		if (admittedServiceIterations_ - hdrWarmupIteration_ < 10)
		{
			return;
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		if (!SubmitCaptureSceneForPurpose(CaptureSubmissionPurpose::HdrCapture))
#else
		if (!SubmitCaptureScene())
#endif
		{
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		phase_ = Phase::AwaitingHdrReadback;
	}

	/** Starts or advances one readback and forwards pixels only after native retirement. */
	void BuildingSpriteRenderer::AdvanceReadbackPhase()
	{
		const bool hdrPass = phase_ == Phase::AwaitingHdrReadback;
		BuildingSpriteReadback& readback = hdrPass ? hdrReadback_ : finalReadback_;
		if (!readbackStarted_)
		{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (!sceneWorkSubmitted_ || !renderTarget_ ||
				!StartReadbackForDiagnostics(hdrPass, readback))
#else
			if (!sceneWorkSubmitted_ || !renderTarget_ || !readback.Start(renderTarget_))
#endif
			{
				FailRequest(CaptureResult::Completion::Failure::ReadbackFailed);
				return;
			}
			readbackStarted_ = true;
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		const BuildingSpriteReadback::Status status =
			AdvanceReadbackForDiagnostics(hdrPass, readback);
#else
		const BuildingSpriteReadback::Status status = readback.Advance();
#endif
		if (status == BuildingSpriteReadback::Status::Pending || !readback.IsRetired())
		{
			return;
		}
		if (status != BuildingSpriteReadback::Status::Complete)
		{
			RetireFailedReadback(readback);
			return;
		}
		if (hdrPass)
		{
			CompleteHdrReadback();
			return;
		}
		CompleteFinalReadback();
	}

	/** Retires an unsuccessful pass only when the backend proves its resources are safe. */
	void BuildingSpriteRenderer::RetireFailedReadback(BuildingSpriteReadback& readback)
	{
		if ((!readback.HasGpuCompletionAcknowledgement() && !readback.CanRetryBeforeSubmission()) ||
			!readback.Reset())
		{
			return;
		}
		readbackStarted_ = false;
		FailRequest(CaptureResult::Completion::Failure::ReadbackFailed);
	}

	/** Saves HDR source pixels and reconfigures only after GPU copy and scene retirement. */
	void BuildingSpriteRenderer::CompleteHdrReadback()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.HdrReadbackCompletion);
#endif
		try
		{
			hdrPixels_ = hdrReadback_.Pixels();
		}
		catch (...)
		{
			RetireFailedReadback(hdrReadback_);
			return;
		}
		if (!hdrReadback_.Reset())
		{
			return;
		}
		readbackStarted_ = false;
		if (!AcknowledgeHdrPassRetirement(true, true))
		{
			FailRequest(CaptureResult::Completion::Failure::RetirementFailed);
		}
	}

	/** Converts final samples to an immutable payload before request-specific retirement. */
	void BuildingSpriteRenderer::CompleteFinalReadback()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.FinalReadbackCompletion);
#endif
		sceneWorkSubmitted_ = false;
		ProcessFinalCapture();
		if (!finalReadback_.Reset())
		{
			return;
		}
		readbackStarted_ = false;
		phase_ = Phase::RetirementRequired;
	}

	/** Uses the independent BM-02 processor to create the only successful capture payload. */
	void BuildingSpriteRenderer::ProcessFinalCapture()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope finalCaptureScope(diagnostics_.FinalCaptureProcessing);
#endif
		const auto& finalPixels = finalReadback_.Pixels();
		Cache::SpriteCapturePixels pixels{
			std::span<const std::uint16_t>(finalPixels.data(), finalPixels.size()),
			std::span<const std::uint16_t>(hdrPixels_.data(), hdrPixels_.size())};
		const double orthographicExtent = 2.0 * (std::max)(boundsExtent_[0], boundsExtent_[1]) * 1.1;
		Cache::SpriteCaptureMetadata metadata{
			GetCaptureBounds(),
			orthographicExtent,
			spriteCaptureDensityPixelsPerMapUnit_};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		Cache::SpriteProcessingResult result;
		{
			DurationScope spriteProcessingScope(diagnostics_.SpriteProcessing);
			result = Cache::SpriteProcessing::Process(pixels, metadata);
		}
		++diagnostics_.SpriteProcessingStatusCounts[static_cast<std::size_t>(result.Result)];
#else
		Cache::SpriteProcessingResult result = Cache::SpriteProcessing::Process(pixels, metadata);
#endif
		if (result.Result != Cache::SpriteProcessingResult::Status::Processed || !result.Payload)
		{
			pendingFailure_ = result.Result == Cache::SpriteProcessingResult::Status::EmptyCapture
				? CaptureResult::Completion::Failure::InvalidCapture
				: CaptureResult::Completion::Failure::ProcessingFailed;
			return;
		}
		pendingPayload_ = std::move(result.Payload);
	}

	/** Detaches submitted capture resources, orders their release fence, and waits without blocking. */
	bool BuildingSpriteRenderer::RetireSubmittedSceneBehindFence(bool synchronous)
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.SubmittedSceneRetirement);
#endif
		if (sceneWorkSubmitted_ && !RetireSubmittedReadback(synchronous))
		{
			return false;
		}
		if (!DestroyRequestContents())
		{
			return false;
		}
		if (!requestSceneRetirementFenceComplete_)
		{
			if (fencePurpose_ == FencePurpose::None && !StartFence(FencePurpose::RequestRetirement))
			{
				return false;
			}
			const bool fenceComplete = synchronous
				? WaitFence(FencePurpose::RequestRetirement)
				: PollFence(FencePurpose::RequestRetirement);
			if (!fenceComplete)
			{
				return false;
			}
			requestSceneRetirementFenceComplete_ = true;
			requestRetirementFenceComplete_ = true;
		}
		sceneWorkSubmitted_ = false;
		return true;
	}

	/** Retires pixels without mapping and proves GPU plus render-callable completion. */
	bool BuildingSpriteRenderer::RetireSubmittedReadback(bool synchronous)
	{
		BuildingSpriteReadback& readback = finalColorPassSubmitted_ ? finalReadback_ : hdrReadback_;
		if (!readbackStarted_)
		{
			// A later advancement may only need to poll the already-issued scene fence.
			if (readback.HasGpuCompletionAcknowledgement())
			{
				return true;
			}
			if (!renderTarget_ || !readback.Start(renderTarget_, true))
			{
				return false;
			}
			readbackStarted_ = true;
		}
		if (synchronous)
		{
			readback.RequestSynchronousRetirement();
		}
		else
		{
			readback.RequestDiscard();
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		AdvanceReadbackForDiagnostics(!finalColorPassSubmitted_, readback);
#else
		readback.Advance();
#endif
		if (synchronous && !WaitForSubmittedReadback(readback))
		{
			return false;
		}
		if (!readback.IsRetired())
		{
			return false;
		}
		const bool gpuComplete = readback.HasGpuCompletionAcknowledgement();
		if ((!gpuComplete && !readback.CanRetryBeforeSubmission()) || !readback.Reset())
		{
			return false;
		}
		readbackStarted_ = false;
		// A retired setup failure leaves the scene owned for a later advancement.
		return gpuComplete;
	}

	/** Waits for the selected readback and ordered RHI fence without retrying a failed readback job. */
	bool BuildingSpriteRenderer::WaitForSubmittedReadback(BuildingSpriteReadback& readback)
	{
		while (!readback.IsRetired() || fencePurpose_ == FencePurpose::RequestRetirement)
		{
			if (fencePurpose_ == FencePurpose::None && !StartFence(FencePurpose::RequestRetirement))
			{
				return false;
			}
			if (!WaitFence(FencePurpose::RequestRetirement) || readback.HasPendingCallbackOwner())
			{
				return false;
			}
			if (readback.IsRetired())
			{
				return true;
			}
			if (readback.Advance() != BuildingSpriteReadback::Status::Pending)
			{
				return false;
			}
		}
		return true;
	}

	/** Lazily prepares the persistent world and lighting rig for capture. */
	void BuildingSpriteRenderer::PreparePrivateWorld()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.PrivateWorldPreparation);
#endif
		if (!privateWorld_ && !CreatePrivateWorld())
		{
			sharedWorldUsable_ = false;
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		if (!privateWorldInitialized_)
		{
			sharedWorldUsable_ = false;
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		if (!EnsureLightingRigReady())
		{
			sharedWorldUsable_ = false;
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		if (!lightingRigReady_)
		{
			return;
		}
		phase_ = Phase::PreparingSubject;
	}

	/** Resolves the subject, obtains bounds, and creates its capture rig without submission. */
	void BuildingSpriteRenderer::PrepareSubject()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.SubjectPreparation);
#endif
		if (!ResolveAndRetainActorClass(activeRequest_.SpriteRequirement.Bytes()) ||
			!SpawnSubjectAndAcquireBounds())
		{
			FailRequest(CaptureResult::Completion::Failure::SubjectUnavailable);
			return;
		}
		if (!CreateCaptureResources())
		{
			FailRequest(CaptureResult::Completion::Failure::EngineOperationFailed);
			return;
		}
		preparedIteration_ = admittedServiceIterations_;
		phase_ = Phase::WaitingForHdrWarmup;
	}

	/** Marks a failed request terminal only when no submitted scene resource remains outstanding. */
	void BuildingSpriteRenderer::FailRequest(CaptureResult::Completion::Failure failure)
	{
		resultEligible_ = false;
		pendingFailure_ = failure;
		if (sceneWorkSubmitted_)
		{
			phase_ = Phase::RetirementRequired;
			return;
		}
		if (!RetireWithoutSubmittedScene())
		{
			phase_ = Phase::RetirementRequired;
			return;
	}
		completion_.Error = failure;
		completion_.Result = CaptureResult::Completion::Status::Failed;
		phase_ = Phase::Terminal;
	}

	/** Captures one scene and retains all connected resources until BM-07 retires its work. */
	bool BuildingSpriteRenderer::SubmitCaptureScene()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		DurationScope durationScope(diagnostics_.CaptureSceneSubmission);
#endif
		if (!captureComponent_ || !captureComponentRegistered_ || !IsGameThread())
		{
			return false;
		}
		if (!BuildingSpriteReadback::InitializeNativeCapture())
		{
			return false;
		}
		hdrReadback_.ClearGpuCompletionAcknowledgement();
		finalReadback_.ClearGpuCompletionAcknowledgement();
		sceneWorkSubmitted_ = true;
		captureComponent_->CaptureScene();
		return true;
	}

	/** Unregisters and destroys one capture or light component before world cleanup. */
	bool BuildingSpriteRenderer::DestroyComponent(SDK::UActorComponent* component)
	{
		if (!component)
		{
			return true;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->player.destroyComponent)
		{
			return false;
		}
		nativeApi->player.destroyComponent(component, false);
		return true;
	}

	/** Destroys one actor before private-world cleanup. */
	bool BuildingSpriteRenderer::DestroyActor(SDK::AActor*& actor)
	{
		if (!actor || actorDestroyFailed_)
		{
			return !actor;
		}
		const auto* nativeApi = MiniMapNative::Get();
		if (!nativeApi || !nativeApi->world.destroyActor)
		{
			return false;
		}
		if (!nativeApi->world.destroyActor(reinterpret_cast<std::uintptr_t>(actor), false, false))
		{
			actorDestroyFailed_ = true;
			return false;
		}
		return true;
	}

	/** Applies the established show flags, gamma, target format, and non-mipped target settings. */
	bool BuildingSpriteRenderer::ConfigureShowFlagsAndTarget(bool finalColor)
	{
		if (!g_captureFieldOffsets.IsValid || !renderTarget_ || !captureComponent_)
		{
			return false;
		}
		static_assert(std::is_trivially_destructible_v<SDK::FEngineShowFlagsSetting>);
		const wchar_t* flagNames[] = {L"Fog", L"Atmosphere", L"VolumetricFog", L"Cloud", L"MotionBlur", L"TemporalAA",
			L"AntiAliasing", L"PostProcessing", L"Bloom", L"EyeAdaptation", L"Lighting", L"DirectLighting",
			L"Diffuse", L"Specular", L"DynamicShadows", L"Tonemapper"};
		SDK::FEngineShowFlagsSetting flags[16]{};
		for (int flagIndex = 0; flagIndex < 16; ++flagIndex)
		{
			flags[flagIndex].ShowFlagName = SDK::FString(flagNames[flagIndex]);
			flags[flagIndex].Enabled = (flagIndex >= 10 && flagIndex < 15) ||
				(finalColor && (flagIndex == 7 || flagIndex == 15));
		}
		SDK::TArray<SDK::FEngineShowFlagsSetting> settings(flags, 16, 16);
		captureComponent_->SetShowFlagSettings(settings);
		*MiniMap::MapRuntimeAccess::Field<float>(renderTarget_, g_captureFieldOffsets.Properties[
			static_cast<std::size_t>(CaptureFieldOffsets::Property::TargetGamma)]) =
			finalColor ? 2.2f : 1.0f;
		const auto& autoMips = g_captureFieldOffsets.BitFields[
			static_cast<std::size_t>(CaptureFieldOffsets::BitField::AutoGenerateMips)];
		MiniMap::MapRuntimeAccess::SetBit(renderTarget_, autoMips.Offset, autoMips.Mask, false);
		const auto& supportsUav = g_captureFieldOffsets.BitFields[
			static_cast<std::size_t>(CaptureFieldOffsets::BitField::SupportsUAV)];
		MiniMap::MapRuntimeAccess::SetBit(renderTarget_, supportsUav.Offset, supportsUav.Mask, false);
		*MiniMap::MapRuntimeAccess::Field<SDK::FLinearColor>(renderTarget_, g_captureFieldOffsets.Properties[
			static_cast<std::size_t>(CaptureFieldOffsets::Property::ClearColor)]) = SDK::FLinearColor(0, 0, 0, 1);
		return true;
	}
}

#endif // MODLOADER_CLIENT_BUILD
