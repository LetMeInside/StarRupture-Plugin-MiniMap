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

## Per-page identity and naming

Each terrain record identifies its provider source, content revision, locator, dimensions, encoding, sRGB interpretation, affine registration and logical page. Outdoor identity includes world and grid, and its content revision incorporates content context, radiation, selected brush variant and texture asset name. Generated terrain uses SourceId as its persisted locator and the provider supplies the capture configuration revision. Changes affecting pixels, including pass geometry and capture settings, must be reflected in the provider's revision contract. Registration identifies pixel placement independently of the filename. CacheRoot's executable resource digest and graphics revision gate startup compatibility across both owners. [TerrainCacheIdentity](../../Src/Services/Map/Terrain/Cache/TerrainCacheIdentity.h), [Capture configuration](../../Src/Map/Terrain/ForgottenEngineCaptureConfiguration.cpp), [CacheRoot architecture](../Architecture/CacheRoot-Architecture.md)

The Terrain owner stores files under the plugin cache root's Terrain directory. A page uses its configured filename stem or CollectionKey_X_Y followed by .terrain. X and Y are signed decimal. Collection keys and stems must satisfy the codec's bounded ASCII filename rules. The configured stem selects the filename and is omitted from the serialized identity.

| Representative filename | Meaning |
| --- | --- |
| `ChimeraMain_World_3_2.terrain` | Baseline outdoor page at grid (3, 2), with radiation level 0 and the Ordinary brush. |
| `ChimeraMain_World_Radiation1_Brush1_2_2.terrain` | Outdoor page at grid (2, 2), with radiation level 1 and the Radiation2 brush selected. |
| `ChimeraMain_ForgottenEngine1_Level1.terrain` | Generated Level 1 page using the provider's configured filename stem. |

The radiation level comes from game state. The brush suffix encodes the selected variant enum, whose two values are Ordinary = 0 and Radiation2 = 1. At radiation level 1, an unavailable alternate texture falls back to the Ordinary brush and produces a Radiation1_Brush0 suffix. Both values also contribute to the outdoor content revision together with the selected texture asset name. [TerrainSource variants](../../Src/Map/Terrain/TerrainSource.h), [StarRuptureTerrainProvider](../../Src/Map/Terrain/StarRuptureTerrainProvider.cpp), [Filename codec](../../Src/Services/Map/Terrain/Cache/TerrainCacheRecord.cpp)

## Terrain cache v3 binary format

All integers are little-endian. The file comprises the fixed 88-byte header, identity record, occupancy bitmap and contiguous occupied payload. Offsets below are from file start.

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 8 | ASCII TRNCACHE |
| 8 | 4 | Record version, 3 |
| 12 | 4 | Header length, 88 |
| 16 | 8 | Identity byte length |
| 24 | 8 | Occupied payload byte length |
| 32 | 8 | Total file byte length |
| 40 | 4 | Image width in pixels |
| 44 | 4 | Image height in pixels |
| 48 | 4 | Chunk width, 256 |
| 52 | 4 | Chunk height, 256 |
| 56 | 4 | Grid width in chunks |
| 60 | 4 | Grid height in chunks |
| 64 | 4 | Logical chunk count |
| 68 | 4 | Encoding, 1 for BC1 and 2 for RGBA8 |
| 72 | 4 | sRGB flag, 0 or 1 |
| 76 | 4 | Chunk order, 1 for Y-major/X-minor |
| 80 | 8 | Bytes per occupied chunk |

The identity record is limited to 1 MiB. It serializes, in order, SourceId, ContentRevision and Locator strings, then width, height, encoding and sRGB as four uint32 values. Six IEEE-754 binary64 values follow in the order Origin.X, Origin.Y, U.X, U.Y, V.X, V.Y, with signed zero normalized to positive zero. The final fields are the ASCII case-folded collection key string and signed 32-bit page X and Y. Each string is a uint64 byte length followed by exactly those bytes.

For N logical chunks, the bitmap is ceil(N / 8) bytes. Logical index i = y × gridWidth + x uses bit (i mod 8), least significant bit first, in byte floor(i / 8). Padding bits must be zero. A set bit represents one occupied chunk, independent of pixel encoding. BC1 uses 32,768 bytes per chunk, and opaque RGBA8 uses 262,144 bytes per chunk. Payloads are packed in increasing logical index with no slots for absent chunks.

For an occupied chunk i, the absolute offset is 88 + identityBytes + bitmapBytes + countSetBitsBefore(i) × chunkBytes. A read of an absent chunk succeeds with empty bytes. An entirely empty page has a zero bitmap and zero payload and is a valid record. [TerrainCacheRecord](../../Src/Services/Map/Terrain/Cache/TerrainCacheRecord.cpp), [TerrainImage](../../Src/Services/Map/Terrain/TerrainImage.cpp)

## Validation and regeneration

Admission derives lengths from the expected identity and bitmap. It requires supported square dimensions of 256, 512, 1024 or 2048 pixels, a valid registration, valid naming and bounded record lengths. It compares the canonical identity and header byte for byte, checks bitmap length and padding, and requires exact file length. Payload reads check read success and require every read RGBA8 alpha byte to equal 255. A direct chunk read validates only the requested payload. Full-page reads and preflight check all occupied payloads. BC1 payload admission checks byte length and read success. The format has no pixel checksum.

File operations are serialized by the Terrain owner. Writes validate image identity and layout, write a sibling .tmp, check close and replace the target with MoveFileExW using REPLACE_EXISTING and WRITE_THROUGH. Reads leave rejected files in place. Older records (including v1 and v2), mismatched identities and malformed records are ineligible for reuse. Outdoor acquisition can reacquire source bytes after a failed cache read. Interior preflight schedules regeneration for Miss, InvalidFileSize and HeaderMismatch. Other failures, including ReadFailure from an RGBA8 alpha check, can fail the capture batch. Successful persistence replaces the old record. [TerrainFileCache](../../Src/Services/Map/Terrain/Cache/TerrainFileCache.cpp), [TerrainService](../../Src/Services/Map/Terrain/TerrainService.cpp)

## Historical native evidence

The 25 October 2026 acquisition investigation reports 2048-square BC1 mip-zero terrain and 256-pixel chunks on StarRupture CL-127004 with ModLoader 1.22.0/interface 70. Its plugin DLL lacked a sourceRevision stamp. Reported delay clustered after cache hits, but the trace mixed texture wait, logging, teardown, decoding, upload and scheduling. The dominant phase and exact native wait/BulkData failure semantics remain unverified. Earlier provenance experiments and dense v1/v2 layouts describe superseded implementations. Current compatibility uses the provider identity and v3 record checks above. The version-resolution documentation identifies the reflected-field boundary between CL-127004 and CL-130045. [Compatibility and Version Resolution](../ModLoader/Compatibility-and-Version-Resolution.md)
