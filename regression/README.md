# Regression gate

The gate answers one question for one build on one box: did this change move a
pixel? It replays a recorded demo with `timedemo 1`, reads back every frame
that drew the world, and hashes it. Two captures of the same build must match
on 100% of frames. A perceptual diff (`--perceptual`) is the tool for comparing
across backends, because hashes only compare within one build, machine and
backend (plan.md, Phase 1).

The gate runs `ioquake3-eacp` (the default `--exe`). The SDL/GL `ioquake3`
and its renderer DLLs are no longer built, so the `vanilla` (renderergl1)
profile is gone, and GL-side captures can no longer be made. The GL references
captured before that (`*-gl`, `p5b-gl` and the like under the captures root)
stay usable for `--perceptual` comparisons; eacp-to-eacp comparisons (hashes
within one backend, `--perceptual` across D3D12/Metal/Vulkan) need no GL.

## Data

The gate runs on the **Quake III Arena demo** (`demoq3/pak0.pk3`, 46,853,694
bytes, SHA-256 `e77abad2…54b08`). It is id Software's data, licensed under the
Q3A demo EULA for **personal, non-commercial use only**. It is never committed
and never redistributed. Fetch it into a directory outside the repo:

```powershell
pwsh regression\fetch_demo_data.ps1               # -> C:\Data\q3demo\demoq3\pak0.pk3
pwsh regression\fetch_demo_data.ps1 -DataDir D:\q3demo -ForceFallback
```

The script tries the pak alone from archive.org first. If that fails, it falls
back to id's Linux demo installer (`linuxq3ademo-1.11-6.x86.gz.sh`, checked by
size and SHA-256) from the archive.org mirror of ftp.idsoftware.com or from
the Wayback Machine. It skips the installer's 5468-byte makeself header and
extracts the pak and `Help/Q3A_EULA.txt` from the gzip tarball behind it. The
pak is always verified and refused on a mismatch. `fetch_demo_data.sh` is an
POSIX twin. Its direct-pak path was run on Linux (`linux`) and macOS (studio),
and its installer fallback has not been tried.

### How the engine runs on the demo pak

- `+set com_basegame demoq3` with `fs_basepath` pointing at the data dir.
  There are no `baseq3` paks, so ioq3 starts in standalone mode. The demo-pak
  checksum check in `files.c` only applies when the 1.32 point-release paks
  are present as well.
- **The QVMs inside the demo pak are 1.11-era and unusable** (`User Interface
  is version 3, expected 6`). Every run therefore gets the build's own
  `baseq3\vm\*.qvm`, copied into `<fs_homepath>\demoq3\vm\`. A directory in
  the homepath is searched before the pak.
- When a local server runs (recording, `map`), `sv_pure 0` is required.
  Otherwise the pure-pak list makes the client reload `ui.qvm` from the pak and
  hit the version error. Demo playback does not apply the pure list, so
  captures don't need it.
- `fs_steampath`, `fs_gogpath` and `fs_microsoftstorepath` are set to empty, so
  an installed retail Quake 3 on the box cannot leak into the search path.

## Usage (Windows, interactive desktop session)

Run on `win-desktop`, not `win`. The ssh session on `win` lives in session 0,
which has no desktop.

```powershell
pwsh regression\gate.ps1 record                       # once: writes regression\demos\gate.dm_68
pwsh regression\gate.ps1 capture before               # default profile (renderergl2)
# ... change, rebuild ...
pwsh regression\gate.ps1 capture after
pwsh regression\gate.ps1 compare before after         # exit 1 if any frame moved
pwsh regression\gate.ps1 compare before after --perceptual
pwsh regression\gate.ps1 capture show --profile showcase     # gl2 + sun, SSAO, cubemaps, normal/parallax
pwsh regression\gate.ps1 capture canary --set r_lightmap 1   # extra cvars
pwsh regression\gate.ps1 capture sun --set r_forceSun 1      # sun shadows (the demo maps have no q3gl2_sun)
pwsh regression\gate.ps1 capture ps --set cg_shadows 4       # projected shadows (renderergl2's r_shadows is cg_shadows)
pwsh regression\gate.ps1 capture dof --set r_forceBlurFactor 0.3   # bokeh (baseq3 never sets a blur; a cheat cvar)
pwsh regression\gate.ps1 capture cube --set r_cubeMapping 1 --set r_arb_seamless_cube_map 1  # cubemaps (GL reference: seamless, as eacp always is)
pwsh regression\gate.ps1 capture count --set nextdemo "gfxmeminfo; quit"   # the eacp counters in capture.log
pwsh regression\gate.ps1 menu eacp                            # main menu + console
pwsh regression\gate.ps1 compare gl\menu eacp\menu --perceptual         # against a stored GL capture
pwsh regression\gate.ps1 compare gl\console eacp\console --perceptual
```

`menu` captures no demo: it boots to the main menu (a well-formed CD key is
written into the throwaway home, so q3_ui skips its CD key screen), captures 5
frames of it, opens the console and captures 5 more, each screen into a
directory of its own (`<label>\menu`, `<label>\console`). The frames are taken
after fixed numbers of command-buffer frames, so anything animated on
wall-clock time (the banner's flames, the console's scrolling background, the
cursor blink) differs between runs and between executables: compare menu
captures with `--perceptual` only. `--exe` picks any executable in the build
directory (default `ioquake3-eacp.exe`, renderergl2 linked in on eacp).

### Targeted scenes

```powershell
$off = '--set', 'r_hdr', '0', '--set', 'r_postProcess', '0'
pwsh regression\gate.ps1 scene md3-eacp --scene md3lerp @off
pwsh regression\gate.ps1 compare md3-gl md3-eacp --perceptual    # md3-gl: a stored GL capture
pwsh regression\gate.ps1 scene iqm-eacp --scene iqm --assets C:\Data\QuakeEACP-assets\mrfixit @off
```

`scene` runs `regression\scenes\NAME.cfg` (comments and blank lines dropped,
`@CAPTURE@` replaced by the capture directory) with `+exec` once the engine is
up, on a local `devmap` server, so `setviewpos`, `testgun`/`testmodel` and
`nextframe` work. The cfg toggles `r_gateCapture` around the frames it wants
(every frame while on). It sets `fixedtime 16` before the map, so every frame
of the run is 16 ms of game time and GL and eacp capture the same moment;
anything on wall-clock time still differs. `r_drawSunRays` and `r_flares` are
off unless `--set` says otherwise; there is no profile (pass `r_hdr 0
r_postProcess 0` to compare against eacp before 5d). The scenes end with
`gfxmeminfo`, which puts the eacp backend's counters in `capture.log`.

- `md3lerp`: Sarge's `upper.md3` as a test gun, halfway (backlerp 0.5) between
  frames 0 and 41.
- `iqm`: an IQM, `models/mrfixit.iqm`, the same way. `--assets DIR` copies DIR
  into the throwaway home's `demoq3`. The demo pak has no IQM or MDR; the test
  model is Mr. Fixit from the IQM SDK (https://github.com/lsalzman/iqm,
  `demo/mrfixit.iqm`, `Body.tga`, `Head.tga`; by geartrooper and Acord,
  CC-BY-NC 3.0, so it is fetched, not committed). ioq3 refuses an IQM mesh of
  1000 vertices or more and Mr. Fixit's body has 1476: split it first, into
  meshes of at most 990 vertices (rebuild the vertex arrays per mesh, remap the
  triangles, drop the adjacency). On `win` the split model is at
  `C:\Data\QuakeEACP-assets\mrfixit\models\mrfixit.iqm`, with the two TGAs at
  the root of that directory, where the IQM's materials look for them.
- `portal`: in front of q3dm7's portal (`misc_portal_surface` at 1078 -832
  -384), whose view is drawn through `R_MirrorViewBySurface`. The demo maps
  have no mirror.

Environment overrides: `QEACP_BUILD` (default `C:\Build\QuakeEACP\Release`),
`QEACP_DEMO_DATA` (`C:\Data\q3demo`), `QEACP_CAPTURES`
(`C:\Data\QuakeEACP-captures`) and `GATE_TIMEOUT` (300 s per engine run; the
engine is killed after that).

Each capture goes to `<captures>\<box>\<label>\`:

- `hashes.txt`: `frame,xxh64`
- `frameNNNNNN.png`: every 30th frame
- `capture.log`: the engine console
- `meta.txt`: profile, exe hash, demo hash, the timedemo line and the pinned
  state (captures from before the SDL build's removal carry a renderer DLL
  hash instead)

## Usage (macOS and Linux)

`gate.sh` is the POSIX twin of `gate.ps1`: the same subcommands, autoexec,
pinned state, profiles, demo and capture layout, so a capture from either
compares with either. `--exe` names the executable without `.exe` (default
`ioquake3-eacp`); on macOS the binary inside `NAME.app` is used.

```sh
regression/gate.sh capture metal1 --set r_hdr 0 --set r_postProcess 0
regression/gate.sh compare metal1 metal2                  # exit 1 if any frame moved
regression/gate.sh compare metal1 ~/caps/p5b-gl --perceptual   # a stored GL capture
regression/gate.sh menu eacp
regression/gate.sh scene iqm-metal --scene iqm --assets ~/Data/QuakeEACP-assets/mrfixit
```

`scene` is `gate.ps1 scene` (see "Targeted scenes" above): the same cfgs,
autoexec and `--assets` copy. With HDR on (the default since 5d), pass `--set
r_autoExposure 0` to scenes you compare: auto-exposure's level sampling phase
depends on how many frames the map load drew, so runs differ (plan.md, G52).

- `--perceptual` runs `python3 -I` with the standard library only (zlib), no
  Pillow or numpy. It prints the same per-frame table and summary as
  `gate.ps1`, plus the average share of differing pixels, the worst mean and
  how many frames have a max over 128, 65-128 and 1-64. 800 frames take
  about 40 s.
- `compare` takes a label under `<captures>/<box>/` or a capture directory, and
  reads Windows `hashes.txt` (CRLF) too.
- Defaults: `QEACP_BUILD` `<repo>/build/Release`, `QEACP_DEMO_DATA`
  `~/Data/q3demo`, `QEACP_CAPTURES` `~/Data/QuakeEACP-captures`, `GATE_TIMEOUT`
  300. `<box>` is `hostname -s`, lower case.
- A run refuses a homepath inside `~/.q3a`, `~/Library/Application Support`,
  `~/Documents` or `$XDG_DATA_HOME` (`~/.local/share`).
- The display is held awake with `caffeinate -w` (macOS) or `systemd-inhibit`
  (Linux) while the engine runs.
- It needs a display. On macOS a locked screen is fine (Metal keeps
  presenting). On Linux, with the desktop session locked, run a headless
  compositor and point `WAYLAND_DISPLAY` at it, **with `--no-lockscreen`**: a
  `kwin_wayland --virtual` without it locks itself, stops the frame callbacks,
  and the G10 fallback timer then steps frames that draw nothing.

  ```sh
  kwin_wayland --virtual --no-lockscreen --no-global-shortcuts --socket wayland-gate &
  WAYLAND_DISPLAY=wayland-gate regression/gate.sh capture vk1
  ```

## DDS

`regression/dds/run.sh` (macOS, Linux) checks the DDS paths of the eacp
backend: compressed DDS files (BC1/DXT1 and BC3/DXT5 here; BC1-BC7 are
supported) and files whose mip chain is short, as cubemaps (`r_cubeMapping
1`, `cubemaps/q3dm7/NNN.dds`) and as textures (`r_ext_compressed_textures 1`,
`textures/**/*.dds` before the TGA/JPG). Each case is a gate capture of the
demo with one pk3 of DDS files beside the demo pak.

```sh
DDS_PREFIX=dds-vk regression/dds/run.sh all     # export, make, capture, compare
```

- `export` renders q3dm7's 14 cubes at load and writes them with
  `exportCubemaps` (RGBA8, 128² × 6, one level) into `~/Data/QuakeEACP-dds/src`
  (`QEACP_DDS_WORK`).
- `make` runs `make_dds.py`: from those cubes, and from the demo pak's 294
  power-of-two textures (Pillow decodes them), one pk3 per variant in
  `pk3/cube` and `pk3/tex`: RGBA8 with the full chain (`rgba-full`, a rounded
  2x2 box filter), its first 3 levels (`rgba-p3`), a file naming every level
  over 3 levels of data (`rgba-trunc`), BC1 and BC3 with the full chain, BC3
  with 3 levels, BC1 with level 0 alone, and each of those blocks decoded into
  RGBA8 the way the backend decodes them (`bc1dec-*`, `bc3dec-*`). The
  encoder is a plain bounding-box one; the pk3s are id's data, never
  committed.
- `capture` captures each case (`DDS_PREFIX-cube-*`, `-tex-*`, every 10th
  frame as a PNG), and the BC ones again with `r_eacpBlockCompression 0`
  (`*-dec`: the blocks decoded on the CPU, what a device without BC formats
  gets, such as WebGPU without `texture-compression-bc`).
- `compare` checks the pairs that must be identical hash for hash (exit 1 if
  one is not) and prints the perceptual summary of those that are only close;
  the comparison files are in the work directory.

On another box, copy the work directory's `pk3` there and run `capture` and
`compare`. On Windows (`gate.ps1`), do what `run.sh`'s `cap` does: a data
directory per case holding `demoq3\pak0.pk3` (a copy) and the case's pk3,
named by `QEACP_DEMO_DATA`, and the same `--set`s. `cube-rt = cube-l0` holds
only for cubes exported by the same backend: with another backend's pk3s it
differs by a level or so (Metal with linux's: 601/800 frames, max 3, worst
mean 0.047; with its own export, identical), so run `export` and `make` on
the box for that pair.

On the Web, `regression/web/run.mjs gate` takes a case's pk3 by `--assets`
(a directory holding `zz-dds-<variant>.pk3`) and the same `--set`s;
`--withhold texture-compression-bc` gives the decode path (the page's
device made without BC formats, what `r_eacpBlockCompression 0` stands for
on the desktops).

## What is pinned

- **Every run gets a fresh, throwaway `fs_homepath`** under
  `<captures>\_work\`, deleted afterwards. It holds only the QVMs, the demo and
  an `autoexec.cfg` with the pinned state. The autoexec runs before the
  renderer starts, and it keeps the command line under ioq3's 1 KB limit.
- **A capture refuses to run** if the homepath would land in `%APPDATA%`,
  `%USERPROFILE%\AppData\Roaming` (and so `...\Quake3`) or Documents.
- The pinned state:
  - `timedemo 1`, which advances one snapshot (50 ms of game time) per frame
  - `com_maxfps 0`, `r_swapInterval 0`
  - `r_mode -1`, 640x480, windowed
  - `s_initsound 0`, `net_enabled 0`, `com_hunkmegs 256`
  - an explicit `cl_renderer`
  - `r_drawSunRays 0` and `r_flares 0` (both read back with latency; a
    `--set r_drawSunRays 1` comes after the pin and turns the sun rays on: their
    query is read one frame late on GL and eacp alike, so a timedemo capture is
    still repeatable)
  - `con_notifytime 0`, because console notify lines expire on wall-clock time
  - `cg_lagometer 0`
  - `in_mouse 0`
  - `nextdemo quit`
- Each run is a cold process start, so auto-exposure history begins the same
  way every time.
- The display is held awake with `SetThreadExecutionState` for the run
  (`caffeinate`/`systemd-inhibit` in `gate.sh`).
- Hashes compare within one build, box and backend. Perceptual comparisons
  are also best kept within one CPU architecture: around frames 356-366 the
  bots' animation differs between arm64 and x86_64 captures whatever the
  renderer (plan.md, G51).

Changing the pinned state, the QVMs or the demo changes every hash. Recapture
both sides of a comparison after any of them change.

## The capture hook

The cvars are `r_gateCapture <dir>` and `r_gateCaptureEvery <n>` (default 30,
0 = no PNGs), in `code/renderercommon/tr_gate.c`. Both renderers call it from
`RB_SwapBuffers`, after the final image is in the default framebuffer and
before the swap.

- It reads the backbuffer through the renderer's `RB_ReadPixels` as packed RGB,
  before the hardware gamma ramp.
- It hashes the bytes with **XXH64** (seed 0, a small built-in implementation
  checked against the reference test vectors) and appends `frame,hash` to
  `hashes.txt`.
- It writes uncompressed PNGs with no zlib dependency.
- Only frames that rendered the 3D world are counted (`RE_RenderScene` without
  `RDF_NOWORLDMODEL`). Menus, the console and loading screens run on wall-clock
  time. `r_gateCaptureAll 1` (also protected) counts every frame instead, which
  is what `gate.ps1 menu` sets around the frames it wants.
- With the cvar empty, the cost is one flag store per scene and one string test
  per frame.
- The cvars are `CVAR_PROTECTED`, so VMs and servers cannot point them
  anywhere.

## The demo

`demos/gate.dm_68` is our own recording, made with `record.cfg` and protocol
68. It is about 40 s on q3dm7, which has lava, fog, a portal surface, sky,
flames and jump pads. Four bots play free-for-all while the recording client
spectates and follows each bot in turn. Replayed, it is 800 world frames.
