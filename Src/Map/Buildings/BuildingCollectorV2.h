// Declares an independent, caller-driven StarRupture native acquisition collector.
#pragma once
#if defined(MODLOADER_CLIENT_BUILD)
#include "BuildingAcquiredFacts.h"
#include <MiniMapLib/Services/Map/Buildings/BuildingCandidateData.h>
#include <MiniMapLib/Services/Map/Buildings/IBuildingCollector.h>
#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace MiniMap::BuildingAcquisition
{
    /** Owns acquisition for one gameplay session; calls are serialized on the game thread.
     * Update advances acquisition without owning or terminating the session. The owner
     * must call ShutdownResources before native resources are destroyed or this collector
     * is destroyed. Reset and ShutdownResources remain explicit lifecycle operations.
     * This class registers nothing and has no singleton.
     */
    class BuildingCollectorV2 final : public ::MiniMapLib::Services::Map::Buildings::IBuildingCollector
    {
    public:
        /** Creates empty CPU state and fixes the Section grid and retry delay.
         * Accepted mutations use a 100 ms trailing-edge quiet period.
         * @param sectionSizeMapUnits Exact square Section size used by the existing map service grid.
         * @param retryInterval Positive retry delay after a failed or stale acquisition attempt.
         * @throws std::invalid_argument when the Section size or retry delay is invalid.
         */
        explicit BuildingCollectorV2(
            double sectionSizeMapUnits,
            std::chrono::milliseconds retryInterval = std::chrono::milliseconds{1000});
        /** Requires prior ShutdownResources; performs no implicit native shutdown. */
        ~BuildingCollectorV2() override;
        BuildingCollectorV2(const BuildingCollectorV2&) = delete;
        BuildingCollectorV2& operator=(const BuildingCollectorV2&) = delete;

        /** Roots per-instance acquisition metadata on the game thread; retries missing metadata. */
        bool InitializeResources();
        /** Releases native resources through the game-independent collector lifecycle. */
        void Shutdown() override;
        /** Accepts an exact finite positive request without excluding any entity; false leaves it unchanged. */
        bool SetAcquisitionRegion(const BuildingAcquiredFacts::Region& region) noexcept;
        /** Sets the policy applied when requested Section publications are constructed.
         * The default is enabled; a changed value does not alter the acquired dataset or its hash.
         * @param enabled Whether known drone rails remain eligible for candidate publication.
         */
        void SetRenderDroneRails(bool enabled) noexcept;
        /** Converts neutral map units directly to StarRupture native centimetres and applies the common validator. */
        bool SetAcquisitionRegion(
            const ::MiniMapLib::Services::Map::Buildings::BuildingCollectionRegion& region) noexcept override;
        /** Reads the hash of the committed regional dataset without advancing acquisition. */
        std::uint64_t AcquisitionHash() const noexcept override;
        /** Returns ordered retained Section publications from the last successful committed scan.
         * Throws when a non-empty request cannot be validated or the committed dataset is unavailable.
         */
        std::vector<std::shared_ptr<const ::MiniMapLib::Services::Map::Buildings::BuildingCandidatePublication>>
            AcquireSectionPublications(
                std::span<const ::MiniMapLib::Services::Map::Buildings::BuildingCollectionRegion> sectionRegions)
                const override;
        /** Advances due acquisition on the admitted game thread using MiniMapMap::GetWorld().
         * An unavailable world or uninitialized metadata leaves acquisition state untouched.
         * This does not establish, replace or terminate session ownership; native resources
         * remain the owner's responsibility.
         */
        void Update() override;
        /** Clears the committed regional result and query/session roots while native services remain live. */
        void Reset();
        /** Clears session then releases metadata/conversion roots; required before destruction. */
        void ShutdownResources();

    private:
        /** Creates the placement-content signature using shared six-decimal source precision. */
        static std::uint64_t ComputeOccurrenceSignature(const BuildingAcquiredFacts::Building& building) noexcept;

        /** Appends the canonical quaternion bytes using the established sign and component order. */
        static void AppendCanonicalQuaternion(
            std::uint64_t& hash,
            const BuildingAcquiredFacts::Quaternion& rotation) noexcept;

        /** Applies one FNV-1a byte step to the placement-content hash. */
        static void AppendHashByte(std::uint64_t& hash, std::uint8_t value) noexcept;

        /** Serializes an unsigned integer in little-endian order into the placement hash. */
        static void AppendHashInteger(std::uint64_t& hash, std::uint64_t value) noexcept;

        /** Serializes a floating component while canonicalizing signed zero. */
        static void AppendHashDouble(std::uint64_t& hash, double value) noexcept;

        /** Requires ready transform evidence and finite native map X/Y coordinates. */
        static bool HasValidMapPosition(const BuildingAcquiredFacts::Building& building) noexcept;

        struct State;
        std::unique_ptr<State> state_;
    };
}
#endif
