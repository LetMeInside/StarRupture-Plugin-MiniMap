# StarRupture BuildingMap integration

## Scope and data flow

MiniMap hosts the MiniMapLib BuildingMap service for building presentation. Terrain, fog, foundables and POIs have separate host integration.

The HUD building layer is [BuildingLayer](../../Src/UI/BuildingLayer.h). Its data flow is:

```text
BuildingLayer -> BuildingCollectorV2 -> immutable Section publications
  -> BuildingMapService -> Section scheduling and prepared scenes
  -> immutable GPU viewport snapshot -> ICanvas -> AlienX adapter
```

[BuildingCollectorV2](../../Src/Map/Buildings/BuildingCollectorV2.h), [BuildingDefinitionAcquisition](../../Src/Map/Buildings/BuildingDefinitionAcquisition.h), and [BuildingSplineSource](../../Src/Map/Buildings/BuildingSplineSource.h) acquire StarRupture facts. The collector implements [IBuildingCollector](https://github.com/LetMeInside/MiniMapLib/blob/develop/Src/MiniMapLib/Services/Map/Buildings/IBuildingCollector.h). Neutral candidate records contain owned numerical values, strings and immutable CPU owners; no Mass fragment borrow crosses that publication boundary. Geometry preparation and numerical drawing consume those records without reading game entities.

The collector performs a Building-tag Mass chunk query, copies facts during admitted game-thread access, and commits a regional result only while its source context remains current. Initial/uncovered demand requires acquisition. Accepted Mass mutations trigger acquisition after a 100 ms trailing-edge quiet period; failed attempts use a retry delay (one second by default). There is no ordinary stationary periodic refresh. Successful commits acknowledge only the mutation revision sampled for that attempt, leaving later arrivals pending.

The service is unit-agnostic. MiniMap supplies native centimetres directly: the current grid uses **12,500 units per Section** and **256 pixels per numerical Section image**. Sprite capture density is configured separately from Section image resolution. These 2D conventions do not redefine Unreal's 3D axes.

[MapTransform](../../Src/Map/MapTransform.h) projects world XY relative to the tracking origin, rotates, scales by `1 / (100 * metersPerPixel)` and translates to the screen centre. Z remains available to preparation and height-aware occlusion but is not a screen axis. `BuildingLayer` copies the current projection and screen clip into `BuildingMapGpuViewport::CanvasTransform` for each draw.

MiniMap's plugin owns the integrated Library and borrows its Building service for viewport, presentation and diagnostic integration. The Library owns service installation, gameplay-session start/stop, renderer and Terrain stream advancement, world retirement, shutdown retirement, and shared cache coordination. MiniMap supplies native binding callbacks, resolved capture metadata, collector factory, game-world identity and map dimensions. Host Mass observation, presentation closure, external ABI lease closure, texture publication and diagnostics remain between Library phases at their existing event positions. The HUD closes its GPU viewport before collector teardown. Base Core uses the overlay-last category. AlienX implements the canvas and texture contracts. The separate [BuildingMap ABI v1](../../Src/Services/Map/Buildings/BuildingMapServiceABI.h) exposes copy-out CPU Section images. MainMap consumes this ABI through MiniMap.

Matching EndPlay closes building consumers and synchronously retires gameplay capture, with incomplete retirement retried after EndPlay. Final shutdown retains owners when callback or resource retirement is incomplete. See [world transitions](../Lifecycle/Loading-and-World-Transitions.md) and [asset capture](../Engine/Rendering-and-Asset-Capture.md).

[BuildingMap architecture](https://github.com/LetMeInside/MiniMapLib/blob/develop/Docs/Architecture/Map-Service-Architecture.md) describes scheduling, Section images, GPU snapshots and sprite caching.
