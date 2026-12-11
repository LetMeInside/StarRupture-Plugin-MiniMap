# StarRupture Terrain integration

[plugin.cpp](../../Src/plugin.cpp) wires the MiniMapLib Terrain service to game providers, native bindings, lifecycle callbacks and the texture backend. The StarRupture outdoor path and generated-page definitions are described in [source acquisition](../Engine/Terrain-Acquisition-and-Cache-Identity.md) and [capture integration](../Engine/Terrain-Capture.md). [Terrain service architecture](https://github.com/LetMeInside/MiniMapLib/blob/develop/Docs/Architecture/Terrain-Service-Architecture.md) covers reusable page composition, workers, cache and presentation.

## Forgotten Engine integration

The game integration selects among five logical pages, handles intermediate landings and retains the previous floor while airborne. The provider defines the building footprint and the entrance pass for the elevator, respawn room and connecting passage. The indoor viewport uses a black backing and omits the outdoor building layer. [Terrain integration](../../Src/Map/Terrain/Terrain.cpp), [Capture configuration](../../Src/Map/Terrain/ForgottenEngineCaptureConfiguration.cpp)

The 5 December 2026 owner acceptance covered six capture passes, cold generation, warm reuse of all five pages, and the tested gameplay transitions and retirement paths. The accepted cold batch took about 35 seconds in the recorded run, including private streaming and capture preparation. The accepted pages occupied 68 of 320 chunks, with 17 MiB of logical RGBA8 payload versus 80 MiB for dense storage, a 78.75% reduction in logical payload. GPU memory and controlled performance were outside the scope of that comparison. [Issue #7](https://github.com/LetMeInside/StarRupture-Plugin-MiniMap/issues/7) remains open pending reporter verification. The original reporter scenario remains runtime-unverified.

The [capture incident record](../Engine/Terrain-Capture.md#v140-view-state-lifetime-incident--5-december-2026) preserves the view-state lifetime findings.

## M6C.1 host boundary

MiniMap's `TerrainChunks.cpp` uses the public `TerrainImage` BC1 operations, and `StarRuptureTerrainNativeBindings.cpp` uses the public native admission dispatcher. StarRupture discovery, SDK-backed providers, game-specific bindings, world identity and callback registration remain host responsibilities. The host consumes the stable borrowed service owned by MiniMapLib and forwards each engine tick once through `Library::OnEngineTick(float)`; shutdown is notified through `Library::OnEngineShutdown()`. MiniMapLib owns its internal service advancement and retirement progression. The M6C.1 audit found no direct host includes from MiniMapLib Terrain acquisition, cache, capture or processing implementation directories.

## CL-131596 runtime qualification

The selected production Client and Server Game-SDK build markers and MiniMap's generated version-map identity are CL-131596. The owner accepted runtime verification on game CL-131596 with ModLoader 1.28.1 and plugin interface 78, including cold-cache generation and persistence of all five Forgotten Engine Terrain images. The tested candidate was then versioned 1.4.1; the completed integration is now prepared for release as 1.4.2. The release minimum remains ModLoader 1.25.0 / interface 78. CI's release binary still requires its non-publishing verification build and artifact review.
