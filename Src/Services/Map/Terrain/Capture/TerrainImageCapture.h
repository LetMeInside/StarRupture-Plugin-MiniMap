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
namespace SDK { class UWorld; class AActor; class UStaticMeshComponent; class USceneCaptureComponent2D; class UTextureRenderTarget2D; }
namespace Services::Map::Terrain { class TerrainService; }

namespace Services::Map::Terrain::Capture
{
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
    /** Owns one capture's temporary RGB samples until the opt-in diagnostic exporter consumes them. */
    struct TerrainCaptureDiagnosticPixels final
    {
        std::vector<std::uint8_t> FinalRgbPixels;
        std::vector<float> CaptureLinearRgb;
        std::uint32_t FinalWidthPixels = 0;
        std::uint32_t FinalHeightPixels = 0;
        std::uint32_t CaptureWidthPixels = 0;
        std::uint32_t CaptureHeightPixels = 0;
    };
#endif

    /** One explicit game-thread image operation with a warm-up capture and a final capture.
     * The session owner must keep the world initialized and resident until Retired, including cancellation.
     * Calls must be serialized and nonreentrant. Destruction requires Inactive or acknowledged Retired.
     * Projection depth clipping is requested; renderer culling/Nanite slab isolation is not proven.
     */
    class TerrainImageCapture final
    {
    public:
        /** Separates ordered submission completion from resource cleanup and logical cancellation. */
        enum class Status { Inactive, Preparing, WarmingUp, Submitted, ReadingBack, Ready, Retiring, Retired };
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
         */
        bool Submit(SDK::UWorld* residentWorld, const ITerrainDataProvider::CaptureDefinition& definition,
            bool retainDiagnosticPixels, const SDK::AActor* streamingSourceActor);
        /** Advances capture, genuine GPU readback, output encoding and cleanup without native waits/world ticks. */
        void Advance();
        /** Withdraws image/target eligibility immediately; Advance drains readback and ordered cleanup. */
        void RequestRetirement() noexcept;
        /** Blocks only at explicit lifecycle teardown until this capture's native work and cleanup are acknowledged. */
        bool RetireSynchronously();
        /** Ready means validated encoded pixels after GPU copy completion and readback retirement. */
        Status GetStatus() const noexcept { return status_; }
        /** Returns rejection/failure text without implying successful retirement. */
        const std::string& GetReason() const noexcept { return reason_; }
        /** Borrows the target only while Ready. No external native uses may outlive RequestRetirement. */
        SDK::UTextureRenderTarget2D* GetRenderTarget() const noexcept;
        /** Shares completed immutable encoded pixels only while Ready, without raw/native resources.
         * An issued owner survives operation cleanup. Cancellation withdraws further issuance.
         */
        std::shared_ptr<const TerrainImage> GetImage() const noexcept;

    private:
        friend class ::Services::Map::Terrain::TerrainService;
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        friend class PrivateStreamingSession;
#endif
        /** Requires existing bindings, the game thread and no GC, purge or engine exit. */
        static bool CanAdvance();
        /** Validates provider dimensions and returns the native capture extent. */
        static bool GetCaptureDimensions(const ITerrainDataProvider::CaptureDefinition& definition,
            std::uint32_t& widthPixels, std::uint32_t& heightPixels) noexcept;
        /** Rejects geometry unsupported by this fixed downward view and unrepresentable projection values. */
        static bool IsGeometrySupported(const ITerrainDataProvider::CaptureDefinition& definition);
        /** Converts each integer source footprint in linear float space to opaque RGB or RGBA output. */
        static bool DownsamplePixels(std::span<const float> capturePixels,
            std::uint32_t captureWidth, std::uint32_t captureHeight,
            std::uint32_t finalWidth, std::uint32_t finalHeight, bool sRgb, bool rgba8,
            std::vector<std::uint8_t>& finalPixels);
        /** Applies the established channel transfer directly when one source sample maps to each output pixel. */
        static void ConvertEqualResolutionPixels(std::span<const float> capturePixels,
            std::size_t pixelCount, bool sRgb, bool rgba8,
            std::vector<std::uint8_t>& finalPixels);
        /** Averages each integer footprint in linear HDR before the established output transfer. */
        static void DownsampleIntegerFootprints(std::span<const float> capturePixels,
            std::uint32_t captureWidth, std::uint32_t finalWidth,
            std::uint32_t finalHeight, std::uint32_t ratio,
            bool sRgb, bool rgba8, std::vector<std::uint8_t>& finalPixels);
        /** Sets pixels outside the registered world-space box union to opaque black, including RGBA alpha. */
        static bool ApplyInclusionMask(std::span<std::uint8_t> rgbPixels,
            std::uint32_t widthPixels, std::uint32_t heightPixels,
            const TerrainImage::Registration& registration,
            std::span<const ITerrainDataProvider::CaptureDefinition::InclusionBox> inclusionBoxes);
        /** Produces a conservative clipped image-space rectangle enclosing one oriented box. */
        static bool TryGetInclusionBoxPixelBounds(
            const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            const TerrainImage::Registration& registration,
            std::uint32_t widthPixels, std::uint32_t heightPixels,
            double cosine, double sine,
            std::uint32_t& minimumX, std::uint32_t& minimumY,
            std::uint32_t& maximumX, std::uint32_t& maximumY);
        /** Tests one world point against one oriented half-open inclusion box. */
        static bool IsInsideInclusionBox(TerrainImage::Point worldPoint,
            const ITerrainDataProvider::CaptureDefinition::InclusionBox& box,
            double cosine, double sine) noexcept;
        /** Encodes or transfers final masked pixels into the provider-selected immutable payload. */
        bool EncodeOutputPayload(std::vector<std::uint8_t>& finalPixels,
            bool rgba8, std::vector<std::uint8_t>& payload);
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Copies only diagnostic RGB channels from final RGBA8 pixels into the opt-in PNG buffer. */
        static std::vector<std::uint8_t> CreateDiagnosticRgbPixels(std::span<const std::uint8_t> rgbaPixels);
#endif
        /** Converts a tone-curved linear channel to the requested canonical byte transfer. */
        static std::uint8_t EncodeOutputChannel(double linear, bool sRgb) noexcept;
        /** Creates and retains an actor, capture component and native render target. */
        bool CreateResources();
        /** Collects resident components for configured mesh exclusions only. */
        bool ApplyComponentConfiguration(const SDK::AActor* streamingSourceActor);
        /** Returns borrowed components from valid resident-level actors, omitting the two infrastructure actors. */
        std::vector<SDK::UActorComponent*> CollectResidentComponents(const SDK::AActor* streamingSourceActor) const;
        /** Adds registered matching mesh components to the capture's weak hidden list. */
        bool ApplyMeshExclusions(std::span<SDK::UActorComponent* const> components);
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
        /** Waits for actual GPU/callback retirement before output encoding and immutable publication. */
        void AdvanceReadback();
        /** Constructs validated immutable output in the provider-selected encoding. */
        bool CompleteImage();
#if MINIMAP_DEVELOPMENT_DIAGNOSTICS
        /** Logs synchronous conversion, masking, encoding and capture phase durations in milliseconds. */
        void LogCaptureTiming(std::chrono::steady_clock::time_point conversionStart,
            std::chrono::steady_clock::time_point maskStart,
            std::chrono::steady_clock::time_point maskEnd,
            std::chrono::steady_clock::time_point encodeStart) const;
        /** Encodes native-resolution linear samples for diagnostic export using the production transfer. */
        static std::vector<std::uint8_t> EncodeCaptureDiagnosticRgb(
            std::span<const float> samples, bool sRgb);
        /** Transfers transient pixels retained for the enabled diagnostic export. */
        TerrainCaptureDiagnosticPixels TakeDiagnosticPixels() noexcept;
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
        std::shared_ptr<const TerrainImage> image_;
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
        std::chrono::steady_clock::time_point initialSubmissionStart_;
        std::chrono::steady_clock::time_point initialSubmissionEnd_;
        std::chrono::steady_clock::time_point finalSubmissionStart_;
        std::chrono::steady_clock::time_point readbackStart_;
        std::chrono::steady_clock::time_point readbackEnd_;
        bool retainDiagnosticPixels_ = false;
        TerrainCaptureDiagnosticPixels diagnosticPixels_;
#endif
        static constexpr std::uint32_t kCaptureWarmupTicks = 10;
    };
}
#endif
