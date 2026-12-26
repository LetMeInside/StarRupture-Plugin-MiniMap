# MiniMap cache lifecycle

The plugin supplies the executable path and the cache root under its module directory (`MiniMap/Cache`). MiniMapLib derives its Terrain and Buildings cache subtrees and performs invalidation and exit clearing through Library-owned orchestration. The consumer retains only startup policy and quiescence responsibility. [plugin.cpp](../../Src/plugin.cpp) · [CacheRoot compatibility and metadata](https://github.com/LetMeInside/MiniMapLib/blob/develop/Docs/Architecture/CacheRoot-Architecture.md)

## Gameplay and application lifecycle

The General ClearCache setting defaults to false. When enabled it requests startup invalidation and one exit clear after quiescence. Ordinary gameplay termination retires session resources, keeps the service owners available for later sessions and leaves application-wide clearing to startup or shutdown. [Configuration](../../Src/Config/Config.cpp)

Engine notification and final plugin shutdown share a coordinator. It closes gameplay admission, drains gameplay callbacks and requires the appropriate native game thread. Building closes external and HUD consumers, stops its session, and retires its capture renderer. Terrain retires private streaming and capture, joins processing and closes its cache I/O. Both owner acknowledgements and renderer callback drainage are required before the coordinator records quiescence and requests exit clearing.

Incomplete retirement preserves the owners and leaves the attempt available for a later shutdown entry. After one actual clear attempt, CacheRoot retains the result, including failure, for that plugin lifetime. Subsequent shutdown entry can reuse the recorded quiescence acknowledgement.

Callback-body drainage and the return of a host deregistration request are separate evidence. Neither provides a host guarantee that registry entries were physically removed or that a DLL can safely unload. The engine shutdown notification precedes engine teardown in the inspected host path. A later renderer tick or final plugin shutdown during process termination is not guaranteed. The host's void shutdown callback gives the plugin no unload veto. [Loading and World Transitions](../Lifecycle/Loading-and-World-Transitions.md)
