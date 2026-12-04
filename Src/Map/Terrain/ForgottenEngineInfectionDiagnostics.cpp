// Selects Forgotten Engine infection visuals from development gameplay ticks and private pre-submission observations.
#if defined(MODLOADER_CLIENT_BUILD) && MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "ForgottenEngineInfectionDiagnostics.h"
#include "Services/Map/Terrain/Capture/PrivateWorldNative.h"
#include "Services/Map/Terrain/Capture/PrivateWorldNiagara.h"
#include "Services/Log.h"
#include "SDK/Engine_classes.hpp"
#include "SDK/Niagara_classes.hpp"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <iomanip>
#include <string>
#include <sstream>
#include <utility>

namespace MiniMapTerrainSource
{
    namespace
    {
        constexpr double kDiagnosticX = 12553.528360;
        constexpr double kDiagnosticY = 435629.815588;
        constexpr double kDiagnosticZ = 7595.350985;
        constexpr double kAdmissionHalfWidthX = 1800.0;
        constexpr double kAdmissionHalfWidthY = 2400.0;
        constexpr double kSelectionHalfWidthX = 1800.0;
        constexpr double kSelectionHalfWidthY = 2400.0;
        constexpr double kAdmissionMinimumZ = 4000.0;
        constexpr double kAdmissionMaximumZ = 9500.0;
        constexpr double kMinimumZ = 7468.0;
        constexpr double kMaximumZ = 7740.0;
        constexpr std::size_t kMaximumRecords = 96;
        constexpr std::size_t kMaximumCandidateSamples = 8;
        constexpr std::size_t kMaximumPerspectiveNiagaraRecords = 24;
        constexpr std::size_t kMaximumParameterValues = 12;
        constexpr float kGameplayPollIntervalSeconds = 1.0f;
        constexpr float kGameplayCellProbeIntervalSeconds = 5.0f;

    }

    std::uint64_t ForgottenEngineInfectionDiagnostics::_privateObservedGeneration = 0;
    bool ForgottenEngineInfectionDiagnostics::_gameplayStateReported = false;
    bool ForgottenEngineInfectionDiagnostics::_gameplayAdmissionReported = false;
    std::uint64_t ForgottenEngineInfectionDiagnostics::_gameplayWorldGeneration = 0;
    float ForgottenEngineInfectionDiagnostics::_gameplayPollElapsedSeconds =
        kGameplayPollIntervalSeconds;
    float ForgottenEngineInfectionDiagnostics::_gameplayCellProbeElapsedSeconds =
        kGameplayCellProbeIntervalSeconds;
    bool ForgottenEngineInfectionDiagnostics::_privateStateReported = false;
    bool ForgottenEngineInfectionDiagnostics::_perspectiveNiagaraBeforeReported = false;
    bool ForgottenEngineInfectionDiagnostics::_perspectiveNiagaraAfterReported = false;

    /** Resets only the private census state before a new integration capture batch. */
    void ForgottenEngineInfectionDiagnostics::ResetOneShotState() noexcept
    {
        _privateObservedGeneration = 0;
        _privateStateReported = false;
        _perspectiveNiagaraBeforeReported = false;
        _perspectiveNiagaraAfterReported = false;
    }

    /** Selects the private snapshot only at the existing Level 1 submission boundary. */
    void ForgottenEngineInfectionDiagnostics::Observe(
        const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation)
    {
        try
        {
            if (_privateObservedGeneration != observation.Generation)
            {
                _privateObservedGeneration = observation.Generation;
                _privateStateReported = false;
            }
            if (IsPerspectiveReference(observation) &&
                observation.Point == ::Services::Map::Terrain::Capture::DevelopmentWorldObservation::Boundary::BeforeFinalSubmission &&
                !_perspectiveNiagaraBeforeReported)
            {
                ObservePerspectiveNiagara(observation, "before");
                _perspectiveNiagaraBeforeReported = true;
            }
            if (IsPerspectiveReference(observation) &&
                observation.Point == ::Services::Map::Terrain::Capture::DevelopmentWorldObservation::Boundary::AfterReadback &&
                !_perspectiveNiagaraAfterReported)
            {
                ObservePerspectiveNiagara(observation, "after");
                _perspectiveNiagaraAfterReported = true;
            }
            if (IsLevelOneBoundary(observation) && !_privateStateReported)
                ObservePrivateAtLevelOne(observation);
        }
        catch (...)
        {
            if (IsLevelOneBoundary(observation))
                _privateStateReported = true;
            try
            {
                MiniMap::Services::LogMessage(MiniMap::Services::Level::Info,
                    "[InfectionState] private_observer_failed=1 capture_state_unchanged=1");
            }
            catch (...)
            {
            }
        }
    }

    /** Logs the submitted camera values while containing formatting and logger failures. */
    void ForgottenEngineInfectionDiagnostics::LogPerspectiveCamera(double cameraX, double cameraY,
        double cameraZ, double pitch, double yaw, double roll, double fieldOfView) noexcept
    {
        try
        {
            std::ostringstream record;
            record << std::fixed << std::setprecision(10)
                << "[InfectionPerspective] camera_position=" << cameraX << ',' << cameraY << ',' << cameraZ
                << " camera_rotation_pitch_yaw_roll=" << pitch << ',' << yaw << ',' << roll
                << " fov_degrees=" << fieldOfView;
            WriteDiagnostic(record.str());
        }
        catch (...)
        {
        }
    }

    /** Matches only the existing Level 1 before-final-submission observation. */
    bool ForgottenEngineInfectionDiagnostics::IsLevelOneBoundary(
        const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation)
    {
        return observation.Point ==
                ::Services::Map::Terrain::Capture::DevelopmentWorldObservation::Boundary::BeforeFinalSubmission &&
            observation.CapturePage.find("_Level1") != std::string_view::npos &&
            !IsPerspectiveReference(observation);
    }

    /** Selects only the development perspective export without adding that policy to the service. */
    bool ForgottenEngineInfectionDiagnostics::IsPerspectiveReference(
        const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation)
    {
        return observation.CapturePage.find("_PerspectiveReference") != std::string_view::npos;
    }

    /** Scans only admitted levels and emits bounded target-overlapping infection Niagara state. */
    void ForgottenEngineInfectionDiagnostics::ObservePerspectiveNiagara(
        const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation,
        std::string_view phase)
    {
        if (!observation.PrivateWorld || !observation.RequiredCells)
            return;
        try
        {
            std::vector<VisualCandidate> candidates;
            std::size_t totalCandidates = 0;
            for (auto* level : observation.PrivateWorld->Levels)
            {
                std::string sourcePackage;
                if (!ResolveSourceCell(level, *observation.RequiredCells, true, sourcePackage))
                    continue;
                CollectPerspectiveNiagaraCell(level, sourcePackage, candidates, totalCandidates);
            }
            std::sort(candidates.begin(), candidates.end(), [](const auto& left, const auto& right)
            {
                if (left.DistanceSquared != right.DistanceSquared)
                    return left.DistanceSquared < right.DistanceSquared;
                if (left.SourcePackage != right.SourcePackage)
                    return left.SourcePackage < right.SourcePackage;
                if (left.ActorName != right.ActorName)
                    return left.ActorName < right.ActorName;
                return left.ComponentName < right.ComponentName;
            });
            std::ostringstream summary;
            summary << "[InfectionPerspective] world=private niagara_phase=" << phase
                << " candidates=" << totalCandidates
                << " record_limit=" << kMaximumPerspectiveNiagaraRecords
                << " truncated=" << (totalCandidates > kMaximumPerspectiveNiagaraRecords);
            WriteDiagnostic(summary.str());
            for (std::size_t index = 0; index < candidates.size(); ++index)
                LogPerspectiveNiagaraCandidate(phase, candidates[index]);
        }
        catch (...)
        {
            try
            {
                WriteDiagnostic("[InfectionPerspective] world=private niagara_observation_failed=1");
            }
            catch (...)
            {
            }
        }
    }

    /** Collects target-overlapping infection Niagara systems with the verified world-specific traversal. */
    void ForgottenEngineInfectionDiagnostics::CollectPerspectiveNiagaraCell(SDK::ULevel* level,
        std::string_view sourcePackage,
        std::vector<VisualCandidate>& candidates, std::size_t& totalCandidates)
    {
        for (auto* actor : level->Actors)
        {
            if (!actor)
                continue;
            const auto components = ::Services::Map::Terrain::Capture::PrivateWorldNative::
                GetActorComponentsForDiagnostics(actor);
            for (auto* component : components)
                CollectPerspectiveNiagaraComponent(sourcePackage, actor, component,
                    candidates, totalCandidates);
        }
    }

    /** Filters one borrowed component by Niagara identity and target-intersecting bounds. */
    void ForgottenEngineInfectionDiagnostics::CollectPerspectiveNiagaraComponent(
        std::string_view sourcePackage, SDK::AActor* actor,
        SDK::UActorComponent* component, std::vector<VisualCandidate>& candidates,
        std::size_t& totalCandidates)
    {
        if (!component || !component->IsA(SDK::USceneComponent::StaticClass()) ||
            !component->IsA(SDK::UNiagaraComponent::StaticClass()))
            return;
        auto* niagara = static_cast<SDK::UNiagaraComponent*>(component);
        auto* scene = static_cast<SDK::USceneComponent*>(component);
        const auto description = DescribeComponent(actor, component);
        const auto actorName = actor->GetName();
        const auto componentName = component->GetName();
        const bool infectionNamed = ContainsIgnoreCase(actorName, "infection") ||
            ContainsIgnoreCase(description.ActorClass, "infection") ||
            ContainsIgnoreCase(description.ComponentClass, "infection") ||
            ContainsIgnoreCase(description.Asset, "infection");
        if (!infectionNamed)
            return;
        SDK::FVector center{};
        SDK::FVector extent{};
        float radius = 0.0f;
        SDK::UKismetSystemLibrary::GetComponentBounds(scene, &center, &extent, &radius);
        const auto location = scene->K2_GetComponentLocation();
        if (!IntersectsDiagnosticVolume(center, extent) &&
            !IntersectsDiagnosticVolume(location, SDK::FVector{}))
            return;
        auto candidate = MakeVisualCandidate(sourcePackage, actor, component, scene,
            actorName, componentName, center, extent, center, extent, description, 2);
        ++totalCandidates;
        const auto less = [](const VisualCandidate& left, const VisualCandidate& right)
        {
            if (left.DistanceSquared != right.DistanceSquared)
                return left.DistanceSquared < right.DistanceSquared;
            if (left.SourcePackage != right.SourcePackage)
                return left.SourcePackage < right.SourcePackage;
            if (left.ActorName != right.ActorName)
                return left.ActorName < right.ActorName;
            return left.ComponentName < right.ComponentName;
        };
        const auto position = std::lower_bound(candidates.begin(), candidates.end(), candidate, less);
        if (candidates.size() < kMaximumPerspectiveNiagaraRecords || position != candidates.end())
        {
            candidates.insert(position, std::move(candidate));
            if (candidates.size() > kMaximumPerspectiveNiagaraRecords)
                candidates.pop_back();
        }
    }

    /** Logs activation and renderer readiness without retaining or modifying Niagara state. */
    void ForgottenEngineInfectionDiagnostics::LogPerspectiveNiagaraCandidate(
        std::string_view phase, const VisualCandidate& candidate)
    {
        auto* component = candidate.Description.Niagara;
        if (!component)
            return;
        const char* registered = ::Services::Map::Terrain::Capture::PrivateWorldNative::
            IsComponentRegistered(component) ? "1" : "0";
        const char* ready = ::Services::Map::Terrain::Capture::PrivateWorldNative::
            IsComponentReady(component) ? "1" : "0";
        std::ostringstream record;
        record << "[InfectionPerspective] world=private niagara_phase=" << phase
            << " key=" << candidate.SourcePackage << '|' << candidate.ActorName << '|'
            << candidate.ComponentName << " location="
            << VectorText(candidate.Scene->K2_GetComponentLocation())
            << " bounds_center=" << VectorText(SDK::FVector(candidate.Center[0], candidate.Center[1], candidate.Center[2]))
            << " bounds_extent=" << VectorText(SDK::FVector(candidate.Extent[0], candidate.Extent[1], candidate.Extent[2]))
            << " visible=" << candidate.Scene->IsVisible() << " active=" << component->IsActive()
            << " auto_activate=" << component->bAutoActivate << " registered=" << registered
            << " renderer_ready=" << ready << " paused=" << component->IsPaused()
            << " asset=" << candidate.Description.Asset << " simulation="
            << ::Services::Map::Terrain::Capture::PrivateWorldNiagara::GetDiagnosticSimulationClass(
                component->GetAsset());
        WriteDiagnostic(record.str());
    }

    /** Checks gameplay location at one-second intervals and waits for dynamically identified resident cells. */
    void ForgottenEngineInfectionDiagnostics::ObserveGameplayTick(
        SDK::UWorld* world, std::uint64_t worldGeneration, float deltaSeconds)
    {
        if (_gameplayWorldGeneration != worldGeneration)
        {
            _gameplayWorldGeneration = worldGeneration;
            _gameplayStateReported = false;
            _gameplayAdmissionReported = false;
            _gameplayPollElapsedSeconds = kGameplayPollIntervalSeconds;
            _gameplayCellProbeElapsedSeconds = kGameplayCellProbeIntervalSeconds;
        }
        if (_gameplayStateReported)
            return;
        if (std::isfinite(deltaSeconds) && deltaSeconds > 0.0f)
        {
            _gameplayPollElapsedSeconds += deltaSeconds;
            _gameplayCellProbeElapsedSeconds += deltaSeconds;
        }
        if (_gameplayPollElapsedSeconds < kGameplayPollIntervalSeconds)
            return;
        _gameplayPollElapsedSeconds = 0.0f;

        try
        {
            SDK::FVector playerLocation{};
            if (!IsPlayerWithinArea(world, playerLocation))
                return;
            if (_gameplayCellProbeElapsedSeconds < kGameplayCellProbeIntervalSeconds)
                return;
            _gameplayCellProbeElapsedSeconds = 0.0f;
            std::vector<GameplaySourceCell> residentCells;
            const bool cellsResident = FindResidentGameplayCells(world, residentCells);
            if (!_gameplayAdmissionReported)
            {
                LogGameplayAdmission(world, playerLocation, cellsResident);
                _gameplayAdmissionReported = true;
            }
            if (cellsResident)
                _gameplayStateReported = LogGameplayWorldState(world, residentCells);
        }
        catch (...)
        {
            try
            {
                MiniMap::Services::LogMessage(MiniMap::Services::Level::Info,
                    "[InfectionState] world=gameplay observation_skipped=1 reason=diagnostic_exception census_complete=0");
            }
            catch (...)
            {
            }
        }
    }

    /** Captures private state only when the current boundary still borrows its world and cell list. */
    void ForgottenEngineInfectionDiagnostics::ObservePrivateAtLevelOne(
        const ::Services::Map::Terrain::Capture::DevelopmentWorldObservation& observation)
    {
        if (observation.PrivateWorld && observation.RequiredCells)
            LogWorldState("private", observation.PrivateWorld, *observation.RequiredCells, true);
        _privateStateReported = true;
    }

    /** Writes one bounded copied line without allowing logger failure into capture progression. */
    void ForgottenEngineInfectionDiagnostics::WriteDiagnostic(const std::string& line)
    {
        MiniMap::Services::LogMessage(MiniMap::Services::Level::Info, line);
    }

    /** Returns a UObject's short stable name, or an explicit null marker. */
    std::string ForgottenEngineInfectionDiagnostics::ObjectName(const SDK::UObject* object)
    {
        return object ? object->GetName() : std::string("None");
    }

    /** Resolves a stable material asset parent without emitting generated MID outer names. */
    std::string ForgottenEngineInfectionDiagnostics::MaterialReferenceName(const SDK::UMaterialInterface* material)
    {
        if (!material)
            return "None";
        if (material->IsA(SDK::UMaterialInstance::StaticClass()))
        {
            const auto* instance = static_cast<const SDK::UMaterialInstance*>(material);
            return instance->Parent ? instance->Parent->GetFullName() : ObjectName(instance->Class);
        }
        return material->GetFullName();
    }

    /** Formats a world-space vector using fixed precision for direct gameplay/private comparison. */
    std::string ForgottenEngineInfectionDiagnostics::VectorText(const SDK::FVector& value)
    {
        std::ostringstream stream;
        stream << std::fixed << std::setprecision(6);
        stream << value.X << ',' << value.Y << ',' << value.Z;
        return stream.str();
    }

    /** Checks player zero against the diagnostic-only volume and copies its current location. */
    bool ForgottenEngineInfectionDiagnostics::IsPlayerWithinArea(
        const SDK::UWorld* world, SDK::FVector& playerLocation)
    {
        if (!world)
            return false;
        auto* player = SDK::UGameplayStatics::GetPlayerCharacter(world, 0);
        if (!player)
            return false;
        playerLocation = player->K2_GetActorLocation();
        return std::abs(playerLocation.X - kDiagnosticX) <= kAdmissionHalfWidthX &&
            std::abs(playerLocation.Y - kDiagnosticY) <= kAdmissionHalfWidthY &&
            playerLocation.Z >= kAdmissionMinimumZ && playerLocation.Z <= kAdmissionMaximumZ;
    }

    /** Resolves resident gameplay source cells without hard-coded package identities. */
    bool ForgottenEngineInfectionDiagnostics::FindResidentGameplayCells(SDK::UWorld* world,
        std::vector<GameplaySourceCell>& residentCells)
    {
        residentCells.clear();
        if (!world)
            return false;
        for (auto* level : world->Levels)
        {
            std::string sourcePackage;
            if (!ResolveGameplaySourceCell(level, sourcePackage))
                continue;
            if (!HasRelevantInfectionVisual(level))
                continue;
            residentCells.push_back({level, std::move(sourcePackage)});
        }
        return !residentCells.empty();
    }

    /** Finds a loaded infection candidate whose component bounds overlap the requested region. */
    bool ForgottenEngineInfectionDiagnostics::HasRelevantInfectionVisual(SDK::ULevel* level)
    {
        if (!level)
            return false;
        for (auto* actor : level->Actors)
        {
            if (!actor)
                continue;
            const auto components = actor->K2_GetComponentsByClass(SDK::UActorComponent::StaticClass());
            for (auto* component : components)
            {
                if (!component || !component->IsA(SDK::USceneComponent::StaticClass()))
                    continue;
                auto* scene = static_cast<SDK::USceneComponent*>(component);
                SDK::FVector center{};
                SDK::FVector extent{};
                float radius = 0.0f;
                SDK::UKismetSystemLibrary::GetComponentBounds(scene, &center, &extent, &radius);
                if (!IntersectsDiagnosticVolume(center, extent))
                    continue;
                const auto description = DescribeComponent(actor, component);
                const bool infectionCandidate = ContainsIgnoreCase(ObjectName(actor), "infection") ||
                    ContainsIgnoreCase(description.ActorClass, "infection") ||
                    ContainsIgnoreCase(description.ComponentClass, "infection") ||
                    ContainsIgnoreCase(description.Asset, "infection");
                const bool infectionMaterial = HasInfectionMaterial(description.Mesh);
                const bool visualType = description.Mesh || description.Decal ||
                    description.Niagara || description.Light;
                const bool collision = !description.Decal && !description.Niagara &&
                    !description.Light && (ContainsIgnoreCase(description.Asset, "collision") ||
                    ContainsIgnoreCase(ObjectName(component), "collision"));
                const bool arrow = ContainsIgnoreCase(ObjectName(component), "arrow") ||
                    ContainsIgnoreCase(description.ComponentClass, "arrow");
                if (visualType && !collision && !arrow &&
                    (infectionCandidate || infectionMaterial))
                    return true;
            }
        }
        return false;
    }

    /** Copies a gameplay cell's original package identity from its level/world outer chain. */
    bool ForgottenEngineInfectionDiagnostics::ResolveGameplaySourceCell(
        const SDK::ULevel* level, std::string& sourcePackage)
    {
        if (!level || !level->Outer || !level->Outer->IsA(SDK::UWorld::StaticClass()))
            return false;
        const auto* cellWorld = static_cast<const SDK::UWorld*>(level->Outer);
        if (!cellWorld->Outer || cellWorld->Outer->Name.ComparisonIndex <= 0)
            return false;
        sourcePackage = cellWorld->Outer->Name.ToString();
        return !sourcePackage.empty();
    }

    /** Logs one bounded admission record after player zero enters the diagnostic volume. */
    void ForgottenEngineInfectionDiagnostics::LogGameplayAdmission(SDK::UWorld* world,
        const SDK::FVector& playerLocation, bool relevantCellsResident)
    {
        std::ostringstream record;
        record << "[InfectionState] world=gameplay boundary=existing_gameplay_tick gameplay_world_available="
            << (world != nullptr) << " player_available=1 player_location=" << VectorText(playerLocation)
            << " volume_admitted=1 relevant_cells_resident=" << relevantCellsResident
            << " observation_skipped_reason="
            << (relevantCellsResident ? "none" : "relevant_source_cell_not_resident");
        WriteDiagnostic(record.str());
    }

    /** Logs bounded state for each dynamically selected resident gameplay source cell. */
    bool ForgottenEngineInfectionDiagnostics::LogGameplayWorldState(SDK::UWorld* world,
        const std::vector<GameplaySourceCell>& residentCells)
    {
        if (!world || residentCells.empty())
            return false;
        try
        {
            std::size_t emittedRecords = 0;
            CensusCounters counters;
            std::vector<VisualCandidate> candidates;
            std::vector<VisualCandidate> infectionSamples;
            for (const auto& cell : residentCells)
            {
                if (!cell.Level)
                    continue;
                std::ostringstream cellRecord;
                cellRecord << "[InfectionState] world=gameplay cell=" << cell.SourcePackage
                    << " loaded=1 actors=" << cell.Level->Actors.Num()
                    << " readiness=resident_gameplay_level";
                WriteDiagnostic(cellRecord.str());
                LogCellActors("gameplay", cell.Level, cell.SourcePackage, counters, false,
                    candidates, infectionSamples);
            }
            LogCandidateSamples("gameplay", infectionSamples, counters);
            EmitSelectedCandidates("gameplay", candidates, emittedRecords, counters, false);
            LogCensusSummary("gameplay", false, residentCells.size(), residentCells.size(),
                emittedRecords, counters);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    /** Copies only matching source-cell names; private package suffixes never enter record identities. */
    bool ForgottenEngineInfectionDiagnostics::ResolveSourceCell(const SDK::ULevel* level,
        const std::vector<::Services::Map::Terrain::Capture::RequiredStreamingCell>& requiredCells,
        bool privateWorld,
        std::string& sourcePackage)
    {
        if (!level || !level->Outer || !level->Outer->IsA(SDK::UWorld::StaticClass()))
            return false;
        const auto* cellWorld = static_cast<const SDK::UWorld*>(level->Outer);
        if (!cellWorld->Outer)
            return false;
        for (const auto& cell : requiredCells)
        {
            const auto identity = privateWorld ? cell.PrivatePackage : cell.SourcePackage;
            if (cellWorld->Outer->Name == SDK::FName(identity.ComparisonIndex, identity.Number))
            {
                sourcePackage = SDK::FName(cell.SourcePackage.ComparisonIndex,
                    cell.SourcePackage.Number).ToString();
                return true;
            }
        }
        return false;
    }

    /** Restricts traversal to loaded levels that match the capture's existing dynamic cell inventory. */
    void ForgottenEngineInfectionDiagnostics::LogWorldState(std::string_view worldLabel, SDK::UWorld* world,
        const std::vector<::Services::Map::Terrain::Capture::RequiredStreamingCell>& requiredCells,
        bool privateWorld)
    {
        if (!world)
            return;
        try
        {
            std::size_t emittedRecords = 0;
            std::size_t matchedCells = 0;
            CensusCounters counters;
            std::vector<VisualCandidate> candidates;
            std::vector<VisualCandidate> infectionSamples;
            for (auto* level : world->Levels)
            {
                std::string sourcePackage;
                if (!ResolveSourceCell(level, requiredCells, privateWorld, sourcePackage))
                    continue;
                ++matchedCells;
                std::ostringstream cellRecord;
                const char* readiness = privateWorld
                    ? (::Services::Map::Terrain::Capture::PrivateWorldNative::IsLevelReady(level)
                        ? "ready" : "not_ready")
                    : "not_exposed_by_sdk";
                cellRecord << "[InfectionState] world=" << worldLabel << " cell=" << sourcePackage
                    << " loaded=1 actors=" << level->Actors.Num()
                    << " readiness=" << readiness;
                WriteDiagnostic(cellRecord.str());
                LogCellActors(worldLabel, level, sourcePackage, counters, privateWorld,
                    candidates, infectionSamples);
            }
            LogCandidateSamples(worldLabel, infectionSamples, counters);
            EmitSelectedCandidates(worldLabel, candidates, emittedRecords, counters, privateWorld);
            LogCensusSummary(worldLabel, privateWorld, requiredCells.size(), matchedCells,
                emittedRecords, counters);
        }
        catch (...)
        {
            MiniMap::Services::LogMessage(MiniMap::Services::Level::Info,
                "[InfectionState] census_failed=1 capture_state_unchanged=1");
        }
    }

    /** Emits one copied census summary without retaining the observed world or level. */
    void ForgottenEngineInfectionDiagnostics::LogCensusSummary(std::string_view worldLabel,
        bool privateWorld, std::size_t requiredCells, std::size_t matchedCells,
        std::size_t emittedRecords, CensusCounters& counters)
    {
        std::sort(counters.CellSummaries.begin(), counters.CellSummaries.end(),
            [](const CellSelectionSummary& left, const CellSelectionSummary& right)
            {
                return left.SourcePackage < right.SourcePackage;
            });
        for (const auto& cell : counters.CellSummaries)
        {
            std::ostringstream cellSummary;
            cellSummary << "[InfectionState] world=" << worldLabel << " cell_summary=" << cell.SourcePackage
                << " infection_visuals=" << cell.InfectionVisuals << " decals=" << cell.Decals
                << " niagara=" << cell.NiagaraSystems << " local_lights=" << cell.LocalLights
                << " excluded_collision=" << cell.ExcludedCollision
                << " excluded_root_or_arrow=" << cell.ExcludedRootOrArrow;
            WriteDiagnostic(cellSummary.str());
        }
        const std::size_t missingRequiredCells = matchedCells < requiredCells
            ? requiredCells - matchedCells : 0;
        std::ostringstream summary;
        summary << "[InfectionState] world=" << worldLabel << " private=" << privateWorld
            << " required_cells=" << requiredCells << " matched_cells=" << matchedCells
            << " actors_visited=" << counters.ActorsVisited
            << " actors_bounds_intersecting=" << counters.ActorsBoundsIntersecting
            << " components_returned=" << counters.ComponentsReturned
            << " sdk_components_returned=" << counters.SdkComponentsReturned
            << " native_components_returned=" << counters.NativeComponentsReturned
            << " components_passing_scene_class=" << counters.ComponentsPassingSceneClass
            << " components_intersecting=" << counters.ComponentsIntersecting
            << " components_bounds_intersecting=" << counters.ComponentsBoundsIntersecting
            << " components_attenuation_sphere_intersecting=" << counters.ComponentsInfluenceIntersecting
            << " components_passing_visual_filter=" << counters.ComponentsPassingVisualFilter
            << " candidate_samples=" << counters.CandidateSamples
            << " infection_visuals=" << counters.InfectionVisuals
            << " decals=" << counters.Decals << " niagara=" << counters.NiagaraSystems
            << " local_lights=" << counters.LocalLights
            << " excluded_collision=" << counters.ExcludedCollision
            << " excluded_root_or_arrow=" << counters.ExcludedRootOrArrow
            << " records=" << emittedRecords << " record_cap=" << kMaximumRecords
            << " records_complete=" << !counters.RecordsTruncated
            << " records_truncated=" << counters.RecordsTruncated
            << " required_cells_not_loaded=" << missingRequiredCells;
        WriteDiagnostic(summary.str());
    }

    /** Counts actor bounds independently and checks every enumerated scene component's own bounds. */
    void ForgottenEngineInfectionDiagnostics::LogCellActors(std::string_view worldLabel, SDK::ULevel* level,
        std::string_view sourcePackage, CensusCounters& counters, bool privateWorld,
        std::vector<VisualCandidate>& candidates, std::vector<VisualCandidate>& infectionSamples)
    {
        counters.CellSummaries.push_back({std::string(sourcePackage)});
        auto& cellSummary = counters.CellSummaries.back();
        for (auto* actor : level->Actors)
        {
            if (!actor)
                continue;
            ++counters.ActorsVisited;
            SDK::FVector actorCenter{};
            SDK::FVector actorExtent{};
            actor->GetActorBounds(false, &actorCenter, &actorExtent, false);
            const bool actorBoundsIntersect = IntersectsDiagnosticVolume(actorCenter, actorExtent);
            if (actorBoundsIntersect)
                ++counters.ActorsBoundsIntersecting;
            auto sdkComponents = actor->K2_GetComponentsByClass(SDK::UActorComponent::StaticClass());
            counters.SdkComponentsReturned += static_cast<std::size_t>(sdkComponents.Num());
            std::vector<SDK::UActorComponent*> components;
            if (!privateWorld)
            {
                for (auto* sdkComponent : sdkComponents)
                {
                    if (sdkComponent)
                        components.push_back(sdkComponent);
                }
            }
            else
            {
                components = ::Services::Map::Terrain::Capture::PrivateWorldNative::
                    GetActorComponentsForDiagnostics(actor);
                counters.NativeComponentsReturned += components.size();
            }
            counters.ComponentsReturned += components.size();
            for (auto* component : components)
            {
                if (!component)
                    continue;
                if (!component->IsA(SDK::USceneComponent::StaticClass()))
                    continue;
                ++counters.ComponentsPassingSceneClass;
                SelectComponent(sourcePackage, actor, component, actorCenter, actorExtent,
                    counters, cellSummary, candidates, infectionSamples);
            }
        }
    }

    /** Collects target-overlapping visuals while retaining only synchronous borrowed object references. */
    void ForgottenEngineInfectionDiagnostics::SelectComponent(std::string_view sourcePackage,
        SDK::AActor* actor, SDK::UActorComponent* component,
        const SDK::FVector& actorBoundsCenter, const SDK::FVector& actorBoundsExtent,
        CensusCounters& counters, CellSelectionSummary& cellSummary,
        std::vector<VisualCandidate>& candidates, std::vector<VisualCandidate>& infectionSamples)
    {
        auto* scene = static_cast<SDK::USceneComponent*>(component);
        SDK::FVector center{};
        SDK::FVector extent{};
        float radius = 0.0f;
        SDK::UKismetSystemLibrary::GetComponentBounds(scene, &center, &extent, &radius);
        ComponentDescription description = DescribeComponent(actor, component);
        const std::string actorName = actor->GetName();
        const std::string componentName = component->GetName();
        const bool infectionCandidate = ContainsIgnoreCase(actorName, "infection") ||
            ContainsIgnoreCase(description.ActorClass, "infection") ||
            ContainsIgnoreCase(description.ComponentClass, "infection") ||
            ContainsIgnoreCase(description.Asset, "infection");
        if (infectionCandidate)
        {
            VisualCandidate sample = MakeVisualCandidate(sourcePackage, actor, component, scene,
                actorName, componentName, center, extent, actorBoundsCenter, actorBoundsExtent,
                description, 0);
            if (infectionSamples.size() < kMaximumCandidateSamples ||
                IsCandidateSampleBefore(sample, infectionSamples.back()))
            {
                const auto position = std::lower_bound(infectionSamples.begin(), infectionSamples.end(),
                    sample, [](const VisualCandidate& left, const VisualCandidate& right)
                    {
                        return ForgottenEngineInfectionDiagnostics::IsCandidateSampleBefore(left, right);
                    });
                infectionSamples.insert(position, std::move(sample));
                if (infectionSamples.size() > kMaximumCandidateSamples)
                    infectionSamples.pop_back();
            }
        }
        const bool boundsIntersect = IntersectsDiagnosticVolume(center, extent);
        const bool lightInfluenceIntersect = description.LocalLight &&
            LightInfluenceIntersectsDiagnosticVolume(description.LocalLight);
        if (!boundsIntersect && !lightInfluenceIntersect)
            return;
        ++counters.ComponentsIntersecting;
        if (boundsIntersect)
            ++counters.ComponentsBoundsIntersecting;
        if (lightInfluenceIntersect)
            ++counters.ComponentsInfluenceIntersecting;
        std::uint8_t priority = 0;
        if (!TrySelectVisualCategory(actor, scene, actorName, componentName, description,
            counters, cellSummary, priority))
            return;
        candidates.push_back(MakeVisualCandidate(sourcePackage, actor, component, scene,
            actorName, componentName, center, extent, actorBoundsCenter, actorBoundsExtent,
            description, priority));
    }

    /** Rejects nonvisual content before counting candidates and assigning category priority. */
    bool ForgottenEngineInfectionDiagnostics::TrySelectVisualCategory(SDK::AActor* actor,
        SDK::USceneComponent* scene, std::string_view actorName,
        std::string_view componentName,
        ComponentDescription& description, CensusCounters& counters,
        CellSelectionSummary& cellSummary, std::uint8_t& priority)
    {
        description.InfectionMaterial = HasInfectionMaterial(description.Mesh);
        const bool hasVisualType = description.Decal || description.Niagara || description.Light;
        const bool infectionNamed = ContainsIgnoreCase(actorName, "infection") ||
            ContainsIgnoreCase(description.ActorClass, "infection") ||
            ContainsIgnoreCase(description.ComponentClass, "infection") ||
            ContainsIgnoreCase(description.Asset, "infection");
        const bool infectionVisual = (infectionNamed || description.InfectionMaterial) &&
            (description.Mesh || hasVisualType);
        const bool nonVisualRoot = actor->RootComponent == scene && !description.Mesh && !hasVisualType;
        const bool arrow = ContainsIgnoreCase(description.ComponentClass, "arrow") ||
            ContainsIgnoreCase(componentName, "arrow");
        const bool collisionShape = ContainsIgnoreCase(description.ComponentClass, "boxcomponent") ||
            ContainsIgnoreCase(description.ComponentClass, "spherecomponent") ||
            ContainsIgnoreCase(description.ComponentClass, "capsulecomponent") ||
            ContainsIgnoreCase(description.ComponentClass, "shapecomponent");
        const bool collision = !hasVisualType && (ContainsIgnoreCase(description.Asset, "collision") ||
            ContainsIgnoreCase(description.ComponentClass, "collision") ||
            ContainsIgnoreCase(componentName, "collision") || collisionShape);
        if (nonVisualRoot || arrow)
        {
            ++counters.ExcludedRootOrArrow;
            ++cellSummary.ExcludedRootOrArrow;
            return false;
        }
        if (collision)
        {
            ++counters.ExcludedCollision;
            ++cellSummary.ExcludedCollision;
            return false;
        }
        if (!infectionVisual && !hasVisualType)
            return false;
        priority = static_cast<std::uint8_t>(infectionVisual ? 0 :
            description.Decal ? 1 : description.Niagara ? 2 : 3);
        ++counters.ComponentsPassingVisualFilter;
        AddVisualCategoryCounts(infectionVisual, description, counters, cellSummary);
        return true;
    }

    /** Copies a stable candidate key and spatial score for this synchronous observation only. */
    ForgottenEngineInfectionDiagnostics::VisualCandidate
        ForgottenEngineInfectionDiagnostics::MakeVisualCandidate(std::string_view sourcePackage,
            SDK::AActor* actor, SDK::UActorComponent* component, SDK::USceneComponent* scene,
            const std::string& actorName, const std::string& componentName,
            const SDK::FVector& center, const SDK::FVector& extent,
            const SDK::FVector& actorBoundsCenter, const SDK::FVector& actorBoundsExtent,
            const ComponentDescription& description, std::uint8_t priority)
    {
        VisualCandidate candidate;
        candidate.Actor = actor;
        candidate.Component = component;
        candidate.Scene = scene;
        candidate.SourcePackage = std::string(sourcePackage);
        candidate.ActorName = actorName;
        candidate.ComponentName = componentName;
        candidate.Center = {center.X, center.Y, center.Z};
        candidate.Extent = {extent.X, extent.Y, extent.Z};
        candidate.ActorBoundsCenter = {actorBoundsCenter.X, actorBoundsCenter.Y, actorBoundsCenter.Z};
        candidate.ActorBoundsExtent = {actorBoundsExtent.X, actorBoundsExtent.Y, actorBoundsExtent.Z};
        candidate.Description = description;
        candidate.DistanceSquared = description.LocalLight
            ? DistanceToLightInfluenceSquared(description.LocalLight)
            : DistanceToDiagnosticVolumeSquared(center, extent);
        const SDK::FVector rankingCenter = description.LocalLight
            ? description.LocalLight->K2_GetComponentLocation() : center;
        const double centerDeltaX = rankingCenter.X - kDiagnosticX;
        const double centerDeltaY = rankingCenter.Y - kDiagnosticY;
        const double centerDeltaZ = rankingCenter.Z - kDiagnosticZ;
        candidate.CenterDistanceSquared = centerDeltaX * centerDeltaX + centerDeltaY * centerDeltaY +
            centerDeltaZ * centerDeltaZ;
        candidate.Priority = priority;
        return candidate;
    }

    /** Counts visual families per cell and across the full census independently of the record cap. */
    void ForgottenEngineInfectionDiagnostics::AddVisualCategoryCounts(bool infectionVisual,
        const ComponentDescription& description, CensusCounters& counters,
        CellSelectionSummary& cellSummary)
    {
        if (infectionVisual)
        {
            ++counters.InfectionVisuals;
            ++cellSummary.InfectionVisuals;
        }
        if (description.Decal)
        {
            ++counters.Decals;
            ++cellSummary.Decals;
        }
        if (description.Niagara)
        {
            ++counters.NiagaraSystems;
            ++cellSummary.NiagaraSystems;
        }
        if (description.Light)
        {
            ++counters.LocalLights;
            ++cellSummary.LocalLights;
        }
    }

    /** Emits up to eight nearest named candidates after every eligible cell has been scanned. */
    void ForgottenEngineInfectionDiagnostics::LogCandidateSamples(std::string_view worldLabel,
        std::vector<VisualCandidate>& infectionSamples, CensusCounters& counters)
    {
        std::sort(infectionSamples.begin(), infectionSamples.end(),
            [](const VisualCandidate& left, const VisualCandidate& right)
            {
                return ForgottenEngineInfectionDiagnostics::IsCandidateSampleBefore(left, right);
            });
        const std::size_t sampleCount = infectionSamples.size();
        counters.CandidateSamples = sampleCount;
        for (std::size_t index = 0; index < sampleCount; ++index)
        {
            const auto& candidate = infectionSamples[index];
            std::ostringstream record;
            record << "[InfectionState] world=" << worldLabel << " candidate_sample=" << index + 1
                << " source_cell=" << candidate.SourcePackage << " actor=" << candidate.ActorName
                << " component=" << candidate.ComponentName << " asset=" << candidate.Description.Asset
                << " actor_location=" << VectorText(candidate.Actor->K2_GetActorLocation())
                << " location=" << VectorText(candidate.Scene->K2_GetComponentLocation())
                << " actor_bounds_center=" << VectorText(SDK::FVector(candidate.ActorBoundsCenter[0],
                    candidate.ActorBoundsCenter[1], candidate.ActorBoundsCenter[2]))
                << " actor_bounds_extent=" << VectorText(SDK::FVector(candidate.ActorBoundsExtent[0],
                    candidate.ActorBoundsExtent[1], candidate.ActorBoundsExtent[2]))
                << " component_bounds_center=" << VectorText(SDK::FVector(candidate.Center[0],
                    candidate.Center[1], candidate.Center[2]))
                << " component_bounds_extent=" << VectorText(SDK::FVector(candidate.Extent[0],
                    candidate.Extent[1], candidate.Extent[2]));
            WriteDiagnostic(record.str());
        }
    }

    /** Sorts bounded pre-filter candidate samples by nearest bounds and stable source identity. */
    bool ForgottenEngineInfectionDiagnostics::IsCandidateSampleBefore(
        const VisualCandidate& left, const VisualCandidate& right)
    {
        if (left.DistanceSquared != right.DistanceSquared)
            return left.DistanceSquared < right.DistanceSquared;
        if (left.CenterDistanceSquared != right.CenterDistanceSquared)
            return left.CenterDistanceSquared < right.CenterDistanceSquared;
        if (left.SourcePackage != right.SourcePackage)
            return left.SourcePackage < right.SourcePackage;
        if (left.ActorName != right.ActorName)
            return left.ActorName < right.ActorName;
        return left.ComponentName < right.ComponentName;
    }

    /** Emits selected candidates in stable relevance and distance order under one shared record cap. */
    void ForgottenEngineInfectionDiagnostics::EmitSelectedCandidates(std::string_view worldLabel,
        std::vector<VisualCandidate>& candidates, std::size_t& emittedRecords,
        CensusCounters& counters, bool privateWorld)
    {
        std::sort(candidates.begin(), candidates.end(),
            [](const VisualCandidate& left, const VisualCandidate& right)
            {
                if (left.Priority != right.Priority)
                    return left.Priority < right.Priority;
                if (left.DistanceSquared != right.DistanceSquared)
                    return left.DistanceSquared < right.DistanceSquared;
                if (left.CenterDistanceSquared != right.CenterDistanceSquared)
                    return left.CenterDistanceSquared < right.CenterDistanceSquared;
                if (left.SourcePackage != right.SourcePackage)
                    return left.SourcePackage < right.SourcePackage;
                if (left.ActorName != right.ActorName)
                    return left.ActorName < right.ActorName;
                return left.ComponentName < right.ComponentName;
            });
        for (const auto& candidate : candidates)
        {
            if (emittedRecords >= kMaximumRecords)
            {
                counters.RecordsTruncated = true;
                break;
            }
            const std::string identity = candidate.SourcePackage + "|" + candidate.ActorName +
                "|" + candidate.ComponentName;
            LogSelectedComponent(worldLabel, identity, candidate.Actor, candidate.Scene,
                candidate.Component, SDK::FVector(candidate.Center[0], candidate.Center[1], candidate.Center[2]),
                SDK::FVector(candidate.Extent[0], candidate.Extent[1], candidate.Extent[2]),
                candidate.Description, emittedRecords, counters, privateWorld);
        }
    }

    /** Resolves copied type, asset and material identities for one currently borrowed component. */
    ForgottenEngineInfectionDiagnostics::ComponentDescription
        ForgottenEngineInfectionDiagnostics::DescribeComponent(SDK::AActor* actor,
            SDK::UActorComponent* component)
    {
        ComponentDescription description;
        description.StaticMesh = component->IsA(SDK::UStaticMeshComponent::StaticClass())
            ? static_cast<SDK::UStaticMeshComponent*>(component) : nullptr;
        description.Mesh = component->IsA(SDK::UMeshComponent::StaticClass())
            ? static_cast<SDK::UMeshComponent*>(component) : nullptr;
        description.Decal = component->IsA(SDK::UDecalComponent::StaticClass())
            ? static_cast<SDK::UDecalComponent*>(component) : nullptr;
        description.Niagara = component->IsA(SDK::UNiagaraComponent::StaticClass())
            ? static_cast<SDK::UNiagaraComponent*>(component) : nullptr;
        description.Light = component->IsA(SDK::ULightComponent::StaticClass())
            ? static_cast<SDK::ULightComponent*>(component) : nullptr;
        description.LocalLight = component->IsA(SDK::ULocalLightComponent::StaticClass())
            ? static_cast<SDK::ULocalLightComponent*>(component) : nullptr;
        description.ActorClass = ObjectName(actor->Class);
        description.ComponentClass = ObjectName(component->Class);
        description.Asset = description.StaticMesh && description.StaticMesh->StaticMesh
            ? description.StaticMesh->StaticMesh->GetFullName()
            : description.Niagara && description.Niagara->GetAsset()
                ? description.Niagara->GetAsset()->GetFullName() : std::string("None");
        return description;
    }

    /** Searches only an intersecting mesh's material slots for infection-related authored names. */
    bool ForgottenEngineInfectionDiagnostics::HasInfectionMaterial(SDK::UMeshComponent* mesh)
    {
        if (!mesh)
            return false;
        for (std::int32_t index = 0; index < mesh->GetNumMaterials(); ++index)
        {
            auto* material = mesh->GetMaterial(index);
            if (ContainsIgnoreCase(MaterialReferenceName(material), "infection"))
                return true;
        }
        return false;
    }

    /** Emits selected state and secondary records without retaining any scene objects. */
    void ForgottenEngineInfectionDiagnostics::LogSelectedComponent(std::string_view worldLabel,
        std::string_view identity, SDK::AActor* actor, SDK::USceneComponent* scene,
        SDK::UActorComponent* component, const SDK::FVector& center, const SDK::FVector& extent,
        const ComponentDescription& description, std::size_t& emittedRecords,
        CensusCounters& counters, bool privateWorld)
    {
        LogComponentState(worldLabel, identity, description.ActorClass, description.ComponentClass,
            actor, scene, component, center, extent, emittedRecords, counters, privateWorld);
        LogVisualProperties(worldLabel, identity, description.StaticMesh, description.Decal,
            description.Niagara, description.Light, description.Asset, emittedRecords, counters);
        if (component->IsA(SDK::UInstancedStaticMeshComponent::StaticClass()))
        {
            LogInstancedMeshTransforms(worldLabel, identity,
                static_cast<SDK::UInstancedStaticMeshComponent*>(component), emittedRecords, counters);
        }
        if (description.Mesh)
            LogMeshMaterials(worldLabel, identity, description.Mesh, emittedRecords, counters);
    }

    /** Records world state separately from authored visual properties for easy side-by-side comparison. */
    void ForgottenEngineInfectionDiagnostics::LogComponentState(std::string_view worldLabel,
        std::string_view identity, std::string_view actorClass, std::string_view componentClass,
        SDK::AActor* actor, SDK::USceneComponent* scene, SDK::UActorComponent* component,
        const SDK::FVector& center, const SDK::FVector& extent,
        std::size_t& emittedRecords, CensusCounters& counters, bool privateWorld)
    {
        if (emittedRecords >= kMaximumRecords)
        {
            counters.RecordsTruncated = true;
            return;
        }
        const auto actorRotation = actor->K2_GetActorRotation();
        const auto rotation = scene->K2_GetComponentRotation();
        auto* actorRoot = actor->RootComponent;
        const char* registered = privateWorld
            ? (::Services::Map::Terrain::Capture::PrivateWorldNative::IsComponentRegistered(component)
                ? "1" : "0")
            : "not_exposed_by_sdk";
        const char* renderReady = privateWorld
            ? (::Services::Map::Terrain::Capture::PrivateWorldNative::IsComponentReady(component)
                ? "1" : "0")
            : "not_exposed_by_sdk";
        std::ostringstream record;
        record << "[InfectionState] world=" << worldLabel << " key=" << identity
            << " actor_class=" << actorClass << " component_class=" << componentClass
            << " actor_location=" << VectorText(actor->K2_GetActorLocation())
            << " actor_rotation=" << actorRotation.Pitch << ',' << actorRotation.Yaw << ',' << actorRotation.Roll
            << " actor_scale=" << VectorText(actor->GetActorScale3D())
            << " actor_root=" << ObjectName(actorRoot)
            << " actor_root_location=" << (actorRoot
                ? VectorText(actorRoot->K2_GetComponentLocation()) : std::string("unavailable"))
            << " location=" << VectorText(scene->K2_GetComponentLocation())
            << " rotation=" << rotation.Pitch << ',' << rotation.Yaw << ',' << rotation.Roll
            << " scale=" << VectorText(scene->K2_GetComponentScale())
            << " bounds_center=" << VectorText(center) << " bounds_extent=" << VectorText(extent)
            << " visible=" << scene->IsVisible() << " active=" << component->IsActive()
            << " auto_activate=" << component->bAutoActivate
            << " registered=" << registered << " render_ready=" << renderReady;
        WriteDiagnostic(record.str());
        ++emittedRecords;
    }

    /** Adds mesh, projected decal, Niagara readiness and local-light values to the stable component key. */
    void ForgottenEngineInfectionDiagnostics::LogVisualProperties(std::string_view worldLabel,
        std::string_view identity,
        SDK::UStaticMeshComponent* staticMesh, SDK::UDecalComponent* decal,
        SDK::UNiagaraComponent* niagara, SDK::ULightComponent* light,
        std::string_view staticMeshAsset, std::size_t& emittedRecords,
        CensusCounters& counters)
    {
        if (emittedRecords >= kMaximumRecords)
        {
            counters.RecordsTruncated = true;
            return;
        }
        std::ostringstream record;
        record << "[InfectionState] world=" << worldLabel << " properties_key=" << identity;
        if (staticMesh)
            record << " static_mesh=" << staticMeshAsset;
        if (decal)
            record << " decal_material=" << MaterialReferenceName(decal->GetDecalMaterial())
                << " decal_size=" << VectorText(decal->DecalSize);
        if (niagara)
            record << " niagara_asset=" << (niagara->GetAsset()
                ? niagara->GetAsset()->GetFullName() : std::string("None"))
                << " niagara_class=" << ::Services::Map::Terrain::Capture::PrivateWorldNiagara::GetDiagnosticSimulationClass(
                    niagara->GetAsset())
                << " niagara_paused=" << niagara->IsPaused();
        if (light)
        {
            const auto color = light->GetLightColor();
            record << " light_rgba=" << color.R << ',' << color.G << ',' << color.B << ',' << color.A
                << " light_intensity=" << light->Intensity;
            if (light->IsA(SDK::ULocalLightComponent::StaticClass()))
            {
                const auto* localLight = static_cast<const SDK::ULocalLightComponent*>(light);
                record << " light_attenuation_radius=" << localLight->AttenuationRadius
                    << " light_attenuation_sphere_overlaps_target="
                    << LightInfluenceIntersectsDiagnosticVolume(localLight);
            }
        }
        WriteDiagnostic(record.str());
        ++emittedRecords;
    }

    /** Reports override/effective slot assets and scalar/vector MID values with strict per-MID limits. */
    void ForgottenEngineInfectionDiagnostics::LogMeshMaterials(std::string_view worldLabel,
        std::string_view identity,
        SDK::UMeshComponent* mesh, std::size_t& emittedRecords, CensusCounters& counters)
    {
        for (std::int32_t index = 0; index < mesh->GetNumMaterials(); ++index)
        {
            if (emittedRecords >= kMaximumRecords)
            {
                counters.RecordsTruncated = true;
                return;
            }
            auto* effective = mesh->GetMaterial(index);
            auto* overrideMaterial = index < mesh->OverrideMaterials.Num() ? mesh->OverrideMaterials[index] : nullptr;
            std::ostringstream record;
            record << "[InfectionState] world=" << worldLabel << " material_key=" << identity << " slot=" << index
                << " override=" << MaterialReferenceName(overrideMaterial)
                << " effective=" << MaterialReferenceName(effective);
            WriteDiagnostic(record.str());
            ++emittedRecords;
            auto* instance = effective && effective->IsA(SDK::UMaterialInstanceDynamic::StaticClass())
                ? static_cast<SDK::UMaterialInstanceDynamic*>(effective) : nullptr;
            if (!instance)
                continue;
            LogDynamicMaterialParameters(worldLabel, identity, index, instance,
                emittedRecords, counters);
        }
    }

    /** Emits up to twelve material parameters while accurately reporting omitted values. */
    void ForgottenEngineInfectionDiagnostics::LogDynamicMaterialParameters(
        std::string_view worldLabel, std::string_view identity, std::int32_t slot,
        SDK::UMaterialInstanceDynamic* instance, std::size_t& emittedRecords,
        CensusCounters& counters)
    {
        std::size_t parameterCount = 0;
        for (const auto& value : instance->ScalarParameterValues)
        {
            if (parameterCount++ >= kMaximumParameterValues)
                break;
            if (emittedRecords >= kMaximumRecords)
            {
                counters.RecordsTruncated = true;
                return;
            }
            std::ostringstream parameter;
            parameter << "[InfectionState] world=" << worldLabel << " mid_key=" << identity
                << " slot=" << slot << " scalar=" << value.ParameterInfo.Name.ToString()
                << ':' << value.ParameterValue;
            WriteDiagnostic(parameter.str());
            ++emittedRecords;
        }
        for (const auto& value : instance->VectorParameterValues)
        {
            if (parameterCount++ >= kMaximumParameterValues)
                break;
            if (emittedRecords >= kMaximumRecords)
            {
                counters.RecordsTruncated = true;
                return;
            }
            const auto color = value.ParameterValue;
            std::ostringstream parameter;
            parameter << "[InfectionState] world=" << worldLabel << " mid_key=" << identity
                << " slot=" << slot << " vector=" << value.ParameterInfo.Name.ToString()
                << ':' << color.R << ',' << color.G << ',' << color.B << ',' << color.A;
            WriteDiagnostic(parameter.str());
            ++emittedRecords;
        }
    }

    /** Captures exact world-space ISM instances intersecting the queried region without changing them. */
    void ForgottenEngineInfectionDiagnostics::LogInstancedMeshTransforms(std::string_view worldLabel,
        std::string_view identity,
        SDK::UInstancedStaticMeshComponent* mesh, std::size_t& emittedRecords,
        CensusCounters& counters)
    {
        const SDK::FBox bounds(
            SDK::FVector(kDiagnosticX - kSelectionHalfWidthX,
                kDiagnosticY - kSelectionHalfWidthY, kMinimumZ),
            SDK::FVector(kDiagnosticX + kSelectionHalfWidthX,
                kDiagnosticY + kSelectionHalfWidthY, kMaximumZ));
        const auto instanceIndices = mesh->GetInstancesOverlappingBox(bounds, true);
        for (const auto instanceIndex : instanceIndices)
        {
            if (emittedRecords >= kMaximumRecords)
            {
                counters.RecordsTruncated = true;
                return;
            }
            SDK::FTransform transform{};
            if (!mesh->GetInstanceTransform(instanceIndex, &transform, true))
                continue;
            std::ostringstream record;
            record << "[InfectionState] world=" << worldLabel << " instance_key=" << identity << " index=" << instanceIndex
                << " location=" << VectorText(transform.Translation)
                << " rotation_quat=" << transform.Rotation.X << ',' << transform.Rotation.Y << ','
                << transform.Rotation.Z << ',' << transform.Rotation.W
                << " scale=" << VectorText(transform.Scale3D);
            WriteDiagnostic(record.str());
            ++emittedRecords;
        }
    }

    /** Applies a 3D overlap test to component bounds without restricting the source actor origin or floor. */
    bool ForgottenEngineInfectionDiagnostics::IntersectsDiagnosticVolume(const SDK::FVector& center,
        const SDK::FVector& extent)
    {
        const double left = center.X - extent.X;
        const double right = center.X + extent.X;
        const double top = center.Y - extent.Y;
        const double bottom = center.Y + extent.Y;
        const double low = center.Z - extent.Z;
        const double high = center.Z + extent.Z;
        return right >= kDiagnosticX - kSelectionHalfWidthX &&
            left <= kDiagnosticX + kSelectionHalfWidthX &&
            bottom >= kDiagnosticY - kSelectionHalfWidthY &&
            top <= kDiagnosticY + kSelectionHalfWidthY &&
            high >= kMinimumZ && low <= kMaximumZ;
    }

    /** Tests whether the verified attenuation sphere of a local light reaches the selection box. */
    bool ForgottenEngineInfectionDiagnostics::LightInfluenceIntersectsDiagnosticVolume(
        const SDK::ULocalLightComponent* light)
    {
        return light && DistanceToLightInfluenceSquared(light) == 0.0;
    }

    /** Ranks a local light by the remaining distance between its attenuation sphere and the target box. */
    double ForgottenEngineInfectionDiagnostics::DistanceToLightInfluenceSquared(
        const SDK::ULocalLightComponent* light)
    {
        if (!light)
            return 0.0;
        const auto location = light->K2_GetComponentLocation();
        const double deltaX = (std::max)(std::abs(location.X - kDiagnosticX) - kSelectionHalfWidthX, 0.0);
        const double deltaY = (std::max)(std::abs(location.Y - kDiagnosticY) - kSelectionHalfWidthY, 0.0);
        const double deltaZ = location.Z < kMinimumZ ? kMinimumZ - location.Z
            : location.Z > kMaximumZ ? location.Z - kMaximumZ : 0.0;
        const double separation = std::sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
        const double distance = (std::max)(separation - light->AttenuationRadius, 0.0);
        return distance * distance;
    }

    /** Measures candidate relevance from its nearest bounds point to the Level 1 probe coordinates. */
    double ForgottenEngineInfectionDiagnostics::DistanceToDiagnosticVolumeSquared(
        const SDK::FVector& center, const SDK::FVector& extent)
    {
        const double deltaX = (std::max)(std::abs(center.X - kDiagnosticX) - extent.X, 0.0);
        const double deltaY = (std::max)(std::abs(center.Y - kDiagnosticY) - extent.Y, 0.0);
        const double deltaZ = (std::max)(std::abs(center.Z - kDiagnosticZ) - extent.Z, 0.0);
        return deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ;
    }

    /** Matches ASCII cooked asset and UObject names without case sensitivity. */
    bool ForgottenEngineInfectionDiagnostics::ContainsIgnoreCase(std::string_view value,
        std::string_view term)
    {
        if (term.empty())
            return true;
        if (value.size() < term.size())
            return false;
        for (std::size_t start = 0; start <= value.size() - term.size(); ++start)
        {
            std::size_t offset = 0;
            while (offset < term.size() &&
                std::tolower(static_cast<unsigned char>(value[start + offset])) ==
                std::tolower(static_cast<unsigned char>(term[offset])))
                ++offset;
            if (offset == term.size())
                return true;
        }
        return false;
    }

}
#endif
