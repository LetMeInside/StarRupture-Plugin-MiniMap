# Independent MiniMapLib build and consumption

MiniMap consumes a prebuilt MiniMapLib static library. The two Visual Studio solutions remain independent: building MiniMap never invokes or rebuilds the MiniMapLib project.

## Local Visual Studio builds

1. Open `MiniMapLib.sln` from the MiniMapLib solution directory and build `Debug|x64` or `Release|x64`.
2. The standalone library outputs are `x64/Debug/MiniMapLib.lib` and `x64/Release/MiniMapLib.lib`, relative to the MiniMapLib solution directory.
3. Open `MiniMap.sln` and build the corresponding client configuration. `Client Debug` and `Client Debug Experimental` consume the Debug library; `Client Release` consumes the Release library.
4. Rebuild MiniMapLib whenever its implementation changes, then rebuild MiniMap so it links the updated archive.

The four generic and server MiniMap configurations do not build or link MiniMapLib. MiniMap's source include root is the MiniMapLib `Src` directory, which keeps namespaced includes such as `<MiniMapLib/Services/Map/Buildings/IImageDestination.h>` available in all seven MiniMap configurations.

## Dependency properties

- `MiniMapLibRoot` identifies the MiniMapLib solution directory containing `Src/MiniMapLib.vcxproj`. Its local default is the sibling `C:\Modding\MiniMapLib\Solution` directory; set it when the library is checked out elsewhere.
- `MiniMapLibArchive` optionally overrides the full static library file path. Without an override, MiniMap uses `<MiniMapLibRoot>/x64/Debug/MiniMapLib.lib` for client Debug configurations and `<MiniMapLibRoot>/x64/Release/MiniMapLib.lib` for Client Release.

If the required public headers or prebuilt archive are missing, MiniMap's client preflight reports the missing path and the MiniMapLib configuration to build first.

## GitHub Actions dependency pin

The workflow is pinned to the published MiniMapLib M3B.1 commit `fab8fa2137867bba63a8715ae7dddd542755b13a` and builds its Release x64 solution before MiniMap.

The CI build and link use the same selected MSVC v143 toolset version. MiniMapLib's Release x64 archive is checked for existence and nonzero size before MiniMap consumes that exact path. The archive is not staged in MiniMap's package or uploaded as a MiniMap release asset.

## Unreal Engine preparation for native consumers

MiniMapLib owns the reusable UE 5.6.1 build preparation used by MiniMap and upcoming native library code. Its shared MSBuild properties and targets are in the pinned MiniMapLib checkout under `Build/Unreal`; the RHIGPUReadback and UnifiedError generators are under that checkout's `Tools` directory. Generated compatibility output is written to MiniMap's ignored `Src/Generated/Unreal` location to preserve its existing native includes; the UnifiedError overlay remains under `obj/.../UEHeaderOverlay`. MiniMapLib's default generated compatibility output is under its own `IntDir`.

For local builds, install or prepare the UE 5.6.1 source tree at `MiniMapUnrealEngineRoot` (MiniMap) or `MiniMapLibUnrealEngineRoot` (MiniMapLib). MiniMapLib inherits MiniMap's root when consumed by MiniMap. A suitable default is `$(ProgramW6432)\Epic Games\UE_5.6\`. The prepared tree must include the exact bounded GitDependencies files and UnrealGame Win64 Shipping UHT outputs; Python 3.12 must be available for compatibility-header generation. Local MSBuild never downloads Unreal or installs dependencies, invokes GitHub Actions, or runs UBT/UHT. Build/verify that prepared tree separately before the two independent Visual Studio builds.

CI invokes MiniMapLib's pinned `prepare-unreal` composite action once. It uses the pinned UE 5.6.1 revision, sparse checkout, exact engine validation, bounded dependency dry-run/install and one UHT call. MiniMap then checks its host-specific MassEntity generated headers. No second UHT invocation occurs. The exact current engine revision and procedure for validating another engine version are documented in the MiniMapLib README.

Unreal include roots and generated headers are supplied only to translation units that need them. MiniMap's existing per-file include order and compatibility isolation are retained; MassEntity paths and validation remain MiniMap-owned. The pinned M3B.1 checkout contains the shared preparation action and build files.

M3B.1 passes `MINIMAP_UNREAL_ENGINE_ROOT` explicitly as `MiniMapLibUnrealEngineRoot` to the independent MiniMapLib CI build; the following MiniMap build receives the same prepared root through `MiniMapUnrealEngineRoot`. The shared props derive `MiniMapLibUnrealEngineRootNormalized` with a trailing directory separator, so roots with or without a trailing backslash and roots containing spaces resolve consistently without overwriting global MSBuild properties. The composite action finds its preparation script relative to `GITHUB_ACTION_PATH`, independent of the MiniMapLib checkout directory. Local Client Debug, Client Debug Experimental and Client Release builds validate the six generated MassEntity headers through `VerifyUnrealMassGeneratedHeaders`; generic and Server configurations do not run that target, and local MSBuild does not invoke UHT.

The shared MSBuild target passes the normalized engine root to Python generators with a final `.` path component (for example, `UE_5.6\.`). This avoids a Windows quoted-argument edge case when the normalized path ends in a backslash; it resolves to the same engine directory.
