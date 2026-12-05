# CacheRoot Architecture

## Ownership and compatibility

[CacheRoot](../../Src/Services/CacheRoot/CacheRoot.cpp) owns root compatibility admission, the graphics revision and the exit-clear attempt/result. The plugin supplies the cache root under its module directory (MiniMap/Cache), the executable path and the clear callback. Terrain and Building independently own their cache paths, I/O and clearing. The plugin callback calls both owners and combines their results. [plugin.cpp](../../Src/plugin.cpp), [TerrainFileCache](../../Src/Services/Map/Terrain/Cache/TerrainFileCache.cpp), [SpriteSourceManager](../../Src/Services/Map/Buildings/Cache/SpriteSourceManager.cpp)

CacheRoot maps the supplied executable read-only and validates its PE RT_VERSION resources. It sorts entries by numeric/named resource identity and language, rejects duplicates, and computes SHA-256 over the version-info domain and a little-endian uint32 resource count. Each resource contributes uint32 named flag, numeric ID and name length in UTF-16 code units, the UTF-16LE name bytes for a named resource, then uint32 language, code page and payload size, followed by the exact resource bytes. The domain MiniMap VERSIONINFO includes its terminating NUL. The digest covers this resource stream. Individual terrain identity is checked at the page record. [Terrain cache v3](../Engine/Terrain-Acquisition-and-Cache-Identity.md)

CacheInfo is a packed 48-byte record on Windows.

| Offset | Bytes | Value |
| ---: | ---: | --- |
| 0 | 8 | ASCII MMCACHE1 |
| 8 | 4 | Little-endian format version 1 |
| 12 | 32 | Executable version-resource SHA-256 |
| 44 | 4 | Little-endian service graphics revision, currently 2 |

Missing or invalid metadata, an executable digest mismatch, a graphics revision mismatch or configured startup clearing requests both owners to clear their caches before replacement metadata is published. Clear and metadata publication must succeed for admission. If fingerprint calculation fails, successful clearing and removal of stale metadata permit admission for the run without a persisted compatibility record. Metadata replacement uses a sibling temporary and Windows replace/write-through flags. [CacheRoot layout](../../Src/Services/CacheRoot/CacheRoot.h)

## Gameplay and application lifecycle

The General ClearCache setting defaults to false. When enabled it requests startup invalidation and one exit clear after quiescence. Ordinary gameplay termination retires session resources, keeps the service owners available for later sessions and leaves application-wide clearing to startup or shutdown. [Configuration](../../Src/Config/Config.cpp)

Engine notification and final plugin shutdown share a coordinator. It closes gameplay admission, drains gameplay callbacks and requires the appropriate native game thread. Building closes external and HUD consumers, stops its session, and retires its capture renderer. Terrain retires private streaming and capture, joins processing and closes its cache I/O. Both owner acknowledgements and renderer callback drainage are required before the coordinator records quiescence and requests exit clearing.

Incomplete retirement preserves the owners and leaves the attempt available for a later shutdown entry. After one actual clear attempt, CacheRoot retains the result, including failure, for that plugin lifetime. Subsequent shutdown entry can reuse the recorded quiescence acknowledgement.

Callback-body drainage and the return of a host deregistration request are separate evidence. Neither provides a host guarantee that registry entries were physically removed or that a DLL can safely unload. The engine shutdown notification precedes engine teardown in the inspected host path. A later renderer tick or final plugin shutdown during process termination is not guaranteed. The host's void shutdown callback gives the plugin no unload veto. [Loading and World Transitions](../Lifecycle/Loading-and-World-Transitions.md)
