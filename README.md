# r audio player

## what it is

r audio player is a portable, lightweight audio player, made mainly for windows, built with c++(20) using qt 6, taglib, zlib, miniaudio, and ffmpeg

a windows release build and its source code of the latest version are always available

it is currently in early development, and as such many features are missing, incomplete, or bugged, and the source code may go through sudden refactors

## what you need to build

- visual studio 2022 or newer on windows, or a c++20 toolchain on macos & linux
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

portable build without lyric-sync ml tools:

```powershell
.\scripts\build-windows.ps1 -nolyricsyncml -package
```

portable, including test executable & `Qt6Test.dll`:

```powershell
.\scripts\build-windows.ps1 -package -includetests
```

(normal packages exclude both test files, you can mix any combination of these arguments)

### macos

do your macos's equivalent of the linux setup below

```bash
./scripts/build-macos.sh --install-deps
./scripts/build-macos.sh
```

### linux

install qt 6, cmake, a compiler, pkg-config-ish basics, git, and vcpkg if you're using the bundled flow

```bash
./scripts/build-linux.sh --install-deps
./scripts/build-linux.sh
```

### tests

tests cover settings, backgrounds, release notes, low-end parsing, media helpers, dsp processing & controls, skin generation, indexed library search, remote deduplication, exact scrolling, and embedded, fallback, multilingual, caching, progress & cancellation paths in lyric synchronization

```bash
ctest --test-dir build/windows-ninja-vcpkg -C Release --output-on-failure
```

### skins

skins are json files in `skins/`

you can add extra skin folders in the settings; stock skins live next to the app, custom skins can live in your app data folder (or any folder you add in the settings)

### playlists

playlists are saved as `.m3u8` files in the app data folder; the playlist tab can make one from the current queue or current track, load it, queue it, play the first item, or delete it

## license

licensed under the bsd 3-clause license; see `LICENSE`
