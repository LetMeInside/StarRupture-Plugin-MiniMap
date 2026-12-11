# Terrain Acquisition and Persistent Cache Identity

## Outdoor source acquisition

[TerrainSource](../../Src/Map/Terrain/TerrainSource.cpp) resolves the map-menu settings class default through the Objects service, loads its TerrainData soft reference, and selects the segment from world position and authored pivot and spacing. World X maps to grid Y and local U. World Y maps to grid X and local V. The Radiation2 brush is selected at radiation level 1 when it supplies a texture. A missing Radiation2 texture selects the ordinary brush. The source path resolves brush data without opening the native map menu.

[StarRuptureTerrainProvider](../../Src/Map/Terrain/StarRuptureTerrainProvider.cpp) scopes retrieval to the current session and re-resolves the selected texture around the native pending-init/streaming wait. A returned wait establishes neither CPU residency nor copy success. On acquisition, [TerrainChunkAcquisition](../../Src/Map/Terrain/TerrainChunkAcquisition.cpp) validates the 2048 × 2048 non-virtual BC1 mip-zero source (native pixel format 5 and 2,097,152 bytes). The native BulkData copy is paired with native memory release. Platform, mip and texture pointers are borrowed. Owned chunk bytes cross into the service. [Native binding and reflected field admission](../ModLoader/Compatibility-and-Version-Resolution.md)

## Texture platform-data layout

The [TextureAccess helper](../../Src/Native/TextureAccess.cpp) uses a private, manually described layout rather than generated SDK members:

| Current local layout | Offset / size | Interpretation in current helper |
|---|---:|---|
| Platform `SizeX`, `SizeY`, packed data, format | `SizeX +0`, `SizeY +4`, packed +8, format byte +0xC | `FTexturePlatformData`-like metadata. |
| Mip pointer container | `+0x18` | Exposes mip pointer array and mip count/capacity. Local layout total `0x38`. |
| VTData / CPUCopy | `+0x28` / `+0x30` | Opaque pointers copied to output. |
| Mip BulkData storage | mip `+0x20`, size fields at `+0x48` | Mip local layout size `0x50`; `SizeX/Y/Z` are 16-bit at +0x48/+0x4A/+0x4C. |

These are local helper assumptions and compile-time assertions. Executable layout verification is build-specific. The local helper reads sRGB through the offset and mask validated by Bootstrap and stored in `NativeApi.texture`; it does not fix the runtime bit at the old SDK location. It requires non-null texture, platform-data return, mip pointer container, selected mip pointer and native function pointers. `QueryMipData` bounds the mip index against reported MipCount, then calls native size and disk-capability getters. Terrain caller separately requires source metadata 2048×2048, pixel format 5, no `VTData`, positive mip count, mip pointers, mip-zero dimensions equal platform dimensions, nonzero `SizeZ`, non-null BulkData and exact byte size.

Current evidence does **not** show that a valid platform pointer guarantees resident bytes; platform, mip, and BulkData addresses are borrowed. The caller copies bytes before later decode, but [Rendering and Asset Capture](Rendering-and-Asset-Capture.md) discusses the broader distinction between asset metadata readiness and CPU storage lifetime. This document does not duplicate its general render-data findings.

## StarRupture provider identities

Outdoor revisions include content context, radiation, brush selection and texture name. Generated terrain uses the provider SourceId and capture configuration revision. See [Terrain cache format and identity](https://github.com/LetMeInside/MiniMapLib/blob/develop/Docs/Engine/Terrain-Acquisition-and-Cache-Identity.md).

| Representative filename | Meaning |
| --- | --- |
| `ChimeraMain_World_3_2.terrain` | Baseline outdoor page at grid (3, 2), with radiation level 0 and the Ordinary brush. |
| `ChimeraMain_World_Radiation1_Brush1_2_2.terrain` | Outdoor page at grid (2, 2), with radiation level 1 and the Radiation2 brush selected. |
| `ChimeraMain_ForgottenEngine1_Level1.terrain` | Generated Level 1 page using the provider's configured filename stem. |

The radiation level comes from game state. The brush suffix encodes the selected variant enum, whose two values are Ordinary = 0 and Radiation2 = 1. At radiation level 1, an unavailable alternate texture falls back to the Ordinary brush and produces a Radiation1_Brush0 suffix. Both values also contribute to the outdoor content revision together with the selected texture asset name. [TerrainSource variants](../../Src/Map/Terrain/TerrainSource.h), [StarRuptureTerrainProvider](../../Src/Map/Terrain/StarRuptureTerrainProvider.cpp), [Filename codec](https://github.com/LetMeInside/MiniMapLib/blob/develop/Src/MiniMapLib/Services/Map/Terrain/Cache/TerrainCacheRecord.cpp)

## Historical native evidence

The 25 October 2026 acquisition investigation reports 2048-square BC1 mip-zero terrain and 256-pixel chunks on StarRupture CL-127004 with ModLoader 1.22.0/interface 70. Its plugin DLL lacked a sourceRevision stamp. Reported delay clustered after cache hits, but the trace mixed texture wait, logging, teardown, decoding, upload and scheduling. The dominant phase and exact native wait/BulkData failure semantics remain unverified. Earlier provenance experiments and dense v1/v2 layouts describe superseded implementations. Current compatibility uses the provider identity and v3 record checks above. The version-resolution documentation identifies the reflected-field boundary between CL-127004 and CL-130045. [Compatibility and Version Resolution](../ModLoader/Compatibility-and-Version-Resolution.md)
