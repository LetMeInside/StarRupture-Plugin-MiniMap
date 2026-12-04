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
    /** Owns borrowed Niagara candidates and one second of deterministic CPU simulation progress. */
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
            std::uint32_t EligibleSystems = 0;
            std::uint32_t Gpu = 0;
            std::uint32_t Mixed = 0;
            std::uint32_t AdvanceCalls = 0;
            std::uint32_t Steps = 0;
            std::uint32_t SkippedInactive = 0;
            std::uint32_t SkippedUnregistered = 0;
            std::uint32_t SkippedRenderState = 0;
            std::uint32_t SkippedAsset = 0;
            std::uint32_t SkippedMissingScriptData = 0;
            std::uint32_t SkippedGpu = 0;
            std::uint32_t SkippedMixed = 0;
            std::uint32_t SkippedStateless = 0;
            std::uint32_t SkippedUnsupported = 0;
            std::uint32_t SkippedNoTimebase = 0;
            double PreparationMilliseconds = 0.0;
            double AdvancementMilliseconds = 0.0;
        };

        /** Starts preparation from borrowed components discovered in the private resident graph. */
        void Begin(std::vector<PrivateWorldNative::NiagaraComponentCandidate> candidates);
        /** Returns the next borrowed component with an eligible CPU simulation plan. */
        SDK::UNiagaraComponent* GetNextComponent() const noexcept;
        /** Submits the complete planned multi-step horizon through one native component call. */
        bool AdvanceNextSystem();
        /** Skips a component whose native ownership or eligibility became invalid. */
        void SkipNextSystem(bool ownershipValid);
        /** Reports whether every eligible system was submitted or skipped. */
        bool IsComplete() const noexcept;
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
        /** Retains one component's native CPU timestep and planned one-second tick count. */
        struct SystemProgress final
        {
            SDK::UNiagaraComponent* Component = nullptr;
            SDK::UNiagaraSystem* Asset = nullptr;
            float TickDeltaSeconds = 0.0f;
            std::uint32_t PlannedSteps = 0;
        };

        /** Adds eligibility counters and a CPU progress entry for one candidate. */
        void AddCandidate(const PrivateWorldNative::NiagaraComponentCandidate& candidate);
        /** Separates target and script eligibility from CPU progress creation. */
        void AddReadyAsset(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset);
        /** Adds a CPU plan if the configured simulation time is representable. */
        void AddCpuProgress(SDK::UNiagaraComponent* component, SDK::UNiagaraSystem* asset);
        /** Increments the aggregate target category counter. */
        void CountTarget(TargetKind target);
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
        /** Advances the system cursor after a whole-horizon submission or skip. */
        void SelectNextSystem() noexcept;
        /** Finalizes total preparation duration once. */
        void FinishPreparationTiming();

        std::vector<SystemProgress> systems_;
        std::size_t nextSystemIndex_ = 0;
        Summary summary_;
        std::int64_t preparationStartedNanoseconds_ = 0;
        bool preparationTimingFinished_ = false;
    };
}
#endif
