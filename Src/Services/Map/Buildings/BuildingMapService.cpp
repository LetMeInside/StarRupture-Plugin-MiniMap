#if defined(MODLOADER_CLIENT_BUILD)

// Implements service-owned Sections and image residency, viewport source selection, image-change routing, and scheduler lifecycle delegation.
#include "BuildingMapService.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include "BuildingMapSection.h"
#include "BuildingMapGpuViewport.h"
#include "BuildingMapViewport.h"
#include "Cache/SpriteSourceManager.h"
#include "Scheduling/SectionSchedulingCoordinator.h"
#include <MiniMapLib/Services/Map/Buildings/Visuals/PreparedBuildingGeometry.h>
#include "Services/Runtime.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "Services/Log.h"
#endif

namespace Services::Map::Buildings
{
	/** Validates map/cache settings, copies policies and derives the owned Buildings path. */
	BuildingMapService::BuildingMapService(
		double sectionSizeMapUnits,
		std::uint32_t sectionResolutionPixels,
		double spriteCaptureDensityPixelsPerMapUnit,
		std::filesystem::path cacheRoot,
		std::span<const SplinePolicy> splinePolicies,
		CollectorFactory collectorFactory)
		: sectionSizeMapUnits_(sectionSizeMapUnits)
		, sectionResolutionPixels_(sectionResolutionPixels)
		, spriteCaptureDensityPixelsPerMapUnit_(spriteCaptureDensityPixelsPerMapUnit)
		, splinePolicies_(splinePolicies.begin(), splinePolicies.end())
		, collectorFactory_(collectorFactory)
	{
		if (!std::isfinite(sectionSizeMapUnits_) || sectionSizeMapUnits_ <= 0.0 ||
			sectionResolutionPixels_ == 0 ||
			!std::isfinite(spriteCaptureDensityPixelsPerMapUnit_) || spriteCaptureDensityPixelsPerMapUnit_ <= 0.0)
		{
			throw std::invalid_argument("Building Map settings require finite positive section size and sprite capture density, and positive resolution.");
		}
		if (collectorFactory_ == nullptr)
		{
			throw std::invalid_argument("Building Map requires a collector factory.");
		}
		if (cacheRoot.empty())
		{
			throw std::invalid_argument("Building Map requires an absolute MiniMap cache root.");
		}
		cacheRoot.make_preferred();
		cacheRoot = cacheRoot.lexically_normal();
		if (!cacheRoot.is_absolute())
		{
			throw std::invalid_argument("Building Map requires an absolute MiniMap cache root.");
		}
		std::filesystem::path buildingsCacheDirectory = cacheRoot / L"Buildings";
		spriteSourceManager_.reset(new Cache::SpriteSourceManager(buildingsCacheDirectory, MiniMap::Services::TryTextures()));
		sectionSchedulingCoordinator_.reset(new Scheduling::SectionSchedulingCoordinator(
			sectionSizeMapUnits_,
			sectionResolutionPixels_,
			spriteCaptureDensityPixelsPerMapUnit_,
			std::move(buildingsCacheDirectory),
			spriteSourceManager_.get()));
	}

	/** Creates one caller-owned collector through the plugin-supplied factory. */
	std::unique_ptr<IBuildingCollector> BuildingMapService::CreateCollector() const
	{
		return collectorFactory_(sectionSizeMapUnits_);
	}

	/** Delegates explicit cache invalidation through the owned scheduler hierarchy. */
	bool BuildingMapService::ClearCache()
	{
		return sectionSchedulingCoordinator_ != nullptr &&
			sectionSchedulingCoordinator_->ClearCache();
	}

	/** Provides the service-owned atlas manager as a read-only viewport dependency. */
	const Cache::SpriteSourceManager* BuildingMapService::PublishedSpriteAtlas() const noexcept
	{
		return spriteSourceManager_.get();
	}

	/** Starts a gameplay session against the renderer already owned by the service. */
	bool BuildingMapService::StartGameSession(
		double mapWidthMapUnits,
		double mapHeightMapUnits)
	{
		if (!std::isfinite(mapWidthMapUnits) || !std::isfinite(mapHeightMapUnits) ||
			mapWidthMapUnits <= 0.0 || mapHeightMapUnits <= 0.0 ||
			mapWidthMapUnits_ != 0.0 || mapHeightMapUnits_ != 0.0)
		{
			return false;
		}
		if (!BeginCaptureGameWorldSession())
		{
			return false;
		}
	#if defined(_DEBUG)
		if (spriteSourceManager_ != nullptr)
		{
			spriteSourceManager_->BeginAtlasExportSession();
		}
	#endif
	#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		BuildingMapPerformanceDiagnostics::ResetSession();
		if (spriteSourceManager_ != nullptr)
		{
			spriteSourceManager_->BeginDiagnosticsSession();
		}
	#endif
		mapWidthMapUnits_ = mapWidthMapUnits;
		mapHeightMapUnits_ = mapHeightMapUnits;
		return true;
	}

	/** Stops one gameplay session and clears its viewport/demand/Section state without waiting. */
	bool BuildingMapService::StopGameSession()
	{
		if (mapWidthMapUnits_ == 0.0 && mapHeightMapUnits_ == 0.0)
		{
			if (spriteSourceManager_ != nullptr)
			{
				spriteSourceManager_->DrainRetiredTextures();
				return !spriteSourceManager_->HasPendingTextureRetirement();
			}
			return true;
		}
		StopCaptureGameWorldSession();
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			if (auto* gpuViewport = dynamic_cast<BuildingMapGpuViewport*>(viewportEntry.second))
			{
				gpuViewport->ClearPresentationSnapshot();
			}
			viewportEntry.second->InvalidateService();
		}
		if (spriteSourceManager_ != nullptr)
		{
			spriteSourceManager_->ReleaseAtlasTexture();
			spriteSourceManager_->DrainRetiredTextures();
		}
		viewportsByHandle_.clear();
		gpuPresentationChangedSections_.clear();
		gpuGeometryChangeSequence_ = 0;
		gpuGeometryPublicationBatchBoundary_.reset();
		gpuGeometryPublicationBatchConsumed_ = false;
		gpuPresentationSnapshotChangedSections_.clear();
		gpuGeometryPublicationCursor_.reset();
		gpuViewportRangesChanged_.clear();
		observedAcquisitionHashes_.clear();
		appliedSectionHashes_.clear();
		pendingSectionPublications_.clear();
		sectionHashRechecksRequested_.clear();
		if (sectionSchedulingCoordinator_ != nullptr)
		{
			sectionSchedulingCoordinator_->ClearViewportDemand(*this);
		}
		sections_.clear();
		sectionImageResidencyReconciliationPending_ = false;
		mapWidthMapUnits_ = 0.0;
		mapHeightMapUnits_ = 0.0;
		return spriteSourceManager_ == nullptr ||
			!spriteSourceManager_->HasPendingTextureRetirement();
	}

	/** Advances the game-thread tick estimator and emits one completed Debug aggregate when due.
	 * @param engineDeltaSeconds Engine-provided delta recorded only as diagnostic input.
	 */
	void BuildingMapService::OnGameTick(float engineDeltaSeconds) noexcept
	{
		frameBudgetController_.OnTick(static_cast<double>(engineDeltaSeconds));
		if (spriteSourceManager_ != nullptr)
		{
			spriteSourceManager_->DrainRetiredTextures();
		}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		Coordination::FrameBudgetController::DiagnosticsSnapshot diagnostics;
		if (frameBudgetController_.TakeDiagnosticsSnapshot(diagnostics))
		{
			if (MiniMap::Services::ILog* log = MiniMap::Services::TryLog())
			{
				MiniMap::Services::Logf(
					*log,
					MiniMap::Services::Level::Info,
					"MiniMap: BuildingMap tick_budget intervalMs=%.1f ticks=%llu intervals={valid:%llu rejected:%llu meanMs:%.3f maxMs:%.3f} engineDeltaMeanSec=%.6f smoothedTickMs=%.3f observedTPS=%.2f tickCorrectionMs={raw:%.3f corrected:%.3f schedulingRemoved:%.3f correctedSmoothed:%.3f} ordinaryNominalBudgetMs={mean:%.3f max:%.3f latest:%.3f} schedulingAdvancements={maxPerTick:%llu multipleTicks:%llu}",
					diagnostics.IntervalDurationMs,
					static_cast<unsigned long long>(diagnostics.ProcessingTickCount),
					static_cast<unsigned long long>(diagnostics.ValidObservedIntervalCount),
					static_cast<unsigned long long>(diagnostics.RejectedIntervalCount),
					diagnostics.MeanValidTickIntervalMs,
					diagnostics.MaximumValidTickIntervalMs,
					diagnostics.MeanEngineDeltaSeconds,
					diagnostics.LatestSmoothedTickIntervalMs,
					diagnostics.LatestObservedTPS,
					diagnostics.LatestRawTickIntervalMs,
					diagnostics.LatestCorrectedTickIntervalMs,
					diagnostics.LatestSchedulingTimeRemovedMs,
					diagnostics.LatestCorrectedSmoothedTickIntervalMs,
					diagnostics.MeanNominalBudgetMs,
					diagnostics.MaximumNominalBudgetMs,
					diagnostics.LatestNominalBudgetMs,
					static_cast<unsigned long long>(diagnostics.MaximumSchedulingAdvancementsInOneTick),
					static_cast<unsigned long long>(diagnostics.TicksWithMultipleAdvancements));
			}
		}
#endif
	}

	/** Returns the persistent renderer without processing its private lifecycle state. */
	Capture::BuildingSpriteRenderer* BuildingMapService::GetCapturerLifecycleTarget() noexcept
	{
		return sectionSchedulingCoordinator_ != nullptr
			? sectionSchedulingCoordinator_->GetCapturerLifecycleTarget()
			: nullptr;
	}

	/** Returns the active gameplay map width without modifying service state. */
	double BuildingMapService::GetMapWidthMapUnits() const noexcept
	{
		return mapWidthMapUnits_;
	}

	/** Returns the active gameplay map height without modifying service state. */
	double BuildingMapService::GetMapHeightMapUnits() const noexcept
	{
		return mapHeightMapUnits_;
	}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
	/** Delegates one completed numeric interval to the coordinator that owns its aggregates. */
	bool BuildingMapService::TakeSectionSchedulingDiagnosticsSnapshot(
		Scheduling::SectionSchedulingDiagnosticsSnapshot& output) noexcept
	{
		return sectionSchedulingCoordinator_ != nullptr &&
			sectionSchedulingCoordinator_->TakeDiagnosticsSnapshot(output);
	}

	/** Delegates the independent sprite-acquisition interval without owning its measurements. */
	bool BuildingMapService::TakeSpriteAcquisitionDiagnosticsSnapshot(
		Scheduling::BuildingScheduler::DiagnosticsSnapshot& output) noexcept
	{
		return sectionSchedulingCoordinator_ != nullptr &&
			sectionSchedulingCoordinator_->TakeSpriteAcquisitionDiagnosticsSnapshot(output);
	}

	/** Forwards one interval of atlas costs and outcomes from the service-owned manager. */
	bool BuildingMapService::TakeSpriteAtlasDiagnosticsSnapshot(
		Cache::SpriteAtlasDiagnosticsSnapshot& output) noexcept
	{
		return spriteSourceManager_ != nullptr && spriteSourceManager_->TakeDiagnosticsSnapshot(output);
	}
#endif

	/** Invalidates all outstanding viewports before releasing service-owned sections. */
	BuildingMapService::~BuildingMapService()
	{
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			if (auto* gpuViewport = dynamic_cast<BuildingMapGpuViewport*>(viewportEntry.second))
			{
				gpuViewport->ClearPresentationSnapshot();
			}
			viewportEntry.second->InvalidateService();
		}
		viewportsByHandle_.clear();
		gpuPresentationChangedSections_.clear();
		gpuGeometryChangeSequence_ = 0;
		gpuGeometryPublicationBatchBoundary_.reset();
		gpuGeometryPublicationBatchConsumed_ = false;
		gpuPresentationSnapshotChangedSections_.clear();
		gpuGeometryPublicationCursor_.reset();
		gpuViewportRangesChanged_.clear();
	}

	/** Starts gameplay scheduling against the coordinator's persistent renderer. */
	bool BuildingMapService::BeginCaptureGameWorldSession()
	{
		return sectionSchedulingCoordinator_ &&
			sectionSchedulingCoordinator_->BeginCaptureGameWorldSession();
	}

	/** Ends scheduler admission and requests active-request cancellation once. */
	void BuildingMapService::StopCaptureGameWorldSession()
	{
		if (sectionSchedulingCoordinator_ != nullptr)
		{
			sectionSchedulingCoordinator_->StopCaptureGameWorldSession(*this);
		}
	}

	/** Observes acquisition content and supplies batched Section publications to one shared advancement. */
	bool BuildingMapService::AdvanceViewportScheduling(
		std::uint64_t viewportHandle,
		bool interactiveScheduling)
	{
		const auto viewportEntry = viewportsByHandle_.find(viewportHandle);
		if (viewportEntry == viewportsByHandle_.end())
		{
			return false;
		}
		BuildingMapViewport* viewport = viewportEntry->second;
		if (viewport == nullptr || viewport->service_ != this ||
			viewport->viewportHandle_ != viewportHandle || viewport->buildingCollector_ == nullptr)
		{
			return false;
		}
		frameBudgetController_.RecordSchedulingAdvancement();
		if (sectionImageResidencyReconciliationPending_)
		{
			ReconcileSectionImageResidency();
			sectionImageResidencyReconciliationPending_ = false;
		}
		if (sectionSchedulingCoordinator_ != nullptr)
		{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			BuildingMapPerformanceDiagnostics::Timer selection(&BuildingMapPerformanceDiagnostics::Game().PublicationSelection);
#endif
			const bool compareDemandedSectionHashes = ObserveViewportAcquisitionHash(
				viewportHandle,
				*viewport->buildingCollector_);
			const std::set<SectionCoordinate> requestedCoordinates =
				GetSectionRequestCoordinates(*viewport, compareDemandedSectionHashes);
			AcquireSectionPublicationBatches(
				requestedCoordinates,
				viewportHandle,
				compareDemandedSectionHashes);
			ReleasePendingPublicationsAlreadyApplied();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			selection.Finish();
#endif
			sectionSchedulingCoordinator_->AdvanceWaitingSections(
				*this, pendingSectionPublications_, interactiveScheduling);
		}
		if (spriteSourceManager_ != nullptr)
		{
			spriteSourceManager_->FlushAtlasToGPU();
			RefreshGpuPresentationSnapshots(spriteSourceManager_->ConsumePublishedDrawingChange());
			spriteSourceManager_->DrainRetiredTextures();
		}
		return true;
	}

	/** Selects changed or waiting cells, removing CPU-only snapshot work before publication acquisition. */
	std::set<BuildingMapService::SectionCoordinate> BuildingMapService::GetSectionRequestCoordinates(
		const BuildingMapViewport& viewport,
		bool compareViewportDemand)
	{
		std::set<SectionCoordinate> coordinates;
		if (compareViewportDemand)
		{
			AddViewportGridCoordinates(viewport, coordinates);
			for (auto entry = coordinates.begin(); entry != coordinates.end();)
			{
				const SectionCoordinate coordinate = *entry++;
				if (ReleaseCpuSnapshotWork(coordinate))
				{
					coordinates.erase(coordinate);
					continue;
				}
				sectionSchedulingCoordinator_->RequestSectionWork(
					Scheduling::SectionSchedulingCoordinator::SectionCoordinate{
						coordinate.first,
						coordinate.second});
			}
		}
		using Coordinator = Scheduling::SectionSchedulingCoordinator;
		const auto& waiting = sectionSchedulingCoordinator_->waitingSections_;
		auto entry = waiting.lower_bound(Coordinator::WaitingSection{Coordinator::WaitingKind::AwaitingPublication});
		while (entry != waiting.end() && entry->Kind == Coordinator::WaitingKind::AwaitingPublication)
		{
			const auto grid = (entry++)->Coordinate;
			const SectionCoordinate coordinate{grid.GridX, grid.GridY};
			if (ReleaseCpuSnapshotWork(coordinate))
			{
				continue;
			}
			const auto selected = pendingSectionPublications_.find(coordinate);
			if (selected == pendingSectionPublications_.end())
			{
				coordinates.insert(coordinate);
			}
			else
			{
				sectionSchedulingCoordinator_->RecordSelectedPublication(*this, grid, selected->second.get(), false);
			}
		}
		return coordinates;
	}

	/** Observes hash zero as ordinary content by using map presence for initialization. */
	bool BuildingMapService::ObserveViewportAcquisitionHash(
		std::uint64_t viewportHandle,
		const IBuildingCollector& buildingCollector)
	{
		const std::uint64_t acquisitionHash = buildingCollector.AcquisitionHash();
		const auto previousHash = observedAcquisitionHashes_.find(viewportHandle);
		const bool changed = previousHash == observedAcquisitionHashes_.end() || previousHash->second != acquisitionHash;
		observedAcquisitionHashes_[viewportHandle] = acquisitionHash;
		return changed || sectionHashRechecksRequested_.find(viewportHandle) != sectionHashRechecksRequested_.end();
	}

	/** Retains a narrow policy-triggered request until its affected Section batch succeeds. */
	void BuildingMapService::RequestViewportSectionHashRecheck(std::uint64_t viewportHandle)
	{
		const auto viewport = viewportsByHandle_.find(viewportHandle);
		if (viewport != viewportsByHandle_.end() && viewport->second != nullptr)
		{
			sectionHashRechecksRequested_.insert(viewportHandle);
			const auto& range = viewport->second->gridRange_;
			InvalidatePendingPublicationsInRange(
				range.firstX,
				range.firstY,
				range.endX,
				range.endY);
		}
	}

	/** Adds every cell in one viewport's current demanded grid range. */
	void BuildingMapService::AddViewportGridCoordinates(
		const BuildingMapViewport& viewport,
		std::set<SectionCoordinate>& coordinates) const
	{
		for (std::int64_t gridY = viewport.gridRange_.firstY; gridY < viewport.gridRange_.endY; ++gridY)
		{
			for (std::int64_t gridX = viewport.gridRange_.firstX; gridX < viewport.gridRange_.endX; ++gridX)
			{
				coordinates.emplace(gridX, gridY);
			}
		}
	}

	/** Requests sources in viewport order, keeps equal-content owners, and clears unverified entries. */
	void BuildingMapService::AcquireSectionPublicationBatches(
		const std::set<SectionCoordinate>& coordinates,
		std::uint64_t recheckedViewportHandle,
		bool clearRecheckWhenCovered)
	{
		if (coordinates.empty() && !clearRecheckWhenCovered)
		{
			return;
		}
		std::set<SectionCoordinate> selectedCoordinates;
		AcquireSectionPublicationSources(
			coordinates, selectedCoordinates, recheckedViewportHandle, clearRecheckWhenCovered);
		// A skipped CPU source can complete its recheck after later GPU sources supply overlapping cells.
		if (clearRecheckWhenCovered)
		{
			const BuildingMapViewport& viewport = *viewportsByHandle_.at(recheckedViewportHandle);
			const auto& range = viewport.gridRange_;
			if (IsCpuViewportImageSatisfied(viewport, range.firstX, range.firstY, range.endX, range.endY) &&
				AreAllViewportSectionsSelected(viewport, selectedCoordinates))
			{
				sectionHashRechecksRequested_.erase(recheckedViewportHandle);
			}
		}
		for (const SectionCoordinate& coordinate : coordinates)
		{
			if (selectedCoordinates.find(coordinate) == selectedCoordinates.end())
			{
				const auto selected = pendingSectionPublications_.find(coordinate);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
				ReportSectionSelectionTransition(
					coordinate,
					selected != pendingSectionPublications_.end()
						? std::optional{selected->second->ContentHash()} : std::nullopt,
					std::nullopt);
#endif
				const bool selectionChanged = pendingSectionPublications_.erase(coordinate) != 0;
				sectionSchedulingCoordinator_->RecordSelectedPublication(
					*this, {coordinate.first, coordinate.second}, nullptr, selectionChanged);
			}
		}
	}

	/** Selects eligible collector sources without using paused CPU coverage; preserves first-valid-source ordering. */
	void BuildingMapService::AcquireSectionPublicationSources(
		const std::set<SectionCoordinate>& coordinates,
		std::set<SectionCoordinate>& selectedCoordinates,
		std::uint64_t recheckedViewportHandle,
		bool clearRecheckWhenCovered)
	{
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			BuildingMapViewport* viewport = viewportEntry.second;
			if (viewport == nullptr || viewport->service_ != this || viewport->buildingCollector_ == nullptr ||
				viewport->viewportHandle_ != viewportEntry.first)
			{
				continue;
			}
			const auto& range = viewport->gridRange_;
			if (IsCpuViewportImageSatisfied(*viewport, range.firstX, range.firstY, range.endX, range.endY))
			{
				continue;
			}
			AcquireViewportSectionPublicationBatch(
				viewportEntry.first,
				*viewport,
				coordinates,
				selectedCoordinates,
				clearRecheckWhenCovered && viewportEntry.first == recheckedViewportHandle);
		}
	}

	/** Builds exact ordered requests, retains successful immutable results, and preserves failed rechecks. */
	void BuildingMapService::AcquireViewportSectionPublicationBatch(
		std::uint64_t viewportHandle,
		BuildingMapViewport& viewport,
		const std::set<SectionCoordinate>& coordinates,
		std::set<SectionCoordinate>& selectedCoordinates,
		bool clearRecheckWhenCovered)
	{
		std::vector<SectionCoordinate> requestedCoordinates;
		std::vector<BuildingCollectionRegion> requestedRegions;
		const bool completeRequestBatch = BuildViewportSectionRequest(
			viewport,
			coordinates,
			selectedCoordinates,
			requestedCoordinates,
			requestedRegions);
		if (requestedRegions.empty())
		{
			if (!completeRequestBatch)
			{
				sectionHashRechecksRequested_.insert(viewportHandle);
			}
			else if (clearRecheckWhenCovered &&
				AreAllViewportSectionsSelected(viewport, selectedCoordinates))
			{
				sectionHashRechecksRequested_.erase(viewportHandle);
			}
			return;
		}
		std::vector<std::shared_ptr<const BuildingCandidatePublication>> publications;
		if (!TryAcquireSectionPublicationBatch(viewport, requestedRegions, publications))
		{
			sectionHashRechecksRequested_.insert(viewportHandle);
			return;
		}
		RetainSectionPublicationBatch(
			viewportHandle,
			requestedCoordinates,
			requestedRegions,
			publications,
			selectedCoordinates,
			completeRequestBatch,
			clearRecheckWhenCovered);
	}

	/** Converts expected rejected/unavailable collector results into retryable lack of a publication. */
	bool BuildingMapService::TryAcquireSectionPublicationBatch(
		BuildingMapViewport& viewport,
		const std::vector<BuildingCollectionRegion>& requestedRegions,
		std::vector<std::shared_ptr<const BuildingCandidatePublication>>& publications)
	{
		try
		{
			publications = viewport.buildingCollector_->AcquireSectionPublications(requestedRegions);
			return true;
		}
		catch (const SectionPublicationUnavailable&)
		{
			return false;
		}
	}

	/** Rejects broken output correspondence and retains the first valid registered publication per cell. */
	void BuildingMapService::RetainSectionPublicationBatch(
		std::uint64_t viewportHandle,
		const std::vector<SectionCoordinate>& requestedCoordinates,
		const std::vector<BuildingCollectionRegion>& requestedRegions,
		const std::vector<std::shared_ptr<const BuildingCandidatePublication>>& publications,
		std::set<SectionCoordinate>& selectedCoordinates,
		bool completeRequestBatch,
		bool clearRecheckWhenCovered)
	{
		if (publications.size() != requestedCoordinates.size())
		{
			throw std::logic_error("Section publication batch did not preserve request cardinality.");
		}
		RetainSelectedSectionPublications(requestedCoordinates, requestedRegions, publications, selectedCoordinates);
		if (!completeRequestBatch)
		{
			sectionHashRechecksRequested_.insert(viewportHandle);
		}
		else if (clearRecheckWhenCovered && AreAllViewportSectionsSelected(
			*viewportsByHandle_.at(viewportHandle), selectedCoordinates))
		{
			sectionHashRechecksRequested_.erase(viewportHandle);
		}
	}

	/** Retains each winning source and notifies scheduling using the exact selected owner. */
	void BuildingMapService::RetainSelectedSectionPublications(
		const std::vector<SectionCoordinate>& requestedCoordinates,
		const std::vector<BuildingCollectionRegion>& requestedRegions,
		const std::vector<std::shared_ptr<const BuildingCandidatePublication>>& publications,
		std::set<SectionCoordinate>& selectedCoordinates)
	{
		for (std::size_t index = 0; index < publications.size(); ++index)
		{
			const auto& publication = publications[index];
			const BuildingCollectionRegion& expectedRegion = requestedRegions[index];
			const BuildingCollectionRegion& actualRegion = publication != nullptr
				? publication->SectionRegion()
				: expectedRegion;
			if (publication == nullptr || actualRegion.xMapUnits != expectedRegion.xMapUnits ||
				actualRegion.yMapUnits != expectedRegion.yMapUnits ||
				actualRegion.widthMapUnits != expectedRegion.widthMapUnits ||
				actualRegion.heightMapUnits != expectedRegion.heightMapUnits)
			{
				throw std::logic_error("Section publication batch returned a null or mismatched Section.");
			}
			const SectionCoordinate& coordinate = requestedCoordinates[index];
			if (!selectedCoordinates.insert(coordinate).second)
			{
				continue;
			}
			auto [existing, inserted] = pendingSectionPublications_.try_emplace(coordinate, publication);
			const std::optional<std::uint64_t> previousContentHash = inserted
				? std::nullopt
				: std::optional{existing->second->ContentHash()};
			const bool selectionChanged = inserted || *previousContentHash != publication->ContentHash();
			if (selectionChanged)
			{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
				ReportSectionSelectionTransition(
					coordinate, previousContentHash, publication->ContentHash());
#endif
				if (!inserted)
				{
					existing->second = publication;
				}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
				BuildingMapPerformanceDiagnostics::Select(coordinate.first, coordinate.second,
					existing->second->ContentHash(), existing->second->BorrowCandidateData().occurrences.size());
#endif
			}
			sectionSchedulingCoordinator_->RecordSelectedPublication(
				*this, {coordinate.first, coordinate.second}, existing->second.get(), selectionChanged);
		}
	}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
	/** Reports changed or withdrawn source selection alongside its current presentation state. */
	void BuildingMapService::ReportSectionSelectionTransition(
		const SectionCoordinate& coordinate,
		std::optional<std::uint64_t> previousContentHash,
		std::optional<std::uint64_t> nextContentHash) const noexcept
	{
		const BuildingMapSection* section = FindSectionAt(coordinate.first, coordinate.second);
		const bool hasPreparingScene = section != nullptr && section->preparingScene_ != nullptr;
		const bool hasCompletedScene = section != nullptr && section->completedScene_ != nullptr;
		const auto geometry = section != nullptr && section->gpuPresentation_ != nullptr
			? section->gpuPresentation_->PreparedGeometry : nullptr;
		const bool hasDrawablePresentation = geometry != nullptr &&
			(!geometry->OrdinaryTriangles.empty() || !geometry->SplineTriangles.empty() || !geometry->OverlayTriangles.empty());
		if (!previousContentHash.has_value() && !nextContentHash.has_value())
		{
			return;
		}
		if (!previousContentHash.has_value() && !hasDrawablePresentation)
		{
			return;
		}
		const bool gpuDemanded = HasGpuViewportDemand(coordinate);
		const bool sectionDemanded = sectionSchedulingCoordinator_ != nullptr &&
			sectionSchedulingCoordinator_->IsDemanded({coordinate.first, coordinate.second});
		const char* eligibilityReason = "not-incomplete";
		if (hasPreparingScene)
		{
			eligibilityReason = !nextContentHash.has_value() ? "selected-publication-missing" :
				section->preparingScene_->SourceContentHash() != *nextContentHash
					? "source-hash-mismatch" : "still-eligible";
		}
		const bool presentationExcluded = hasDrawablePresentation && hasPreparingScene &&
			(!nextContentHash.has_value() || section->preparingScene_->SourceContentHash() != *nextContentHash);
		const char* event = presentationExcluded ? "snapshot-exclusion" : "source-selection";
		if (auto* log = MiniMap::Services::TryLog())
		{
			MiniMap::Services::Logf(*log, MiniMap::Services::Level::Info,
				"MiniMap: BuildingMapPresentationTrace event=%s grid=(%lld,%lld) previousHash=%s0x%016llx "
				"nextHash=%s0x%016llx previousAbsent=%d nextAbsent=%d preparing=%d completed=%d "
				"gpuPresentation=%d triangles={ordinary:%llu spline:%llu overlay:%llu} "
				"demanded=%d gpuDemanded=%d snapshotEligibility=%s",
				event, static_cast<long long>(coordinate.first), static_cast<long long>(coordinate.second),
				previousContentHash.has_value() ? "" : "unknown/", static_cast<unsigned long long>(previousContentHash.value_or(0)),
				nextContentHash.has_value() ? "" : "absent/", static_cast<unsigned long long>(nextContentHash.value_or(0)),
				previousContentHash.has_value() ? 0 : 1, nextContentHash.has_value() ? 0 : 1,
				hasPreparingScene ? 1 : 0, hasCompletedScene ? 1 : 0, hasDrawablePresentation ? 1 : 0,
				static_cast<unsigned long long>(geometry != nullptr ? geometry->OrdinaryTriangles.size() : 0),
				static_cast<unsigned long long>(geometry != nullptr ? geometry->SplineTriangles.size() : 0),
				static_cast<unsigned long long>(geometry != nullptr ? geometry->OverlayTriangles.size() : 0),
				sectionDemanded ? 1 : 0, gpuDemanded ? 1 : 0, eligibilityReason);
		}
	}
#endif

	/** Releases satisfied CPU snapshots or current scene/image commitments without inventing hashes. */
	void BuildingMapService::ReleasePendingPublicationsAlreadyApplied()
	{
		for (auto pending = pendingSectionPublications_.begin(); pending != pendingSectionPublications_.end();)
		{
			if (IsCpuOnlySnapshotSatisfied(pending->first))
			{
				const SectionCoordinate coordinate = pending->first;
				++pending;
				ReleaseCpuSnapshotWork(coordinate);
				continue;
			}
			const auto applied = appliedSectionHashes_.find(pending->first);
			const BuildingMapSection* section = FindSectionAt(pending->first.first, pending->first.second);
			const std::uint64_t sourceContentHash = pending->second->ContentHash();
			const bool imageIsCurrent = applied != appliedSectionHashes_.end() && applied->second == sourceContentHash;
			const bool sceneIsCurrent = section != nullptr && section->HasCompletedSceneForContentHash(sourceContentHash);
			const bool imageIsRequired = sectionSchedulingCoordinator_->HasImageDemand(
				Scheduling::SectionSchedulingCoordinator::SectionCoordinate{
					pending->first.first,
					pending->first.second});
			if (sceneIsCurrent && (!imageIsRequired || imageIsCurrent))
			{
				sectionSchedulingCoordinator_->RecordSectionCompleted(
					*this,
					Scheduling::SectionSchedulingCoordinator::SectionCoordinate{
						pending->first.first,
						pending->first.second});
				pending = pendingSectionPublications_.erase(pending);
				continue;
			}
			++pending;
		}
	}

	/** Releases pending immutable values in a viewport range whose source selection may change. */
	void BuildingMapService::InvalidatePendingPublicationsInRange(
		std::int64_t firstGridX,
		std::int64_t firstGridY,
		std::int64_t endGridX,
		std::int64_t endGridY)
	{
		for (std::int64_t gridY = firstGridY; gridY < endGridY; ++gridY)
		{
			for (std::int64_t gridX = firstGridX; gridX < endGridX; ++gridX)
			{
				const SectionCoordinate coordinate{gridX, gridY};
				InvalidateSelectedSectionPublication(coordinate);
			}
		}
	}

	/** Invalidates cells leaving one viewport without touching the old/new intersection. */
	void BuildingMapService::InvalidateDepartedViewportPublications(
		std::int64_t previousFirstGridX,
		std::int64_t previousFirstGridY,
		std::int64_t previousEndGridX,
		std::int64_t previousEndGridY,
		std::int64_t nextFirstGridX,
		std::int64_t nextFirstGridY,
		std::int64_t nextEndGridX,
		std::int64_t nextEndGridY)
	{
		for (std::int64_t gridY = previousFirstGridY; gridY < previousEndGridY; ++gridY)
		{
			for (std::int64_t gridX = previousFirstGridX; gridX < previousEndGridX; ++gridX)
			{
				const SectionCoordinate coordinate{gridX, gridY};
				if (coordinate.first >= nextFirstGridX && coordinate.first < nextEndGridX &&
					coordinate.second >= nextFirstGridY && coordinate.second < nextEndGridY)
				{
					continue;
				}
				InvalidateSelectedSectionPublication(coordinate);
			}
		}
	}

	/** Withdraws selection and leaves any demanded job dormant until a source is selected again. */
	void BuildingMapService::InvalidateSelectedSectionPublication(const SectionCoordinate& coordinate)
	{
		const auto selected = pendingSectionPublications_.find(coordinate);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		ReportSectionSelectionTransition(
			coordinate,
			selected != pendingSectionPublications_.end()
				? std::optional{selected->second->ContentHash()} : std::nullopt,
			std::nullopt);
#endif
		const bool selectionChanged = pendingSectionPublications_.erase(coordinate) != 0;
		if (sectionSchedulingCoordinator_ != nullptr)
		{
			const Scheduling::SectionSchedulingCoordinator::SectionCoordinate grid{coordinate.first, coordinate.second};
			sectionSchedulingCoordinator_->RequestSectionWork(grid);
			sectionSchedulingCoordinator_->RecordSelectedPublication(*this, grid, nullptr, selectionChanged);
		}
	}

	/** Preserves request/output alignment while rejecting unrepresentable grid rectangles. */
	bool BuildingMapService::BuildViewportSectionRequest(
		const BuildingMapViewport& viewport,
		const std::set<SectionCoordinate>& coordinates,
		const std::set<SectionCoordinate>& selectedCoordinates,
		std::vector<SectionCoordinate>& requestedCoordinates,
		std::vector<BuildingCollectionRegion>& requestedRegions) const
	{
		bool completeRequestBatch = true;
		for (const SectionCoordinate& coordinate : coordinates)
		{
			if (coordinate.first < viewport.gridRange_.firstX || coordinate.first >= viewport.gridRange_.endX ||
				coordinate.second < viewport.gridRange_.firstY || coordinate.second >= viewport.gridRange_.endY)
			{
				continue;
			}
			if (selectedCoordinates.find(coordinate) != selectedCoordinates.end())
			{
				continue;
			}
			BuildingCollectionRegion region{};
			if (!TryCreateSectionRegion(coordinate.first, coordinate.second, region))
			{
				completeRequestBatch = false;
				continue;
			}
			requestedCoordinates.push_back(coordinate);
			requestedRegions.push_back(region);
		}
		return completeRequestBatch;
	}

	/** Checks whether this acquisition pass selected every Section in one viewport range. */
	bool BuildingMapService::AreAllViewportSectionsSelected(
		const BuildingMapViewport& viewport,
		const std::set<SectionCoordinate>& selectedCoordinates) const
	{
		for (std::int64_t gridY = viewport.gridRange_.firstY; gridY < viewport.gridRange_.endY; ++gridY)
		{
			for (std::int64_t gridX = viewport.gridRange_.firstX; gridX < viewport.gridRange_.endX; ++gridX)
			{
				const SectionCoordinate coordinate{gridX, gridY};
				if (selectedCoordinates.find(coordinate) == selectedCoordinates.end() &&
					!IsCpuOnlySnapshotSatisfied(coordinate))
				{
					return false;
				}
			}
		}
		return true;
	}

	/** Creates the exact finite square Section rectangle used by collector batch requests. */
	bool BuildingMapService::TryCreateSectionRegion(
		std::int64_t gridX,
		std::int64_t gridY,
		BuildingCollectionRegion& output) const noexcept
	{
		const double x = static_cast<double>(gridX) * sectionSizeMapUnits_;
		const double y = static_cast<double>(gridY) * sectionSizeMapUnits_;
		const double right = x + sectionSizeMapUnits_;
		const double bottom = y + sectionSizeMapUnits_;
		if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(right) || !std::isfinite(bottom) ||
			right <= x || bottom <= y || right - x != sectionSizeMapUnits_ || bottom - y != sectionSizeMapUnits_)
		{
			return false;
		}
		output = BuildingCollectionRegion{x, y, sectionSizeMapUnits_, sectionSizeMapUnits_};
		return true;
	}

	/** Stores the Section hash only after SectionScheduler reports a successful image or empty commit. */
	void BuildingMapService::RecordSectionAppliedHash(
		std::int64_t gridX,
		std::int64_t gridY,
		std::uint64_t contentHash)
	{
		const SectionCoordinate coordinate{gridX, gridY};
		appliedSectionHashes_[coordinate] = contentHash;
		pendingSectionPublications_.erase(coordinate);
	}

	/** Tests one coordinate against every valid viewport's overflow-safe expanded grid range. */
	bool BuildingMapService::IsSectionWithinAnyViewportResidencyRange(
		std::int64_t gridX,
		std::int64_t gridY) const
	{
		const std::int64_t minimumGridCoordinate = (std::numeric_limits<std::int64_t>::min)();
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			const BuildingMapViewport* viewport = viewportEntry.second;
			if (viewport == nullptr || viewport->service_ != this || viewport->buildingCollector_ == nullptr ||
				viewport->viewportHandle_ != viewportEntry.first)
			{
				continue;
			}
			const BuildingMapViewport::GridRange& range = viewport->gridRange_;
			const std::int64_t firstXWithMargin = range.firstX == minimumGridCoordinate
				? range.firstX
				: range.firstX - 1;
			const std::int64_t firstYWithMargin = range.firstY == minimumGridCoordinate
				? range.firstY
				: range.firstY - 1;
			if (gridX >= firstXWithMargin && gridX <= range.endX &&
				gridY >= firstYWithMargin && gridY <= range.endY)
			{
				return true;
			}
		}
		return false;
	}

	/** Checks registered image consumers, optionally excluding the handle currently closing. */
	bool BuildingMapService::HasCpuImageViewport(std::uint64_t excludedHandle) const
	{
		for (const auto& entry : viewportsByHandle_)
		{
			if (entry.first != excludedHandle && entry.second != nullptr && entry.second->RenderSectionImages())
			{
				return true;
			}
		}
		return false;
	}

	/** Checks existing Section image ownership for the target range without creating Sections or consulting sources. */
	bool BuildingMapService::IsCpuViewportImageSatisfied(
		const BuildingMapViewport& viewport,
		std::int64_t firstGridX,
		std::int64_t firstGridY,
		std::int64_t endGridX,
		std::int64_t endGridY) const
	{
		if (!viewport.RenderSectionImages())
		{
			return false;
		}
		for (std::int64_t gridY = firstGridY; gridY < endGridY; ++gridY)
		{
			for (std::int64_t gridX = firstGridX; gridX < endGridX; ++gridX)
			{
				const BuildingMapSection* section = FindSectionAt(gridX, gridY);
				if (section == nullptr || !section->HasCompletedImage())
				{
					return false;
				}
			}
		}
		return true;
	}

	/** Recognizes stored pixels as sufficient only when no GPU consumer needs source selection. */
	bool BuildingMapService::IsCpuOnlySnapshotSatisfied(const SectionCoordinate& coordinate) const
	{
		const BuildingMapSection* section = FindSectionAt(coordinate.first, coordinate.second);
		return section != nullptr && section->HasCompletedImage() && !HasGpuViewportDemand(coordinate);
	}

	/** Removes obsolete CPU-only selection and job work without recording a new image commitment. */
	bool BuildingMapService::ReleaseCpuSnapshotWork(const SectionCoordinate& coordinate)
	{
		if (!IsCpuOnlySnapshotSatisfied(coordinate))
		{
			return false;
		}
		pendingSectionPublications_.erase(coordinate);
		sectionSchedulingCoordinator_->RecordSectionCompleted(*this, {coordinate.first, coordinate.second});
		return true;
	}

	/** Releases all committed and unfinished CPU image allocations before throwable close bookkeeping. */
	void BuildingMapService::ReleaseCpuImages()
	{
		for (const auto& entry : sections_)
		{
			if (entry.second != nullptr)
			{
				entry.second->InvalidateCompletedImage();
				if (sectionSchedulingCoordinator_ != nullptr)
				{
					sectionSchedulingCoordinator_->ReleaseSectionImageContinuation(*entry.second);
				}
			}
		}
		appliedSectionHashes_.clear();
	}

	/** Retires preparation at the existing envelope while images follow CPU viewport lifetime. */
	void BuildingMapService::ReconcileSectionImageResidency()
	{
		const bool retainImages = HasCpuImageViewport();
		for (auto appliedHash = appliedSectionHashes_.begin(); appliedHash != appliedSectionHashes_.end();)
		{
			if (!IsSectionWithinAnyViewportResidencyRange(appliedHash->first.first, appliedHash->first.second))
			{
				appliedHash = appliedSectionHashes_.erase(appliedHash);
			}
			else
			{
				++appliedHash;
			}
		}
		for (const auto& sectionEntry : sections_)
		{
			BuildingMapSection* section = sectionEntry.second.get();
			if (section == nullptr)
			{
				continue;
			}
			if (!IsSectionWithinAnyViewportResidencyRange(sectionEntry.first.first, sectionEntry.first.second))
			{
				section->ResetRenderingState("residency-removal", false);
			}
			if (!retainImages && section->HasCompletedImage())
			{
				section->InvalidateCompletedImage();
			}
		}
	}

	/** Returns the configured square cell size in map units. */
	double BuildingMapService::GetSectionSizeMapUnits() const noexcept
	{
		return sectionSizeMapUnits_;
	}

	/** Returns the configured square image dimension in pixels. */
	std::uint32_t BuildingMapService::GetSectionResolutionPixels() const noexcept
	{
		return sectionResolutionPixels_;
	}

	/** Resolves direct indexes without selecting a fallback for reserved or missing entries. */
	const SplinePolicy* BuildingMapService::TryGetSplinePolicy(
		std::uint16_t splinePolicyIndex) const noexcept
	{
		if (splinePolicyIndex == 0 || splinePolicyIndex >= splinePolicies_.size())
		{
			return nullptr;
		}
		return &splinePolicies_[splinePolicyIndex];
	}

	/** Derives image scale from the immutable resolution and cell-size settings. */
	double BuildingMapService::GetPixelsPerMapUnit() const noexcept
	{
		return static_cast<double>(sectionResolutionPixels_) / sectionSizeMapUnits_;
	}

	/** Validates common viewport inputs and allocates the next opaque registration handle. */
	bool BuildingMapService::PrepareViewportRegistration(
		IBuildingCollector* buildingCollector,
		std::uint64_t& viewportHandle)
	{
		if (mapWidthMapUnits_ == 0.0 || mapHeightMapUnits_ == 0.0)
		{
			return false;
		}
		if (buildingCollector == nullptr)
		{
			throw std::invalid_argument("A viewport requires a caller-owned building collector.");
		}
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			if (viewportEntry.second->buildingCollector_ == buildingCollector)
			{
				throw std::invalid_argument("Each open viewport requires its own building collector.");
			}
		}
		if (nextViewportHandle_ == 0)
		{
			throw std::overflow_error("Viewport handle space is exhausted.");
		}
		viewportHandle = nextViewportHandle_++;
		return true;
	}

	/** Registers the viewport and preserves collector setup, demand and rollback order. */
	bool BuildingMapService::RegisterViewport(BuildingMapViewport& viewport)
	{
		const std::uint64_t viewportHandle = viewport.viewportHandle_;
		viewportsByHandle_.emplace(viewportHandle, &viewport);
		if (!UpdateViewportGridRange(
			viewportHandle,
			viewport.gridRange_.firstX,
			viewport.gridRange_.firstY,
			viewport.gridRange_.endX,
			viewport.gridRange_.endY,
			true))
		{
			viewportsByHandle_.erase(viewportHandle);
			viewport.InvalidateService();
			return false;
		}
		if (sectionSchedulingCoordinator_ == nullptr ||
			!sectionSchedulingCoordinator_->AddViewportDemand(
				viewport.gridRange_.firstX,
				viewport.gridRange_.firstY,
				viewport.gridRange_.endX,
				viewport.gridRange_.endY,
				viewport.RenderSectionImages()))
		{
			viewportsByHandle_.erase(viewportHandle);
			viewport.InvalidateService();
			return false;
		}
		UpdateViewportSchedulingPriority(
			viewportHandle,
			viewport.gridRange_.firstX,
			viewport.gridRange_.firstY,
			viewport.gridRange_.endX,
			viewport.gridRange_.endY);
		if (dynamic_cast<BuildingMapGpuViewport*>(&viewport) != nullptr)
		{
			MarkGpuViewportRangeChanged(viewportHandle);
		}
		return true;
	}

	/** Reorders only the old and current ranges after a viewport geometry update. */
	void BuildingMapService::UpdateViewportSchedulingPriority(
		std::uint64_t viewportHandle,
		std::int64_t previousFirstGridX,
		std::int64_t previousFirstGridY,
		std::int64_t previousEndGridX,
		std::int64_t previousEndGridY)
	{
		const auto viewportEntry = viewportsByHandle_.find(viewportHandle);
		if (viewportEntry == viewportsByHandle_.end() || sectionSchedulingCoordinator_ == nullptr)
		{
			return;
		}
		const auto& viewport = *viewportEntry->second;
		sectionSchedulingCoordinator_->UpdateViewportSchedulingPriority(
			*this,
			previousFirstGridX,
			previousFirstGridY,
			previousEndGridX,
			previousEndGridY,
			viewport.gridRange_.firstX,
			viewport.gridRange_.firstY,
			viewport.gridRange_.endX,
			viewport.gridRange_.endY);
	}

	/** Finds the nearest demanded Section rectangle by edge distance.
	 * Rectangle distance gives a center-containing Section zero distance and prevents a nearby adjacent
	 * Section center from outranking it when the viewport center lies near a grid boundary. Half-open
	 * containment resolves exact boundaries toward the existing zero-origin floor-converted Section.
	 */
	std::pair<double, bool> BuildingMapService::GetSectionSchedulingPriority(
		std::int64_t gridX,
		std::int64_t gridY) const noexcept
	{
		double minimumDistanceSquared = std::numeric_limits<double>::infinity();
		bool containsViewportCenter = false;
		const double left = static_cast<double>(gridX) * sectionSizeMapUnits_;
		const double top = static_cast<double>(gridY) * sectionSizeMapUnits_;
		const double right = left + sectionSizeMapUnits_;
		const double bottom = top + sectionSizeMapUnits_;
		for (const auto& entry : viewportsByHandle_)
		{
			const BuildingMapViewport* viewport = entry.second;
			if (viewport == nullptr || viewport->service_ != this || viewport->buildingCollector_ == nullptr ||
				viewport->viewportHandle_ != entry.first ||
				gridX < viewport->gridRange_.firstX || gridX >= viewport->gridRange_.endX ||
				gridY < viewport->gridRange_.firstY || gridY >= viewport->gridRange_.endY)
			{
				continue;
			}
			const double centerX = viewport->xMapUnits_ + viewport->widthMapUnits_ * 0.5;
			const double centerY = viewport->yMapUnits_ + viewport->heightMapUnits_ * 0.5;
			const double deltaX = centerX < left ? left - centerX : centerX > right ? centerX - right : 0.0;
			const double deltaY = centerY < top ? top - centerY : centerY > bottom ? centerY - bottom : 0.0;
			const double distanceSquared = deltaX * deltaX + deltaY * deltaY;
			const bool centerSection = centerX >= left && centerX < right && centerY >= top && centerY < bottom;
			if (distanceSquared < minimumDistanceSquared ||
				(distanceSquared == minimumDistanceSquared && centerSection))
			{
				minimumDistanceSquared = distanceSquared;
				containsViewportCenter = centerSection;
			}
		}
		return {minimumDistanceSquared, containsViewportCenter};
	}

	/** Validates the requested rectangle and registers a caller-owned viewport object. */
	std::unique_ptr<BuildingMapViewport> BuildingMapService::OpenViewport(
		IBuildingCollector* buildingCollector,
		double xMapUnits,
		double yMapUnits,
		double widthMapUnits,
		double heightMapUnits)
	{
		std::uint64_t viewportHandle = 0;
		if (!PrepareViewportRegistration(
			buildingCollector,
			viewportHandle))
		{
			return nullptr;
		}
		std::unique_ptr<BuildingMapViewport> viewport(new BuildingMapViewport(
			*this,
			*buildingCollector,
			viewportHandle,
			xMapUnits,
			yMapUnits,
			widthMapUnits,
			heightMapUnits,
			true));
		if (!RegisterViewport(*viewport))
		{
			return nullptr;
		}
		return viewport;
	}

	/** Creates a GPU-specialized viewport through the shared base registration path. */
	std::unique_ptr<BuildingMapGpuViewport> BuildingMapService::OpenGpuViewport(
		IBuildingCollector* buildingCollector,
		double xMapUnits,
		double yMapUnits,
		double widthMapUnits,
		double heightMapUnits)
	{
		std::uint64_t viewportHandle = 0;
		if (!PrepareViewportRegistration(
			buildingCollector,
			viewportHandle))
		{
			return nullptr;
		}
		std::unique_ptr<BuildingMapGpuViewport> viewport(new BuildingMapGpuViewport(
			*this,
			*buildingCollector,
			viewportHandle,
			xMapUnits,
			yMapUnits,
			widthMapUnits,
			heightMapUnits));
		if (!RegisterViewport(*viewport))
		{
			return nullptr;
		}
		return viewport;
	}

	/** Looks up a mutable Section without inserting an absent sparse-grid coordinate. */
	BuildingMapSection* BuildingMapService::FindSectionAt(std::int64_t gridX, std::int64_t gridY)
	{
		const auto section = sections_.find(std::make_pair(gridX, gridY));
		return section == sections_.end() ? nullptr : section->second.get();
	}

	/** Looks up a const Section without inserting an absent sparse-grid coordinate. */
	const BuildingMapSection* BuildingMapService::FindSectionAt(
		std::int64_t gridX,
		std::int64_t gridY) const
	{
		const auto section = sections_.find(std::make_pair(gridX, gridY));
		return section == sections_.end() ? nullptr : section->second.get();
	}

	/** Borrows only current-range Sections, preserving PreparingScene currentness and stable ordering. */
	void BuildingMapService::EnumerateDrawableSections(
		const BuildingMapGpuViewport& viewport,
		const std::function<void(
			std::int64_t,
			std::int64_t,
			const Visuals::PreparedBuildingGeometry&,
			bool)>& handler) const
	{
		if (viewport.service_ != this || !handler)
		{
			return;
		}
		for (std::int64_t gridY = viewport.gridRange_.firstY; gridY < viewport.gridRange_.endY; ++gridY)
		{
			for (std::int64_t gridX = viewport.gridRange_.firstX; gridX < viewport.gridRange_.endX; ++gridX)
			{
				const BuildingMapSection* section = FindSectionAt(gridX, gridY);
				if (section == nullptr)
				{
					continue;
				}
				BuildingMapSection::ScenePresentationView presentation;
				if (!section->TryBorrowPresentationScene(presentation) || presentation.Scene == nullptr)
				{
					continue;
				}
				if (!presentation.IsComplete)
				{
					const auto publication = pendingSectionPublications_.find({gridX, gridY});
					if (publication == pendingSectionPublications_.end() ||
						publication->second == nullptr ||
						publication->second->ContentHash() != presentation.Scene->SourceContentHash())
					{
						continue;
					}
				}
				if (presentation.Scene->OrdinarySprites().empty() &&
					presentation.Scene->SplineSurfaces().empty() &&
					presentation.Scene->OverlayLastSprites().empty())
				{
					continue;
				}
				handler(gridX, gridY, *presentation.Scene, presentation.IsComplete);
			}
		}
	}

	/** Queues the coordinate for the existing post-scheduling presentation refresh. */
	void BuildingMapService::MarkGpuSectionPresentationChanged(std::int64_t gridX, std::int64_t gridY)
	{
		const bool newlyDirty = gpuPresentationChangedSections_.emplace(gridX, gridY).second;
		BuildingMapSection* section = FindSectionAt(gridX, gridY);
		if (newlyDirty && section != nullptr)
		{
			section->gpuGeometryChangeSequence_ = ++gpuGeometryChangeSequence_;
		}
	}

	/** Queues one immediate presentation-list change that requires no geometry assembly. */
	void BuildingMapService::MarkGpuPresentationSnapshotChanged(
		std::int64_t gridX,
		std::int64_t gridY)
	{
		gpuPresentationSnapshotChangedSections_.emplace(gridX, gridY);
	}

	/** Admits dirty Sections once per routine interval and resumes admitted assembly under one deadline. */
	bool BuildingMapService::AdvanceGpuGeometryPublications(
		std::chrono::steady_clock::time_point deadline,
		bool admitDirtySections)
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		BuildingMapPerformanceDiagnostics::Timer admission(
			gpuPresentationChangedSections_.empty() ? nullptr : &BuildingMapPerformanceDiagnostics::Game().Admission);
#endif
		if (spriteSourceManager_ == nullptr)
		{
			return false;
		}
		if (admitDirtySections && !gpuGeometryPublicationBatchBoundary_.has_value())
		{
			gpuGeometryPublicationBatchBoundary_ = gpuGeometryChangeSequence_;
			gpuGeometryPublicationBatchConsumed_ = false;
		}
		bool startedNewAssembly = false;
		std::size_t sectionsRemaining = gpuPresentationChangedSections_.size();
		while (sectionsRemaining != 0 && std::chrono::steady_clock::now() < deadline)
		{
			auto current = gpuGeometryPublicationCursor_.has_value()
				? gpuPresentationChangedSections_.upper_bound(*gpuGeometryPublicationCursor_)
				: gpuPresentationChangedSections_.begin();
			if (current == gpuPresentationChangedSections_.end())
			{
				current = gpuPresentationChangedSections_.begin();
			}
			const SectionCoordinate coordinate = *current;
			gpuGeometryPublicationCursor_ = coordinate;
			--sectionsRemaining;
			BuildingMapSection* section = FindSectionAt(coordinate.first, coordinate.second);
			if (section == nullptr)
			{
				gpuPresentationChangedSections_.erase(coordinate);
				continue;
			}
			const bool sectionBelongsToBatch = gpuGeometryPublicationBatchBoundary_.has_value() &&
				section->gpuGeometryChangeSequence_ <= *gpuGeometryPublicationBatchBoundary_;
			const bool canStartAssembly = sectionBelongsToBatch && section->gpuGeometryAssembly_ == nullptr;
			if (section->gpuGeometryAssembly_ == nullptr && !canStartAssembly)
			{
				continue;
			}
			bool sectionStartedAssembly = false;
			if (!AdvanceGpuGeometryPublication(
				coordinate, *section, deadline, canStartAssembly, sectionStartedAssembly))
			{
				startedNewAssembly = startedNewAssembly || sectionStartedAssembly;
				if (sectionStartedAssembly)
				{
					section->gpuGeometryChangeSequence_ = ++gpuGeometryChangeSequence_;
				}
				break;
			}
			startedNewAssembly = startedNewAssembly || sectionStartedAssembly;
			if (sectionStartedAssembly)
			{
				section->gpuGeometryChangeSequence_ = ++gpuGeometryChangeSequence_;
			}
		}
		const bool consumedRoutineOpportunity = startedNewAssembly && !gpuGeometryPublicationBatchConsumed_;
		if (consumedRoutineOpportunity)
		{
			gpuGeometryPublicationBatchConsumed_ = true;
		}
		if (gpuGeometryPublicationBatchBoundary_.has_value())
		{
			const std::uint64_t batchBoundary = *gpuGeometryPublicationBatchBoundary_;
			const bool hasUnfinishedBatchWork = std::any_of(
				gpuPresentationChangedSections_.begin(),
				gpuPresentationChangedSections_.end(),
				[this, batchBoundary](const SectionCoordinate& coordinate)
				{
					const BuildingMapSection* section = FindSectionAt(coordinate.first, coordinate.second);
					return section != nullptr && HasGpuViewportDemand(coordinate) &&
						(section->gpuGeometryAssembly_ != nullptr ||
							section->gpuGeometryChangeSequence_ <= batchBoundary);
				});
			if (!hasUnfinishedBatchWork)
			{
				gpuGeometryPublicationBatchBoundary_.reset();
				gpuGeometryPublicationBatchConsumed_ = false;
			}
		}
		return consumedRoutineOpportunity;
	}

	/** Validates one selected generation and advances its staged buffers under the shared deadline. */
	bool BuildingMapService::AdvanceGpuGeometryPublication(
		const SectionCoordinate& coordinate,
		BuildingMapSection& section,
		std::chrono::steady_clock::time_point deadline,
		bool admitDirtySections,
		bool& startedNewAssembly)
	{
		startedNewAssembly = false;
		if (!HasGpuViewportDemand(coordinate))
		{
			return true;
		}
		BuildingMapSection::ScenePresentationView presentation;
		if (!section.TryBorrowPresentationScene(presentation) || presentation.Scene == nullptr)
		{
			gpuPresentationChangedSections_.erase(coordinate);
			section.gpuGeometryAssembly_.reset();
			return true;
		}
		const auto selected = pendingSectionPublications_.find(coordinate);
		if (!presentation.IsComplete &&
			(selected == pendingSectionPublications_.end() || selected->second == nullptr ||
				selected->second->ContentHash() != presentation.Scene->SourceContentHash()))
		{
			gpuPresentationChangedSections_.erase(coordinate);
			section.gpuGeometryAssembly_.reset();
			return true;
		}
		if (std::chrono::steady_clock::now() >= deadline)
		{
			return false;
		}
		const auto* activeAssembly = section.gpuGeometryAssembly_.get();
		const bool requiresNewAssembly = activeAssembly == nullptr || activeAssembly->SourceScene != presentation.Scene ||
			activeAssembly->SourceContentHash != presentation.Scene->SourceContentHash();
		if (requiresNewAssembly && !admitDirtySections)
		{
			section.gpuGeometryAssembly_.reset();
			section.gpuGeometryChangedDuringAssembly_ = false;
			return true;
		}
		if (requiresNewAssembly && presentation.Scene->drawableGpuTriangleCount_ == 0)
		{
			gpuPresentationChangedSections_.erase(coordinate);
			section.gpuGeometryAssembly_.reset();
			return true;
		}
		startedNewAssembly = requiresNewAssembly;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		const auto tick = frameBudgetController_.TickSequence();
		if (!requiresNewAssembly && activeAssembly->DiagnosticLastAdvanceTick != tick)
		{
			++BuildingMapPerformanceDiagnostics::Game().ResumedOnLaterTick;
		}
#endif
		if (!BuildingMapGpuViewport::AdvanceSectionGeometryPublication(
			section, *presentation.Scene, *spriteSourceManager_, deadline))
		{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			section.gpuGeometryAssembly_->DiagnosticLastAdvanceTick = tick;
#endif
			return false;
		}
		gpuPresentationChangedSections_.erase(coordinate);
		gpuPresentationSnapshotChangedSections_.insert(coordinate);
		if (section.gpuGeometryChangedDuringAssembly_)
		{
			if (gpuPresentationChangedSections_.insert(coordinate).second)
			{
				section.gpuGeometryChangeSequence_ = ++gpuGeometryChangeSequence_;
			}
			section.gpuGeometryChangedDuringAssembly_ = false;
		}
		return true;
	}

	/** Checks the existing GPU viewport ranges without creating or changing Section demand. */
	bool BuildingMapService::HasGpuViewportDemand(const SectionCoordinate& coordinate) const noexcept
	{
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			const auto* viewport = dynamic_cast<const BuildingMapGpuViewport*>(viewportEntry.second);
			if (viewport != nullptr && coordinate.first >= viewport->gridRange_.firstX &&
				coordinate.first < viewport->gridRange_.endX && coordinate.second >= viewport->gridRange_.firstY &&
				coordinate.second < viewport->gridRange_.endY)
			{
				return true;
			}
		}
		return false;
	}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
	/** Samples backlog once per report using the production demand predicate. */
	std::size_t BuildingMapService::CountGpuSectionsAwaitingAdmission() const noexcept
	{
		std::size_t waiting = 0;
		for (const auto& coordinate : gpuPresentationChangedSections_)
		{
			const auto* section = FindSectionAt(coordinate.first, coordinate.second);
			if (section != nullptr && section->gpuGeometryAssembly_ == nullptr && HasGpuViewportDemand(coordinate))
			{
				++waiting;
			}
		}
		return waiting;
	}
#endif

	/** Queues the GPU viewport whose range was just registered or moved. */
	void BuildingMapService::MarkGpuViewportRangeChanged(std::uint64_t viewportHandle)
	{
		gpuViewportRangesChanged_.insert(viewportHandle);
	}

	/** Refreshes snapshots only for relevant source, range or published atlas transitions. */
	void BuildingMapService::RefreshGpuPresentationSnapshots(bool atlasBindingsChanged)
	{
		if (spriteSourceManager_ == nullptr || (!atlasBindingsChanged &&
			gpuPresentationSnapshotChangedSections_.empty() && gpuViewportRangesChanged_.empty()))
		{
			return;
		}
		for (const auto& entry : viewportsByHandle_)
		{
			auto* gpuViewport = dynamic_cast<BuildingMapGpuViewport*>(entry.second);
			if (gpuViewport == nullptr)
			{
				continue;
			}
			bool affected = atlasBindingsChanged || gpuViewportRangesChanged_.contains(entry.first);
			for (const SectionCoordinate& changed : gpuPresentationSnapshotChangedSections_)
			{
				const auto& range = gpuViewport->gridRange_;
				affected = affected || (changed.first >= range.firstX && changed.first < range.endX &&
					changed.second >= range.firstY && changed.second < range.endY);
			}
			if (affected)
			{
				gpuViewport->RefreshPresentationSnapshot(*spriteSourceManager_);
			}
		}
		gpuPresentationSnapshotChangedSections_.clear();
		gpuViewportRangesChanged_.clear();
	}

	/** Removes session registration while preserving all shared section objects. */
	void BuildingMapService::CloseViewport(std::uint64_t viewportHandle)
	{
		const auto viewport = viewportsByHandle_.find(viewportHandle);
		if (viewport == viewportsByHandle_.end())
		{
			return;
		}
		if (viewport->second->RenderSectionImages() && !HasCpuImageViewport(viewportHandle))
		{
			ReleaseCpuImages();
		}
		if (sectionSchedulingCoordinator_ != nullptr)
		{
			const auto& gridRange = viewport->second->gridRange_;
			sectionSchedulingCoordinator_->WithdrawViewportDemand(
				*this,
				gridRange.firstX,
				gridRange.firstY,
				gridRange.endX,
				gridRange.endY,
				viewport->second->RenderSectionImages());
		}
		const auto& gridRange = viewport->second->gridRange_;
		InvalidatePendingPublicationsInRange(
			gridRange.firstX,
			gridRange.firstY,
			gridRange.endX,
			gridRange.endY);
		observedAcquisitionHashes_.erase(viewportHandle);
		sectionHashRechecksRequested_.erase(viewportHandle);
		gpuViewportRangesChanged_.erase(viewportHandle);
		viewportsByHandle_.erase(viewport);
		if (sectionSchedulingCoordinator_ != nullptr)
		{
			sectionSchedulingCoordinator_->UpdateViewportSchedulingPriority(
				*this,
				gridRange.firstX,
				gridRange.firstY,
				gridRange.endX,
				gridRange.endY,
				0,
				0,
				0,
				0);
		}
		ReconcileSectionImageResidency();
		sectionImageResidencyReconciliationPending_ = false;
	}

	/** Delivers one completed-image availability change to each live subscribed viewport in range. */
	void BuildingMapService::NotifySectionImageChangedToViewports(
		std::int64_t gridX,
		std::int64_t gridY
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		, std::size_t* diagnosticNotifications
#endif
	)
	{
		for (const auto& viewportEntry : viewportsByHandle_)
		{
			BuildingMapViewport* viewport = viewportEntry.second;
			if (viewport == nullptr || viewport->service_ != this || viewport->buildingCollector_ == nullptr ||
				viewport->viewportHandle_ != viewportEntry.first ||
				!viewport->sectionImageChangedHandler_ ||
				gridX < viewport->gridRange_.firstX || gridX >= viewport->gridRange_.endX ||
				gridY < viewport->gridRange_.firstY || gridY >= viewport->gridRange_.endY)
			{
				continue;
			}
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
			if (diagnosticNotifications != nullptr)
			{
				++(*diagnosticNotifications);
			}
#endif
			viewport->NotifySectionImageChanged(gridX, gridY);
		}
	}

	/** Validates the exact grid rectangle, submits it only for acquisition, and preserves demand rollback order. */
	bool BuildingMapService::UpdateViewportGridRange(
		std::uint64_t viewportHandle,
		std::int64_t firstGridX,
		std::int64_t firstGridY,
		std::int64_t endGridX,
		std::int64_t endGridY,
		bool acquireBuildings)
	{
		const auto viewportEntry = viewportsByHandle_.find(viewportHandle);
		if (viewportEntry == viewportsByHandle_.end() || viewportEntry->second->buildingCollector_ == nullptr)
		{
			return false;
		}
		const double sectionSize = sectionSizeMapUnits_;
		const double left = static_cast<double>(firstGridX) * sectionSize;
		const double top = static_cast<double>(firstGridY) * sectionSize;
		const double right = static_cast<double>(endGridX) * sectionSize;
		const double bottom = static_cast<double>(endGridY) * sectionSize;
		const double width = right - left;
		const double height = bottom - top;
		if (!std::isfinite(left) || !std::isfinite(top) ||
			!std::isfinite(right) || !std::isfinite(bottom) ||
			!std::isfinite(width) || !std::isfinite(height) ||
			width <= 0.0 || height <= 0.0 ||
			left + width != right || top + height != bottom)
		{
			return false;
		}
		const BuildingCollectionRegion collectionRegion{
			left,
			top,
			width,
			height};
		if (acquireBuildings && !viewportEntry->second->buildingCollector_->SetAcquisitionRegion(collectionRegion))
		{
			return false;
		}
		const BuildingMapViewport::GridRange previousRange = viewportEntry->second->gridRange_;
		if (previousRange.firstX != firstGridX || previousRange.firstY != firstGridY ||
			previousRange.endX != endGridX || previousRange.endY != endGridY)
		{
			viewportEntry->second->gridRange_ = {
				firstGridX,
				firstGridY,
				endGridX,
				endGridY};
			if (sectionSchedulingCoordinator_ == nullptr ||
				!sectionSchedulingCoordinator_->ChangeViewportDemand(
					*this,
					previousRange.firstX,
					previousRange.firstY,
					previousRange.endX,
					previousRange.endY,
					firstGridX,
					firstGridY,
					endGridX,
					endGridY,
					viewportEntry->second->RenderSectionImages()))
			{
				viewportEntry->second->gridRange_ = previousRange;
				return false;
			}
			InvalidateDepartedViewportPublications(
				previousRange.firstX,
				previousRange.firstY,
				previousRange.endX,
				previousRange.endY,
				firstGridX,
				firstGridY,
				endGridX,
				endGridY);
			sectionHashRechecksRequested_.insert(viewportHandle);
			sectionImageResidencyReconciliationPending_ = true;
			if (dynamic_cast<BuildingMapGpuViewport*>(viewportEntry->second) != nullptr)
			{
				MarkGpuViewportRangeChanged(viewportHandle);
			}
		}
		return true;
	}

	/** Returns the existing section or creates one owned by the sparse service grid. */
	BuildingMapSection& BuildingMapService::GetOrCreateSectionAt(
		std::int64_t gridX,
		std::int64_t gridY)
	{
		const auto coordinate = std::make_pair(gridX, gridY);
		auto section = sections_.find(coordinate);
		if (section == sections_.end())
		{
			section = sections_.emplace(
				coordinate,
				std::unique_ptr<BuildingMapSection>(new BuildingMapSection(gridX, gridY))).first;
		}
		return *section->second;
	}

}

#endif // MODLOADER_CLIENT_BUILD
