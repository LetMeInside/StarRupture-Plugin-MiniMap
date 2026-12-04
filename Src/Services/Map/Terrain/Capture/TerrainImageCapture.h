// Owns one native terrain capture, its readback and provider-encoded output.
// The initialized resident private world is borrowed; this operation never streams or retires it.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "../ITerrainDataProvider.h"
#include "PrivateWorldNative.h"
#include "TerrainImageReadback.h"
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
#include "Native/PixTerrainCapture.h"
#endif
#include <chrono>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
namespace SDK { class UWorld; class AActor; class USceneComponent; class UTextureRenderTarget2D; }
namespace Services::Map::Terrain { class TerrainService; }

namespace Services::Map::Terrain::Capture
{
    /** One explicit game-thread image operation with finite native warm-up submissions and a final capture.
     * The session owner must keep the world initialized and resident until Retired, including cancellation.
     * Calls must be serialized and nonreentrant. Destruction requires Inactive or acknowledged Retired.
     * Projection depth clipping is requested; renderer culling/Nanite slab isolation is not proven.
     */
    class TerrainImageCapture final
    {
    public:
        /** Separates ordered submission completion from resource cleanup and logical cancellation. */
        enum class Status { Inactive, Preparing, WarmingUp, Submitted, ReadingBack,
            ReadingBackDepth, Processing, Ready, Retiring, Retired };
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
         * rejectionReason receives a stable pre-ownership admission code when supplied.
         */
        bool Submit(SDK::UWorld* residentWorld, const ITerrainDataProvider::CaptureDefinition& definition,
            const char** rejectionReason = nullptr);
        /** Polls the existing RHI-thread ordering fence for Niagara preparation without blocking. */
        bool PollNiagaraPreparationFence(double& elapsedMilliseconds);
        /** Submits one renderer view through this capture's retained scene, target and view state. */
        bool SubmitNiagaraPreparationView();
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
        /** Moves paired float device-depth values after both readbacks retire and returns their pixel count. */
        std::unique_ptr<float[]> TakeProcessingDepthPixels(std::size_t& pixelCount) noexcept;
        /** Reports whether this operation requires its paired scene-depth result. */
        bool RequiresDepthIsolation() const noexcept { return definition_.IsolateFloorBySceneDepth; }
        /** Identifies the next advance that would submit final color and depth after warm-up. */
        bool IsFinalSubmissionPending() const noexcept
        {
            return status_ == Status::WarmingUp && warmupSubmissions_ >= kCaptureWarmupSubmissionCount;
        }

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
        /** Creates and retains a scene component, renderer view state and native render targets. */
        bool CreateResources();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Applies the development-only perspective reference pose to the retained capture component. */
        bool ConfigurePerspectiveReferenceTransform();
#endif
        /** Creates native capture objects and records the existing resource-creation duration. */
        bool PrepareCaptureResources();
        /** Configures color and optional float-depth targets without changing global rendering state. */
        void ConfigureResources();
        /** Submits normal warm-up/final views; final views also copy required depth in the same graph. */
        void AdvanceSubmission();
        /** Records outstanding renderer work and orders it behind the native fence. */
        void SubmitRendererView();
        /** Submits an off-screen orthographic view with optional same-submission depth output. */
        bool SubmitNormalView(bool includeDepth);
        /** Polls the native fence and accumulates only the synchronous call duration. */
        bool PollFenceWithTiming();
        /** Advances native retirement and records its synchronous game-thread duration. */
        void AdvanceRetirementWithTiming();
        /** Retains the color result, submits depth, or completes the paired readback. */
        void AdvanceReadback();
        /** Moves the completed color or depth buffer according to readingDepth, then starts the next phase. */
        void CompleteReadback(bool readingDepth);
        /** Marks paired CPU data ready after both readbacks retire. */
        void CompleteDepthReadback();
        /** Starts optional float-depth readback after the same-view conversion pass is scheduled. */
        void StartDepthReadback();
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
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        MiniMapNative::PixTerrainCapture pixCapture_;
#endif
        std::unique_ptr<std::uint16_t[]> processingPixels_;
        std::size_t processingPixelCount_ = 0;
        std::unique_ptr<float[]> processingDepthPixels_;
        std::size_t processingDepthPixelCount_ = 0;
        SDK::UWorld* world_ = nullptr;
        SDK::AActor* actor_ = nullptr;
        SDK::USceneComponent* component_ = nullptr;
        SDK::UTextureRenderTarget2D* target_ = nullptr;
        SDK::UTextureRenderTarget2D* depthTarget_ = nullptr;
        void* viewState_ = nullptr;
        std::atomic<std::uint8_t> depthConversionReceipt_{0};
        Status status_ = Status::Inactive;
        std::string reason_;
        std::uint32_t warmupSubmissions_ = 0;
        bool registered_ = false;
        bool componentDestroyed_ = false;
        bool actorDestroyAttempted_ = false;
        bool actorDestroyed_ = false;
        bool cleanupSubmitted_ = false;
        bool sceneRenderAttempted_ = false;
        bool advancing_ = false;
        std::chrono::steady_clock::time_point _niagaraPreparationFenceStarted{};
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        std::chrono::steady_clock::time_point preparationStart_;
        std::chrono::steady_clock::time_point preparationEnd_;
        std::chrono::steady_clock::time_point initialSubmissionStart_;
        std::chrono::steady_clock::time_point initialSubmissionEnd_;
        std::chrono::steady_clock::time_point finalSubmissionStart_;
        double finalRendererSubmissionMs_ = 0.0;
        double resourceCreationMs_ = 0.0;
        double gameThreadFencePollTotalMs_ = 0.0;
        double gameThreadFencePollMaxMs_ = 0.0;
        double gameThreadRetirementTotalMs_ = 0.0;
        double gameThreadRetirementMaxMs_ = 0.0;
        std::chrono::steady_clock::time_point readbackStart_;
        std::chrono::steady_clock::time_point readbackEnd_;
#endif
        static constexpr std::uint32_t kCaptureWarmupSubmissionCount = 10;
        // UE 5.6.1 DEFAULT_ORTHOFARPLANE resolves to UE_OLD_WORLD_MAX (2,097,152 cm).
        static constexpr double kDepthIsolationRenderingRangeCm = 2097152.0;
    };
}
#endif
