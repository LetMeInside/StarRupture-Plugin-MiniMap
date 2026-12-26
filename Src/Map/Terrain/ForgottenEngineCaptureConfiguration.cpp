// Defines the five Forgotten Engine pages and their approved capture passes.
#include "ForgottenEngineCaptureConfiguration.h"
#if defined(MODLOADER_CLIENT_BUILD)
#include "SDK/Chimera_classes.hpp"
#include <MiniMapLib/Services/Map/Terrain/TerrainService.h>
#include "Services/Map/Terrain/Host/StarRuptureTerrainHandleAdapter.h"
#include "Services/Map/Terrain/Host/StarRuptureTerrainNativeBindings.h"
#endif
#include <array>
#include <cstdint>
#include <string>

namespace MiniMapTerrainSource
{
    namespace
    {
        constexpr char kOriginalWorldPackage[] = "/Game/Chimera/Maps/ChimeraMain/ChimeraMain";
        constexpr char kCaptureConfigurationRevision[] = "1";
        using InclusionBox = MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition::InclusionBox;
        constexpr double kInclusionOrientationRadians = -0.2617993877991494;
        // The long spines use their individually calibrated orientations.
        constexpr std::array<InclusionBox, 24> kLevel1InclusionBoxes{{
            {{4551.563717239597, 440582.79255523364}, {585.9375, 646.97265625}, kInclusionOrientationRadians},
            // West stair doorway.
            {{5212.287856024367, 440431.0273531998}, {91.552734375, 231.93359375}, kInclusionOrientationRadians},
            {{5814.78970522155, 440250.63099623914}, {537.109375, 653.076171875}, kInclusionOrientationRadians},
            // Main spine.
            {{12196.617184178078, 438622.77019348124}, {6073.435286994298, 292.96875}, -0.24979996374938812},
            {{8073.643483297004, 437408.5091330474}, {268.5546875, 1971.435546875}, kInclusionOrientationRadians},
            {{10713.90918199723, 435588.9389868522}, {2752.685546875, 250.244140625}, kInclusionOrientationRadians},
            // Upper room.
            {{9729.314905410814, 434178.27177715517}, {750.732421875, 1159.66796875}, kInclusionOrientationRadians},
            {{10035.89130385607, 435416.7591665279}, {201.416015625, 115.966796875}, kInclusionOrientationRadians},
            {{11529.588325193828, 436463.5350305447}, {262.451171875, 805.6640625}, kInclusionOrientationRadians},
            {{12732.279173356485, 436141.2749890352}, {238.037109375, 805.6640625}, kInclusionOrientationRadians},
            // Central U base.
            {{12286.478089832455, 436835.7400445928}, {372.314453125, 250.244140625}, kInclusionOrientationRadians},
            {{13742.586132430013, 435384.014580808}, {225.830078125, 897.216796875}, kInclusionOrientationRadians},
            {{15155.997616359971, 435706.681617225}, {1055.908203125, 244.140625}, kInclusionOrientationRadians},
            {{16625.008676469908, 436166.1025763448}, {244.140625, 1031.494140625}, kInclusionOrientationRadians},
            {{13946.595053090343, 436334.04362585675}, {103.759765625, 85.44921875}, kInclusionOrientationRadians},
            {{14076.781068686601, 437032.1440119374}, {512.6953125, 622.55859375}, kInclusionOrientationRadians},
            {{15245.194301312375, 435992.4038303473}, {103.759765625, 67.138671875}, kInclusionOrientationRadians},
            // East room.
            {{15320.740720462683, 436698.8260278271}, {640.869140625, 634.765625}, kInclusionOrientationRadians},
            {{15625.056906057649, 437362.90602416534}, {115.966796875, 85.44921875}, kInclusionOrientationRadians},
            {{15983.279543952682, 438063.09242488956}, {109.86328125, 122.0703125}, kInclusionOrientationRadians},
            {{16209.570404990132, 438577.47098666243}, {439.453125, 433.349609375}, kInclusionOrientationRadians},
            {{18634.97382884229, 436922.8930273332}, {610.3515625, 634.765625}, kInclusionOrientationRadians},
            // East stair doorway.
            {{19304.019779026185, 436825.7674217453}, {61.03515625, 201.416015625}, kInclusionOrientationRadians},
            {{19960.737943699336, 436611.8873738063}, {628.662109375, 616.455078125}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 2> kLevel2InclusionBoxes{{
            // West staircase landing.
            {{4517.77016308535, 440598.16633512196}, {622.55859375, 653.076171875}, kInclusionOrientationRadians},
            // East staircase landing.
            {{19921.472127141722, 436654.00273935974}, {592.041015625, 610.3515625}, kInclusionOrientationRadians}
        }};
        // The Main Engine restroom and its two blocked doorways are excluded.
        // The long spines use their individually calibrated orientations.
        constexpr std::array<InclusionBox, 40> kLevel3InclusionBoxes{{
            {{4537.036499291219, 440599.3227602378}, {604.248046875, 610.3515625}, kInclusionOrientationRadians},
            // West stair doorway.
            {{5193.021519818497, 440429.87092808395}, {73.2421875, 189.208984375}, kInclusionOrientationRadians},
            {{5798.682781187342, 440261.26565787}, {555.419921875, 610.3515625}, kInclusionOrientationRadians},
            // Upper main spine.
            {{12273.682529001557, 438627.39589394466}, {6146.759569733813, 305.17578125}, -0.2488001200582331},
            // West lower hall.
            {{1247.771007027657, 445467.85695321835}, {1196.2890625, 1629.638671875}, kInclusionOrientationRadians},
            {{611.8825985837161, 443047.52475797466}, {512.6953125, 567.626953125}, kInclusionOrientationRadians},
            {{815.9745468317906, 443738.45975777204}, {201.416015625, 152.587890625}, kInclusionOrientationRadians},
            {{1642.1912199276371, 447175.67496222706}, {207.51953125, 122.0703125}, kInclusionOrientationRadians},
            {{1857.7643917465052, 447933.0406452171}, {537.109375, 665.283203125}, kInclusionOrientationRadians},
            // Lower main spine.
            {{10942.893861804841, 442952.20133022347}, {8844.529186085872, 390.625}, -0.2507998314336087},
            {{7114.749966972502, 441046.014900052}, {244.140625, 781.25}, kInclusionOrientationRadians},
            // West spine link lower hall.
            {{7826.569542299156, 442523.45304632385}, {549.31640625, 830.078125}, kInclusionOrientationRadians},
            {{8244.88179186842, 444155.3621356249}, {518.798828125, 109.86328125}, kInclusionOrientationRadians},
            {{7869.742019318153, 440161.28236025514}, {79.345703125, 122.0703125}, kInclusionOrientationRadians},
            {{8057.07692697389, 440648.18619221705}, {402.83203125, 396.728515625}, kInclusionOrientationRadians},
            {{8165.57629945109, 437680.8605533372}, {250.244140625, 1635.7421875}, kInclusionOrientationRadians},
            {{8526.701123723304, 437849.4880707262}, {54.931640625, 195.3125}, kInclusionOrientationRadians},
            {{6881.98018752883, 437418.1919579755}, {921.630859375, 231.93359375}, kInclusionOrientationRadians},
            {{6866.266154258268, 437100.14247899066}, {97.65625, 79.345703125}, kInclusionOrientationRadians},
            {{6784.431300970966, 436723.9841282124}, {335.693359375, 305.17578125}, kInclusionOrientationRadians},
            {{6411.432362364316, 436817.6100682464}, {48.828125, 91.552734375}, kInclusionOrientationRadians},
            {{6177.1903335162915, 436886.69385505293}, {195.3125, 280.76171875}, kInclusionOrientationRadians},
            {{10094.61394088878, 438819.50845309545}, {231.93359375, 73.2421875}, kInclusionOrientationRadians},
            {{12042.146241148888, 438329.2628677238}, {250.244140625, 67.138671875}, kInclusionOrientationRadians},
            {{13211.043535157298, 438022.3766061027}, {238.037109375, 61.03515625}, kInclusionOrientationRadians},
            {{11389.30652864943, 440797.92397810135}, {201.416015625, 1611.328125}, kInclusionOrientationRadians},
            {{14722.291521645933, 439936.4474625595}, {225.830078125, 1605.224609375}, kInclusionOrientationRadians},
            {{15144.29770023227, 436771.37908998126}, {427.24609375, 622.55859375}, kInclusionOrientationRadians},
            {{15242.458170110687, 436005.7746231798}, {97.65625, 91.552734375}, kInclusionOrientationRadians},
            {{15549.84259725832, 435620.1076456802}, {677.490234375, 213.623046875}, kInclusionOrientationRadians},
            {{16632.907206899064, 436195.5802932115}, {219.7265625, 1013.18359375}, kInclusionOrientationRadians},
            {{15980.966693720973, 438101.6250973013}, {85.44921875, 122.0703125}, kInclusionOrientationRadians},
            {{16132.92834113663, 438598.00716577825}, {286.865234375, 396.728515625}, kInclusionOrientationRadians},
            {{18206.247792117734, 439072.43126119784}, {238.037109375, 1599.12109375}, kInclusionOrientationRadians},
            {{18914.310476096012, 439710.4724258106}, {280.76171875, 799.560546875}, kInclusionOrientationRadians},
            {{19851.173316725275, 440660.0174094766}, {378.41796875, 531.005859375}, kInclusionOrientationRadians},
            {{19132.710949735556, 441516.00537655264}, {537.109375, 268.5546875}, kInclusionOrientationRadians},
            {{18708.5698983182, 436985.3177364142}, {518.798828125, 628.662109375}, kInclusionOrientationRadians},
            // East stair doorway.
            {{19294.2316793353, 436859.98425686953}, {79.345703125, 219.7265625}, kInclusionOrientationRadians},
            {{19981.27412281514, 436688.52943765983}, {628.662109375, 634.765625}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 2> kLevel4InclusionBoxes{{
            // West staircase landing.
            {{4546.091454836226, 440609.5341408987}, {622.55859375, 622.55859375}, kInclusionOrientationRadians},
            // East staircase landing.
            {{19945.477581605086, 436672.8457945956}, {622.55859375, 610.3515625}, kInclusionOrientationRadians}
        }};
        constexpr std::array<InclusionBox, 33> kLevel5InclusionBoxes{{
            {{4535.880074175365, 440618.58909644367}, {598.14453125, 616.455078125}, kInclusionOrientationRadians},
            // West stair doorway.
            {{5215.447268196029, 440442.81843994645}, {103.759765625, 195.3125}, kInclusionOrientationRadians},
            {{5827.00407293822, 440272.63346364675}, {531.005859375, 616.455078125}, kInclusionOrientationRadians},
            // Main spine.
            {{12146.71670598962, 438648.7786350004}, {5993.65234375, 341.796875}, kInclusionOrientationRadians},
            {{6969.303589281992, 440408.8729347606}, {219.7265625, 42.724609375}, kInclusionOrientationRadians},
            {{10816.136406399924, 435593.14140634565}, {2679.443359375, 244.140625}, kInclusionOrientationRadians},
            {{9461.038382676545, 436360.64358544}, {231.93359375, 170.8984375}, kInclusionOrientationRadians},
            // Upper room approach shoulder, retained west edge.
            {{9718.862585017956, 436285.2409742901}, {36.62109375, 164.794921875}, kInclusionOrientationRadians},
            // West large room, upper wall edge.
            {{9150.74769763611, 436617.5533933569}, {671.38671875, 9.1552734375}, kInclusionOrientationRadians},
            // West large room.
            {{9740.39320558974, 437521.1208453584}, {1007.080078125, 1016.2353515625}, kInclusionOrientationRadians},
            // West large room lower doorway, retained upper end.
            {{10033.428684511357, 438614.7441411141}, {213.623046875, 115.966796875}, kInclusionOrientationRadians},
            // Central west link.
            {{11718.673065626508, 437098.4623682953}, {231.93359375, 1327.5146484375}, kInclusionOrientationRadians},
            // Central transverse link.
            {{11817.994032136405, 436973.907618206}, {1141.357421875, 201.416015625}, kInclusionOrientationRadians},
            // Central east link.
            {{12885.624081476151, 436807.8946711933}, {213.623046875, 1330.56640625}, kInclusionOrientationRadians},
            // Large upper room.
            {{13224.32911848343, 433355.5243794069}, {970.458984375, 1013.18359375}, kInclusionOrientationRadians},
            {{13755.84350746846, 435291.99873706617}, {238.037109375, 1019.287109375}, kInclusionOrientationRadians},
            {{15429.195598589711, 435665.07256022934}, {1281.73828125, 262.451171875}, kInclusionOrientationRadians},
            {{16697.985019594027, 436367.70747615444}, {238.037109375, 769.04296875}, kInclusionOrientationRadians},
            {{9414.797664104877, 439772.5612453467}, {109.86328125, 61.03515625}, kInclusionOrientationRadians},
            {{9607.604834163983, 440232.72349164356}, {811.767578125, 433.349609375}, kInclusionOrientationRadians},
            {{11162.025297671615, 439784.62366203166}, {231.93359375, 512.6953125}, kInclusionOrientationRadians},
            {{14445.84295662554, 438904.7273722239}, {225.830078125, 512.6953125}, kInclusionOrientationRadians},
            {{11441.428686450601, 439671.8448035859}, {67.138671875, 97.65625}, kInclusionOrientationRadians},
            {{14158.117756447424, 438962.8666342237}, {67.138671875, 115.966796875}, kInclusionOrientationRadians},
            {{12784.76601363362, 439261.34805685806}, {1336.669921875, 207.51953125}, kInclusionOrientationRadians},
            {{11914.992115786372, 439835.6197849233}, {103.759765625, 122.0703125}, kInclusionOrientationRadians},
            {{13274.126503827698, 439484.07847192895}, {128.173828125, 134.27734375}, kInclusionOrientationRadians},
            {{15050.6272658481, 438331.9523226567}, {103.759765625, 103.759765625}, kInclusionOrientationRadians},
            {{15237.538892533863, 438793.6942750394}, {396.728515625, 390.625}, kInclusionOrientationRadians},
            {{18063.529402597662, 437101.286397238}, {122.0703125, 207.51953125}, kInclusionOrientationRadians},
            {{18705.833767116517, 436998.6885292467}, {524.90234375, 616.455078125}, kInclusionOrientationRadians},
            {{19276.85491239116, 436795.1332797627}, {79.345703125, 201.416015625}, kInclusionOrientationRadians},
            {{19969.059755098468, 436666.5269702523}, {622.55859375, 634.765625}, kInclusionOrientationRadians}
        }};
        constexpr double kImageMinimumX = -2124.5304861843215;
        constexpr double kImageMinimumY = 428405.29135455645;
        constexpr double kImageMaximumX = 22875.46951381568;
        constexpr double kImageMaximumY = 453405.29135455645;
        constexpr std::uint32_t kImageDimensionPixels = 2048;
        constexpr std::array<std::uint8_t, 3> kOpaqueBackground{0, 0, 0};
        constexpr MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::Bounds kStreamingBounds{
            {-3000.0, 424000.0, 2500.0},
            {27000.0, 456000.0, 10500.0}};
        constexpr MiniMapLib::Services::Map::Terrain::TerrainImage::Registration kImageRegistration{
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
        definition.OutputEncoding = MiniMapLib::Services::Map::Terrain::TerrainImage::Encoding::Rgba8;
        definition.SRgb = true;
        definition.EnableNiagaraParticles = true;
        definition.OpaqueBackground = kOpaqueBackground;
        definition.Exposure.ExposureMode =
            MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition::ExposureConfiguration::Mode::Manual;
        definition.Exposure.AutoExposureBias = 2.5999973;
        definition.Exposure.ApplyPhysicalCameraExposure = false;
        definition.Exposure.EnableEyeAdaptation = true;
        definition.AtmosphericSunlightIntensityMultiplier = 0.05f;
        definition.IsolateFloorBySceneDepth = true;
        return definition;
    }

    /** Returns the five independently calibrated capture slabs in physical elevation order. */
    std::vector<MiniMapLib::Services::Map::Terrain::ITerrainDataProvider::CaptureDefinition>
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
        level1.AdditionalPasses.push_back({7760.0, 8020.0, {
            {{21970.9626756578, 436177.630177924}, {177.001953125, 189.208984375}, -0.249660971917379},
            {{21632.3404753239, 436257.673542052}, {170.8984375, 85.44921875}, -0.249660971917379},
            {{21005.4264021485, 436417.524606453}, {476.07421875, 207.51953125}, -0.249660971917379},
            {{21225.4332186744, 436613.379174266}, {91.552734375, 36.62109375}, -0.249660971917379},
            {{21347.3478964816, 437042.105827219}, {408.935546875, 408.935546875}, -0.249660971917379}
        }});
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
        ::MiniMapLib::Services::Map::Terrain::TerrainService& terrainService,
        SDK::UWorld* gameplayWorld,
        MiniMap::Services::INativeHooks* hooks)
    {
        auto definitions = CreateDefinitions();
        if (!hooks || !gameplayWorld || definitions.size() != 5)
        {
            terrainService.RejectPrivateCaptureBatchAdmission(
                definitions, "Capture batch world or native hooks are unavailable.",
                Host::StarRuptureTerrainNativeBindings::DiagnosticBindings());
            return false;
        }
        for (auto& definition : definitions)
        {
            definition.AdditionalPrivateWorldSubsystemClasses.push_back(
                Host::StarRuptureTerrainHandleAdapter::ToHandle(SDK::UCrWeatherSubsystem::StaticClass()));
            definition.AdditionalPrivateWorldSubsystemClasses.push_back(
                Host::StarRuptureTerrainHandleAdapter::ToHandle(
                    SDK::UCrEnviroWaveVisualsWorldSubsystem::StaticClass()));
        }
        return terrainService.RequestPrivateCaptureBatch(
            definitions, Host::StarRuptureTerrainHandleAdapter::ToHandle(gameplayWorld),
            Host::StarRuptureTerrainNativeBindings::Bind(*hooks));
    }
#endif
}
