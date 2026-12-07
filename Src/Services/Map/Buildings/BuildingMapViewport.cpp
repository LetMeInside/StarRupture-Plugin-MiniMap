#if defined(MODLOADER_CLIENT_BUILD)

// Implements 2D map-rectangle movement and resizing plus read-only access to
// service-owned sparse Building Map sections.
#include "BuildingMapLoadingTrace.h"
#include "BuildingMapViewport.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <MiniMapLib/Services/Map/Buildings/BuildingMapPerformanceDiagnostics.h>
#endif

#include "BuildingMapService.h"
#include "BuildingMapSection.h"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace Services::Map::Buildings
{
	/** Registers the viewport's initial rectangle and grid coverage. */
	BuildingMapViewport::BuildingMapViewport(
		BuildingMapService& service,
		IBuildingCollector& buildingCollector,
		std::uint64_t viewportHandle,
		double xMapUnits,
		double yMapUnits,
		double widthMapUnits,
		double heightMapUnits,
		bool renderSectionImages)
		: service_(&service)
		, buildingCollector_(&buildingCollector)
		, viewportHandle_(viewportHandle)
		, xMapUnits_(xMapUnits)
		, yMapUnits_(yMapUnits)
		, widthMapUnits_(widthMapUnits)
		, heightMapUnits_(heightMapUnits)
		, gridRange_(CalculateGridRange(
			xMapUnits,
			yMapUnits,
			widthMapUnits,
			heightMapUnits,
			service.GetSectionSizeMapUnits()))
		, renderSectionImages_(renderSectionImages)
	{
	}

	/** Returns the immutable image-rendering demand selected by the service factory. */
	bool BuildingMapViewport::RenderSectionImages() const noexcept
	{
		return renderSectionImages_;
	}

	/** Forwards a changed collector policy as a one-shot Section-content recheck request. */
	void BuildingMapViewport::RequestSectionHashRecheck()
	{
		if (service_ != nullptr)
		{
			service_->RequestViewportSectionHashRecheck(viewportHandle_);
		}
	}

	/** Closes the session so the service can release its registration. */
	BuildingMapViewport::~BuildingMapViewport()
	{
		Close();
	}

	/** Accepts the requested rectangle, acquires only for missing CPU images or GPU demand, and advances shared scheduling. */
	bool BuildingMapViewport::Update(
		double xMapUnits,
		double yMapUnits,
		double widthMapUnits,
		double heightMapUnits,
		bool interactiveScheduling)
	{
		if (service_ == nullptr || buildingCollector_ == nullptr)
		{
			return false;
		}
		const GridRange nextRange = CalculateGridRange(
			xMapUnits, yMapUnits, widthMapUnits, heightMapUnits, service_->GetSectionSizeMapUnits());
		const bool acquireBuildings = !service_->IsCpuViewportImageSatisfied(
			*this, nextRange.firstX, nextRange.firstY, nextRange.endX, nextRange.endY);
		const GridRange previousRange = gridRange_;
		const bool schedulingGeometryChanged = xMapUnits != xMapUnits_ || yMapUnits != yMapUnits_ ||
			widthMapUnits != widthMapUnits_ || heightMapUnits != heightMapUnits_;
		if (acquireBuildings || nextRange.firstX != gridRange_.firstX || nextRange.firstY != gridRange_.firstY ||
			nextRange.endX != gridRange_.endX || nextRange.endY != gridRange_.endY)
		{
			if (!service_->UpdateViewportGridRange(
				viewportHandle_, nextRange.firstX, nextRange.firstY, nextRange.endX, nextRange.endY, acquireBuildings))
			{
				return false;
			}
		}
		xMapUnits_ = xMapUnits;
		yMapUnits_ = yMapUnits;
		widthMapUnits_ = widthMapUnits;
		heightMapUnits_ = heightMapUnits;
		gridRange_ = nextRange;
		if (schedulingGeometryChanged)
		{
			service_->UpdateViewportSchedulingPriority(
				viewportHandle_, previousRange.firstX, previousRange.firstY, previousRange.endX, previousRange.endY);
		}
		if (acquireBuildings)
		{
			AdvanceCollector();
		}
		if (!BM124D_RUN("AdvanceViewportScheduling",
			service_->AdvanceViewportScheduling(viewportHandle_, interactiveScheduling)))
		{
			return false;
		}
		return true;
	}

	/** Advances the associated collector once through the existing diagnostic or ordinary path. */
	void BuildingMapViewport::AdvanceCollector()
	{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
		{
			BuildingMapPerformanceDiagnostics::Timer collector(&BuildingMapPerformanceDiagnostics::Game().CollectorUpdate);
			BM124D_RUN("collector Update", buildingCollector_->Update());
		}
#else
		BM124D_RUN("collector Update", buildingCollector_->Update());
#endif
	}

	/** Returns the current upper-left map X coordinate. */
	double BuildingMapViewport::GetXMapUnits() const
	{
		return xMapUnits_;
	}

	/** Returns the current upper-left map Y coordinate. */
	double BuildingMapViewport::GetYMapUnits() const
	{
		return yMapUnits_;
	}

	/** Returns the unchanged rectangle width. */
	double BuildingMapViewport::GetWidthMapUnits() const
	{
		return widthMapUnits_;
	}

	/** Returns the unchanged rectangle height. */
	double BuildingMapViewport::GetHeightMapUnits() const
	{
		return heightMapUnits_;
	}

	/** Computes the number of whole grid columns intersected by the rectangle. */
	std::size_t BuildingMapViewport::GetVisibleGridWidth() const
	{
		return static_cast<std::size_t>(gridRange_.endX - gridRange_.firstX);
	}

	/** Computes the number of whole grid rows intersected by the rectangle. */
	std::size_t BuildingMapViewport::GetVisibleGridHeight() const
	{
		return static_cast<std::size_t>(gridRange_.endY - gridRange_.firstY);
	}

	/** Converts valid local offsets to signed world-grid coordinates. */
	bool BuildingMapViewport::GetWorldGridCoordinate(
		std::size_t localX,
		std::size_t localY,
		std::int64_t& gridX,
		std::int64_t& gridY) const
	{
		if (localX >= GetVisibleGridWidth() || localY >= GetVisibleGridHeight())
		{
			return false;
		}
		gridX = gridRange_.firstX + static_cast<std::int64_t>(localX);
		gridY = gridRange_.firstY + static_cast<std::int64_t>(localY);
		return true;
	}

	/** Looks up an existing section without creating or owning one. */
	const BuildingMapSection* BuildingMapViewport::GetSectionAt(
		std::size_t localX,
		std::size_t localY) const
	{
		std::int64_t gridX = 0;
		std::int64_t gridY = 0;
		if (service_ == nullptr || !GetWorldGridCoordinate(localX, localY, gridX, gridY))
		{
			return nullptr;
		}
		return service_->FindSectionAt(gridX, gridY);
	}

	/** Releases the registered handle once and clears the service relationship. */
	void BuildingMapViewport::Close()
	{
		sectionImageChangedHandler_ = {};
		if (service_ == nullptr)
		{
			return;
		}
		BuildingMapService* service = service_;
		service_ = nullptr;
		buildingCollector_ = nullptr;
		service->CloseViewport(viewportHandle_);
	}

	/** Clears the non-owning pointer before its service is destroyed. */
	void BuildingMapViewport::InvalidateService()
	{
		sectionImageChangedHandler_ = {};
		service_ = nullptr;
		buildingCollector_ = nullptr;
	}

	/** Replaces the sole handler or removes it when the supplied function is empty. */
	void BuildingMapViewport::SetSectionImageChangedHandler(SectionImageChangedHandler handler)
	{
		if (service_ == nullptr)
		{
			sectionImageChangedHandler_ = {};
			return;
		}
		sectionImageChangedHandler_ = std::move(handler);
	}

	/** Delivers only the signed global coordinate to the installed viewport handler. */
	void BuildingMapViewport::NotifySectionImageChanged(std::int64_t gridX, std::int64_t gridY)
	{
		if (sectionImageChangedHandler_)
		{
			sectionImageChangedHandler_(gridX, gridY);
		}
	}

	/** Validates map-unit bounds and maps the half-open rectangle to grid columns and rows. */
	BuildingMapViewport::GridRange BuildingMapViewport::CalculateGridRange(
		double xMapUnits,
		double yMapUnits,
		double widthMapUnits,
		double heightMapUnits,
		double sectionSizeMapUnits)
	{
		if (!std::isfinite(xMapUnits) || !std::isfinite(yMapUnits) ||
			!std::isfinite(widthMapUnits) || !std::isfinite(heightMapUnits) ||
			widthMapUnits <= 0.0 || heightMapUnits <= 0.0)
		{
			throw std::invalid_argument("Viewport coordinates and positive dimensions must be finite map units.");
		}
		const double rightMapUnits = xMapUnits + widthMapUnits;
		const double bottomMapUnits = yMapUnits + heightMapUnits;
		const long double cellSize = sectionSizeMapUnits;
		const long double firstX = std::floor(static_cast<long double>(xMapUnits) / cellSize);
		const long double firstY = std::floor(static_cast<long double>(yMapUnits) / cellSize);
		const long double endX = std::ceil(static_cast<long double>(rightMapUnits) / cellSize);
		const long double endY = std::ceil(static_cast<long double>(bottomMapUnits) / cellSize);
		const long double signedCoordinateLimit = std::ldexp(1.0L, 63);
		if (!std::isfinite(rightMapUnits) || !std::isfinite(bottomMapUnits) ||
			firstX < -signedCoordinateLimit || firstY < -signedCoordinateLimit ||
			endX >= signedCoordinateLimit || endY >= signedCoordinateLimit ||
			endX - firstX >= signedCoordinateLimit || endY - firstY >= signedCoordinateLimit)
		{
			throw std::overflow_error("Viewport grid coordinates exceed the supported integer range.");
		}
		return GridRange{
			static_cast<std::int64_t>(firstX),
			static_cast<std::int64_t>(firstY),
			static_cast<std::int64_t>(endX),
			static_cast<std::int64_t>(endY)};
	}
}

#endif // MODLOADER_CLIENT_BUILD
