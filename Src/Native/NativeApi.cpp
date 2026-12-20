// Publishes every required native binding contract before exposing NativeApi to plugin consumers.
#if defined(MODLOADER_CLIENT_BUILD)

#include "NativeApi.h"
#include "DefinitionAcquisitionCore.h"
#include "Fingerprints.h"
#include "plugin_helpers.h"
#include <MiniMapLib/Services/Map/Native/UnrealTextureReferenceAdapter.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <algorithm>
#include <cstring>
#include <type_traits>

namespace
{
    MiniMapNative::NativeApi g_nativeApi = {};
    bool g_bindingsInitialized = false;
    bool g_initialized = false;
}


namespace MiniMapNative
{
    bool PublishMassEntityManagerField(
        int32_t offset,
        uint32_t size) noexcept
    {
        if (!g_bindingsInitialized ||
            g_initialized ||
            offset != 0x38 ||
            size != 0x10 ||
            g_nativeApi.mass.entityManagerFieldOffset != -1)
        {
            return false;
        }

        g_nativeApi.mass.entityManagerFieldOffset = offset;
        g_initialized = true;
        return true;
    }


    bool PublishEnemyStateField(
        int32_t offset,
        uint32_t size) noexcept
    {
        if (!g_bindingsInitialized ||
            !g_initialized ||
            offset < 0 ||
            size != sizeof(uint8_t) ||
            g_nativeApi.mass.enemyStateFieldOffset != -1)
        {
            return false;
        }

        g_nativeApi.mass.enemyStateFieldOffset = offset;
        return true;
    }


    bool PublishTextureSRGBField(
        int32_t offset,
        uint32_t size,
        uint8_t mask) noexcept
    {
        if (!g_bindingsInitialized ||
            !g_initialized ||
            offset < 0 ||
            size != sizeof(uint8_t) ||
            mask == 0 ||
            (mask & static_cast<uint8_t>(mask - 1)) != 0 ||
            g_nativeApi.texture.srgbFieldOffset != -1 ||
            g_nativeApi.texture.srgbFieldMask != 0)
        {
            return false;
        }

        g_nativeApi.texture.srgbFieldOffset = offset;
        g_nativeApi.texture.srgbFieldMask = mask;
        return true;
    }


    bool IsMemoryRangeReadable(uintptr_t p,size_t bytes,size_t alignment)
    {
        // EXPENSIVE: Calls VirtualQuery directly.
        // Initialization/diagnostics only.
        // Do not call from gameplay ticks, render paths,
        // recurring polling, or per-object loops.

        if(!p||!alignment||(alignment&(alignment-1))||(p&(alignment-1))||p>UINTPTR_MAX-bytes)return false;
        const auto end=p+bytes;
        while(p<end)
        {
            MEMORY_BASIC_INFORMATION m{};
            if(!VirtualQuery(reinterpret_cast<const void*>(p),&m,sizeof(m))||m.State!=MEM_COMMIT||
                (m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
            const auto protection=m.Protect&0xff;
            if(protection!=PAGE_READONLY&&protection!=PAGE_READWRITE&&protection!=PAGE_WRITECOPY&&
                protection!=PAGE_EXECUTE_READ&&protection!=PAGE_EXECUTE_READWRITE&&protection!=PAGE_EXECUTE_WRITECOPY)return false;
            const auto regionBase=reinterpret_cast<uintptr_t>(m.BaseAddress);
            if(regionBase>UINTPTR_MAX-m.RegionSize||regionBase+m.RegionSize<=p)return false;
            p=(std::min)(end,regionBase+m.RegionSize);
        }
        return true;
    }


    bool ReadMemory(uintptr_t address,void* output,size_t bytes)
    {
        // EXPENSIVE: Calls VirtualQuery indirectly.
        // Initialization/diagnostics only.
        // Do not call from gameplay ticks, render paths,
        // recurring polling, or per-object loops.

        if(!output||!IsMemoryRangeReadable(address,bytes))return false;
        std::memcpy(output,reinterpret_cast<const void*>(address),bytes);
        return true;
    }


    bool ValidateObjectIdentity(uintptr_t p,uintptr_t objectArray,size_t extent)
    {
        // EXPENSIVE: Calls VirtualQuery indirectly.
        // Initialization/diagnostics only.
        // Do not call from gameplay ticks, render paths,
        // recurring polling, or per-object loops.

        if(!IsMemoryRangeReadable(p,(std::max)(extent,size_t(0x10)),8)||!IsMemoryRangeReadable(objectArray,0x30,8))return false;
        // Copy only from the ranges just validated above. Re-querying each field
        // in those same ranges adds no identity evidence. No range/identity cache
        // survives this call, and all original object-array/flag checks remain.
        auto copy=[]<class T>(uintptr_t base,size_t offset,T& value)
        {std::memcpy(&value,reinterpret_cast<const void*>(base+offset),sizeof(T));};
        int32_t index=-1,num=0,max=0,chunks=0,maxChunks=0;
        copy(p,0xc,index);copy(objectArray,0x20,max);copy(objectArray,0x24,num);
        copy(objectArray,0x28,maxChunks);copy(objectArray,0x2c,chunks);
        if(index<0||num<0||max<num||max>64*1024*1024||index>=num||chunks<0||
           maxChunks<chunks||maxChunks>4096||int64_t(num)>int64_t(chunks)*65536||
           int64_t(max)>int64_t(maxChunks)*65536)return false;
        const size_t chunkIndex=uint32_t(index)>>16;
        if(chunkIndex>=size_t(chunks))return false;
        uintptr_t table=0,chunk=0;
        copy(objectArray,0x10,table);
        if(!IsMemoryRangeReadable(table,(chunkIndex+1)*8,8))return false;
        copy(table,chunkIndex*8,chunk);
        const size_t itemOffset=size_t(uint32_t(index)&65535)*0x18;
        if(chunk>UINTPTR_MAX-itemOffset||!IsMemoryRangeReadable(chunk+itemOffset,0x18,8))return false;
        uintptr_t actual=0;uint32_t internalFlags=0,objectFlags=0;
        copy(chunk+itemOffset,0,actual);copy(chunk+itemOffset,8,internalFlags);copy(p,8,objectFlags);
        // PDB: Unreachable | Garbage; pending load/postload and destruction.
        return actual==p&&!(internalFlags&MiniMapDefinitionAcquisition::UnusableObjectItemFlags)&&!(objectFlags&0x1b400);
    }


    bool Initialize(
        const MiniMapFingerprints::ResolvedAddresses& addresses)
    {
        Shutdown();

        if (addresses.softObjectLoadSynchronous == 0 ||
            addresses.commonUIWidgetNativeOnActivated == 0 ||
            addresses.commonUIWidgetNativeOnDeactivated == 0 ||
            addresses.getBrushResourceAsTexture2D == 0 ||
            addresses.setForceMipLevelsToBeResident == 0 ||
            addresses.waitForStreaming == 0 ||
            addresses.getNumResidentMips == 0 ||
            addresses.getNumMipsAllowed == 0 ||
            addresses.getNumMips == 0 ||
            addresses.streamIn == 0 ||
            addresses.waitForPendingInitOrStreaming == 0 ||
            addresses.getFirstPlayerController == 0 ||
            addresses.getControlRotation == 0 ||
            addresses.isPlayerInForgottenEngine == 0 ||
            addresses.getComponentLocation == 0 ||
            addresses.getAllActorsOfClass == 0 ||
            addresses.pointOfInterestStaticClass == 0 ||
            addresses.findPOIMarkerCategoryData == 0 ||
            addresses.getMapMenuMarkerFilterStatus == 0 ||
            addresses.isAbandonBaseCompleted == 0 ||
            addresses.findFoundableMarkerCategoryData == 0 ||
            addresses.getMassEntitySubsystem == 0 ||
            addresses.massQueryConstruct == 0 ||
            addresses.massQueryDestruct == 0 ||
            addresses.massForEachEntityChunk == 0 ||
            addresses.massExecutionContextConstruct == 0 ||
            addresses.massExecutionContextDestruct == 0 ||
            addresses.addInventoryRequirement == 0 ||
            addresses.addTransformRequirement == 0 ||
            addresses.addSplineRequirement == 0 ||
            addresses.addAPRequirement == 0 ||
            addresses.addBuildingParametersRequirement == 0 ||
            addresses.addEnemyStateRequirement == 0 ||
            addresses.enemyStateFragmentStaticStruct == 0 ||
            addresses.enemyTagStaticStruct == 0 ||
            addresses.neutralTagStaticStruct == 0 ||
            addresses.addTagRequirement == 0 ||
            addresses.addFoundableParametersRequirement == 0 ||
            addresses.addFoundableTagRequirement == 0 ||
            addresses.getMatchingEntityHandles == 0 ||
            addresses.getMassFragmentDataPtr == 0 ||
            addresses.getMassConstSharedFragmentPtr == 0 ||
            addresses.transformFragmentStaticStruct == 0 ||
            addresses.inventoryFragmentStaticStruct == 0 ||
            addresses.foundableParametersStaticStruct == 0 ||
            addresses.getSplineActorData == 0 ||
            addresses.destroySplineActorPayloadData == 0 ||
            addresses.payloadHandleCopyConstruct == 0 ||
            addresses.payloadHandleDestruct == 0 ||
            addresses.splineActorPayloadStaticStruct == 0 ||
            addresses.isGameThread == 0 ||
            addresses.getPlatformData == 0 ||
            addresses.getBulkDataSize == 0 ||
            addresses.canLoadFromDisk == 0 ||
            addresses.getBulkDataCopy == 0 ||
            addresses.memoryFree == 0)
        {
            return false;
        }

        if (!addresses.retainObject || !addresses.releaseObject || !addresses.nameEqualsWide) return false;

        if (!addresses.objectArray) return false;
        if (!addresses.activeGarbageCollection) return false;
        if (!addresses.exitPurge) return false;
        if (!addresses.createWorld) return false;
        if (!addresses.initWorld) return false;
        if (!addresses.updateWorldComponents) return false;
        if (!addresses.cleanupWorld) return false;
        if (!addresses.isGarbageCollectingAndLocking) return false;
        if (!addresses.isIncrementalPurgePending) return false;
        if (!addresses.isIncrementalReachabilityPending) return false;
        if (!addresses.destroyActor) return false;
        if (!addresses.readbackFromValidEName) return false;
        if (!addresses.readbackSubmit) return false;
        if (!addresses.readbackConstruct) return false;
        if (!addresses.readbackDestroy) return false;
        if (!addresses.readbackCopy) return false;
        if (!addresses.readbackLock) return false;
        if (!addresses.readbackUnlock) return false;
        if (!addresses.readbackImmediateFlush) return false;
        if (!addresses.readbackMarkForDelete) return false;
        if (!addresses.readbackMalloc) return false;
        if (!addresses.readbackPipe) return false;
        if (!addresses.readbackGpuCount) return false;
        if (!addresses.spawnObject) return false;
        if (!addresses.setObjectFlags) return false;
        if (!addresses.registerComponent) return false;
        if (!addresses.unregisterComponent) return false;
        if (!addresses.destroyComponent) return false;
        if (!addresses.initRenderTarget) return false;
        if (!addresses.getRenderTargetResource) return false;
        if (!addresses.transitionResources) return false;
        if (!addresses.renderFenceConstruct) return false;
        if (!addresses.renderFenceDestroy) return false;
        if (!addresses.renderFenceBegin) return false;
        if (!addresses.renderFencePoll) return false;
        if (!addresses.buildingOnCreate || !addresses.buildingOnDestroy ||
            !addresses.textureCreateTransient || !addresses.bulkLock || !addresses.bulkUnlock ||
            !addresses.textureUpdateResource || !addresses.textureGetResource) return false;

        auto& lifecycle = g_nativeApi.massLifecycle;
        lifecycle.onCreate = reinterpret_cast<MassLifecycleApi::BuildingNotificationFn>(addresses.buildingOnCreate);
        lifecycle.onDestroy = reinterpret_cast<MassLifecycleApi::BuildingNotificationFn>(addresses.buildingOnDestroy);
        auto& texture = g_nativeApi.texture;
        texture.createTransient = reinterpret_cast<TextureApi::CreateTransientFn>(addresses.textureCreateTransient);
        texture.bulkLock = reinterpret_cast<TextureApi::BulkLockFn>(addresses.bulkLock);
        texture.bulkUnlock = reinterpret_cast<TextureApi::BulkUnlockFn>(addresses.bulkUnlock);
        texture.updateResource = reinterpret_cast<TextureApi::UpdateResourceFn>(addresses.textureUpdateResource);
        texture.getResource = reinterpret_cast<TextureApi::GetResourceFn>(addresses.textureGetResource);

        g_nativeApi.asset.loadSynchronous =
            reinterpret_cast<AssetApi::LoadSynchronousFn>(
                addresses.softObjectLoadSynchronous);

        g_nativeApi.commonUI.nativeOnActivated =
            reinterpret_cast<CommonUIApi::NativeOnActivatedFn>(
                addresses.commonUIWidgetNativeOnActivated);
        g_nativeApi.commonUI.nativeOnDeactivated =
            reinterpret_cast<CommonUIApi::NativeOnDeactivatedFn>(
                addresses.commonUIWidgetNativeOnDeactivated);

        g_nativeApi.player.getFirstPlayerController =
            reinterpret_cast<PlayerApi::GetFirstPlayerControllerFn>(
                addresses.getFirstPlayerController);

        g_nativeApi.player.getControlRotation =
            reinterpret_cast<PlayerApi::GetControlRotationFn>(
                addresses.getControlRotation);

        g_nativeApi.player.isPlayerInForgottenEngine =
            reinterpret_cast<PlayerApi::IsPlayerInForgottenEngineFn>(
                addresses.isPlayerInForgottenEngine);

        g_nativeApi.player.getComponentLocation =
            reinterpret_cast<PlayerApi::GetComponentLocationFn>(
                addresses.getComponentLocation);

        g_nativeApi.pointsOfInterest.getAllActorsOfClass =
            reinterpret_cast<PointsOfInterestApi::GetAllActorsOfClassFn>(
                addresses.getAllActorsOfClass);

        g_nativeApi.pointsOfInterest.pointOfInterestStaticClass =
            reinterpret_cast<PointsOfInterestApi::POIStaticClassFn>(
                addresses.pointOfInterestStaticClass);

        g_nativeApi.pointsOfInterest.findPOIMarkerCategoryData =
            reinterpret_cast<
            PointsOfInterestApi::FindPOIMarkerCategoryDataFn>(
                addresses.findPOIMarkerCategoryData);

        g_nativeApi.pointsOfInterest.getMarkerFilterStatus =
            reinterpret_cast<PointsOfInterestApi::GetMarkerFilterStatusFn>(
                addresses.getMapMenuMarkerFilterStatus);

        g_nativeApi.pointsOfInterest.isAbandonBaseCompleted =
            reinterpret_cast<PointsOfInterestApi::IsAbandonBaseCompletedFn>(
                addresses.isAbandonBaseCompleted);

        g_nativeApi.pointsOfInterest.findFoundableMarkerCategoryData =
            reinterpret_cast<
            PointsOfInterestApi::FindFoundableMarkerCategoryDataFn>(
                addresses.findFoundableMarkerCategoryData);

        g_nativeApi.mass.getMassEntitySubsystem =
            reinterpret_cast<MassApi::GetMassEntitySubsystemFn>(
                addresses.getMassEntitySubsystem);

        g_nativeApi.mass.queryConstruct =
            reinterpret_cast<MassApi::QueryConstructFn>(
                addresses.massQueryConstruct);

        g_nativeApi.mass.queryDestruct =
            reinterpret_cast<MassApi::QueryDestructFn>(
                addresses.massQueryDestruct);

        g_nativeApi.mass.forEachEntityChunk =
            reinterpret_cast<MassApi::ForEachEntityChunkFn>(
                addresses.massForEachEntityChunk);

        g_nativeApi.mass.executionContextConstruct =
            reinterpret_cast<MassApi::ExecutionContextConstructFn>(
                addresses.massExecutionContextConstruct);

        g_nativeApi.mass.executionContextDestruct =
            reinterpret_cast<MassApi::ExecutionContextDestructFn>(
                addresses.massExecutionContextDestruct);

        g_nativeApi.mass.addEnemyStateRequirement =
            reinterpret_cast<MassApi::AddEnemyStateRequirementFn>(
                addresses.addEnemyStateRequirement);

        g_nativeApi.mass.enemyStateFragmentStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.enemyStateFragmentStaticStruct);

        g_nativeApi.mass.enemyTagStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.enemyTagStaticStruct);

        g_nativeApi.mass.neutralTagStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.neutralTagStaticStruct);

        g_nativeApi.mass.addTagRequirement =
            reinterpret_cast<MassApi::AddTagRequirementFn>(
                addresses.addTagRequirement);

        g_nativeApi.mass.addInventoryRequirement =
            reinterpret_cast<MassApi::AddFragmentRequirementFn>(
                addresses.addInventoryRequirement);

        g_nativeApi.mass.addTransformRequirement =
            reinterpret_cast<MassApi::AddFragmentRequirementFn>(
                addresses.addTransformRequirement);

        g_nativeApi.mass.addOptionalSplineRequirement =
            reinterpret_cast<MassApi::AddFragmentRequirementFn>(
                addresses.addSplineRequirement);

        g_nativeApi.mass.addOptionalAPRequirement =
            reinterpret_cast<MassApi::AddFragmentRequirementFn>(
                addresses.addAPRequirement);

        g_nativeApi.mass.addFoundableParametersRequirement =
            reinterpret_cast<MassApi::AddSharedRequirementFn>(
                addresses.addFoundableParametersRequirement);

        g_nativeApi.mass.addOptionalBuildingParametersRequirement =
            reinterpret_cast<MassApi::AddSharedRequirementFn>(
                addresses.addBuildingParametersRequirement);

        g_nativeApi.mass.addFoundableTagRequirement =
            reinterpret_cast<MassApi::AddSharedRequirementFn>(
                addresses.addFoundableTagRequirement);

        g_nativeApi.mass.getMatchingEntityHandles =
            reinterpret_cast<MassApi::GetMatchingEntityHandlesFn>(
                addresses.getMatchingEntityHandles);

        g_nativeApi.mass.getFragmentDataPtr =
            reinterpret_cast<MassApi::GetFragmentDataPtrFn>(
                addresses.getMassFragmentDataPtr);

        g_nativeApi.mass.getConstSharedFragmentPtr =
            reinterpret_cast<MassApi::GetConstSharedFragmentPtrFn>(
                addresses.getMassConstSharedFragmentPtr);

        g_nativeApi.mass.transformFragmentStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.transformFragmentStaticStruct);

        g_nativeApi.mass.inventoryFragmentStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.inventoryFragmentStaticStruct);

        g_nativeApi.mass.foundableParametersStaticStruct =
            reinterpret_cast<MassApi::StaticStructFn>(
                addresses.foundableParametersStaticStruct);

        g_nativeApi.texture.getBrushTexture =
            reinterpret_cast<TextureApi::GetBrushTextureFn>(
                addresses.getBrushResourceAsTexture2D);

        g_nativeApi.texture.setForceMipLevelsToBeResident =
            reinterpret_cast<
            TextureApi::SetForceMipLevelsToBeResidentFn>(
                addresses.setForceMipLevelsToBeResident);

        g_nativeApi.texture.waitForStreaming =
            reinterpret_cast<TextureApi::WaitForStreamingFn>(
                addresses.waitForStreaming);

        g_nativeApi.texture.getNumResidentMips =
            reinterpret_cast<TextureApi::GetNumResidentMipsFn>(
                addresses.getNumResidentMips);

        g_nativeApi.texture.getNumMipsAllowed =
            reinterpret_cast<TextureApi::GetNumMipsAllowedFn>(
                addresses.getNumMipsAllowed);

        g_nativeApi.texture.getNumMips =
            reinterpret_cast<TextureApi::GetNumMipsFn>(
                addresses.getNumMips);

        g_nativeApi.texture.streamIn =
            reinterpret_cast<TextureApi::StreamInFn>(
                addresses.streamIn);

        g_nativeApi.texture.waitForPendingInitOrStreaming =
            reinterpret_cast<
            TextureApi::WaitForPendingInitOrStreamingFn>(
                addresses.waitForPendingInitOrStreaming);

        g_nativeApi.texture.getPlatformData =
            reinterpret_cast<TextureApi::GetPlatformDataFn>(
                addresses.getPlatformData);

        g_nativeApi.texture.getBulkDataSize =
            reinterpret_cast<TextureApi::GetBulkDataSizeFn>(
                addresses.getBulkDataSize);

        g_nativeApi.texture.canLoadFromDisk =
            reinterpret_cast<TextureApi::CanLoadFromDiskFn>(
                addresses.canLoadFromDisk);

        g_nativeApi.texture.getBulkDataCopy =
            reinterpret_cast<TextureApi::GetBulkDataCopyFn>(
                addresses.getBulkDataCopy);

        g_nativeApi.texture.memoryFree =
            reinterpret_cast<TextureApi::MemoryFreeFn>(
                addresses.memoryFree);

        g_nativeApi.asset.objectArray = reinterpret_cast<const void*>(addresses.objectArray);
        g_nativeApi.asset.fromValidEName = reinterpret_cast<decltype(g_nativeApi.asset.fromValidEName)>(addresses.readbackFromValidEName);
        g_nativeApi.texture.submitRenderCommand = reinterpret_cast<decltype(g_nativeApi.texture.submitRenderCommand)>(addresses.readbackSubmit);
        g_nativeApi.texture.readbackConstruct = reinterpret_cast<decltype(g_nativeApi.texture.readbackConstruct)>(addresses.readbackConstruct);
        g_nativeApi.texture.readbackDestroy = reinterpret_cast<decltype(g_nativeApi.texture.readbackDestroy)>(addresses.readbackDestroy);
        g_nativeApi.texture.readbackCopy = reinterpret_cast<decltype(g_nativeApi.texture.readbackCopy)>(addresses.readbackCopy);
        g_nativeApi.texture.readbackLock = reinterpret_cast<decltype(g_nativeApi.texture.readbackLock)>(addresses.readbackLock);
        g_nativeApi.texture.readbackUnlock = reinterpret_cast<decltype(g_nativeApi.texture.readbackUnlock)>(addresses.readbackUnlock);
        g_nativeApi.texture.immediateFlush = reinterpret_cast<decltype(g_nativeApi.texture.immediateFlush)>(addresses.readbackImmediateFlush);
        g_nativeApi.texture.markRHIResourceForDelete = reinterpret_cast<decltype(g_nativeApi.texture.markRHIResourceForDelete)>(addresses.readbackMarkForDelete);
        g_nativeApi.asset.memoryMalloc = reinterpret_cast<decltype(g_nativeApi.asset.memoryMalloc)>(addresses.readbackMalloc);
        g_nativeApi.texture.renderCommandPipe = reinterpret_cast<decltype(g_nativeApi.texture.renderCommandPipe)>(addresses.readbackPipe);
        g_nativeApi.texture.explicitGpuCount = reinterpret_cast<decltype(g_nativeApi.texture.explicitGpuCount)>(addresses.readbackGpuCount);
        g_nativeApi.asset.activeGarbageCollection = reinterpret_cast<decltype(g_nativeApi.asset.activeGarbageCollection)>(addresses.activeGarbageCollection);
        g_nativeApi.asset.exitPurge = reinterpret_cast<decltype(g_nativeApi.asset.exitPurge)>(addresses.exitPurge);
        g_nativeApi.world.createWorld = reinterpret_cast<decltype(g_nativeApi.world.createWorld)>(addresses.createWorld);
        g_nativeApi.world.initWorld = reinterpret_cast<decltype(g_nativeApi.world.initWorld)>(addresses.initWorld);
        g_nativeApi.world.updateWorldComponents = reinterpret_cast<decltype(g_nativeApi.world.updateWorldComponents)>(addresses.updateWorldComponents);
        g_nativeApi.world.cleanupWorld = reinterpret_cast<decltype(g_nativeApi.world.cleanupWorld)>(addresses.cleanupWorld);
        g_nativeApi.world.isGarbageCollectingAndLocking = reinterpret_cast<decltype(g_nativeApi.world.isGarbageCollectingAndLocking)>(addresses.isGarbageCollectingAndLocking);
        g_nativeApi.world.isIncrementalPurgePending = reinterpret_cast<decltype(g_nativeApi.world.isIncrementalPurgePending)>(addresses.isIncrementalPurgePending);
        g_nativeApi.world.isIncrementalReachabilityPending = reinterpret_cast<decltype(g_nativeApi.world.isIncrementalReachabilityPending)>(addresses.isIncrementalReachabilityPending);
        g_nativeApi.world.destroyActor = reinterpret_cast<decltype(g_nativeApi.world.destroyActor)>(addresses.destroyActor);
        g_nativeApi.asset.spawnObject = reinterpret_cast<decltype(g_nativeApi.asset.spawnObject)>(addresses.spawnObject);
        g_nativeApi.asset.setObjectFlags = reinterpret_cast<decltype(g_nativeApi.asset.setObjectFlags)>(addresses.setObjectFlags);
        g_nativeApi.player.registerComponent = reinterpret_cast<decltype(g_nativeApi.player.registerComponent)>(addresses.registerComponent);
        g_nativeApi.player.unregisterComponent = reinterpret_cast<decltype(g_nativeApi.player.unregisterComponent)>(addresses.unregisterComponent);
        g_nativeApi.player.destroyComponent = reinterpret_cast<decltype(g_nativeApi.player.destroyComponent)>(addresses.destroyComponent);
        g_nativeApi.texture.initRenderTarget = reinterpret_cast<decltype(g_nativeApi.texture.initRenderTarget)>(addresses.initRenderTarget);
        g_nativeApi.texture.getRenderTargetResource = reinterpret_cast<decltype(g_nativeApi.texture.getRenderTargetResource)>(addresses.getRenderTargetResource);
        g_nativeApi.texture.transitionResources = reinterpret_cast<decltype(g_nativeApi.texture.transitionResources)>(addresses.transitionResources);
        g_nativeApi.texture.renderFenceConstruct = reinterpret_cast<decltype(g_nativeApi.texture.renderFenceConstruct)>(addresses.renderFenceConstruct);
        g_nativeApi.texture.renderFenceDestroy = reinterpret_cast<decltype(g_nativeApi.texture.renderFenceDestroy)>(addresses.renderFenceDestroy);
        g_nativeApi.texture.renderFenceBegin = reinterpret_cast<decltype(g_nativeApi.texture.renderFenceBegin)>(addresses.renderFenceBegin);
        g_nativeApi.texture.renderFencePoll = reinterpret_cast<decltype(g_nativeApi.texture.renderFencePoll)>(addresses.renderFencePoll);

        g_nativeApi.asset.retainObject = reinterpret_cast<decltype(g_nativeApi.asset.retainObject)>(addresses.retainObject);
        g_nativeApi.asset.releaseObject = reinterpret_cast<decltype(g_nativeApi.asset.releaseObject)>(addresses.releaseObject);
        g_nativeApi.asset.nameEqualsWide = reinterpret_cast<decltype(g_nativeApi.asset.nameEqualsWide)>(addresses.nameEqualsWide);
        g_nativeApi.player.isGameThread = reinterpret_cast<PlayerApi::IsGameThreadFn>(addresses.isGameThread);
        g_nativeApi.splinePayload.get = reinterpret_cast<SplinePayloadApi::GetFn>(addresses.getSplineActorData);
        g_nativeApi.splinePayload.destroy = reinterpret_cast<SplinePayloadApi::DestroyFn>(addresses.destroySplineActorPayloadData);
        g_nativeApi.splinePayload.payloadHandleCopyConstruct =
            reinterpret_cast<SplinePayloadApi::PayloadHandleCopyConstructFn>(
                addresses.payloadHandleCopyConstruct);
        g_nativeApi.splinePayload.payloadHandleDestruct =
            reinterpret_cast<SplinePayloadApi::PayloadHandleDestructFn>(
                addresses.payloadHandleDestruct);
        // This populates the same static type cache used by the native typed getter.
        // No script-struct discovery belongs in the gameplay numerical adapter.
        g_nativeApi.splinePayload.payloadType =
            reinterpret_cast<MassApi::StaticStructFn>(addresses.splineActorPayloadStaticStruct)();
        if (!g_nativeApi.splinePayload.payloadType)
        {
            Shutdown();
            return false;
        }

        g_bindingsInitialized = true;

        const char* failureReason = nullptr;
        if (!NativeApi::PublishCaptureAdmission(addresses, &failureReason))
        {
            LOG_ERROR("MiniMap: required native binding publication failed: %s",
                failureReason ? failureReason : "unspecified capture, renderer, or package-load contract failure");
            Shutdown();
            return false;
        }

        LOG_INFO(
            "MiniMap: all required native API bindings initialized");

        return true;
    }


    /** Publishes the complete required capture, renderer, and package-load binding contracts. */
    bool NativeApi::PublishCaptureAdmission(
        const MiniMapFingerprints::ResolvedAddresses& addresses,
        const char** failureReason) noexcept
    {
        if (failureReason)
            *failureReason = nullptr;
        if (!g_bindingsInitialized)
        {
            if (failureReason) *failureReason = "native-api-common-bindings-not-initialized";
            return false;
        }
        if (g_nativeApi.captureAdmission.IsComplete())
        {
            if (failureReason) *failureReason = "capture-admission-already-published";
            return false;
        }
        CaptureAdmissionApi candidate;
        candidate.shouldCreateSubsystem = reinterpret_cast<CaptureAdmissionApi::ShouldCreateSubsystem*>(
            addresses.captureShouldCreateSubsystem);
        candidate.isGameWorld = reinterpret_cast<CaptureAdmissionApi::WorldPredicate*>(
            addresses.captureIsGameWorld);
        candidate.isPreviewWorld = reinterpret_cast<CaptureAdmissionApi::WorldPredicate*>(
            addresses.captureIsPreviewWorld);
        candidate.findWorldInPackage = reinterpret_cast<CaptureAdmissionApi::FindWorldInPackage*>(
            addresses.captureFindWorldInPackage);
        candidate.isPartitionInitialized = reinterpret_cast<CaptureAdmissionApi::PartitionPredicate*>(
            addresses.captureIsPartitionInitialized);
        candidate.uninitializePartition = reinterpret_cast<CaptureAdmissionApi::UninitializePartition*>(
            addresses.captureUninitializePartition);
        candidate.enumeratePartitions = reinterpret_cast<CaptureAdmissionApi::EnumeratePartitions*>(
            addresses.captureEnumeratePartitions);
        candidate.forceUnload = reinterpret_cast<CaptureAdmissionApi::ForceUnload*>(addresses.captureForceUnload);
        candidate.updatePartition = reinterpret_cast<CaptureAdmissionApi::UpdatePartition*>(addresses.captureUpdatePartition);
        candidate.updateLevels = reinterpret_cast<CaptureAdmissionApi::UpdateLevels*>(addresses.captureUpdateLevels);
        candidate.sendEndOfFrame = reinterpret_cast<CaptureAdmissionApi::WorldAction*>(addresses.captureSendEndOfFrame);
        candidate.routeActorInitialize = reinterpret_cast<CaptureAdmissionApi::RouteActorInitialize*>(
            addresses.captureRouteActorInitialize);
        candidate.flushVisibility = reinterpret_cast<CaptureAdmissionApi::FlushVisibility*>(addresses.captureFlushVisibility);
        candidate.waitRenderFence = reinterpret_cast<CaptureAdmissionApi::WaitRenderFence*>(addresses.captureWaitRenderFence);
        candidate.visibilityPending = reinterpret_cast<CaptureAdmissionApi::WorldPredicate*>(addresses.captureVisibilityPending);
        candidate.hasEndOfFrameUpdates = reinterpret_cast<CaptureAdmissionApi::WorldPredicate*>(
            addresses.captureHasEndOfFrameUpdates);
        candidate.worldPartitionQuery = addresses.captureWorldPartitionQuery;
        candidate.querySourceConstructor = reinterpret_cast<CaptureAdmissionApi::QuerySourceConstructor*>(
            addresses.captureQuerySourceConstructor);
        candidate.querySourceDestructor = reinterpret_cast<CaptureAdmissionApi::QuerySourceDestructor*>(
            addresses.captureQuerySourceDestructor);
        candidate.runtimeCellDataOffset = static_cast<std::uint32_t>(
            addresses.captureRuntimeCellDataOffset);
        candidate.isHLODEnabled = reinterpret_cast<CaptureAdmissionApi::HLODEnabled*>(
            addresses.captureIsHLODEnabled);
        candidate.createStreamingContext = addresses.captureCreateStreamingContext;
        candidate.effectiveCellState = addresses.captureEffectiveCellState;
        candidate.canStream = reinterpret_cast<CaptureAdmissionApi::PartitionPredicate*>(addresses.captureCanStream);
        candidate.serverStreamingEnabled = reinterpret_cast<CaptureAdmissionApi::PartitionPredicate*>(addresses.captureServerStreamingEnabled);
        candidate.serverStreamingOutEnabled = reinterpret_cast<CaptureAdmissionApi::PartitionPredicate*>(addresses.captureServerStreamingOutEnabled);
        if (!candidate.IsComplete())
        {
            if (failureReason) *failureReason = candidate.FirstMissingBindingName();
            return false;
        }
        const char* rendererFailureReason = nullptr;
        MiniMapLib::Native::NativeOrthographicRendererBindings rendererBindings{};
        rendererBindings.rendererGetRendererModule = addresses.rendererGetRendererModule;
        rendererBindings.rendererFamilyValuesConstruct = addresses.rendererFamilyValuesConstruct;
        rendererBindings.rendererFamilyConstruct = addresses.rendererFamilyConstruct;
        rendererBindings.rendererFamilyDestroy = addresses.rendererFamilyDestroy;
        rendererBindings.rendererViewConstruct = addresses.rendererViewConstruct;
        rendererBindings.rendererCanvasConstruct = addresses.rendererCanvasConstruct;
        rendererBindings.rendererCanvasDestroy = addresses.rendererCanvasDestroy;
        rendererBindings.rendererFixedScreenPercentageConstruct =
            addresses.rendererFixedScreenPercentageConstruct;
        rendererBindings.rendererShowFlagOverride = addresses.rendererShowFlagOverride;
        rendererBindings.rendererGatherExtensions = addresses.rendererGatherExtensions;
        rendererBindings.rendererGetComponentScene = addresses.rendererGetComponentScene;
        rendererBindings.rendererGetWorldSettings = addresses.rendererGetWorldSettings;
        rendererBindings.rendererStartPostProcess = addresses.rendererStartPostProcess;
        rendererBindings.rendererEndPostProcess = addresses.rendererEndPostProcess;
        rendererBindings.rendererEngineGlobal = addresses.rendererEngineGlobal;
        rendererBindings.rendererAddDrawTexturePass = addresses.rendererAddDrawTexturePass;
        rendererBindings.rendererCreateRenderTarget = addresses.rendererCreateRenderTarget;
        rendererBindings.rendererRegisterExternalTexture = addresses.rendererRegisterExternalTexture;
        rendererBindings.rendererRegisterGCObject = addresses.rendererRegisterGCObject;
        rendererBindings.rendererUnregisterGCObject = addresses.rendererUnregisterGCObject;
        rendererBindings.rendererEngineExitRequested = addresses.rendererEngineExitRequested;
        rendererBindings.rendererViewInitOptionsConstruct = addresses.rendererViewInitOptionsConstruct;
        rendererBindings.rendererViewInitOptionsDestroy = addresses.rendererViewInitOptionsDestroy;
        rendererBindings.rendererShowFlagsConstruct = addresses.rendererShowFlagsConstruct;
        rendererBindings.rendererWideNameConstruct = addresses.rendererWideNameConstruct;
        rendererBindings.rendererAbi = addresses.rendererAbi;
        rendererBindings.memoryMalloc = g_nativeApi.asset.memoryMalloc;
        rendererBindings.getRenderTargetBase =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::GetRenderTargetBase;
        rendererBindings.constructTextureReference =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::ConstructTextureReference;
        rendererBindings.destroyTextureReference =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::DestroyTextureReference;
        rendererBindings.isTextureReferenceValid =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::IsTextureReferenceValid;
        rendererBindings.getTextureReferenceDescription =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::GetTextureReferenceDescription;
        rendererBindings.getTextureReferencePointer =
            &MiniMapLib::Services::Map::Native::UnrealTextureReferenceAdapter::GetTextureReferencePointer;
        if (!MiniMapLib::Native::NativeOrthographicRenderer::Initialize(rendererBindings, &rendererFailureReason))
        {
            if (failureReason) *failureReason = rendererFailureReason
                ? rendererFailureReason : "renderer-initialization-rejected";
            return false;
        }
        const char* packageLoadFailureReason = nullptr;
        if (!PublishPackageLoad(addresses, &packageLoadFailureReason))
        {
            MiniMapLib::Native::NativeOrthographicRenderer::Shutdown();
            if (failureReason) *failureReason = packageLoadFailureReason
                ? packageLoadFailureReason : "package-load-publication-rejected";
            return false;
        }
        g_nativeApi.renderer.submitOrthographic = &MiniMapLib::Native::NativeOrthographicRenderer::Submit;
        g_nativeApi.renderer.allocateViewState = &MiniMapLib::Native::NativeOrthographicRenderer::AllocateViewState;
        g_nativeApi.renderer.destroyViewState = &MiniMapLib::Native::NativeOrthographicRenderer::DestroyViewState;
        g_nativeApi.captureAdmission = candidate;
        return true;
    }

    /** Builds the complete package-load contract before plugin-wide NativeApi publication. */
    bool NativeApi::PublishPackageLoad(
        const MiniMapFingerprints::ResolvedAddresses& addresses,
        const char** failureReason) noexcept
    {
        if (failureReason)
            *failureReason = nullptr;
        if (!g_bindingsInitialized)
        {
            if (failureReason) *failureReason = "native-api-common-bindings-not-initialized";
            return false;
        }
        if (g_nativeApi.packageLoad.IsComplete())
        {
            if (failureReason) *failureReason = "package-load-already-published";
            return false;
        }
        PackageLoadApi candidate;
        candidate.allocate = reinterpret_cast<PackageLoadApi::Allocate*>(addresses.captureDelegateAllocate);
        candidate.generateHandle = reinterpret_cast<PackageLoadApi::GenerateHandle*>(addresses.captureGenerateHandle);
        candidate.readersTls = reinterpret_cast<PackageLoadApi::NativeTls*>(addresses.captureReadersTls);
        candidate.destructionTls = reinterpret_cast<PackageLoadApi::NativeTls*>(addresses.captureDestructionTls);
        candidate.reallocate = reinterpret_cast<PackageLoadApi::Reallocate*>(addresses.captureReallocate);
        candidate.quantizeSize = reinterpret_cast<PackageLoadApi::QuantizeSize*>(addresses.captureQuantizeSize);
        candidate.resizeHeapAllocation = reinterpret_cast<PackageLoadApi::ResizeHeapAllocation*>(
            addresses.captureResizeHeapAllocation);
        candidate.resizeAlignedHeapAllocation = reinterpret_cast<PackageLoadApi::ResizeAlignedHeapAllocation*>(
            addresses.captureResizeAlignedHeapAllocation);
        candidate.checkFailure = reinterpret_cast<PackageLoadApi::CheckFailure*>(addresses.captureCheckFailure);
        candidate.invalidArrayCount = reinterpret_cast<PackageLoadApi::InvalidArrayCount*>(addresses.captureInvalidArrayCount);
        candidate.invalidSetCount = reinterpret_cast<PackageLoadApi::InvalidArrayCount*>(addresses.captureInvalidSetCount);
        candidate.hashNameEntry = reinterpret_cast<PackageLoadApi::HashNameEntry*>(addresses.captureHashNameEntry);
        candidate.worldTypePreloadMap = reinterpret_cast<void*>(addresses.captureWorldTypePreloadMap);
        candidate.makePath = reinterpret_cast<PackageLoadApi::MakePath*>(addresses.captureMakePackagePath);
        candidate.load = addresses.captureLoadPackage;
        candidate.flushRequest = reinterpret_cast<PackageLoadApi::FlushRequest*>(addresses.captureFlushRequest);
        candidate.loadingSuspended = reinterpret_cast<PackageLoadApi::LoadingSuspended* const*>(
            addresses.captureLoadingSuspended);
        if (!candidate.IsComplete())
        {
            if (failureReason) *failureReason = candidate.FirstMissingBindingName();
            return false;
        }
        g_nativeApi.packageLoad = candidate;
        return true;
    }

    void Shutdown()
    {
        MiniMapLib::Native::NativeOrthographicRenderer::Shutdown();
        g_nativeApi = {};
        g_bindingsInitialized = false;
        g_initialized = false;
    }


    bool IsInitialized()
    {
        return g_initialized;
    }


    const NativeApi* Get()
    {
        if (!g_initialized)
        {
            return nullptr;
        }

        return &g_nativeApi;
    }
}

#endif
