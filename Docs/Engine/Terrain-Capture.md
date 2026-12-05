# Native Terrain Capture

## Private world and submission

[PrivateStreamingSession](../../Src/Services/Map/Terrain/Capture/PrivateStreamingSession.cpp) owns the private world and its streaming lifecycle. It loads a separately instanced package with a scoped GamePreview preload association, retains its native owners, and uses scoped World Partition admission for that world. The admission mechanism addresses the standard GamePreview subsystem eligibility boundary observed on CL-130045. Spatial discovery and provider requirements identify the required cells. Readiness checks cover matching resident, visible, initialized levels and data layers, pending visibility and end-of-frame work. Native actor initialization and deferred renderer work are advanced before the scene is admitted for capture. [WorldPartitionEnumeration](../../Src/Services/Map/Terrain/Capture/WorldPartitionEnumeration.cpp), [WorldPartitionAdmissionHook](../../Src/Services/Map/Terrain/Capture/WorldPartitionAdmissionHook.cpp)

[TerrainImageCapture](../../Src/Services/Map/Terrain/Capture/TerrainImageCapture.cpp) submits a native orthographic view registered to the page's XY footprint. The view and its depth range allow the scene to render with native lighting. The same view supplies the color and depth readback used to isolate the desired surface. CPU processing reconstructs height and applies the pass's Z interval and any oriented XY inclusion boxes. Inclusion controls output coverage. Streaming and scene ownership follow their own readiness criteria.

## Niagara and readback

[PrivateWorldNiagara](../../Src/Services/Map/Terrain/Capture/PrivateWorldNiagara.cpp) classifies eligible resident components using native script and simulation information. The service plans approximately one second of simulation per eligible system using its authored fixed tick interval or a 60 Hz interval for variable ticking. CPU-only systems receive all planned ticks in one native AdvanceSimulation call per system. GPU-only and mixed systems advance one tick per eligible system with work remaining in each progression round. A round that advances any system submits end-of-frame work and one shared native preparation view. The service polls its ordering acknowledgement before advancing the next round. The accepted Forgotten Engine cold run recorded 60 progression rounds and 60 shared views. The round count follows the systems' tick plans. Preparation ordering and physical GPU completion are separate boundaries.

Each capture pass then submits ten warm-up views before the final view and its color/depth readback. The provider supplies the page and pass settings. The generic native capture path controls preparation submissions and warm-up. Owner verification covered the resulting scene and aggregate preparation logs. Individual emitters were outside its scope.

[TerrainImageReadback](../../Src/Services/Map/Terrain/Capture/TerrainImageReadback.cpp) retains native copy and callback state until it can hand off owned CPU pixels or discard them during retirement. [TerrainImageProcessing](../../Src/Services/Map/Terrain/Processing/TerrainImageProcessing.cpp) applies registration and isolation, converts/downsamples the image and generates occupied chunks. Earlier inclusion coverage retains ownership of its pixels, including opaque black. Later passes contribute only unclaimed pixels. The service encodes and persists the page after the final successful pass. [Terrain Service architecture](../Architecture/Terrain-Service-Architecture.md)

## Completion boundaries

| Boundary | Evidence and consequence |
| --- | --- |
| Render command execution | Render fences order work on the render thread and let the next stage observe submitted render work. |
| RHI command submission and ordering | In synchronous readback retirement the native ImmediateFlush prerequisite dispatches recorded copy and fence work before the GPU wait can depend on it. Render-thread execution alone can leave those commands pending. |
| Physical GPU completion | The synchronous path calls readback Wait with the last copy's GPU mask and then verifies IsReady. Ordinary advancement polls IsReady. Dispatching RHI commands establishes submission ordering. The GPU completion check authorizes the next readback step. |
| Render callback and callable retirement | Readback retirement requires the associated native resources and render callable ownership to drain. A status written inside a callback body alone cannot establish callable retirement. |
| Native ownership release | Capture resources retire before the streaming session completes actor/level cleanup, world release and hook retirement. UI texture receipts follow their own lifetime. |

Ordinary cancellation requests asynchronous retirement and discards unneeded pixels. Matching gameplay termination and application shutdown use the synchronous game-thread retirement path. A submitted view may require a drain-only readback. Incomplete retirement retains outstanding owners and reports failure. The accepted runtime checks covered gameplay-world exit and application shutdown during incomplete generation. [PrivateStreamingSession](../../Src/Services/Map/Terrain/Capture/PrivateStreamingSession.cpp), [Loading and World Transitions](../Lifecycle/Loading-and-World-Transitions.md)

## Forgotten Engine configuration

The Forgotten Engine provider supplies five page definitions and six ordered passes. Level 1 captures its ordinary footprint first (7468–7740 cm), followed by an entrance pass (7760–8020 cm) with its own XY inclusion geometry for the elevator, respawn room and connecting passage. Both passes for that page share the final registration. [ForgottenEngineCaptureConfiguration](../../Src/Map/Terrain/ForgottenEngineCaptureConfiguration.cpp)

Additional Unreal Engine header dependencies require prior architecture review and explicit owner approval, including dependencies introduced by moving code into a new translation unit. MiniMap builds outside UnrealBuildTool. Native entry points are admitted through the required binding chain. [Compatibility and Version Resolution](../ModLoader/Compatibility-and-Version-Resolution.md)
