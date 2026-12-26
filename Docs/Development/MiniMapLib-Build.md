# Independent MiniMapLib build and consumption

StarRupture MiniMap consumes a prebuilt MiniMapLib static archive. The two Visual Studio solutions remain independent: building MiniMap does not build MiniMapLib.

## Canonical archives

MiniMapLib's canonical solution provides one archive per configuration:

- `bin/x64/Debug/MiniMapLib.lib`
- `bin/x64/Release/MiniMapLib.lib`

Client Debug and Client Debug Experimental consume the Debug archive. Client Release consumes the Release archive. The generic and Server MiniMap configurations do not link MiniMapLib. There are no game-specific or Unreal-specific canonical archive variants.

`MiniMapLibRoot` identifies the MiniMapLib solution directory containing `Src/MiniMapLib.vcxproj`. Set the property in the standard Visual Studio per-user property sheet when the library checkout is not in the repository's expected relative location. `MiniMapLibArchive` can override the selected archive path. Portable Library headers use the `Src` include root; consumer compiled adapter headers use the `Adapters` include root. The shared Unreal adapter targets register adapter translation units from `Adapters/Unreal` without adding them to `MiniMapLib.vcxproj`.

## Canonical toolchain contract

The configurations that consume MiniMapLib import the central toolchain contract: MSVC v143 toolset directory `14.38.33130`, compiler/front end/backend file version `19.38.33145.0`, and librarian/linker file version `14.38.33145.0`. The contract is maintained in `MiniMapLib/Solution/Build/MiniMapLib.MsvcToolchain.props`; StarRupture does not maintain a second version list. Existing configuration-specific archive selection and optimization settings remain in force.

## Unreal adapter preparation

The canonical archive build does not require Unreal Engine sources, generated headers, UBT or UHT. MiniMapLib's reusable Unreal adapter implementations are kept in the MiniMapLib source repository and compiled into consuming Unreal modules through the shared adapter target when enabled.

StarRupture's Client integration uses those consumer-compiled adapters. Its preparation supplies the matching Unreal Engine root and generates consumer-side compatibility inputs, including the RHIGPUReadback header and UnifiedError declaration overlay. Client preflight also validates the required MassEntity generated headers. These inputs are required for the consumer adapters, not for `MiniMapLib.lib`.

The repository workflow selects its dependency revisions and prepares the Unreal consumer inputs before building the canonical library and applicable MiniMap configurations. CI dispatch and remote results remain owner-controlled.
