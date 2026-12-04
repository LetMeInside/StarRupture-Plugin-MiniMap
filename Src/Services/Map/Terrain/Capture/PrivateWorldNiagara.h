// Inspects and advances eligible Niagara systems without mixing generated SDK headers into UE-native code.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "PrivateWorldNative.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace SDK
{
    class UNiagaraComponent;
    class UNiagaraSystem;
    struct FNiagaraEmitterHandle;
    struct FVersionedNiagaraEmitterData;
}

namespace Services::Map::Terrain::Capture
{
    /** Owns borrowed Niagara candidates and plans bounded native CPU/GPU simulation progress. */
    class PrivateWorldNiagara final
    {
    public:
        /** Summarizes one private-world preparation pass; counts API calls, not visible particle output. */
        struct Summary final
        {
            std::uint32_t Discovered = 0;
            std::uint32_t Registered = 0;
            std::uint32_t Active = 0;
            std::uint32_t ScriptReady = 0;
            std::uint32_t Cpu = 0;
            std::uint32_t Gpu = 0;
            std::uint32_t Mixed = 0;
            std::uint32_t EligibleCpuSystems = 0;
            std::uint32_t EligibleGpuSystems = 0;
            std::uint32_t EligibleMixedSystems = 0;
            std::uint32_t PlannedCpuSteps = 0;
            std::uint32_t PlannedGpuSteps = 0;
            std::uint32_t PlannedMixedSteps = 0;
            std::uint32_t RequestedCpuSteps = 0;
            std::uint32_t RequestedGpuSteps = 0;
            std::uint32_t RequestedMixedSteps = 0;
            std::uint32_t CpuAdvanceCalls = 0;
            std::uint32_t GpuAdvanceCalls = 0;
            std::uint32_t MixedAdvanceCalls = 0;
            std::uint32_t ProgressionRounds = 0;
            std::uint32_t SkippedInactive = 0;
            std::uint32_t SkippedUnregistered = 0;
            std::uint32_t SkippedComponentNotReady = 0;
            std::uint32_t SkippedAsset = 0;
            std::uint32_t SkippedMissingScriptData = 0;
            std::uint32_t SkippedStateless = 0;
            std::uint32_t SkippedUnsupported = 0;
            std::uint32_t SkippedNoTimebase = 0;
            double PreparationMilliseconds = 0.0;
            double AdvancementMilliseconds = 0.0;
            double AsynchronousOrderingWaitMilliseconds = 0.0;
        };

        /** Starts preparation from borrowed components discovered in the private resident graph. */
        void Begin(std::vector<PrivateWorldNative::NiagaraComponentCandidate> candidates);
        /** Returns the next planned CPU component until the CPU-only pass is exhausted. */
        SDK::UNiagaraComponent* GetNextCpuComponent() noexcept;
        /** Submits one CPU system's complete one-second horizon through one native call. */
        bool AdvanceNextCpuSystem();
        /** Skips the current CPU system after native readiness or eligibility changes. */
        void SkipNextCpuSystem(bool renderStateReady = true);
        /** Reports whether all eligible CPU systems were submitted or skipped. */
        bool IsCpuComplete() const noexcept;
        /** Starts one GPU progression round across all still-planned GPU-containing systems. */
        void BeginGpuRound() noexcept;
        /** Counts a round after at least one system submitted a native timestep request. */
        void RecordGpuProgressionRound() noexcept;
        /** Returns the next GPU-containing component with remaining steps in this round. */
        SDK::UNiagaraComponent* GetNextGpuComponent() noexcept;
        /** Submits one authored GPU-containing system timestep. */
        bool AdvanceNextGpuSystem();
        /** Skips a GPU-containing system and discards its unrequested remaining horizon. */
        void SkipNextGpuSystem(bool renderStateReady = true);
        /** Reports whether any GPU-containing system still has planned steps. */
        bool HasPendingGpuSteps() const noexcept;
        /** Accumulates elapsed time until the existing asynchronous RHI fence is acknowledged. */
        void RecordOrderingWait(double elapsedMilliseconds) noexcept;
        /** Marks the full CPU/GPU preparation pass complete and finalizes its duration. */
        void CompletePreparation();
        /** Drops all borrowed component identities before native world teardown. */
        void Clear() noexcept;
        /** Returns this pass's aggregate counters and timings. */
        const Summary& GetSummary() const noexcept;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Classifies enabled emitter targets for a read-only component diagnostic. */
        static const char* GetDiagnosticSimulationClass(const SDK::UNiagaraSystem* asset);
#endif

    private:
        /** Describes supported simulation targets found in enabled emitter versions. */
        enum class TargetKind { Cpu, Gpu, Mixed, Stateless, Unsupported };
        /** Retains a borrowed component, simulation class and its remaining one-second tick plan. */
        struct SystemProgress final
        {
            SDK::UNiagaraComponent* Component = nullptr;
            SDK::UNiagaraSystem* Asset = nullptr;
            TargetKind Target = TargetKind::Unsupported;
            float TickDeltaSeconds = 0.0f;
            std::uint32_t PlannedSteps = 0;
            std::uint32_t RemainingSteps = 0;
        };

        /** Adds eligibility counters and a CPU/GPU progress entry for one candidate. */
        void AddCandidate(const PrivateWorldNative::NiagaraComponentCandidate& candidate);
        /** Separates target and script eligibility from simulation progress creation. */
        void AddReadyAsset(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset);
        /** Adds a planned horizon if the configured simulation time is representable. */
        void AddSystemProgress(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset,
            TargetKind target);
        /** Increments the aggregate target category counter. */
        void CountTarget(TargetKind target);
        /** Records planned steps and eligibility for one supported system class. */
        void CountPlannedSystem(TargetKind target, std::uint32_t steps);
        /** Records one requested native step using the system's classification. */
        void CountRequestedStep(TargetKind target);
        /** Adds a skipped reason for a changed component without logging per-system details. */
        void CountSkippedSystem(const SystemProgress& progress, bool renderStateReady = true);
        /** Checks cooked system and enabled emitter script references. */
        static bool HasScriptReferences(const SDK::UNiagaraSystem* asset);
        /** Classifies enabled emitters through their selected version data. */
        static TargetKind ClassifyTarget(const SDK::UNiagaraSystem* asset);
        /** Resolves authored fixed timestep or the generic variable timestep. */
        static float ResolveTickDelta(const SDK::UNiagaraSystem* asset);
        /** Returns whole native steps covering up to one second of simulation time. */
        static std::uint32_t ResolveStepCount(float tickDeltaSeconds);
        /** Resolves the selected versioned emitter data for one handle. */
        static const SDK::FVersionedNiagaraEmitterData* FindEmitterData(
            const SDK::FNiagaraEmitterHandle& handle);
        /** Finalizes total preparation duration once. */
        void FinishPreparationTiming();

        std::vector<SystemProgress> _cpuSystems;
        std::vector<SystemProgress> _gpuSystems;
        std::size_t _nextCpuSystemIndex = 0;
        std::size_t _nextGpuSystemIndex = 0;
        Summary _summary;
        std::int64_t _preparationStartedNanoseconds = 0;
        bool _preparationTimingFinished = false;
    };
}
#endif
