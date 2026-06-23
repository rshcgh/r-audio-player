# r audio player

## what it is

r audio player is a portable, lightweight audio player, made mainly for windows, built with c++ using qt 6.10.1, taglib, zlib, miniaudio, and ffmpeg

a windows release build and its source code of the latest version are always available

it is currently in early development, and as such many features are missing, incomplete, or bugged, and the source code may go through sudden refactors

## what you need

- visual studio 2022 on windows or a c++ toolchain on linux
- qt 6 (from the [qt] installer)
- cmake
- vcpkg
- git

### windows

from the repo folder

```powershell
.\scripts\setup-qt-windows.ps1 -qtroot c:\qt\your_qt_ver\msvc2022_64 -persist
```

(open a new terminal after)

first build or whenever deps are missing:

```powershell
.\scripts\build-windows.ps1 -installdeps
```

normal build:

```powershell
.\scripts\build-windows.ps1
```

portable (folder) build:

```powershell
.\scripts\build-windows.ps1 -package
```

### linux

install qt 6, cmake, a compiler, pkg-config-ish basics, git, and vcpkg if you're using the bundled flow

```bash
./scripts/build-linux.sh --install-deps
./scripts/build-linux.sh
```

#### skins

skins are json files in `skins/`

you can add extra skin folders in the settings; stock skins live next to the app, custom skins can live in your app data folder (or any folder you add in the settings)

#### playlists

playlists are saved as `.m3u8` files in the app data folder; the playlist tab can make one from the current queue or current track, load it, queue it, play the first item, or delete it

## license

do whatever

see `license`
