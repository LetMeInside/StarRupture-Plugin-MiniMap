// Composes MiniMap services and lifecycle events around the V2 Building Map pipeline.
#include "BuildingMapLoadingTrace.h"
#include "plugin.h"
#include "plugin_helpers.h"
#include "DiagnosticExports.h"
#include "ForgottenEngineDiagnostics.h"
#include "Config/Config.h"
#include "Services/Runtime.h"
#include "Services/Textures.h"
#include "Services/RuntimeEvents.h"
#include "Services/NativeHooks.h"
#include "Map/MapTransform.h"

#ifdef MODLOADER_CLIENT_BUILD
#include <MiniMapLib/Library.h>
#include "Native/Fingerprints.h"
#include "Native/NativeApi.h"
#include "Native/MassLifecycle.h"
#include "Native/TexturePublication.h"
#include "Services/Map/Buildings/BuildingMapServiceABI.h"
#include "Map/Buildings/BuildingCollectorV2.h"
#include "UI/MiniMapUI.h"
#include "Input/MouseWheel.h"
#include "SDK/CommonUI_classes.hpp"
#include "SDK/ChimeraUI_classes.hpp"
#include "plugin_map.h"
#include <MiniMapLib/Services/Map/Buildings/BuildingMapService.h>
#include <MiniMapLib/Services/Map/Terrain/TerrainService.h>
#include <MiniMapLib/Services/CacheRoot/CacheRoot.h>
#include "Map/Terrain/ForgottenEngineCaptureConfiguration.h"
#include "Services/Map/Terrain/Host/StarRuptureTerrainHandleAdapter.h"
#include "Services/Map/Terrain/Host/StarRuptureTerrainNativeBindings.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include <MiniMapLib/Services/Map/Buildings/BuildingMapPerformanceDiagnostics.h>
#endif
#include "Services/Map/Buildings/Capture/StarRuptureBuildingSpriteRendererBindings.h"
#include "PluginPaths.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <exception>
#include <limits>
#include <memory>
#endif

#ifdef MODLOADER_CLIENT_BUILD
static MiniMapFingerprints::ResolvedAddresses g_resolvedAddresses = {};
namespace S = MiniMap::Services;
static MiniMapLib::Library g_library;
static MiniMapLib::Services::Map::Buildings::BuildingMapService* g_buildingMapService = nullptr;
// Borrowed from Library; owns terrain cache and private streaming for this composition.
static MiniMapLib::Services::Map::Terrain::TerrainService& g_terrainService =
	g_library.Terrain();
static S::Hook g_commonUIActivatedHook{};
static S::Hook g_commonUIDeactivatedHook{};
static MiniMapLib::Services::Registration g_rendererTick{}, g_beforeEnd{}, g_afterEnd{}, g_gameplayBegan{}, g_experienceReady{};
static MiniMapLib::Services::Registration g_engineShutdown{};
static std::atomic<bool> g_engineShutdownStarted{false};
// Lifecycle callbacks are serialized by unregister-and-drain before this receipt is reused.
static bool g_cacheOwnersQuiescent = false;
static bool AcceptEventRegistration(MiniMapLib::Services::Registration& token, const MiniMapLib::Services::RegistrationReceipt<MiniMapLib::Services::Registration>& receipt)
{
    if (receipt.token.id) token = receipt.token;
    if (receipt.acceptance == MiniMapLib::Services::Acceptance::Rejected || receipt.acceptance == MiniMapLib::Services::Acceptance::BackendUnknown)
    {
        LOG_ERROR("MiniMap: required runtime-event registration failed (acceptance=%d)", int(receipt.acceptance));
        return false;
    }
    return true; // AcceptedUnverified preserves normal AlienX initialization.
}
static bool RemoveEventRegistration(MiniMapLib::Services::Registration& token)
{
    if (!token.id) return true;
    if (auto* events = S::TryRuntimeEvents())
    {
        const auto removal = events->Remove(token);
        if (removal.registry == MiniMapLib::Services::RegistryRemoval::RequestReturned && removal.core == MiniMapLib::Services::CoreDrain::Quiescent)
        {
            token = {};
            return true;
        }
        LOG_ERROR("MiniMap: runtime-event removal retains pending/unknown evidence (token=%llu)",
            static_cast<unsigned long long>(token.id));
    }
    return false;
}
static MiniMapNative::CommonUIApi::NativeOnActivatedFn g_commonUIActivatedOriginal = nullptr;
static MiniMapNative::CommonUIApi::NativeOnDeactivatedFn g_commonUIDeactivatedOriginal = nullptr;

static constexpr uint32_t kBlockingMenuMainMap = 1u << 0;
static constexpr uint32_t kBlockingMenuInventory = 1u << 1;
static constexpr uint32_t kBlockingMenuBuilding = 1u << 2;
static constexpr uint32_t kBlockingMenuCorporateTerminal = 1u << 3;
static constexpr uint32_t kBlockingMenuDevelopmentStation = 1u << 4;
static constexpr uint32_t kBlockingMenuEquipmentUpgradeStation = 1u << 5;
static constexpr uint32_t kBlockingMenuPauseMenu = 1u << 6;
static constexpr uint32_t kBlockingMenuCharacterSelection = 1u << 7;

static uint32_t GetBlockingMenuBit(
    SDK::UCommonActivatableWidget* widget
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    , const char*& menuName
#endif
    )
{
    if (widget->IsA(SDK::UCrUW_MapMenu::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "main map";
#endif
        return kBlockingMenuMainMap;
    }
    if (widget->IsA(SDK::UCrUW_InventoryScreen::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "inventory";
#endif
        return kBlockingMenuInventory;
    }
    if (widget->IsA(SDK::UCrUW_BuildingMenu::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "building menu";
#endif
        return kBlockingMenuBuilding;
    }
    if (widget->IsA(SDK::UCrUW_ResearchTerminalPanel::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "corporate terminal";
#endif
        return kBlockingMenuCorporateTerminal;
    }
    if (widget->IsA(SDK::UCrUW_UpgradeStationPanel::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "development station";
#endif
        return kBlockingMenuDevelopmentStation;
    }
    if (widget->IsA(SDK::UCrUW_ArmoryPanel::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "equipment upgrade station";
#endif
        return kBlockingMenuEquipmentUpgradeStation;
    }
    if (widget->IsA(SDK::UCrUW_PauseMenu::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "pause menu";
#endif
        return kBlockingMenuPauseMenu;
    }
    if (widget->IsA(SDK::UCrUW_CharacterSelectionMenu::StaticClass()))
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        menuName = "character selection";
#endif
        return kBlockingMenuCharacterSelection;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    menuName = nullptr;
#endif
    return 0;
}

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
static void LogCommonUITransition(
    const char* transition,
    const char* menuName,
    uint32_t suppressionMask)
{
    LOG_INFO(
        "MiniMap: %s blocking menu=%s suppressionMask=0x%X",
        transition,
        menuName,
        suppressionMask);
}
#endif

static void __fastcall CommonUIActivatedDetour(
    SDK::UCommonActivatableWidget* widget)
{
    g_commonUIActivatedOriginal(widget);

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    const char* menuName = nullptr;
#endif
    const uint32_t menuBit = GetBlockingMenuBit(widget
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        , menuName
#endif
        );
    if (menuBit != 0)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const uint32_t suppressionMask =
#endif
        MiniMapUI::SetBlockingMenuActive(menuBit, true);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LogCommonUITransition("Activated", menuName, suppressionMask);
#endif
    }
}

static void __fastcall CommonUIDeactivatedDetour(
    SDK::UCommonActivatableWidget* widget)
{
    g_commonUIDeactivatedOriginal(widget);

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    const char* menuName = nullptr;
#endif
    const uint32_t menuBit = GetBlockingMenuBit(widget
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        , menuName
#endif
        );
    if (menuBit != 0)
    {
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const uint32_t suppressionMask =
#endif
        MiniMapUI::SetBlockingMenuActive(menuBit, false);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LogCommonUITransition("Deactivated", menuName, suppressionMask);
#endif
    }
}

static void RemoveCommonUIHooks()
{
    if (auto* hooks = S::TryNativeHooks())
    {
        if (g_commonUIActivatedHook.id)
        {
            const auto removal = hooks->Remove(g_commonUIActivatedHook);
            if (removal.registry != MiniMapLib::Services::RegistryRemoval::RequestReturned)
                LOG_ERROR("MiniMap: CommonUI activation removal remains uncertain");
        }
        if (g_commonUIDeactivatedHook.id)
        {
            const auto removal = hooks->Remove(g_commonUIDeactivatedHook);
            if (removal.registry != MiniMapLib::Services::RegistryRemoval::RequestReturned)
                LOG_ERROR("MiniMap: CommonUI deactivation removal remains uncertain");
        }
    }

    // Existing game-owned slot clearing follows removal requests. The adapter
    // retains backend identity/evidence; clearing is not a drain certificate.
    g_commonUIActivatedHook = {};
    g_commonUIDeactivatedHook = {};
    g_commonUIActivatedOriginal = nullptr;
    g_commonUIDeactivatedOriginal = nullptr;
}

static bool InstallCommonUIHooks()
{
    auto* hookUtils = S::TryNativeHooks();
    const auto* nativeApi = MiniMapNative::Get();
    if (hookUtils == nullptr || nativeApi == nullptr ||
        nativeApi->commonUI.nativeOnActivated == nullptr ||
        nativeApi->commonUI.nativeOnDeactivated == nullptr)
    {
        LOG_ERROR("MiniMap: CommonUI lifecycle hook dependencies are unavailable");
        return false;
    }

    const auto activated = hookUtils->Install({
        reinterpret_cast<uintptr_t>(nativeApi->commonUI.nativeOnActivated),
        reinterpret_cast<void*>(&CommonUIActivatedDetour),
        [](void* owner, void* original) noexcept {
            *static_cast<MiniMapNative::CommonUIApi::NativeOnActivatedFn*>(owner) =
                reinterpret_cast<MiniMapNative::CommonUIApi::NativeOnActivatedFn>(original);
        }, &g_commonUIActivatedOriginal});
    g_commonUIActivatedHook = activated.handle;
    if (activated.state != S::HookInstallState::Active)
    {
        RemoveCommonUIHooks();
        LOG_ERROR("MiniMap: CommonUI activation detour installation failed");
        if (activated.state == S::HookInstallState::BackendUnknown)
            LOG_ERROR("MiniMap: CommonUI activation backend state is unknown; rollback request does not establish restoration");
        return false;
    }

    const auto deactivated = hookUtils->Install({
        reinterpret_cast<uintptr_t>(nativeApi->commonUI.nativeOnDeactivated),
        reinterpret_cast<void*>(&CommonUIDeactivatedDetour),
        [](void* owner, void* original) noexcept {
            *static_cast<MiniMapNative::CommonUIApi::NativeOnDeactivatedFn*>(owner) =
                reinterpret_cast<MiniMapNative::CommonUIApi::NativeOnDeactivatedFn>(original);
        }, &g_commonUIDeactivatedOriginal});
    g_commonUIDeactivatedHook = deactivated.handle;
    if (deactivated.state != S::HookInstallState::Active)
    {
        RemoveCommonUIHooks();
        LOG_ERROR("MiniMap: CommonUI deactivation detour installation failed");
        if (deactivated.state == S::HookInstallState::BackendUnknown)
            LOG_ERROR("MiniMap: CommonUI deactivation backend state is unknown; rollback request does not establish restoration");
        return false;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    LOG_INFO("MiniMap: installed both CommonUI activation/deactivation detours");
#endif
    return true;
}
#endif

#ifdef MODLOADER_CLIENT_BUILD
#include "Map/FogOfWar/FogOfWar.h"
#include "Map/Foundables/Foundables.h"
#include "Map/AlienActors/AlienActors.h"
#include "Map/PointsOfInterest/PointsOfInterest.h"
#include "Map/Terrain/Terrain.h"
#include "Map/Terrain/NativeTerrainPresentation.h"
#include <stdexcept>
#include "Map/Terrain/TerrainSource.h"
#include "Map/Map.h"
#include <cstdint>
#endif

// Preserve the centralized mandatory resolution chain through a borrowed service.
void MiniMap::Adapters::AlienX::ResolveNativeDependencies(
    MiniMap::Services::IRequiredScanner& scanner)
{
#ifdef MODLOADER_CLIENT_BUILD

    g_resolvedAddresses = {};

    const bool fingerprintsResolved=MiniMapFingerprints::Resolve(
        scanner,
        g_resolvedAddresses);
    if (!fingerprintsResolved)
    {
        LOG_ERROR(
            "MiniMap: native fingerprint resolution failed");

        MiniMapNative::Shutdown();
        return;
    }

    if (!MiniMapNative::Initialize(g_resolvedAddresses))
    {
        LOG_ERROR(
            "MiniMap: native API initialization failed");

        MiniMapNative::Shutdown();
        scanner.Fail("MiniMap::NativeDependencies",
            "required native dependency initialization or ABI publication failed");
        return;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    LOG_INFO(
        "MiniMap: native API initialized");
#endif


#else

    (void)scanner;

#endif
}

#ifdef MODLOADER_CLIENT_BUILD

// Admission belongs to an owned gameplay-world generation, not loading UI state.
static uint64_t g_worldGeneration=0,g_preparedGeneration=0;
static uint64_t g_forgottenCaptureGeneration=(std::numeric_limits<uint64_t>::max)();
static bool g_worldEnding=false;
static void SetServicesAdmitted(bool ready)
{
    if (ready && g_engineShutdownStarted.load())
    {
        ready = false;
    }
    if (ready && !g_library.IsCacheAdmitted())
    {
        LOG_ERROR("MiniMap: gameplay services cannot be admitted before shared cache compatibility succeeds");
        ready = false;
    }
    const bool changed=MiniMapMap::GameplayReady()!=ready;
    MiniMapMap::SetGameplayReady(ready);
    MiniMapMassLifecycle::MassLifecycle::SetGameplayAdmitted(ready);
    if(changed)MiniMapUI::RefreshVisibility();
}

// Forwards the engine tick to Library-owned advancement, then runs host presentation work.
static void OnEngineTick(
	MiniMapLib::Library* library,
    float deltaTime)
{
#if defined(_DEBUG) && defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
    const bool traceCallback = ::MiniMapLib::Diagnostics::BuildingMapLoadingTrace::ClaimCallback();
    ::MiniMapLib::Diagnostics::BuildingMapLoadingTrace::Run("Library engine tick", [&]()
    {
        if (library != nullptr) library->OnEngineTick(deltaTime);
    }, traceCallback);
#else
    if (library != nullptr)
        library->OnEngineTick(deltaTime);
#endif
#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
    MiniMapMassLifecycle::MassLifecycle::ReportHookStatusIfDue();
#endif
#if defined(_DEBUG) && defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
    ::MiniMapLib::Diagnostics::BuildingMapLoadingTrace::Run("UpdateBuildingLayerSession", [&]()
    {
        MiniMapUI::UpdateBuildingLayerSession();
    }, traceCallback);
#else
    MiniMapUI::UpdateBuildingLayerSession();
#endif
    MiniMapTexturePublication::Service();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    if (g_buildingMapService != nullptr)
    {
        ::MiniMapLib::Services::Map::Buildings::BuildingSectionSchedulingDiagnosticsSnapshot diagnostics;
        if (g_buildingMapService->TakeSectionSchedulingDiagnosticsSnapshot(diagnostics))
        {
            const auto meanMs = [](const auto& duration)
            {
                return duration.Samples == 0
                    ? 0.0
                    : duration.TotalMs / static_cast<double>(duration.Samples);
            };
            LOG_INFO("MiniMap: BuildingMap scheduler intervalMs=%.1f calls:%llu advancement={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} spriteAcquisition={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f cumulativeExecutionVsCallAllowance={interactiveCalls:%llu crossings:%llu overrunEvents:%llu overrunMs:{total:%.3f max:%.3f}} waiting={sourceMisses:%llu ineligible:%llu}",
                diagnostics.IntervalMs,
                static_cast<unsigned long long>(diagnostics.AdvancementCalls),
                static_cast<unsigned long long>(diagnostics.CoordinatorAdvancement.Samples),
                diagnostics.CoordinatorAdvancement.TotalMs,
                meanMs(diagnostics.CoordinatorAdvancement),
                diagnostics.CoordinatorAdvancement.MaxMs,
                static_cast<unsigned long long>(diagnostics.SpriteAcquisitionAdvancement.Samples),
                diagnostics.SpriteAcquisitionAdvancement.TotalMs,
                meanMs(diagnostics.SpriteAcquisitionAdvancement),
                diagnostics.SpriteAcquisitionAdvancement.MaxMs,
                static_cast<unsigned long long>(diagnostics.InteractiveAllowanceCalls),
                static_cast<unsigned long long>(diagnostics.CumulativeAllowanceCrossingEvents),
                static_cast<unsigned long long>(diagnostics.CumulativeExecutionOverrunEvents),
                diagnostics.CumulativeExecutionOverrunMs,
                diagnostics.MaximumCumulativeExecutionOverrunMs,
                static_cast<unsigned long long>(diagnostics.SourceSelectionMisses),
                static_cast<unsigned long long>(diagnostics.NoLongerEligibleCoordinates));
            LOG_INFO("MiniMap: BuildingMap section_slices intervalMs=%.1f elapsed:cpuWall nestedInCoordinator=true slices={attempted:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} workUnits:%llu states={pending:%llu waitingForResources:%llu restartRequired:%llu attemptFinished:%llu} commits={image:%llu empty:%llu} failedTerminalAttempts:%llu commitStatus={invalidIncomplete:%llu numericalFailed:%llu committed:%llu committedEmpty:%llu} terminalReadiness={invalidPublication:%llu invalidSection:%llu invalidPreparation:%llu pendingNative:%llu pendingSprite:%llu unavailable:%llu unresolved:%llu complete:%llu} numericalStatus={complete:%llu completeWithOmissions:%llu invalidDestination:%llu incompleteDrawing:%llu destinationUnavailable:%llu destinationRejected:%llu finalizationFailed:%llu} removed:%llu notifications:%llu",
                diagnostics.IntervalMs,
                static_cast<unsigned long long>(diagnostics.SectionSlicesAttempted),
                diagnostics.SectionSlice.TotalMs,
                meanMs(diagnostics.SectionSlice),
                diagnostics.SectionSlice.MaxMs,
                static_cast<unsigned long long>(diagnostics.WorkUnitsConsumed),
                static_cast<unsigned long long>(diagnostics.PendingResults),
                static_cast<unsigned long long>(diagnostics.WaitingForResourcesResults),
                static_cast<unsigned long long>(diagnostics.RestartRequiredResults),
                static_cast<unsigned long long>(diagnostics.AttemptFinishedResults),
                static_cast<unsigned long long>(diagnostics.SuccessfulImageCommits),
                static_cast<unsigned long long>(diagnostics.SuccessfulEmptyCommits),
                static_cast<unsigned long long>(diagnostics.FailedTerminalAttempts),
                static_cast<unsigned long long>(diagnostics.CommitStatusCounts[0]),
                static_cast<unsigned long long>(diagnostics.CommitStatusCounts[1]),
                static_cast<unsigned long long>(diagnostics.CommitStatusCounts[2]),
                static_cast<unsigned long long>(diagnostics.CommitStatusCounts[3]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[0]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[1]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[2]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[3]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[4]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[5]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[6]),
                static_cast<unsigned long long>(diagnostics.SceneReadinessCounts[7]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[0]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[1]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[2]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[3]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[4]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[5]),
                static_cast<unsigned long long>(diagnostics.NumericalStatusCounts[6]),
                static_cast<unsigned long long>(diagnostics.ExistingImagesRemoved),
                static_cast<unsigned long long>(diagnostics.ImageChangeNotificationsSent));
            LOG_INFO("MiniMap: BuildingMap section_timing intervalMs=%.1f elapsed:cpuWall sourceSelectionEveryVisit=true completedJobPhases=cumulativeActiveAcrossSlices=true sourceSelection={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} scenePreparation={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} numerical={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} transparency={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} adoption={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f}",
                diagnostics.IntervalMs,
                static_cast<unsigned long long>(diagnostics.SourceSelection.Samples), diagnostics.SourceSelection.TotalMs,
                meanMs(diagnostics.SourceSelection), diagnostics.SourceSelection.MaxMs,
                static_cast<unsigned long long>(diagnostics.ScenePreparation.Samples), diagnostics.ScenePreparation.TotalMs,
                meanMs(diagnostics.ScenePreparation), diagnostics.ScenePreparation.MaxMs,
                static_cast<unsigned long long>(diagnostics.NumericalRendering.Samples), diagnostics.NumericalRendering.TotalMs,
                meanMs(diagnostics.NumericalRendering), diagnostics.NumericalRendering.MaxMs,
                static_cast<unsigned long long>(diagnostics.TransparencyCheck.Samples), diagnostics.TransparencyCheck.TotalMs,
                meanMs(diagnostics.TransparencyCheck), diagnostics.TransparencyCheck.MaxMs,
                static_cast<unsigned long long>(diagnostics.ImageAdoption.Samples), diagnostics.ImageAdoption.TotalMs,
                meanMs(diagnostics.ImageAdoption), diagnostics.ImageAdoption.MaxMs);
            LOG_INFO("MiniMap: BuildingMap section_numerical_phases intervalMs=%.1f elapsed:cpuWall cumulativeActiveAcrossCompletedJobs=true destinationConstruction={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} ordinarySprites={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} occlusionIndexPreparation={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} splineDrawing={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} overlaySprites={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} destinationFinalization={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f}",
                diagnostics.IntervalMs,
                static_cast<unsigned long long>(diagnostics.DestinationConstruction.Samples), diagnostics.DestinationConstruction.TotalMs,
                meanMs(diagnostics.DestinationConstruction), diagnostics.DestinationConstruction.MaxMs,
                static_cast<unsigned long long>(diagnostics.OrdinarySprites.Samples), diagnostics.OrdinarySprites.TotalMs,
                meanMs(diagnostics.OrdinarySprites), diagnostics.OrdinarySprites.MaxMs,
                static_cast<unsigned long long>(diagnostics.OcclusionIndexPreparation.Samples), diagnostics.OcclusionIndexPreparation.TotalMs,
                meanMs(diagnostics.OcclusionIndexPreparation), diagnostics.OcclusionIndexPreparation.MaxMs,
                static_cast<unsigned long long>(diagnostics.SplineDrawing.Samples), diagnostics.SplineDrawing.TotalMs,
                meanMs(diagnostics.SplineDrawing), diagnostics.SplineDrawing.MaxMs,
                static_cast<unsigned long long>(diagnostics.OverlaySprites.Samples), diagnostics.OverlaySprites.TotalMs,
                meanMs(diagnostics.OverlaySprites), diagnostics.OverlaySprites.MaxMs,
                static_cast<unsigned long long>(diagnostics.DestinationFinalization.Samples), diagnostics.DestinationFinalization.TotalMs,
                meanMs(diagnostics.DestinationFinalization), diagnostics.DestinationFinalization.MaxMs);
            if (diagnostics.WorstSlice.Present)
            {
                static constexpr const char* sliceStateNames[] = {
                    "Pending", "WaitingForResources", "RestartRequired", "AttemptFinished"};
                const std::size_t stateIndex = diagnostics.WorstSlice.AdvancementState;
                const char* stateName = stateIndex < sizeof(sliceStateNames) / sizeof(sliceStateNames[0])
                    ? sliceStateNames[stateIndex]
                    : "unknown";
                LOG_INFO("MiniMap: BuildingMap worst_section_slice intervalMs=%.1f grid=(%lld,%lld) sliceMs:%.3f workUnits:%llu state:%s",
                    diagnostics.IntervalMs,
                    static_cast<long long>(diagnostics.WorstSlice.GridX),
                    static_cast<long long>(diagnostics.WorstSlice.GridY),
                    diagnostics.WorstSlice.ElapsedMs,
                    static_cast<unsigned long long>(diagnostics.WorstSlice.WorkUnitsConsumed),
                    stateName);
            }
            const auto operationName = [](const auto operation)
            {
                using Operation = ::MiniMapLib::Services::Map::Buildings::BuildingMapPerformanceDiagnostics::PreparationOperation;
                switch (operation)
                {
                case Operation::SectionPreparationInitialization: return "section_initialization";
                case Operation::OccurrenceOrdering: return "occurrence_ordering";
                case Operation::SplineOccurrencePreparation: return "spline_occurrence_preparation";
                case Operation::RetainedSceneFinalization: return "retained_scene_finalization";
                case Operation::ReadySpriteGeometry: return "ready_sprite_geometry";
                case Operation::NumericalGeometryInitialization: return "numerical_geometry_initialization";
                case Operation::OcclusionIndexConstruction: return "occlusion_index_construction";
                case Operation::CopyOccluders: return "copy_occluders";
                case Operation::CanonicalOccluderSorting: return "canonical_occluder_sorting";
                case Operation::OcclusionBvhConstruction: return "occlusion_bvh_construction";
                case Operation::SplineSampling: return "spline_sampling";
                case Operation::SplineSurfaceCandidate: return "spline_surface_candidate";
                case Operation::SurfaceConstruction: return "surface_construction";
                case Operation::HeightAwareOcclusion: return "height_aware_occlusion_clip_surface";
                case Operation::TriangleConversion: return "triangle_conversion";
                case Operation::SectionClipping: return "section_clipping";
                case Operation::DrawLayoutConversion: return "draw_layout_conversion";
                case Operation::RetentionCommit: return "retention_commit";
                case Operation::OccluderInputSeeding: return "occluder_input_seeding";
                default: return "none";
                }
            };
            const auto reportTaggedOperation = [&](const char* recordName, const auto& record)
            {
                LOG_INFO("MiniMap: BuildingMap tagged_operation record=%s present=%u operation=%s grid=(%lld,%lld) "
                    "hashValid=%u hash=0x%016llx splineOrdinal=%lld surfaceIndex=%lld elapsedMs=%.3f "
                    "workload={primary:%llu secondary:%llu}",
                    recordName, static_cast<unsigned>(record.Present), operationName(record.Operation),
                    static_cast<long long>(record.GridX), static_cast<long long>(record.GridY),
                    static_cast<unsigned>(record.HasPublicationHash),
                    static_cast<unsigned long long>(record.PublicationHash),
                    static_cast<long long>(record.SplineOrdinal), static_cast<long long>(record.SurfaceIndex),
                    record.ElapsedMs, static_cast<unsigned long long>(record.WorkloadPrimary),
                    static_cast<unsigned long long>(record.WorkloadSecondary));
            };
            reportTaggedOperation("worst_slice_visit", diagnostics.WorstSlice.TaggedOperations.Slowest);
            reportTaggedOperation("interval_maximum", diagnostics.IntervalOperations.Slowest);
            for (const auto& operationMaximum : diagnostics.WorstSlice.TaggedOperations.OperationMaximums)
            {
                if (operationMaximum.Present)
                {
                    reportTaggedOperation("worst_slice_operation_max", operationMaximum);
                }
            }
            for (const auto& operationMaximum : diagnostics.IntervalOperations.OperationMaximums)
            {
                if (operationMaximum.Present)
                {
                    reportTaggedOperation("interval_operation_max", operationMaximum);
                }
            }
        }
        ::MiniMapLib::Services::Map::Buildings::BuildingSpriteAcquisitionDiagnosticsSnapshot spriteDiagnostics;
        if (g_buildingMapService->TakeSpriteAcquisitionDiagnosticsSnapshot(spriteDiagnostics))
        {
            const auto meanMs = [](const auto& duration)
            {
                return duration.Samples == 0
                    ? 0.0
                    : duration.TotalMs / static_cast<double>(duration.Samples);
            };
            LOG_INFO("MiniMap: BuildingMap sprite_requirements intervalMs=%.1f elapsed:cpuWall ensure={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} status={ready:%llu pending:%llu failed:%llu unavailable:%llu} capturePendingShortCircuits:%llu missingCpuSourceManager:%llu",
                spriteDiagnostics.IntervalMs,
                static_cast<unsigned long long>(spriteDiagnostics.EnsureSpriteReady.Samples),
                spriteDiagnostics.EnsureSpriteReady.TotalMs,
                meanMs(spriteDiagnostics.EnsureSpriteReady),
                spriteDiagnostics.EnsureSpriteReady.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.RequirementStatusCounts[0]),
                static_cast<unsigned long long>(spriteDiagnostics.RequirementStatusCounts[1]),
                static_cast<unsigned long long>(spriteDiagnostics.RequirementStatusCounts[2]),
                static_cast<unsigned long long>(spriteDiagnostics.RequirementStatusCounts[3]),
                static_cast<unsigned long long>(spriteDiagnostics.CapturePendingShortCircuits),
                static_cast<unsigned long long>(spriteDiagnostics.MissingCpuSourceManager));
            LOG_INFO("MiniMap: BuildingMap sprite_lookup intervalMs=%.1f elapsed:cpuWall demandLookup={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} demandDiskLoad={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} routes={unknown:%llu resident:%llu noDiskProvider:%llu diskLoadedAdopted:%llu diskMissing:%llu diskInvalid:%llu diskIOError:%llu diskUnavailable:%llu loadedAdoptFailed:%llu adoptedLookupMissing:%llu otherDiskFailure:%llu}",
                spriteDiagnostics.IntervalMs,
                static_cast<unsigned long long>(spriteDiagnostics.DemandSpriteLookup.Samples),
                spriteDiagnostics.DemandSpriteLookup.TotalMs,
                meanMs(spriteDiagnostics.DemandSpriteLookup),
                spriteDiagnostics.DemandSpriteLookup.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.DemandDiskLoad.Samples),
                spriteDiagnostics.DemandDiskLoad.TotalMs,
                meanMs(spriteDiagnostics.DemandDiskLoad),
                spriteDiagnostics.DemandDiskLoad.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[0]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[1]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[2]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[3]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[4]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[5]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[6]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[7]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[8]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[9]),
                static_cast<unsigned long long>(spriteDiagnostics.SpriteLookupRouteCounts[10]));
            LOG_INFO("MiniMap: BuildingMap sprite_capture intervalMs=%.1f elapsed:cpuWall enqueue={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} rendererAdvanceSync={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} queuedRequests:%llu unavailableEnqueueReturns:%llu",
                spriteDiagnostics.IntervalMs,
                static_cast<unsigned long long>(spriteDiagnostics.EnqueueCaptureRequest.Samples),
                spriteDiagnostics.EnqueueCaptureRequest.TotalMs,
                meanMs(spriteDiagnostics.EnqueueCaptureRequest),
                spriteDiagnostics.EnqueueCaptureRequest.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.CaptureRendererAdvance.Samples),
                spriteDiagnostics.CaptureRendererAdvance.TotalMs,
                meanMs(spriteDiagnostics.CaptureRendererAdvance),
                spriteDiagnostics.CaptureRendererAdvance.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.QueuedCaptureRequests),
                static_cast<unsigned long long>(spriteDiagnostics.UnavailableEnqueueReturns));
            LOG_INFO("MiniMap: BuildingMap sprite_feedback intervalMs=%.1f elapsed:cpuWall drainInclusive={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} processingNested={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} unmatched:%llu matched={succeeded:%llu failed:%llu cancelled:%llu}",
                spriteDiagnostics.IntervalMs,
                static_cast<unsigned long long>(spriteDiagnostics.CaptureFeedbackDrain.Samples),
                spriteDiagnostics.CaptureFeedbackDrain.TotalMs,
                meanMs(spriteDiagnostics.CaptureFeedbackDrain),
                spriteDiagnostics.CaptureFeedbackDrain.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.CaptureFeedbackProcessing.Samples),
                spriteDiagnostics.CaptureFeedbackProcessing.TotalMs,
                meanMs(spriteDiagnostics.CaptureFeedbackProcessing),
                spriteDiagnostics.CaptureFeedbackProcessing.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.UnmatchedFeedback),
                static_cast<unsigned long long>(spriteDiagnostics.MatchedFeedbackOutcomeCounts[0]),
                static_cast<unsigned long long>(spriteDiagnostics.MatchedFeedbackOutcomeCounts[1]),
                static_cast<unsigned long long>(spriteDiagnostics.MatchedFeedbackOutcomeCounts[2]));
            LOG_INFO("MiniMap: BuildingMap sprite_publication intervalMs=%.1f elapsed:cpuWall adoption={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f outcomes={success:%llu failed:%llu}} postAdoptionLookup={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} readinessPublications:%llu persistence={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f status={persisted:%llu invalid:%llu ioError:%llu unavailable:%llu}}",
                spriteDiagnostics.IntervalMs,
                static_cast<unsigned long long>(spriteDiagnostics.CapturePayloadAdoption.Samples),
                spriteDiagnostics.CapturePayloadAdoption.TotalMs,
                meanMs(spriteDiagnostics.CapturePayloadAdoption),
                spriteDiagnostics.CapturePayloadAdoption.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.CaptureAdoptionOutcomeCounts[0]),
                static_cast<unsigned long long>(spriteDiagnostics.CaptureAdoptionOutcomeCounts[1]),
                static_cast<unsigned long long>(spriteDiagnostics.PostAdoptionLookup.Samples),
                spriteDiagnostics.PostAdoptionLookup.TotalMs,
                meanMs(spriteDiagnostics.PostAdoptionLookup),
                spriteDiagnostics.PostAdoptionLookup.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.ReadinessPublications),
                static_cast<unsigned long long>(spriteDiagnostics.SpritePersistence.Samples),
                spriteDiagnostics.SpritePersistence.TotalMs,
                meanMs(spriteDiagnostics.SpritePersistence),
                spriteDiagnostics.SpritePersistence.MaxMs,
                static_cast<unsigned long long>(spriteDiagnostics.SpritePersistenceStatusCounts[0]),
                static_cast<unsigned long long>(spriteDiagnostics.SpritePersistenceStatusCounts[1]),
                static_cast<unsigned long long>(spriteDiagnostics.SpritePersistenceStatusCounts[2]),
                static_cast<unsigned long long>(spriteDiagnostics.SpritePersistenceStatusCounts[3]));
        }
    }

#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
    using BuildingPerformance = ::MiniMapLib::Services::Map::Buildings::BuildingMapPerformanceDiagnostics;
    double gpuLayerDiagnosticsIntervalMs = 0.0;
    const bool miniMapVisible = MiniMapUI::IsVisible();
    if (g_buildingMapService != nullptr && g_buildingMapService->GetMapWidthMapUnits() > 0.0)
    {
        auto& work = BuildingPerformance::Game();
        ++(miniMapVisible ? work.MiniMapVisibleTicks : work.MiniMapHiddenTicks);
        gpuLayerDiagnosticsIntervalMs = BuildingPerformance::TakeInterval();
    }
    if (gpuLayerDiagnosticsIntervalMs > 0.0)
    {
        BuildingPerformance::ReportGame(gpuLayerDiagnosticsIntervalMs,
            g_buildingMapService->CountGpuSectionsAwaitingAdmission(), miniMapVisible);
        MiniMapUI::BuildingLayer::DiagnosticsSnapshot presentationDiagnostics;
        if (MiniMapUI::TakeBuildingLayerDiagnosticsSnapshot(presentationDiagnostics))
        {
            LOG_INFO("MiniMap: BuildingMap GPU layer openAttempts=%llu openSuccesses=%llu updateAttempts=%llu updateReturnsTrue=%llu renderCallbacks=%llu hiddenDraws=%llu invalidTransforms=%llu shutdowns=%llu lastCommittedAcquisitionHash=%s0x%016llx committedHashChanges=%llu",
                static_cast<unsigned long long>(presentationDiagnostics.OpenAttempts),
                static_cast<unsigned long long>(presentationDiagnostics.OpenSuccesses),
                static_cast<unsigned long long>(presentationDiagnostics.UpdateAttempts),
                static_cast<unsigned long long>(presentationDiagnostics.UpdateReturnsTrue),
                static_cast<unsigned long long>(presentationDiagnostics.RenderCallbacks),
                static_cast<unsigned long long>(presentationDiagnostics.HiddenDraws),
                static_cast<unsigned long long>(presentationDiagnostics.InvalidTransforms),
                static_cast<unsigned long long>(presentationDiagnostics.ShutdownAttempts),
                presentationDiagnostics.HasAcquisitionHash ? "" : "unavailable/",
                static_cast<unsigned long long>(presentationDiagnostics.AcquisitionHash),
                static_cast<unsigned long long>(presentationDiagnostics.AcquisitionHashChanges));
        }
        BuildingPerformance::ReportDraw(gpuLayerDiagnosticsIntervalMs, presentationDiagnostics.Draw);

        ::MiniMapLib::Services::Map::Buildings::BuildingSpriteAtlasDiagnosticsSnapshot atlasDiagnostics;
        if (g_buildingMapService != nullptr &&
            g_buildingMapService->TakeSpriteAtlasDiagnosticsSnapshot(atlasDiagnostics))
        {
            LOG_INFO("MiniMap: BuildingMap GPU atlas intervalMs=%.1f cpuSize:%ux%u gpuSize:%ux%u sourcesAdmitted:%llu pendingPacking:%llu publicationPending:%u capacityRejected:%llu packingCalls:%llu packingMs:%.3f growths:%llu uploadAttempts:%llu published:%llu unavailable:%llu rejected:%llu ownershipUncertain:%llu uploadMs:%.3f",
                gpuLayerDiagnosticsIntervalMs,
				static_cast<unsigned>(atlasDiagnostics.AtlasWidth),
				static_cast<unsigned>(atlasDiagnostics.AtlasHeight),
				static_cast<unsigned>(atlasDiagnostics.PublishedAtlasWidth),
				static_cast<unsigned>(atlasDiagnostics.PublishedAtlasHeight),
                static_cast<unsigned long long>(atlasDiagnostics.CpuSourcesAdmitted),
                static_cast<unsigned long long>(atlasDiagnostics.PendingSprites),
				static_cast<unsigned>(atlasDiagnostics.PublicationPending),
                static_cast<unsigned long long>(atlasDiagnostics.CapacityRejectedSources),
                static_cast<unsigned long long>(atlasDiagnostics.PackingCalls),
                atlasDiagnostics.Packing.TotalMs,
                static_cast<unsigned long long>(atlasDiagnostics.AtlasGrowths),
                static_cast<unsigned long long>(atlasDiagnostics.UploadAttempts),
                static_cast<unsigned long long>(atlasDiagnostics.SuccessfulPublications),
                static_cast<unsigned long long>(atlasDiagnostics.UnavailableUploads),
                static_cast<unsigned long long>(atlasDiagnostics.RejectedPublications),
                static_cast<unsigned long long>(atlasDiagnostics.OwnershipUncertainUploads),
                atlasDiagnostics.Upload.TotalMs);
            LOG_INFO("MiniMap: BuildingMap GPU atlas retirement attempts:%llu returned:%llu failed:%llu uncertain:%llu pending:%llu releaseMs:%.3f png={saved:%llu failed:%llu publicationSequence:%llu encodeWriteMs:%.3f}",
                static_cast<unsigned long long>(atlasDiagnostics.RetirementReleaseAttempts),
                static_cast<unsigned long long>(atlasDiagnostics.RetirementReleaseSuccesses),
                static_cast<unsigned long long>(atlasDiagnostics.RetirementReleaseFailures),
                static_cast<unsigned long long>(atlasDiagnostics.RetirementOwnershipUncertain),
                static_cast<unsigned long long>(atlasDiagnostics.PendingTextureRetirements),
                atlasDiagnostics.RetirementRelease.TotalMs,
                static_cast<unsigned long long>(atlasDiagnostics.DiagnosticPngSuccesses),
                static_cast<unsigned long long>(atlasDiagnostics.DiagnosticPngFailures),
                static_cast<unsigned long long>(atlasDiagnostics.PublicationSequence),
                atlasDiagnostics.DiagnosticExport.TotalMs);
        }
    }
#endif

    if (g_buildingMapService != nullptr)
    {
        ::MiniMapLib::Services::Map::Buildings::BuildingCaptureDiagnosticsSnapshot captureDiagnostics;
        if (g_buildingMapService != nullptr && g_buildingMapService->TakeCaptureDiagnosticsSnapshot(captureDiagnostics))
        {
            const auto meanMs = [](const auto& duration)
            {
                return duration.Samples == 0
                    ? 0.0
                    : duration.TotalMs / static_cast<double>(duration.Samples);
            };
            LOG_INFO("MiniMap: BuildingMap capture_admission intervalMs=%.1f elapsed:cpuWall activeAdvance={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} acceptance={accepted:%llu invalid:%llu stale:%llu unavailable:%llu}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.ActiveAdvance.Samples),
                captureDiagnostics.ActiveAdvance.TotalMs,
                meanMs(captureDiagnostics.ActiveAdvance),
                captureDiagnostics.ActiveAdvance.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.AcceptanceStatusCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.AcceptanceStatusCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.AcceptanceStatusCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.AcceptanceStatusCounts[3]));
            LOG_INFO("MiniMap: BuildingMap capture_preparation intervalMs=%.1f elapsed:cpuWall privateWorld={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} subject={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.PrivateWorldPreparation.Samples),
                captureDiagnostics.PrivateWorldPreparation.TotalMs,
                meanMs(captureDiagnostics.PrivateWorldPreparation),
                captureDiagnostics.PrivateWorldPreparation.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.SubjectPreparation.Samples),
                captureDiagnostics.SubjectPreparation.TotalMs,
                meanMs(captureDiagnostics.SubjectPreparation),
                captureDiagnostics.SubjectPreparation.MaxMs);
            LOG_INFO("MiniMap: BuildingMap capture_submission intervalMs=%.1f elapsed:cpuWall sceneSubmission={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} warmup={attempts:%llu successReturn:%llu} hdr={attempts:%llu successReturn:%llu} final={attempts:%llu successReturn:%llu}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.CaptureSceneSubmission.Samples),
                captureDiagnostics.CaptureSceneSubmission.TotalMs,
                meanMs(captureDiagnostics.CaptureSceneSubmission),
                captureDiagnostics.CaptureSceneSubmission.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionAttempts[0]),
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionSuccesses[0]),
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionAttempts[1]),
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionSuccesses[1]),
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionAttempts[2]),
                static_cast<unsigned long long>(captureDiagnostics.CaptureSubmissionSuccesses[2]));
            LOG_INFO("MiniMap: BuildingMap capture_hdr_readback intervalMs=%.1f elapsed:cpuWall start={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} advanceIncludingRetirement={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} completion={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} status={idle:%llu pendingAsync:%llu complete:%llu failed:%llu} completionRequiresRetirementCheck:true",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackStart.Samples),
                captureDiagnostics.HdrReadbackStart.TotalMs,
                meanMs(captureDiagnostics.HdrReadbackStart),
                captureDiagnostics.HdrReadbackStart.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackAdvance.Samples),
                captureDiagnostics.HdrReadbackAdvance.TotalMs,
                meanMs(captureDiagnostics.HdrReadbackAdvance),
                captureDiagnostics.HdrReadbackAdvance.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackCompletion.Samples),
                captureDiagnostics.HdrReadbackCompletion.TotalMs,
                meanMs(captureDiagnostics.HdrReadbackCompletion),
                captureDiagnostics.HdrReadbackCompletion.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackStatusCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackStatusCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackStatusCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.HdrReadbackStatusCounts[3]));
            LOG_INFO("MiniMap: BuildingMap capture_final_readback intervalMs=%.1f elapsed:cpuWall start={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} advanceIncludingRetirement={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} completionInclusive={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} status={idle:%llu pendingAsync:%llu complete:%llu failed:%llu} completionRequiresRetirementCheck:true",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackStart.Samples),
                captureDiagnostics.FinalReadbackStart.TotalMs,
                meanMs(captureDiagnostics.FinalReadbackStart),
                captureDiagnostics.FinalReadbackStart.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackAdvance.Samples),
                captureDiagnostics.FinalReadbackAdvance.TotalMs,
                meanMs(captureDiagnostics.FinalReadbackAdvance),
                captureDiagnostics.FinalReadbackAdvance.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackCompletion.Samples),
                captureDiagnostics.FinalReadbackCompletion.TotalMs,
                meanMs(captureDiagnostics.FinalReadbackCompletion),
                captureDiagnostics.FinalReadbackCompletion.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackStatusCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackStatusCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackStatusCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.FinalReadbackStatusCounts[3]));
            LOG_INFO("MiniMap: BuildingMap capture_processing intervalMs=%.1f elapsed:cpuWall finalCapture={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} spriteProcessingNested={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} processorStatus={processed:%llu empty:%llu invalid:%llu failed:%llu}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.FinalCaptureProcessing.Samples),
                captureDiagnostics.FinalCaptureProcessing.TotalMs,
                meanMs(captureDiagnostics.FinalCaptureProcessing),
                captureDiagnostics.FinalCaptureProcessing.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.SpriteProcessing.Samples),
                captureDiagnostics.SpriteProcessing.TotalMs,
                meanMs(captureDiagnostics.SpriteProcessing),
                captureDiagnostics.SpriteProcessing.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.SpriteProcessingStatusCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.SpriteProcessingStatusCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.SpriteProcessingStatusCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.SpriteProcessingStatusCounts[3]));
            LOG_INFO("MiniMap: BuildingMap capture_retirement intervalMs=%.1f elapsed:cpuWall advanceRetirementInclusive={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} sceneRetirementNested={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} resourceRetirementNested={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.AdvanceRetirement.Samples),
                captureDiagnostics.AdvanceRetirement.TotalMs,
                meanMs(captureDiagnostics.AdvanceRetirement),
                captureDiagnostics.AdvanceRetirement.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.SubmittedSceneRetirement.Samples),
                captureDiagnostics.SubmittedSceneRetirement.TotalMs,
                meanMs(captureDiagnostics.SubmittedSceneRetirement),
                captureDiagnostics.SubmittedSceneRetirement.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.RequestResourceRetirement.Samples),
                captureDiagnostics.RequestResourceRetirement.TotalMs,
                meanMs(captureDiagnostics.RequestResourceRetirement),
                captureDiagnostics.RequestResourceRetirement.MaxMs);
            LOG_INFO("MiniMap: BuildingMap capture_terminal intervalMs=%.1f elapsed:acceptedRequestWallLifetime acceptedRequestWallLifetime={n:%llu totalMs:%.3f meanMs:%.3f maxMs:%.3f} outcome={succeeded:%llu failed:%llu cancelled:%llu} failedRequestReason={none:%llu subjectUnavailable:%llu engineOperationFailed:%llu readbackFailed:%llu invalidCapture:%llu processingFailed:%llu retirementFailed:%llu staleRequest:%llu}",
                captureDiagnostics.IntervalMs,
                static_cast<unsigned long long>(captureDiagnostics.AcceptedRequestLifetime.Samples),
                captureDiagnostics.AcceptedRequestLifetime.TotalMs,
                meanMs(captureDiagnostics.AcceptedRequestLifetime),
                captureDiagnostics.AcceptedRequestLifetime.MaxMs,
                static_cast<unsigned long long>(captureDiagnostics.TerminalFeedbackOutcomeCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFeedbackOutcomeCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFeedbackOutcomeCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[0]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[1]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[2]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[3]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[4]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[5]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[6]),
                static_cast<unsigned long long>(captureDiagnostics.TerminalFailureCounts[7]));
        }
    }
#endif
}

// Detaches and retires this gameplay session's presentation before stopping its borrowed service.
static bool StopBuildingMapGameplaySession(bool synchronousNativeRetirement = false)
{
    const bool layerStopComplete = MiniMapUI::EndBuildingLayerSession();
    const bool externalViewportStopComplete =
        ::MiniMapLib::Services::Map::Buildings::BuildingMapServiceABI::EndGameSession();
    if (!externalViewportStopComplete)
        LOG_ERROR("MiniMap: external Building Map viewport cleanup remains incomplete");
    const bool serviceRetired = g_library.StopBuildingGameplaySession(synchronousNativeRetirement);
    return layerStopComplete && externalViewportStopComplete && serviceRetired;
}

namespace MiniMap
{
bool RuntimeLifecycle::CanReleaseRuntime() noexcept
{
#ifdef MODLOADER_CLIENT_BUILD
    return g_buildingMapService == nullptr;
#else
    return true;
#endif
}

namespace
{
    /** Keeps plugin lifecycle coordination local while sharing one engine/final-shutdown path. */
    class CacheOwnerShutdown final
    {
    public:
        /** Closes cache consumers, drains owners, and performs the one configured exit clear. */
        static bool QuiesceAndClear();

    private:
        /** Closes and drains gameplay lifecycle callback admission. */
        static bool CloseGameplayEventAdmission();
        /** Attempts each Building consumer and its renderer owner independently. */
        static bool CloseBuildingMapConsumers();
        /** Defers exit clearing while owner evidence is incomplete. */
        static bool DeferExitCacheClear(bool clearRequested, bool cacheWasAdmitted, const char* reason);
        /** Delegates one exit clear after service-owned IO shutdown. */
        static void ClearOwnerCaches(bool clearRequested, bool cacheWasAdmitted);
    };

bool CacheOwnerShutdown::CloseGameplayEventAdmission()
{
    bool quiescent = RemoveEventRegistration(g_beforeEnd);
    quiescent = RemoveEventRegistration(g_afterEnd) && quiescent;
    quiescent = RemoveEventRegistration(g_gameplayBegan) && quiescent;
    quiescent = RemoveEventRegistration(g_experienceReady) && quiescent;
    return quiescent;
}

bool CacheOwnerShutdown::DeferExitCacheClear(bool clearRequested, bool cacheWasAdmitted,
    const char* reason)
{
    if (clearRequested && cacheWasAdmitted)
    {
        LOG_ERROR("MiniMap: exit cache clear deferred; %s", reason);
    }
    return false;
}

bool CacheOwnerShutdown::CloseBuildingMapConsumers()
{
    bool complete = true;
    try
    {
        complete = ::MiniMapLib::Services::Map::Buildings::BuildingMapServiceABI::Shutdown() && complete;
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: BuildingMap ABI shutdown threw during cache owner retirement reason = %s",
                exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: BuildingMap ABI shutdown threw during cache owner retirement reason = unknown exception");
        }
        complete = false;
    }
    try
    {
        complete = MiniMapUI::Shutdown() && complete;
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: UI shutdown threw during cache owner retirement reason = %s", exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: UI shutdown threw during cache owner retirement reason = unknown exception");
        }
        complete = false;
    }
    return complete;
}

void CacheOwnerShutdown::ClearOwnerCaches(bool clearRequested,
    bool cacheWasAdmitted)
{
    bool clearAttempted = false;
    const bool clearSucceeded = g_library.ClearCachesOnExit(
        clearRequested && cacheWasAdmitted,
        true, clearAttempted);
    if (clearAttempted && clearSucceeded)
    {
        LOG_INFO("MiniMap: exit persistent caches cleared after service-owned IO shutdown");
    }
}

bool CacheOwnerShutdown::QuiesceAndClear()
{
    const bool clearRequested = MiniMapConfig::ClearCache();
    const bool cacheWasAdmitted = g_library.IsCacheAdmitted();
    if (g_cacheOwnersQuiescent)
    {
        ClearOwnerCaches(clearRequested, cacheWasAdmitted);
        return true;
    }
    g_engineShutdownStarted.store(true);
    g_worldEnding = true;
    SetServicesAdmitted(false);
    MiniMapUI::StopInput();

    if (!CloseGameplayEventAdmission())
    {
        return DeferExitCacheClear(clearRequested, cacheWasAdmitted,
            "gameplay callback drainage is incomplete");
    }

    const auto* native = MiniMapNative::Get();
    if (native == nullptr || native->player.isGameThread == nullptr ||
        !native->player.isGameThread())
    {
        return DeferExitCacheClear(clearRequested, cacheWasAdmitted,
            "native game-thread retirement is unavailable");
    }

    bool hostConsumersClosed = false;
    try
    {
        hostConsumersClosed = CloseBuildingMapConsumers();
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: host consumer shutdown coordination threw world = %p, reason = %s",
                static_cast<void*>(MiniMapMap::GetWorld()), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: host consumer shutdown coordination threw world = %p, reason = unknown exception",
                static_cast<void*>(MiniMapMap::GetWorld()));
        }
        hostConsumersClosed = false;
    }

    if (!hostConsumersClosed)
    {
        return DeferExitCacheClear(clearRequested, cacheWasAdmitted,
            "host Building consumers remain open");
    }

    bool libraryRetired = false;
    try
    {
        libraryRetired = g_library.OnEngineShutdown();
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: Library engine shutdown threw world = %p, reason = %s",
                static_cast<void*>(MiniMapMap::GetWorld()), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: Library engine shutdown threw world = %p, reason = unknown exception",
                static_cast<void*>(MiniMapMap::GetWorld()));
        }
        libraryRetired = false;
    }

    if (!hostConsumersClosed || !libraryRetired)
        return DeferExitCacheClear(clearRequested, cacheWasAdmitted,
            "host consumers or Library service owners remain unretired");

    g_buildingMapService = nullptr;

    if (!RemoveEventRegistration(g_rendererTick))
        return DeferExitCacheClear(clearRequested, cacheWasAdmitted,
            "renderer callback drainage is incomplete");

    g_cacheOwnersQuiescent = true;
    ClearOwnerCaches(clearRequested, cacheWasAdmitted);
    return true;
}
}
}

static void OnWorldBeginPlay(SDK::UWorld* world)
{
    if (g_engineShutdownStarted.load()) return;
    if(!world||(world==MiniMapMap::GetWorld()&&!g_worldEnding))return;
    SetServicesAdmitted(false);
    MiniMapUI::Hide();
    StopBuildingMapGameplaySession();
    ++g_worldGeneration;
    MiniMapMassLifecycle::MassLifecycle::BeginWorld(world);
    g_preparedGeneration=0;
    g_worldEnding=false;
    // A replacement world can begin before the owned world's EndPlay. Keep the
    // previous gameplay identity available until its native owner has ended.
    MiniMapMap::SetWorld(world);
    MiniMapFogOfWar::Reset();
    MiniMapFoundables::Reset();
    MiniMapAlienActors::Reset();
    MiniMapPointsOfInterest::Reset();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    MiniMapTerrain::CancelPendingDiagnostic();
#endif

    LOG_INFO(
        "MiniMap: game world began: %p",
        world);

}

// Starts V2 gameplay only after authored terrain coverage and the owned service are ready.
static bool TryStartBuildingMapSession()
{
    double mapWidthMapUnits = 0.0;
    double mapHeightMapUnits = 0.0;
    if (!MiniMapTerrainSource::TryGetWorldDimensions(mapWidthMapUnits, mapHeightMapUnits))
    {
        LOG_ERROR("MiniMap: authored terrain coverage dimensions are unavailable; gameplay remains unadmitted");
        SetServicesAdmitted(false);
        return false;
    }
    if (g_buildingMapService == nullptr)
    {
        LOG_ERROR("MiniMap: Building Map service is unavailable; gameplay remains unadmitted");
        SetServicesAdmitted(false);
        return false;
    }
    if (!g_library.StartBuildingGameplaySession(mapWidthMapUnits, mapHeightMapUnits))
    {
        LOG_ERROR("MiniMap: Building Map session start was rejected; gameplay remains unadmitted");
        SetServicesAdmitted(false);
        return false;
    }
    if (!MiniMapUI::BeginBuildingLayerSession(*g_buildingMapService))
    {
        LOG_ERROR("MiniMap: BuildingLayer presentation session could not be created; gameplay remains unadmitted");
        StopBuildingMapGameplaySession();
        SetServicesAdmitted(false);
        return false;
    }
    return true;
}

static void OnExperienceLoadComplete()
{
    if (g_engineShutdownStarted.load()) return;
    if(!MiniMapMap::HasWorld()||g_worldEnding||g_preparedGeneration==g_worldGeneration)return;
    // Mark the attempt before preparation so duplicate events cannot repeat it.
    g_preparedGeneration=g_worldGeneration;
    MiniMapMassLifecycle::MassLifecycle::BeginWorld(MiniMapMap::GetWorld());
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    LOG_INFO("MiniMap: preparing gameplay services for generation %llu",static_cast<unsigned long long>(g_worldGeneration));
#endif

    // Preparation only registers the terrain service and resets CPU state.
    // Player/asset/Mass/capture prerequisites remain local to scheduled services.
    if(!MiniMapTerrain::Initialize(GetSelf()))
    {
        LOG_ERROR("MiniMap: terrain service preparation failed; generation remains unadmitted");
        SetServicesAdmitted(false);
        return;
    }

    MiniMapFoundables::OnExperienceLoadComplete();
    MiniMapAlienActors::OnExperienceLoadComplete();
    MiniMapPointsOfInterest::OnExperienceLoadComplete();

    if (!TryStartBuildingMapSession())
    {
        return;
    }
    SetServicesAdmitted(true);
    if (MiniMapConfig::VisibleAtStartup()) MiniMapUI::Show();
    else MiniMapUI::Hide();
    LOG_INFO("MiniMap: experience complete; gameplay services admitted for generation %llu",static_cast<unsigned long long>(g_worldGeneration));
    if (!g_engineShutdownStarted.load() && g_forgottenCaptureGeneration != g_worldGeneration)
    {
        g_forgottenCaptureGeneration = g_worldGeneration;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)
        g_terrainService.ConfigureCaptureDiagnosticExport(
            MiniMapConfig::ExportTerrainCapturesEnabled());
#endif
        try
        {
            if (!MiniMapTerrainSource::ForgottenEngineCaptureConfiguration::RequestBatch(
                g_terrainService, MiniMapMap::GetWorld(), S::TryNativeHooks()))
            {
                LOG_ERROR("MiniMap: Forgotten Engine capture batch admission failed; gameplay remains admitted");
            }
        }
        catch (...)
        {
            try
            {
                throw;
            }
            catch (const std::exception& exception)
            {
                g_terrainService.RejectPrivateCaptureBatchAdmission(
                    {}, exception.what());
                LOG_ERROR("MiniMap: Forgotten Engine capture batch admission failed operation = RequestBatch, world = %p, reason = %s; gameplay remains admitted",
                    static_cast<void*>(MiniMapMap::GetWorld()), exception.what());
            }
            catch (...)
            {
                g_terrainService.RejectPrivateCaptureBatchAdmission(
                    {}, "Unknown exception during capture batch admission.");
                LOG_ERROR("MiniMap: Forgotten Engine capture batch admission failed operation = RequestBatch, world = %p, reason = unknown exception; gameplay remains admitted",
                    static_cast<void*>(MiniMapMap::GetWorld()));
            }
        }
    }
}

static void OnBeforeWorldEndPlay(SDK::UWorld* world,const char*)
{
    if (!world) return;
    const bool currentGameplayWorld = world == MiniMapMap::GetWorld();
    if (currentGameplayWorld)
    {
        g_worldEnding=true;
        SetServicesAdmitted(false);
        try
        {
            MiniMapMassLifecycle::MassLifecycle::EndWorld();
        }
        catch (...)
        {
            try
            {
                throw;
            }
            catch (const std::exception& exception)
            {
                LOG_ERROR("MiniMap: gameplay Mass lifecycle closure threw during world termination world = %p, reason = %s",
                    static_cast<void*>(world), exception.what());
            }
            catch (...)
            {
                LOG_ERROR("MiniMap: gameplay Mass lifecycle closure threw during world termination world = %p, reason = unknown exception",
                    static_cast<void*>(world));
            }
        }
        try
        {
            MiniMapUI::Hide();
        }
        catch (...)
        {
            try
            {
                throw;
            }
            catch (const std::exception& exception)
            {
                LOG_ERROR("MiniMap: MiniMap presentation closure threw during world termination world = %p, reason = %s",
                    static_cast<void*>(world), exception.what());
            }
            catch (...)
            {
                LOG_ERROR("MiniMap: MiniMap presentation closure threw during world termination world = %p, reason = unknown exception",
                    static_cast<void*>(world));
            }
        }
    }
    bool terrainRetired = false;
    try
    {
        terrainRetired = g_library.RetireTerrainWorld(
            MiniMapTerrainSource::Host::StarRuptureTerrainHandleAdapter::ToHandle(world));
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: Terrain private-world retirement threw world = %p, reason = %s",
                static_cast<void*>(world), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: Terrain private-world retirement threw world = %p, reason = unknown exception",
                static_cast<void*>(world));
        }
        terrainRetired = false;
    }
    if (terrainRetired && currentGameplayWorld)
        LOG_INFO("MiniMap: Terrain private-world retirement completed before gameplay world cleanup");
    else if (!terrainRetired)
        LOG_ERROR("MiniMap: Terrain private-world retirement remains incomplete before gameplay world cleanup");

    if (!currentGameplayWorld)
        return;

    bool buildingRetired = false;
    try
    {
        buildingRetired = StopBuildingMapGameplaySession(true);
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: Building gameplay session retirement threw world = %p, reason = %s",
                static_cast<void*>(world), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: Building gameplay session retirement threw world = %p, reason = unknown exception",
                static_cast<void*>(world));
        }
        buildingRetired = false;
    }
    if (buildingRetired)
        LOG_INFO("MiniMap: Building gameplay retirement completed before gameplay world cleanup");
    else
        LOG_ERROR("MiniMap: Building gameplay retirement remains incomplete before gameplay world cleanup");
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    const uint32_t blockingMenuMask =
#endif
    MiniMapUI::ClearBlockingMenuSuppression();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    if (blockingMenuMask != 0)
    {
        LOG_INFO(
            "MiniMap: cleared blocking menu mask at world end (0x%X)",
            blockingMenuMask);
    }
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    MiniMapTerrain::CancelPendingDiagnostic();
#endif
}

static void OnAfterWorldEndPlay(
    SDK::UWorld* world,
    std::string_view worldName)
{
    if (!world) return;
    const bool currentGameplayWorld = world == MiniMapMap::GetWorld();
    if (currentGameplayWorld)
    {
        g_worldEnding=true;
        SetServicesAdmitted(false);
        try
        {
            MiniMapMassLifecycle::MassLifecycle::EndWorld();
        }
        catch (...)
        {
            try
            {
                throw;
            }
            catch (const std::exception& exception)
            {
                LOG_ERROR("MiniMap: gameplay Mass lifecycle closure threw after world termination world = %p, reason = %s",
                    static_cast<void*>(world), exception.what());
            }
            catch (...)
            {
                LOG_ERROR("MiniMap: gameplay Mass lifecycle closure threw after world termination world = %p, reason = unknown exception",
                    static_cast<void*>(world));
            }
        }
        try
        {
            MiniMapUI::Hide();
        }
        catch (...)
        {
            try
            {
                throw;
            }
            catch (const std::exception& exception)
            {
                LOG_ERROR("MiniMap: MiniMap presentation closure threw after world termination world = %p, reason = %s",
                    static_cast<void*>(world), exception.what());
            }
            catch (...)
            {
                LOG_ERROR("MiniMap: MiniMap presentation closure threw after world termination world = %p, reason = unknown exception",
                    static_cast<void*>(world));
            }
        }
    }
    bool terrainRetired = false;
    try
    {
        terrainRetired = g_library.RetireTerrainWorld(
            MiniMapTerrainSource::Host::StarRuptureTerrainHandleAdapter::ToHandle(world));
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: Terrain private-world retirement threw after gameplay EndPlay world = %p, reason = %s",
                static_cast<void*>(world), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: Terrain private-world retirement threw after gameplay EndPlay world = %p, reason = unknown exception",
                static_cast<void*>(world));
        }
        terrainRetired = false;
    }
    if (!terrainRetired)
        LOG_ERROR("MiniMap: Terrain private-world retirement remains incomplete after gameplay EndPlay");
    if (!currentGameplayWorld) return;
    LOG_INFO(
        "MiniMap: world ended: %.*s",
        int(worldName.data() ? worldName.size() : 6),
        worldName.data() ? worldName.data() : "<null>");
    if (terrainRetired)
        LOG_INFO("MiniMap: Terrain private-world retirement acknowledged after gameplay EndPlay");

    bool buildingRetired = false;
    try
    {
        buildingRetired = StopBuildingMapGameplaySession(true);
    }
    catch (...)
    {
        try
        {
            throw;
        }
        catch (const std::exception& exception)
        {
            LOG_ERROR("MiniMap: Building gameplay session retirement threw after gameplay EndPlay world = %p, reason = %s",
                static_cast<void*>(world), exception.what());
        }
        catch (...)
        {
            LOG_ERROR("MiniMap: Building gameplay session retirement threw after gameplay EndPlay world = %p, reason = unknown exception",
                static_cast<void*>(world));
        }
        buildingRetired = false;
    }
    if (buildingRetired)
        LOG_INFO("MiniMap: Building gameplay retirement acknowledged after gameplay EndPlay");
    else
        LOG_ERROR("MiniMap: Building gameplay retirement remains incomplete after gameplay EndPlay");
    g_preparedGeneration=0;
    MiniMapFoundables::Reset();
    MiniMapAlienActors::Reset();
    MiniMapPointsOfInterest::Reset();
    MiniMapFogOfWar::Reset();
    MiniMapMap::SetWorld(nullptr);
    MiniMapTerrain::Shutdown();
}

#endif

namespace MiniMap
{
    bool Initialize()
    {
#ifdef MODLOADER_CLIENT_BUILD
        const auto* const runtime = S::TryRuntime();
        auto* const registeredLogger = MiniMapLib::Services::LoggerRegistration::GetRegisteredLogger();
        if (runtime == nullptr || !runtime->HasLoggerRegistration() || registeredLogger == nullptr ||
            !g_library.Initialize(*registeredLogger))
        {
            LOG_ERROR("MiniMap initialization failed, required logger configuration was rejected");
            return false;
        }
        g_library.ResetCacheAdmission();
        g_cacheOwnersQuiescent = false;
#endif
        auto* pluginSelf = GetSelf();

        if (pluginSelf == nullptr ||
            pluginSelf->hooks == nullptr)
        {
            return false;
        }

        if (!MiniMapConfig::Initialize())
        {
            LOG_ERROR(
                "MiniMap: configuration initialization failed");

            return false;
        }

        // Unwind the listener on every later initialization failure while self is valid.
        struct ConfigInitGuard
        {
            bool Keep = false;
            ~ConfigInitGuard() { if (!Keep) MiniMapConfig::Shutdown(); }
        } configGuard;

#ifdef MODLOADER_CLIENT_BUILD

        auto* events = S::TryRuntimeEvents();
        if (events == nullptr)
        {
            LOG_ERROR(
                "MiniMap: World hooks are unavailable");

            return false;
        }

        if(!MiniMapNative::IsInitialized())
        {
            LOG_ERROR("MiniMap: native API must be initialized before building capture services");
            return false;
        }

        /** Removes observational hooks if later core initialization returns early. */
        struct MassLifecycleHookInitGuard
        {
            bool Keep = false;
            /** Requests native hook removal while the lifecycle owner remains loaded. */
            ~MassLifecycleHookInitGuard()
            {
                if (!Keep)
                {
                    MiniMapMassLifecycle::MassLifecycle::Shutdown();
                }
            }
        } massLifecycleHookInitGuard;

        if (!MiniMapMassLifecycle::MassLifecycle::Initialize())
        {
            LOG_ERROR("MiniMap: building mutation hooks were not fully installed; see bounded hook diagnostics");
        }

        if (g_buildingMapService != nullptr)
        {
            LOG_ERROR("MiniMap: Building Map service is already initialized");
            return false;
        }

        std::filesystem::path pluginDirectory;
        const char* cacheFailure = nullptr;
        if (!MiniMap::PluginPaths::PluginPaths::GetPluginDirectory(pluginDirectory, &cacheFailure))
        {
            LOG_ERROR("MiniMap: application cache root resolution failed: %s",
                cacheFailure ? cacheFailure : "plugin directory unavailable");
            return false;
        }
        const std::filesystem::path cacheRoot = pluginDirectory / L"MiniMap" / L"Cache";
        MiniMapTerrainSource::NativeTerrainPresentation::BindService(g_terrainService);

        // These approved settings use native centimeters and the established direct-index policy table.
        constexpr double sectionSizeMapUnits = 12500.0;
        constexpr std::uint32_t sectionResolutionPixels = 256;
		constexpr double spriteCaptureDensityPixelsPerMapUnit =
			1.0 / (100.0 * MiniMapMap::MinimumMetersPerPixel);
        const std::array<::MiniMapLib::Services::Map::Buildings::SplinePolicy, 4> splinePolicies{{
            {0xFFFFFF, 1.0}, // Reserved index 0 is never resolved.
            {0x000000, 1.0}, // DroneRail index 1.
            {0x80EBDD, 1.0}, // Zipline index 2.
            {0x1F1E1C, 1.0}}}; // Walkway index 3.
        auto captureBindings = MiniMapBuildingMapNative::Host::
            StarRuptureBuildingSpriteRendererBindings::Create();
        try
        {
            g_buildingMapService = &g_library.InitializeBuildingService(
            sectionSizeMapUnits,
            sectionResolutionPixels,
			spriteCaptureDensityPixelsPerMapUnit,
            cacheRoot,
            splinePolicies,
            +[](double collectorSectionSizeMapUnits)
                -> std::unique_ptr<::MiniMapLib::Services::Map::Buildings::IBuildingCollector>
            {
                auto collector = std::make_unique<
                    ::MiniMap::BuildingAcquisition::BuildingCollectorV2>(collectorSectionSizeMapUnits);
                collector->SetRenderDroneRails(false);
                bool initialized = false;
                try
                {
                    initialized = collector->InitializeResources();
                }
                catch (...)
                {
                    collector->Shutdown();
                    throw;
                }
                if (!initialized)
                {
                    collector->Shutdown();
                    return {};
                }
                return collector;
            },
			std::move(captureBindings),
            MiniMap::Services::TryTextures(),
#if defined(_DEBUG)
			&MiniMapConfig::AtlasExportEnabled);
#else
            nullptr);
#endif
        }
        catch (const std::exception& exception)
        {
            ::MiniMapLib::Services::Map::Buildings::BuildingMapService::ResetCaptureMetadata();
            LOG_ERROR("MiniMap: Building service initialization failed: %s", exception.what());
            return false;
        }
        catch (...)
        {
            ::MiniMapLib::Services::Map::Buildings::BuildingMapService::ResetCaptureMetadata();
            LOG_ERROR("MiniMap: Building service initialization failed: unknown exception");
            return false;
        }
        if (!g_library.RequestBuildingInitialization())
        {
            if (g_library.RetireBuildingAfterInitializationFailure())
            {
                g_buildingMapService = nullptr;
            }
            else
            {
                LOG_ERROR("MiniMap: failed initialization retained its Building service owner and native integration");
            }
            LOG_ERROR("MiniMap: capturer lifecycle initialization request failed");
            return false;
        }

        // Owns rollback of the service when any later plugin initialization step fails.
        struct BuildingMapServiceInitGuard
        {
            bool Keep = false;
            // Releases the application-owned service unless initialization completes.
            ~BuildingMapServiceInitGuard()
            {
                if (!Keep)
                {
                    if (g_engineShutdownStarted.load())
                    {
                        return;
                    }
                    if (g_buildingMapService != nullptr)
                    {
                        if (!g_library.RetireBuildingAfterInitializationFailure())
                        {
                            LOG_ERROR("MiniMap: early rollback retained the Building owner because native retirement is incomplete");
                            return;
                        }

                        g_buildingMapService = nullptr;
                    }
                }
            }
        } buildingMapServiceInitGuard;

        if (!InstallCommonUIHooks())
        {
            return false;
        }

        std::filesystem::path executablePath;
        MiniMap::PluginPaths::PluginPaths::GetExecutablePath(executablePath, &cacheFailure);
        if (!g_library.InitializeCaches(cacheRoot, executablePath,
                MiniMapConfig::ClearCache(), cacheFailure))
        {
            LOG_ERROR("MiniMap: persistent cache initialization failed: %s",
                cacheFailure ? cacheFailure : "cache root unavailable");
            RemoveCommonUIHooks();
            return false;
        }

        if (!MiniMapUI::Initialize(
            pluginSelf))
        {
            LOG_ERROR(
                "MiniMap: UI initialization failed");

            g_library.ResetCacheAdmission();
            RemoveCommonUIHooks();

            return false;
        }

        // The adapter has one shutdown slot. Keep terrain, input and cache exit work under that notification.
        if (!AcceptEventRegistration(g_engineShutdown, events->OnEngineShutdown(
            [](void*)
            {
                g_engineShutdownStarted.store(true);
                if (!CacheOwnerShutdown::QuiesceAndClear())
                {
                    LOG_ERROR("MiniMap: cache owners remain retained after engine shutdown notification");
                }
            }, nullptr)))
        {
            Shutdown();
            return false;
        }

        if (!AcceptEventRegistration(g_rendererTick, events->OnTick(
            [](void* user, float delta)
            {
                OnEngineTick(
                    static_cast<MiniMapLib::Library*>(user),
                    delta);
            }, &g_library)))
        {
            Shutdown();
            return false;
        }

        // Close admission before module-specific native EndPlay cancellation.
        if (!AcceptEventRegistration(g_beforeEnd, events->OnWorld(S::WorldPhase::BeforeEnd,
            [](void*, const S::WorldEvent& event) { OnBeforeWorldEndPlay(event.world, event.displayName.data()); }, nullptr)))
        {
            Shutdown();
            return false;
        }

        if (!MiniMapFogOfWar::Initialize(
            pluginSelf))
        {
            LOG_ERROR(
                "MiniMap: FOW diagnostic initialization failed");
        }

        if (!MiniMapPointsOfInterest::Initialize(
            pluginSelf))
        {
            LOG_ERROR(
                "MiniMap: landmark POI initialization failed");
        }

        if (!MiniMapAlienActors::Initialize(pluginSelf))
        {
            LOG_ERROR("MiniMap: Alien Actors initialization failed");
        }

        if (!MiniMapFoundables::Initialize(
            pluginSelf))
        {
            LOG_ERROR(
                "MiniMap: Mass foundable initialization failed");
        }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LOG_INFO(
            "MiniMap: FSoftObjectPtr::LoadSynchronous = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.softObjectLoadSynchronous));

        LOG_INFO(
            "MiniMap: UWidgetBlueprintLibrary::"
            "GetBrushResourceAsTexture2D = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getBrushResourceAsTexture2D));

        LOG_INFO(
            "MiniMap: UStreamableRenderAsset::"
            "SetForceMipLevelsToBeResident = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.setForceMipLevelsToBeResident));

        LOG_INFO(
            "MiniMap: UStreamableRenderAsset::"
            "WaitForStreaming = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.waitForStreaming));

        LOG_INFO(
            "MiniMap: UTexture2D::"
            "GetNumResidentMips = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getNumResidentMips));

        LOG_INFO(
            "MiniMap: UTexture2D::"
            "GetNumMipsAllowed = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getNumMipsAllowed));

        LOG_INFO(
            "MiniMap: UTexture2D::"
            "GetNumMips = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getNumMips));

        LOG_INFO(
            "MiniMap: UTexture2D::"
            "StreamIn = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.streamIn));

        LOG_INFO(
            "MiniMap: UStreamableRenderAsset::"
            "WaitForPendingInitOrStreaming = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.waitForPendingInitOrStreaming));

        LOG_INFO(
            "MiniMap: UWorld::"
            "GetFirstPlayerController = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getFirstPlayerController));

        LOG_INFO(
            "MiniMap: AController::"
            "GetControlRotation = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getControlRotation));

        LOG_INFO(
            "MiniMap: USceneComponent::"
            "K2_GetComponentLocation = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getComponentLocation));

        LOG_INFO(
            "MiniMap: UTexture2D::"
            "GetPlatformData = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getPlatformData));

        LOG_INFO(
            "MiniMap: FBulkData::"
            "GetBulkDataSize = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getBulkDataSize));

        LOG_INFO(
            "MiniMap: FBulkData::"
            "CanLoadFromDisk = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.canLoadFromDisk));

        LOG_INFO(
            "MiniMap: FBulkData::"
            "GetCopy = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.getBulkDataCopy));

        LOG_INFO(
            "MiniMap: FMemory::"
            "Free = 0x%llX",
            static_cast<unsigned long long>(
                g_resolvedAddresses.memoryFree));
#endif

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const bool terrainDiagnosticsReady = MiniMapTerrain::RegisterDiagnostics(pluginSelf);
        if (!terrainDiagnosticsReady)
        {
            LOG_ERROR(
                "MiniMap: failed to register terrain diagnostics");
        }
        else if (!MiniMapForgottenEngineDiagnostics::RegisterDiagnostics(pluginSelf))
        {
            LOG_ERROR("MiniMap: failed to register Forgotten Engine coordinate diagnostics");
        }
#endif

        // Registration replays events only during loader startup, never runtime reload.
        // Prepare every owner first; establish world identity before experience completion.
        MiniMapTexturePublication::Initialize();
        Adapters::AlienX::CapturePluginInitHookBaseline(pluginSelf);
        if (!AcceptEventRegistration(g_afterEnd, events->OnWorld(S::WorldPhase::AfterEnd,
            [](void*, const S::WorldEvent& event) { OnAfterWorldEndPlay(event.world, event.displayName); }, nullptr)) ||
            !AcceptEventRegistration(g_gameplayBegan, events->OnWorld(S::WorldPhase::GameplayBegan,
            [](void*, const S::WorldEvent& event) { OnWorldBeginPlay(event.world); }, nullptr)) ||
            !AcceptEventRegistration(g_experienceReady, events->OnWorld(S::WorldPhase::ExperienceReady,
            [](void*, const S::WorldEvent&) { OnExperienceLoadComplete(); }, nullptr)))
        {
            Shutdown();
            return false;
        }
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        LOG_INFO("MiniMap: registered world lifecycle callbacks");
#endif
        // Runtime reload does not replay lifecycle events. Attach through the same
        // guarded handlers, accepting the existing loading-screen edge case.
        SDK::UWorld* currentWorld = PluginSdkRuntime::GetWorld();
        if (currentWorld && currentWorld->GetName() == "ChimeraMain")
        {
            OnWorldBeginPlay(currentWorld);
            OnExperienceLoadComplete();
            if (MiniMapMap::GameplayReady())
                LOG_INFO("MiniMap: active ChimeraMain attachment ready: %p", currentWorld);
        }

        buildingMapServiceInitGuard.Keep = true;
        massLifecycleHookInitGuard.Keep = true;
        ::MiniMapLib::Services::Map::Buildings::BuildingMapServiceABI::BindService(*g_buildingMapService);

#endif

        LOG_INFO(
            "MiniMap: initialization complete");

        configGuard.Keep = true;
        return true;
    }

    void Shutdown()
    {
        LOG_INFO(
            "MiniMap: shutting down");

#ifdef MODLOADER_CLIENT_BUILD

        g_engineShutdownStarted.store(true);
        if (!RemoveEventRegistration(g_engineShutdown))
        {
            throw std::runtime_error("Engine shutdown callback drainage is incomplete; retain service owners and plugin dependencies.");
        }

        if (!CacheOwnerShutdown::QuiesceAndClear())
        {
            throw std::runtime_error("Cache-owner shutdown is incomplete; retain service owners and plugin dependencies.");
        }

        MiniMapMassLifecycle::MassLifecycle::Shutdown();
        MiniMapTexturePublication::Shutdown();
        RemoveCommonUIHooks();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        const uint32_t blockingMenuMask =
#endif
        MiniMapUI::ClearBlockingMenuSuppression();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        if (blockingMenuMask != 0)
        {
            LOG_INFO("MiniMap: cleared blocking menu mask during shutdown (0x%X)",
                blockingMenuMask);
        }
#endif
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapForgottenEngineDiagnostics::UnregisterDiagnostics();
        MiniMapTerrain::UnregisterDiagnostics();
#endif
        MiniMapAlienActors::Shutdown();
        MiniMapFoundables::Shutdown();
        MiniMapPointsOfInterest::Shutdown();
        MiniMapFogOfWar::Shutdown();
        const bool terrainTickQuiescent = MiniMapTerrain::Shutdown();
        if (!MiniMapTerrainSource::NativeTerrainPresentation::StopActive(
            terrainTickQuiescent))
        {
            LOG_ERROR("MiniMap: native terrain owner/runtime retained: callbacks or texture receipts unresolved");
            throw std::runtime_error("Native terrain shutdown is incomplete; retain the issuing runtime.");
        }
        MiniMapMap::Shutdown();

        // NativeApi should be the last subsystem torn down.
        // Other subsystems depend on it for their own shutdown paths.
        MiniMapNative::Shutdown();
#endif

        MiniMapConfig::Shutdown();
    }
}
