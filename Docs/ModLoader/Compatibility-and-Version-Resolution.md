# Compatibility and Version Resolution

## Requirements and evidence

MiniMap requires **StarRupture ModLoader 1.25.0 or newer**, providing **plugin interface 78 or newer**. It cannot load with an older plugin interface. The canonical upstream repositories are [StarRupture-ModLoader](https://github.com/StarRupture-ModLoader/StarRupture-ModLoader) and [StarRupture-Plugin-SDK](https://github.com/StarRupture-ModLoader/StarRupture-Plugin-SDK).

## MiniMap 1.4.2 release qualification

The installed production Client and Server SDK `build_cl.txt` files both report **131596**. MiniMap's production Client SDK selection remains derived from the normal SDK root; the generated version map identifies CL-131596, and the SDK's `PluginGameBuild.props` supplies the compiled `PLUGIN_GAME_BUILT_CL` from the selected Client SDK marker. MiniMap still declares interface 78, and BuildingMap external ABI remains v1. The owner reports successful production builds and runtime acceptance on game CL-131596 with ModLoader 1.28.1; that tested loader version is distinct from MiniMap's declared minimum of 1.25.0 / interface 78. The actual CI release binary remains subject to a non-publishing CI build and artifact review. This qualification does not claim support for every game build or ModLoader version.

The current client renderer calls `DL_AddTexturedTriangles`, introduced in **ModLoader 1.25.0 / plugin interface 78**. The updated SDK hides this required member when `PLUGIN_NEEDS_INTERFACE` is below 78. Focused source inspection found no MiniMap ModLoader API use above interface 78, so 78 is the minimum supported requirement. [MiniMap.props](../../Src/MiniMap.props) sets `PLUGIN_NEEDS_INTERFACE=78` for all configurations and translation units; [Bootstrap](../../Src/Adapters/AlienX/Bootstrap.cpp) declares `PLUGIN_DECLARED_INTERFACE`. The [viewport adapter](../../Src/Adapters/AlienX/Viewport.cpp) requires the callback; rejected submissions fail that draw rather than selecting a fallback renderer. Interface 70 is historical texture-API context, not the current MiniMap requirement.

The SDK's `PLUGIN_INTERFACE_VERSION` is its current interface value (83 in the inspected local SDK), not MiniMap's required minimum. Its `PLUGIN_INTERFACE_VERSION_MAX` is the highest interface level supported by that SDK. Update manifests use `interface_version_min` for the plugin build's declared requirement (78 here) and `interface_version_max` for the highest level this build supports (83 here). ModLoader admits manifest ranges that overlap the loader's supported interface range; a loader below the plugin minimum cannot load the plugin.

### Workflow manifest generation

[The MiniMap build workflow](../../.github/workflows/build.yml) checks out the SDK from the canonical `StarRupture-ModLoader/StarRupture-Plugin-SDK` repository. It reads `PLUGIN_NEEDS_INTERFACE` from the single definition in `Src/MiniMap.props`; that project property remains the source of truth for MiniMap's minimum. Missing, duplicate, malformed, or SDK-out-of-range requirements fail the workflow. The maximum continues to come from the checked-out SDK's `PLUGIN_INTERFACE_VERSION_MAX`.

This follows the manifest semantics in the SDK's [plugin-release.yml](https://github.com/StarRupture-ModLoader/StarRupture-Plugin-SDK/blob/main/.github/workflows/plugin-release.yml): `interface_version_min` is the variant's declared need, while `interface_version_max` is the highest interface level supported by the SDK/build. The loader uses the manifest's supported interval when deciding whether it can update/install the plugin. With the inspected SDK, MiniMap advertises `interface_version_min = 78` and `interface_version_max = 83`. The existing MiniMap workflow retains its custom manifest validation, release conditions, build configuration, and artifact generation.

The original Game SDK targets **CL-127004**. StarRupture **Update 3 is CL-130045**. A compiled SDK type and the corresponding runtime reflected type can have different field offsets or sizes. Build-specific RVAs, offsets and PDB observations in the engine references remain historical evidence for their identified executable.

This document describes source-level compatibility handling. It does not certify every game/loader combination or report a new runtime test.

## Resolution and admission

[Bootstrap](../../Src/Adapters/AlienX/Bootstrap.cpp) declares `PLUGIN_MAP_MIGRATED` for the client and resolves required native functions and reflected contracts through ModLoader's version-map mechanism. [The generated map](../../Src/Adapters/AlienX/version_map.generated.h) is an empty plugin map identifying the selected Client Game-SDK CL. [MiniMap.props](../../Src/MiniMap.props) initializes the SDK include directories before importing the SDK's build properties, which prefer that directory's `build_cl.txt` over fallback build properties.

Required native dependencies follow one chain:

```text
Native/Fingerprints.cpp -> MiniMapFingerprints::ResolvedAddresses
  -> NativeApi::Initialize -> typed NativeApi interfaces -> consumers
```

Bootstrap resolves consumed reflected fields and class/element extents, checks their required sizes, bounds, alignment and bit masks as applicable, then publishes validated access contracts. [RuntimeFieldAccess.h](../../Src/Map/RuntimeFieldAccess.h) provides typed field, bitfield and runtime-stride access without exposing loader mapping types to map acquisition.

Resolution allows supported fields to move; it does not relax every native ABI requirement. Fixed query storage, required native layouts and other explicitly checked contracts still gate admission. Missing functions, rejected fields or incompatible extents cause initialization/admission failure. A successful pattern match alone is not proof that a native call's full ABI is compatible.

Terrain capture and Building capture use typed NativeApi interfaces, including the required native RHI flush binding used before synchronous GPU readback waits. Capture readiness, RHI ordering and GPU completion have distinct checks. [Terrain Capture](../Engine/Terrain-Capture.md)

MiniMap builds outside UnrealBuildTool. Introducing any additional Unreal Engine header dependency requires prior architecture review and explicit owner approval, including added includes in existing translation units and dependencies introduced by moving code into a new translation unit.

## Updating the Client SDK and generated map

MiniMap tracks the latest upstream [StarRupture Plugin SDK](https://github.com/StarRupture-ModLoader/StarRupture-Plugin-SDK), its current Game-SDK submodule, and the latest default-branch `msantoro12/starrupture-ci` generator. None is pinned by this version-map procedure. After updating the SDK checkout and its submodule, regenerate from `Tools` using PowerShell 7 and Node.js:

```powershell
Unblock-File .\Update-VersionMap.ps1
.\Update-VersionMap.ps1 -PluginSDKRoot 'C:\Modding\StarRupture\StarRupture-Plugin-SDK'
```

Pass the actual Plugin SDK checkout used for compilation. For `Client Debug Experimental`, pass its separately configured SDK checkout instead. The helper reads `StarRupture SDK/Client/build_cl.txt`, requires a positive 32-bit decimal CL, downloads the latest generator with its supporting modules, and runs its `init --flavour plugin --built-cl <CL>` and format-only `check` commands. It independently checks the identity, plugin format, and empty collections before atomically replacing the header. Identical content is not rewritten; generation or validation failure preserves the existing header. Temporary files default to MiniMap's `Research` directory and are removed after the run. `-WorkDirectory` can select another temporary directory on the destination's volume. HTTPS access to GitHub is required. The helper logs the selected path, CL, available SDK revisions, generator revision, and whether the header changed.

The plugin-specific map intentionally carries no historical build rows or function/field candidates into a newly compiled binary. The eight former CL-127004 function candidates duplicated patterns still supplied by `Native/Fingerprints.cpp`. With no generated entry, `PluginVersionMap::Attach` leaves each request's pattern and transforms unchanged. Requests continue through ModLoader's central map and its existing pattern-resolution rules. A binding absent map row can still refuse a request, and required scans remain mandatory. Empty-map format validation does not certify scan coverage; the generator's `check --keys` coverage mode requires mapping rows and is not used for this empty map.

GitHub Actions runs the same helper after checking out the latest Plugin SDK and its referenced Game-SDK submodule, before Client Release compilation. It provides Node.js, passes the workflow's SDK path explicitly, and fails the job if regeneration fails. Each run resolves and logs the latest generator revision before downloading that revision as one coherent snapshot; the revision is not a configured pin. Existing packaging and publication stages follow unchanged.

Regeneration removes the generated-header identity mismatch without requiring a central ModLoader mapping update merely to compile or publish MiniMap. It does not prove runtime compatibility with a new game build: supplied patterns, native call ABIs, mandatory fields, SDK layouts, and loader admission requirements still need verification. Central mappings remain available to maintain compatibility of already published MiniMap binaries between game updates and later MiniMap releases.

## Foundables GameState contract

[Foundables](../../Src/Map/Foundables/Foundables.cpp) uses the resolved `UWorld::GameState` and `ACrGameStateBase::AbandonBaseInfoReplicator` offsets. Bootstrap supplies the resolved `ACrGameStateBase` class extent and verifies that the replicator member fits inside it.

Foundables resolves `/Script/Chimera.CrGameStateBase` using that runtime extent and checks its native class metadata against the resolved size. It also verifies that a live GameState's class has sufficient extent before accessing the replicator. This replaces the earlier assumption that the reflected base class must have the compiled SDK's exact size. Other actor, world and field checks remain in place; this is a bounded correction, not a general exemption from validation.

The replicated story arrays also use resolved element contracts. A validation failure is unavailable data, not evidence that an Abandoned Base has no remaining story items.

## Reporting compatibility problems

Include the game CL, ModLoader version, MiniMap version, session type, and relevant initialization or contract-failure log entries. Keep native-resolution failure, unavailable live data, and rendering/submission failure distinct. Historical timing and capture results in these references do not establish Update 3 runtime behavior.
