# MiniMap 1.4.1

- Supports StarRupture game build CL-131596. The accepted runtime used ModLoader 1.28.1 and plugin interface 78.
- Completes MiniMap's integration with reusable MiniMapLib. The library owns map-service tick orchestration and shutdown progression; MiniMap retains game-specific SDK, native, UI and host texture-publication integration.
- Preserves the external BuildingMap ABI v1 for supported consumers.
- Owner runtime verification generated and persisted all five Forgotten Engine Terrain images from cache misses on CL-131596.
