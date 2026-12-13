# Building QuakeEACP

QuakeEACP is ioquake3 plus a second client, `ioquake3-eacp`, built on
[eacp](https://github.com/eyalamirmusic/eacp) (window, loop, input, GPU) and
[MakeASound](https://github.com/eyalamirmusic/MakeASound) (audio devices). Both
come in through [CPM](https://github.com/cpm-cmake/CPM.cmake) as subprojects of
ioq3. Always configure from this directory (ioq3 is the top-level project).

Requirements: CMake 3.31 or newer, a C99 and C++20 compiler, 64-bit target for
the eacp client.

## Client selection

`-DQEACP_PLATFORM=SDL|EACP|BOTH` (default `BOTH`):

- `SDL` builds the stock `ioquake3` (SDL2 + OpenGL) and not `ioquake3-eacp`.
- `EACP` builds `ioquake3-eacp` and not `ioquake3`.
- `BOTH` builds the two side by side.

`ioq3ded`, the renderers and the game modules are built in every mode.
Emscripten and 32-bit targets fall back to `SDL`.

## Sound

`-DQEACP_SOUND=MakeASound|SDL` (default `MakeASound`) picks the device layer
under `ioquake3`'s software mixer: `code/eacp/snd_makeasound.cpp` on
MakeASound, or the stock `code/sdl/sdl_snd.c`. With `MakeASound`, eacp and
MakeASound are fetched even for `QEACP_PLATFORM=SDL`; with `SDL` and
`QEACP_PLATFORM=SDL` neither is. `ioquake3-eacp` always uses MakeASound, and
`ioq3ded` never links it. Emscripten and 32-bit targets use `SDL`.

`USE_OPENAL` is `OFF` by default (`-DUSE_OPENAL=ON` brings OpenAL back).

The MakeASound backend's cvars: `s_masDevSamps` (block size asked of the
device, 0 = 512), `s_masMixSamps` (mixer ring size in mono samples, 0 = sized
as `sdl_snd.c` does) and `s_masCapture` (VoIP capture, default 1).

## Local eacp / MakeASound checkouts

By default eacp and MakeASound are fetched from GitHub (`develop`) into
`<build>/_deps`. To build against local checkouts instead:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCPM_eacp_SOURCE=/path/to/eacp \
    -DCPM_MakeASound_SOURCE=/path/to/MakeASound
```

`-DEACP_GIT_TAG=<ref>` and `-DMAKEASOUND_GIT_TAG=<ref>` pick what is fetched
when no local source is given. Setting `CPM_SOURCE_CACHE` (environment or cache
variable) shares one download between build trees.

## Windows (MSVC)

Run CMake from an x64 developer environment. From PowerShell, put the commands
in a `.bat` so `vcvars64.bat` applies:

```bat
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cmake -S C:\Code\QuakeEACP -B C:\Build\QuakeEACP -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build C:\Build\QuakeEACP
```

The Visual Studio generator works too (`-G "Visual Studio 18 2026"`, then
`cmake --build <dir> --config Release`). Everything is built against the
`/MD` (`/MDd` in Debug) runtime.

## macOS

A local build is native-architecture only. Pass
`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` for a universal build (CI does
this by default).
