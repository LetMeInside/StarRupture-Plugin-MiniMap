# Independent MiniMapLib build and consumption

MiniMap consumes a prebuilt MiniMapLib static library. The two Visual Studio solutions remain independent: building MiniMap never invokes or rebuilds the MiniMapLib project.

## Local Visual Studio builds

1. Open `MiniMapLib.sln` from the MiniMapLib solution directory and build `Debug|x64` or `Release|x64`.
2. The standalone library outputs are `bin/x64/Debug/MiniMapLib.lib` and `bin/x64/Release/MiniMapLib.lib`, relative to the MiniMapLib solution directory.
3. Open `MiniMap.sln` and build the corresponding client configuration. `Client Debug` and `Client Debug Experimental` consume the Debug library; `Client Release` consumes the Release library.
4. Rebuild MiniMapLib whenever its implementation changes, then rebuild MiniMap so it links the updated archive.

The four generic and server MiniMap configurations do not build or link MiniMapLib. MiniMap's source include root is the MiniMapLib `Src` directory, which keeps namespaced includes such as `<MiniMapLib/Services/Map/Buildings/IImageDestination.h>` available in all seven MiniMap configurations.

## Dependency properties

- `MiniMapLibRoot` identifies the MiniMapLib solution directory containing `Src/MiniMapLib.vcxproj`. Its local default is the sibling `C:\Modding\MiniMapLib\Solution` directory; set it when the library is checked out elsewhere.
- `MiniMapLibArchive` optionally overrides the full static library file path. Without an override, MiniMap uses `<MiniMapLibRoot>/bin/x64/Debug/MiniMapLib.lib` for client Debug configurations and `<MiniMapLibRoot>/bin/x64/Release/MiniMapLib.lib` for Client Release.

If the required public headers or prebuilt archive are missing, MiniMap's client preflight reports the missing path and the MiniMapLib configuration to build first.

## Unreal preparation and CI

Follow the [MiniMapLib source build guide](https://github.com/LetMeInside/MiniMapLib/blob/develop/Docs/Build.md) for shared UE 5.6.1 inputs. MiniMap passes `MiniMapUnrealEngineRoot` to the shared build preparation. Its generated RHIGPUReadback header stays in `Src/Generated/Unreal` and its UnifiedError overlay lives beneath MiniMap's `IntDir`. Client preflight validates the six MassEntity generated headers. Generic and Server configurations skip the MassEntity check.

The [workflow](../../.github/workflows/build.yml) is the source of truth for the MiniMapLib and SDK checkout pins. At this M5E.2 review point, its MiniMapLib ref is the accepted baseline `c873a4842a5aa51e6a618f98b1ec7b14d44b4910`; it will require a successor pin update to the actual consolidated M5E.2 library commit after the owner pushes that commit. No future commit SHA is reserved or guessed here. The workflow prepares Unreal once, validates the host-specific MassEntity inputs, builds the pinned Release x64 library with the selected v143 toolchain, verifies the archive, runs CacheRoot Release, and builds and executes the permanent Building sprite row test in both Debug and Release before the MiniMap client build. The MiniMap client link receives the verified archive path explicitly. MiniMap's published artifacts contain the plugin outputs. CI dispatch and remote results remain owner-controlled.
