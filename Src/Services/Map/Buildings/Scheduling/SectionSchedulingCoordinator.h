// Owns multi-viewport Section demand and delegates Section work to one scheduler.
#pragma once

#include <chrono>
#include <cstdint>
#include <cstddef>
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <array>
#endif
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "BuildingScheduler.h"
#include <MiniMapLib/Services/Map/Buildings/BuildingMapPerformanceDiagnostics.h>
#include <MiniMapLib/Services/Map/Buildings/Rendering/SectionRendering.h>
#endif

namespace Services::Map::Buildings
{
	class BuildingMapService;
	class BuildingMapSection;
	class BuildingCandidatePublication;
}

namespace Services::Map::Buildings::Capture
{
	class BuildingSpriteRenderer;
}

namespace Services::Map::Buildings::Cache
{
	class SpriteSourceManager;
}

namespace Services::Map::Buildings::Visuals
{
	struct BuildingVisualsTerminalOmissionSummary;
}

namespace Services::Map::Buildings::Scheduling
{
	class SectionScheduler;

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
	/** Numeric interval report for coordinator-owned V2 Section scheduling work. */
	struct SectionSchedulingDiagnosticsSnapshot
	{
		/** Repeated elapsed CPU wall-time aggregate; MeanMs is derived by the reporter. */
		struct Duration
		{
			std::uint64_t Samples = 0;
			double TotalMs = 0.0;
			double MaxMs = 0.0;

			/** Adds one elapsed CPU wall-time sample to this numeric aggregate. */
			void Add(double elapsedMs) noexcept
			{
				++Samples;
				TotalMs += elapsedMs;
				if (elapsedMs > MaxMs)
				{
					MaxMs = elapsedMs;
				}
			}
		};

		/** Numeric evidence for the slowest measured incremental Section slice. */
		struct WorstSectionSlice
		{
			bool Present = false;
			std::int64_t GridX = 0;
			std::int64_t GridY = 0;
			double ElapsedMs = 0.0;
			std::size_t WorkUnitsConsumed = 0;
			std::uint8_t AdvancementState = 0;
			BuildingMapPerformanceDiagnostics::PreparationVisitAttribution TaggedOperations;
		};

		double IntervalMs = 0.0;
		Duration CoordinatorAdvancement;
		Duration SpriteAcquisitionAdvancement;
		Duration SourceSelection;
		Duration SectionSlice;
		Duration ScenePreparation;
		Duration NumericalRendering;
		Duration DestinationConstruction;
		Duration OrdinarySprites;
		Duration OcclusionIndexPreparation;
		Duration SplineDrawing;
		Duration OverlaySprites;
		Duration DestinationFinalization;
		Duration TransparencyCheck;
		Duration ImageAdoption;
		std::uint64_t AdvancementCalls = 0;
		std::uint64_t SectionSlicesAttempted = 0;
		std::uint64_t WorkUnitsConsumed = 0;
		std::uint64_t PendingResults = 0;
		std::uint64_t WaitingForResourcesResults = 0;
		std::uint64_t RestartRequiredResults = 0;
		std::uint64_t AttemptFinishedResults = 0;
		std::uint64_t SuccessfulImageCommits = 0;
		std::uint64_t SuccessfulEmptyCommits = 0;
		std::uint64_t FailedTerminalAttempts = 0;
		/** Counts advancements that cross their selected allowance in cumulative coordinator time. */
		std::uint64_t CumulativeAllowanceCrossingEvents = 0;
		/** Counts advancements that increase cumulative execution beyond their selected allowance. */
		std::uint64_t CumulativeExecutionOverrunEvents = 0;
		/** Adds newly accumulated execution above the allowance selected for each advancement. */
		double CumulativeExecutionOverrunMs = 0.0;
		/** Largest cumulative execution overrun measured against an advancement's selected allowance. */
		double MaximumCumulativeExecutionOverrunMs = 0.0;
		/** Counts calls selecting the larger interactive nominal allowance. */
		std::uint64_t InteractiveAllowanceCalls = 0;
		std::uint64_t NoLongerEligibleCoordinates = 0;
		std::uint64_t SourceSelectionMisses = 0;
		std::array<std::uint64_t, 4> CommitStatusCounts{};
		std::array<std::uint64_t, 8> SceneReadinessCounts{};
		std::array<std::uint64_t, 7> NumericalStatusCounts{};
		std::uint64_t ExistingImagesRemoved = 0;
		std::uint64_t ImageChangeNotificationsSent = 0;
		WorstSectionSlice WorstSlice;
		BuildingMapPerformanceDiagnostics::PreparationVisitAttribution IntervalOperations;
	};
#endif

	/** Tracks deduplicated Section work required by active viewports.
	 * It owns one SectionScheduler but neither Section objects nor per-Section render state.
	 * Waiting coordinates persist until demand is withdrawn or an explicit completed-work report
	 * removes them. Its serialized Section advancement incrementally processes waiting Sections.
	 * The renderer's lifecycle callback advances native request retirement independently of Section work.
	 * BuildingMapService invokes bounded Section advancement on the serialized game-thread path.
	 */
	class SectionSchedulingCoordinator final
	{
	public:
		/** Identifies a signed 64-bit cell in the service-owned row-major Section grid. */
		struct SectionCoordinate
		{
			/** Signed grid column, increasing rightward. */
			std::int64_t GridX = 0;
			/** Signed grid row, increasing downward. */
			std::int64_t GridY = 0;

			/** Orders coordinate keys for set storage only; it does not assign processing priority. */
			bool operator<(const SectionCoordinate& other) const noexcept;
		};

		/** Service-owned pending publications keyed by their exact grid cell. */
		using SectionPublicationBatch = std::map<
			std::pair<std::int64_t, std::int64_t>,
			std::shared_ptr<const ::Services::Map::Buildings::BuildingCandidatePublication>>;

		/** Creates the owned SectionScheduler from service-validated immutable map settings.
		 * @param sectionSizeMapUnits Width and height of each square Section in map units.
		 * @param sectionResolutionPixels Width and height of the future Section image in pixels.
		 * @param spriteCaptureDensityPixelsPerMapUnit Pixels per map unit used for sprite capture processing.
		 * @param buildingsCacheDirectory Service-validated absolute sprite-cache directory.
		 */
		SectionSchedulingCoordinator(
			double sectionSizeMapUnits,
			std::uint32_t sectionResolutionPixels,
			double spriteCaptureDensityPixelsPerMapUnit,
			std::filesystem::path buildingsCacheDirectory,
			Cache::SpriteSourceManager* spriteSourceManager);
		SectionSchedulingCoordinator(const SectionSchedulingCoordinator&) = delete;
		SectionSchedulingCoordinator& operator=(const SectionSchedulingCoordinator&) = delete;
		SectionSchedulingCoordinator(SectionSchedulingCoordinator&&) = delete;
		SectionSchedulingCoordinator& operator=(SectionSchedulingCoordinator&&) = delete;
		/** Destroys the owned SectionScheduler before coordinator bookkeeping is destroyed. */
		~SectionSchedulingCoordinator();

		/** Replaces one viewport's half-open grid demand and updates the deduplicated waiting set.
		 * @param firstGridX Inclusive first signed grid column.
		 * @param firstGridY Inclusive first signed grid row.
		 * @param endGridX Exclusive end signed grid column.
		 * @param endGridY Exclusive end signed grid row.
		 * @return True when the nonempty half-open range is valid.
		 */
		bool AddViewportDemand(
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			bool renderSectionImages);

		/** Applies only the difference between the viewport's previous and accepted new ranges.
		 * @param previousFirstGridX Previous inclusive first column.
		 * @param previousFirstGridY Previous inclusive first row.
		 * @param previousEndGridX Previous exclusive end column.
		 * @param previousEndGridY Previous exclusive end row.
		 * @param nextFirstGridX Accepted new inclusive first column.
		 * @param nextFirstGridY Accepted new inclusive first row.
		 * @param nextEndGridX Accepted new exclusive end column.
		 * @param nextEndGridY Accepted new exclusive end row.
		 * @param buildingMapService Service used to reset state only on existing Sections whose demand ends.
		 * @return True when both ranges are valid nonempty half-open rectangles.
		 */
		bool ChangeViewportDemand(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::int64_t previousFirstGridX,
			std::int64_t previousFirstGridY,
			std::int64_t previousEndGridX,
			std::int64_t previousEndGridY,
			std::int64_t nextFirstGridX,
			std::int64_t nextFirstGridY,
			std::int64_t nextEndGridX,
			std::int64_t nextEndGridY,
			bool renderSectionImages);
		/** Reorders affected demand ranges using live viewport geometry.
		 * @param buildingMapService Service whose registered viewport rectangles define demand centers.
		 * @param firstGridX Inclusive X of the prior viewport range.
		 * @param firstGridY Inclusive Y of the prior viewport range.
		 * @param endGridX Exclusive X of the prior viewport range.
		 * @param endGridY Exclusive Y of the prior viewport range.
		 * @param currentFirstGridX Inclusive X of the current viewport range.
		 * @param currentFirstGridY Inclusive Y of the current viewport range.
		 * @param currentEndGridX Exclusive X of the current viewport range.
		 * @param currentEndGridY Exclusive Y of the current viewport range.
		 */
		void UpdateViewportSchedulingPriority(
			const ::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			std::int64_t currentFirstGridX,
			std::int64_t currentFirstGridY,
			std::int64_t currentEndGridX,
			std::int64_t currentEndGridY);

		/** Withdraws one viewport's existing half-open range and preserves overlapping demand.
		 * @param buildingMapService Service whose existing Sections may have unfinished state to reset.
		 * @param firstGridX Inclusive first signed grid column.
		 * @param firstGridY Inclusive first signed grid row.
		 * @param endGridX Exclusive end signed grid column.
		 * @param endGridY Exclusive end signed grid row.
		 */
		void WithdrawViewportDemand(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			bool renderSectionImages);
		/** Clears demand and unfinished state from existing service-owned Sections.
		 * @param buildingMapService Service whose Sections own the state being released.
		 */
		void ClearViewportDemand(::Services::Map::Buildings::BuildingMapService& buildingMapService) noexcept;

		/** Requeues demanded work after a Section dependency changes.
		 * @param coordinate Signed service-grid coordinate requiring regeneration.
		 */
		void RequestSectionWork(const SectionCoordinate& coordinate);

		/** Delegates the existing acquisition-session start to the owned scheduler.
		 * @return True when the owned BuildingScheduler establishes that session.
		 */
		bool BeginCaptureGameWorldSession();

		/** Clears existing Section render state before stopping acquisition resources.
		 * @param buildingMapService Service whose Sections own unfinished rendering state.
		 */
		void StopCaptureGameWorldSession(::Services::Map::Buildings::BuildingMapService& buildingMapService);
		/** Returns the capturer target used by the plugin's direct engine callback. */
		Capture::BuildingSpriteRenderer* GetCapturerLifecycleTarget() noexcept;
		/** Delegates explicit building-cache clearing to the owned SectionScheduler.
		 * @return True when the configured Buildings subtree is cleared without error.
		 */
		bool ClearCache();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		/** Hands off one completed nonempty interval and resets only diagnostic aggregates. */
		bool TakeDiagnosticsSnapshot(SectionSchedulingDiagnosticsSnapshot& output) noexcept;
		/** Forwards the independent BuildingScheduler acquisition interval without combining it.
		 * @param output Receives the completed sprite-acquisition interval when due.
		 * @return True when the SectionScheduler forwards a completed interval.
		 */
		bool TakeSpriteAcquisitionDiagnosticsSnapshot(
			BuildingScheduler::DiagnosticsSnapshot& output) noexcept;
#endif

	private:
		friend class ::Services::Map::Buildings::BuildingMapService;
		/** Reports one Section-job state and diagnostic work counts for that advancement. */
		struct IncrementalSectionAdvanceResult
		{
			enum class State
			{
				Pending,
				WaitingForResources,
				TerminalFailure,
				RestartRequired,
				AttemptFinished
			};

			State CurrentState = State::Pending;
			std::size_t WorkUnitsConsumed = 0;
			bool AwaitingImageDemand = false;
			bool HasUnattemptedSprites = false;
			bool HasSpriteRetries = false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			bool HasSceneReadiness = false;
			std::uint8_t SceneReadiness = 0;
			bool HasCommitStatus = false;
			std::uint8_t CommitStatus = 0;
			bool HasNumericalStatus = false;
			std::uint8_t NumericalStatus = 0;
			double ScenePreparationMs = 0.0;
			double NumericalRenderingMs = 0.0;
			double TransparencyCheckMs = 0.0;
			double ImageAdoptionMs = 0.0;
			bool NumericalRenderingInvoked = false;
			bool TransparencyCheckInvoked = false;
			bool ImageAdoptionAttempted = false;
			Visuals::BuildingVisualsPhaseTimings NumericalPhases;
#endif
		};
		/** Collapses existing terminal commit statuses for shared successful-completion handling. */
		enum class SectionCommitOutcome
		{
			Failed,
			ImageCommitted,
			EmptyCommitted
		};

		/** Advances sprite acquisition once and shares the service's current tick allowance across waiting Sections.
		 * @param buildingMapService Service-owned Section/source and frame-budget provider.
		 * @param publications Service-owned selected publications, copied into local owners before job advancement.
		 * @param interactiveScheduling Temporarily selects the larger deadline from the same tick anchor.
		 */
		void AdvanceWaitingSections(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionPublicationBatch& publications,
			bool interactiveScheduling);
		/** Starts a fresh allowance only when the service-owned tick identity advances. */
		void InitializeTickBudget(
			const ::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::chrono::steady_clock::time_point allowanceStarted);
		/** Selects one nominal deadline from the retained first-advancement tick anchor. */
		void ApplyTickSchedulingPreference(bool interactiveScheduling) noexcept;
		/** Restores the ordinary deadline when one coordinator advancement scope ends. */
		class ScopedTickSchedulingPreference final
		{
		public:
			/** Applies the selected allowance until this coordinator-call scope exits. */
			ScopedTickSchedulingPreference(
				SectionSchedulingCoordinator& coordinator,
				bool interactiveScheduling) noexcept;
			/** Restores the ordinary deadline without changing consumed time. */
			~ScopedTickSchedulingPreference() noexcept;

			ScopedTickSchedulingPreference(const ScopedTickSchedulingPreference&) = delete;
			ScopedTickSchedulingPreference& operator=(const ScopedTickSchedulingPreference&) = delete;

		private:
			SectionSchedulingCoordinator& coordinator_;
		};
		/** Advances the single existing sprite-acquisition path once for this coordinator call. */
		void AdvanceSpriteAcquisitionOnce();

		/** Groups the existing waiting set by the next runnable stage or external dependency. */
		enum class WaitingKind
		{
			InitialSprites,
			Continuation,
			AwaitingPublication,
			AwaitingSourceChange
		};
		/** One ready indexed entry ordered by phase, spatial priority and coordinate. */
		struct WaitingSection
		{
			WaitingKind Kind;
			std::uint64_t EligibleTick = 0;
			double DistanceSquared = 0.0;
			bool ContainsViewportCenter = false;
			SectionCoordinate Coordinate{};
			/** Compares phase and deterministic viewport-center-outward priority. */
			bool operator<(const WaitingSection& other) const noexcept;
		};
		/** One retry waiter kept outside the ready set until its controller tick arrives. */
		struct DeferredWaitingSection
		{
			WaitingSection Section;
			/** Orders promotion by eligibility tick, then by the ready queue's deterministic priority. */
			bool operator<(const DeferredWaitingSection& other) const noexcept;
		};
		using DeferredWaitingSections = std::set<DeferredWaitingSection>;
		using WaitingSections = std::set<WaitingSection>;

		/** Updates a demanded coordinate at the selected-publication boundary. Null parks it until reselection. */
		void RecordSelectedPublication(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate,
			const ::Services::Map::Buildings::BuildingCandidatePublication* publication,
			bool selectionChanged);
		/** Inserts or rekeys the coordinate's one waiting entry, reusing its node where possible. */
		void SetWaitingSection(const SectionCoordinate& coordinate, WaitingKind kind, std::uint64_t eligibleTick = 0);
		/** Recomputes priority keys for demanded coordinates in a changed half-open rectangle.
		 * @param buildingMapService Service supplying current viewport geometry.
		 * @param firstGridX Inclusive first Section column.
		 * @param firstGridY Inclusive first Section row.
		 * @param endGridX Exclusive end Section column.
		 * @param endGridY Exclusive end Section row.
		 */
		void RefreshSchedulingPriorities(
			const ::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY);
		/** Promotes deferred retry waiters whose eligibility tick has arrived. */
		void PromoteEligibleSections();
		/** Removes the coordinate's waiting entry without changing viewport references. */
		void RemoveWaitingSection(const SectionCoordinate& coordinate) noexcept;
		/** Selects the nearest eligible initial-sprite or continuation Section. */
		WaitingSections::const_iterator SelectNextWaitingSection();
		/** Advances runnable entries using the existing shared deadline and Section-owned jobs. */
		void AdvanceWaitingSectionSlices(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionPublicationBatch& publications);
		/** Advances one waiting entry against its selected publication and updates its scheduling state. */
		void AdvanceOneWaitingSection(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const WaitingSection& waiting,
			const SectionPublicationBatch& publications);
		/** Rotates, defers, parks or removes a visited entry according to the retained job's result. */
		void UpdateWaitingSectionAfterVisit(
			const WaitingSection& waiting,
			const IncrementalSectionAdvanceResult& result);
		/** Tests whether the absolute shared tick deadline leaves any scheduling time. */
		bool IsTickAllowanceAvailable() const noexcept;
		/** Adds one outer coordinator duration to per-tick consumption and returns it for tick correction. */
		double FinalizeTickBudget(
			std::chrono::steady_clock::time_point advancementStarted
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			, bool cumulativeAllowanceAlreadyReached
#endif
			);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		/** Records one actual incremental state and terminal commit evidence in Debug aggregates. */
		void RecordIncrementalDiagnostics(
			const SectionCoordinate& coordinate,
			double sliceElapsedMs,
			const IncrementalSectionAdvanceResult& result,
			const BuildingMapPerformanceDiagnostics::PreparationVisitAttribution& taggedOperations) noexcept;
		/** Adds actual terminal commit and cumulative active-operation phase evidence once. */
		void RecordTerminalAttemptDiagnostics(const IncrementalSectionAdvanceResult& result) noexcept;
		/** Counts only terminal commit and numerical status values. */
		void RecordTerminalStatusDiagnostics(const IncrementalSectionAdvanceResult& result) noexcept;
		/** Adds only durations actually carried by a terminal incremental attempt. */
		void RecordTerminalTimingDiagnostics(const IncrementalSectionAdvanceResult& result) noexcept;
		/** Adds one invoked numerical phase's cumulative active duration to its interval aggregate. */
		static void AddPhaseDuration(
			const Visuals::BuildingVisualsPhaseTimings::Phase& phase,
			SectionSchedulingDiagnosticsSnapshot::Duration& aggregate) noexcept;
#endif
		/** Advances one selected publication job once from the active center-outward waiting loop.
		 * @param buildingMapService Service-owned Section and immutable spline-policy provider.
		 * @param coordinate Exact signed Section coordinate selected by the coordinator.
		 * @param publicationOwner Selected shared publication retained through this advancement.
		 * @param initialSpritesOnly Whether this visit stops at the initial sprite boundary.
		 * @return Actual job state and diagnostic work counts.
		 */
		IncrementalSectionAdvanceResult AdvanceSelectedSectionJob(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate,
			std::shared_ptr<const ::Services::Map::Buildings::BuildingCandidatePublication> publicationOwner,
			bool initialSpritesOnly);
		/** Advances the job already ensured for this Section and applies its terminal events.
		 * @param buildingMapService Service providing the immutable spline policies.
		 * @param coordinate Exact coordinate of the retained Section job.
		 * @param publicationOwner Exact owner returned by EnsureSectionJob for applied-hash recording.
		 * @param section Service-owned Section whose numerical context remains stable across calls.
		 * @param initialSpritesOnly Whether to yield before spline or completion work.
		 * @return The actual incremental state and work count reported by SectionScheduler.
		 */
		IncrementalSectionAdvanceResult AdvanceRetainedSectionJob(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate,
			const std::shared_ptr<const ::Services::Map::Buildings::BuildingCandidatePublication>& publicationOwner,
			::Services::Map::Buildings::BuildingMapSection& section,
			bool initialSpritesOnly,
			bool renderSectionImages);
		/** Transfers a Section-local drawable change into the service's targeted refresh queue. */
		void PublishGpuPresentationChange(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			::Services::Map::Buildings::BuildingMapSection& section);
		/** Applies existing service, waiting and viewport events for one terminal commit result.
		 * @param buildingMapService Service owning the selected publication and viewport notifications.
		 * @param coordinate Coordinate of the terminal Section attempt.
		 * @param publicationOwner Selected immutable publication whose hash becomes applied on success.
		 * @param outcome Existing terminal status classified as failed, image committed, or empty committed.
		 * @param completedImageRemoved Whether a confirmed-empty commit removed a prior image.
		 */
		void HandleSectionCommitResult(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate,
			const std::shared_ptr<const ::Services::Map::Buildings::BuildingCandidatePublication>& publicationOwner,
			SectionCommitOutcome outcome,
			bool completedImageRemoved);
		/** Logs one bounded warning when terminal spline omissions are first promoted for a Section. */
		void ReportTerminalSplineOmissions(
			const SectionCoordinate& coordinate,
			const ::Services::Map::Buildings::Visuals::BuildingVisualsTerminalOmissionSummary& omissions) const noexcept;

		/** Tests whether one signed coordinate belongs to a half-open rectangular range.
		 * @param firstGridX Inclusive first grid column.
		 * @param firstGridY Inclusive first grid row.
		 * @param endGridX Exclusive end grid column.
		 * @param endGridY Exclusive end grid row.
		 * @param coordinate Signed grid coordinate to test.
		 * @return True when coordinate lies within both half-open axes.
		 */
		static bool ContainsCoordinate(
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			const SectionCoordinate& coordinate) noexcept;

		/** Validates a nonempty half-open range before applying coordinate deltas. */
		static bool IsValidDemandRange(
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY) noexcept;

		/** Adds each coordinate in a half-open range to aggregate viewport demand. */
		void AddDemandRange(
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			bool renderSectionImages);

		/** Removes each coordinate in a half-open range from aggregate viewport demand. */
		void RemoveDemandRange(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			std::int64_t firstGridX,
			std::int64_t firstGridY,
			std::int64_t endGridX,
			std::int64_t endGridY,
			bool renderSectionImages);

		/** Adds one viewport reference and queues newly demanded incomplete work. */
		void AddDemandCoordinate(const SectionCoordinate& coordinate, bool renderSectionImages);

		/** Removes one viewport reference and cancels work after the final demand leaves. */
		void RemoveDemandCoordinate(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate,
			bool renderSectionImages);
		/** Resets one existing Section's unfinished state without inserting a sparse Section.
		 * @param buildingMapService Service containing the existing Section when one was created.
		 * @param coordinate Coordinate whose state is being cancelled.
		 */
		void CancelSectionJob(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate) noexcept;

		/** Reports whether any active viewport currently requires this coordinate. */
		bool IsDemanded(const SectionCoordinate& coordinate) const noexcept;
		/** Reports whether at least one demanding viewport requests numerical images. */
		bool HasImageDemand(const SectionCoordinate& coordinate) const noexcept;
		/** Releases only image continuation allocations in an existing Section; preserves geometry work. */
		void ReleaseSectionImageContinuation(
			::Services::Map::Buildings::BuildingMapSection& section) noexcept;

		/** Removes completed waiting work and its Section-owned state after a successful commit.
		 * Aggregate demand remains intact.
		 * @param buildingMapService Service whose existing Section state is released.
		 * @param coordinate Signed service-grid coordinate whose image was committed.
		 */
		void RecordSectionCompleted(
			::Services::Map::Buildings::BuildingMapService& buildingMapService,
			const SectionCoordinate& coordinate);
		/** Resets interval counters without changing demand, waiting work, or scheduler state. */
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		void ResetDiagnostics() noexcept;
#endif

		/** Holds one demanded Section's viewport references and its optional waiting-set entry. */
		struct AggregateSectionDemand
		{
			std::size_t ViewportCount = 0;
			std::size_t ImageViewportCount = 0;
			double SchedulingDistanceSquared = 0.0;
			bool ContainsViewportCenter = false;
			std::optional<WaitingSections::iterator> Waiting;
			std::optional<DeferredWaitingSections::iterator> Deferred;
		};
		std::map<SectionCoordinate, AggregateSectionDemand> demandCounts_;
		WaitingSections waitingSections_;
		DeferredWaitingSections deferredWaitingSections_;
		std::uint64_t budgetTickSequence_ = 0;
		double nominalTickBudgetMs_ = 0.0;
		double interactiveTickBudgetMs_ = 0.0;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		/** Current call's nominal allowance for cumulative execution diagnostics, not a deadline. */
		double diagnosticAllowanceMs_ = 0.0;
#endif
		std::chrono::steady_clock::time_point tickAnchor_{};
		std::chrono::steady_clock::time_point ordinaryTickDeadline_{};
		std::chrono::steady_clock::time_point interactiveTickDeadline_{};
		std::chrono::steady_clock::time_point tickDeadline_{};
		std::optional<std::chrono::steady_clock::time_point> lastGpuGeometryPublicationOpportunity_;
		double consumedSchedulingMs_ = 0.0;
		bool budgetTickAvailable_ = false;
		std::unique_ptr<SectionScheduler> sectionScheduler_;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		SectionSchedulingDiagnosticsSnapshot diagnostics_{};
		std::chrono::steady_clock::time_point diagnosticsIntervalStart_{};
#endif
	};
}
