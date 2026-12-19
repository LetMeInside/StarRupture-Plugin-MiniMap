// Builds the five application-owned Forgotten Engine capture definitions from accepted cooked residency metadata.
#pragma once

#include <MiniMapLib/Services/Map/Terrain/ITerrainDataProvider.h>
#include <vector>

namespace SDK { class UWorld; }
namespace MiniMap::Services { class INativeHooks; }
namespace MiniMapLib::Services::Map::Terrain { class TerrainService; }

namespace MiniMapTerrainSource
{
    /** Supplies StarRupture cooked-world inputs for the generic terrain capture batch. */
    class ForgottenEngineCaptureConfiguration final
    {
    public:
        /** Creates the five independent outputs defined by the fixed capture configuration. */
        static std::vector<MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition>
            CreateDefinitions();
#if defined(MODLOADER_CLIENT_BUILD)
        /** Submits the five logical terrain pages through the generic terrain service. */
        static bool RequestBatch(
            ::MiniMapLib::Services::Map::Terrain::TerrainService& terrainService,
            SDK::UWorld* gameplayWorld,
            MiniMap::Services::INativeHooks* hooks);
#endif

    private:
        using CaptureDefinition = MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition;

        /** Copies the common cooked residency, XY registration, and output settings into one slab definition. */
        static CaptureDefinition CreateDefinition(
            const char* regionId,
            double minimumZ,
            double maximumZ);
    };
}
