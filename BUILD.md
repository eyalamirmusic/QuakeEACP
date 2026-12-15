# Building QuakeEACP

QuakeEACP is ioquake3 on a client of its own, `ioquake3-eacp`, built on
[eacp](https://github.com/eyalamirmusic/eacp) (window, loop, input, GPU) and
[MakeASound](https://github.com/eyalamirmusic/MakeASound) (audio devices). Both
come in through [CPM](https://github.com/cpm-cmake/CPM.cmake) as subprojects of
ioq3. Always configure from this directory (ioq3 is the top-level project).

Requirements: CMake 3.31 or newer, a C99 and C++20 compiler. No SDL, OpenGL
or OpenAL is needed, and none is in the tree.

Supported targets: Windows x64 (MSVC), macOS arm64 (and x86_64 in a universal
build), Linux x86_64 and aarch64, and the Web (Emscripten, wasm32, WebGPU; see
[The Web](#the-web)). 32-bit targets other than wasm32 stop at configure.
MinGW, the BSDs
and the other OSes upstream ioquake3 builds on are not supported. The QVM JIT
is x86_64 only; arm64 runs the QVM interpreter.

## Targets

- `ioquake3-eacp` (`BUILD_CLIENT`, default `ON`): the client, with renderergl2
  on eacp (D3D12, Metal, Vulkan, WebGPU) linked in. `-DQEACP_RENDERER=NULL` links the
  null renderer instead.
- `ioq3ded` (`BUILD_SERVER`, default `ON`): the dedicated server.
- The game modules: native libraries (`BUILD_GAME_LIBRARIES`) and QVMs
  (`BUILD_GAME_QVMS`).

The stock SDL2/OpenGL client `ioquake3`, its GL renderers and the OpenAL
backend are gone from the tree.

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
`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` for a universal build (the
default when the `CI` environment variable is set).

## The Web

`ioquake3-eacp` runs in the browser on eacp's WebGPU host (Emscripten,
wasm32, the engine on the page's thread), in Chrome/Edge and desktop Safari
26+. It is live at
https://eyalamirmusic.github.io/QuakeEACP/, deployed by
`.github/workflows/pages.yml` on every push to `main`. Configure with
`emcmake` (CI uses Emscripten 7.0.0); Ninja and a host C compiler are also
needed, since the QVM tools (`q3lcc`, `q3asm`) are built natively:

```sh
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
```

The site is laid out in `build-web/site` (`cmake/eacp_web.cmake`): the page
(`code/eacp/web/index.html`), its scripts and `ioquake3-eacp.js`/`.wasm`, with
the QVMs embedded in the wasm, and `coi-serviceworker.js`. Every path in it is
relative. No game data is in it: the page fetches the Quake 3 demo from
archive.org in the player's browser, or takes the player's own `pak*.pk3`
files.

`QEACP_WEB_THREADS` (default `ON`) makes the client an eacp `THREADS`
executable (`-pthread`, shared wasm memory, `-sAUDIO_WORKLET`,
`-sWASM_WORKERS`, everything compiled with `-matomics -mbulk-memory`), and
MakeASound then plays the mixer's ring from an AudioWorklet on the browser's
audio thread, as a desktop device does, with miniaudio's ScriptProcessor as its
run-time fallback. The engine itself still runs on the page's thread and starts
no thread (`EACP_WEB_PTHREAD_POOL_SIZE` is 0). Shared memory needs the page
cross-origin isolated:

```
Cross-Origin-Opener-Policy: same-origin
Cross-Origin-Embedder-Policy: require-corp
```

A host that can send them should. One that cannot (GitHub Pages) is covered by
`coi-serviceworker.js`, first in the page's `<head>`: on the first visit it
installs itself as a service worker that adds the headers to every response
and reloads the page once. A browser with no service worker for the page (not
a secure context, some private windows) or a hard reload (which bypasses the
worker) gets a message instead of the game. `-DQEACP_WEB_THREADS=OFF` is the
one-thread build (miniaudio's ScriptProcessor on the page's thread), which any
static host serves with no headers; its `coi-serviceworker.js` only removes a
worker a threads build left.

The Web build has no dedicated server, no native game libraries, no
networking, VoIP, Mumble or HTTP downloads
(`cmake/platforms/emscripten.cmake`). Its checks (smoke, the regression gate's
capture, scenes) are `regression/web/run.mjs`, run by hand in headless Chrome
with Node 22 or later (usage in its header comment), which serves the site
cross-origin isolated; CI only builds and deploys.
