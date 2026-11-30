// Owns one native terrain capture, its component selection, readback and provider-encoded output.
// The initialized resident private world is borrowed; this operation never streams or retires it.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "../ITerrainDataProvider.h"
#include "PrivateWorldNative.h"
#include "TerrainImageReadback.h"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>
namespace SDK { class UWorld; class AActor; class UActorComponent; class UClass; class UStaticMeshComponent; class USceneCaptureComponent2D; class UTextureRenderTarget2D; }
namespace Services::Map::Terrain { class TerrainService; }

namespace Services::Map::Terrain::Capture
{
    /** One explicit game-thread image operation with a warm-up capture and a final capture.
     * The session owner must keep the world initialized and resident until Retired, including cancellation.
     * Calls must be serialized and nonreentrant. Destruction requires Inactive or acknowledged Retired.
     * Projection depth clipping is requested; renderer culling/Nanite slab isolation is not proven.
     */
    class TerrainImageCapture final
    {
    public:
        /** Separates ordered submission completion from resource cleanup and logical cancellation. */
        enum class Status { Inactive, Preparing, WarmingUp, Submitted, ReadingBack, Processing, Ready, Retiring, Retired };
        /** Creates inert ownership without native operations. */
        TerrainImageCapture();
        /** Prevents dropping outstanding native owners or fence storage. */
        ~TerrainImageCapture();
        /** Keeps native ownership unique and stationary. */
        TerrainImageCapture(const TerrainImageCapture&) = delete;
        /** Prevents replacing outstanding native resources. */
        TerrainImageCapture& operator=(const TerrainImageCapture&) = delete;
        /** Creates capture resources in an already resident private GamePreview world.
         * False may leave Retiring debt after a native setup failure; continue Advance until Retired.
         * Supports positive world-X image U and positive world-Y image V, matching CaptureBounds XY.
         * Rejects rotated, reflected, sheared or differently framed registration before native allocation.
         * The session's streaming source actor is borrowed only to omit it from the component inventory.
         * rejectionReason receives a stable pre-ownership admission code when supplied.
         */
        bool Submit(SDK::UWorld* residentWorld, const ITerrainDataProvider::CaptureDefinition& definition,
            const SDK::AActor* streamingSourceActor, const char** rejectionReason = nullptr);
        /** Advances native capture, GPU readback and cleanup without native waits/world ticks. */
        void Advance();
        /** Withdraws image/target eligibility immediately; Advance drains readback and ordered cleanup. */
        void RequestRetirement() noexcept;
        /** Blocks only at explicit lifecycle teardown until this capture's native work and cleanup are acknowledged. */
        bool RetireSynchronously();
        /** Processing means owned CPU pixels transferred after GPU completion and readback retirement. */
        Status GetStatus() const noexcept { return status_; }
        /** Returns rejection/failure text without implying successful retirement. */
        const std::string& GetReason() const noexcept { return reason_; }
        /** Moves pixels only after successful readback completion and native readback retirement. */
        std::unique_ptr<std::uint16_t[]> TakeProcessingPixels(std::size_t& elementCount) noexcept;

    private:
        friend class ::Services::Map::Terrain::TerrainService;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        friend class PrivateStreamingSession;
#endif
        /** Requires existing bindings, the game thread and no GC, purge or engine exit; reports the first blocker. */
        static bool CanAdvance(const char** rejectionReason = nullptr);
        /** Returns the first game-thread or temporary engine-lifecycle guard that blocks admission. */
        static const char* GetExecutionAdmissionBlocker();
        /** Returns a stable code when a required native capture binding is missing. */
        static const char* GetNativeBindingBlocker();
        /** Validates provider dimensions and returns the native capture extent. */
        static bool GetCaptureDimensions(const ITerrainDataProvider::CaptureDefinition& definition,
            std::uint32_t& widthPixels, std::uint32_t& heightPixels) noexcept;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Maps capture progression state to a stable development timing label. */
        static const char* StatusName(Status status) noexcept;
#endif
        /** Rejects geometry unsupported by this fixed downward view and unrepresentable projection values. */
        static bool IsGeometrySupported(const ITerrainDataProvider::CaptureDefinition& definition);
        /** Creates and retains an actor, capture component and native render target. */
        bool CreateResources();
        /** Separates native resource construction from the existing component exclusion pass. */
        bool PrepareCaptureResources(const SDK::AActor* streamingSourceActor);
        /** Collects resident components for configured mesh exclusions only. */
        bool ApplyComponentConfiguration(const SDK::AActor* streamingSourceActor);
        /** Returns borrowed components from valid resident-level actors, omitting the two infrastructure actors. */
        std::vector<SDK::UActorComponent*> CollectResidentComponents(const SDK::AActor* streamingSourceActor) const;
        /** Adds registered matching mesh components to the capture's weak hidden list. */
        bool ApplyMeshExclusions(std::span<SDK::UActorComponent* const> components);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Holds per-pass match counts and separated synchronous sub-operation durations. */
        struct MeshExclusionTiming final
        {
            std::size_t Matched = 0;
            std::size_t RegistrationCalls = 0;
            std::size_t HideCalls = 0;
            double PathMatchingMs = 0.0;
            double RegistrationMs = 0.0;
            double HideComponentMs = 0.0;
        };
        /** Processes one component and records only the existing path, registration and hide operations. */
        bool ApplyMeshExclusion(SDK::UActorComponent* actorComponent, SDK::UClass* staticMeshComponentClass,
            MeshExclusionTiming& timing);
        /** Times one exact configured mesh-path match. */
        bool MatchesExcludedMeshWithTiming(const SDK::UStaticMeshComponent* component,
            MeshExclusionTiming& timing) const;
        /** Times the existing registration predicate without changing native ownership checks. */
        bool IsComponentRegisteredWithTiming(SDK::UStaticMeshComponent* component,
            MeshExclusionTiming& timing) const;
        /** Times the existing native hide call; list mutation remains inside that engine call. */
        void HideExcludedComponentWithTiming(SDK::UStaticMeshComponent* component,
            MeshExclusionTiming& timing);
#endif
        /** Compares the component's top-level mesh object path with the configured exact paths. */
        bool MatchesExcludedMesh(const SDK::UStaticMeshComponent* component) const;
        /** Configures independent rendering, opaque target clear and manual final-color output. */
        void ConfigureResources();
        /** Sets capture-local native standard bloom parameters. */
        void ConfigurePostProcessing();
        /** Writes the explicit reversed-Z slab matrix and disables automatic plane/view adjustments. */
        void ConfigureProjection();
        /** Applies named view flags through the native setter without retaining SDK array storage. */
        void ConfigureBackground();
        /** Submits the warm-up or final scene, or begins HDR readback after the final submission fence. */
        void AdvanceSubmission();
        /** Records outstanding scene work and orders the submitted capture behind the native fence. */
        void SubmitSceneCapture();
        /** Polls the native fence and accumulates only the synchronous call duration. */
        bool PollFenceWithTiming();
        /** Advances native retirement and records its synchronous game-thread duration. */
        void AdvanceRetirementWithTiming();
        /** Waits for actual GPU/callback retirement before transferring CPU pixels to processing. */
        void AdvanceReadback();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Logs native capture/readback phases without treating worker time as game-thread blocking. */
        void LogReadbackTiming() const;
        /** Logs accumulated game-thread fence polling and asynchronous resource-retirement call time. */
        void LogRetirementTiming() const;
#endif
        /** Detaches/destroys only capture-owned objects, then fences their deferred render cleanup. */
        void AdvanceRetirement();
        /** Waits for accepted scene rendering and readback GPU work without issuing an image. */
        bool DrainCaptureRenderWork();
        /** Completes existing capture-object cleanup and its ordered render fence. */
        bool FinishSynchronousRetirement();
        /** Balances native object references only after the final cleanup fence completes. */
        void ReleaseResources();

        ITerrainDataProvider::CaptureDefinition definition_;
        PrivateWorldNative native_;
        TerrainImageReadback readback_;
        std::unique_ptr<std::uint16_t[]> processingPixels_;
        std::size_t processingPixelCount_ = 0;
        SDK::UWorld* world_ = nullptr;
        SDK::AActor* actor_ = nullptr;
        SDK::USceneCaptureComponent2D* component_ = nullptr;
        SDK::UTextureRenderTarget2D* target_ = nullptr;
        Status status_ = Status::Inactive;
        std::string reason_;
        std::int64_t lastWarmupFrame_ = 0;
        std::uint32_t warmupTicks_ = 0;
        bool registered_ = false;
        bool componentDestroyed_ = false;
        bool actorDestroyAttempted_ = false;
        bool actorDestroyed_ = false;
        bool cleanupSubmitted_ = false;
        bool sceneCaptureAttempted_ = false;
        bool advancing_ = false;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        std::chrono::steady_clock::time_point preparationStart_;
        std::chrono::steady_clock::time_point preparationEnd_;
        std::chrono::steady_clock::time_point initialSubmissionStart_;
        std::chrono::steady_clock::time_point initialSubmissionEnd_;
        std::chrono::steady_clock::time_point finalSubmissionStart_;
        double finalSceneCaptureCallMs_ = 0.0;
        double resourceCreationMs_ = 0.0;
        double residentComponentCollectionMs_ = 0.0;
        double meshExclusionMs_ = 0.0;
        double gameThreadFencePollTotalMs_ = 0.0;
        double gameThreadFencePollMaxMs_ = 0.0;
        double gameThreadRetirementTotalMs_ = 0.0;
        double gameThreadRetirementMaxMs_ = 0.0;
        std::chrono::steady_clock::time_point readbackStart_;
        std::chrono::steady_clock::time_point readbackEnd_;
#endif
        static constexpr std::uint32_t kCaptureWarmupTicks = 10;
    };
}
#endif
