// Aggregates development-only terrain timing and counters, for the shared terrain pipeline.
// Keeps the existing bounded interval/worst-batch reports; owns no acquisition or texture resources.
#pragma once

#include "DiagnosticExports.h"

// All timing storage and implementation are development-only.

#if MINIMAP_DEVELOPMENT_DIAGNOSTICS && defined(MODLOADER_CLIENT_BUILD)
#include "plugin_helpers.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string_view>
#include <utility>

namespace MiniMapTerrainProfile
{
    using Clock = std::chrono::steady_clock;
    static_assert(Clock::is_steady);
    enum class Phase : size_t
    {
        Source, Readiness, PlatformQuery, PlatformValidation, MipQuery, MipValidation,
        Cache, CachePath, CacheHeader, CacheRead, Decode, Upload, BulkCopy,
        CacheWrite, StoreExtraction, RequestedExtraction, SnapshotWait, SnapshotHold,
        PublishWait, PublishHold, Retirement, Free, Publication, ExistingLog, CacheLockWait, Count
    };
    inline constexpr const char* PhaseNames[] = {
        "source", "ready", "pq", "pv", "mq", "mv",
        "cache", "path", "hdr", "read", "decode", "upload", "bulk",
        "write", "sx", "rx", "sw", "sh",
        "pw", "ph", "retire", "free", "pub", "log", "cacheLockWait"
    };
    static_assert(sizeof(PhaseNames) / sizeof(*PhaseNames) == size_t(Phase::Count));
    /** Counts common acquisition, publication and retirement events; Cancelled includes demand withdrawal. */
    enum class Counter : size_t
    {
        Attempts, New, Reuse, Hit, Miss, Failure, UploadOK, UploadFailure, Retired,
        Progress, CpuReady, Cancelled, Count
    };
    struct Metric
    {
        uint64_t Calls = 0;
        double Total = 0, Max = 0, Exclusive = 0;
        void Add(double total, double exclusive) noexcept
        { ++Calls; Total += total; Max = (std::max)(Max, total); Exclusive += exclusive; }
        void Merge(const Metric& m) noexcept
        { Calls += m.Calls; Total += m.Total; Max = (std::max)(Max, m.Max); Exclusive += m.Exclusive; }
    };
    struct Record
    {
        std::array<Metric, size_t(Phase::Count)> Phases{};
        std::array<uint64_t, size_t(Counter::Count)> Counts{};
        Metric Reconcile{}, Residual{};
        uint64_t ResidentOnly = 0;
        uint64_t Unwound = 0;
        void Merge(const Record& r) noexcept
        {
            for (size_t i = 0; i < Phases.size(); ++i) Phases[i].Merge(r.Phases[i]);
            for (size_t i = 0; i < Counts.size(); ++i) Counts[i] += r.Counts[i];
            Reconcile.Merge(r.Reconcile); Residual.Merge(r.Residual); ResidentOnly += r.ResidentOnly;
            Unwound += r.Unwound;
        }
    };
    // All lifecycle/aggregation runs on the existing terrain game thread.
    // Records contain numbers only; no native objects, textures or per-chunk history.
    struct State
    {
        bool Running = false, FirstSeen = false, Meaningful = false;
        uint64_t Epoch = 0;
        Clock::time_point Since{};
        std::array<Record, 4> Groups{}; // first successful / later successful / no attempt / failed batch
        Record Worst{};
        size_t WorstGroup = 0;
    };
    inline State StateData{};
    inline thread_local Record* Current = nullptr;
    class Scope;
    inline thread_local Scope* Top = nullptr;
    inline double Milliseconds(Clock::duration d) noexcept
    { return std::chrono::duration<double, std::milli>(d).count(); }

    class Scope
    {
        Record* Target = nullptr;
        Scope* Parent = nullptr;
        Phase Kind;
        Clock::time_point Start{};
        double Children = 0;
    public:
        explicit Scope(Phase phase) noexcept : Kind(phase)
        {
            if (Current) { Target = Current; Parent = Top; Top = this; Start = Clock::now(); }
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        void End() noexcept
        {
            if (!Target) return;
            const double elapsed = Milliseconds(Clock::now() - Start);
            Target->Phases[size_t(Kind)].Add(elapsed, elapsed - Children);
            if (Parent) Parent->Children += elapsed;
            Top = Parent; Target = nullptr;
        }
        ~Scope() noexcept { End(); }
    };
    template<class F> decltype(auto) Measure(Phase phase, F&& function)
    {
        Scope scope(phase);
        return std::forward<F>(function)();
    }
    inline void Count(Counter c) noexcept
    { if (Current) ++Current->Counts[size_t(c)]; }
    struct CacheResult
    {
        Counter Result = Counter::Failure;
        ~CacheResult() noexcept { Count(Result); }
    };
    struct UploadResult
    {
        bool Success = false;
        ~UploadResult() noexcept { Count(Success ? Counter::UploadOK : Counter::UploadFailure); }
    };
    /** Resets the terrain aggregate at the existing terrain profile lifecycle boundary. */
    inline void Reset() noexcept
    {
        const auto epoch = StateData.Epoch + 1;
        StateData = {};
        StateData.Epoch = epoch;
        StateData.Running = true;
        StateData.Since = Clock::now();
    }
    /** Invalidates outstanding profile batches without touching acquisition or texture ownership. */
    inline void Stop() noexcept
    {
        StateData.Running = false;
        ++StateData.Epoch;
    }

    // Formatting uses bounded stack storage, only at the reporting boundary.
    struct Text
    {
        // Raw ILog::Write preserves the complete preformatted profile line.
        // Stay below its downstream 4096-byte line buffer, including plugin prefix.
        char Buffer[3960]{};
        size_t Used = 0;
        bool Truncated = false;
        template<class... A> void Append(const char* format, A... args) noexcept
        {
            const size_t left = sizeof(Buffer) - Used;
            if (left <= 1) { Truncated = true; return; }
            const int n = std::snprintf(Buffer + Used, left, format, args...);
            if (n < 0 || size_t(n) >= left) Truncated = true;
            if (n > 0) Used += (std::min)(size_t(n), left - 1);
        }
        void AddRecord(const char* label, const Record& r) noexcept
        {
            if (!r.Reconcile.Calls) return;
            Append(" %s{R=%llu/%.3g/%.3g residual=%.3g/%.3g residentOnly=%llu",
                label, r.Reconcile.Calls, r.Reconcile.Total, r.Reconcile.Max,
                r.Residual.Total, r.Residual.Max, r.ResidentOnly);
            Append(" c=");
            for (size_t i = 0; i < r.Counts.size(); ++i)
                Append(i ? "/%llu" : "%llu", r.Counts[i]);
            if (r.Unwound) Append(" unwound=%llu", r.Unwound);
            for (size_t i = 0; i < r.Phases.size(); ++i)
            {
                const auto& m = r.Phases[i];
                if (m.Calls) Append(" %s=%llu/%.3g/%.3g/%.3g", PhaseNames[i], m.Calls, m.Total, m.Max, m.Exclusive);
            }
            Append("}");
        }
        void Emit() noexcept
        {
            if (Truncated)
            {
                constexpr char suffix[] = " TRUNCATED";
                const size_t offset = sizeof(Buffer) - sizeof(suffix);
                for (size_t i = 0; i < sizeof(suffix); ++i) Buffer[offset + i] = suffix[i];
            }
            MiniMap::Services::LogMessage(MiniMap::Services::Level::Info, Buffer);
        }
    };
    /** Emits the existing ten-second bounded summary; phases are nested, never additive. */
    inline void Report(Clock::time_point now, State& s) noexcept
    {
        if (now - s.Since < std::chrono::seconds(10)) return;
        if (s.Meaningful)
        {
            const auto start = Clock::now();
            constexpr const char* labels[] = { "firstPublication", "laterPublication", "noPublication", "failedOperation" };
            Text text;
            text.Append("MiniMap: TerrainProfile: intervalMs=%.3f closed-batches ms phase=n/inclusiveTotal/inclusiveMax/exclusiveTotal R=n/total/max residual=total/max c=attempt/publication/reuse/hit/miss/failure/uploadOK/uploadFail/retired/progress/cpuReady/cancelled parent-not-additive",
                Milliseconds(now - s.Since));
            for (size_t i = 0; i < s.Groups.size(); ++i) text.AddRecord(labels[i], s.Groups[i]);
            text.Emit();
            // The first summary's logger time is included here; the second logger
            // call and final reset are necessarily outside this overhead sample.
            if (s.Worst.Reconcile.Calls)
            {
                Text worst;
                worst.Append("MiniMap: TerrainProfile: worst-acquisition reportPrepMs=%.3f (excludes-this-log)",
                    Milliseconds(Clock::now() - start));
                worst.AddRecord(labels[s.WorstGroup], s.Worst);
                worst.Emit();
            }
        }
        s.Groups = {};
        s.Worst = {};
        s.Meaningful = false;
        s.Since = Clock::now(); // cadence excludes report emission; not acquisition time
    }
    /** Owns one callback-local record; numeric aggregates cover the shared pipeline. */
    class Batch
    {
        Record Data{};
        Record* Previous = nullptr;
        Scope* PreviousTop = nullptr;
        Clock::time_point Start{};
        uint64_t Epoch = 0;
        int Exceptions = 0;
        bool Active = false;
    public:
        /** Opens one callback/reconciliation record in the shared bounded aggregate. */
        explicit Batch() noexcept
        {
            if (StateData.Running)
            {
                Active = true;
                Epoch = StateData.Epoch;
                Exceptions = std::uncaught_exceptions();
                Previous = Current;
                PreviousTop = Top;
                Current = &Data;
                Top = nullptr;
                Start = Clock::now();
            }
        }
        /** Keeps active thread-local record addresses stable. */
        Batch(const Batch&) = delete;
        /** Prevents replacing a record while nested scopes refer to it. */
        Batch& operator=(const Batch&) = delete;
        /** Closes all local timings before reporting, preserving nested batches and lifecycle epochs. */
        ~Batch() noexcept
        {
            if (!Active) return;
            auto& destination = StateData;
            const auto end = Clock::now();
            Current = Previous;
            Top = PreviousTop;
            if (!destination.Running || Epoch != destination.Epoch) return;
            const double total = Milliseconds(end - Start);
            double accounted = 0;
            for (const auto& m : Data.Phases) accounted += m.Exclusive;
            Data.Reconcile.Add(total, total);
            // Signed residual deliberately exposes accounting errors; do not clamp.
            Data.Residual.Add(total - accounted, total - accounted);
            const bool acquired = Data.Counts[size_t(Counter::New)] != 0;
            const bool attempted = Data.Counts[size_t(Counter::Attempts)] != 0;
            const bool unwound = std::uncaught_exceptions() > Exceptions;
            Data.Unwound = unwound ? 1 : 0;
            const bool failed = unwound || Data.Counts[size_t(Counter::Failure)] ||
                Data.Counts[size_t(Counter::UploadFailure)];
            const size_t group = failed ? 3 : (acquired ? (destination.FirstSeen ? 1 : 0) : 2);
            if (acquired && !unwound) destination.FirstSeen = true;
            if (!attempted && !unwound && Data.Counts[size_t(Counter::Reuse)]) Data.ResidentOnly = 1;
            destination.Groups[group].Merge(Data);
            RecordActivity(destination, attempted, total, group);
            // First local in ReconcileViewport, destroyed last: vectors and all
            // lock guards have already unwound. Never reports from a chunk loop.
            if (!Previous) Report(end, destination);
        }
    private:
        /** Marks reportable activity and retains the slowest meaningful advancement. */
        void RecordActivity(State& destination, bool attempted, double total, size_t group) noexcept
        {
            if (Data.Counts[size_t(Counter::Retired)]) destination.Meaningful = true;
            bool activity = false;
            for (size_t index = 0; index < Data.Phases.size(); ++index)
                if (index != size_t(Phase::Retirement) && Data.Phases[index].Calls) activity = true;
            for (const auto count : Data.Counts) if (count) activity = true;
            if (attempted || activity)
            {
                destination.Meaningful = true;
                if (total > destination.Worst.Reconcile.Total)
                {
                    destination.Worst = Data;
                    destination.WorstGroup = group;
                }
            }
        }

    };

    /** Aggregates the four private-capture call levels and their focused child timings on the game thread. */
    class CaptureAdvancementDiagnostics final
    {
    public:
        /** Names only the approved capture entry points and synchronous operations needed to explain them. */
        enum class Node : size_t
        {
            BatchRequest, ServiceAdvance, SessionAdvance, CaptureAdvance,
            BatchValidation, CacheAdmission, RootRequest, WorldInitialization, NativeWorldInit,
            WorldComponentUpdate, SourceSetup, PartitionUpdate, LevelUpdate,
            ResidencyCheck, ActorRouting, RetirementCleanup, CapturePreparation,
            ComponentCollection, MeshExclusion, MeshPathMatching, ComponentRegistration,
            HideComponent, SceneSubmit, FencePoll, ReadbackAdvance, Count
        };

        /** Copies transient gameplay labels into fixed storage; no engine or service pointer is retained. */
        struct Context
        {
            std::array<char, 96> CaptureLevel{};
            std::array<char, 40> SessionPhase{};
            std::array<char, 40> CapturePhase{};

            /** Replaces only labels supplied by this scope, preserving inherited parent context. */
            void Set(std::string_view captureLevel, std::string_view sessionPhase,
                std::string_view capturePhase) noexcept
            {
                CopyLabel(CaptureLevel, captureLevel);
                CopyLabel(SessionPhase, sessionPhase);
                CopyLabel(CapturePhase, capturePhase);
            }

        private:
            /** Copies one bounded label and always leaves it null-terminated. */
            template<size_t Size>
            static void CopyLabel(std::array<char, Size>& destination, std::string_view source) noexcept
            {
                if (source.empty())
                    return;
                const size_t count = (std::min)(source.size(), Size - 1);
                for (size_t index = 0; index < count; ++index)
                    destination[index] = source[index];
                destination[count] = '\0';
                for (size_t index = count + 1; index < Size; ++index)
                    destination[index] = '\0';
            }
        };

    private:
        /** Retains bounded inclusive/exclusive timings for one node within one slow call. */
        struct Metric
        {
            uint64_t Calls = 0;
            double TotalMs = 0.0;
            double MaximumMs = 0.0;
            double ExclusiveMs = 0.0;

            /** Adds one completed scope without allocating or logging. */
            void Add(double elapsedMs, double exclusiveMs) noexcept
            {
                ++Calls;
                TotalMs += elapsedMs;
                MaximumMs = (std::max)(MaximumMs, elapsedMs);
                ExclusiveMs += exclusiveMs;
            }

            /** Merges one nested node's local aggregate into its parent evidence. */
            void Merge(const Metric& other) noexcept
            {
                Calls += other.Calls;
                TotalMs += other.TotalMs;
                MaximumMs = (std::max)(MaximumMs, other.MaximumMs);
                ExclusiveMs += other.ExclusiveMs;
            }
        };

        /** Stores per-entry-point totals and overlapping duration-threshold counts. */
        struct CallMetric final : Metric
        {
            std::array<uint64_t, 4> Exceedances{};

            /** Counts every strict threshold exceedance for one completed call. */
            void AddCall(double elapsedMs, double exclusiveMs) noexcept
            {
                Add(elapsedMs, exclusiveMs);
                constexpr std::array<double, 4> Thresholds{10.0, 100.0, 500.0, 1000.0};
                for (size_t index = 0; index < Thresholds.size(); ++index)
                    if (elapsedMs > Thresholds[index])
                        ++Exceedances[index];
            }
        };

        /** Preserves one slow invocation's labels and nested numeric timings in bounded storage. */
        struct SlowCall final
        {
            bool Occupied = false;
            Node Kind = Node::BatchRequest;
            uint64_t UnixTimestampMs = 0;
            double DurationMs = 0.0;
            Context Labels{};
            std::array<Metric, size_t(Node::Count)> Nested{};
        };

    public:
        /** Measures one call or child operation and records it into the active parent scope. */
        class Scope final
        {
        public:
            /** Starts at the call boundary and inherits copied labels from the active parent. */
            Scope(CaptureAdvancementDiagnostics& diagnostics, Node node) noexcept
                : diagnostics_(&diagnostics), node_(node), parent_(CaptureAdvancementDiagnostics::Top),
                    started_(Clock::now())
            {
                if (parent_)
                    labels_ = parent_->labels_;
                CaptureAdvancementDiagnostics::Top = this;
            }

            /** Starts a scope with copied context labels while preserving any unspecified parent label. */
            Scope(CaptureAdvancementDiagnostics& diagnostics, Node node, std::string_view captureLevel,
                std::string_view sessionPhase, std::string_view capturePhase) noexcept
                : Scope(diagnostics, node)
            {
                labels_.Set(captureLevel, sessionPhase, capturePhase);
            }

            /** Prevents scopes from moving while the thread-local nesting chain refers to them. */
            Scope(const Scope&) = delete;

            /** Prevents replacing a scope while nested timings refer to it. */
            Scope& operator=(const Scope&) = delete;

            /** Closes the timing even on early return or exception unwinding. */
            ~Scope() noexcept
            {
                End();
            }

            /** Updates copied context after admission resolves the actual next capture. */
            void SetContext(std::string_view captureLevel, std::string_view sessionPhase,
                std::string_view capturePhase) noexcept
            {
                labels_.Set(captureLevel, sessionPhase, capturePhase);
            }

            /** Returns the completed synchronous scope duration for the owning diagnostic detail. */
            double ElapsedMilliseconds() const noexcept
            {
                return elapsedMs_;
            }

            /** Closes the scope early so its completed duration can feed a focused detail aggregate. */
            void Finish() noexcept
            {
                End();
            }

        private:
            friend class CaptureAdvancementDiagnostics;

            /** Records one duration, folds child data upward, and checks the periodic report boundary. */
            void End() noexcept
            {
                if (!diagnostics_)
                    return;
                const double elapsedMs = Milliseconds(Clock::now() - started_);
                elapsedMs_ = elapsedMs;
                const double exclusiveMs = (std::max)(0.0, elapsedMs - childrenMs_);
                auto* completedDiagnostics = diagnostics_;
                completedDiagnostics->Record(*this, elapsedMs, exclusiveMs);
                CaptureAdvancementDiagnostics::Top = parent_;
                diagnostics_ = nullptr;
                if (!parent_)
                {
                    completedDiagnostics->ReportIfDue();
                    if (node_ == Node::ServiceAdvance)
                    {
                        completedDiagnostics->lastServiceCallbackReturn_ = Clock::now();
                        completedDiagnostics->lastServiceCallbackReturnValid_ = true;
                    }
                }
            }

            CaptureAdvancementDiagnostics* diagnostics_ = nullptr;
            Node node_;
            Scope* parent_ = nullptr;
            Clock::time_point started_{};
            double childrenMs_ = 0.0;
            double elapsedMs_ = 0.0;
            Context labels_{};
            std::array<Metric, size_t(Node::Count)> nested_{};
        };

        /** Records entry-to-entry spacing separately from time spent inside the service callback. */
        void ObserveServiceCallback() noexcept
        {
            const auto now = Clock::now();
            if (lastServiceCallbackValid_)
            {
                const double intervalMs = Milliseconds(now - lastServiceCallback_);
                serviceEntryIntervals_.AddCall(intervalMs, intervalMs);
            }
            if (lastServiceCallbackReturnValid_)
            {
                const double gapMs = Milliseconds(now - lastServiceCallbackReturn_);
                serviceIdleGaps_.AddCall(gapMs, gapMs);
            }
            lastServiceCallback_ = now;
            lastServiceCallbackValid_ = true;
        }

    private:
        /** Records completed scopes and copies only slow-call evidence into the fixed ring. */
        void Record(Scope& scope, double elapsedMs, double exclusiveMs) noexcept
        {
            const size_t nodeIndex = size_t(scope.node_);
            if (nodeIndex < CallMetrics.size())
                CallMetrics[nodeIndex].AddCall(elapsedMs, exclusiveMs);
            if (scope.parent_)
            {
                scope.parent_->childrenMs_ += elapsedMs;
                scope.parent_->nested_[nodeIndex].Add(elapsedMs, exclusiveMs);
                for (size_t index = 0; index < scope.nested_.size(); ++index)
                    scope.parent_->nested_[index].Merge(scope.nested_[index]);
            }
            if (nodeIndex < CallMetrics.size() && elapsedMs > 10.0)
                RetainSlowCall(scope, elapsedMs);
        }

        /** Retains at most eight slow calls, replacing the shortest retained sample when needed. */
        void RetainSlowCall(const Scope& scope, double elapsedMs) noexcept
        {
            size_t destination = SlowCalls.size();
            for (size_t index = 0; index < SlowCalls.size(); ++index)
            {
                if (!SlowCalls[index].Occupied)
                {
                    destination = index;
                    break;
                }
            }
            if (destination == SlowCalls.size())
            {
                destination = 0;
                for (size_t index = 1; index < SlowCalls.size(); ++index)
                    if (SlowCalls[index].DurationMs < SlowCalls[destination].DurationMs)
                        destination = index;
                if (elapsedMs <= SlowCalls[destination].DurationMs)
                    return;
            }
            SlowCall& sample = SlowCalls[destination];
            sample = {};
            sample.Occupied = true;
            sample.Kind = scope.node_;
            sample.UnixTimestampMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                (std::chrono::system_clock::now() -
                    std::chrono::duration_cast<std::chrono::system_clock::duration>(
                        std::chrono::duration<double, std::milli>(elapsedMs))).time_since_epoch()).count());
            sample.DurationMs = elapsedMs;
            sample.Labels = scope.labels_;
            sample.Nested = scope.nested_;
        }

        /** Emits one bounded ten-second summary and its retained slow-call details. */
        void ReportIfDue() noexcept
        {
            const auto now = Clock::now();
            if (now - reportStarted_ < std::chrono::seconds(10))
                return;
            Text summary;
            summary.Append("MiniMap: TerrainCaptureTiming intervalMs=%.3f serviceEntryInterval=count:%llu total:%.3f mean:%.3f max:%.3f >10:%llu >100:%llu >500:%llu >1000:%llu serviceIdleGap=count:%llu total:%.3f mean:%.3f max:%.3f >10:%llu >100:%llu >500:%llu >1000:%llu",
                Milliseconds(now - reportStarted_), serviceEntryIntervals_.Calls,
                serviceEntryIntervals_.TotalMs, Mean(serviceEntryIntervals_),
                serviceEntryIntervals_.MaximumMs, serviceEntryIntervals_.Exceedances[0],
                serviceEntryIntervals_.Exceedances[1], serviceEntryIntervals_.Exceedances[2],
                serviceEntryIntervals_.Exceedances[3], serviceIdleGaps_.Calls,
                serviceIdleGaps_.TotalMs, Mean(serviceIdleGaps_), serviceIdleGaps_.MaximumMs,
                serviceIdleGaps_.Exceedances[0], serviceIdleGaps_.Exceedances[1],
                serviceIdleGaps_.Exceedances[2], serviceIdleGaps_.Exceedances[3]);
            AppendCallMetric(summary, "batchRequest", CallMetrics[0]);
            AppendCallMetric(summary, "serviceAdvance", CallMetrics[1]);
            AppendCallMetric(summary, "sessionAdvance", CallMetrics[2]);
            AppendCallMetric(summary, "captureAdvance", CallMetrics[3]);
            summary.Emit();
            for (const auto& sample : SlowCalls)
                if (sample.Occupied)
                    EmitSlowCall(sample);
            CallMetrics = {};
            serviceEntryIntervals_ = {};
            serviceIdleGaps_ = {};
            SlowCalls = {};
            reportStarted_ = Clock::now();
        }

        /** Appends one call aggregate with inclusive/exclusive totals and strict exceedance counts. */
        static void AppendCallMetric(Text& text, const char* label, const CallMetric& metric) noexcept
        {
            const double meanMs = Mean(metric);
            text.Append(" %s=count:%llu inclusiveTotalMs:%.3f meanInclusiveMs:%.3f maxInclusiveMs:%.3f exclusiveTotalMs:%.3f >10:%llu >100:%llu >500:%llu >1000:%llu",
                label, metric.Calls, metric.TotalMs, meanMs, metric.MaximumMs, metric.ExclusiveMs,
                metric.Exceedances[0], metric.Exceedances[1], metric.Exceedances[2], metric.Exceedances[3]);
        }

        /** Emits one slow invocation with copied context and its nested inclusive/exclusive timings. */
        static void EmitSlowCall(const SlowCall& sample) noexcept
        {
            Text text;
            text.Append("MiniMap: TerrainCaptureSlowCall unixMs=%llu call=%s inclusiveMs=%.3f level=%s session=%s capture=%s nested=",
                sample.UnixTimestampMs, NodeNames[size_t(sample.Kind)], sample.DurationMs,
                sample.Labels.CaptureLevel.data(), sample.Labels.SessionPhase.data(),
                sample.Labels.CapturePhase.data());
            for (size_t index = 0; index < sample.Nested.size(); ++index)
            {
                const auto& metric = sample.Nested[index];
                if (metric.Calls)
                    text.Append("%s%s:%llu/inclusive:%.3f/exclusive:%.3f", index ? "," : "",
                        NodeNames[index], metric.Calls, metric.TotalMs, metric.ExclusiveMs);
            }
            text.Emit();
        }

        /** Returns a safe mean for empty or populated timing aggregates. */
        static double Mean(const Metric& metric) noexcept
        {
            return metric.Calls ? metric.TotalMs / static_cast<double>(metric.Calls) : 0.0;
        }

        static constexpr std::array<const char*, size_t(Node::Count)> NodeNames{
            "batchRequest", "serviceAdvance", "sessionAdvance", "captureAdvance",
            "batchValidation", "cacheAdmission", "rootRequest", "worldInit", "nativeWorldInit",
            "worldComponents", "sourceSetup", "partitionUpdate", "levelUpdate",
            "residencyCheck", "actorRouting", "retirementCleanup", "capturePreparation",
            "componentCollection", "meshExclusion", "meshPathMatch", "componentRegistration", "hideComponent",
            "sceneSubmit", "fencePoll", "readbackAdvance"
        };

        static_assert(NodeNames.size() == size_t(Node::Count));
        static constexpr size_t SlowCallCapacity = 8;
        std::array<CallMetric, 4> CallMetrics{};
        std::array<SlowCall, SlowCallCapacity> SlowCalls{};
        CallMetric serviceEntryIntervals_{};
        CallMetric serviceIdleGaps_{};
        Clock::time_point lastServiceCallback_{};
        Clock::time_point lastServiceCallbackReturn_{};
        bool lastServiceCallbackValid_ = false;
        bool lastServiceCallbackReturnValid_ = false;
        Clock::time_point reportStarted_ = Clock::now();
        static inline thread_local Scope* Top = nullptr;
    };

    /** Shares one fixed-size capture timing aggregate across the existing client terrain diagnostics. */
    inline CaptureAdvancementDiagnostics CaptureAdvancement;
}
#endif
