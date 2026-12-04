// Defines the accepted five-floor Forgotten Engine capture metadata outside the generic terrain service.
#include "ForgottenEngineCaptureConfiguration.h"
#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "ForgottenEngineInfectionDiagnostics.h"
#endif
#if defined(MODLOADER_CLIENT_BUILD)
#include "SDK/Chimera_classes.hpp"
#include "Services/Map/Terrain/TerrainService.h"
#endif
#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace MiniMapTerrainSource
{
    namespace
    {
        constexpr char kOriginalWorldPackage[] = "/Game/Chimera/Maps/ChimeraMain/ChimeraMain";
        constexpr char kCaptureConfigurationRevision[] = "1";
        using InclusionBox = Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition::InclusionBox;
        constexpr double kInclusionOrientationRadians = -0.26179938779914943654;
        constexpr std::array<InclusionBox, 13> kLevel1InclusionBoxes{{
            {{5068.058684, 440482.311092}, {1306.152344, 878.90625}, kInclusionOrientationRadians},
            {{12007.536515, 438648.158909}, {6237.792969, 488.28125}, kInclusionOrientationRadians},
            {{19205.571693, 436694.175898}, {1391.601562, 708.007812}, kInclusionOrientationRadians},
            {{7963.177475, 437090.573072}, {317.382812, 2307.128906}, kInclusionOrientationRadians},
            {{7463.326131, 437300.333728}, {292.96875, 305.175781}, kInclusionOrientationRadians},
            {{10963.524991, 435553.648754}, {3002.929688, 378.417969}, kInclusionOrientationRadians},
            {{9776.055971, 434140.472249}, {976.5625, 1293.945312}, kInclusionOrientationRadians},
            {{10781.534824, 437232.669553}, {732.421875, 488.28125}, kInclusionOrientationRadians},
            {{12283.008814, 436893.539053}, {903.320312, 1330.566406}, kInclusionOrientationRadians},
            {{13663.412526, 436574.211588}, {366.210938, 1354.980469}, kInclusionOrientationRadians},
            {{15387.677712, 436453.412639}, {1525.878906, 1000.976562}, kInclusionOrientationRadians},
            {{6968.797281, 440642.8051}, {415.039062, 329.589844}, kInclusionOrientationRadians},
            {{16186.721376, 438539.361595}, {561.523438, 488.28125}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 2> kLevel2InclusionBoxes{{
            {{5175.644753, 440365.019951}, {1416.015625, 769.042969}, kInclusionOrientationRadians},
            {{19023.23313, 436768.308667}, {1147.460938, 732.421875}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 16> kLevel3InclusionBoxes{{
            {{428.523275, 442268.889752}, {854.492188, 1745.605469}, kInclusionOrientationRadians},
            {{1202.186366, 445486.390145}, {1257.324219, 1684.570312}, kInclusionOrientationRadians},
            {{2043.829456, 448344.458838}, {866.699219, 1416.015625}, kInclusionOrientationRadians},
            {{11818.397248, 442894.537987}, {9741.210938, 634.765625}, kInclusionOrientationRadians},
            {{12235.346302, 438460.740973}, {8728.027344, 732.421875}, kInclusionOrientationRadians},
            {{6935.825859, 436746.606322}, {1708.984375, 952.148438}, kInclusionOrientationRadians},
            {{8327.976163, 438357.691616}, {390.625, 964.355469}, kInclusionOrientationRadians},
            {{15672.130082, 436288.730315}, {1232.910156, 988.769531}, kInclusionOrientationRadians},
            {{7674.071196, 441907.157123}, {622.558594, 1416.015625}, kInclusionOrientationRadians},
            {{8205.395101, 440399.923254}, {280.761719, 219.726562}, kInclusionOrientationRadians},
            {{11288.462565, 440963.959172}, {305.175781, 1440.429688}, kInclusionOrientationRadians},
            {{12790.041831, 439398.948542}, {1550.292969, 585.9375}, kInclusionOrientationRadians},
            {{14719.668808, 440044.57023}, {292.96875, 1440.429688}, kInclusionOrientationRadians},
            {{16182.942237, 438666.750699}, {476.074219, 537.109375}, kInclusionOrientationRadians},
            {{18644.075461, 439928.21464}, {622.558594, 2050.78125}, kInclusionOrientationRadians},
            {{19313.384598, 436766.388707}, {1452.636719, 903.320312}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 2> kLevel4InclusionBoxes{{
            {{4560.195392, 440567.842056}, {817.871094, 805.664062}, kInclusionOrientationRadians},
            {{19923.361696, 436590.308187}, {842.285156, 793.457031}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 17> kLevel5InclusionBoxes{{
            {{5147.436879, 440448.40412}, {1391.601562, 842.285156}, kInclusionOrientationRadians},
            {{12139.55132, 438574.872702}, {5969.238281, 451.660156}, kInclusionOrientationRadians},
            {{19307.065773, 436742.806534}, {1452.636719, 781.25}, kInclusionOrientationRadians},
            {{8875.036348, 436201.72114}, {1159.667969, 292.96875}, kInclusionOrientationRadians},
            {{9735.287515, 437525.648323}, {1110.839844, 1159.667969}, kInclusionOrientationRadians},
            {{11829.746586, 435296.27008}, {1977.539062, 305.175781}, kInclusionOrientationRadians},
            {{11575.54361, 437083.103784}, {366.210938, 1354.980469}, kInclusionOrientationRadians},
            {{12272.684016, 436807.842034}, {378.417969, 488.28125}, kInclusionOrientationRadians},
            {{12828.104546, 436380.98928}, {268.554688, 1708.984375}, kInclusionOrientationRadians},
            {{13212.114751, 433333.521912}, {1208.496094, 1208.496094}, kInclusionOrientationRadians},
            {{13751.876067, 436904.362017}, {512.695312, 964.355469}, kInclusionOrientationRadians},
            {{15338.759461, 435657.710729}, {1342.773438, 292.96875}, kInclusionOrientationRadians},
            {{16559.22811, 436392.249629}, {378.417969, 732.421875}, kInclusionOrientationRadians},
            {{15396.597003, 437335.65813}, {988.769531, 146.484375}, kInclusionOrientationRadians},
            {{9538.014739, 440232.413628}, {854.492188, 524.902344}, kInclusionOrientationRadians},
            {{13279.795212, 439292.994816}, {2490.234375, 585.9375}, kInclusionOrientationRadians},
            {{13720.380982, 435425.599515}, {400.0, 1050.0}, kInclusionOrientationRadians}
        }};
        constexpr double kImageMinimumX = -2124.5304861843215;
        constexpr double kImageMinimumY = 428405.29135455645;
        constexpr double kImageMaximumX = 22875.46951381568;
        constexpr double kImageMaximumY = 453405.29135455645;
        constexpr std::uint32_t kImageDimensionPixels = 2048;
        constexpr std::array<std::uint8_t, 3> kOpaqueBackground{0, 0, 0};
        constexpr Services::Map::Terrain::ITerrainDataProvider::Bounds kStreamingBounds{
            {-3000.0, 424000.0, 2500.0},
            {27000.0, 456000.0, 10500.0}};
        constexpr Services::Map::Terrain::TerrainImage::Registration kImageRegistration{
            {-2124.5304861843215, 428405.29135455645},
            {25000.0, 0.0},
            {0.0, 25000.0}};
    }

    /** Copies shared content and imaging values into one output with an independent Z slab and cache page. */
    ForgottenEngineCaptureConfiguration::CaptureDefinition
        ForgottenEngineCaptureConfiguration::CreateDefinition(
            const char* regionId,
            double minimumZ,
            double maximumZ)
    {
        CaptureDefinition definition;
        definition.Source.SourceId = std::string("StarRupture.ForgottenEngineCapture/") + regionId;
        definition.Source.ContentRevision = kCaptureConfigurationRevision;
        definition.Page = {regionId, 0, 0, regionId};
        definition.OriginalWorldPackage = kOriginalWorldPackage;
        definition.TargetGrids = {"MainGrid"};
        definition.ActivatedDataLayerAssets = {};
        definition.StreamingBounds = kStreamingBounds;
        definition.CaptureBounds = {
            {kImageMinimumX, kImageMinimumY, minimumZ},
            {kImageMaximumX, kImageMaximumY, maximumZ}};
        definition.ImageRegistration = kImageRegistration;
        definition.CaptureWidthPixels = kImageDimensionPixels;
        definition.CaptureHeightPixels = kImageDimensionPixels;
        definition.WidthPixels = kImageDimensionPixels;
        definition.HeightPixels = kImageDimensionPixels;
        definition.OutputEncoding = Services::Map::Terrain::TerrainImage::Encoding::Rgba8;
        definition.SRgb = true;
        definition.OpaqueBackground = kOpaqueBackground;
        definition.Exposure.ExposureMode =
            Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::Manual;
        definition.Exposure.AutoExposureBias = 2.5999973;
        definition.Exposure.ApplyPhysicalCameraExposure = false;
        definition.Exposure.EnableEyeAdaptation = true;
        definition.AtmosphericSunlightIntensityMultiplier = 0.05f;
        definition.IsolateFloorBySceneDepth = true;
        return definition;
    }

    /** Returns the five independently calibrated capture slabs in physical elevation order. */
    std::vector<Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition>
        ForgottenEngineCaptureConfiguration::CreateDefinitions()
    {
        auto level5 = CreateDefinition("ChimeraMain_ForgottenEngine1_Level5", 4985.0, 5445.0);
        level5.InclusionBoxes.assign(kLevel5InclusionBoxes.begin(), kLevel5InclusionBoxes.end());
        auto level4 = CreateDefinition("ChimeraMain_ForgottenEngine1_Level4", 5468.0, 5820.0);
        level4.InclusionBoxes.assign(kLevel4InclusionBoxes.begin(), kLevel4InclusionBoxes.end());
        auto level3 = CreateDefinition("ChimeraMain_ForgottenEngine1_Level3", 6185.0, 6640.0);
        level3.InclusionBoxes.assign(kLevel3InclusionBoxes.begin(), kLevel3InclusionBoxes.end());
        auto level2 = CreateDefinition("ChimeraMain_ForgottenEngine1_Level2", 6810.0, 7110.0);
        level2.InclusionBoxes.assign(kLevel2InclusionBoxes.begin(), kLevel2InclusionBoxes.end());
        auto level1 = CreateDefinition("ChimeraMain_ForgottenEngine1_Level1", 7468.0, 7740.0);
        level1.InclusionBoxes.assign(kLevel1InclusionBoxes.begin(), kLevel1InclusionBoxes.end());
        return {
            level5,
            level4,
            level3,
            level2,
            level1};
    }

#if defined(MODLOADER_CLIENT_BUILD)
    /** Submits the one accepted gameplay-generation batch without taking ownership of hooks or the world. */
    bool ForgottenEngineCaptureConfiguration::RequestBatch(
        ::Services::Map::Terrain::TerrainService& terrainService,
        SDK::UWorld* gameplayWorld,
        MiniMap::Services::INativeHooks* hooks)
    {
        auto definitions = CreateDefinitions();
        if (!hooks || !gameplayWorld || definitions.size() != 5)
        {
            terrainService.RejectPrivateCaptureBatchAdmission(
                definitions, "Capture batch world or native hooks are unavailable.");
            return false;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        auto perspective = CreateDefinition(
            "ChimeraMain_ForgottenEngine1_Level1_Infection_PerspectiveReference", 7468.0, 7740.0);
        perspective.InclusionBoxes.clear();
        perspective.IsolateFloorBySceneDepth = false;
        perspective.IsPerspectiveReference = true;
        perspective.PerspectiveReference.CameraPosition = {12553.528360, 435629.815588, 7595.350985};
        perspective.PerspectiveReference.PitchDegrees = -20.4730950639;
        perspective.PerspectiveReference.YawDegrees = -12.5399386048;
        perspective.PerspectiveReference.RollDegrees = 0.0;
        perspective.PerspectiveReference.FieldOfViewDegrees = 90.0;
        definitions.push_back(std::move(perspective));
#endif
        for (auto& definition : definitions)
        {
            definition.AdditionalPrivateWorldSubsystemClasses.push_back(SDK::UCrWeatherSubsystem::StaticClass());
            definition.AdditionalPrivateWorldSubsystemClasses.push_back(
                SDK::UCrEnviroWaveVisualsWorldSubsystem::StaticClass());
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        ForgottenEngineInfectionDiagnostics::ResetOneShotState();
        const auto& camera = definitions.back().PerspectiveReference;
        ForgottenEngineInfectionDiagnostics::LogPerspectiveCamera(camera.CameraPosition.X,
            camera.CameraPosition.Y, camera.CameraPosition.Z, camera.PitchDegrees,
            camera.YawDegrees, camera.RollDegrees, camera.FieldOfViewDegrees);
        return terrainService.RequestPrivateCaptureBatch(definitions, gameplayWorld, *hooks,
            &ForgottenEngineInfectionDiagnostics::Observe);
#else
        return terrainService.RequestPrivateCaptureBatch(definitions, gameplayWorld, *hooks);
#endif
    }
#endif
}
