// Converts stable capture metadata to the existing private native streaming input contract.
// Name interning and transient package naming never change persistent output identity or execute streaming.
#if defined(MODLOADER_CLIENT_BUILD)
#include "PrivateStreamingDefinition.h"
#include "Native/NativeApi.h"
#include "SDK/Engine_classes.hpp"
#include <Windows.h>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <limits>
#include <sstream>

namespace Services::Map::Terrain::Capture
{
    /** Validates UTF-8 and native name capacity before the SDK interns the complete name. */
    std::optional<StreamingName> PrivateStreamingDefinition::ResolveName(const std::string& text)
    {
        if (text.empty() || text.find('\0') != std::string::npos || text.size() > 4096)
            return std::nullopt;
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), nullptr, 0);
        if (length <= 0 || length >= 1024)
            return std::nullopt;
        std::wstring wide(static_cast<std::size_t>(length), L'\0');
        if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
            static_cast<int>(text.size()), wide.data(), length) != length)
            return std::nullopt;
        const auto name = SDK::UKismetStringLibrary::Conv_StringToName(SDK::FString(wide.c_str()));
        StreamingName resolved{name.ComparisonIndex, name.Number};
        return resolved.IsValid() ? std::optional<StreamingName>(resolved) : std::nullopt;
    }

    /** Restricts package spelling before native package-path parsing, without choosing any game's mount. */
    bool PrivateStreamingDefinition::IsPackagePath(const std::string& text)
    {
        return text.size() > 1 && text.front() == '/' && text.back() != '/' &&
            text.find("//") == std::string::npos && text.find('\0') == std::string::npos &&
            text.find_first_of(".\\: \t\r\n\"'|?*<>%") == std::string::npos;
    }

    /** Uses a fresh GUID plus a never-wrapped process counter; neither input is a persistent content key. */
    std::string PrivateStreamingDefinition::CreateInstanceSuffix()
    {
        static std::atomic<std::uint64_t> sequence{0};
        const auto identity = ++sequence;
        if (!identity)
            std::terminate();
        const auto guid = SDK::UKismetGuidLibrary::NewGuid();
        std::ostringstream suffix;
        suffix << "_Terrain_" << std::hex << std::setfill('0');
        for (auto part : {guid.A, guid.B, guid.C, guid.D})
            suffix << std::setw(8) << static_cast<std::uint32_t>(part);
        suffix << '_' << identity;
        return suffix.str();
    }

    /** Encloses all box corners even when the native float sphere radius needs upward rounding. */
    bool PrivateStreamingDefinition::SetStreamingRegion(const ITerrainDataProvider::Bounds& bounds)
    {
        if (!bounds.IsValid())
            return false;
        const auto& minimum = bounds.Minimum;
        const auto& maximum = bounds.Maximum;
        SourcePosition = {minimum.X * 0.5 + maximum.X * 0.5,
            minimum.Y * 0.5 + maximum.Y * 0.5, minimum.Z * 0.5 + maximum.Z * 0.5};
        const double extentX = (std::max)(maximum.X - SourcePosition[0], SourcePosition[0] - minimum.X);
        const double extentY = (std::max)(maximum.Y - SourcePosition[1], SourcePosition[1] - minimum.Y);
        const double extentZ = (std::max)(maximum.Z - SourcePosition[2], SourcePosition[2] - minimum.Z);
        const double radius = std::hypot(extentX, extentY, extentZ);
        if (!std::isfinite(radius) || radius > (std::numeric_limits<float>::max)())
            return false;
        // One outward native ULP also covers rounding in the double-precision distance calculation.
        Radius = std::nextafter(static_cast<float>(radius), (std::numeric_limits<float>::infinity)());
        return std::isfinite(Radius) && Radius > 0;
    }

    /** Uses the engine's root/cell original-path-plus-same-suffix mapping, not the root's suffixed folder. */
    bool PrivateStreamingDefinition::SetWorldPackage(const ITerrainDataProvider::CaptureDefinition& definition,
        std::string suffix)
    {
        if (!IsPackagePath(definition.OriginalWorldPackage) || suffix.empty())
            return false;
        const auto source = ResolveName(definition.OriginalWorldPackage);
        const auto destination = ResolveName(definition.OriginalWorldPackage + suffix);
        if (!source || !destination)
            return false;
        SourcePackage = *source;
        DestinationPackage = *destination;
        InstanceSuffix = std::move(suffix);
        return true;
    }

    /** Stores a native cell's source/destination pair without deriving either package name. */
    bool PrivateStreamingDefinition::AddRequiredCellIdentity(StreamingName sourcePackage,
        StreamingName privatePackage)
    {
        if (!sourcePackage.IsValid() || !privatePackage.IsValid() || sourcePackage == privatePackage)
            return false;
        for (const auto& existing : RequiredCells)
        {
            if (existing.SourcePackage == sourcePackage && existing.PrivatePackage == privatePackage)
                return true;
            if (existing.PrivatePackage == privatePackage && existing.SourcePackage != sourcePackage)
                return false;
        }
        RequiredCells.push_back({sourcePackage, privatePackage});
        return true;
    }

    /** Converts a native FName identity using the existing SDK name conversion without loading its package. */
    std::optional<std::string> PrivateStreamingDefinition::ResolvePackagePath(StreamingName packageName)
    {
        const SDK::FName name(packageName.ComparisonIndex, packageName.Number);
        const auto text = SDK::UKismetStringLibrary::Conv_NameToString(name);
        const auto count = text.Num();
        if (count < 2 || text.Max() < count || !text.CStr() || text.CStr()[count - 1] != 0)
            return std::nullopt;
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            text.CStr(), count - 1, nullptr, 0, nullptr, nullptr);
        if (size <= 0)
            return std::nullopt;
        std::string package(static_cast<std::size_t>(size), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
            text.CStr(), count - 1, package.data(), size, nullptr, nullptr) != size)
            return std::nullopt;
        return package;
    }

    /** Resolves an explicit asset object identity, leaving instance lookup to the loaded private manager. */
    std::optional<StreamingDataLayer> PrivateStreamingDefinition::ResolveDataLayerAsset(const std::string& path)
    {
        const auto separator = path.find('.');
        if (separator == std::string::npos || !IsPackagePath(path.substr(0, separator)))
            return std::nullopt;
        const auto object = path.substr(separator + 1);
        if (object.empty() || object.find_first_of("./\\: \t\r\n\"'|?*<>%") != std::string::npos)
            return std::nullopt;
        const auto packageName = ResolveName(path.substr(0, separator));
        const auto objectName = ResolveName(object);
        if (!packageName || !objectName)
            return std::nullopt;
        return StreamingDataLayer{*packageName, *objectName, 2};
    }

    /** Converts residency inputs only, deliberately ignoring output identity, capture geometry and pixel settings. */
    std::optional<PrivateStreamingDefinition> PrivateStreamingDefinition::FromCaptureDefinition(
        const ITerrainDataProvider::CaptureDefinition& definition, const char** rejectionReason)
    {
        if (rejectionReason)
            *rejectionReason = nullptr;
        if (!CanResolveOnCurrentGameThread(rejectionReason))
            return std::nullopt;
        if (definition.TargetGrids.empty())
        {
            if (rejectionReason) *rejectionReason = "capture-definition-has-no-target-grids";
            return std::nullopt;
        }
        PrivateStreamingDefinition converted;
        if (!ConvertResidencyInputs(definition, converted, rejectionReason))
            return std::nullopt;
        return converted;
    }

    /** Identifies which existing native context guard prevented safe SDK name conversion. */
    bool PrivateStreamingDefinition::CanResolveOnCurrentGameThread(const char** rejectionReason)
    {
        const auto* api = MiniMapNative::Get();
        if (!api)
        {
            if (rejectionReason) *rejectionReason = "native-api-unavailable";
            return false;
        }
        if (!api->captureAdmission.IsComplete())
        {
            if (rejectionReason) *rejectionReason = "capture-admission-bindings-incomplete";
            return false;
        }
        if (!api->player.isGameThread())
        {
            if (rejectionReason) *rejectionReason = "not-on-native-game-thread";
            return false;
        }
        if (!api->asset.exitPurge || *api->asset.exitPurge)
        {
            if (rejectionReason) *rejectionReason = "exit-purge-active-or-unavailable";
            return false;
        }
        if (api->world.isGarbageCollectingAndLocking())
        {
            if (rejectionReason) *rejectionReason = "garbage-collection-locking-active";
            return false;
        }
        if (api->world.isIncrementalPurgePending())
        {
            if (rejectionReason) *rejectionReason = "incremental-purge-pending";
            return false;
        }
        if (api->world.isIncrementalReachabilityPending())
        {
            if (rejectionReason) *rejectionReason = "incremental-reachability-pending";
            return false;
        }
        return true;
    }

    /** Converts only copied residency metadata and preserves the current package/name resolution rules. */
    bool PrivateStreamingDefinition::ConvertResidencyInputs(
        const ITerrainDataProvider::CaptureDefinition& definition,
        PrivateStreamingDefinition& converted, const char** rejectionReason)
    {
        if (!converted.SetStreamingRegion(definition.StreamingBounds))
        {
            if (rejectionReason) *rejectionReason = "invalid-streaming-bounds";
            return false;
        }
        if (!converted.SetWorldPackage(definition, CreateInstanceSuffix()))
        {
            if (rejectionReason) *rejectionReason = "invalid-world-package-identity";
            return false;
        }
        for (const auto& grid : definition.TargetGrids)
        {
            const auto name = ResolveName(grid);
            if (!name)
            {
                if (rejectionReason) *rejectionReason = "target-grid-name-resolution-failed";
                return false;
            }
            converted.TargetGrids.push_back(*name);
        }
        for (const auto& asset : definition.ActivatedDataLayerAssets)
        {
            const auto layer = ResolveDataLayerAsset(asset);
            if (!layer)
            {
                if (rejectionReason) *rejectionReason = "data-layer-asset-resolution-failed";
                return false;
            }
            converted.DataLayers.push_back(*layer);
        }
        return true;
    }
}
#endif
