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

The [workflow](../../.github/workflows/build.yml) is the source of truth for the MiniMapLib and SDK checkout pins. For MiniMap 1.4.2, MiniMapLib is pinned to production revision `950323c43ae491c1b8210319aa32b75c403c9a95` from `LetMeInside/MiniMapLib`; the accepted development revision was `a6846019c2257c167264afbf3ea1ced9a5e5f690`, and the owner confirmed identical tracked content. The workflow prepares Unreal once, validates the host-specific MassEntity inputs, builds the pinned Release x64 library with the selected v143 toolchain, verifies the archive, runs CacheRoot Release, and builds and executes the permanent Building sprite row test in both Debug and Release before the MiniMap client build. The MiniMap client link receives the verified archive path explicitly. The Client ZIP and uploaded release assets contain plugin outputs only, not MiniMapLib source or its static archive. CI dispatch and remote results remain owner-controlled.

## Shared MSVC toolchain contract

The MiniMapLib contract is imported before `Microsoft.Cpp.Default.props` for the three configurations that consume its canonical archive: Client Debug and Client Debug Experimental use Debug; Client Release uses Release. It selects v143 toolset directory `14.38.33130`, with compiler/front end/backend version `19.38.33145.0` and librarian/linker version `14.38.33145.0`. The source of these values is `MiniMapLib/Solution/Build/MiniMapLib.MsvcToolchain.props`; the StarRupture project does not define a separate version list.

The contract checks effective selection and resolved tool file metadata before compilation and checks the actual resolved `link.exe` before each applicable final link. The user property sheet remains supported for local paths and other inputs. Since it is imported after `Microsoft.Cpp.props`, it cannot reliably select a different compiler; an incompatible effective selection fails with a diagnostic. Server Debug/Release and generic Debug/Release remain outside the contract and archive mapping. Existing optimization, SDK, generated compatibility inputs, and canonical archive paths are unchanged. Static inspection does not establish target execution order or a successful link; owner qualification remains pending.
