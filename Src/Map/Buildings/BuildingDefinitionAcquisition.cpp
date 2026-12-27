// Copies rooted authored definition and spline-profile values with per-instance metadata.
// It converts profile FRotator values to the established neutral quaternion convention.
#if defined(MODLOADER_CLIENT_BUILD)
#include "plugin_helpers.h"
#include "BuildingDefinitionAcquisition.h"
#include "Map/RuntimeFieldAccess.h"
#include "Native/NativeApi.h"
#include "Services/Objects.h"
#include "Services/Runtime.h"
#include <SDK/AuActorPlacement_classes.hpp>
#include <SDK/AuActorPlacement_structs.hpp>
#include <SDK/CoreUObject_structs.hpp>
#include <SDK/Chimera_classes.hpp>
#include <SDK/Engine_classes.hpp>
#include <SDK/Engine_parameters.hpp>
#include <SDK/Engine_structs.hpp>
#include <SDK/MassRepresentation_classes.hpp>
#include <SDK/MassSpawner_classes.hpp>
#include <SDK/MassSpawner_structs.hpp>
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

static_assert(sizeof(void*) == 0x08);
static_assert(sizeof(SDK::UObject) == 0x28);
static_assert(alignof(SDK::UObject) == 0x08);
static_assert(offsetof(SDK::UObject, Index) == 0x0C);
static_assert(sizeof(decltype(SDK::UObject::Index)) == 0x04);
static_assert(offsetof(SDK::UStruct, SuperStruct) == 0x40);
static_assert(sizeof(decltype(SDK::UStruct::SuperStruct)) == 0x08);
static_assert(offsetof(SDK::UClass, ClassDefaultObject) == 0x110);
static_assert(sizeof(decltype(SDK::UClass::ClassDefaultObject)) == 0x08);
static_assert(sizeof(SDK::FString) == 0x10);
static_assert(alignof(SDK::FString) == 0x08);
static_assert(sizeof(SDK::FAuAPMassSpawnedEntityType) == 0x38);
static_assert(alignof(SDK::FAuAPMassSpawnedEntityType) == 0x08);
static_assert(sizeof(decltype(SDK::FAuAPMassSpawnedEntityType::EntityConfig)) == 0x28);
static_assert(std::is_same_v<decltype(SDK::FAuAPMassSpawnedEntityType::EntityConfig),
    SDK::TSoftObjectPtr<SDK::UMassEntityConfigAsset>>);
static_assert(sizeof(decltype(SDK::FAuAPMassSpawnedEntityType::EntityConfigPtr)) == 0x08);
static_assert(std::is_same_v<decltype(SDK::FAuAPMassSpawnedEntityType::EntityConfigPtr),
    SDK::UMassEntityConfigAsset*>);
static_assert(sizeof(SDK::FMassEntityConfig) == 0x30);
static_assert(alignof(SDK::FMassEntityConfig) == 0x08);
static_assert(offsetof(SDK::FMassEntityConfig, Parent) == 0x00);
static_assert(offsetof(SDK::FMassEntityConfig, Traits) == 0x08);
static_assert(sizeof(decltype(SDK::FMassEntityConfig::Traits)) == 0x10);
static_assert(std::is_same_v<decltype(SDK::FMassEntityConfig::Parent), SDK::UMassEntityConfigAsset*>);
static_assert(std::is_same_v<decltype(SDK::FMassEntityConfig::Traits),
    SDK::TArray<SDK::UMassEntityTraitBase*>>);
static_assert(sizeof(decltype(SDK::UAuActorPlacementData::ActorClass)) == 0x28);
static_assert(sizeof(decltype(SDK::UAuActorPlacementData::EntityType)) == 0x38);
static_assert(sizeof(decltype(SDK::UAuActorPlacementData::BuildingID)) == 0x04);
static_assert(std::is_same_v<decltype(SDK::UAuActorPlacementData::ActorClass),
    SDK::TSoftClassPtr<SDK::UClass>>);
static_assert(std::is_same_v<decltype(SDK::UAuActorPlacementData::BuildingID), SDK::ECrBuildingID>);
static_assert(std::is_same_v<std::underlying_type_t<SDK::ECrBuildingID>, uint32_t>);
static_assert(sizeof(decltype(SDK::UCrBuildingData::Tags)) == 0x10);
static_assert(std::is_same_v<decltype(SDK::UCrBuildingData::Tags), SDK::TArray<SDK::FName>>);
static_assert(offsetof(SDK::UMassEntityConfigAsset, Config) == 0x30);
static_assert(sizeof(decltype(SDK::UMassEntityConfigAsset::Config)) == 0x30);
static_assert(offsetof(SDK::UMassVisualizationTrait, HighResTemplateActor) == 0xD0);
static_assert(offsetof(SDK::UMassVisualizationTrait, LowResTemplateActor) == 0xD8);
static_assert(offsetof(SDK::UBlueprintGeneratedClass, ComponentTemplates) == 0x220);
static_assert(sizeof(decltype(SDK::UBlueprintGeneratedClass::ComponentTemplates)) == 0x10);
static_assert(offsetof(SDK::UStaticMeshComponent, StaticMesh) == 0x588);
static_assert(offsetof(SDK::UStaticMesh, ExtendedBounds) == 0x240);
static_assert(offsetof(SDK::USceneComponent, RelativeLocation) == 0x140);
static_assert(offsetof(SDK::USceneComponent, RelativeRotation) == 0x158);
static_assert(offsetof(SDK::USceneComponent, RelativeScale3D) == 0x170);
static_assert(offsetof(SDK::USplineMeshComponent, SplineParams) == 0x630);
static_assert(offsetof(SDK::USplineMeshComponent, SplineUpDir) == 0x6E0);
static_assert(offsetof(SDK::USplineMeshComponent, ForwardAxis) == 0x754);
static_assert(sizeof(SDK::FSplineMeshParams) == 0xB0);
static_assert(alignof(SDK::FSplineMeshParams) == 0x08);
static_assert(offsetof(SDK::FSplineMeshParams, StartScale) == 0x30);
static_assert(offsetof(SDK::FSplineMeshParams, StartRoll) == 0x40);
static_assert(offsetof(SDK::FSplineMeshParams, EndRoll) == 0x44);
static_assert(offsetof(SDK::FSplineMeshParams, StartOffset) == 0x48);
static_assert(offsetof(SDK::FSplineMeshParams, EndScale) == 0x70);
static_assert(offsetof(SDK::FSplineMeshParams, EndOffset) == 0x98);
static_assert(sizeof(SDK::FBoxSphereBounds) == 0x38);
static_assert(alignof(SDK::FBoxSphereBounds) == 0x08);
static_assert(offsetof(SDK::FBoxSphereBounds, Origin) == 0x00);
static_assert(offsetof(SDK::FBoxSphereBounds, BoxExtent) == 0x18);
static_assert(offsetof(SDK::FBoxSphereBounds, SphereRadius) == 0x30);
static_assert(sizeof(SDK::FVector) == 0x18);
static_assert(alignof(SDK::FVector) == 0x08);
static_assert(offsetof(SDK::FVector, X) == 0x00);
static_assert(offsetof(SDK::FVector, Y) == 0x08);
static_assert(offsetof(SDK::FVector, Z) == 0x10);
static_assert(std::is_same_v<decltype(SDK::FVector::X), double>);
static_assert(sizeof(SDK::FVector2D) == 0x10);
static_assert(alignof(SDK::FVector2D) == 0x08);
static_assert(offsetof(SDK::FVector2D, X) == 0x00);
static_assert(offsetof(SDK::FVector2D, Y) == 0x08);
static_assert(sizeof(SDK::FRotator) == 0x18);
static_assert(alignof(SDK::FRotator) == 0x08);
static_assert(offsetof(SDK::FRotator, Pitch) == 0x00);
static_assert(offsetof(SDK::FRotator, Yaw) == 0x08);
static_assert(offsetof(SDK::FRotator, Roll) == 0x10);
static_assert(std::is_same_v<std::underlying_type_t<SDK::ESplineMeshAxis>, uint8_t>);
static_assert(static_cast<uint8_t>(SDK::ESplineMeshAxis::X) == 0x00);
static_assert(static_cast<uint8_t>(SDK::ESplineMeshAxis::Y) == 0x01);
static_assert(static_cast<uint8_t>(SDK::ESplineMeshAxis::Z) == 0x02);
static_assert(sizeof(SDK::FTopLevelAssetPath) == 0x10);
static_assert(alignof(SDK::FTopLevelAssetPath) == 0x04);
static_assert(offsetof(SDK::FTopLevelAssetPath, PackageName) == 0x00);
static_assert(sizeof(SDK::FSoftObjectPath) == 0x20);
static_assert(alignof(SDK::FSoftObjectPath) == 0x08);
static_assert(offsetof(SDK::FSoftObjectPath, AssetPath) == 0x00);
static_assert(sizeof(SDK::FName) == 0x08);
static_assert(alignof(SDK::FName) == 0x04);
static_assert(offsetof(SDK::FName, ComparisonIndex) == 0x00);
static_assert(std::is_same_v<decltype(SDK::FName::ComparisonIndex), int32_t>);
static_assert(offsetof(SDK::FName, Number) == 0x04);
static_assert(std::is_same_v<decltype(SDK::FName::Number), uint32_t>);
static_assert(sizeof(SDK::TSoftClassPtr<SDK::UClass>) == 0x28);
static_assert(alignof(SDK::TSoftClassPtr<SDK::UClass>) == 0x08);
static_assert(sizeof(SDK::TSoftObjectPtr<SDK::UMassEntityConfigAsset>) == 0x28);
static_assert(sizeof(SDK::Params::KismetSystemLibrary_Conv_SoftClassReferenceToString) == 0x38);
static_assert(offsetof(SDK::Params::KismetSystemLibrary_Conv_SoftClassReferenceToString, SoftClassReference) == 0x00);
static_assert(offsetof(SDK::Params::KismetSystemLibrary_Conv_SoftClassReferenceToString, ReturnValue) == 0x28);
static_assert(sizeof(SDK::Params::KismetSystemLibrary_Conv_SoftObjectReferenceToString) == 0x38);
static_assert(offsetof(SDK::Params::KismetSystemLibrary_Conv_SoftObjectReferenceToString, SoftObjectReference) == 0x00);
static_assert(offsetof(SDK::Params::KismetSystemLibrary_Conv_SoftObjectReferenceToString, ReturnValue) == 0x28);

namespace MiniMap::BuildingAcquisition
{
    using Facts = BuildingAcquiredFacts;
    using Status = Facts::Status;

    namespace
    {
        RuntimeFieldOffsets g_runtimeFieldOffsets{-1, -1, -1, -1, -1, -1, -1, -1, -1};
        bool g_runtimeFieldOffsetsPublished = false;
    }

    /** Roots conversion metadata independently; a Copy call retains it across reentry. */
    struct BuildingDefinitionAcquisition::Metadata
    {
        RuntimeFieldOffsets Fields;
        std::vector<SDK::UObject*> Roots;
        SDK::UObject* Library = nullptr;
        SDK::UClass* BuildingData = nullptr;
        SDK::UClass* ConfigAsset = nullptr;
        SDK::UClass* Blueprint = nullptr;
        SDK::UClass* SplineMesh = nullptr;
        SDK::UClass* Walkway = nullptr;
        SDK::UClass* CosmeticTrait = nullptr;
        SDK::UClass* VisualizationTrait = nullptr;
        SDK::UFunction* ClassConversion = nullptr;
        SDK::UFunction* ObjectConversion = nullptr;

        /** Releases balanced native roots while native services are still alive. */
        ~Metadata()
        {
            const auto* native = MiniMapNative::Get();
            assert(Roots.empty() || native);
            if (native)
                for (auto* root : Roots)
                    native->asset.releaseObject(root);
        }

        /** Finds resident metadata and roots it with allocation-safe bookkeeping. */
        SDK::UObject* Lookup(const wchar_t* path, SDK::UClass* type = nullptr, SDK::UObject* outer = nullptr)
        {
            auto* objects = Services::TryObjects();
            const auto result = objects->FindResident(type, outer, path, outer != nullptr);
            if (result.status.error != MiniMapLib::Services::Error::None)
            {
                LOG_ERROR("MiniMap: building metadata lookup failed path = %ls, error = %u, detail = %s",
                    path, static_cast<unsigned int>(result.status.error), result.status.detail.c_str());
            }
            auto* value = result.value ? *result.value : nullptr;
            if (value)
            {
                Roots.push_back(value);
                MiniMapNative::Get()->asset.retainObject(value);
            }
            return value;
        }

        /** Initializes required metadata only; destruction rolls back partial roots. */
        bool Initialize()
        {
            auto* libraryType = static_cast<SDK::UClass*>(Lookup(L"/Script/Engine.KismetSystemLibrary"));
            auto* functionType = static_cast<SDK::UClass*>(Lookup(L"/Script/CoreUObject.Function"));
            BuildingData = static_cast<SDK::UClass*>(Lookup(L"/Script/Chimera.CrBuildingData"));
            ConfigAsset = static_cast<SDK::UClass*>(Lookup(L"/Script/MassSpawner.MassEntityConfigAsset"));
            Blueprint = static_cast<SDK::UClass*>(Lookup(L"/Script/Engine.BlueprintGeneratedClass"));
            SplineMesh = static_cast<SDK::UClass*>(Lookup(L"/Script/Engine.SplineMeshComponent"));
            Walkway = static_cast<SDK::UClass*>(Lookup(L"/Script/Chimera.CrModularRampWalkway"));
            CosmeticTrait = static_cast<SDK::UClass*>(Lookup(L"/Script/Chimera.CrMassRepVisCosmeticsTrait"));
            VisualizationTrait = static_cast<SDK::UClass*>(Lookup(L"/Script/MassRepresentation.MassVisualizationTrait"));
            if (!libraryType || !functionType || !BuildingData || !ConfigAsset || !Blueprint || !SplineMesh ||
                !Walkway || !CosmeticTrait || !VisualizationTrait || !libraryType->ClassDefaultObject)
            {
                LOG_ERROR("MiniMap: required building metadata admission failed library = %s, function = %s, buildingData = %s, configAsset = %s, blueprint = %s, splineMesh = %s, walkway = %s, cosmeticTrait = %s, visualizationTrait = %s, libraryDefault = %s",
                    libraryType ? "available" : "missing", functionType ? "available" : "missing",
                    BuildingData ? "available" : "missing", ConfigAsset ? "available" : "missing",
                    Blueprint ? "available" : "missing", SplineMesh ? "available" : "missing",
                    Walkway ? "available" : "missing", CosmeticTrait ? "available" : "missing",
                    VisualizationTrait ? "available" : "missing",
                    libraryType && libraryType->ClassDefaultObject ? "available" : "missing");
                return false;
            }
            Library = libraryType->ClassDefaultObject;
            Roots.push_back(Library);
            MiniMapNative::Get()->asset.retainObject(Library);
            ClassConversion = static_cast<SDK::UFunction*>(Lookup(
                L"Conv_SoftClassReferenceToString", functionType, libraryType));
            ObjectConversion = static_cast<SDK::UFunction*>(Lookup(
                L"Conv_SoftObjectReferenceToString", functionType, libraryType));
            if (!ClassConversion || !ObjectConversion)
            {
                LOG_ERROR("MiniMap: required building soft-reference conversion lookup failed classConversion = %s, objectConversion = %s",
                    ClassConversion ? "available" : "missing", ObjectConversion ? "available" : "missing");
                return false;
            }
            return true;
        }

        /** Balances temporary asset roots across profile traversal and any nested loads. */
        struct TemporaryRoots
        {
            std::vector<SDK::UObject*> Values;
            /** Releases temporary authored assets before the caller returns to collector state. */
            ~TemporaryRoots()
            {
                const auto* native = MiniMapNative::Get();
                assert(Values.empty() || native);
                if (native)
                    for (auto value = Values.rbegin(); value != Values.rend(); ++value)
                        native->asset.releaseObject(*value);
            }
            /** Retains a loaded object after allocation-safe ownership bookkeeping. */
            void Retain(SDK::UObject* value)
            {
                Values.push_back(value);
                MiniMapNative::Get()->asset.retainObject(value);
            }
        };

        /** Orders profile candidates exactly as the legacy definition preparation does. */
        struct ProfileCandidate
        {
            ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternative Values;
            std::array<std::int64_t, 12> Order{};
        };

        /** Validates an array before reading class templates or Mass traits. */
        template<class Array>
        static bool IsArrayReadable(const Array& values)
        {
            return values.Num() >= 0 && values.Max() >= values.Num() &&
                (values.Num() == 0 || values.GetDataPtr() != nullptr);
        }

        /** Copies a native vector into a neutral XYZ value. */
        static std::array<double, 3> CopyVector(const SDK::FVector& value)
        {
            return {value.X, value.Y, value.Z};
        }

        /** Copies valid StaticMesh bounds while preserving invalid authored values for reporting. */
        static bool CopyBounds(SDK::UStaticMesh* mesh,
            ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternative& output)
        {
            if (!mesh)
            {
                output.Status = ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::MissingMesh;
                return false;
            }
            const auto& bounds = mesh->ExtendedBounds;
            output.HasBounds = true;
            output.Bounds.Origin = CopyVector(bounds.Origin);
            output.Bounds.Extent = CopyVector(bounds.BoxExtent);
            output.Bounds.SphereRadius = bounds.SphereRadius;
            for (const double extent : output.Bounds.Extent)
                if (!std::isfinite(extent) || extent < 0.0)
                    return false;
            if (!std::isfinite(output.Bounds.SphereRadius) || output.Bounds.SphereRadius < 0.0)
                return false;
            for (const double coordinate : output.Bounds.Origin)
                if (!std::isfinite(coordinate))
                    return false;
            return true;
        }

        /** Copies component values and converts FRotator with the established legacy convention. */
        static ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus CopyComponent(
            const SDK::USplineMeshComponent& component,
            ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternative& output)
        {
            output.Transform.Translation = CopyVector(component.RelativeLocation);
            output.Transform.RotationDegrees = {component.RelativeRotation.Pitch,
                component.RelativeRotation.Yaw, component.RelativeRotation.Roll};
            constexpr double halfRadians = 3.14159265358979323846 / 360.0;
            const double pitch = std::remainder(output.Transform.RotationDegrees[0], 360.0) * halfRadians;
            const double yaw = std::remainder(output.Transform.RotationDegrees[1], 360.0) * halfRadians;
            const double roll = std::remainder(output.Transform.RotationDegrees[2], 360.0) * halfRadians;
            const double sinPitch = std::sin(pitch);
            const double cosPitch = std::cos(pitch);
            const double sinYaw = std::sin(yaw);
            const double cosYaw = std::cos(yaw);
            const double sinRoll = std::sin(roll);
            const double cosRoll = std::cos(roll);
            output.Transform.Rotation = {
                cosRoll * sinPitch * sinYaw - sinRoll * cosPitch * cosYaw,
                -cosRoll * sinPitch * cosYaw - sinRoll * cosPitch * sinYaw,
                cosRoll * cosPitch * sinYaw - sinRoll * sinPitch * cosYaw,
                cosRoll * cosPitch * cosYaw + sinRoll * sinPitch * sinYaw};
            output.Transform.Scale = CopyVector(component.RelativeScale3D);
            const auto& params = component.SplineParams;
            output.CrossSection.StartScale = {params.StartScale.X, params.StartScale.Y};
            output.CrossSection.EndScale = {params.EndScale.X, params.EndScale.Y};
            output.CrossSection.StartOffset = {params.StartOffset.X, params.StartOffset.Y};
            output.CrossSection.EndOffset = {params.EndOffset.X, params.EndOffset.Y};
            output.CrossSection.StartRoll = params.StartRoll;
            output.CrossSection.EndRoll = params.EndRoll;
            output.CrossSection.Up = CopyVector(component.SplineUpDir);
            output.ForwardAxis = static_cast<std::uint8_t>(component.ForwardAxis);
            const auto finite = [](double value) { return std::isfinite(value); };
            for (const double value : output.Transform.Translation)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.Transform.RotationDegrees)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.Transform.Rotation)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.Transform.Scale)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.CrossSection.StartScale)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.CrossSection.EndScale)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.CrossSection.StartOffset)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.CrossSection.EndOffset)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            for (const double value : output.CrossSection.Up)
                if (!finite(value)) return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            if (!finite(output.CrossSection.StartRoll) || !finite(output.CrossSection.EndRoll))
                return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidValues;
            if (output.ForwardAxis > 2)
                return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::Unsupported;
            return ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::Complete;
        }

        /** Reads the walkway class-default spline mesh before its Blueprint component templates. */
        bool AppendWalkwayDefault(SDK::UClass* type, int rank, std::vector<ProfileCandidate>& candidates) const
        {
            auto* cdo = type ? type->ClassDefaultObject : nullptr;
            if (!cdo || !cdo->IsA(Walkway))
                return true;
            const auto* walkway = static_cast<const SDK::ACrModularRampWalkway*>(cdo);
            auto* splineMesh = *MapRuntimeAccess::Field<SDK::UStaticMesh*>(
                walkway, Fields.WalkwaySplineMesh);
            ProfileCandidate candidate;
            candidate.Order = {rank, 0, type == Walkway ? 0 : 1, type->Index, 0, 0, 0, 0, 0,
                cdo->Index, 0, static_cast<std::int64_t>(candidates.size())};
            if (!CopyBounds(splineMesh, candidate.Values))
            {
                candidate.Values.Status = splineMesh
                    ? ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidBounds
                    : ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::MissingMesh;
            }
            candidates.push_back(std::move(candidate));
            return true;
        }

        /** Copies ordered spline mesh templates throughout a class's Blueprint superclass chain. */
        bool AppendBlueprintTemplates(SDK::UClass* type, int rank,
            std::vector<ProfileCandidate>& candidates) const
        {
            auto* cdo = type ? type->ClassDefaultObject : nullptr;
            if (!type || !cdo)
                return false;
            for (auto* current = type; current; current = static_cast<SDK::UClass*>(current->SuperStruct))
            {
                if (!current->IsA(Blueprint))
                    continue;
                const auto& components = static_cast<SDK::UBlueprintGeneratedClass*>(current)->ComponentTemplates;
                if (!IsArrayReadable(components))
                    return false;
                for (auto* component : components)
                {
                    if (!component || !component->IsA(SplineMesh))
                        continue;
                    const auto* spline = static_cast<const SDK::USplineMeshComponent*>(component);
                    ProfileCandidate candidate;
                    candidate.Order = {rank, 1, 1, type->Index, 0, current->Index, 0,
                        component->Index, 0, cdo->Index, 0, static_cast<std::int64_t>(candidates.size())};
                    const bool validBounds = CopyBounds(spline->StaticMesh, candidate.Values);
                    const auto componentStatus = CopyComponent(*spline, candidate.Values);
                    if (!validBounds)
                        candidate.Values.Status = spline->StaticMesh
                            ? ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::InvalidBounds
                            : ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::MissingMesh;
                    else if (componentStatus != ::MiniMapLib::Services::Map::Buildings::SplineProfileAlternativeStatus::Complete)
                        candidate.Values.Status = componentStatus;
                    candidates.push_back(std::move(candidate));
                }
            }
            return true;
        }

        /** Appends one actor class using the legacy CDO-then-template ordering. */
        bool AppendActorProfiles(SDK::UClass* type, int rank,
            std::vector<ProfileCandidate>& candidates) const
        {
            if (!type || !type->ClassDefaultObject)
                return false;
            return AppendWalkwayDefault(type, rank, candidates) &&
                AppendBlueprintTemplates(type, rank, candidates);
        }

        /** Walks one rooted entity-config parent chain and appends recognized visualization templates. */
        ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus AppendConfigProfiles(
            SDK::UMassEntityConfigAsset* config, std::vector<ProfileCandidate>& candidates) const
        {
            std::unordered_set<const SDK::UMassEntityConfigAsset*> visited;
            for (; config; config = config->Config.Parent)
            {
                if (!visited.insert(config).second || !IsArrayReadable(config->Config.Traits))
                    return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Invalid;
                for (auto* trait : config->Config.Traits)
                {
                    if (!trait)
                        continue;
                    SDK::UClass* high = nullptr;
                    SDK::UClass* low = nullptr;
                    if (trait->IsA(CosmeticTrait))
                    {
                        high = *MapRuntimeAccess::Field<SDK::UClass*>(
                            trait, Fields.HighResTemplateActor);
                        low = *MapRuntimeAccess::Field<SDK::UClass*>(
                            trait, Fields.LowResTemplateActor);
                    }
                    else if (trait->IsA(VisualizationTrait))
                    {
                        const auto* visual = static_cast<const SDK::UMassVisualizationTrait*>(trait);
                        high = visual->HighResTemplateActor;
                        low = visual->LowResTemplateActor;
                    }
                    if ((high && !AppendActorProfiles(high, 0, candidates)) ||
                        (low && !AppendActorProfiles(low, 1, candidates)))
                        return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Invalid;
                }
            }
            return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Complete;
        }

        /** Loads the copied authored-class reference and appends its rank-two profile candidates. */
        ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus AppendAuthoredProfiles(
            SDK::TSoftClassPtr<SDK::UClass> reference, TemporaryRoots& roots,
            std::vector<ProfileCandidate>& candidates) const
        {
            const auto* native = MiniMapNative::Get();
            auto* authored = static_cast<SDK::UClass*>(native->asset.loadSynchronous(&reference));
            if (!authored)
                return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Unavailable;
            roots.Retain(authored);
            if (!AppendActorProfiles(authored, 2, candidates))
                return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Invalid;
            return ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Complete;
        }

        /** Stable-sorts and freezes profile alternatives while preserving the established selector order. */
        static std::shared_ptr<const ::MiniMapLib::Services::Map::Buildings::SplineProfileSet> FreezeProfiles(
            std::vector<ProfileCandidate>& candidates)
        {
            std::stable_sort(candidates.begin(), candidates.end(),
                [](const ProfileCandidate& first, const ProfileCandidate& second)
                {
                    return first.Order < second.Order;
                });
            auto profiles = std::make_shared<::MiniMapLib::Services::Map::Buildings::SplineProfileSet>();
            profiles->Alternatives.reserve(candidates.size());
            for (auto& candidate : candidates)
                profiles->Alternatives.push_back(std::move(candidate.Values));
            return profiles;
        }

        /** Acquires config and authored-class profiles using temporary roots and copied soft references. */
        std::pair<::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus,
            std::shared_ptr<const ::MiniMapLib::Services::Map::Buildings::SplineProfileSet>> CopyProfiles(
                const DefinitionOwner& definition) const
        {
            const auto& placement = *definition.Root;
            const auto* entityType = MapRuntimeAccess::Field<std::uint8_t>(
                &placement, Fields.EntityType);
            auto configReference = *MapRuntimeAccess::Field<
                SDK::TSoftObjectPtr<SDK::UMassEntityConfigAsset>>(
                    entityType, Fields.EntityConfig);
            auto authoredReference = *MapRuntimeAccess::Field<
                SDK::TSoftClassPtr<SDK::UClass>>(&placement, Fields.ActorClass);
            auto* config = *MapRuntimeAccess::Field<SDK::UMassEntityConfigAsset*>(
                entityType, Fields.EntityConfigPtr);
            TemporaryRoots roots;
            if (!config && configReference.ObjectID.AssetPath.PackageName.ComparisonIndex != 0)
            {
                config = static_cast<SDK::UMassEntityConfigAsset*>(
                    MiniMapNative::Get()->asset.loadSynchronous(&configReference));
                if (!config)
                    return {::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Unavailable, {}};
            }
            if (config && !config->IsA(ConfigAsset))
                return {::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Invalid, {}};
            if (config)
                roots.Retain(config);
            std::vector<ProfileCandidate> candidates;
            if (config)
            {
                const auto configStatus = AppendConfigProfiles(config, candidates);
                if (configStatus != ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Complete)
                    return {configStatus, FreezeProfiles(candidates)};
            }
            const auto authoredStatus = AppendAuthoredProfiles(authoredReference, roots, candidates);
            if (authoredStatus != ::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Complete)
                return {authoredStatus, FreezeProfiles(candidates)};
            auto profiles = FreezeProfiles(candidates);
            if (profiles->Alternatives.empty())
                return {::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Unsupported, profiles};
            return {::MiniMapLib::Services::Map::Buildings::SplineProfileAcquisitionStatus::Complete, profiles};
        }

        /** Converts engine text to owned UTF-8; empty/None represents a missing reference. */
        static Status CopyString(const SDK::FString& value, std::string& output)
        {
            const auto count = value.Num();
            if (count == 0)
                return Status::Missing;
            if (count < 1 || value.Max() < count || !value.CStr() || value.CStr()[count - 1] != 0)
                return Status::Invalid;
            if (count == 1)
                return Status::Missing;
            const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                value.CStr(), count - 1, nullptr, 0, nullptr, nullptr);
            if (size <= 0)
                return Status::Invalid;
            std::string path(static_cast<std::size_t>(size), '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                value.CStr(), count - 1, path.data(), size, nullptr, nullptr) != size)
                return Status::Invalid;
            if (path == "None")
                return Status::Missing;
            output = std::move(path);
            return Status::Ready;
        }

        /** Releases the returned FString even on invocation/conversion/allocation failure. */
        struct ReturnedString
        {
            SDK::FString& Value;
            Services::IObjects& Objects;
            /** Returns the engine allocation using the existing object-service contract. */
            ~ReturnedString()
            {
                if (auto* text = Value.CStr())
                {
                    const auto status = Objects.FreeEngineAllocation(const_cast<wchar_t*>(text));
                    if (status.error != Services::Error::None)
                        Services::LogMessage(Services::Level::Error, "MiniMap: BuildingMap soft-reference string release failed");
                }
            }
        };

        /** Invokes one rooted conversion with an already-copied soft reference. */
        template<class Parameters>
        Status Convert(SDK::UFunction* function, Parameters& parameters, std::string& output) const
        {
            auto* objects = Services::TryObjects();
            if (!objects)
                return Status::Unavailable;
            ReturnedString owner{parameters.ReturnValue, *objects};
            const auto invocation = objects->Invoke(Library, function, &parameters);
            if (invocation.error != Services::Error::None)
                return Status::Unavailable;
            return CopyString(parameters.ReturnValue, output);
        }

        /** Copies authored Interior evidence before any reflection call can reenter. */
        void CopyInterior(const SDK::UAuActorPlacementData& placement, Facts::Definition& output) const
        {
            output.InteriorStatus = Status::Ready;
            if (!placement.IsA(BuildingData))
                return;
            const auto& tags = *MapRuntimeAccess::Field<SDK::TArray<SDK::FName>>(
                &placement, Fields.Tags);
            if (tags.Num() < 0 || tags.Max() < tags.Num() || (tags.Num() && !tags.GetDataPtr()))
            {
                output.InteriorStatus = Status::Invalid;
                return;
            }
            for (const auto tag : tags)
                if (tag.Number == 0 && MiniMapNative::Get()->asset.nameEqualsWide(tag, L"Interior"))
                    output.InteriorOnly = true;
        }

        /** Copies soft-reference arguments before invoking either engine conversion. */
        std::shared_ptr<const Facts::Definition> Copy(const DefinitionOwner& definition) const
        {
            auto result = std::make_shared<Facts::Definition>();
            const auto& placement = *definition.Root;
            result->ObjectIndex = placement.Index;
            result->BuildingId = static_cast<std::uint32_t>(
                *MapRuntimeAccess::Field<SDK::ECrBuildingID>(&placement, Fields.BuildingId));
            CopyInterior(placement, *result);
            const auto* entityType = MapRuntimeAccess::Field<std::uint8_t>(
                &placement, Fields.EntityType);
            SDK::Params::KismetSystemLibrary_Conv_SoftClassReferenceToString classParameters{};
            SDK::Params::KismetSystemLibrary_Conv_SoftObjectReferenceToString configParameters{};
            classParameters.SoftClassReference = *MapRuntimeAccess::Field<
                SDK::TSoftClassPtr<SDK::UClass>>(&placement, Fields.ActorClass);
            static_cast<SDK::FSoftObjectPtr&>(configParameters.SoftObjectReference) =
                *MapRuntimeAccess::Field<SDK::TSoftObjectPtr<SDK::UMassEntityConfigAsset>>(
                    entityType, Fields.EntityConfig);
            result->ClassStatus = Convert(ClassConversion, classParameters, result->CanonicalClassPath);
            result->ConfigReferenceStatus = Convert(ObjectConversion, configParameters, result->EntityConfigPath);
            return result;
        }
    };

    /** Releases a retained placement when the cache and in-flight local owners release it. */
    BuildingDefinitionAcquisition::DefinitionOwner::~DefinitionOwner()
    {
        const auto* native = MiniMapNative::Get();
        assert(!Root || native);
        if (Root && native)
            native->asset.releaseObject(Root);
    }

    /** Creates empty, instance-local metadata ownership. */
    BuildingDefinitionAcquisition::BuildingDefinitionAcquisition() = default;

    /** Enforces explicit shutdown rather than initiating a native lifecycle here. */
    BuildingDefinitionAcquisition::~BuildingDefinitionAcquisition()
    {
        assert(!metadata_);
    }

    /** Clears offsets so a failed or new scanner admission cannot reuse stale metadata. */
    void BuildingDefinitionAcquisition::ResetRuntimeFieldOffsets() noexcept
    {
        g_runtimeFieldOffsets = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
        g_runtimeFieldOffsetsPublished = false;
    }

    /** Publishes the complete field set once after the adapter validates its runtime extents. */
    bool BuildingDefinitionAcquisition::PublishRuntimeFieldOffsets(
        const RuntimeFieldOffsets& offsets) noexcept
    {
        if (g_runtimeFieldOffsetsPublished ||
            offsets.BuildingId < 0 || offsets.ActorClass < 0 || offsets.EntityType < 0 ||
            offsets.EntityConfig < 0 || offsets.EntityConfigPtr < 0 || offsets.Tags < 0 ||
            offsets.HighResTemplateActor < 0 || offsets.LowResTemplateActor < 0 ||
            offsets.WalkwaySplineMesh < 0)
            return false;
        g_runtimeFieldOffsets = offsets;
        g_runtimeFieldOffsetsPublished = true;
        return true;
    }

    /** Returns only a complete admitted offset set to acquisition metadata initialization. */
    bool BuildingDefinitionAcquisition::CopyRuntimeFieldOffsets(RuntimeFieldOffsets& output) noexcept
    {
        if (!g_runtimeFieldOffsetsPublished)
            return false;
        output = g_runtimeFieldOffsets;
        return true;
    }

    /** Builds a temporary root owner and commits it only after successful initialization. */
    bool BuildingDefinitionAcquisition::Initialize()
    {
        if (metadata_)
            return true;
        RuntimeFieldOffsets fields;
        if (!CopyRuntimeFieldOffsets(fields))
            return false;
        const auto* native = MiniMapNative::Get();
        auto* objects = Services::TryObjects();
        if (!native || !native->player.isGameThread() || !objects || !objects->Ready())
            return false;
        auto candidate = std::make_shared<Metadata>();
        candidate->Fields = fields;
        if (!candidate->Initialize())
            return false;
        metadata_ = std::move(candidate);
        return true;
    }

    /** Withdraws metadata; any synchronous Copy retains its own root owner until return. */
    void BuildingDefinitionAcquisition::Shutdown()
    {
        metadata_.reset();
    }

    /** Retains one placement without inserting a second definition cache. */
    std::shared_ptr<BuildingDefinitionAcquisition::DefinitionOwner>
        BuildingDefinitionAcquisition::Retain(SDK::UAuActorPlacementData* placement) const
    {
        auto owner = std::make_shared<DefinitionOwner>();
        MiniMapNative::Get()->asset.retainObject(placement);
        owner->Root = placement;
        return owner;
    }

    /** Copies through a locally retained metadata owner, reusing equivalent immutable facts. */
    std::shared_ptr<const Facts::Definition> BuildingDefinitionAcquisition::Copy(
        const std::shared_ptr<DefinitionOwner>& definition) const
    {
        const auto metadata = metadata_;
        if (!metadata)
            return {};
        auto facts = metadata->Copy(*definition);
        if (definition->Facts && *definition->Facts == *facts)
            return definition->Facts;
        return facts;
    }

    /** Copies definition-cached spline alternatives into immutable pointer-free facts. */
    std::shared_ptr<const Facts::Definition> BuildingDefinitionAcquisition::CopySplineProfiles(
        const std::shared_ptr<DefinitionOwner>& definition) const
    {
        const auto metadata = metadata_;
        if (!metadata || !definition || !definition->Facts)
            return {};
        const auto [status, profiles] = metadata->CopyProfiles(*definition);
        auto facts = std::make_shared<Facts::Definition>(*definition->Facts);
        facts->SplineProfileStatus = status;
        facts->SplineProfiles = profiles;
        if (*definition->Facts == *facts)
            return definition->Facts;
        return facts;
    }

    /** An absent optional config reference is known; missing canonical class remains pending. */
    bool BuildingDefinitionAcquisition::IsComplete(const Facts::Definition& facts) noexcept
    {
        return facts.ClassStatus == Status::Ready && facts.InteriorStatus == Status::Ready &&
            (facts.ConfigReferenceStatus == Status::Ready || facts.ConfigReferenceStatus == Status::Missing);
    }
}
#endif
