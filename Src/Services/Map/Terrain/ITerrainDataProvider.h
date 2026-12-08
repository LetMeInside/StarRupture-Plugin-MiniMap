// Defines provider-owned source descriptions and spatial applicability for generic UE terrain.
// Providers are constructed externally; retrieval capabilities are strongly owned and capture is value-only.
#pragma once

#include <MiniMapLib/Services/Map/Terrain/ITerrainSourceRetrieval.h>
#include <MiniMapLib/Services/Map/Terrain/TerrainImage.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace SDK { class UClass; }

namespace Services::Map::Terrain
{
    /** Describes terrain sources without owning service acquisition, cache, conversion or presentation. */
    class ITerrainDataProvider
    {
    public:
        /** Copies a native world position; no particular game axes or unit scale are imposed. */
        struct Position
        {
            double X = 0.0;
            double Y = 0.0;
            double Z = 0.0;

            /** Reports whether all coordinates are finite. */
            bool IsFinite() const noexcept
            {
                return std::isfinite(X) && std::isfinite(Y) && std::isfinite(Z);
            }
        };

        /** Describes a finite positive-volume half-open selection or acquisition box. */
        struct Bounds
        {
            Position Minimum;
            Position Maximum;

            /** Requires finite corners and strictly increasing bounds on every axis. */
            bool IsValid() const noexcept
            {
                return Minimum.IsFinite() && Maximum.IsFinite() &&
                    Minimum.X < Maximum.X && Minimum.Y < Maximum.Y && Minimum.Z < Maximum.Z;
            }

            /** Tests physical position with included minima and excluded maxima; invalid values never match. */
            bool Contains(Position position) const noexcept
            {
                return IsValid() && position.IsFinite() &&
                    Minimum.X <= position.X && position.X < Maximum.X &&
                    Minimum.Y <= position.Y && position.Y < Maximum.Y &&
                    Minimum.Z <= position.Z && position.Z < Maximum.Z;
            }

            /** Reports positive-volume intersection; touching faces/edges do not overlap. */
            bool Overlaps(const Bounds& other) const noexcept
            {
                return IsValid() && other.IsValid() &&
                    Minimum.X < other.Maximum.X && other.Minimum.X < Maximum.X &&
                    Minimum.Y < other.Maximum.Y && other.Minimum.Y < Maximum.Y &&
                    Minimum.Z < other.Maximum.Z && other.Minimum.Z < Maximum.Z;
            }
        };

        /** Associates one stable region/output identifier with physical selection bounds. */
        struct Region
        {
            std::string Id;
            Bounds SelectionBounds;
        };

        /** Distinguishes one world default from explicitly bounded alternate regions. */
        enum class CoverageRole
        {
            Default,
            Alternate
        };

        /** Owns registration metadata copied by the service; providers must re-register coverage changes. */
        struct Coverage
        {
            std::string ProviderId;
            std::string WorldId;
            CoverageRole Role = CoverageRole::Alternate;
            std::vector<Region> Regions;

            /** Validates identity, default/alternate shape and distinct nonoverlapping region definitions. */
            bool IsValid() const noexcept
            {
                if (ProviderId.empty() || WorldId.empty()) return false;
                if (Role == CoverageRole::Default) return Regions.empty();
                if (Role != CoverageRole::Alternate || Regions.empty()) return false;
                for (std::size_t regionIndex = 0; regionIndex < Regions.size(); ++regionIndex)
                {
                    const auto& region = Regions[regionIndex];
                    if (region.Id.empty() || !region.SelectionBounds.IsValid()) return false;
                    for (std::size_t earlierIndex = 0; earlierIndex < regionIndex; ++earlierIndex)
                    {
                        const auto& earlier = Regions[earlierIndex];
                        if (region.Id == earlier.Id || region.SelectionBounds.Overlaps(earlier.SelectionBounds))
                            return false;
                    }
                }
                return true;
            }
        };

        /** Separates physical selection position from source sampling used by view demand. */
        struct SourceQuery
        {
            std::string WorldId;
            std::string RegionId;
            Position PhysicalPosition;
            Position SamplePosition;
        };

        /** Couples an opaque locator with strong ownership of its correctly typed retrieval capability. */
        struct RetrievalSource
        {
            ITerrainSourceRetrieval::SourceLocator Locator;
            std::shared_ptr<ITerrainSourceRetrieval> Capability;
            TerrainImage::Registration ImageRegistration;
        };

        /** Copies desired cooked-content capture inputs; creates/owns no world, job or native resource.
         * Data layer paths describe desired activated inputs. Runtime support and clipping require
         * independent validation before a later capture executor may admit this definition.
         * Native and published dimensions must be positive multiples of 256 and use an equal-axis integer ratio.
         * Output encoding belongs to the provider; valid dimensions alone do not imply cache eligibility.
         * Page follows TerrainPageIdentity's naming contract. Source and Page identify this output, not
         * the shared residency set. The application supplies original persistent names and revisions;
         * an executor resolves native names and chooses temporary private package names separately.
         */
        struct CaptureDefinition
        {
            /** Defines one oriented world-XY rectangle included in a captured image. */
            struct InclusionBox
            {
                TerrainImage::Point Center;
                TerrainImage::Point HalfExtents;
                // Radians measured from positive world X toward positive world Y.
                double OrientationRadians = 0.0;

                /** Requires finite center/orientation and positive finite half extents. */
                bool IsValid() const noexcept
                {
                    return Center.IsFinite() && HalfExtents.IsFinite() &&
                        std::isfinite(OrientationRadians) && HalfExtents.X > 0.0 && HalfExtents.Y > 0.0;
                }

                /** Compares all calibrated box values for capture-definition identity. */
                bool operator==(const InclusionBox& other) const noexcept
                {
                    return Center.X == other.Center.X && Center.Y == other.Center.Y &&
                        HalfExtents.X == other.HalfExtents.X && HalfExtents.Y == other.HalfExtents.Y &&
                        OrientationRadians == other.OrientationRadians;
                }
            };

            /** Adds an ordered slab and XY ownership to the same registered output; empty boxes own the full image. */
            struct CapturePass
            {
                double MinimumZ = 0.0;
                double MaximumZ = 0.0;
                std::vector<InclusionBox> InclusionBoxes;

                /** Compares pass geometry for in-session output matching. */
                bool operator==(const CapturePass&) const = default;
            };

            /** Supplies native exposure inputs from the game integration to the generic capture owner. */
            struct ExposureConfiguration
            {
                /** Selects whether the capture inherits scene exposure defaults or uses a native manual setting. */
                enum class Mode
                {
                    SceneDefaults,
                    Manual
                };

                Mode ExposureMode = Mode::SceneDefaults;
                double AutoExposureBias = 0.0;
                bool ApplyPhysicalCameraExposure = true;
                bool EnableEyeAdaptation = false;
            };

            // Stable output identity is independent of coverage, shared cells and private instance names.
            // Revision must change with cooked content or any capture/output configuration affecting pixels.
            TerrainImage::Identity Source;
            TerrainPageIdentity Page;
            // Original world package path and stable grid/layer names only; never FName indices.
            std::string OriginalWorldPackage;
            std::vector<std::string> TargetGrids;
            // Original cooked object paths (package.asset), resolved in the private world's own layer manager.
            std::vector<std::string> ActivatedDataLayerAssets;
            /** Exact game-integration subsystem classes admitted only during this private world's InitWorld call. */
            std::vector<SDK::UClass*> AdditionalPrivateWorldSubsystemClasses;
            // Regional Activated demand with streaming and streaming-out enabled; layers are explicit inputs.
            // Bounds describe residency demand, not exact cell membership or a capture clipping guarantee.
            Bounds StreamingBounds;
            Bounds CaptureBounds;
            TerrainImage::Registration ImageRegistration;
            // Native target dimensions are independent of the published image extent below.
            std::uint32_t CaptureWidthPixels = 0;
            std::uint32_t CaptureHeightPixels = 0;
            // Published canonical image extent consumed by cache requests and presentation.
            std::uint32_t WidthPixels = 0;
            std::uint32_t HeightPixels = 0;
            // Selects immutable payload storage, cache tile layout and texture conversion.
            TerrainImage::Encoding OutputEncoding = TerrainImage::Encoding::Bc1;
            bool SRgb = false;
            std::array<std::uint8_t, 3> OpaqueBackground{0, 0, 0};
            /** Capture-local exposure inputs supplied by the owning game's integration. */
            ExposureConfiguration Exposure;
            /** Scales private-world atmospheric sun intensity; one preserves native lighting without mutation. */
            float AtmosphericSunlightIntensityMultiplier = 1.0f;
            /** Keeps the original Z slab as the floor selector while extending native orthographic rendering depth. */
            bool IsolateFloorBySceneDepth = false;
            // Empty preserves the current unmasked capture; otherwise pixels use the boxes' world-space union.
            std::vector<InclusionBox> InclusionBoxes;
            /** Later passes inherit shared settings and contribute only outside earlier passes' coverage. */
            std::vector<CapturePass> AdditionalPasses;
        };

        /** Owns copied source metadata and exactly one acquisition kind; monostate means unavailable. */
        struct SourceDescription
        {
            TerrainImage::Identity Source;
            std::variant<std::monostate, RetrievalSource, CaptureDefinition> Acquisition;
            TerrainPageIdentity Page;
        };

        /** Releases provider-local metadata; no service jobs/cache or viewport resources are owned here. */
        virtual ~ITerrainDataProvider() = default;

        /** Returns owned applicability metadata for registration; this call must not reenter the service. */
        virtual Coverage DescribeCoverage() const = 0;

        /** Describes query's source without terrain-cache IO, conversion, capture execution or uploads.
         * Retrieval descriptions retain their capability; capture descriptions require no retrieval interface.
         */
        virtual SourceDescription DescribeSource(const SourceQuery& query) = 0;
    };
}
