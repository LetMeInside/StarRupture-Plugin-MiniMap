// Converts StarRupture SDK object pointers to and from SDK-independent Terrain handles.
// Conversions preserve pointer identity only and remain confined to the host integration.
#pragma once

#if defined(MODLOADER_CLIENT_BUILD)
#include <MiniMapLib/Services/Map/Terrain/Native/TerrainNativeHandles.h>

namespace SDK
{
    class UClass;
    class UObject;
    class UWorld;
    class UPackage;
    class UWorldPartitionSubsystem;
    class UWorldPartition;
    class UWorldSubsystem;
}

namespace MiniMapTerrainSource::Host
{
    /** Defines the sole host boundary for opaque Terrain object handles. */
    class StarRuptureTerrainHandleAdapter final
    {
    public:
        /** Wraps a borrowed SDK class pointer without retaining or validating it. */
        static MiniMapLib::Services::Map::Terrain::Native::ClassHandle ToHandle(SDK::UClass* value) noexcept;

        /** Unwraps the same borrowed SDK class pointer; does not establish object validity. */
        static SDK::UClass* ToSdk(MiniMapLib::Services::Map::Terrain::Native::ClassHandle value) noexcept;

        /** Wraps a borrowed SDK object pointer without retaining or validating it. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase ToHandle(SDK::UObject* value) noexcept;

        /** Unwraps the same borrowed SDK object pointer; does not establish object validity. */
        static SDK::UObject* ToSdk(MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase value) noexcept;

        /** Wraps a borrowed const subsystem default object for identity-only admission callbacks. */
        static MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase ToHandle(
            const SDK::UWorldSubsystem* value) noexcept;

        /** Unwraps the subsystem type required by the validated original admission continuation. */
        static const SDK::UWorldSubsystem* ToSdkWorldSubsystem(
            MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase value) noexcept;

        /** Wraps a borrowed SDK world pointer without retaining or validating it. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldHandle ToHandle(SDK::UWorld* value) noexcept;

        /** Unwraps the same borrowed SDK world pointer; does not establish object validity. */
        static SDK::UWorld* ToSdk(MiniMapLib::Services::Map::Terrain::Native::WorldHandle value) noexcept;

        /** Wraps a borrowed SDK World Partition subsystem pointer without retaining it. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle ToHandle(
            SDK::UWorldPartitionSubsystem* value) noexcept;

        /** Unwraps the same borrowed SDK World Partition subsystem pointer. */
        static SDK::UWorldPartitionSubsystem* ToSdk(
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle value) noexcept;

        /** Wraps a borrowed SDK World Partition pointer without establishing validity. */
        static MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle ToHandle(
            SDK::UWorldPartition* value) noexcept;

        /** Unwraps the same borrowed SDK World Partition pointer. */
        static SDK::UWorldPartition* ToSdk(
            MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle value) noexcept;

        /** Wraps a borrowed SDK package pointer without retaining it. */
        static MiniMapLib::Services::Map::Terrain::Native::PackageHandle ToHandle(SDK::UPackage* value) noexcept;

        /** Unwraps the same borrowed SDK package pointer. */
        static SDK::UPackage* ToSdk(MiniMapLib::Services::Map::Terrain::Native::PackageHandle value) noexcept;
    };
}
#endif
