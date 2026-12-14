# Building QuakeEACP

QuakeEACP is ioquake3 on a client of its own, `ioquake3-eacp`, built on
[eacp](https://github.com/eyalamirmusic/eacp) (window, loop, input, GPU) and
[MakeASound](https://github.com/eyalamirmusic/MakeASound) (audio devices). Both
come in through [CPM](https://github.com/cpm-cmake/CPM.cmake) as subprojects of
ioq3. Always configure from this directory (ioq3 is the top-level project).

Requirements: CMake 3.31 or newer, a C99 and C++20 compiler. No SDL, OpenGL
or OpenAL is needed, and none is in the tree.

Supported targets: Windows x64 (MSVC), macOS arm64 (and x86_64 in a universal
build), Linux x86_64 and aarch64. 32-bit targets stop at configure; Emscripten
(wasm32) is the one exception kept for the pending Web build. MinGW, the BSDs
and the other OSes upstream ioquake3 builds on are not supported. The QVM JIT
is x86_64 only; arm64 runs the QVM interpreter.

## Targets

- `ioquake3-eacp` (`BUILD_CLIENT`, default `ON`): the client, with renderergl2
  on eacp (D3D12, Metal, Vulkan) linked in. `-DQEACP_RENDERER=NULL` links the
  null renderer instead.
- `ioq3ded` (`BUILD_SERVER`, default `ON`): the dedicated server.
- The game modules: native libraries (`BUILD_GAME_LIBRARIES`) and QVMs
  (`BUILD_GAME_QVMS`).

The stock SDL2/OpenGL client `ioquake3`, its GL renderers and the OpenAL
backend are gone from the tree. Emscripten stops at configure: the Web build
on eacp's WebGPU host is pending.

## Sound

`ioquake3-eacp`'s software mixer plays through MakeASound
(`code/eacp/snd_makeasound.cpp`); `ioq3ded` never links it. There is no OpenAL.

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
