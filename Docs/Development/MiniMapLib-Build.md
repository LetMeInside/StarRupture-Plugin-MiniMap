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

The workflow keeps the existing pinned MiniMapLib checkout and builds its Release x64 solution before MiniMap. The pin must be updated to the owner's pushed MiniMapLib source revision before the next MiniMap CI verification run. The current pin remains unchanged until that source revision is committed and pushed.

The CI build and link use the same selected MSVC v143 toolset version. MiniMapLib's Release x64 archive is checked for existence and nonzero size before MiniMap consumes that exact path. The archive is not staged in MiniMap's package or uploaded as a MiniMap release asset.
