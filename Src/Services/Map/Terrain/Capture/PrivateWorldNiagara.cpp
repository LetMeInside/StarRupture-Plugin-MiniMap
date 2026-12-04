// Performs SDK-only Niagara eligibility inspection and deterministic CPU simulation advancement.
#if defined(MODLOADER_CLIENT_BUILD)
#include "PrivateWorldNiagara.h"
#include "SDK/Niagara_classes.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

namespace Services::Map::Terrain::Capture
{
    /** Initializes one candidate pass and classifies all resident components before advancing them. */
    void PrivateWorldNiagara::Begin(std::vector<PrivateWorldNative::NiagaraComponentCandidate> candidates)
    {
        Clear();
        summary_.Discovered = static_cast<std::uint32_t>(candidates.size());
        preparationStartedNanoseconds_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        for (const auto& candidate : candidates)
            AddCandidate(candidate);
        summary_.EligibleSystems = static_cast<std::uint32_t>(systems_.size());
        if (systems_.empty())
            FinishPreparationTiming();
    }

    /** Returns the component whose planned native simulation has not yet been submitted. */
    SDK::UNiagaraComponent* PrivateWorldNiagara::GetNextComponent() const noexcept
    {
        if (IsComplete())
            return nullptr;
        return systems_[nextSystemIndex_].Component;
    }

    /** Submits the planned native multi-step horizon without interpreting the void API as particle success. */
    bool PrivateWorldNiagara::AdvanceNextSystem()
    {
        if (IsComplete())
            return false;
        auto& progress = systems_[nextSystemIndex_];
        if (!progress.Component->IsActive() || progress.Component->Asset != progress.Asset)
            return false;
        const auto start = std::chrono::steady_clock::now();
        progress.Component->AdvanceSimulation(static_cast<std::int32_t>(progress.PlannedSteps),
            progress.TickDeltaSeconds);
        summary_.AdvancementMilliseconds += std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        ++summary_.AdvanceCalls;
        summary_.Steps += progress.PlannedSteps;
        SelectNextSystem();
        if (IsComplete())
            FinishPreparationTiming();
        return true;
    }

    /** Removes the current system after the caller detects changed ownership or eligibility. */
    void PrivateWorldNiagara::SkipNextSystem(bool ownershipValid)
    {
        if (IsComplete())
            return;
        auto& progress = systems_[nextSystemIndex_];
        if (!ownershipValid)
            ++summary_.SkippedUnregistered;
        else if (!progress.Component->IsActive())
            ++summary_.SkippedInactive;
        else if (progress.Component->Asset != progress.Asset)
            ++summary_.SkippedAsset;
        SelectNextSystem();
        if (IsComplete())
            FinishPreparationTiming();
    }

    /** Reports completion after each eligible system was submitted or skipped. */
    bool PrivateWorldNiagara::IsComplete() const noexcept
    {
        return systems_.empty() || nextSystemIndex_ >= systems_.size();
    }

    /** Releases borrowed candidates and resets pass-local counters during cancellation or reuse. */
    void PrivateWorldNiagara::Clear() noexcept
    {
        systems_.clear();
        nextSystemIndex_ = 0;
        summary_ = {};
        preparationStartedNanoseconds_ = 0;
        preparationTimingFinished_ = false;
    }

    /** Exposes only copied aggregate values to diagnostics. */
    const PrivateWorldNiagara::Summary& PrivateWorldNiagara::GetSummary() const noexcept
    {
        return summary_;
    }

    /** Counts readiness and targets, preserving authored inactive and unsupported systems. */
    void PrivateWorldNiagara::AddCandidate(const PrivateWorldNative::NiagaraComponentCandidate& candidate)
    {
        if (!candidate.Component || !candidate.Registered)
        {
            ++summary_.SkippedUnregistered;
            return;
        }
        ++summary_.Registered;
        if (!candidate.RenderStateCreated)
        {
            ++summary_.SkippedRenderState;
            return;
        }
        auto* component = reinterpret_cast<SDK::UNiagaraComponent*>(candidate.Component);
        if (!component->IsActive())
        {
            ++summary_.SkippedInactive;
            return;
        }
        ++summary_.Active;
        SDK::UNiagaraSystem* asset = component->Asset;
        if (!asset)
        {
            ++summary_.SkippedAsset;
            return;
        }
        AddReadyAsset(component, asset);
    }

    /** Classifies script-ready assets and creates one-second CPU progress where supported. */
    void PrivateWorldNiagara::AddReadyAsset(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset)
    {
        const TargetKind target = ClassifyTarget(asset);
        CountTarget(target);
        if (!HasScriptReferences(asset))
        {
            ++summary_.SkippedMissingScriptData;
            return;
        }
        ++summary_.ScriptReady;
        if (target == TargetKind::Gpu)
        {
            ++summary_.SkippedGpu;
            return;
        }
        if (target == TargetKind::Mixed)
        {
            ++summary_.SkippedMixed;
            return;
        }
        if (target != TargetKind::Cpu)
            return;
        AddCpuProgress(component, asset);
    }

    /** Adds a CPU plan while rejecting invalid authored fixed deltas and unrepresentable counts. */
    void PrivateWorldNiagara::AddCpuProgress(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset)
    {
        const float deltaSeconds = ResolveTickDelta(asset);
        const std::uint32_t stepCount = ResolveStepCount(deltaSeconds);
        if (stepCount == 0)
        {
            ++summary_.SkippedNoTimebase;
            return;
        }
        systems_.push_back({component, asset, deltaSeconds, stepCount});
    }

    /** Adds one aggregate target classification count. */
    void PrivateWorldNiagara::CountTarget(TargetKind target)
    {
        if (target == TargetKind::Cpu)
            ++summary_.Cpu;
        else if (target == TargetKind::Gpu)
            ++summary_.Gpu;
        else if (target == TargetKind::Mixed)
            ++summary_.Mixed;
        else if (target == TargetKind::Stateless)
            ++summary_.SkippedStateless;
        else
            ++summary_.SkippedUnsupported;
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

    /** Advances to the next planned system and marks one-pass timings complete when exhausted. */
    void PrivateWorldNiagara::SelectNextSystem() noexcept
    {
        ++nextSystemIndex_;
        if (IsComplete())
            FinishPreparationTiming();
    }

    /** Stores elapsed wall time only as a diagnostic; it does not limit simulated work. */
    void PrivateWorldNiagara::FinishPreparationTiming()
    {
        if (preparationTimingFinished_ || preparationStartedNanoseconds_ == 0)
            return;
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        summary_.PreparationMilliseconds = static_cast<double>(now - preparationStartedNanoseconds_) / 1000000.0;
        preparationTimingFinished_ = true;
    }
}
#endif
