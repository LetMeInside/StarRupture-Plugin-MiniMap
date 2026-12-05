// Private native streaming inputs converted from stable provider metadata; no value owns native resources.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include <array>
#include <cstdint>
#include <vector>
#include <optional>
#include <string>
#include "../ITerrainDataProvider.h"

namespace Services::Map::Terrain::Capture
{
    /** Identifies an already interned name in the current native process, including its instance number. */
    struct StreamingName final
    {
        std::int32_t ComparisonIndex = 0;
        std::uint32_t Number = 0;
        /** Rejects None and invalid comparison identities. */
        bool IsValid() const noexcept { return ComparisonIndex > 0; }
        /** Compares exact current-process name identity. */
        bool operator==(const StreamingName&) const = default;
    };

    /** Owns the exact source load identity and private destination identity for one required runtime cell. */
    struct RequiredStreamingCell final
    {
        StreamingName SourcePackage;
        StreamingName PrivatePackage;
        bool operator==(const RequiredStreamingCell&) const = default;
    };

    /** Identifies an original cooked Data Layer asset; the session resolves its own manager's instance. */
    struct StreamingDataLayer final
    {
        StreamingName AssetPackage;
        StreamingName AssetName;
        std::uint8_t State = 2; // Activated; no live-world layer state is copied.
    };

    /** Describes one retained region independently of any output image or future capture job.
     * Conversion interns stable names and supplies a unique original-name-plus-suffix package instance set.
     * The session requires effective regional streaming and streaming-out modes on its private partition.
     */
    struct PrivateStreamingDefinition final
    {
        StreamingName SourcePackage;
        StreamingName DestinationPackage;
        std::array<double, 3> SourcePosition{};
        float Radius = 0;
        std::vector<StreamingName> TargetGrids;
        std::vector<StreamingDataLayer> DataLayers;
        std::vector<RequiredStreamingCell> RequiredCells;
        std::string InstanceSuffix;

        /** Converts on the admitted game thread; returns no value for unsupported streaming metadata.
         * Interns names and generates transient identities only; never loads, registers or submits work.
         * Data Layer entries require original cooked object paths (package.asset). The optional output identifies
         * the first rejected native-context or input condition using a stable code string.
         */
        static std::optional<PrivateStreamingDefinition> FromCaptureDefinition(
            const ITerrainDataProvider::CaptureDefinition& definition, const char** rejectionReason = nullptr);
        /** Formats a native FName identity as owned UTF-8 for diagnostics. */
        static std::optional<std::string> ResolvePackagePath(StreamingName packageName);
        /** Adds a package identity pair copied from one native runtime cell and streaming object. */
        bool AddRequiredCellIdentity(StreamingName sourcePackage, StreamingName privatePackage);
        /** Interns a validated UTF-8 name through the SDK name conversion on the game thread. */
        static std::optional<StreamingName> ResolveName(const std::string& text);
    private:
        /** Checks native name-conversion context and reports the exact existing admission restriction. */
        static bool CanResolveOnCurrentGameThread(const char** rejectionReason);
        /** Converts bounds, package names, target grids and layer assets into owned native identities. */
        static bool ConvertResidencyInputs(const ITerrainDataProvider::CaptureDefinition& definition,
            PrivateStreamingDefinition& converted, const char** rejectionReason);
        /** Requires a rooted long package path with nonempty segments and no object/subobject suffix. */
        static bool IsPackagePath(const std::string& text);
        /** Generates a transient GUID/counter suffix unrelated to persistent image identity. */
        static std::string CreateInstanceSuffix();
        /** Derives a finite centered enclosing sphere, rounding native float radius outward. */
        bool SetStreamingRegion(const ITerrainDataProvider::Bounds& bounds);
        /** Converts the original world package and stores the shared suffix for later discovered cells. */
        bool SetWorldPackage(const ITerrainDataProvider::CaptureDefinition& definition, std::string suffix);
        /** Splits a cooked object path into stable native package/object names without loading it. */
        static std::optional<StreamingDataLayer> ResolveDataLayerAsset(const std::string& path);
    };
}
#endif
