# Forgotten Engine mapping and capture

- Automatically maps all five Forgotten Engine levels, including the entrance elevator, respawn room, connecting passage, and intermediate staircase landings.
- Selects the floor as you move through the interior and retains the current floor while airborne, updating the selection after landing.
- Captures native interior terrain in multiple passes where needed, then composes the coverage into each level map.

## Terrain capture and caching

- Uses sparse terrain storage to omit unoccupied image chunks. The verified five-page RGBA8 terrain payload is 17 MiB instead of 80 MiB dense, a 78.75% reduction. This is a terrain-payload measurement; GPU memory and frame rate were not measured by it.
- Generates Forgotten Engine terrain on the first gameplay load, reuses compatible terrain caches afterward, and automatically regenerates incompatible older terrain caches.

## Capture lifecycle and documentation

- Improves Terrain and Building capture retirement, including shutdown handling and cleanup of private capture worlds.
- Corrects observed shutdown hangs and stale private Terrain-world problems in the tested scenarios.
- Updates player and technical documentation for Forgotten Engine mapping, terrain capture, caching, and lifecycle behavior.
