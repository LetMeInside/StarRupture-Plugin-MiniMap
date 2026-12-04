// Performs SDK-only Niagara eligibility inspection and native CPU/GPU simulation progression.
#if defined(MODLOADER_CLIENT_BUILD)
#include "PrivateWorldNiagara.h"
#include "SDK/Niagara_classes.hpp"
#include <chrono>
#include <cmath>
#include <limits>

namespace Services::Map::Terrain::Capture
{
    /** Initializes one candidate pass and classifies all resident components before advancing them. */
    void PrivateWorldNiagara::Begin(std::vector<PrivateWorldNative::NiagaraComponentCandidate> candidates)
    {
        Clear();
        _summary.Discovered = static_cast<std::uint32_t>(candidates.size());
        _preparationStartedNanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        for (const auto& candidate : candidates)
            AddCandidate(candidate);
        if (_cpuSystems.empty() && _gpuSystems.empty())
            FinishPreparationTiming();
    }

    /** Returns the next planned CPU component until the CPU-only pass is exhausted. */
    SDK::UNiagaraComponent* PrivateWorldNiagara::GetNextCpuComponent() noexcept
    {
        if (IsCpuComplete())
            return nullptr;
        return _cpuSystems[_nextCpuSystemIndex].Component;
    }

    /** Submits the planned CPU-only horizon without interpreting the void API as particle success. */
    bool PrivateWorldNiagara::AdvanceNextCpuSystem()
    {
        if (IsCpuComplete())
            return false;
        auto& progress = _cpuSystems[_nextCpuSystemIndex];
        if (!progress.Component->IsActive() || progress.Component->Asset != progress.Asset)
            return false;
        const auto plannedSteps = progress.PlannedSteps;
        const auto tickDeltaSeconds = progress.TickDeltaSeconds;
        ++_nextCpuSystemIndex;
        ++_summary.CpuAdvanceCalls;
        _summary.RequestedCpuSteps += plannedSteps;
        const auto start = std::chrono::steady_clock::now();
        progress.Component->AdvanceSimulation(static_cast<std::int32_t>(plannedSteps), tickDeltaSeconds);
        _summary.AdvancementMilliseconds += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        return true;
    }

    /** Skips a CPU system whose ownership, activation or asset changed after discovery. */
    void PrivateWorldNiagara::SkipNextCpuSystem(bool renderStateReady)
    {
        if (IsCpuComplete())
            return;
        CountSkippedSystem(_cpuSystems[_nextCpuSystemIndex], renderStateReady);
        ++_nextCpuSystemIndex;
    }

    /** Reports whether every eligible CPU-only system was submitted or skipped. */
    bool PrivateWorldNiagara::IsCpuComplete() const noexcept
    {
        return _nextCpuSystemIndex >= _cpuSystems.size();
    }

    /** Starts an aggregate round and resets the cursor across all pending GPU-containing systems. */
    void PrivateWorldNiagara::BeginGpuRound() noexcept
    {
        _nextGpuSystemIndex = 0;
    }

    /** Counts one round containing at least one requested native GPU-containing timestep. */
    void PrivateWorldNiagara::RecordGpuProgressionRound() noexcept
    {
        ++_summary.ProgressionRounds;
    }

    /** Returns the next GPU-containing component that still has planned steps in this round. */
    SDK::UNiagaraComponent* PrivateWorldNiagara::GetNextGpuComponent() noexcept
    {
        while (_nextGpuSystemIndex < _gpuSystems.size() &&
            _gpuSystems[_nextGpuSystemIndex].RemainingSteps == 0)
            ++_nextGpuSystemIndex;
        if (_nextGpuSystemIndex >= _gpuSystems.size())
            return nullptr;
        return _gpuSystems[_nextGpuSystemIndex].Component;
    }

    /** Requests one authored timestep and consumes its plan before entering reentrant native code. */
    bool PrivateWorldNiagara::AdvanceNextGpuSystem()
    {
        auto* component = GetNextGpuComponent();
        if (!component)
            return false;
        auto& progress = _gpuSystems[_nextGpuSystemIndex];
        if (!component->IsActive() || component->Asset != progress.Asset)
            return false;
        const auto target = progress.Target;
        const auto tickDeltaSeconds = progress.TickDeltaSeconds;
        --progress.RemainingSteps;
        ++_nextGpuSystemIndex;
        CountRequestedStep(target);
        const auto start = std::chrono::steady_clock::now();
        component->AdvanceSimulation(1, tickDeltaSeconds);
        _summary.AdvancementMilliseconds += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        return true;
    }

    /** Skips a GPU-containing system that became invalid before this round's native call. */
    void PrivateWorldNiagara::SkipNextGpuSystem(bool renderStateReady)
    {
        if (!GetNextGpuComponent())
            return;
        auto& progress = _gpuSystems[_nextGpuSystemIndex];
        CountSkippedSystem(progress, renderStateReady);
        progress.RemainingSteps = 0;
        ++_nextGpuSystemIndex;
    }

    /** Reports whether any planned GPU-only or mixed timestep remains. */
    bool PrivateWorldNiagara::HasPendingGpuSteps() const noexcept
    {
        for (const auto& progress : _gpuSystems)
        {
            if (progress.RemainingSteps > 0)
                return true;
        }
        return false;
    }

    /** Adds the nonblocking elapsed time from a round view submission to its RHI ordering acknowledgement. */
    void PrivateWorldNiagara::RecordOrderingWait(double elapsedMilliseconds) noexcept
    {
        if (std::isfinite(elapsedMilliseconds) && elapsedMilliseconds > 0.0)
            _summary.AsynchronousOrderingWaitMilliseconds += elapsedMilliseconds;
    }

    /** Finalizes the full preparation wall duration after no planned GPU steps remain. */
    void PrivateWorldNiagara::CompletePreparation()
    {
        FinishPreparationTiming();
    }

    /** Releases borrowed candidates and resets pass-local counters during cancellation or reuse. */
    void PrivateWorldNiagara::Clear() noexcept
    {
        _cpuSystems.clear();
        _gpuSystems.clear();
        _nextCpuSystemIndex = 0;
        _nextGpuSystemIndex = 0;
        _summary = {};
        _preparationStartedNanoseconds = 0;
        _preparationTimingFinished = false;
    }

    /** Exposes only copied aggregate values to diagnostics. */
    const PrivateWorldNiagara::Summary& PrivateWorldNiagara::GetSummary() const noexcept
    {
        return _summary;
    }

    /** Counts readiness and targets, preserving authored inactive and unsupported systems. */
    void PrivateWorldNiagara::AddCandidate(const PrivateWorldNative::NiagaraComponentCandidate& candidate)
    {
        if (!candidate.Component || !candidate.Registered)
        {
            ++_summary.SkippedUnregistered;
            return;
        }
        ++_summary.Registered;
        if (!candidate.RenderStateCreated)
        {
            ++_summary.SkippedComponentNotReady;
            return;
        }
        auto* component = reinterpret_cast<SDK::UNiagaraComponent*>(candidate.Component);
        if (!component->IsActive())
        {
            ++_summary.SkippedInactive;
            return;
        }
        ++_summary.Active;
        SDK::UNiagaraSystem* asset = component->Asset;
        if (!asset)
        {
            ++_summary.SkippedAsset;
            return;
        }
        AddReadyAsset(component, asset);
    }

    /** Classifies script-ready assets and creates a one-second native simulation plan. */
    void PrivateWorldNiagara::AddReadyAsset(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset)
    {
        const TargetKind target = ClassifyTarget(asset);
        CountTarget(target);
        if (!HasScriptReferences(asset))
        {
            ++_summary.SkippedMissingScriptData;
            return;
        }
        ++_summary.ScriptReady;
        if (target != TargetKind::Cpu && target != TargetKind::Gpu && target != TargetKind::Mixed)
            return;
        AddSystemProgress(component, asset, target);
    }

    /** Adds a supported system plan while rejecting invalid deltas and unrepresentable counts. */
    void PrivateWorldNiagara::AddSystemProgress(SDK::UNiagaraComponent* component,
        SDK::UNiagaraSystem* asset, TargetKind target)
    {
        const float deltaSeconds = ResolveTickDelta(asset);
        const std::uint32_t stepCount = ResolveStepCount(deltaSeconds);
        if (stepCount == 0)
        {
            ++_summary.SkippedNoTimebase;
            return;
        }
        SystemProgress progress{component, asset, target, deltaSeconds, stepCount, stepCount};
        CountPlannedSystem(target, stepCount);
        if (target == TargetKind::Cpu)
            _cpuSystems.push_back(progress);
        else
            _gpuSystems.push_back(progress);
    }

    /** Counts one supported system and its one-second planned steps by simulation classification. */
    void PrivateWorldNiagara::CountPlannedSystem(TargetKind target, std::uint32_t steps)
    {
        if (target == TargetKind::Cpu)
        {
            ++_summary.EligibleCpuSystems;
            _summary.PlannedCpuSteps += steps;
        }
        else if (target == TargetKind::Gpu)
        {
            ++_summary.EligibleGpuSystems;
            _summary.PlannedGpuSteps += steps;
        }
        else if (target == TargetKind::Mixed)
        {
            ++_summary.EligibleMixedSystems;
            _summary.PlannedMixedSteps += steps;
        }
    }

    /** Accumulates one API-requested timestep by its native system classification. */
    void PrivateWorldNiagara::CountRequestedStep(TargetKind target)
    {
        if (target == TargetKind::Gpu)
        {
            ++_summary.GpuAdvanceCalls;
            ++_summary.RequestedGpuSteps;
        }
        else if (target == TargetKind::Mixed)
        {
            ++_summary.MixedAdvanceCalls;
            ++_summary.RequestedMixedSteps;
        }
    }

    /** Counts a bounded skip reason without retaining or logging a component identity. */
    void PrivateWorldNiagara::CountSkippedSystem(const SystemProgress& progress, bool renderStateReady)
    {
        if (!renderStateReady)
            ++_summary.SkippedComponentNotReady;
        else if (!progress.Component->IsActive())
            ++_summary.SkippedInactive;
        else if (progress.Component->Asset != progress.Asset)
            ++_summary.SkippedAsset;
        else
            ++_summary.SkippedUnregistered;
    }

    /** Adds one aggregate target classification count. */
    void PrivateWorldNiagara::CountTarget(TargetKind target)
    {
        if (target == TargetKind::Cpu)
            ++_summary.Cpu;
        else if (target == TargetKind::Gpu)
            ++_summary.Gpu;
        else if (target == TargetKind::Mixed)
            ++_summary.Mixed;
        else if (target == TargetKind::Stateless)
            ++_summary.SkippedStateless;
        else
            ++_summary.SkippedUnsupported;
    }

    /** Requires cooked system scripts and enabled standard emitter script references. */
    bool PrivateWorldNiagara::HasScriptReferences(const SDK::UNiagaraSystem* asset)
    {
        if (!asset->SystemSpawnScript || !asset->SystemUpdateScript)
            return false;
        for (const auto& handle : asset->EmitterHandles)
        {
            if (!handle.bIsEnabled || handle.EmitterMode != SDK::ENiagaraEmitterMode::Standard)
                continue;
            const auto* data = FindEmitterData(handle);
            if (!data || !data->SpawnScriptProps.Script || !data->UpdateScriptProps.Script)
                return false;
        }
        return true;
    }

    /** Resolves enabled CPU/GPU targets from each handle's selected version GUID. */
    PrivateWorldNiagara::TargetKind PrivateWorldNiagara::ClassifyTarget(const SDK::UNiagaraSystem* asset)
    {
        bool hasCpu = false;
        bool hasGpu = false;
        for (const auto& handle : asset->EmitterHandles)
        {
            if (!handle.bIsEnabled)
                continue;
            if (handle.EmitterMode == SDK::ENiagaraEmitterMode::Stateless)
                return TargetKind::Stateless;
            if (handle.EmitterMode != SDK::ENiagaraEmitterMode::Standard)
                return TargetKind::Unsupported;
            const auto* data = FindEmitterData(handle);
            if (!data)
                return TargetKind::Unsupported;
            hasCpu |= data->SimTarget == SDK::ENiagaraSimTarget::CPUSim;
            hasGpu |= data->SimTarget == SDK::ENiagaraSimTarget::GPUComputeSim;
        }
        if (hasCpu && hasGpu)
            return TargetKind::Mixed;
        if (hasGpu)
            return TargetKind::Gpu;
        return hasCpu ? TargetKind::Cpu : TargetKind::Unsupported;
    }

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Converts the existing enabled-emitter classification into a stable diagnostic label. */
    const char* PrivateWorldNiagara::GetDiagnosticSimulationClass(const SDK::UNiagaraSystem* asset)
    {
        if (!asset)
            return "missing_asset";
        switch (ClassifyTarget(asset))
        {
        case TargetKind::Cpu: return "cpu";
        case TargetKind::Gpu: return "gpu";
        case TargetKind::Mixed: return "mixed";
        case TargetKind::Stateless: return "stateless";
        default: return "unsupported";
        }
    }
#endif

    /** Uses authored fixed simulation intervals or the 60 Hz generic variable interval. */
    float PrivateWorldNiagara::ResolveTickDelta(const SDK::UNiagaraSystem* asset)
    {
        return asset->bFixedTickDelta ? asset->FixedTickDeltaTime : (1.0f / 60.0f);
    }

    /** Computes integral ticks in a one-second horizon and rejects values outside the native count type. */
    std::uint32_t PrivateWorldNiagara::ResolveStepCount(float tickDeltaSeconds)
    {
        if (!std::isfinite(tickDeltaSeconds) || tickDeltaSeconds <= 0.0f)
            return 0;
        const double count = std::floor(1.0 / static_cast<double>(tickDeltaSeconds) + 0.0001);
        if (count < 1.0 || count > static_cast<double>(std::numeric_limits<std::int32_t>::max()))
            return 0;
        return static_cast<std::uint32_t>(count);
    }

    /** Resolves the selected emitter version without invoking Niagara module-only methods. */
    const SDK::FVersionedNiagaraEmitterData* PrivateWorldNiagara::FindEmitterData(
        const SDK::FNiagaraEmitterHandle& handle)
    {
        const SDK::UNiagaraEmitter* emitter = handle.VersionedInstance.Emitter;
        if (!emitter)
            return nullptr;
        const SDK::FGuid& selectedVersion = handle.VersionedInstance.Version;
        for (const auto& data : emitter->VersionData)
        {
            const SDK::FGuid& candidateVersion = data.Version.VersionGuid;
            if (candidateVersion.A == selectedVersion.A && candidateVersion.B == selectedVersion.B &&
                candidateVersion.C == selectedVersion.C && candidateVersion.D == selectedVersion.D)
                return &data;
        }
        return nullptr;
    }

    /** Stores elapsed wall time only as a diagnostic; it does not limit simulated work. */
    void PrivateWorldNiagara::FinishPreparationTiming()
    {
        if (_preparationTimingFinished || _preparationStartedNanoseconds == 0)
            return;
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        _summary.PreparationMilliseconds = static_cast<double>(now - _preparationStartedNanoseconds) / 1000000.0;
        _preparationTimingFinished = true;
    }
}
#endif
