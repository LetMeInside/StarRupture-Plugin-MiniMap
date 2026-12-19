// Owns a genuine engine package-load completion and its request-specific destruction acknowledgement.
// This low-level bridge creates no world context, partition, streaming source or gameplay state.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeBindings.h>
#include <cstdint>
#include <memory>

namespace MiniMapNative { struct PackageLoadApi; }

namespace MiniMap::Adapters::Terrain::Capture
{
    /** Owns one asynchronous root request, GamePreview preload association and callback completion graph.
     * Callers supply an absent unique destination and keep native bindings/plugin code available
     * through native retirement, ownership transfer and destruction. No request is submitted automatically.
     */
    class PackageLoadOperation final : public MiniMapLib::Services::Map::Terrain::Native::IPackageLoadRequest
    {
    public:
        /** Describes the logical result separately from native callback retirement. */
        using Result = MiniMapLib::Services::Map::Terrain::Native::PackageLoadResult;

        /** Creates an inert operation without engine allocation or loading. */
        PackageLoadOperation() = default;
        /** Requires native retirement, then removes preload identity and releases any untransferred completion owners. */
        ~PackageLoadOperation();
        /** Keeps native callback state and request identity with one stable owner. */
        PackageLoadOperation(const PackageLoadOperation&) = delete;
        /** Prevents replacing an operation with outstanding native ownership. */
        PackageLoadOperation& operator=(const PackageLoadOperation&) = delete;

        /** Loads source into a distinct externally chosen instance name using the native custom-name overload.
         * Each name is supplied as its comparison index and number, not native object storage.
         * Names must be valid package identities; this operation establishes/owns destination preload identity.
         * False may still leave retirement debt; consult IsNativeRetired before destroying the operation.
         */
        bool Submit(std::int32_t sourceComparisonIndex, std::uint32_t sourceNumber,
            std::int32_t instanceComparisonIndex, std::uint32_t instanceNumber) override;
        /** Invalidates logical delivery only; it does not cancel native async loading. */
        void Cancel() override;
        /** Waits for this positive native request ID only, outside reentrant engine loading callbacks.
         * Refuses suspended loading; confirms completion and destruction of all delegate captures after return.
         * May service required engine dependencies and block; never passes a global/empty request selection.
         */
        bool WaitForNativeRetirement() override;
        /** Observes callback destruction without flushing ordinary asynchronous acquisition. */
        bool PollNativeRetirement() noexcept override;
        /** Reports explicit native-return/destruction acknowledgement, independently of logical result. */
        bool IsNativeRetired() const noexcept override;
        /** Borrows the callback-owned package after retirement, including cancellation; null after transfer. */
        MiniMapLib::Services::Map::Terrain::Native::PackageHandle GetRetainedPackage() const noexcept override;
        /** Borrows the world discovered/retained during completion; null after transfer or for a non-world package. */
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle GetRetainedWorld() const noexcept override;
        /** Transfers callback-acquired references after native retirement; the caller adopts their ownership. */
        bool TransferRetainedObjects(MiniMapLib::Services::Map::Terrain::Native::RetainedPackageObjects& objects) override;
        /** Reports the logical outcome without implying initialization, readiness or native retirement. */
        Result GetResult() const noexcept override;

        /** Supplies bound genuine-header ABI entry points; missing bindings are a lifecycle violation. */
        static const MiniMapNative::PackageLoadApi& RequireNativeBindings();

    private:
        /** State is also retained by every genuine delegate copy until its native destruction. */
        struct State;
        /** Rejects non-game-thread or reentrant ownership transitions before calling the loader. */
        bool CanEnterNative() const noexcept;

        std::shared_ptr<State> state_;
        std::int32_t requestId_ = 0;
        bool nativeRetired_ = true;
        bool insideNativeCall_ = false;
    };
}
#endif
