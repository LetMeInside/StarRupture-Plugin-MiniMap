// Implements pointer-identity conversions at the StarRupture host boundary.
#if defined(MODLOADER_CLIENT_BUILD)
#include "StarRuptureTerrainHandleAdapter.h"
#include "SDK/Engine_classes.hpp"

namespace MiniMapTerrainSource::Host
{
    /** Wraps a borrowed SDK class pointer without retaining or validating it. */
    MiniMapLib::Services::Map::Terrain::Native::ClassHandle StarRuptureTerrainHandleAdapter::ToHandle(
        SDK::UClass* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::ClassHandle::FromOpaque(value);
    }

    /** Unwraps the same borrowed SDK class pointer; does not establish object validity. */
    SDK::UClass* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::ClassHandle value) noexcept
    {
        return static_cast<SDK::UClass*>(value.GetOpaque());
    }

    /** Wraps a borrowed SDK object pointer without retaining or validating it. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainHandleAdapter::ToHandle(
        SDK::UObject* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(value);
    }

    /** Unwraps the same borrowed SDK object pointer; does not establish object validity. */
    SDK::UObject* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase value) noexcept
    {
        return static_cast<SDK::UObject*>(value.GetOpaque());
    }

    /** Wraps the existing const subsystem identity without changing its lifetime or access rights. */
    MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase StarRuptureTerrainHandleAdapter::ToHandle(
        const SDK::UWorldSubsystem* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase::FromOpaque(
            const_cast<SDK::UObject*>(static_cast<const SDK::UObject*>(value)));
    }

    /** Restores the validated subsystem argument type at the host callback boundary. */
    const SDK::UWorldSubsystem* StarRuptureTerrainHandleAdapter::ToSdkWorldSubsystem(
        MiniMapLib::Services::Map::Terrain::Native::ObjectHandleBase value) noexcept
    {
        return static_cast<const SDK::UWorldSubsystem*>(static_cast<SDK::UObject*>(value.GetOpaque()));
    }

    /** Wraps a borrowed SDK world pointer without retaining or validating it. */
    MiniMapLib::Services::Map::Terrain::Native::WorldHandle StarRuptureTerrainHandleAdapter::ToHandle(
        SDK::UWorld* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::WorldHandle::FromOpaque(value);
    }

    /** Unwraps the same borrowed SDK world pointer; does not establish object validity. */
    SDK::UWorld* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::WorldHandle value) noexcept
    {
        return static_cast<SDK::UWorld*>(value.GetOpaque());
    }

    /** Wraps a borrowed SDK World Partition subsystem pointer without retaining it. */
    MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle
        StarRuptureTerrainHandleAdapter::ToHandle(SDK::UWorldPartitionSubsystem* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle::FromOpaque(value);
    }

    /** Unwraps the same borrowed SDK World Partition subsystem pointer. */
    SDK::UWorldPartitionSubsystem* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionSubsystemHandle value) noexcept
    {
        return static_cast<SDK::UWorldPartitionSubsystem*>(value.GetOpaque());
    }

    /** Wraps the existing SDK partition identity without retaining or dereferencing it. */
    MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle StarRuptureTerrainHandleAdapter::ToHandle(
        SDK::UWorldPartition* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle::FromOpaque(value);
    }

    /** Restores the existing SDK partition parameter type at the host adapter boundary. */
    SDK::UWorldPartition* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::WorldPartitionHandle value) noexcept
    {
        return static_cast<SDK::UWorldPartition*>(value.GetOpaque());
    }

    /** Wraps a borrowed SDK package pointer without retaining it. */
    MiniMapLib::Services::Map::Terrain::Native::PackageHandle StarRuptureTerrainHandleAdapter::ToHandle(
        SDK::UPackage* value) noexcept
    {
        return MiniMapLib::Services::Map::Terrain::Native::PackageHandle::FromOpaque(value);
    }

    /** Unwraps the same borrowed SDK package pointer. */
    SDK::UPackage* StarRuptureTerrainHandleAdapter::ToSdk(
        MiniMapLib::Services::Map::Terrain::Native::PackageHandle value) noexcept
    {
        return static_cast<SDK::UPackage*>(value.GetOpaque());
    }
}
#endif
