# Porting ioquake3 to eacp

Moving ioquake3 (fork `eyalamirmusic/QuakeEACP`, upstream `ioquake/ioq3`, mapped at
`52088b9e`) off SDL2 + OpenGL + OpenAL and onto
[eacp](https://github.com/eyalamirmusic/eacp) (window, app loop, input, threads,
GPU) and [MakeASound](https://github.com/eyalamirmusic/MakeASound) (audio device
I/O). The template is the dhewm3 port: `git -C ~/Code/dhewm3 show 1b8e61d^:plan.md`.

**Goal.** The one goal is that the eacp build (`ioquake3-eacp`) builds, runs and
plays correctly (renders, sound, input) on Linux, macOS, Windows and the Web.
Everything else is a non-goal (below). The SDL/GL `ioquake3` exe is no longer
built (Phase 6, "SDL build removed").

**Status (December 2026).** Phases 0–4
and 5a–5f are done: the CMake build with eacp and MakeASound (0), the regression
gate (1), the renderer seam under renderergl2 (2), the software mixer on MakeASound
(3), `ioquake3-eacp` on the eacp host (4), and renderergl2 on an eacp RHI: frame,
2D, menu and console (5a), the world with fogpass and dlights (5b), GPU MD3/IQM
animation, flares through occlusion queries, `ForwardDlight` and portals (5c), the
HDR pipeline with MSAA, auto-exposure, the tonemap and GPU mips (5d), and sun
shadows: cascades with depth clamp, the shadow mask and lightall's sun (5e), SSAO,
the depth blurs, pshadows, sun rays, bokeh, greyscale, cubemaps and `r_dlightMode
2` (5f). All of it is verified on Windows (D3D12), macOS (Metal, on `macbook`) and
Linux (Vulkan), with `regression/gate.ps1` and its POSIX twin `regression/gate.sh`
(Phase 5, "Integration of 5c/5d (cross-platform)", "Acceptance (5e)" and
"Integration of 5f-A/5f-B (cross-platform)"). Early Phase 7: the
null renderer and `ioq3ded` build and run on Linux and macOS, which have the G10
fallback timer. 5f-A and 5f-B were built on `phase5f-a` and `phase5f-b`, merged
on `phase5f-int` and fast-forwarded into `main` (`main` = `phase5f-int` =
`origin/main` at `6f3a3440`; see "Integration of 5f-A/5f-B (cross-platform)").
eacp was pinned to `43de65c4` (`cmake/Eacp.cmake`) through 5e and 5f, neither
of which needed an eacp change; `eacp-bump` moves it to `639255d5`. The SDL build is removed from CMake and CI (`remove-sdl-build`,
Phase 6): only `ioquake3-eacp`, `ioq3ded` and the game modules are built. The
Web builds and plays in Chrome on WebGPU (`web-port`, Phase 7's "As built: the
Web"); CI is one lane, the Web build deployed to GitHub Pages
(`.github/workflows/pages.yml`). `remove-sdl-build` and `web-port` are merged:
`main` was fast-forwarded to `web-port` (`fbfaf40f`) and pushed. **Pages is
live** at https://eyalamirmusic.github.io/QuakeEACP/ (the first run built in
3m15s and deployed in 9s; Phase 7's "Live site"). Every advanced graphics
feature was checked on D3D12, Metal and Vulkan (Phase 5's "Graphics feature
check (December 2026)"), and the code audited against EDSL, eacp and MakeASound
patterns (Phase 6's "EDSL/eacp/MakeASound audit"). The fixes it called for
(remaining work step 4) are done on `fix-small`, `fix-cubemaps`, `fix-parallax`
and `fix-d3d12-904`, merged on `fix-int` (Phase 5's "Graphics fixes (December
2026)"), and `main` includes `fix-int` (`main` = `origin/main` = `83deb1c4`,
pushed). Step 4's leftovers were then worked on `fix-d3d12-820`, `web-checks`
and `fix-dds`, merged on `int-1214` (Phase 5's "Step 4 leftovers (int-1214,
December 2026)"), and eacp bumped to `639255d5` on `eacp-bump` (off
`int-1214`), which takes eacp's own fixes for #820 and #904 and drops this
repo's workarounds; verified on all three boxes and the Web. Neither is on
`main` yet.

**Remaining work, in order:**

1. **Hand checks on the desktops** (someone at each box; fix what fails):
   keyboard, mouse and gamepad on macOS and Linux, and a gamepad on Windows (Phase
   4's acceptance lists it, no result is recorded); macOS modifier keys (G8, polled
   in `code/eacp/Input.cpp` `syncModifiers`, never pressed by hand); a lone Alt or
   F10 on Windows (G19); Linux on X11 and in an unlocked KDE session (only a
   headless Wayland KWin ran); a macOS `.app` started from Finder or `open` with no
   `+set fs_basepath` (`Sys_StripAppBundle`); a real minimise or occlusion on macOS
   (G10's fallback timer, only run with a test build); macOS real full screen
   with `r_fullscreen 1` at start and toggled (eacp's `setFullScreen` is async
   there, Phase 5's "Step 4 leftovers", eacp bump).
2. **CI (the user's scope, December 2026): one lane only**,
   `.github/workflows/pages.yml`: on a push to `main` (or by hand) it builds the
   Web Release on ubuntu-latest (emsdk 7.0.0) and deploys `build-web/site` to
   GitHub Pages. No tests in CI. The desktop CI jobs (`build.yml`, deleted) and
   the gate on Linux under lavapipe are **non-goals for now**; the gate stays a
   by-hand check on the three boxes. **Live** since `fbfaf40f`.
3. **The Web** (Phase 7): **done and live** (Phase 7's "As built: the Web" and
   "Live site"). Left: Safari 26+ (the page handles its quirks, never run:
   Safari's remote automation is off on studio, see there), the player's own
   paks and the Escape/pointer-lock flow by hand (headless Chrome has no pointer
   lock), and the sun rays' small brightness difference against Metal (worst
   mean 2.5/255, see there). The archive.org fetch from the github.io origin is
   verified.
4. **Graphics fixes** (from the feature check, Phase 5's "Graphics feature check
   (December 2026)"): **done** on `fix-int`, as built in Phase 5's "Graphics
   fixes (December 2026)":
   1. **D3D12 #904 at startup** (`COMMAND_LIST_MULTIPLE_SWAPCHAIN_BUFFER_REFERENCES`,
      0xC000041D with break-on-error in about 25 of 70 runs): **done**
      (`fix-d3d12-904`); window resizes wait until no frame is open.
   2. **DDS cubemaps refused:** **done** (`fix-cubemaps`), cube-face uploads.
   3. **`exportCubemaps` wrote all-zero DDS files:** **done** (`fix-cubemaps`),
      cube-face readback.
   4. **Parallax mapping did nothing:** **done** (`fix-parallax`), both modes
      and `r_parallaxMapShadows` in the EDSL lightall; scene `parallax`.
   5. **Vulkan `VUID-vkCmdDraw-None-09600` at map load:** **done**
      (`fix-small`), `RB_ShowImages` skips depth images.
   6. **"PLEASE ENTER YOUR CD KEY" as the demo's first menu** (on the Web and,
      in a fresh home, the desktops): **done** (`fix-small`), any key in
      standalone mode.
   7. **Pages actions off Node 20:** **done** (`fix-small`), Node 24 majors.

   Done since on `int-1214` (Phase 5's "Step 4 leftovers (int-1214, December
   2026)"): compressed (BC) DDS cubemaps and textures, partial mip chains, cube
   faces on the Web, parallax on WebGPU, #820
   `CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE` on D3D12; on `eacp-bump`, the
   #820 and #904 fixes moved into eacp (#501, #502) and the workarounds
   dropped.

   Left: Vulkan relief mode (`r_parallaxMapping 2`) is not hash-repeatable on
   linux's Asahi driver (implicit LODs; as upstream); a small eacp follow-up:
   GPUView-Windows's own drawable, snapshot and MSAA targets still have no
   optimized clear value; the Pages workflow's Node 24 actions: `main` was
   pushed at `83deb1c4`, that first run is not checked yet; the CD key path
   with retail paks is untried; no CPU decoder for BC6H/BC7/signed RGTC;
   BC2/BC4/BC5/BC7 and DXT1 punch-through untested by content;
   `exportCubemaps` with BC-block cubes loaded reads nothing valid; a real Web
   screenshot/video (refused: no readback in the frame); x86_64 vs arm64 FP
   differences in a universal macOS build; 12 fewer cube-face draws on the Web
   than on Metal.
5. **Optional refactors** (from the audit, Phase 6's "EDSL/eacp/MakeASound
   audit", with size and risk there): the `GLSL_SetUniform*` cache and
   `EacpResolveProgram`, GL enums as the seam's vocabulary, the 84-byte vertex
   puller, RGBA8-only textures, per-variant sampling; MakeASound's device choice,
   resampler and ring fence; gamepad ranges, `stepWithoutFrame`'s dropped draws.

**Cleanup goals (December 2026, the user's list):**

1. Remove unused code for platforms and paths we don't use: 32-bit, SDL,
   OpenAL, GL, PPC/sparc/alpha, the 32-bit QVM JITs, MinGW/BSD/Solaris.
2. All code on modern EDSL, eacp and MakeASound patterns: **audited**, done
   (Phase 6's "EDSL/eacp/MakeASound audit"); the larger refactors it found are
   optional (remaining work step 5).
3. Every advanced graphics feature checked on the EDSL backend: **done** (Phase
   5's "Graphics feature check (December 2026)"); every one must also work, and
   the fixes are done on `fix-int` (remaining work step 4).
4. The Web: Emscripten/WebGPU (remaining work step 3): **done and live**.
5. Vanilla mode may be given up (already a non-goal, below).
6. Zero build warnings on every supported target.

Supported targets: Windows x64 (MSVC), macOS arm64 (and x86_64 in a universal
build), Linux x86_64 and aarch64, and the Web (`code/eacp/web/`,
`cmake/eacp_web.cmake`, `cmake/platforms/emscripten.cmake`). Progress on 1, 5 and 6 is recorded in
Phase 6, "Dead code and warnings".

**Non-goals** (dropped from the plan; the as-built records below stay as history):

- 5g vanilla mode (`r_vanilla`) and its gl1 reference gate.
- Renaming `ioquake3-eacp` → `ioquake3`. (Deleting the leftover SDL/GL/OpenAL
  sources is back in scope: cleanup goal 1.)
- Any SDL/GL-client work: there is no SDL client any more.
- Graphics coverage past what the gate and the feature check run:
  `r_cubemapSize` other than 128, mirrors, bokeh from a mod's `refdefex_t`.
  (Parallax mapping, DDS cubemaps and `exportCubemaps` are fixed, step 4; the
  showcase profile, `q3gl2_sun`, `misc_cubemap`/`env.json`, the combined
  features with MSAA, `r_hdr 0` or `r_dlightMode 2`, and MSAA on Metal/Vulkan
  are checked: Phase 5's "Graphics feature check (December 2026)".)
- Parity investigations with no visible breakage: G51, G52, G53, G55, G56, G57,
  G70, and the one unexplained, unreproduced early scene exit.
- Performance: an uncapped `timedemo` (G16), flare query latency (G32), depth
  copies as draws (G54), D3D12 override recompiles (G15).
- Filing the proposed eacp issues, and eacp gaps with a working workaround or
  only debug use: G2 (wireframe), G9 (IME), G13 (texture slots), G17 (missing
  `KeyCode`s), G18 (`MOUSE4/5` on Windows), G20 (`quake3://` on macOS).
- Signing and notarising the `.app` (ad hoc signing runs), the Xcode and Visual
  Studio generators, Debug/RelWithDebInfo configurations, clang on Linux.
- §7's questions about dropped work (showcase content, vanilla bar, native DLLs,
  platform order, `ioq3ded`, upstream tracking, naming).

**Machines and data.** How to run the gate is in `regression/README.md` (Windows,
macOS/Linux, targeted scenes, the headless KWin). Where:

- Windows: build on `ssh win` in `C:\Code\QuakeEACP` with
  `C:\Build\QuakeEACP\gate-build.bat`; anything graphical (the gate) on `ssh
  win-desktop`. Captures and references in
  `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\`.
- macOS: build and test on `macbook`, `~/Code/QuakeEACP/build` (again as of
  2026-12-14; studio was used earlier that day, its captures under
  `~/Data/QuakeEACP-captures/eyalsmacstudio`).
- Linux: `ssh linux`, `~/Code/QuakeEACP/build`; when the KDE session is locked,
  run under a headless `kwin_wayland --virtual --no-lockscreen`.
- Data: the Q3A demo pak in `~/Data/q3demo` (`C:\Data\q3demo`), the `iqm`
  scene's model in `~/Data/QuakeEACP-assets/mrfixit` (CC-BY-NC, not committed).

**Decided going in (from the brief):**

- Base on ioq3 and port **renderergl2** to eacp's shader EDSL as the showcase: HDR,
  tonemapping and auto-exposure, sun shadow cascades, SSAO, cubemap reflections,
  normal and parallax maps, PBR specular. Q3 shader-script stages and the GLSL
  `#define` permutations become C++ composition in `ShaderProgram::define()`.
- **renderergl1 is not ported.** It went with the SDL build (and the `vanilla`
  gate profile with it); vanilla mode (5g) is a non-goal.
- Quake3e's Vulkan renderer is a reference for one idea only: pipelines cached on a
  key built from per-stage state. It was not fetched, because the idea fits in a
  paragraph (§4).

---

## 1. Where ioq3 stands

### 1.1 Layout

| Path | What | Port impact |
| --- | --- | --- |
| `code/qcommon/` | common: cvars, cmds, files (pk3), net, msg, VM (interp + x86/arm JIT), collision | untouched except `Com_Frame` pacing (§1.3) |
| `code/server/`, `code/botlib/` | server, bots | untouched |
| `code/client/` | client, console, keys, cinematics, AVI capture, **sound** (`snd_*`), OpenAL (`snd_openal.c`, `qal.c`), HTTP | sound backend swap |
| `code/cgame/ game/ q3_ui/ ui/` | game modules: native DLLs or QVMs | untouched |
| `code/renderercommon/` | `tr_public.h` (ref API), `tr_types.h`, `qgl.h` (338-line proc table), image loaders, fonts | `qgl.h` deleted at the end |
| `code/renderergl1/` | fixed-function GL1 renderer (364 qgl sites, 68 entry points) | reference only, deleted at the end |
| `code/renderergl2/` | GLSL renderer: 38.4k lines of C, 30 `.glsl` files (2,356 lines) | **the port** |
| `code/sdl/` | `sdl_glimp.c` (1225 lines), `sdl_input.c` (1353), `sdl_snd.c` (440), `sdl_gamma.c` (85) | replaced |
| `code/sys/` | `sys_main.c` (main loop + SDL bits), `sys_win32.c`, `sys_unix.c`, `sys_osx.m`, consoles | mostly kept |
| `code/null/` | null client/input/snddma for the dedicated server | kept |
| `code/thirdparty/` | vendored curl, jpeg-9f, ogg, vorbis, opus/opusfile, openal-soft headers, **SDL2-2.32.8 headers**, zlib; `libs/{win32,win64,macos}` hold **prebuilt SDL2** binaries | SDL and OpenAL removed |
| `code/tools/` | lcc / q3asm (QVM toolchain) | kept |
| `code/web/` | emscripten shell html/config | later |
| `cmake/` | the build (§1.2) | edited in Phase 0 |
| `.github/workflows/build.yml` | upstream CI: Linux, Windows (`windows-2022` runner, VS + Ninja), macOS, web | extended later |

### 1.2 The CMake build as it exists

The top-level `CMakeLists.txt` (107 lines) requires CMake **3.25** and declares
`project(... LANGUAGES C)`, so there is **no C++**. It sets C99, turns on
**LTO/IPO globally** (`CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE`), and then includes:

- `cmake/identity.cmake`: names (`ioquake3`, `ioq3ded`, `baseq3`, module names).
- `compilers/{all,msvc,gnu,clang,appleclang}.cmake`. `msvc.cmake` enables
  **ASM_MASM** for `code/asm/*.asm` (snapvector, ftola, and `vm_x86_64.asm` on x64)
  and adds global C-only `/W4` plus warning suppressions. It also adds global
  definitions (`__inline__=inline`, `_CRT_SECURE_NO_WARNINGS`,
  `_WINSOCK_DEPRECATED_NO_WARNINGS`).
- `platforms/{windows,macos,linux,unix,emscripten}.cmake`:
  - Windows: `sys_win32.c` + `win_resource.rc`, `ws2_32 winmm psapi`, `wininet`
    for HTTP, a `WIN32` subsystem client, `/MANIFEST:NO`, NSIS packaging.
  - macOS: **hard-sets** `CMAKE_OSX_ARCHITECTURES arm64;x86_64` and deployment
    target 11.0 (plain variables, not cache). It builds an `.app` bundle, codesigns
    when `APPLE_CERTIFICATE_ID` is set, and links `-framework OpenGL`.
  - Emscripten: forces off the server, GL1, dlopen and native game libraries, and
    uses `-sUSE_SDL=2`.
- `libraries/*.cmake`, versions read from `misc/lib-versions.sh`:
  - `sdl.cmake` uses the prebuilt SDL2 from `code/thirdparty/libs` on Windows and
    macOS (copying `SDL2.dll` next to the exe) and `find_package(SDL2)` elsewhere.
  - `openal.cmake` uses the internal openal-soft **headers** only, and is dlopened by
    default (`USE_OPENAL_DLOPEN`).
  - jpeg, ogg, vorbis, opus and zlib are compiled in from `thirdparty`.
  - curl is headers only (dlopened); Windows uses wininet instead.
- Targets:
  - `server.cmake` → `ioq3ded`: the null client/input/sound, `DEDICATED`, no SDL.
  - `renderer_common.cmake` has the common renderer sources. `SDL_RENDERER_SOURCES`
    = `sdl_glimp.c` + `sdl_gamma.c`, which are compiled **into the renderer**.
  - `renderer_gl1.cmake` and `renderer_gl2.cmake` build `renderer_opengl1` and
    `renderer_opengl2`. gl2 stringifies `glsl/*.glsl` into C via
    `utils/stringify_shader.cmake`.
  - `client.cmake` → `ioquake3`: the client plus the server, common, botlib and sys
    code, sound, `sdl_input.c` and `sdl_snd.c`.
  - `basegame.cmake` / `missionpack.cmake` build cgame/qagame/ui as **native shared
    libraries** (`BUILD_GAME_LIBRARIES`) and/or **QVMs** (`BUILD_GAME_QVMS`, through
    `utils/qvm_tools.cmake`, an `ExternalProject` that builds q3lcc/q3asm for the
    host).
- **`USE_RENDERER_DLOPEN` (default ON)** builds each renderer as a DLL. The client
  loads `renderer_<cl_renderer>` (default `opengl2`) through `Sys_LoadDll` and calls
  `GetRefAPI` (`client/cl_main.c:3250 CL_InitRef`). With it OFF, exactly one
  renderer is linked statically into the client.
- Other options: `USE_OPENAL`, `USE_HTTP`, `USE_CODEC_VORBIS/OPUS`, `USE_VOIP`,
  `USE_MUMBLE`, `USE_FREETYPE`, `USE_INTERNAL_*`, `BUILD_STANDALONE`.

### 1.3 The platform layer

SDL references, by file:

| File | `SDL_` refs | Responsibility |
| --- | --- | --- |
| `sdl/sdl_input.c` | 166 | key translation (`IN_TranslateSDLToQ3Key`), text→`SE_CHAR`, mouse grab/relative, joystick + GameController, `IN_Frame` pumps the SDL queue; 48 `Com_QueueEvent` sites |
| `sdl/sdl_glimp.c` | 129 | window, GL context (core/compat/ES negotiation), video modes, `GLimp_Init/EndFrame/Shutdown`, fills `glconfig_t` |
| `sdl/sdl_snd.c` | 42 | `SNDDMA_*` on an SDL audio callback, plus capture for VoIP |
| `sys/sys_main.c` | 23 | clipboard, CPU feature bits (`SDL_HasSSE`…), SDL version check, `SDL_Quit` |
| `renderergl2/tr_extensions.c` | 20 | `SDL_GL_GetProcAddress` |
| `sdl/sdl_gamma.c` | 4 | hardware gamma ramp |
| `sys/sys_loadlib.h` | — | `Sys_LoadLibrary` = `SDL_LoadObject` (the `DEDICATED` branch already has dlopen/LoadLibrary) |

The main loop is `sys/sys_main.c:~880`: `Com_Init` and then `while(1) Com_Frame();`.
Emscripten uses `emscripten_set_main_loop(Com_Frame, 0, 1)` instead and defaults
`com_maxfps 0` and `r_swapInterval 1` (`qcommon/common.c:2754`,
`renderergl2/tr_init.c:1370`). That is the same inversion eacp needs, and it already
works. `Com_Frame` paces itself by spinning `NET_Sleep` until `com_maxfps` allows a
frame (`common.c:~3150`), which has to be neutralised under `GPUView::update`. The
renderer is single-threaded (ioq3 removed SMP), which matches eacp's main-thread GPU
rule.

### 1.4 Sound

- `client/snd_main.c` picks a backend: `S_AL_Init` (OpenAL, `snd_openal.c`, 2,746
  lines) when `s_useOpenAL 1`, otherwise `S_Base_Init` (`snd_dma.c` 1,619 + `snd_mix.c`
  625, Q3's software mixer).
- The software mixer paints into a ring buffer `dma_t dma`
  (`client/snd_local.h:65`: channels, samples, samplebits, **isfloat**, speed,
  buffer). It talks to the device only through
  `SNDDMA_Init/GetDMAPos/Shutdown/BeginPainting/Submit` plus
  `StartCapture/AvailableCaptureSamples/Capture/StopCapture/MasterGain` for VoIP.
  Implementations are `sdl/sdl_snd.c` (the callback copies from the ring and
  advances `dmapos`) and `null/null_snddma.c`.
- Codecs: wav, ogg/vorbis and ogg/opus (`snd_codec*.c`), ADPCM and wavelet for
  sound compression, an altivec mixer.

This is a much smaller job than dhewm3's: **only `sdl_snd.c` is replaced**. The mixer
already runs on the game thread and expects a device that pulls from a ring.

### 1.5 The renderer interface

`renderercommon/tr_public.h`, `REF_API_VERSION 8`:

- `refexport_t` has 33 entries: registration, scene building, `RenderScene`, 2D
  `DrawStretchPic`/`DrawStretchRaw`, cinematics, `BeginFrame`/`EndFrame`,
  `MarkFragments`, `LerpTag`, fonts, `TakeVideoFrame`.
- `refimport_t` has the engine services plus **`IN_Init(void *windowData)`**,
  `IN_Shutdown`, `IN_Restart` and `Sys_GLimpInit`/`Sys_GLimpSafeInit`. That is
  because the renderer DLL creates the SDL window and hands it back to input.

Under eacp the **window belongs to the app**, so the renderer has to *receive* it.

### 1.6 renderergl2 internals

**qgl.** There are **420 qgl call sites across 127 entry points** in gl2 (gl1 has 364
across 68, `sdl_glimp.c` 51). By file:

```
tr_backend 73  tr_glsl 50  tr_vbo 47  tr_init 42  tr_shadows 37  tr_dsa 35
tr_shade 28    tr_image 24 tr_surface 21  tr_fbo 20  tr_cmds 15   tr_main 10
tr_sky 9       tr_postprocess 4  tr_extensions 4  tr_flares 1
```

The most frequent are `GetIntegerv` 22, `BindBuffer` 20, `TextureParameterfEXT` 17,
`BindAttribLocation` 15, `Vertex3fv` 14 and `DepthRange` 12. gl2 uses DSA through
`tr_dsa.c` (35 sites), which emulates `EXT_direct_state_access` when the driver lacks
it.

**State is already an abstract bitfield.** `GL_State(stateBits)` is at
`tr_backend.c:99`, with `GLS_*` defined at `tr_local.h:1939`:

- source and destination blend factors (9 × 8)
- `DEPTHMASK_TRUE` and `POLYMODE_LINE`
- `DEPTHTEST_DISABLE` and `DEPTHFUNC_{EQUAL,GREATER}`
- `ATEST_*` bits, which in gl2 are **not GL state**: they are forwarded to the shader
  as `u_AlphaTest`

Next to it sit `GL_Cull` (`tr_backend.c:68`), `GL_BindToTMU` (`:43`),
`GL_SetProjectionMatrix`/`GL_SetModelviewMatrix` (`:270`), and polygon offset as an
enable around the stage loop (`tr_shade.c:1700–1784`). Depth range is used for the
weapon hack (`qglDepthRange`, 12 sites), color mask by `RC_COLORMASK` and the depth
prepass, and depth clamp for `VPF_DEPTHCLAMP` shadow views (`tr_backend.c:915`).

**Draw funnel.**

- Surfaces are batched into `tess`, a `shaderCommands_t` (`tr_local.h`): xyz, packed
  int16 normals and tangents, texcoords, lightcoords, uint16 colors and lightdirs.
- `RB_BeginSurface` → surface emitters → `RB_EndSurface` →
  `tess.currentStageIteratorFunc`, which is effectively always
  `RB_StageIteratorGeneric` (`tr_shade.c:1633`).
- That calls `RB_IterateStagesGeneric` (`:1140`), plus `ForwardDlight` (`:797`),
  `ProjectPshadowVBOGLSL` (`:975`), `RB_FogPass` (`:1052`) and `RB_RenderShadowmap`
  (`:1565`).
- **Every real draw goes through `R_DrawElements`** (`tr_shade.c:41`, 12 callers) →
  `qglDrawElements`, or through `VaoCache_DrawElements` (`tr_vbo.c:821`).
  `qglDrawArrays` appears only in a debug path (`tr_shade.c:263`).
- Geometry: static world and model VAOs (`R_CreateVao*`), a ring "VAO cache" for
  dynamic tess data (`VaoCache_*`, `tr_vbo.c`), and `RB_UpdateTessVao`. There are 13
  attribute slots (`ATTR_INDEX_*`, `tr_local.h:499`), including second
  position/normal/tangent streams for GPU vertex animation, plus bone indices and
  weights. Streams are non-interleaved.
- The backend consumes a **command list**: `RC_SET_COLOR, STRETCH_PIC, DRAW_SURFS,
  DRAW_BUFFER, SWAP_BUFFERS, SCREENSHOT, VIDEOFRAME, COLORMASK, CLEARDEPTH,
  CAPSHADOWMAP, POSTPROCESS, EXPORT_CUBEMAPS` (`tr_local.h:2466`, handlers in
  `tr_backend.c:794–1761`).

**GLSL programs and permutations** (`tr_glsl.c`, 1,670 lines; `GLSL_InitGPUShaders` at
`:960`). There are 15 vp/fp pairs. Uniforms are one global enum of **75**
(`UNIFORM_*`, `tr_local.h:617`), cached CPU-side per program
(`shaderProgram_t.uniformBuffer`) and set through DSA `ProgramUniform*`. There are
**~176 `GLSL_SetUniform*` call sites** (131 in `tr_shade.c`) and 25 `GLSL_BindProgram`
sites.

| Program | Slots | Permutation bits |
| --- | --- | --- |
| `generic` | 64 (≈48 valid) | DEFORM_VERTEXES, TCGEN_AND_TCMOD, VERTEX_ANIMATION, FOG, RGBAGEN, BONE_ANIMATION (vertex XOR bone) |
| `lightall` | 128 | light type (none/lightmap/vector/vertex), ENTITY_VERTEX_ANIMATION, TCGEN_AND_TCMOD, PARALLAXMAP, SHADOWMAP, ENTITY_BONE_ANIMATION |
| `fogpass` | 8 (≈6) | DEFORM, VERTEX_ANIM, BONE_ANIM |
| `dlight` | 2 | DEFORM |
| `shadowfill` | 4 (3) | VERTEX_ANIM, BONE_ANIM |
| `depthblur` | 4 | horizontal/vertical × depth-weighted |
| `calclevels4x` | 2 | first pass or not |
| singletons | 8 | texturecolor, pshadow, down4x, bokeh, tonemap, shadowmask, ssao, greyscale |

On top of the per-draw bits, **latched cvars are baked in as `#define`s**:

- `r_normalMapping`, `r_specularMapping`, `r_deluxeMapping`
- `r_parallaxMapping` (relief at 2, `r_parallaxMapShadows`, `r_parallaxMapOffset` as a
  float literal)
- `r_cubeMapping` (box parallax at 2), `r_deluxeSpecular`
- the `r_pbr`/gloss mode (`GLOSS_IS_{GLOSS,SMOOTHNESS,ROUGHNESS,SHININESS}`)
- `r_sunlightMode`, `r_dlightMode`, `SWIZZLE_NORMALMAP`, `MAX_GLSL_BONES`

The headers are emitted for GLSL `100/120/130/150/300 es` (`tr_glsl.c:256–311`).

**FBOs and post-process** (`tr_fbo.c`, `tr_postprocess.c`). There are about 20 FBOs:

- `renderFbo` (HDR RGBA16F when `r_hdr`) and `msaaResolveFbo`
- `depthFbo`, `hdrDepthFbo`, `screenScratchFbo`, `textureScratchFbo[2]`,
  `quarterFbo[2]`
- `calcLevelsFbo`, `targetLevelsFbo` (auto-exposure)
- `sunShadowFbo[4]` (cascades), `screenShadowFbo`, `screenSsaoFbo`
- `pshadowFbos[]`, `renderCubeFbo`, `sunRaysFbo`

Blits go through `FBO_Blit`, `FBO_BlitFromTexture` (a shader quad) and
`FBO_FastBlit` (`glBlitFramebuffer`, used for MSAA resolve and depth copies).
`RB_PostProcess` runs tonemap with auto-exposure (calclevels 4× reductions →
`RB_ToneMap`), bokeh/DOF, sun rays (radial blur, with an **occlusion query** on the
sun flare) and gaussian blur. Defaults are `r_hdr 1`, `r_toneMap 1`,
`r_autoExposure 1`, `r_postProcess 1`, `r_depthPrepass 1`, `r_ssao 0`,
`r_cubeMapping 0`, `r_sunShadows 1`, `r_sunlightMode 1` and `r_drawSunRays 0`.

**`RB_DrawSurfs`** (`tr_backend.c:896`) runs these steps in order:

1. A depth prepass with the color mask off.
2. Depth copied to `renderDepthImage`/`hdrDepthFbo`.
3. If the sun is used, the shadowmask pass (cascade compare + optional depth blur) into
   `screenShadowFbo`.
4. If `r_ssao`, SSAO at quarter resolution plus two depth-aware blurs.
5. The main draw list.
6. The sun, then sun rays into `sunRaysFbo` with an occlusion query.
7. Flares.

**Shadows and cubemaps are produced by the frontend as extra views:**

- `R_RenderSunShadowMaps(fd, 0..3)` (`tr_main.c:2203`): cascades, `isShadowView`,
  depth clamp.
- `R_RenderPshadowMaps` (`:1858`): projected per-entity shadows.
- `R_RenderDlightCubemaps` (`:1779`).
- `R_RenderCubemapSide` (`:2549`): cubemaps at `misc_cubemap` entities, falling back
  to `info_player_deathmatch` positions (`tr_bsp.c:2984`). They are rendered at
  load time or on demand, then mipmapped with `glGenerateMipmap`.
- `RB_CapShadowMap` copies the framebuffer into shadow maps with
  `CopyTexSubImage2D`.

Sun shadows need `q3gl2_sun` in the sky shader, or `r_forceSun`.

**Textures** (`tr_image.c` 3,352 lines, `tr_image_dds.c`): RGBA8, sRGB8_A8, RGBA16,
RGBA16F, DXT1/3/5, BPTC and **RGTC1/2** (normal maps when
`r_ext_compressed_textures`). Depth formats are 16, 24 and 32. Mipmaps are generated
on the CPU or by `glGenerateMipmap`. `NUM_TEXTURE_BUNDLES 7` gives the bind slots:
diffuse, lightmap, normal, deluxe, specular, shadow, cube.

**Fixed-function and immediate-mode remnants** (gl2 is otherwise clean):

- `qglBegin/End` + `Vertex3fv`: `tr_shadows.c:84,130,276` (`r_shadows 2` stencil
  volumes + `RB_ShadowFinish`), `tr_main.c:1689` (`R_DebugPolygon`) and
  `tr_surface.c:1155` (debug axis lines).
- `qglColor3f` and `GL_POLYGON` are in the same debug paths.
- `qglDrawBuffer(GL_FRONT/BACK)` is in `tr_cmds.c:472` and `tr_backend.c:1225`.
- Stencil is used only by `r_shadows 2` and `r_measureOverdraw`.

**Readbacks:** screenshots and video (`tr_init.c:486,948`), **per-flare depth
readback** (`tr_flares.c:297`, `r_flares` default 0), the stencil readback for
overdraw, and cubemap export (`tr_backend.c:1794`).

### 1.7 renderergl1 and renderercommon

gl1 is GL 1.x fixed function: `qglTexEnv`, the matrix stack, client arrays,
multitexture. It defines the "vanilla Q3 look": overbright through hardware gamma, no
HDR, no tonemap. `renderercommon` is backend-free apart from `qgl.h`. The image
loaders (BMP/JPG/PCX/PNG/PVR/TGA), the font code (`tr_font.c`, optional FreeType),
noise and `tr_subs.c` carry over unchanged.

---

## 2. What we start from

- **eacp** (`~/Code/eacp`, audited at `4c42f99e` = `origin/develop`; the local
  `develop` branch lags it, so fetch before building):
  - The GPU module now has **Metal, D3D12, Vulkan (Linux) and WebGPU**. Linux is no
    longer the blocker it was for dhewm3 (§7 of the dhewm3 plan); see
    `Lib/eacp/GPU/README.md` "Linux".
  - What renderergl2 needs, with the audit's caveats:
    - pipeline state: per-pipeline depth compare and write, `depthBias`, cull and
      front face, blend equation (`BlendState`), `colorWriteMask`, stencil
    - viewport `near`/`far`, which covers the weapon depth-range hack
    - render targets, MSAA targets, sampleable depth. MRT exists only for
      hand-written `ShaderSource` (the EDSL emits one output); gl2 doesn't need it.
    - `sampleCompare` with `ComparisonSamplerBinding` (shadow maps)
    - cube, array and cube-array textures, render into a level or slice
    - `Frame::generateMipmaps`
    - formats: RGBA16F, RG11B10F, BC1/2/3/4/5/6H/7, R8/RG8 render targets
    - samplers as bindings with anisotropy, **but** in codegen a `SamplerBinding`
      takes one of the 8 texture slots (`maxTextureSlots = 8`), and baked
      `TextureSampling` has no anisotropy or mip-filter choice. `lightall` binds 7
      bundles (G13).
    - occlusion queries, `Texture::read`
    - `StreamingBuffers`
    - vertex layouts: multi-slot layouts and int16/uint16 norm formats exist at the
      `VertexLayout` level. In the EDSL, per-vertex inputs are slot 0 only, extra
      slots are per-instance only, there are no integer attributes, and
      `UShort4Norm` etc. need a user packed type (`static constexpr vertexFormat`)
      (G12).
    - `overrideConstant` (WGSL `override`, specialization constants)
    - build-time shader precompile (`EACP_SHADER_SET`) and the D3D12 pipeline-state
      cache and warm-up
  - Backend holes:
    - WebGPU: no occlusion queries, no `generateMipmaps`, no MSAA sampleable depth;
      `Texture::read` cannot run inside a frame (a page cannot wait for the
      GPU there), so the Web gate reads the canvas from JS instead (G14).
    - D3D12: `generateMipmaps` doesn't do sRGB formats.
  - Missing: **EDSL uniform arrays**. The README's `Array<T,N>` has no matching type.
    Bones workaround: `Uniform<InputBuffer>` + `read4` ×4 per matrix (G11).
- **dhewm3** (`~/Code/dhewm3`) is the worked example:
  - `neo/sys/eacp/` (App/View/Input/GLimp, ~7k lines including a 2.8k-line input
    table)
  - `CMake/{CPM,Eacp,MakeASound,FindEACP}.cmake`
  - `neo/sound/snd_makeasound.cpp`: an SPSC queue between the game-thread mixer and
    the device callback, with a wall-clock fallback when the device stalls
  - `neo/renderer/RenderBackend_Eacp.cpp` + `RenderProgs_Eacp.cpp`
  - `regression/gate.sh`
- **PureDOOM** (`~/Code/PureDOOM/examples/EACP/`) shows the small-app shape: `App.h`,
  `View.{h,cpp}`, `Input.h`, one header per EDSL shader (`WorldShader.h` etc.),
  `Audio.cpp`, `CMakeLists.txt`.
- **MakeASound**: `DeviceManager::start(StreamConfig, Callback)` with output **and
  input** (VoIP capture), `getStreamSampleRate`/`BlockSize`. It needs CMake ≥ 3.31 and
  C++20, and depends on eacp-core, which CPM dedupes by name.

Lessons carried over from dhewm3:

- **Reproducible is not correct.** The gate must not write anywhere the game reads,
  so `fs_homepath` and the config are isolated.
- Hashes compare **within one build, machine and backend only**. A cross-backend
  comparison is a perceptual metric, not a hash.
- Hold the display awake during captures.

---

## 3. Plan

The order matters for one reason: **eacp has no OpenGL**. Once the window is eacp's,
the GL renderer cannot draw. So, as in dhewm3:

- The seam goes in under GL first.
- The platform swap and the EDSL backend land on a **second executable** beside the
  SDL one.
- The SDL/GL executable is deleted only when the eacp one passes the gate.

Audio does not depend on the window, so it can land on the SDL build early and in
parallel.

### Phase 0: a cross-platform CMake build with eacp + MakeASound (Windows first)

**Goal:** on `win` (VS 2026 / MSVC 14.52, CMake 4.2.1), `cmake -S . -B build -G Ninja`
from a `vcvars64` `.bat`, and also `-G "Visual Studio 18 2026"`,
configures ioq3 **plus** eacp and MakeASound through CPM, with local-checkout
overrides. It builds the unchanged SDL/GL `ioquake3`, `ioq3ded`, both renderers and
the game modules, and builds a stub `ioquake3-eacp` that opens an eacp window and
exits cleanly.

#### Windows baseline build results

This is the "before" that Phase 0's changes are measured against: stock ioq3
`main@52088b9e`, unmodified, on `win`.

- **It builds cleanly.** 951/951 Ninja steps, **0 warnings**, about 17 s.
- **Toolchain:** MSVC 14.52 (cl 19.52) from VS 2026 Community
  (`C:\Program Files\Microsoft Visual Studio\18\Community`), CMake 4.2.1,
  Ninja 1.13.2, x64.
- **Paths:** the clone is `C:\Code\QuakeEACP`, the build tree `C:\Build\QuakeEACP`.
- **Commands.** Put them in a `.bat`; quoting `vcvars` inline from PowerShell into
  cmd fails.

  ```bat
  call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
  cmake -S C:\Code\QuakeEACP -B C:\Build\QuakeEACP -G Ninja -DCMAKE_BUILD_TYPE=Release
  cmake --build C:\Build\QuakeEACP
  ```

- **Outputs** in `C:\Build\QuakeEACP\Release\`:
  - `ioquake3.exe` (WIN32 GUI subsystem) and `ioq3ded.exe`
  - `renderer_opengl1.dll` and `renderer_opengl2.dll`
  - `SDL2.dll`, copied in after the build
  - `baseq3\` and `missionpack\` with `{cgame,qagame,ui}.dll` plus `vm\*.qvm`
  - the QVM tools, built through `ExternalProject` into `tools\Release`
- **Dependencies on Windows:**
  - SDL 2.32.8 is prebuilt (`code/thirdparty/libs/win64`).
  - zlib, jpeg, ogg, vorbis and opus are compiled into the targets from
    `code/thirdparty` as source lists.
  - OpenAL is headers only and loaded at run time.
  - HTTP goes through wininet (no curl).
  - OpenGL is loaded through SDL at run time.
- **Findings that matter for eacp and MakeASound** (folded into the steps below):
  - The runtime is **`/MD`** because `CMAKE_MSVC_RUNTIME_LIBRARY` is unset. eacp,
    MakeASound and ioq3 must agree, so pin it explicitly (step 9).
  - The global `add_compile_options` (`/W4` and friends) are C-only through a
    generator expression, so they are safe. The global `add_compile_definitions`
    **also reach C++** (step 5).
  - IPO is global, which means **`/GL` in Release** (step 5).
  - `CMAKE_SOURCE_DIR` is used throughout, so **ioq3 must stay the top-level
    project**. eacp and MakeASound come in as subprojects, never the other way round.
  - Any new run-time DLLs must be copied next to `ioquake3.exe` the way
    `CLIENT_DEPLOY_LIBRARIES` copies `SDL2.dll` (step 10).
- **Not verified in the baseline:** running anything (no game data on the box, and
  the ssh session runs in session 0, which has no desktop). Since done: from Phase 1
  on, both exes run on `win-desktop` with the demo data. The Visual Studio generator
  and the Debug/RelWithDebInfo configurations are non-goals.

**Keep from ioq3's CMake:**

- The source lists (`shared_sources`, `server`, `client`, `basegame`, `missionpack`).
- The QVM toolchain `ExternalProject`.
- The compiler modules, `identity`, `installer`/CPack, `set_output_dirs`.
- The vendored zlib/jpeg/ogg/vorbis/opus (static, already in tree).
- curl/wininet, the `.rc` resources, the stringify-shader step (until Phase 6).

**Change:**

1. `cmake_minimum_required(VERSION 3.31)`, because eacp and MakeASound both require
   it. Use `project(... LANGUAGES C CXX)` with `CMAKE_CXX_STANDARD 20`. Engine C stays
   C99.
2. Add `cmake/CPM.cmake`, `cmake/Eacp.cmake` and `cmake/MakeASound.cmake`, copied from
   dhewm3's `CMake/`:
   - `CPMAddPackage(NAME eacp GITHUB_REPOSITORY eyalamirmusic/eacp GIT_TAG develop OPTIONS "EACP_BUILD_WEBVIEW OFF")`.
   - MakeASound with devices only: no MSampler, Ogg, plugins or hosting, and the
     `Null` MIDI backend. Input stays on, for VoIP.
   - Local sources come from `-DCPM_eacp_SOURCE=…` and
     `-DCPM_MakeASound_SOURCE=…`, documented in `README`/`BUILD.md`.
   - Pin `GIT_TAG` to a commit once the build is green.
3. Add a new `QEACP_PLATFORM` option: `SDL` builds today's exe, `EACP` builds the new
   one, `BOTH` (the default during the port) builds both. Add `cmake/eacp_client.cmake`
   defining `ioquake3-eacp`.
4. **The EACP client links its renderer statically** (`USE_RENDERER_DLOPEN` OFF for
   that target). eacp is static C++ libraries with process-wide singletons
   (`Device::shared()`, owned by the main thread). A renderer DLL would carry a second
   copy of them. The SDL target can keep the DLLs.
5. Scope ioq3's global settings so they don't leak into the dependencies:
   - **IPO/LTO**: set it per ioq3 target, or only after the `CPMAddPackage` calls.
     Whole-program `/GL` over eacp on MSVC is slow, and `/LTCG` with mixed C/C++
     static libraries is a known source of link pain.
   - The global `add_compile_definitions(__inline__=inline …)` in `msvc.cmake`: make it
     target-scoped.
   - macOS `CMAKE_OSX_ARCHITECTURES arm64;x86_64`: turn it into a cache default, so a
     dev build is native-only.
   - `CMAKE_SHARED_LIBRARY_PREFIX ""`: harmless, but move it to target properties.
6. Windows: `WINVER/_WIN32_WINNT=0x0A00`, `NOMINMAX` and `WIN32_LEAN_AND_MEAN` on the
   eacp TUs (dhewm3 `neo/CMakeLists.txt:311`). `net_ip.c` checks `WINVER < 0x501`,
   which is harmless. Use `eacp_set_gui_subsystem(ioquake3-eacp)`.
7. **Never include engine headers wholesale into C++.** The C++ files in `code/eacp/`
   see engine state only through a narrow `extern "C"` header
   (`code/eacp/eacp_bridge.h`):
   - events in (`Com_QueueEvent`-shaped)
   - `Com_Frame` and `Com_Init`
   - the `SNDDMA` ring
   - the renderer backend interface (Phase 2)

   The ioq3 headers have no `__cplusplus` guards. A crude scan found no C++-keyword
   clashes, but `q_shared.h` macros (`min`/`max`-style, `DotProduct`, …) would collide
   with eacp headers.
8. Leave CI alone for now. Phase 0 is verified by hand on `win`. Adding a
   `windows-eacp` job to `.github/workflows/build.yml` is Phase 7.
9. Pin the MSVC runtime once, at the top level, before any `CPMAddPackage`:
   `set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")`, which
   is `/MD` (today's implicit default, made explicit). Check that eacp and MakeASound
   do not override it, because mixing `/MT` and `/MD` fails at link time.
10. Deploy run-time DLLs the same way `SDL2.dll` is deployed today: append them to
    `CLIENT_DEPLOY_LIBRARIES` or a per-target equivalent with
    `$<TARGET_RUNTIME_DLLS:ioquake3-eacp>`. That covers DXC/D3D12 Agility DLLs if eacp
    ships any, and anything MakeASound or miniaudio needs.
11. ioq3 stays the top-level project (it uses `CMAKE_SOURCE_DIR` throughout), and eacp
    and MakeASound are subprojects through CPM. Configure only from the ioq3 root.

**Acceptance:**

- On `win`:
  - A clean configure with no overrides fetches eacp and MakeASound.
  - A configure with `CPM_*_SOURCE` uses the local checkouts.
  - Both configurations build `ioquake3.exe`, `ioq3ded.exe`, `renderer_opengl{1,2}.dll`,
    the game DLLs and the QVMs, plus `ioquake3-eacp.exe`, which opens a window, clears
    it and quits on close.
- The SDL `ioquake3.exe` behaves exactly like the baseline above: still 0 warnings in
  ioq3's own C, with Release built through Ninja. The Debug configuration and the
  `Visual Studio 18 2026` generator are checked here too, because the baseline did
  not cover them.
- A first **run** on `win-desktop` with game data (the baseline ran nothing) shows the
  SDL/GL build reaching the menu. This is also a precondition for Phase 1.
- The same tree configures and builds on macOS (`macbook`) as a smoke test. Linux follows
  in Phase 7.

### Phase 1: the regression gate

The gate replays a demo deterministically, reads back every frame, and hashes it.
That answers "did this change move a pixel" for one build on one box. A perceptual
diff answers "does backend B look like backend A".

**Mechanism:**

- `timedemo 1` advances exactly one snapshot per rendered frame regardless of wall
  time (`cl_main.c` / `common.c:2770`), so the frame count is fixed. Pin the rest of
  the state:
  - `com_maxfps 0`, `r_swapInterval 0`
  - a fixed mode (`r_mode -1; r_customwidth 640; r_customheight 480; r_fullscreen 0`)
  - `s_initsound 0`, `com_hunkmegs` fixed
  - `fs_homepath` pointed at a throwaway directory, with `+set fs_basepath` to the
    data
  - `cl_renderer` explicit
- Add a capture cvar `r_gateCapture <dir>`, hooked in `RB_SwapBuffers`
  (`tr_backend.c:1448`). It reads back the backbuffer through the existing
  `R_ReadPixels`/screenshot path and appends `frame,xxhash64` to `hashes.txt`, plus a
  PNG every Nth frame for perceptual comparison. The same hook lands in gl1 (for the
  vanilla reference) and later in the eacp backend through `Texture::read`.
- `regression/gate.ps1` (Windows first) and `gate.sh`: `record | capture LABEL |
  compare A B [--perceptual]`. A capture **refuses** to run if `fs_homepath` resolves
  into the user's real profile.
- **Check it in both directions before trusting it:**
  - two captures of one build match on 100% of frames
  - a canary (`r_lightmap 1` or `r_hdr 0`) moves nearly all of them

**Determinism hazards to pin in the gate config:**

- Auto-exposure is temporal. That is fine under frame-exact replay, but the gate must
  start from a cold `vid_restart`.
- Sun rays use an occlusion query read back with latency: `r_drawSunRays 0` (the
  default).
- `r_flares 0` (the default).
- cgame `rand()` is fine, because the QVM seeds are deterministic per run.

**Data and licensing** (needs a decision, §7):

| Data | Licence | Use |
| --- | --- | --- |
| Retail `baseq3/pak0–8.pk3` (1.32) | id proprietary. **Never committed, never in public CI.** | Primary local gate on `win`/studio. The point-release paks carry the standard `demo four` benchmark (verify the file name on the box). Real content, real shaders. |
| Q3A demo (`demoq3/pak0.pk3`, ioq3 recognises it by checksum, `files.c:178`) | free download, redistribution restricted by id's demo EULA | Same posture as dhewm3's `demo00.pk4`: fetched at configure time, not committed. Usable in private CI. Small: q3dm1, q3dm7, q3dm17, q3tourney2. |
| OpenArena 0.8.8 | GPLv2 code, data GPLv2/CC mix (redistributable) | The only option for **public CI**. Verify that ioq3 runs OA's `baseoa` QVMs (`+set com_basegame baseoa`) before relying on it. |

For whichever data set, record our **own** short demo with `g_synchronousClients 1;
record gate` on a fixed map with bots. Commit the `.dm_68` (it is ours, a few hundred
KB), so the gate does not depend on a demo shipping in the pak. Have the camera walk
through lit areas, sky, fog, a mirror or portal, liquids, deformed surfaces, a model
with vertex animation, and an MD5/IQM if the content has one.

**Showcase content caveat:** retail Q3 and OA have **no normal, specular or parallax
maps and no `q3gl2_sun`**. On stock data, gl2 shows HDR/tonemap/auto-exposure, SSAO,
cubemaps (auto-placed at deathmatch spawns), `r_genNormalMaps`, and sun shadows only
with `r_forceSun 1`. A second gate profile, `showcase`, therefore runs with
`r_forceSun 1 r_ssao 1 r_cubeMapping 1 r_genNormalMaps 1 r_parallaxMapping 1`, and an
HD/PBR texture pack is an open question.

**Acceptance:**

- On `win`, `gate capture` twice on the SDL/GL gl2 build gives identical hashes, and
  the canary moves at least 95% of frames.
- The same holds for gl1 (`vanilla` reference profile) and for the `showcase`
  profile.
- Reference PNG sets are archived outside the repo, keyed by box.

### Phase 2: the renderer seam under renderergl2 (on SDL/GL)

**Goal:** every GL call in gl2 sits behind one C interface, `code/renderergl2/tr_rhi.h`,
with today's bodies moved unchanged into `tr_rhi_gl.c`, at a gate result of **100%
identical**. Unlike dhewm3, gl2 has GL spread across the frontend helpers, so the seam
is wider. It still rides existing choke points:

| Area | Choke point today | Seam |
| --- | --- | --- |
| Pipeline state | `GL_State`, `GL_Cull`, polygon offset enable, `qglColorMask`, `qglDepthRange`, depth clamp | `RHI_SetState(bits, cull, polyOffset, colorMask)` plus `RHI_SetDepthRange`. The backend records a **pipeline key** (§4). |
| Programs | `GLSL_InitGPUShader`, `GLSL_BindProgram`, `GLSL_SetUniform*` (CPU cache exists) | Keep the API. The GL backend flushes as now; eacp copies the cached uniform block into the streaming arena at draw. |
| Geometry | `R_CreateVao*`, `R_BindVao`, `VaoCache_*`, `RB_UpdateTessVao`, `R_DrawElements`, `VaoCache_DrawElements` | `RHI_CreateBuffer/UpdateBuffer`, a vertex layout from `vao_t` attribs, `RHI_DrawIndexed` |
| Textures | `R_CreateImage2`/upload in `tr_image.c`, `tr_dsa.c`, `GL_BindToTMU` | `RHI_CreateTexture/Upload/GenerateMips/SetSampler`, `RHI_BindTexture(slot)` |
| Targets | `FBO_Create/Bind/Blit/BlitFromTexture/FastBlit` | `RHI_BeginPass(target, load/clear)`, `RHI_ResolveOrCopy` |
| Frame | `RB_SwapBuffers`, `RB_DrawBuffer`, clears, viewport and scissor | `RHI_BeginFrame/EndFrame`, `RHI_Clear`, `RHI_SetViewport/Scissor` |
| Readback and queries | `R_ReadPixels`, flares, cubemap export, sun-flare occlusion query | `RHI_ReadPixels` (async-capable), `RHI_Query*` |
| Init and capabilities | `tr_init.c` `InitOpenGL`/`GL_SetDefaultState`, `tr_extensions.c` → `glRefConfig` | `RHI_Init` fills a capability struct; `glRefConfig` becomes a view of it |

Rules carried over from dhewm3:

- The free functions stay as one-line forwarders, so the ~176 uniform sites and 12
  draw callers are not touched.
- The debug immediate-mode paths (`R_DebugPolygon`, the debug axis, `DrawTris`/
  `DrawNormals`) stay GL-only behind `#ifdef` and become no-ops in eacp (§6).
- The window/context half of `sdl_glimp.c` (`GLimp_*`) gets its own small interface,
  so the eacp host can supply it in Phase 4.

**Acceptance:**

- `grep qgl code/renderergl2/*.c` finds hits only in `tr_rhi_gl.c`, `tr_glsl_gl.c`
  and `tr_extensions.c`.
- The gate is 100% identical on `win` (default and showcase profiles).
- gl1 is untouched.

### Phase 3: audio, SNDDMA → MakeASound (on SDL first)

- Add `code/eacp/snd_makeasound.cpp` implementing the `SNDDMA_*` set:
  - `SNDDMA_Init` opens the default output through `DeviceManager::start`, picks
    `dma.speed` from the device rate (Q3 resamples at load), and sets
    `dma.isfloat=1, samplebits=32, channels=2`.
  - It allocates a ring sized like `sdl_snd.c` (`s_sdlMixSamples`-equivalent).
  - The callback copies from the ring and advances an atomic `dmapos`.
  - `BeginPainting`/`Submit` are no-ops, as on SDL.
  - The capture functions use a duplex or input stream into a second SPSC ring for
    VoIP. `MasterGain` is applied in the callback.
- Take from dhewm3's `snd_makeasound.cpp`: the stall detection (the wall clock paces
  `GetDMAPos` when the device stops pulling, so `s_soundtime` does not freeze) and
  device-change recovery (`setAutoRecover`).
- Selection is a CMake choice. `QEACP_SOUND=MakeASound|SDL` on the SDL executable
  first. The eacp executable always uses MakeASound. Set `USE_OPENAL` to OFF by
  default for both. `snd_openal.c`/`qal.c` go in Phase 6.

**Acceptance:**

- On `win`, the SDL build with MakeASound plays menu music, in-game sounds and
  looped sounds at the right pitch.
- Unplugging or switching the default device recovers.
- `s_info` reports the device format.
- VoIP capture works loopback (`cl_voip 1`, `voip_*`).
- No `SDL_OpenAudio` is called (check with a breakpoint or log).

### Phase 4: the eacp host, the platform swap (second executable)

Lift PureDOOM's and dhewm3's shape into `code/eacp/`:

- `Main.cpp` with `Apps::run<QuakeApp>()`.
- `App.h`: a `Window` with a `GPUView` content view, depth + stencil, continuous.
- `View.{h,cpp}`: `update(FrameTime)` calls `Com_Frame()` once. `com_maxfps` defaults
  to 0, as under emscripten. Make `NET_Sleep` non-blocking in this build, because
  pacing belongs to the display link or `setMaxFps`.
- `Input.{h,cpp}`: a positional `KeyCode` → `keyNum_t` table (`client/keycodes.h`).
  Character events become `SE_CHAR`. Mouse lock with `rawDelta` becomes `SE_MOUSE`.
  `GameInput` gamepads become `SE_JOYSTICK_AXIS`/`K_PAD0_*` (mirroring
  `IN_GamepadMove`). The console key goes through the scan position (`IN_IsConsoleKey`
  semantics).
- eacp pushes events while `Com_EventLoop` polls them. Queue them through
  `Com_QueueEvent` from the callbacks (main thread, so no lock is needed), and
  `IN_Frame` becomes a no-op apart from mouse-lock policy.
- `GLimp.cpp` does `GLimp_Init/EndFrame/Shutdown/SetGamma` on the app's window.
  `glconfig_t` is filled from the drawable size and backing scale; `r_mode` and
  `r_fullscreen` map to `Window::setFullScreen`. Gamma and overbright move into the
  final blit (dhewm3 step 4e.7). Note that the GL gate's readback never included the
  hardware gamma ramp either, so compare pre-gamma.
- `sys_main.c`: split `main()` from the loop. Replace the clipboard with eacp's, the
  CPU feature bits with `cpuid`/`__builtin_cpu_supports` (or drop them, since nothing
  vital reads them), and drop the SDL version check. `sys_loadlib.h` uses
  dlopen/LoadLibrary unconditionally, so **native game DLLs and QVMs both keep
  working**.
- `refimport_t.IN_Init(windowData)` and `Sys_GLimp*`: the host owns the window and
  passes an opaque `QEacpHost*` to the renderer through `GLimp_Init`.
- The engine boots first with a **null RHI**: it draws nothing but swaps, so console,
  menus, map load, demo playback, sound and input can be checked before any pixel.

**As built (notes from Phase 4):**

- **Pacing and G10.** `QEACP_Frame` (one `Com_Frame`) runs only from
  `GPUView::update`. On Windows that is enough: D3D12's `GPUView::update` was checked
  to keep ticking while the window is minimised, so the Windows host has no fallback
  timer. The macOS display link stops when the window is minimised, ordered out or
  fully covered (G10), so the macOS host needs a fallback timer that keeps
  calling `QEACP_Frame` while the view is not updating (added in early Phase 7).
- `update` is capped at the display rate (G16), and so is `timedemo`.
- The null renderer is `code/eacp/tr_null.c`, a whole `refexport_t` linked
  statically. The window/GL half (`GLimp_*`, `tr_rhi_window.h`) arrived with 5a.
- Sound is Phase 3's `snd_makeasound.cpp` (the static library both clients link).
  `null/null_snddma.c` can't be linked beside the real sound system, because it also
  defines `S_RegisterSound` and friends. `snd_openal.c` stays in the build without
  `USE_OPENAL`, because `snd_main.c` calls its `S_AL_Init` stub. Both go in Phase 6.
- Keyboard and mouse gaps found on the way: G17, G18 and G19.

**Acceptance (`win`):**

- `ioquake3-eacp.exe +map q3dm1` boots, loads the map, plays sound, takes keyboard,
  mouse and gamepad input (bind checks in the console), and runs `timedemo` to
  completion with the null RHI.
- It links no SDL. Check with `dumpbin /dependents` here and `otool -L` on macOS.
- The SDL exe is unaffected.

### Phase 5: the eacp backend for renderergl2

Add `code/renderergl2/eacp/`: `tr_rhi_eacp.cpp` and one header per program family
(`GenericShader.h`, `LightAllShader.h`, `FogShader.h`, `DlightShader.h`,
`ShadowFillShader.h`, `PostShaders.h`, …) written in the EDSL. Use a **lazy pipeline
cache** keyed as in §4, warmed at `RE_EndRegistration`. Precompile the default config
with `EACP_SHADER_SET` so D3D12 does not compile HLSL mid-frame.

Steps, each gated (hash gate within the eacp build, perceptual gate against the GL
captures):

- **5a: frame and 2D (done; see "As built (notes from 5a)" below).**
  `RC_SET_COLOR`, `RC_STRETCH_PIC`, `texturecolor` + `generic`
  (no deforms), images and samplers, cinematics (`UploadCinematic`), the console,
  menus and fonts. **Acceptance:** the main menu and console render. Perceptual match
  to GL on menu frames.
- **5b: world, LDR, no FBOs (done on D3D12, and verified on Metal and Vulkan; see
  "As built (notes from 5b)" and "5b on Metal and Vulkan" below; fogpass and dlight
  landed here too).**
  `generic` and `lightall` with lightmap/vertex/vector
  light, BSP VAOs and the VAO cache through `StreamingBuffers`, all `GLS_*` blend and
  depth combinations, cull, polygon offset (decals), the depth-range weapon hack, sky
  and portals/mirrors (`R_MirrorViewBySurface` views). Q3 shader stages:
  tcGen/tcMod/deform/rgbGen/alphaGen as EDSL helpers, alpha test via `u_AlphaTest` →
  `discard`. **Acceptance:** `r_hdr 0 r_postProcess 0` frames match GL perceptually
  on the whole demo.
- **5c: models, the rest of dlights (done, on D3D12, Metal and Vulkan; see "As
  built (notes from 5c)" and "Integration of 5c/5d (cross-platform)" below).** (`fogpass` and `dlight` landed in 5b.) MD3
  vertex animation on the GPU (5b lerps on the CPU while gathering; two position
  streams: the EDSL has per-vertex slot 0 only, so read the second frame from an
  `InputBuffer` by `vertexId` or hand-write the `VertexLayout`, G12), MDR/IQM bone
  animation (no EDSL uniform arrays: bones in a `Uniform<InputBuffer>`, G11; bone
  indexes as `UByte4Norm` ×255, G12), `ForwardDlight` (lightall with a dlight), flares
  through an occlusion query instead of the depth readback (none on WebGPU, G14), and
  a check of 5b's portals and mirrors (`R_MirrorViewBySurface` views), which the 5b
  acceptance did not exercise.
- **5d: HDR pipeline (done, on D3D12, Metal and Vulkan; see "As built (notes from
  5d)" and "Integration of 5c/5d (cross-platform)" below).**
  `renderFbo` RGBA16F, MSAA + resolve, the depth prepass with
  `colorWriteMask::none`, `calclevels4x` auto-exposure, tonemap, gamma and overbright
  in the final blit, screenshots and `video` through `Texture::read`. **Acceptance:**
  default-profile perceptual match. The eacp hash gate is stable.
- **5e: sun shadows (done, on D3D12, Metal and Vulkan; see "As built (notes from
  5e)" below).** Four depth targets (the engine's own four FBOs, each with its
  dummy colour target), `shadowmask` with `sampleCompare`, `VPF_DEPTHCLAMP` (gap
  G1) in the generic program, and lightall's sun. Not `shadowfill` (it draws only
  `r_dlightMode 2`'s cube views, G31) nor the depth blur (`r_shadowBlur`, off by
  default: SSAO's programs, 5f).
- **5f: SSAO, cubemaps, pshadows, post FX** (done, on D3D12, Metal and Vulkan;
  split in two: 5f-A, SSAO, the depth blur, pshadows, sun rays, bokeh and
  greyscale, see "As built (notes from 5f-A)"; 5f-B, cubemaps and `r_dlightMode
  2`, see "As built (notes from 5f-B)"; merged in "Integration of 5f-A/5f-B
  (cross-platform)"). SSAO at quarter resolution with blurs.
  Cubemap capture into a cube render target with per-face passes and
  `generateMipmaps` (not sRGB on D3D12, not on WebGPU), used by `lightall` with box
  parallax (watch the 8-slot texture+sampler budget, G13). Pshadows, sun rays (an
  occlusion query; none on WebGPU, G14), bokeh and greyscale. Also `r_dlightMode 2`
  (G31, with `shadowfill`) and the sun's depth blur (`r_shadowBlur`, the
  `depthBlur` programs SSAO shares). The MSAA depth resolve and
  `RHI_CopyFramebufferToTexture`'s depth copy, which SSAO reads too, are done
  (5e).
- **5g: vanilla mode.** Non-goal (see "Non-goals" at the top).

**As built (notes from 5a):**

- **Layout.** `code/renderergl2/eacp/`: `tr_rhi_eacp.c` (the `tr_rhi.h` seam, C, sees
  `tr_local.h`), `tr_rhi_eacp.cpp` (the eacp side, C++), `tr_eacp_bridge.h` (plain C
  between them), `EacpShaders.h` (the EDSL programs), `RendererEacp.h` (what the
  view calls), `tr_glimp_eacp.c` (`GLimp_*` on the host window). CMake:
  `cmake/renderer_gl2_eacp.cmake` builds renderergl2 (minus `tr_extensions.c`,
  `tr_glsl_gl.c`, `tr_rhi_gl*.c`) plus those files as an OBJECT library linked into
  `ioquake3-eacp`; it is separate from `renderer_gl2.cmake`, so Phase 7's
  SDL-client guard on that file does not touch it. `QEACP_RENDERER=GL2|NULL`
  (default GL2) keeps `tr_null.c` selectable. `tr_rhi.h`'s debug-draw entry points
  are compiled out with `RHI_NO_DEBUG_DRAW`.
- **Uniforms come from the engine's cache.** Every GLSL program still goes through
  `GLSL_InitGPUShader`, but `RHI_CreateProgram` compiles nothing and
  `RHI_GetUniformLocation` returns 0 for every name, so `GLSL_SetUniform*` keeps
  every value in `shaderProgram_t::uniformBuffer`. The draw reads the cache. Programs
  are recognised by address: `tr.genericShader[]`, `tr.textureColorShader`, and
  unlit `tr.lightallShader[]`.
- **Unlit lightall is generic.** `CollapseStagesToGLSL` makes every colormap stage of
  a shader script lightall with no light type (the console, the menu backgrounds),
  and lightall marks every draw of a non-world entity, the 2D one
  included, `LIGHTDEF_ENTITY_VERTEX_ANIMATION`. Both are drawn with the generic EDSL
  program; `u_VertexLerp` (0 for anything not animated) is applied on the CPU while
  gathering. Lit and skinned variants were counted and skipped (lit is drawn since
  5b; skinned is 5c).
- **Geometry.** Every buffer has a CPU copy. A draw gathers the vertex range its
  indices reach into one interleaved `qeacpVertex_t` (position, two texcoords,
  colour, normal; GL's defaults for disabled attributes) and streams it with
  rebased `uint32` indices through `StreamingBuffers`. This is correct for any vao
  layout and cheap for 2D; 5b puts static geometry on the GPU once.
- **Generic in the EDSL.** The `#ifdef` permutations are uniforms: tcGen (texture,
  lightmap, environment, vector) by `select`, ModTexCoords' four affine+turbulence
  stages always (identity for programs without `USE_TCGEN_AND_TCMOD`), the three
  `u_AlphaTest` modes as one `alpha * x + y` against `setDiscardBelow`. No deforms,
  fog or RGBAGEN yet. Sampling is baked (G13): one compiled program per
  linear/nearest × clamp/repeat, built on first use.
- **Pipeline cache.** A 64-bit key: the `GLS_*` blend/depth bits (alpha test bits
  removed), program, sampling variant, cull, polygon offset and colour mask, in an
  `unordered_map`; a pipeline that fails to build is cached as null.
- **Conventions in one place.** Clip z is moved to [0, 1] in the C half on the MVP's
  third row; viewport and scissor rectangles flip from bottom-left to top-left in the
  C++ half; readback rows are reversed and BGRA becomes RGBA. Geometry is not
  flipped, and the counter-clockwise front face is GL's.
- **A frame target, not the drawable.** The engine draws into an offscreen BGRA8 +
  depth target at `vidWidth x vidHeight`, because GL's back buffer keeps its
  contents across passes (the 2D path never clears it) and `RB_ReadPixels` needs a
  texture to read. Passes open lazily; a full-scissor clear reopens the pass with a
  clear load op, a partial one draws a quad. `GLimp_EndFrame` submits; the view
  presents once per `render()` with a blit that stretches the target over the
  drawable and applies the gamma ramp (a 256x1 lookup) when hardware gamma is on.
- **The engine frame moved into `GPUView::render`.** The renderer needs the open
  `Frame`, which only `render(Frame&)` has, so `View::render` now runs
  `QEACP_Frame` between `Renderer::beginFrame` and `endFrame`, and `update` only
  polls input and follows a quit. The engine starts at the first render after the
  host has the window. Checked on `win-desktop`: `render` keeps running while the
  window is minimised on D3D12, so G10 stays closed on Windows. G21. On macOS
  and Linux the fallback timer steps the engine frame-less instead (Phase 7's
  as-built note).
- **Window size.** `r_mode` (not -2) resizes the window to the mode through
  `QEACP_Host_SetWindowSize`; `r_mode -2` takes the drawable's size. The view's
  sample count is 1 (the target is what is drawn into).
- **Capabilities.** `glRefConfig` is zeroed apart from VAOs and `uint32` VAO-cache
  indices; no FBOs, so `r_hdr`, `r_postProcess` and
  `r_ext_framebuffer_multisample` are forced to 0 and mips are built on the CPU.
  `glConfig.maxTextureSize` is 16384, because eacp has no query (G22). Cube maps and
  compressed textures are refused with a one-time warning (5b/5f).
- **Diagnostics.** `r_eacpLogDraws N` logs every draw of the next N frames
  (program, shader, texture, sampling, state bits, first vertex, uniforms), and
  dropped ones.
- **The gate.** `r_gateCaptureAll` (protected) captures every frame, not only world
  frames; `gate.ps1 menu LABEL [--exe ioquake3-eacp.exe]` captures the main menu and
  the console into `LABEL\menu` and `LABEL\console` (regression/README.md).

**Acceptance (5a, `win-desktop`, NVIDIA RTX 5070 Ti, D3D12):**

- Main menu (5 frames, GL `ioquake3.exe` vs `ioquake3-eacp.exe`, `--perceptual`):
  mean diff 2.18, 14.9% of pixels differ, max 255. The difference is the banner's
  animated flame shader and other wall-clock animation. On the static CD key screen
  (no q3key) the same comparison gives mean 0.002, max 1 on 0.5% of pixels, and
  frames with the blinking cursor give mean 0.022.
- Console (5 frames): mean 3.25, 47.8% of pixels differ, max 255. The console's
  background scrolls on wall-clock time, and the console text differs between the two
  runs (paths and version strings). Side by side, the frames match.
- The window presents what the target holds (checked with `PrintWindow` on the
  live window).
- SDL exe gate: `default` 800/800 frames identical to a capture made before 5a;
  `showcase` and `vanilla` 800/800 identical to the last Phase 4 captures.

**5a on Metal and Vulkan (5a integrated with Phase 7's bring-up).** The same menu
run everywhere: `gate.ps1 menu` on Windows, and on
macOS/Linux a shell twin of it (same autoexec and command line; there is no POSIX
gate script in the tree yet). Compared with `gate.ps1 compare --perceptual` on
`win` against the 5a captures (`p5a-menu-eacp`, `p5a-menu-gl`):

- **Windows** (`win-desktop`, D3D12): `QEACP_RENDERER=GL2` and `NULL` both build
  with no warnings. Menu against `p5a-menu-eacp`: mean 0.06, against
  `p5a-menu-gl` 2.19 (5a: 2.18). Console: 0.23 and 3.40 (5a: 3.25). Unchanged,
  exit 0.
- **macOS** (built on `macbook`, run on studio, Apple M4 Max, Metal): menu mean
  1.65 against the D3D12 capture, 1.34 against GL; console 10.7 and 10.8.
- **Linux** (`linux`, Apple M1 Max, Vulkan via Asahi, under a headless
  `kwin_wayland --virtual` because the desktop session was locked): menu mean
  0.89 against D3D12, 1.96 against GL; console 14.0 and 13.4.
- The higher numbers are wall-clock animation, not the backends: the console's
  scrolling background and its text (paths, version) above row 225, the banner
  flames in the menu's top 120 rows. Below the console the frames are the
  same: against D3D12, max 1, mean 0.005 on both Metal and Vulkan, and Metal
  against Vulkan is identical there. No y-flip, clip-z or format fix-ups were
  needed in the RHI for either backend.
- Found and worked around on Linux: G24 (a crash on quit through the display
  link's tick, exit code 2).

**As built (notes from 5b, on top of the 5a + Phase 7 integration):**

- **Programs.** `EacpShaders.h` now has `GenericProgram`, `LightAllProgram`,
  `FogPassProgram`, `DlightProgram` and `TextureColorProgram`; the stage arithmetic
  they share is in `EacpShaderStages.h` as free functions (`deformPosition` in the
  generic and the fog/dlight dialects, `genTexCoords`, `modTexCoords`, `calcColor`,
  `calcFog`, `lightAttenuation`, `calcSpecular`, `roughnessFrom`). Fogpass and dlight
  (strictly 5c) came along because q3dm7 has fog and they are a few lines on top of
  the shared helpers.
- **Variants are C++ flags, values are uniforms.** What the GLSL `#define`s switch
  becomes a variant bit the program's `define()` branches on: generic deform,
  rgbaGen and fog; lightall light type, model matrix, fast light, normal map,
  specular map, deluxe map, deluxe specular, PBR and the gloss type (from the same
  cvars `GLSL_InitGPUShaders` reads). tcGen/tcMod stay uniform-driven (5a), and so
  does every run-time value, `r_deluxeSpecular`'s too (G15). Program variants are
  made on first use, keyed by (program, variant bits, sampling); the pipeline key
  is GLS bits 0-18, program 20-22, sampling 23-24, cull 25-26, polygon offset 27,
  colour mask 28-31, variant bits 32-43. The q3dm7 demo builds 13 program variants
  and 25 pipelines.
- **Lit lightall.** Recognised by address like the rest; its uniforms come from the
  cache, plus `r_deluxeSpecular` as `lightInfo.y`. Five textures (diffuse, lightmap,
  normal, deluxe, specular) as `Uniform<Texture2D>`s: the lightmap and deluxe map
  sample linear-clamp, the others with the diffuse texture's sampling. The
  shadow-map (sun) and parallax bits are drawn without the feature (5e/5f); there
  is no sun and no `r_parallaxMapping` in the default profile.
- **Geometry.** `r_vaoCache` is 0 by default, so the world goes through `tess` every
  frame; there are no world VAOs. Three paths: a `VAO_USAGE_STATIC` vao (single-
  frame MD3, IQM) is converted to `qeacpVertex_t` once and kept as two GPU
  `Buffer`s (`QEacpR_GeometryDefine`), redone when a buffer's generation (bumped by
  every write) or the vao's layout changes; dynamic geometry is gathered and
  streamed as in 5a; and the stages of one tess flush after the first reuse the
  stream the first wrote (same vao, buffer generations, enabled attributes, index
  range, lerp, frame offsets and frame serial). Over the demo: 16976 static, 36543
  streamed and 6792 reused draws. `r_eacpStaticVaos 0` streams everything.
- **MD3 frames.** `RB_SurfaceVaoMdvMesh` points position, normal and tangent (and
  the second set) at the frames by `RHI_SetVertexAttrib`'s `extraOffset` even with
  vertex array objects. 5a ignored it (every animated model was drawn in frame 0);
  the backend now keeps the offsets per vertex buffer, as a GL vao remembers them,
  and the gather reads through them. A model with frame offsets is never static.
- **Mipmapped textures.** 5a created every texture with the pixel-pointer
  constructor and null pixels, which eacp refuses when `mipLevels` is set (G30):
  every mipmapped texture was invalid and drawn white. Menus have no mipmapped
  images, so 5a never showed it. They are now made from an empty subresource list,
  every level left to the engine's uploads.
- **EDSL notes.** `float2/3/4(...)` need at least one handle among the arguments;
  an all-literal vector goes through `constant()`. Ternaries between handle types
  are written as an assignment in an `if`.

**Acceptance (5b, `win-desktop`, NVIDIA RTX 5070 Ti, D3D12, with the Phase 7
host changes in):**

- GL (`ioquake3.exe`) against eacp (`ioquake3-eacp.exe`), both with `r_hdr 0
  r_postProcess 0`, every frame of the demo (`r_gateCaptureEvery 1`,
  `--perceptual`): 800 pairs, average mean diff 0.20, average 18.2% of pixels
  differing, worst max 201 (10 frames with a max over 128, 419 between 65 and 128,
  371 at 64 or under). Worst mean 0.86 (frames 243 and 266-272, over the lava:
  60% of pixels differ by a little). The differences are CPU against GPU mips and
  filtering on the floors and lava, animated (wall-clock) flame and item
  sprites, single-pixel edges, and the small HUD model icons. Side by side the
  frames match.
- eacp hash gate: two eacp captures 800/800 identical.
- SDL exe gate: `default`, `showcase` and `vanilla` 800/800 identical to
  `p5a-def`, `p5a-showcase` and `p5a-vanilla`.
- Menu and console against `p5a-menu-eacp`: mean 0.06 and 1.09 (wall-clock
  animation and the console's version text).
- Time: `timedemo` is still capped at the display rate (G16), now 61.7 fps on
  `win-desktop` (GL with the same cvars: 882 fps). `com_speeds` backend
  time averages 1.75 ms per frame with static vaos and 1.82 ms without
  (millisecond-granular counters, so only indicative).

**5b on Metal and Vulkan.** The gate demo with `r_hdr 0 r_postProcess 0
r_gateCaptureEvery 1`, captured with the new `regression/gate.sh` (the POSIX
twin of `gate.ps1`; its `compare --perceptual` gives exactly `gate.ps1`'s
numbers on `p5b-eacp1` against `p5b-gl`: 0.200, 18.22%, worst max 201,
10/419/371). The demo is the Q3A demo pak's q3dm7 everywhere, so the Windows
captures (`p5b-gl`, `p5b-eacp1` on `win`) compare directly. Built on branch
`phase5b-unix`, since merged.

- **macOS** (built and run on `macbook`: M5 Max, Metal, a `QEACP_PLATFORM=BOTH`
  build, screen locked, which Metal does not mind): two captures 800/800
  identical, 801 timedemo frames at 119 fps (the 120 Hz display, G16). Against
  the SDL/GL `ioquake3.app` on the same box (`r_hdr 0 r_postProcess 0`):
  average mean diff 0.199, 19.7% of pixels differing, worst max 253 (21 frames
  over 128, 373 between 65 and 128, 406 at 64 or under), worst mean 0.78
  (frame 268, the lava). That is 5b's D3D12-against-GL result (0.200, 18.2%,
  worst mean 0.86 on the same frames).
- **Linux** (`linux`: M1 Max, Vulkan via Asahi, an EACP-only build, under a
  headless `kwin_wayland --virtual --no-lockscreen` because the KDE session
  was locked): two captures 800/800 identical (after the host fix below), 801
  frames at 60 fps. There is no GL client on the box (no SDL2 development
  files), so its GL reference is macOS's (same architecture, same QVMs):
  average mean 0.200, 19.7% of pixels, worst max 253, worst mean 0.78 (frame
  268).
- **Vulkan against Metal**: average mean diff 0.003, 0.19% of pixels, worst
  mean 0.008. The worst max (180, and 28 frames over 128) is one or two
  pixels on an edge; the rest is ±1 rounding scattered over the world.
- **Against the Windows captures**: Metal against D3D12 0.136 (18.0% of
  pixels), Vulkan against D3D12 0.134; against Windows GL 0.299 and 0.298. The
  outliers are frames 356-366 (worst mean 6.5, frame 363), where a bot's
  animation pose differs. macOS GL against Windows GL has the same outlier
  (0.179 on average, worst mean 6.54 at frame 363), and Metal and Vulkan
  match each other there, so it is arm64 against x86_64, not a backend (G51).
  The rest is ±1 filtering differences between the GPUs over the whole world.
- **No Metal- or Vulkan-specific renderer fixes were needed**: nothing in
  `code/renderergl2/eacp/` changed. Two fixes outside it:
  - CMake: in a `BOTH` build the eacp exe linked SDL2 (and on macOS the OpenGL
    framework) through `RENDERER_LIBRARIES`, which `renderer_gl2_eacp.cmake`
    passed on whole. The `.app` has no `libSDL2-2.0.0.dylib`, so it would not
    start (`dyld: Library not loaded`). `QEACP_RENDERER_GL2_LIBRARIES` now
    drops both; `otool -L` shows no SDL or OpenGL. (A Windows `BOTH` build
    gets the same list; not checked there, where `SDL2.dll` sits beside the
    exe anyway.)
  - Host (`code/eacp/in_eacp.c`): on Wayland the renderer's first window
    resize to the mode (640x480) did not stick (G50); `IN_Frame` saw the
    window differ from `vidWidth` and ran a `vid_restart` a second later, in
    the middle of the timedemo: the hash count restarted, 765-772 frames
    instead of 800, and two runs disagreed. With a fixed `r_mode`, which
    draws at the mode's size and stretches it over the window anyway,
    `IN_Frame` now asks for the mode's size again instead of restarting; only
    `r_mode -2` restarts. Metal's hashes are unchanged by it.
- Also seen: a `kwin_wayland --virtual` started without `--no-lockscreen`
  locks itself; the display link then stops and the G10 fallback timer steps
  frame-less frames (black, and not hashed). The README says to pass it.
- Menu (`gate.sh menu`, `macbook`): Metal against GL mean 5.6 (menu) and 4.2
  (console), all in the banner's flames and the console's background
  (wall-clock animation; this display runs at 120 Hz, the GL capture at
  `com_maxfps 60`). The rest of the menu matches. Vulkan's menu run captured
  its 10 frames and exited 0.
- Since verified: a Windows build of the two fixes (the 5c/5d integration's
  `BOTH` build, `dumpbin`). Moot: Metal on studio (macOS work runs on `macbook`).
  An unlocked KDE session and X11 are in the remaining work (top).

**As built (notes from 5d, on top of 5b; built on branch `phase5d`, since merged):**

- **Capabilities.** `glRefConfig` now reports FBOs, blits, multisampling (when the
  device has 2, 4 or 8 samples), float textures and `maxRenderbufferSize` 16384,
  and 5a's forced `r_hdr 0`, `r_postProcess 0` and
  `r_ext_framebuffer_multisample 0` are gone. Kept off until their step, forced at
  `RHI_InitCapabilities`: `r_forceSun 0` (5e), `r_ssao 0`, `r_cubeMapping 0`,
  `r_drawSunRays 0`, and `r_shadows 4` becomes 1 (5f). `r_sunlightMode` is left
  alone, because it also decides how `CollapseStagesToGLSL` merges lightmap stages
  and GL runs with it on; a map with a `q3gl2_sun` still gets no sun shadows (its
  shadow programs are skipped, lightall ignores the shadow map).
- **An FBO is a render-target texture.** `RHI_*Framebuffer*` (the RENDER TARGETS
  section of `tr_rhi_eacp.c`) keep a record per FBO (`FBO_t::frameBuffer` = index
  + 1): colour attachment 0, an image or a renderbuffer (a texture slot of its
  own), and the depth. A colour image becomes an eacp render target
  (`QEacpR_TextureDefineTarget`) the first time an FBO draws into it, always with a
  depth plane; a 1x1 image filled before that (the `*calcLevels` family) keeps a
  CPU copy of its texels and is re-uploaded, and a target given contents is not
  cleared by its first pass (otherwise new targets start black, colour and depth,
  for repeatable runs). A `GL_DEPTH_COMPONENT*` image is not a texture: it is the
  depth plane of the first target it was attached beside, and an FBO attaching it
  beside another colour image draws with that plane through
  `RenderPassDescriptor::depthTarget` (`tr.screenScratchFbo` shares
  `tr.renderDepthImage` with `tr.renderFbo` that way). Formats: `GL_RGBA16F` →
  `RGBA16Float`, `GL_R32F` → `R32Float`, the rest RGBA8 (G23); uploads into a half
  target are converted on the CPU (round to nearest even).
- **The bound target.** `QEacpR_BindTarget` replaces "the frame target" in the C++
  half: passes open on the bound target (the frame target, still BGRA8, being the
  GL window), viewport and scissor flip against its height (GL's scissor outlives
  the FBO it was set for, so it is clamped to the target and an empty one draws
  nothing), `ReadPixels` reads it (RGBA16F converted to bytes as glReadPixels
  does), and the pipeline key gets the target's format and sample count at bits
  44-47 (and the program's high bits at 48-51). The clear quads and the blit
  pipelines are keyed the same way.
- **Multisampling** is the target's `sampleCount`: the MSAA `tr.renderFbo`'s
  renderbuffer is a multisampled target, which eacp resolves into itself at the
  end of every pass, so the "resolve" into `tr.msaaResolveFbo` is an ordinary
  blit of the resolved picture. Depth blits (the MSAA depth resolve, which only
  SSAO, the sun's mask and the flares' depth readback read) are skipped.
- **`glBlitFramebuffer`** (`QEacpR_BlitTarget`) is a draw: a clip-space quad over
  the destination box with the source box as eacp texture coordinates (`t = 1 -
  y / height`), nearest or linear (`CopyProgram`, two variants), clipped by the
  scissor `FBO_FastBlit` sets, leaving the window bound as GL's does. A 2:1 linear
  blit is GL's 2x2 average (RB_ToneMap's downsampling chain).
- **Sampling a render target with GL coordinates** is flipped by a `texFlip`
  uniform (`t * x + y`, `(-1, 1)` when the diffuse texture is a target): on
  texturecolor (`FBO_Blit`'s default) and on the two new programs in
  `EacpPostShaders.h`, `ToneMapProgram` (tonemap_fp: auto-exposure from the
  levels map, filmic curve, the dither on GL's `gl_FragCoord` rebuilt from the
  target's height) and `CalcLevelsProgram` (calclevels4x, the first pass, and the
  16-tap pass the engine no longer uses). `USE_PBR` is a variant bit of both.
  Recognised by address (`tr.tonemapShader`, `tr.calclevels4xShader[]`), the
  levels map from `TB_LEVELSMAP`.
- **The depth prepass** needed nothing new: the depth-fill draws are generic or
  lightall with `RHI_SetColorMask(0, 0, 0, 0)`, already in the pipeline key as a
  `colorWriteMask` of none. The prepass depth and the main pass's agree with
  `LessEqual` (no z-fighting in the captures).
- **Mips on the GPU.** With FBOs the engine uploads level 0 and calls
  `RHI_GenerateMipmaps`, now `Frame::generateMipmaps` (in order with the uploads
  on the frame's recording; a `CommandBuffer` when no frame is open, G21). This is
  GL's path too, and is why the `r_hdr 0` comparison against GL dropped from a mean
  of 0.20 (5b, CPU mips) to 0.004.
- **Screenshots, `video`.** `screenshot`, `screenshotJPEG` and `video` run while
  `tr.renderFbo` (RGBA16F) is bound and read it, as on GL; the gate reads the
  frame target after `RB_PresentToScreen`. Two screenshots in one frame write one
  file (the engine's static file name in `R_TakeScreenshot`, GL too).
- **Not done (later steps):** depth readback (flares: done in 5c with occlusion
  queries), depth-only targets, depth clamp and the shadow programs (5e, G1, G40), cube
  targets, SSAO, sun rays, bokeh, greyscale (`tr.greyscaleShader` is skipped, so
  `r_greyscale` shows nothing changed) (5f). The `RHI_CopyFramebufferToTexture`
  depth copy (direct-to-window prepass, read only by SSAO and the sun's mask) is a
  no-op.

**Acceptance (5d, `win-desktop`, NVIDIA RTX 5070 Ti, D3D12):** every frame of the
demo (`r_gateCaptureEvery 1`, `--perceptual`), captures in
`C:\Data\QuakeEACP-captures\desktop-b3fdcl1\p5d-*`:

- **Default profile** (HDR, tonemap, auto-exposure, depth prepass), GL
  `ioquake3.exe` (`p5d-gl`) against eacp (`p5d-eacp1`): 800 pairs, average mean diff
  **0.007**, average 1.97% of pixels differing, worst frame mean 0.03 (frames
  258-269 over the lava, 6.8% of pixels by a little), worst max 189 (single
  pixels). Auto-exposure follows GL's from the first frame (frame 0 brightness
  29.66 on both).
- **eacp hash gate:** `p5d-eacp1` against `p5d-eacp2`, 800/800 identical (cold
  process starts, so auto-exposure begins from the same state).
- **`r_hdr 0 r_postProcess 0`** against `p5b-gl`: average mean diff 0.004 (5b:
  0.20), 1.19% of pixels, worst max 200 on 9 frames.
- **MSAA** (`r_ext_framebuffer_multisample 4`, not in the default profile), GL
  against eacp: average mean diff 0.085, worst frame mean 0.22; MSAA moves both
  executables by the same amount (mean 0.275 on eacp, 0.277 on GL against their
  no-MSAA captures).
- **SDL exe gate:** `default`, `showcase` and `vanilla` 800/800 identical to
  `p5b-def`, `p5b-showcase` and `p5b-vanilla`.
- **Screenshots** in the eacp exe: `screenshot` (TGA), `screenshotJPEG` and a
  `video` AVI from a demo run (`p5d-shots-eacp`, GL's in `p5d-shots-gl`), the right
  way up and in the right colours.
- Menu and console against `p5a-menu-eacp`: mean 0.14 and 0.28 (wall-clock
  animation).
- Time: still capped at the display rate (G16), 61.7 fps.

**As built (notes from 5c):**

- **Side buffers read by `vertexId` (G11, G12).** An animated static vao is put on
  the GPU once (the 5b static copy, frame 0, no frame offsets) plus a storage
  `Buffer` beside it (`QEacpR_GeometryDefineExtra`), which the vertex shader reads
  through a `Uniform<InputBuffer>` at `vertexId()` (`EacpShaderAnimation.h`). Static
  geometry is drawn with its own indices and no base vertex, so `vertexId()` is the
  vao's vertex number on every backend. The vertex format (`qeacpVertex_t`) and
  slot 0 are unchanged, and a draw of the same vao that does not animate (dlight,
  fog without the bit) reads the same copy.
- **MD3.** The side buffer holds every frame: position, normal and tangent as
  three float4s per vertex per frame, read as the GL vertex puller reads them.
  The draw passes the two frames (from the `RHI_SetVertexAttrib` frame offsets,
  as `frame * vertices`) and `u_VertexLerp` in an `animation` float4; the shader
  mixes them as `a + (b - a) * lerp`, the CPU gather's spelling, and the two
  paths agree bit for bit. New variant bits `QEACP_GENERIC_VERTEXANIM`,
  `QEACP_LIGHTALL_VERTEXANIM`, `QEACP_FOG_VERTEXANIM`. The 5b CPU lerp stays:
  `r_eacpGpuAnimation 0` (latched) or `r_eacpStaticVaos 0`.
- **IQM.** `glslMaxAnimatedBones` is now `QEACP_MAX_BONES` (128) when
  `r_eacpGpuAnimation` is on, so the engine takes its GPU path
  (`RB_IQMSurfaceAnimVao`). The side buffer holds each vertex's four bone indexes
  and four weights as floats: two float4s, not the brief's `UByte4Norm` ×255
  vertex attribute, because the side buffer leaves the vertex format alone. The
  bone matrices come from the uniform cache (`UNIFORM_BONEMATRIX`), become three
  rows each and are streamed per draw through a Vertex-usage `StreamingBuffers`
  bound as a storage buffer: a Storage-usage one would be device memory with
  staged copies. The shader blends the rows by the weights and transforms
  normals and tangents by the cofactor matrix, as `lightall_vp` does
  (`*_BONEANIM` bits). With `r_eacpGpuAnimation 0` the engine skins on the CPU
  into `tess`. A skinned draw that cannot take the static path is dropped
  (counted as skipped); that happens only with `r_eacpStaticVaos 0` and GPU
  animation on. A bug found on the way: `tr_glsl.c` defines `USE_MODELMATRIX`
  for bone-animated lightall too, and 5b set the model-matrix bit only for the
  vertex-animation one, so skinned normals stayed in model space.
- **MDR** is skinned on the CPU into `tess` by gl2 even on GL (it has no GPU path),
  so there is nothing to port. There is no MDR in the demo data to try it on.
- **Flares through occlusion queries.** New RHI call `RHI_TestDepths(count, xy,
  depths, visible)`: `RB_RenderFlares` collects every flare of the view
  (`RB_TestFlareDepths`) and asks once. GL returns `qfalse` and `RB_TestFlare` reads
  the depth back as before. eacp (`QEacpR_TestDepths`) ends the pass, opens a
  probe pass on the same target with `DepthAction::Resume`, draws one scissored
  1-pixel quad per flare at the flare's depth (LessEqual, no colour or depth
  writes) inside a `SampleCount` occlusion query, flushes the frame and reads
  the results: one submission and wait per view with flares, not per flare.
  Before this the RHI's depth readback returned 1.0, so every flare was
  "visible". No occlusion queries on WebGPU (G14): the backend would decline
  and flares would fall back to the readback.
- **`ForwardDlight`** (`r_dlightMode 1`): lightall with `USE_LIGHT_VECTOR`, which
  5b's `LightAllProgram` already drew; nothing to add. `r_dlightMode 2` needs the
  dlight cube shadow maps (FBOs, 6 views per dlight), so the eacp backend
  latches it to 1 with a warning (G31).
- **Portals.** q3dm7's portal (the `misc_portal_surface` in front of the
  `portal_sfx` ring) renders its camera view through `R_MirrorViewBySurface` as
  GL does; nothing to fix. The demo maps have no mirror, so mirrors are
  unchecked (they are the same path with a reflected view).
- **Gate `scene` subcommand** for targeted captures: `regression\scenes\NAME.cfg`
  run on a `devmap` server under `fixedtime 16` (deterministic game time, so GL
  and eacp capture the same moment) with `r_gateCapture` toggled around the
  frames to keep (README, "Targeted scenes"). Scenes: `md3lerp`, `iqm` (test model
  outside the repo, `--assets`), `portal`.

**Acceptance (5c, `win-desktop`, NVIDIA RTX 5070 Ti, D3D12; `r_hdr 0
r_postProcess 0` throughout):**

- Default gate, every frame, GL (5b's `p5b-gl`) against eacp: 800 pairs, average
  mean diff 0.200, worst max 201, the same as 5b. eacp twice: 800/800 identical.
  eacp with `r_eacpGpuAnimation 0` against 1: 799/800 identical, the other frame
  (364) differs by at most 1 level.
- SDL exe: `default`, `showcase`, `vanilla` 800/800 identical to `p5a-def`,
  `p5a-showcase`, `p5a-vanilla`.
- Flares (`r_flares 1`): GL against eacp 0.200 average mean (the no-flare
  baseline); flares on against off move the frames by 0.135 on GL and 0.134 on
  eacp, i.e. eacp draws the same flares, now occluded.
- `r_dlightMode 1`: GL against eacp 0.200 (dlights move GL's frames by 0.294 over
  `r_dlightMode 0`). `r_dlightMode 2` on eacp is identical to 1 (800/800).
- Scenes (5 frames each, GL against eacp): `md3lerp` 0.155, `iqm` 0.155,
  `portal` 0.047 average mean diff; on eacp, GPU against CPU animation: `md3lerp`
  identical (max 0), `iqm` mean 0.001 (max 4). The 0.155 is the world around the
  model (the same mips and filtering differences as the gate); the model itself
  matches.

**Integration of 5c/5d (cross-platform)** (branch `phase5-int2`: `main` +
`phase5b-unix` + `phase5d` + `phase5c`, merged into `main`):

- **Merge.** The pipeline key is now: bits 0-18 `GLS_*`, 20-22 the program's low
  bits, 23-24 sampling, 25-26 cull, 27 polygon offset, 28-31 colour mask, 32-47
  the program's variant bits (16: 5c's `*_VERTEXANIM`/`*_BONEANIM` take lightall
  to 13), 48-51 the bound target (5d: format code, log2 samples), 52-55 the
  program's high bits (a `static_assert` that `QEACP_PROGRAM_COUNT` fits 7 bits);
  56-63 free. 5d had put the target at 44-47, inside 5c's variant field. The
  program enum is 5d's (5c added variant bits, no programs). `QEacpR_TestDepths`
  (5c's flare probes) now probes the bound target, not the frame target: with
  HDR on the flares are tested while `tr.renderFbo` (RGBA16F, multisampled with
  MSAA) is bound, so the probe pipeline is keyed by target signature (format,
  sample count), the pass borrows the target's depth plane (`depthTarget`), and
  the scissor flips against the target's height. 5c's animated draws needed
  nothing: they go through `pipelineFor`, which already takes the target.
  `gate.sh` has `scene` (and `--assets`), as `gate.ps1`.
- **eacp pin.** `cmake/Eacp.cmake` pins `EACP_GIT_TAG` to `43de65c4` (develop, #471,
  which 5c and 5d were built and accepted against; it has
  `eacp::GPU::halfToFloat`, which 5d needs). An existing build cache keeps its
  old value (`develop`): reconfigure with `-DEACP_GIT_TAG=...`.
- **Windows** (`win` build, `win-desktop` RTX 5070 Ti D3D12, every frame,
  `int2-*` in `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\`): default HDR profile
  GL against eacp average mean 0.007 (worst max 189), as 5d; eacp twice 800/800;
  against `p5d-eacp1` 798/800 (frames 83 and 175 by 1 level: GPU animation,
  `r_eacpGpuAnimation 0` gives the same two); `r_hdr 0 r_postProcess 0` against
  `p5b-gl` 0.004; SDL exe default (= `p5d-def`, `p5d-gl`), showcase, vanilla
  800/800 against `p5d-*` and `p5b-*`; MSAA (`r_ext_framebuffer_multisample 4`)
  against `p5d-gl-msaa` 0.085 (5d: 0.085); flares on against off 0.155 on both GL
  and eacp, GL against eacp with flares 0.007, and the same with MSAA (0.157), so
  the probes work on the HDR and MSAA targets; `r_dlightMode 1` GL against eacp
  0.007; scenes with `r_autoExposure 0` (G52), GL against eacp: `md3lerp` 0.004,
  `iqm` 0.004, `portal` 0.005, with MSAA 0.040, 0.043, 0.066; GPU against CPU
  animation `md3lerp` identical, `iqm` 0.001 (max 5), `portal` identical. Menu
  against `p5d-menu-eacp` 0.20 and 1.69 (wall-clock animation). `dumpbin
  /dependents ioquake3-eacp.exe`: no `SDL2.dll`, no `OPENGL32.dll` (5b-unix's
  CMake change in a Windows `BOTH` build). `r_ext_multisample 4` changes nothing
  with FBOs on (800/800 against no MSAA), as on GL.
- **macOS** (`macbook`, M5 Max, Metal, `BOTH` build; GL is the SDL
  `ioquake3.app` on the same box): HDR twice and LDR twice 800/800; HDR GL against
  Metal **0.002** (0.36% of pixels), LDR 0.000 (0.11%; 5b's mips made it 0.199);
  against the Windows eacp capture 0.201 (HDR) and 0.182 (LDR), worst frames
  356-366 (G51). MSAA GL against Metal 0.080, MSAA against none 0.277 on Metal and
  0.279 on GL: eacp's resolve-into-self works on Metal. Flares on against off
  0.153 on both, GL against Metal with flares 0.002; `r_dlightMode 1` 0.002.
  Scenes: GPU against CPU animation `md3lerp` identical, `iqm` 0.001 (max 5); GL
  against Metal with `r_autoExposure 0`: `portal` 0.003, `md3lerp` 0.279 and
  `iqm` 0.275 (G52: a time-animation phase, not the model). Menu 5.6, console
  4.1 (G16's 120 Hz wall clock, as 5b). `otool -L`: no SDL, no OpenGL.
- **Linux** (`linux`, M1 Max, Vulkan, EACP-only build, headless `kwin_wayland
  --virtual --no-lockscreen`; GL reference is macOS's): HDR twice and LDR twice
  800/800; HDR GL against Vulkan 0.004, LDR 0.003; Vulkan against Metal 0.003
  (both); against Windows eacp 0.199 and 0.181 (G51). MSAA GL against Vulkan
  0.080, MSAA against none 0.277 (GL 0.279): resolve-into-self works on Vulkan.
  Flares on against off 0.153 (GL 0.153), with MSAA 0.155; `r_dlightMode 1`
  0.004. Scenes with `r_autoExposure 0`, GL against Vulkan: `md3lerp`, `iqm`,
  `portal` 0.002 each, with MSAA 0.040, 0.042, 0.063; GPU against CPU animation
  identical, identical-to-0.001, identical. Menu 2.4, console 5.1. `ldd`: no SDL,
  no libGL (Vulkan is loaded at run time).
- **No backend-specific fixes were needed** in `code/renderergl2/eacp/` beyond the
  merge itself (the key layout and the flare probes on the bound target).

**As built (notes from 5e; built on branch `phase5e`):**

- **What the sun is in renderergl2.** With `r_sunlightMode 1` (the default) and a
  sun (a map's `q3gl2_sun`, or `r_forceSun 1`, now no longer forced off), the main
  view (`VPF_USESUNLIGHT`) is preceded by up to four cascade views
  (`R_RenderSunShadowMaps`: `VPF_DEPTHSHADOW | VPF_DEPTHCLAMP | VPF_ORTHOGRAPHIC`)
  into `tr.sunShadowFbo[0..3]`, whose depth is `tr.sunShadowDepthImage[]`
  (`r_shadowMapSize` 1024; the last cascade is redrawn only when the sun moves).
  Those views are **only a depth fill**, drawn by the generic programs (unlit
  lightall included) with a colour mask of none, as the 5d prepass; `shadowfill`
  (`tr.shadowmapShader`) is not involved: it draws only the `VPF_SHADOWMAP` cube
  views of `r_dlightMode 2` (G31), so it is not written. After the main view's
  prepass, `shadowmask` draws the screen-space mask into `tr.screenShadowFbo`
  from the view's depth and the cascades, and lit lightall (`LIGHTDEF_USE_SHADOWMAP`)
  reads it at its own pixel.
- **Depth clamp (G1).** `glRefConfig.depthClamp` is reported (GL 3.2 has it, so GL
  draws the cascades with it; without it `R_RenderSunShadowMaps` would pull each
  cascade's near plane 8192 units back, a different picture). `RHI_SetDepthClamp`
  is tracked, and generic draws while it is on get `QEACP_GENERIC_DEPTHCLAMP`: the
  vertex leaves at clip z = w/2 (inside eacp's [0, w], so neither plane clips it),
  (z, w) is interpolated, and the fragment writes `clamp(z / w, 0, 1)` with
  `setFragmentDepth`. Both are perspective-correct, so the ratio is the depth the
  rasteriser would have made, clamped: GL's depth clamp exactly. No eacp change.
- **Depth planes that are read (G40).** A target holding a depth image's plane
  (5d's `depthOwner`: the sun FBOs' dummy RGBA8 renderbuffers, `tr.renderImage`
  for `tr.renderDepthImage`) or a depth renderbuffer (the MSAA `tr.renderFbo`) is
  made with `sampleableDepth` (`QEacpR_TextureDefineTarget`'s new argument; a
  multisampled one only where `Device::supportsMultisampledSampleableDepth`, and
  eacp then resolves its depth into a single-sampled twin each pass). The frame
  target is always sampleable. A depth image no FBO draws into
  (`tr.renderDepthImage` with `r_hdr 0`) gets a plane of its own: its slot as an
  RGBA8 target whose colour nothing reads, as GL's depth-only FBOs carry a dummy
  colour buffer.
- **Depth copies** (`QEacpR_CopyDepth`, `DepthCopyProgram`): a full-plane quad that
  samples the source plane (`Uniform<TextureDepth2D>`, nearest) and writes it as
  the fragment's depth into the bound target's plane (colour mask none, depth
  `Always`, the plane cleared rather than loaded on the way in). Two callers, both
  5d placeholders: `RHI_BlitFramebuffer` with `GL_DEPTH_BUFFER_BIT` (the MSAA
  depth resolve, `tr.renderFbo` into `tr.msaaResolveFbo` after the prepass) and
  `RHI_CopyFramebufferToTexture` of a depth image (the prepass on the window with
  `r_hdr 0` and no MSAA, into `tr.renderDepthImage`). Both are skipped when
  nothing will read the depth (no sun on the view, no SSAO), so the default
  profile without a sun draws nothing new.
- **`shadowmask`** (`ShadowMaskProgram` in `EacpPostShaders.h`, program 7,
  recognised by address): the view's depth on `TB_COLORMAP` and the cascades on
  `TB_SHADOWMAP..4` become `qeacpDraw_t::depthTextures` (the targets holding their
  planes), the four `sunShadowMvp`s (GL clip space, as the GLSL reads them; the
  stored depths are GL's window depth since the C half's clip z is [0, 1]), and
  the view vectors from the uniform cache. Variant bits: `r_shadowFilter` 1 and 2
  (3 and 9 PCF taps rotated per pixel) and cascades (`r_shadowCascadeZFar` != 0,
  else one map, cascade 3's). Depth planes are sampled at (s, 1 - t) of GL's
  coordinates (a target's row 0 is GL's top row). The cascade choice is selects,
  not branches, so the comparison samples stay in uniform control flow. Five
  depth textures, no other: inside G13's 8.
- **Lightall's sun** (`QEACP_LIGHTALL_SHADOWMAP`, and `PRIMARYLIGHT` for
  `r_sunlightMode 2`): the mask read at `fragmentCoordinate / vid size` (no flip:
  the mask and the fragment are both eacp rows), times `N.L` to the sun;
  `SHADOWMAP_MODULATE` darkens the light down to `u_PrimaryLightAmbient`, and the
  sun's own specular (plus its diffuse with the primary light) is added, as
  `lightall_fp.glsl`. Not with fast light (GL's program has no sun there either).
  A sixth texture, linear-clamp as the lightmap.
- **Variant masks and keys:** generic 6 bits (`0x3f`), lightall 15 (`0x7fff`),
  shadowmask 3 with fixed sampling; all inside the key's 16 variant bits.
- **Forced off, still:** `r_shadowBlur 0` (its `depthBlur` programs and
  `tr.hdrDepthImage` are SSAO's, 5f), next to 5d's `r_ssao 0`, `r_cubeMapping 0`,
  `r_drawSunRays 0`.

**Acceptance (5e)**, every frame of the gate demo (`r_gateCaptureEvery 1`,
`--perceptual`); the stock demo maps have no `q3gl2_sun`, so the sun is
`r_forceSun 1` (the engine's default sun, as the `showcase` profile sets). With
it the picture moves a lot (GL with the sun against eacp without: mean 15.8, 93%
of pixels), and the shadows land where GL's do:

- **Windows** (`win` build, `win-desktop` RTX 5070 Ti, D3D12; captures `p5e-*` in
  `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\`, GL references `p5e-gl-sun*`):
  - Sun, default profile (HDR), GL against eacp: average mean diff **0.022**,
    2.12% of pixels differing, worst frame mean 0.25 (frame 392; frames 384-395
    and 194-196, about 9% of pixels by a little: shadow edges), worst max 176.
  - Sun, `r_hdr 0 r_postProcess 0` (the window's depth copied into
    `tr.renderDepthImage`): **0.018**, 1.59%, worst frame 0.23 (392), max 164.
  - Sun with MSAA (`r_ext_framebuffer_multisample 4`, the MSAA depth resolve):
    **0.110**, 3.29%, worst 0.45 (392), max 245 (without the sun MSAA is 0.085
    against GL, so the sun adds about what it adds without MSAA).
  - eacp hash gate: two cold sun runs 800/800 identical; the default profile and
    `r_hdr 0 r_postProcess 0` without a sun are 800/800 identical to `main`'s
    captures (`p5e-base-eacp*`): nothing changes where there is no sun.
- **macOS** (`macbook`, M5 Max, Metal; GL is the SDL `ioquake3.app` there;
  `p5e-mac-*`): sun GL against Metal **0.017** (1.12%, worst 0.21 at 392), LDR
  sun 0.013 (0.91%), MSAA sun 0.103 (2.39%); without the sun 0.002 (HDR) and
  0.000 (LDR), as at the 5c/5d integration; two sun runs 800/800 identical.
- **Linux** (`linux`, M1 Max, Vulkan, headless KWin; the GL reference is
  macOS's; `p5e-vk-*`): sun GL against Vulkan **0.020** (1.17%, worst 0.25 at
  392), LDR sun 0.017 (0.99%), MSAA sun 0.104 (2.32%); without the sun 0.004
  (HDR) and 0.003 (LDR), as at the integration; Vulkan against Metal with the
  sun 0.007 (0.35%); two sun runs 800/800 identical.
- **Variants** (D3D12, GL against eacp, sun on): `r_sunlightMode 2` (the
  primary-light variant: the sun's diffuse in lightall too; it moves GL's own
  picture by 18.0 against mode 1) **0.024**; `r_shadowFilter 2` (nine taps)
  **0.017**; `r_shadowCascadeZFar 0` (one map, cascade 3's) **0.075**, worst 0.72
  at frames 358-363 (a bot close to the camera: self-shadowing speckle on the one
  coarse map, up to 25% of pixels by a level or two, the same picture to the eye).
- **Why it is not closer** (G53): the differences are a level or two along
  shadow edges, and the view weapon in the frames where the player stands on an
  edge. On D3D12 neither the PCF rotation (`r_shadowFilter 0`: 0.019) nor depth
  precision (D32F planes against GL's D24; emulating D24 in the shaders changed
  nothing measurable) accounts for it.

**As built (notes from 5f-A; built on branch `phase5f-a`):** 5f was split in two
parts built side by side: A (this: SSAO, `r_shadowBlur`, pshadows, sun rays,
bokeh, greyscale) and B (cubemaps and `r_dlightMode 2`, branch `phase5f-b`).

- **Program ids.** A's new programs take ids from 8 up, in order (`depthBlur` 8,
  `ssao` 9, `pshadow` 10, `bokeh` 11, `greyscale` 12); B numbers its own from the
  top of the key's range (`QEACP_PROGRAM_COUNT - 1`, 127) down, so the two merge
  without renumbering. The programs are in `EacpEffectShaders.h`, recognised by
  address (`EacpResolveProgram5fA` in `tr_rhi_eacp.c`), their uniforms from the
  engine's cache, as before.
- **What is no longer forced off:** `r_ssao`, `r_shadowBlur`, `r_drawSunRays` and
  `r_shadows 4` (`cg_shadows`, which is the cvar renderergl2's `r_shadows` reads:
  `cg_shadows 4` turns pshadows on). `r_cubeMapping 0` stays (B's).
- **The view's linear depth (`tr.hdrDepthImage`).** `RB_DrawSurfs` fills it with
  `FBO_BlitFromTexture(tr.renderDepthImage)`, a texturecolor blit whose *source
  is a depth image*. That is a texturecolor variant (`QEACP_TEXTURECOLOR_DEPTH`,
  `TextureColorDepthProgram`): the C half sees a depth image on `TB_COLORMAP` and
  passes the target holding its plane (`EacpDepthPlane`), sampled nearest at
  GL's (s, 1 - t). The variant bit is 0 for every other texturecolor draw, so
  their keys are unchanged. The depth it reads is 5e's (the MSAA resolve or the
  direct-to-window copy), which `EacpViewDepthIsRead` now also keeps for
  `r_drawSunRays` (the sun rays' FBO uses `tr.renderDepthImage`).
- **SSAO** (`SsaoProgram`): `ssao_fp.glsl` at quarter resolution, three Poisson
  taps rotated by the GLSL's coordinate-seeded angle, the slope test with
  `dfdx`/`dfdy`. **`depthBlur`** (`DepthBlurProgram`, four variants: vertical, and
  without the depth test): SSAO's two blurs and, with `r_shadowBlur 1`, the sun
  mask's. Both compute in GL's texture coordinates and only flip the reads, so
  the rotation and the derivatives see GL's numbers; `dFdy`'s sign flip cancels in
  the slope ratios (depth over texture coordinate). The SSAO multiply onto the
  view and the blurs' quads are the engine's own blits (texturecolor).
- **Pshadows** (`PshadowProgram`, `cg_shadows 4`): the 512x512 depth maps are G40's
  dummy-RGBA8 targets as the sun's (`tr.pshadowFbos[]`, filled by the generic
  programs like the cascades); `ProjectPshadowVBOGLSL` lays them over the world
  with USE_PCF and USE_DISCARD: four nearest taps of the plane tested against 1.0
  (GL filters it, but the test is against the far plane, so only the map's edge
  texels can differ), the discard a `setDiscardBelow` after the taps (uniform
  control flow), fixed sampling.
- **Sun rays and their occlusion query.** `glRefConfig.occlusionQuery` is reported
  when the device has them; the engine creates two queries (`tr.sunFlareQuery`)
  and reads the previous frame's, as on GL. `RHI_*OcclusionQuery` map a GL id to
  an eacp `OcclusionQueries` set of one: Begin ends the open pass, the next pass
  (the one `RB_DrawSun`'s quad opens, into `tr.sunRaysFbo`) names the set and
  counts into it, End ends that pass. `RHI_GetQueryResult` is `result(0)`, which
  waits for the frame that wrote it (always the previous one, so no stall in
  practice); a query whose Begin..End drew nothing (no sky in view) reads 0.
  `RHI_QueryResultAvailable` is always true. The radial blurs and the composite
  are texturecolor blits. No occlusion queries on WebGPU (G14): there
  `glRefConfig.occlusionQuery` is off and the engine draws the rays whenever the
  sun is in front of the view, occluded or not (untested).
- **Bokeh** (`BokehProgram`). `RB_BokehBlur` only runs when the refdef's
  `blurFactor` is non-zero, which only a mod's `refdefex_t` sets (no baseq3
  cgame does), so the shared engine has a new test cvar, **`r_forceBlurFactor`**
  (`CVAR_CHEAT`, default 0: the refdef's own value is used when the game passes
  one). Above 0.2 (blur > 2) the bokeh program runs; 0.004-0.2 are the engine's
  crossfades (texturecolor).
- **Greyscale** (`GreyscaleProgram`): `RB_DrawGreyscale`, only when a texture-backed
  `tr.renderFbo` exists (HDR or MSAA) and `r_greyscale` > 0. Its quad is in
  pixels and the vertex turns it into clip space with `r_FBufScale`, which GL's
  shader header prints with `%f`; the C half rounds it the same way.
- **Texture slots (G13):** SSAO 1, `depthBlur` 2, pshadow 1 depth, bokeh 1,
  greyscale 1.
- **Variant bits:** `depthBlur` 2 (`0x3`), texturecolor 1 (the depth source); the
  others none. Pshadow's sampling bits are fixed (0), like shadowmask's.
- **Counters:** `gfxmeminfo` prints the 5f-A draws (ssao, depthBlur, pshadow,
  bokeh, greyscale, depth blits) and the occlusion queries begun.

**Acceptance (5f-A)**, every frame of the gate demo (`r_gateCaptureEvery 1`,
`--perceptual`), GL against eacp with the same cvars, one feature at a time
(`--set` after the default profile, so `r_drawSunRays 1` overrides the gate's
pin). "Baseline" is the same pair without the feature: D3D12 0.007 (1.97% of
pixels), Metal 0.002 (0.36%), Vulkan against macOS's GL 0.004 (0.40%). How much
each feature moves GL's own picture is in brackets.

- **Windows** (`win` build, `win-desktop` RTX 5070 Ti, D3D12; captures `p5fa-gl-*`
  and `p5fa-eacp-*` in `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\`):
  - SSAO (`r_ssao 1`) [2.27, 40%]: average mean **0.168**, 20.2% of pixels, worst
    frame 0.63 (360; frames 358-366 by 0.6, 40-46% of pixels by a level or two),
    max 190: the per-pixel noise (G55); the two pictures are the same to the eye.
    With MSAA (`r_ext_framebuffer_multisample 4`): 0.350, 26%, worst 1.09 (360).
    With `r_hdr 0 r_postProcess 0`: 0.004 (SSAO is applied in `RB_PostProcess`,
    so neither draws it there; the passes still run).
  - Sun with `r_shadowBlur 1` (`r_forceSun 1`) [0.095 on top of the sun]:
    **0.012**, 2.40%, worst 0.06 (194; the sun alone is 0.022, 5e).
  - Pshadows (`cg_shadows 4`) [0.136, 0.31%, worst 9.3 at frame 596, against
    `cg_shadows 0`]: **0.007**, 1.97%, worst 0.03: the baseline.
  - Sun rays (`r_drawSunRays 1`) [0.137, worst 5.7 at frame 183]: **0.007**,
    1.97%; with `r_forceSun 1` as well 0.022 (the sun's 5e number).
  - Bokeh (`r_forceBlurFactor 0.3`, the bokeh program) [2.82, 91%]: **0.007**,
    2.09%; the crossfades (0.05 and 0.15) 0.007, 1.98% and 2.11%.
  - Greyscale (`r_greyscale 0.5`) [6.61, 96%]: **0.008**, 1.82%; `r_greyscale 1`
    0.008, 0.84%; `r_greyscale 1` with MSAA and `r_hdr 0` (MSAA's renderFbo is
    what draws it there) 0.123, 4.5%, worst 0.25 (MSAA's own baseline, 5d/5e:
    about 0.085-0.11).
  - eacp hash gate: the default profile, `r_hdr 0 r_postProcess 0` and the 5e sun
    are 800/800 identical to `main`'s captures (`p5e-eacp-def`,
    `p5e-eacp-def-ldr`, `p5e-eacp-sun1`); two cold runs with the sun and two with
    SSAO are 800/800 identical.
- **macOS** (`macbook`, M5 Max, Metal; GL is the SDL `ioquake3.app`;
  `p5fa-mac-*`): SSAO **0.068** (10.0%, worst 0.29 at 586; the feature moves both
  by 2.27), sun with `r_shadowBlur` **0.008** (1.33%, worst 0.05 at 392), pshadows
  0.002 (0.36%), sun rays 0.002 (0.36%; with the sun 0.017), bokeh 0.002 (0.37%),
  bokeh crossfade 0.002, greyscale 0.5 and 1: 0.002 and 0.003. The default,
  `r_hdr 0 r_postProcess 0` and the sun are 800/800 identical to `main`'s
  (`p5e-mac-eacp-*`); two cold runs with the sun and with SSAO 800/800.
- **Linux** (`linux`, M1 Max, Vulkan, headless KWin; the GL reference is macOS's,
  copied over; `p5fa-vk-*`): SSAO **0.128** (18.1%, worst 0.48 at 364), sun with
  `r_shadowBlur` **0.010** (1.41%), pshadows 0.004 (0.40%), bokeh 0.003 (0.44%;
  the crossfade the same), greyscale 0.5 and 1: 0.004 (0.37% and 0.19%); sun
  rays 0.118 (1.95%, worst 3.9 at 184): Vulkan draws them as D3D12 and Windows GL
  do, macOS's GL and Metal draw them weaker (G56). The default, `r_hdr 0
  r_postProcess 0` and the sun are 800/800 identical to `main`'s
  (`p5e-vk-*`); two cold runs with the sun and with SSAO 800/800.

**As built (notes from 5f-B; branch `phase5f-b`): cubemaps and `r_dlightMode 2`.**

- **Where renderergl2's cubemaps come from.** With `r_cubeMapping` on, the map
  load (`R_LoadBSP`) takes cubemap origins from an `env.json`, else the
  `misc_cubemap` entities, else **the `info_player_deathmatch` spawn points**.
  The demo maps have no cubemap entities and no `cubemaps/<map>/*.dds`, so q3dm7
  (the gate demo) gets 14 cubemaps from its 14 spawn points, all rendered at load
  by `R_RenderMissingCubemaps`: 6 views each (fov 90, `VPF_NOVIEWMODEL |
  VPF_NOCUBEMAPS`) into `tr.renderCubeFbo`, which `RB_BeginDrawingView`
  re-attaches to face N of `*cubeMapN` (RGBA8, 128², `r_cubemapSize`, a full
  chain), then `RHI_GenerateMipmaps` after each face. Every world surface takes
  its nearest cubemap (`R_AssignCubemapsToWorldSurfaces`), models
  `R_CubemapForPoint`. That is what was exercised: 84 face views at load, about
  11k draws into faces, and about 96k lightall draws reading a cube over the 800
  frames (the eacp counters in `gfxmeminfo`). No cubemap is redrawn per frame (the
  dynamic path in `RE_RenderScene` is `if (0)`), and `R_LoadCubemaps`' DDS path,
  `r_cubeMapping 1`'s `exportCubemaps` and `misc_cubemap`/`env.json` maps were not.
- **Cube targets.** A texture whose faces the engine allocates
  (`GL_TEXTURE_CUBE_MAP_POSITIVE_X + i`, level by level) is a cube target
  (`QEacpR_TextureDefineCube`: `TextureDescriptor::cube`, `renderTarget`,
  `mipLevels` with no pixels), made at its first use, with a depth plane only
  when an FBO draws into its faces (the cubemaps; `r_dlightMode 2`'s 32 shadow
  cubes, only ever copied into, have none: 512² × 6 × 4 bytes of depth each
  would be about 200 MB). An FBO with a cube face attached binds that face
  (`QEacpR_BindCubeFace`), a pass with a `ColorTarget::slice`
  (`beginMultiTargetPass`) whose depth is the same face of the cube's plane;
  re-attaching while bound rebinds, as GL draws into what is attached. The mips
  are `Frame::generateMipmaps` on the cube (each face from its own level 0). Cube
  pixel uploads (a DDS cubemap) are refused with a one-time warning; reading a
  face back (`exportCubemaps`) and flare probes in a face return nothing.
- **Orientation (option A).** GL puts a face's texel row 0 at the viewport's
  bottom and eacp at its top, and a cube is sampled by texel rows, so draws into
  a face have clip y negated (the C half's MVP, the matrix's second row), and
  their pipelines reverse the front face to match (pipeline key bit 63): culling
  and `gl_FrontFacing` stay GL's. No proxy target or flipped copy. Faces upload
  and sample in GL's order and orientation in eacp (Texture.h), so nothing else
  changes.
- **Units have two bindings.** GL keeps a 2D and a cube binding per unit, and
  renderergl2 relies on it: `TB_CUBEMAP` is `TB_SHADOWMAP4`, and `ForwardDlight`
  binds a shadow cube on the sun's `TB_SHADOWMAP`. `RHI_BindTexture` keeps
  `GL_TEXTURE_CUBE_MAP` bindings apart (`boundCubes[]`), so neither replaces the
  2D one.
- **lightall's cube term** (`USE_CUBEMAP`, `USE_BOX_CUBEMAP_PARALLAX`) is
  lightall_fp's: EnvironmentBRDF, `reflect(E, N)` moved by `u_CubeMapInfo`'s
  parallax, `sampleLevel` at `ROUGHNESS_MIPS * roughness` (the C half computes
  ROUGHNESS_MIPS from `r_cubemapSize` as GLSL_GetShaderHeader does and passes it
  in `lightInfo.z`), squared under PBR, between the ambient term and the sun's;
  hitCube for `r_cubeMapping 2`. It is the variant bit `QEACP_LIGHTALL_CUBEMAP`
  (0x8000), set only where the draw reads a defined cube and
  `u_EnableTextures.w` is not 0 (GL adds exactly 0 elsewhere), and
  `QEACP_LIGHTALL_BOXPARALLAX` (0x10000) for mode 2. lightall's variant bits are
  now 17 (`variantBitsFor` 0x1ffff); the 17th goes in pipeline key bit 62 (bits
  32-47 hold 16), and the program key holds 17 under bit 24 already. The cube is
  lightall's seventh texture (G13: 7 of 8); a draw without the bit binds a 1×1
  black cube. Sampling is linear and clamped with linear mips (trilinear, as
  `r_textureMode`'s default), and always seamless (G70). No new program ids,
  cvars or eacp change.
- **`r_dlightMode 2` (G31), and why `shadowfill` is not written.** The latch to
  1 is gone and mode 2 runs GL's path: before the main view
  `R_RenderDlightCubemaps` draws six 90° views per dlight (512², into
  `tr.renderFbo`) and `RB_CapShadowMap` copies each into a face of the dlight's
  `tr.shadowCubemaps[]` (`RHI_CopyFramebufferToTexture` on a cube face:
  `QEacpR_CopyToCubeFace`, a nearest draw with GL's row order). But those views
  carry `VPF_DEPTHSHADOW` as well as `VPF_SHADOWMAP`, so `RB_DrawSurfs` draws
  only their depth prepass (generic programs, colour mask none), and
  `RB_StageIteratorGeneric` tests `backEnd.depthFill` before `VPF_SHADOWMAP`:
  `RB_RenderShadowmap` (`tr.shadowmapShader`, shadowfill) is **never reached**,
  in GL either. And nothing reads the cubes: `ForwardDlight` binds them as cubes,
  and the `USE_SHADOWMAP` GL puts on every lightall in mode 2 samples the 2D map
  only in the sun's variants. So GL's mode 2 picture is mode 1's (800/800
  identical frames on Windows and macOS), and eacp's too; the copies do happen
  (42 face copies over the demo, from the dlights' views).

**Acceptance (5f-B)**, every frame of the gate demo (`r_gateCaptureEvery 1`,
`--perceptual`), GL against eacp with the same cvars. `r_arb_seamless_cube_map`
is 0 by default, so GL filters cubes across face edges without blending, while
eacp is always seamless (G70): the comparisons are given against GL both ways,
and seamless GL is the like-for-like one.

- **Windows** (`win` build, `win-desktop` RTX 5070 Ti, D3D12; captures `p5fb-*`
  in `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\`):
  - The feature is visible: GL `r_cubeMapping 1` against GL without moves the
    picture by an average mean of 1.27 (1.30 and 83% of pixels on macOS); mode 2
    against mode 1 by 0.19 (27.5%).
  - `r_cubeMapping 1`: against seamless GL **0.012**, 3.05% of pixels, worst
    frames 0.03 (193, 198, 242-244, about 7%), worst max 190; against default GL
    0.024, 5.98%, worst frames 17-19 (0.15, 35%: the seams).
  - `r_cubeMapping 2` (box parallax): seamless GL **0.012**, 3.02%, worst 0.03;
    default GL 0.024, 5.88%.
  - `r_cubeMapping 1` with `r_hdr 0 r_postProcess 0`: 0.019 against default GL
    (4.65%); with `r_pbr 1` (seamless GL): **0.010**, 2.81%; with the sun
    (`r_forceSun 1`, seamless GL): 0.027, 3.17%, worst 0.25 at frame 392 (the
    sun's edges, G53, as in 5e).
  - `r_dlightMode 2`: against GL **0.007**, 1.97%, which is the default
    profile's own figure (0.007, 1.97%); GL mode 1 against mode 2 800/800
    identical, eacp mode 1 against mode 2 800/800 hash-identical.
  - Hash gate: the default profile, `r_hdr 0 r_postProcess 0` and the 5e sun
    (`r_forceSun 1`), with 5f-B's features off, are 800/800 identical to `main`'s
    captures (`p5e-base-eacp`, `p5e-base-eacp-ldr`, `p5e-eacp-sun1`); two cold
    `r_cubeMapping 1` runs and two cold sun runs 800/800 identical.
- **macOS** (`macbook`, M5 Max, Metal; GL is `ioquake3.app`; `p5fb-mac-*`):
  `r_cubeMapping 1` against seamless GL **0.002** (0.36%, worst 0.01), against
  default GL 0.016 (3.45%); mode 2: **0.002** (0.36%) and 0.016 (3.48%);
  `r_dlightMode 2` 0.002 (0.36%), GL and eacp mode 1 against mode 2 800/800
  identical; default, LDR and sun 800/800 identical to `p5e-mac-eacp-*`; two cold
  runs of each cube mode 800/800 identical.
- **Linux** (`linux`, M1 Max, Vulkan, headless KWin; GL reference macOS's;
  `p5fb-vk-*`): `r_cubeMapping 1` against seamless GL **0.005** (0.68%, worst
  frames 368-375 at 0.06-0.08, about 8%), mode 2 **0.005** (0.68%), next to 5e's
  0.004 without cubes; default, LDR and sun 800/800 identical to
  `p5e-vk-*`; two cold runs of each cube mode 800/800 identical; mode 1 against
  mode 2 800/800 identical.
- On D3D12 every-frame captures run at about 7 fps with or without 5f-B (as
  `main`'s did in 5e): the gate's per-frame readback, not the cubes. WebGPU has no
  GPU mips (G14), which the Web step handles.

**Integration of 5f-A/5f-B (cross-platform)** (branch `phase5f-int`: the two
branches merged into `main` at 22e9b69d, 5f-A first).

- **Conflicts** were only side by side: both added fields to `qeacpDraw_t`, to the
  backend's state (5f-A's GL occlusion queries and counters, 5f-B's
  `boundCubes[]`, `boundFace` and counters), a `gfxmeminfo` line each, and both
  removed different forcings in `RHI_InitCapabilities`. Now **nothing is forced
  off**: `r_ssao`, `r_shadowBlur`, `r_drawSunRays`, `r_cubeMapping`, the
  `cg_shadows 4` latch and the `r_dlightMode 2` latch are all gone. In
  `QEacpR_BindTarget` 5f-A's occlusion query set goes on the pass descriptor
  before 5f-B's choice between a cube face pass (`beginMultiTargetPass`) and a
  plain one, so either pass counts.
- **Semantic checks** (no fix needed): 5f-B added no program ids (it was to count
  down from 127), so ids are 0-7 and 5f-A's 8-12, inside the key's 7 bits
  (20-22 and 52-55). Variant bits are per program: texturecolor's
  `QEACP_TEXTURECOLOR_DEPTH` (0x1) and lightall's 17 (`0x1ffff`) never share a
  key; the pipeline key holds bits 32-47 and lightall's 17th in bit 62, bit 63
  is a cube face target, 56-61 are free; the program key's 17 variant bits
  (4-20) stay under the program at bit 24. 5f-A added nothing to lightall (SSAO
  is applied by texturecolor blits in `RB_PostProcess`; pshadow, depthBlur,
  bokeh and greyscale are their own programs, at most 2 textures), so lightall
  is at 7 of 8 slots with 5f-B's cube (G13). 5f-A's images are all 2D on
  `TB_COLORMAP`/`TB_DIFFUSEMAP` and `TB_LIGHTMAP` (read from `boundTextures[]`),
  5f-B's cube on `TB_CUBEMAP` (`boundCubes[]`), so a cube on a unit never hides
  a depth image there. A cubemap view's prepass under SSAO or the sun does not
  copy depth out of a cube face (5f-B's guard in `RHI_CopyFramebufferToTexture`);
  GL's copy there reads past the 128² FBO, and the screen-space images it would
  feed are redrawn by the main view before anything shows them.
- **Acceptance**, every frame (`r_gateCaptureEvery 1`, `--perceptual`), captures
  `p5fi-*`. "Combo" is `r_forceSun 1 r_shadowBlur 1 r_ssao 1 r_cubeMapping 1
  r_drawSunRays 1 cg_shadows 4 r_arb_seamless_cube_map 1`, GL and eacp alike;
  "showcase" is the gate's profile (`r_forceSun 1 r_ssao 1 r_cubeMapping 1
  r_genNormalMaps 1 r_parallaxMapping 1`). The combo's eacp counters
  (`nextdemo "gfxmeminfo; quit"`, 800/800 identical to the run without it; macOS
  and Linux alike):
  884 ssao, 3368 depth blur, 906 depth-to-colour blits, 49042 pshadow draws,
  2850 occlusion queries, 11134 draws into cube faces, 101068 lightall draws
  reading a cube.
  - **Windows** (`win` build, `win-desktop` RTX 5070 Ti, D3D12;
    `C:\Data\QuakeEACP-captures\desktop-b3fdcl1\p5fi-*`): default, `r_hdr 0
    r_postProcess 0` and the sun 800/800 identical to `main`'s (`p5e-eacp-def`,
    `p5e-eacp-def-ldr`, `p5e-eacp-sun1`); every 5f-A and 5f-B eacp capture
    (`p5fa-eacp*-*`, `p5fb-eacp*-*`, including SSAO with `r_hdr 0`, cube mode 1
    with `r_hdr 0`, with `r_pbr 1` and with the sun) rerun with its own cvars
    800/800 identical, except the two with MSAA: greyscale 775/800 and SSAO
    787/800, perceptually 0.000 (worst max 11 and 1). That is MSAA's own
    repeatability on D3D12, not the merge: two cold runs of the same exe differ
    as much (781 and 789/800), and so do plain MSAA against `p5d-eacp-msaa`
    (784/800) and the 5e sun with MSAA against `p5e-eacp-sun-msaa` (785/800)
    (G57). Combo: GL against eacp **0.118**, 16.8% of pixels, worst frames
    360-365 (0.50-0.57), worst max 166; three cold eacp runs 800/800 (the combo
    moves GL by 16.26 from the default; SSAO alone is 0.168 here, G55).
    Showcase: GL against eacp 0.140 (18.9%), against seamless GL **0.131**
    (17.0%), worst 0.62 (364); eacp twice 800/800; the GL exe's showcase 800/800
    identical to `p5d-showcase`, its default to `p5fa-gl-def`. Counters here
    (x86_64; arm64's differ by a few draws, G51): 48974 pshadow, 11122 cube face
    and 101048 cube-reading lightall draws, the rest as below.
  - **macOS** (`macbook`, Metal; `p5fi-mac-*`): default, `r_hdr 0 r_postProcess
    0` and the sun 800/800 identical to `p5e-mac-eacp-*`; every 5f-A and 5f-B
    eacp capture (`p5fa-mac-eacp*-*`: SSAO, sun with `r_shadowBlur`, pshadows and
    `cg_shadows 0`, sun rays with and without the sun, bokeh and its crossfade,
    greyscale 0.5 and 1; `p5fb-mac-eacp*-*`: cube modes 1 and 2, `r_dlightMode`
    1 and 2) rerun with its own cvars is 800/800 identical. Combo: GL against
    eacp **0.047**, 8.10% of pixels, worst frames 360-364 (0.24), worst max 220;
    two cold eacp runs 800/800 (the combo moves GL by 16.2 from the default, 2.14
    on top of the sun). Showcase, **first run on macOS**: GL against eacp 0.067
    (10.6%), against seamless GL **0.056** (8.23%), worst 0.29 (364); eacp twice
    800/800, GL twice 800/800. The `vanilla` profile (renderergl1, the SDL app),
    **first run on macOS**: 800 frames, twice 800/800.
  - **Linux** (`linux`, Vulkan, headless KWin; `p5fi-vk-*`; GL reference macOS's
    `p5fi-mac-gl-*`, copied over): default, LDR and sun 800/800 identical to
    `p5e-vk-*`; every `p5fa-vk-eacp*-*` and `p5fb-vk-eacp*-*` rerun 800/800
    identical. Combo: two cold runs 800/800; against macOS GL 0.201 (15.7%),
    worst 3.95 at frame 184: the sun rays, which macOS draws weaker (G56; 5f-A's
    sun rays alone read 0.118 here, worst 3.9 at 184). Showcase, **first run on
    Linux**: twice 800/800; against seamless macOS GL **0.107** (14.7%), worst
    0.47 (364; SSAO alone is 0.128 here, G55), against default GL 0.116. The eacp
    exe links renderergl2 only, so `vanilla` there is the default profile (Linux
    has no GL build to run it with).
  - **Parallax.** eacp still draws lightall's parallax bit without parallax, but
    `r_parallaxMapping 0` and 1 are 800/800 identical in GL as well on the demo
    (macOS) and in eacp everywhere: `r_genNormalMaps` gives no height to offset
    by, so the showcase profile does not exercise it.
- **D3D12 MSAA is not repeatable** (found here, G57): a handful of frames per run
  differ by 1-22 levels between cold runs of one exe, at any MSAA capture; the
  gate's hash comparison of MSAA captures needs `--perceptual` (mean 0.000).

**Graphics feature check (December 2026; cleanup goal 3).** At `63e2c3e1`,
Release: Metal on studio (`MTL_DEBUG_LAYER=1`, a subset with
`MTL_SHADER_VALIDATION=1`), Vulkan on linux under headless KWin
(`EACP_VK_VALIDATION=1`, Khronos layers 1.4.350), D3D12 built on win and run on
win-desktop with the debug layer forced through d3dconfig. Each run is an
800-frame q3dm7 gate capture; about 70 configurations plus the scenes per
backend, compared perceptually against the stored Windows GL references and by
hash against the 5f-int eacp captures. The fixes are remaining work step 4.

- **Passing on all three:**
  - HDR/LDR, tone map, auto exposure, postProcess off: 0.01-0.15 from GL.
  - MSAA 4×: D3D12 repeat runs differ in 10-20 frames (G57); Metal and Vulkan
    repeat exactly.
  - Sun shadows (forceSun 1/2, shadowBlur, LDR, MSAA), and the map's own
    `q3gl2_sun`, which matches `r_forceSun 1` on every frame.
  - `cg_shadows 4` and blob shadows. `cg_shadows 2` (stencil) is n/a: it is
    stubbed in renderergl2 itself (`tr_shadows.c:158/244`).
  - SSAO (G55 noise), sun rays (weaker on Metal, G56), bokeh/blur, greyscale.
  - Cubemaps 1/2 with LDR/PBR/sun/`env.json`/`misc_cubemap`.
  - `r_dlightMode` 0/1/2. The demo has no dlights, so this is identical to the
    default.
  - Normal/specular maps (generated and real `_nh`/`_s`), PBR, flares,
    lightmap-only, vertex lighting.
  - The showcase profile, and the combined features with MSAA/LDR/dl2.
  - Scenes: md3 lerp, portal, IQM with and without MSAA, at 0.004-0.15 from GL.
  - The captures with stored 5f-int copies match them by hash, except D3D12
    MSAA (3 frames, G57).
  - Metal: no API or shader-validation messages.
- **Failing** (remaining work step 4): the D3D12 #904 startup error, DDS
  cubemaps, `exportCubemaps`, parallax mapping, Vulkan `VUID-vkCmdDraw-None-09600`
  at map load. All fixed since: "Graphics fixes (December 2026)" below.
- **Not tested:**
  - Vulkan on Windows: the pinned eacp `43de65c4` has Vulkan only on
    Linux/Android.
  - The mac GL references (the MacBook was asleep).
  - Compressed textures (TC_NONE), `r_showtris` (G2), visible dynamic lights
    (none in the demo).
  - The full D3D12 debug message stream: only break-on-error was caught.

**Graphics fixes (December 2026; remaining work step 4).** Four branches off
`03081715`, merged on `fix-int`; eacp stays pinned at `43de65c4`.

- **D3D12 #904 at startup (`fix-d3d12-904`, `9fb13d44`).** Cause: the engine
  resized the window from inside `View::render`, where eacp's `GPUView` holds a
  `GPU::Frame` on the back buffer. `GLimp_Init`'s `r_mode` size (1280x720 →
  640x480) reached `GPUView::resizeStarted` through a synchronous `WM_SIZE`,
  and `ResizeBuffers` replaced the back buffers under the open frame. Its
  barriers named the stale resource and its RTV (rewritten by
  `createBackBufferViews`) the new one, and when the two differed one list
  wrote two swapchain buffers (#904; break-on-error exit 0xC000041D at 0.4 s,
  right after "Common Initialization Complete"). Fix (`code/eacp/Host.cpp`,
  `View.cpp`): while the view renders, `QEACP_Host_SetWindowSize`/
  `SetFullscreen` are queued in order and made from `View::update`, with no
  frame open; `GetWindowInfo` reports the requested full-screen state
  meanwhile. Debug layer forced, break-on-error, gate default runs on
  win-desktop: base 37/70 died, all #904; fixed 0/70, 0 D3D12 errors. Default
  gate 800/800 identical on D3D12, Metal and Vulkan. `r_fullscreen 1` start
  identical to windowed (its log line now names the pre-switch size). eacp
  keeps the hazard (`Lib/eacp/GPU/View/GPUView-Windows.cpp`:
  `updateSize`/`resizeSwapChain` not guarded by the `rendering` latch);
  proposed patch: in `updateSize()` `if (rendering) { sizePending = true;
  return; }`, and in `render()` after the FrameInFlight block `if
  (std::exchange(sizePending, false)) { updateSize(); view.repaint(); }`. An
  eacp issue to file; not done.
- **DDS cubemaps and `exportCubemaps` (`fix-cubemaps`, `b359095e`).** No eacp
  change: the pinned `43de65c4` has `Texture::updateSubresource`/
  `readSubresource` with a slice. A DDS cube (RGBA8, as `exportCubemaps` writes
  it) is uploaded face by face and level by level (`QEacpR_TextureUploadFace`),
  into a cube made with its depth planes so the export's face binding does not
  remake it empty; a DDS with fewer levels than the chain has the cube's chain
  built after its last face (GL refuses the per-face `glGenerateMipmap`).
  `QEacpR_ReadPixels` reads a bound cube face from its slice, texel row 0 first
  (no flip). `gfxmeminfo` counts face uploads and reads. Round trip on q3dm7
  (export, then the 14 files in a pk3): the 14 files are 128² × 6 RGBA8 and
  non-zero; a `r_cubeMapping 1` capture with the DDS cubes is 800/800
  identical to one with the cubes rendered at load on Metal, Vulkan and D3D12,
  with 84 face uploads and no face draws; faces flipped on purpose differ on
  every frame. Default gate identical; runtime cubes identical to
  `p5fb-vk-eacp-cube1` and `p5fi-b-cube1`. 0 warnings; no Metal validation
  messages. Left: compressed (BC) DDS cubes, partial mip chains, the Web.
- **Parallax mapping (`fix-parallax`, `7bacffdf`, `8eaf3f58`).** lightall's
  `USE_PARALLAXMAP`, `USE_RELIEFMAP` and `USE_PARALLAXMAP_SHADOWS` are variant
  bits (`QEACP_LIGHTALL_PARALLAX`/`RELIEF`/`PARALLAXSHADOWS`,
  0x20000-0x80000), set as `tr_glsl.c` defines them; `rayIntersectDisplaceMap`
  and `lightRay` (`EacpShaderStages.h`) are the GLSL's, their fixed loops
  unrolled with each `if` a select; the height is the normal map's alpha (no
  new slot, G13); `r_parallaxMapOffset` is a uniform (`lightInfo.w`). The
  pipeline key carries the bits in 56-58. Test content: `_nh` maps made from
  the demo's gothic/base/organics textures (height the blurred luminance;
  `make_nh.py`, `zz_parallax_nh.pk3`, not committed), by `--assets`; scene
  `parallax` (q3dm7, two views by the portal). Against the GL reference (the
  phase5f-int `ioquake3.exe`, `renderer_opengl2`), scene mean diff: D3D12
  0.043 (mode 1) and 0.050 (mode 2), Vulkan 0.081/0.092, Metal 0.081/0.256;
  mode 0 vs 1/2 is 3.08/2.91 on GL and eacp alike, 4.0-4.2 over the demo on
  all three. Default gate identical; 0 warnings on all three and the Web.
  Open: Vulkan mode 2 not hash-repeatable on linux's Asahi driver (316/800 on
  a rerun, a few pixels per frame, mean 0.000): the relief search's implicit
  LODs, not the mips (smallest-mip reads repeat), as upstream; Metal and D3D12
  repeat. Not run on WebGPU (the page takes only the demo pak).
  `SWIZZLE_NORMALMAP` not ported (never set).
- **Vulkan validation at map load (`fix-small`, `2a9d9439`).**
  `RE_EndRegistration` draws every image once through `RB_ShowImages`, as
  upstream does, to make them resident. The depth images there are render
  targets' depth planes nothing has drawn into yet, UNDEFINED on Vulkan:
  VUID-vkCmdDraw-None-09600. `RB_ShowImages` now skips depth images
  (`tr_backend.c`, `IsDepthInternalFormat`); their tiles stay clear at load and
  under `r_showImages`. Linux with the Khronos layer (`~/vvl`, duplicate limit
  1000): 0 messages on default and showcase and with `r_showImages 1` (10
  before, the layer's cap). Default gate identical on all three.
- **The demo's CD key screen (`fix-small`, `18fea341`).** q3_ui asks
  `trap_VerifyCDKey` on every start, and standalone mode (the demo:
  `com_basegame demoq3`, no baseq3 paks) never writes a `q3key`, so the menu
  opened on PLEASE ENTER YOUR CD KEY: on the Web, and on the desktops too in a
  fresh home (the feature check's "the demo normally skips it" was wrong; the
  gate writes its own key). `UI_VERIFY_CDKEY` (`cl_ui.c`) accepts any key when
  `com_standalone` is set, as a STANDALONE build does; with retail paks
  nothing changes. `run.mjs --map none` looks at the first menu. Headless
  Chrome: main menu, smoke at 60 fps with 0 WebGPU errors; macOS desktop demo
  in a fresh home: main menu. Retail paks not tried.
- **Pages actions on Node 24 (`fix-small`, `c75ab2e0`).** checkout v7,
  setup-emsdk v16, cache v6, upload-pages-artifact v5 (upload-artifact v7
  inside), deploy-pages v5, each `using: node24` at its latest release.
  actionlint clean; the workflow's first run comes with the next push to
  `main`.
- **Integration (`fix-int`).** `main` + `fix-small`, `fix-d3d12-904`,
  `fix-cubemaps`, `fix-parallax`, merged in that order with no conflicts
  (cubemaps and parallax share `tr_rhi_eacp.c`/`.cpp` and
  `tr_eacp_bridge.h` but not their lines: parallax takes the variant's bits
  17-19 and the pipeline key's 56-58, cubemaps the face upload/readback and
  two `gfxmeminfo` counters). Release, 0 warnings: macOS on `macbook`, the
  Web (Homebrew emcc 7.0.5 there), linux (gcc), win (MSVC). Default gate
  800/800 identical: Metal (`macbook`) to `p5fi-mac-eacp-def`, Vulkan (linux,
  headless KWin) to `p5fb-vk-eacp-def`, D3D12 (win-desktop) to
  `p5fi-eacp-def`. Cubemap round trip on Metal: 14 non-zero 128² × 6 RGBA8
  files (84 face reads), the DDS capture (84 face uploads, no face draws)
  800/800 identical to the rendered-at-load one, which is 800/800 identical
  to `p5fi-mac-b-cube1`. Scene `parallax`: D3D12 modes 0/1/2/2+shadows and
  Vulkan modes 0/1 identical to the branch's captures. On `macbook` the scene
  does not repeat at all, with parallax off and with the pre-fix `95f7f46e`
  build alike (the view moves by about a pixel between runs; `portal`
  repeats), so Metal parallax stands on the branch's studio runs. Web,
  headless Chrome on `macbook`: smoke at 60 fps with 0 WebGPU errors; `--map
  none` shows the main menu.
- **Open:** compressed (BC) DDS cubemaps, partial mip chains, cube faces on the
  Web; Vulkan relief mode not hash-repeatable on Asahi; parallax on WebGPU;
  the eacp `GPUView-Windows` resize hazard (issue to file, patch above); #820
  `CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE` once per run on D3D12; the new
  Pages action versions untried until the next push to `main`; the CD key
  path with retail paks; the `parallax` scene not repeatable on `macbook`
  (its view after `setviewpos`, not the renderer).

**Step 4 leftovers (int-1214, December 2026).** Three branches off `main`
(`83deb1c4`), merged on `int-1214`; eacp stays pinned at `43de65c4` there
(bumped on `eacp-bump`, below).

- **D3D12 #820 (`fix-d3d12-820`, `78eed934`).** Cause: eacp makes
  single-sample render targets with a null optimized clear value
  (`Texture-Windows.cpp:336`; `TextureDescriptor` has no clear-value field), so
  every load-action `ClearRenderTargetView` warns: 7 at startup, from
  `beginPass`'s `needsClear` (6 targets). Fix: on `_WIN32`, `beginPass`'s colour
  clears are drawn with `clearQuad` once the pass is open (scissor reset, before
  any occlusion query); depth keeps the load action (its clear value 1
  matches). Metal and Vulkan unchanged. Debug layer forced on (DBWIN listener;
  the exit-time live-object report as positive control): 0 runtime messages and
  0 #820 on default, MSAA, LDR, showcase, showcase-np, cube1, cube2, sun,
  sun+MSAA, SSAO, SSAO+MSAA, pshadow, grey+LDR+MSAA and combo; non-MSAA all
  800/800 identical to the `p5fi` refs, MSAA max diff 1, within the ref-vs-ref
  spread (G57).
- **Web checks (`web-checks`, `16cb91ed` on).** `run.mjs`: `scene` mode,
  `--assets <dir>`, `--scene <cfg path>`, `--withhold <feature>`.
  `qvm_tools.cmake` passes `CMAKE_INSTALL_PREFIX` (CMake 4.5.1's CMP0225 author
  warning, now 0). On the Web `Device::supportsReadback()` is false inside the
  animation frame, so `exportCubemaps` (black files) and, in `2de86454`,
  `screenshot`, `screenshotJPEG`, `levelshot` and video frames (all-zero TGA,
  black JPEG) are refused there (`RHI_SupportsReadback`/
  `QEacpR_SupportsReadback`); the gate's capture reads the canvas and is
  unaffected. A real Web screenshot needs readback outside the frame (JSPI or a
  nested pump) or a canvas read in the page calling back into wasm, about 100+
  lines: left.
  - Parallax on WebGPU: 0 WebGPU errors, the Web repeats exactly; against
    Metal at the same view, modes 0/1/2/2+shadows max 6/10/15/30, mean ≤ 0.001
    (about 0.1% of pixels); the gate demo with modes 1/2, worst mean 0.005/0.006.
  - Cube faces on the Web: the DDS cubes take 84 face uploads and are 800/800
    identical to the Web's rendered-at-load cubes; against Metal worst mean
    0.004. The Web makes 11122 cube-face draws to Metal's 11134 (not looked
    into).
  - Universal macOS (`arm64;x86_64`, `macbook`): 0 warnings; `lipo` shows the
    exe, `ioq3ded` and the game dylibs fat. The arm64 slice's gate is 800/800
    identical to `p5fi-mac-eacp-def`. x86_64 under Rosetta plays the demo (56
    fps) but not bit-identically (worst mean 2.99, a player pose at frame 360;
    the same with the JIT and the interpreter, so native engine code, likely
    FP/FMA, unverified); x86_64 `ioq3ded` runs a map with a bot. The native
    x86_64 game dylibs never ran (QVMs).
- **Compressed and short-chain DDS (`fix-dds`, `e09c7d57`, `d2a94fb7`).**
  `RHI_CompressedImageFormat` decides per compressed DDS: keep the blocks
  (eacp BC1-7, when `Device::supportsTextureFormat`; WebGPU requests
  `texture-compression-bc`); decode BC1-5 to RGBA8 on the CPU (no BC on the
  device, `r_eacpBlockCompression 0` (new, latched, default 1), GL's RGB DXT1
  with transparent texels, or a short chain on a mipmapped image, whose
  missing levels are then made on the GPU from level 0, as
  `glGenerateMipmap`); or refuse (BC6H/BC7/signed RGTC without BC).
  `R_LoadDDS` keeps only the levels the data holds. Upstream bug fixed in
  `R_CreateImage2`: an RGBA8 DDS with its own chain was rescaled for picmip
  and its lower levels uploaded from inside level 0; picmip now drops top
  levels. BC sRGB stays linear twins (G23); BC textures are never render
  targets and have no depth planes. `gfxmeminfo` counters and a startup line.
  Test: `regression/dds/run.sh` (`export|make|capture|compare|all`) with
  `make_dds.py`. Every must-be-identical pair is identical on Vulkan, Metal
  and D3D12; close pairs: Vulkan BC on the GPU vs CPU-decoded, cubes max 2
  mean 0.004, textures max 3 mean 0.025; D3D12 textures max 6 mean 0.061, and
  the short RGBA8 chain vs a box filter mean 0.066-0.073 (Vulkan 0.001: eacp's
  D3D12 mip generation filters differently). cube-rt = cube-l0 only when the
  l0 cubes were exported on the same backend (README). Khronos validation 0
  messages. Web (Chrome): BC kept as blocks, and decoded with `--withhold
  texture-compression-bc`; 0 WebGPU errors, Web vs Metal within the default
  gate's spread (worst mean 0.004).
- **Integration (`int-1214`).** `main` + `fix-d3d12-820`, `web-checks`,
  `fix-dds` (`a54327f6`), then `2de86454` and `9ffa4812` (`run.mjs
  --withhold`, README notes). 0 warnings: `macbook` (native and the Web),
  linux (gcc), win (MSVC). Default gate 800/800 identical to
  `p5fi-mac-eacp-def`, `p5fb-vk-eacp-def` and `p5fi-eacp-def`; on linux every
  Vulkan feature profile hash-identical to its ref, Khronos validation 0
  messages on cube1, cube2, sun-msaa, msaa, combo and show (VUID-09600 gone).
- **eacp bump (`eacp-bump`, off `int-1214`).** eacp PRs #501 (texture clear
  values, merged as `a85d3bb0`) and #502 (GPUView-Windows holds a resize asked
  for inside an open frame until it ends, `639255d5`) are merged into eacp
  develop; pin `43de65c4` → `639255d5` (20 commits, mostly iOS features, UDP,
  `showAlert` on Linux/Android/Web, the Web clipboard, plist options; no API
  QuakeEACP uses changed). #501 is `TextureDescriptor::clearColor`/
  `clearDepth`/`clearStencil`, the D3D12 optimized clear value (opaque
  black/1/0 by default). Both workarounds dropped: colour clears as quads
  (#820: `beginPass` clears by the load action on every backend again, no
  `colorClearsAsDraws`; `clearQuad` kept for scissored clears) and the
  window-request queue (#904: `QEACP_Host_SetWindowSize`/`SetFullscreen`
  resize at once again, no `Host::setRendering` latch, queue or
  requested-full-screen report). `r_clear`'s pink and `RB_Hyperspace`'s grey
  still differ from the optimized clear value (a rare #820).
  - win (D3D12, debug layer forced, DBWIN listener, the exit live-object
    report as control): Release 0 warnings (full rebuild); default gate
    800/800 to `p5fi-eacp-def`; 40 startups, 0 deaths, 0 #904 (25-37 of 70
    before the workaround); 3 resize sessions (`r_fullscreen` toggles,
    `r_mode` 4/-1/6/-2/3 + `vid_restart`) 0 messages; 14 profiles 0 #820 and
    0 runtime messages, non-MSAA all 800/800 to the `p5fi` refs, MSAA within
    G57's spread (grey+LDR+MSAA max 11; the refs differ by up to 22 between
    themselves). A full-screen start now reports the real display size.
  - linux (Vulkan): 0 warnings; default gate 800/800 to `p5fb-vk-eacp-def`;
    cube1, cube2, sun-msaa, msaa, combo and show under Khronos validation 0
    messages and 800/800 identical; resize runs under headless KWin clean.
    Wayland applies full screen a frame or more later; `GetWindowInfo` now
    reports the real state, so `GLimp_Init` asks for the mode's window size
    once more; the end state is correct.
  - `macbook` (Metal, the Web): 0 warnings native and Web; default, cube1,
    combo, show and ldr 800/800 to the `p5fi-mac` refs, msaa/sunmsaa 800/800
    to fresh `int-1214` captures; Info.plist fine; `r_mode` resizes correct
    and immediate (the 1280x720 flash at startup is gone). macOS full screen
    not verified (screen locked): eacp's macOS `setFullScreen` is async, so
    with `r_fullscreen 1` `GLimp_Init` sees a windowed window at startup (as
    before the #904 queue); in the hand checks (remaining work step 1). Web:
    smoke 60 fps, 0 WebGPU errors, gate 800/800 to `int-1214`'s Web capture;
    paste and `showAlert` not exercised.
  - Stale pins: `EACP_GIT_TAG` (and `MAKEASOUND_GIT_TAG`) were plain cache
    variables, so every box's build dir kept `43de65c4` after the bump.
    `cmake/utils/pinned_git_tag.cmake` now keeps the last pin seen
    (`<var>_DEFAULT_LAST`, INTERNAL) and follows the file's pin while the
    cached value is still that pin (or an earlier one, for build dirs from
    before); an explicit `-D<var>=<other>` is kept, with a message, until
    `-U<var>`. CPM re-checks out `_deps/eacp-src` on the next configure.
    Tested on studio (scratch build dir): `int-1214` → `eacp-bump` moves
    `_deps/eacp-src` 43de65c4 → 639255d5 (without the fix it stays); an
    override survives reconfigures and pin changes, `-U` returns to the pin;
    a Release build 0 warnings.
  - Small eacp follow-up: GPUView-Windows's own drawable, snapshot and MSAA
    targets still have no optimized clear value.
- **Open:** no CPU decoder for BC6H/BC7/signed RGTC; BC2/BC4/BC5/BC7 and DXT1
  punch-through untested by content; `exportCubemaps` with BC-block cubes
  loaded reads nothing valid; Web screenshot/video readback (refused); x86_64
  vs arm64 FP differences; the 12 fewer cube-face draws on the Web. Side note:
  the showcase profile renders identically with `r_parallaxMapping` 1 and 0 on
  the demo data, so parallax coverage rests on the `_nh` assets.

### Phase 6: removal

**SDL build removed (done, branch `remove-sdl-build`).** CMake builds
`ioquake3-eacp` (`BUILD_CLIENT`), `ioq3ded` (`BUILD_SERVER`) and the game modules,
nothing else. Deleting the sources and the rename stay non-goals (top).

- Options: `QEACP_PLATFORM` removed (not reduced to `EACP`: one client, so
  `BUILD_CLIENT` says it); also gone `QEACP_SOUND`, `BUILD_RENDERER_GL1/GL2`,
  `USE_RENDERER_DLOPEN`, `USE_INTERNAL_SDL`, `USE_OPENAL(_DLOPEN)`,
  `BUILD_MACOS_APP`. `QEACP_RENDERER=GL2|NULL` stays.
- Deleted: `cmake/client.cmake`, `renderer_gl1.cmake`, `renderer_gl2.cmake`,
  `libraries/sdl.cmake`, `libraries/openal.cmake`, `Info.plist.in`; macOS's
  `finish_macos_app` and `-framework OpenGL`. No `find_package(SDL2)`, no SDL2
  lib or `SDL2.dll` copy. `sound_makeasound.cmake` keeps only the library function;
  jpeg/freetype key on `BUILD_CLIENT`.
- Emscripten: `FATAL_ERROR` (Web pending). 32-bit: `FATAL_ERROR` unless
  `-DBUILD_CLIENT=OFF` (eacp needs 64-bit).
- Still read from the SDL tree: the vendored `code/thirdparty/SDL2-2.32.8/include`,
  header-only, for `SDL_opengl.h`'s GL types in `qgl.h` (`renderer_gl2_eacp.cmake`).
  Swapping in Khronos headers would free it.
- CPack: the NSIS shortcut and the DMG script name `ioquake3-eacp`.
- CI (`build.yml`): Linux (eacp's apt list), Windows MSVC and macOS jobs build
  the eacp exe; Emscripten, MinGW, Linux 32-bit, external libraries, FreeBSD and
  OpenBSD jobs removed. Not run yet.
- Gate: `--exe` defaults to `ioquake3-eacp`, the `vanilla` profile and the
  renderer DLL hash in `meta.txt` are gone. GL captures can no longer be made;
  the stored ones stay usable for `--perceptual`.
- Unreferenced by the build now (delete later, optional): `code/sdl/`,
  `code/renderergl1/`, `code/thirdparty/libs/` (prebuilt SDL2),
  `code/thirdparty/openal-soft-*`, `code/client/qal.c`, renderergl2's GL-only
  `tr_rhi_gl.c`, `tr_rhi_gl_dsa.c`, `tr_glsl_gl.c`, `tr_extensions.c`,
  `renderercommon/tr_subs.c`. `code/web/` is used only by the unreachable
  `emscripten.cmake`.
- Verified from scratch (fresh worktree and build dir per box, `cmake -G Ninja
  -DCMAKE_BUILD_TYPE=Release`, since removed): `macbook` 1205/1205 steps,
  `linux` 1596, `win` (MSVC) 1447. Each builds `ioquake3-eacp`, `ioq3ded`, the
  game modules and QVMs only; no SDL in the configure or cache; `otool -L`, `ldd`
  and `dumpbin /dependents` show no SDL, GL or OpenAL. Warnings are the known
  ones only (`bytesPerTexel`, gcc LTO `l_memory.c`/opus, lcc, ld alignment,
  MSVC C4996 `getenv` in `GameData.cpp` with unchanged flags). Gate `menu` and
  `capture` (default `--exe`) on all three (win-desktop, macbook, headless KWin
  on linux): 800/800 frames hash-identical to `p5fi-eacp-def`,
  `p5fi-mac-eacp-def` and `p5fb-vk-eacp-def`. Emscripten configure stops with
  the error (studio, configure only). CI and CPack not run.

**Dead code and warnings (cleanup goals 1, 5, 6; branch `remove-sdl-build`).**
About 103k lines deleted; the "unreferenced, delete later" list above is gone.

- Deleted: `code/sdl/`, `code/renderergl1/`, `code/thirdparty/libs/`,
  `SDL2-2.32.8`, `openal-soft-1.24.3`, `qal.c/h`, `snd_openal.c`,
  `snd_altivec.c`, `tr_rhi_gl.c`, `tr_rhi_gl_dsa.c/h`, `tr_glsl_gl.c`,
  `tr_extensions.c`, `tr_subs.c`, `renderercommon/qgl.h`, the 30 `.glsl` files
  and `stringify_shader.cmake`, `vm_powerpc.c`, `vm_sparc.c`, `vm_armv7l.c`,
  `vm_none.c`. Also the SDL branches of `sys_main.c`/`sys_loadlib.h`/
  `sys_local.h` (the `emscripten_set_main_loop` branch stays), `cl_renderer`/
  `USE_RENDERER_DLOPEN`, `s_useOpenAL`, `com_altivec`.
- `qgl.h` → `renderercommon/tr_gltypes.h`: the GL scalar typedefs and the 118
  `GL_*` values renderergl2 still uses as its own enums (Khronos values), no
  GL or SDL header. No SDL/GL include dir is left in the build.
- Programs register without text: `GLSL_InitGPUShader(program, name, attribs)`
  → `RHI_CreateProgram(program, attribs)`; the eacp RHI picks by address as
  before. The `GLSL_SetUniform*` cache stays; `uniforms[]` (always 0) is gone.
  Left: the `extradefines` strings in `GLSL_InitGPUShaders`, now only a record of
  each permutation.
- RHI calls that only faked GL, removed with their callers' GLES/GL branches:
  `RHI_GLESMajorVersion`, `GetError`, `CheckErrors` (and `GL_CheckErrors`),
  `PrintExtensions`, `HasCompiledVertexArrays`, `SetDrawBuffer`,
  `SetOverdrawStencil` (stencilBits is 0: `r_measureOverdraw` only warns),
  `SetTextureWrapR/Anisotropy/Compare/DepthLuminance`, `EnableVertexAttrib`,
  `GetUniformLocation`, `ShowProgramUniforms`, `ProgramUniform*`,
  `GetPackAlignment` (readback rows are tight: `R_ConvertTextureFormat` and the
  RGBA→RGB paths go), `QueryResultAvailable`, `RHI_DebugDrawLines`
  (`r_shownormals` draws nothing). `r_ignoreGLErrors` stays registered, unused.
- Platforms: `q_platform.h` keeps Win64 (32-bit Windows is an `#error`), macOS,
  Linux, Emscripten and Q3VM; `id386`/`idppc`/`idppc_altivec`/`idsparc` and their
  users (x87 asm, PPC asm, MSVC i386 inline asm, the i386 VM call shortcuts),
  BSD/Solaris/IRIX/kFreeBSD/Hurd and MinGW branches are gone. CMake: any 32-bit
  target but Emscripten is fatal. `vm_x86.c` keeps its inner `!idx64` branches
  (never compiled; trimming them touches every JIT opcode for no build change).
- Warnings fixed in our code: `bytesPerTexel` removed; `-fno-common` for C/ObjC
  on GCC/Clang (Apple clang's common symbols got ld64's 32K alignment and the
  `__DATA,__common` warning); `GameData.cpp`'s `environment()` returns
  `std::optional<std::string>` via `_dupenv_s` on Windows (C4996);
  `l_memory.c`'s `GetCleared(Hunk)Memory` return NULL before clearing (GCC LTO
  `-Wstringop-overflow`); lcc's `getopt.c`/`lcc.c` const-correct. Vendored code:
  `disable_warnings()` already gave `-w` (MSVC: its `/wd` list); on GCC it now
  also adds `-fno-lto`, as GCC repeats middle-end warnings at LTO link (opus).
- Verified at `5a6cf520` from scratch (fresh worktree and build dir per box,
  `cmake -G Ninja -DCMAKE_BUILD_TYPE=Release`, no `CPM_SOURCE_CACHE`): `studio`
  (Apple clang, arm64), `linux` (gcc 16, aarch64) and `win` (MSVC 14.51) build
  `ioquake3-eacp`, `ioq3ded` and the game modules with **0 warnings**, nothing
  about SDL/GL/OpenAL in the configure output; `otool -L`, `ldd` and `dumpbin
  /dependents` show no SDL, GL or OpenAL. Gate `default` capture: win-desktop
  (D3D12) 800/800 identical to `p5fi-eacp-def`, linux (Vulkan, headless KWin)
  800/800 to `p5fb-vk-eacp-def`, studio (Metal) 800/800 to `cleanup-baseline-def`,
  a fresh capture of `b7ce4609` on studio (`p5fi-mac-eacp-def` lives on the
  MacBook, which was asleep). Since built at 0 warnings: universal macOS
  (`arm64;x86_64`) and Emscripten, configure included after the CMP0225 fix
  (Phase 5's "Step 4 leftovers (int-1214, December 2026)"). Not built: x86_64
  Linux.

**EDSL/eacp/MakeASound audit (cleanup goal 2; at `b7ce4609`).**

- Every shader is EDSL, with no hand-written GLSL/HLSL/MSL. Per-draw member set
  then `pass.draw` is the eacp pattern. The GL dead files, the GL-faking RHI
  stubs and the GLSL text assembly are removed ("Dead code and warnings" above).
- **Larger refactors, optional** (remaining work step 5):
  - (a) Remove the `GLSL_SetUniform*` cache and the `EacpResolveProgram`
    reverse lookup (`tr_rhi_eacp.c` ~2166-2584; about 200 call sites in
    `tr_shade.c`, `tr_backend.c` and `tr_sky.c`), and have `tr_shade.c` fill
    `qeacpDraw_t` directly. L, medium-high risk.
  - (b) GL enums as the seam's vocabulary: now in `tr_gltypes.h`; eacp-shaped
    handles would be the next step. L, medium.
  - (c) The CPU vertex puller converts to an 84-byte float `qeacpVertex_t`;
    upload packed `srfVert_t` with eacp's packed vertex formats instead. M-L.
  - (d) Textures widened to RGBA8, compressed textures refused (G23); eacp at
    the pin has R8/RG8/R16Unorm/BC1-5. M, low.
  - (e) Sampling baked per program variant, anisotropy a no-op; eacp has
    `Uniform<SamplerBinding>` and `Device::makeSampler` with anisotropy.
    Lightall is at 7 of 8 slots (G13). M, medium.
- **MakeASound** follows its intended pattern. `MAKEASOUND_GIT_TAG` is pinned to
  `34a0241d` (`cmake/MakeASound.cmake`, since the Web port; it was `develop`).
  Small items: no `s_masDevice`/`s_masCaptureDevice` device choice; a
  hand-written linear resampler, with `AudioCallbackInfo::dirty` ignored; the
  ring is painted without a release fence (a benign race).
- **Platform:** gamepad values are converted to SDL GameController ranges
  (`Host.cpp:98`, `in_eacp.c:565-570`); use eacp's -1..1 (S).
  `stepWithoutFrame` drops draws (`View.cpp:69`); an off-screen `Frame` would
  fix it (M). `syncModifiers` is still needed until eacp handles flagsChanged
  (G8).
- eacp at the pin `43de65c4` is current: upgrading removes no workaround. G1,
  G11, G12 and G22 (no 2D max texture size query) are still open in eacp.

### Phase 7: the other platforms and CI

- macOS on `macbook` (Metal): **done**, `.app` via eacp's plist helpers instead of
  `Info.plist.in`, ad hoc signed (as built below).
- Linux on `linux` (Vulkan): **done** on Wayland (as built below); X11 is in the
  remaining work (top).
- Emscripten through eacp's WebGPU host (dhewm3 has the recipe): **done**
  (`web-port`, "As built: the Web" below).
- CI: one lane, the Web build deployed to GitHub Pages (`pages.yml`); the
  desktop jobs (`build.yml`) are deleted and the lavapipe gate dropped, both
  non-goals for now (remaining work step 2).
- `ioq3ded` stays SDL-free and eacp-free throughout.

**The Web: the user's decisions (December 2026).**

- Game data: the Q3A demo is fetched from archive.org in the player's browser,
  never hosted or redistributed; the page also takes the player's own
  `pak0..pak8.pk3` (files, a `baseq3` folder, or a drop), kept in IndexedDB, with
  a switch between the two and a control that clears everything.
- Browsers: Chrome/Edge and desktop Safari 26+; iOS and touch are out of scope.
- Every graphics feature stays: WebGPU's gaps are worked around in the renderer,
  without an eacp change.
- Dropped on the Web only: networking (`net_enabled 0`), VoIP, Mumble, curl.
- CI is one lane: the Web build deployed to GitHub Pages.

**As built: the Web** (`web-port`, from `c6be25a5`; emcc 7.0.0, eacp
`43de65c4`, MakeASound pinned to `34a0241d`).

- **Build.** The `if(EMSCRIPTEN)` block in `CMakeLists.txt` (wasm exceptions, no
  module scanning, `EACP_WEB_SINGLE_FILE OFF`), `cmake/platforms/emscripten.cmake`
  (no server, game libraries, curl, VoIP or Mumble) and `cmake/eacp_web.cmake`
  (`eacp_web_executable`, an 8 MB stack, `code/eacp/web/Storage.js` as a pre-js,
  the site laid out in `<build>/site`: `index.html`, `GameData.js`,
  `ioquake3-eacp.js`, `.wasm`). The QVMs are embedded at `/baseq3/vm`
  (`eacp_client_qvms.cmake`). The SDL shell (`code/web`) is gone. 0 warnings
  (a clean build; the 2 it had, `fs_readCount`/`fs_loadCount`, were dead and are
  removed). No threads, Asyncify or JSPI.
- **The page** (`code/eacp/web/`, dhewm3's shape): the choice (the demo, with the
  EULA's link; the player's own paks), the demo's download with a progress bar
  (the engine fetches it, `GameData.cpp`, and reports through
  `Module.qeacpGameDataStatus`), click to play, Full screen and Game data
  buttons, `?clear=1`. eacp mounts IDBFS on `~/.local/share`; `Web.cpp` links
  `~/.config` (q3config.cfg) and `~/.local/state` into it so all three persist.
  `navigator.storage.persist()` is asked once (Safari's eviction).
- **Input.** Pointer lock on a click (and whenever the game wants the mouse again);
  the Escape that ends a lock is eaten by the browser, so a lock lost without a
  trusted Escape in the last 500 ms sends the game a synthetic one (its menu).
  Browser shortcuts are held back while the canvas has focus, and Keyboard Lock
  is used in full screen (Chromium).
- **Audio.** MakeASound's miniaudio Web Audio backend; the page resumes every
  AudioContext on a gesture (Safari). dhewm3's fade-out through blocking loads
  is `QEACP_Host_FadeOutSoundWhileBlocked` (a GainNode ramp; `CL_InitCGame`,
  `SV_SpawnServer`, `vid_restart`).
- **Mips (G14).** Where `supportsMipGeneration` refuses a format (all of them on
  WebGPU), `QEacpR_GenerateMipmaps` builds the chain itself
  (`generateMipsByPasses`): each level of each face is copied into a scratch
  texture and drawn over the next by `DownsampleProgram`'s bilinear tap (a 2x2
  box). Asked outside a frame, it runs as the next frame begins. Forced on
  Metal for a check, the gate was 800/800 bit-identical to Metal's own
  `generateMipmaps`.
- **Flares and sun rays (G14).** Where there are no occlusion queries, or with
  `r_flareGpuTest 1`, `RB_TestFlaresOnGpu` keeps the flares' depth test and
  `RB_TestFlare`'s fade on the GPU (a 256-texel state, one texel per flare slot,
  `FlareTestProgram`); `QEACP_PROGRAM_FLARE` draws each flare scaled by its
  slot. Nothing is read back. The sun rays draw without their query: the sun's
  quad is depth-tested, so the query only saved passes. With the queries
  (desktops, default) nothing changes. `r_flares 1`, query against GPU: Metal
  Vulkan and D3D12, worst max difference 1 over the 27 PNGs; `r_drawSunRays 1`,
  query against none: Metal 795/800 identical (the query's frame of lag).
- **MSAA.** `r_ext_framebuffer_multisample` becomes a count the device takes
  (`RHI_GetSupportedSamples`; WebGPU has 1 and 4).
- **Texture limit (G22).** `GL_MAX_TEXTURE_SIZE` is the page's device's
  `maxTextureDimension2D` (16384 on studio's Chrome/Metal), 8192 with none.
- **Gate on the Web.** `tr_gate.c` cannot read back inside a frame on the Web,
  so it names the frame to the page (`Module.qeacpGateFrame`) and the backend
  presents that frame without the gamma ramp; `regression/web/run.mjs` reads the
  view's canvas in a microtask queued as the frame takes its texture (same task,
  after the submit), hashes it as `tr_gate.c` does and writes every 30th PNG, so
  `gate.sh compare --perceptual` takes the capture. Chrome/Metal on studio
  against `cleanup-baseline-def`: 800 frames, 19 bit-identical, 27 PNGs, average
  0.23% of pixels differing, worst mean 0.004. With `r_flares 1` the same.
  With `r_drawSunRays 1`, the rays are a little brighter on the Web (worst mean
  2.5 of 255 at frame 390, all one sign); not found yet.
- **Smoke** (`run.mjs smoke`, headless Chrome, studio): the page's choice, the
  demo, click to play, `+map q3dm1`: 60 fps, 0 WebGPU errors. Also run under
  `/QuakeEACP/` from a clean build made with the CI's commands.
- **Safari**: `run.mjs --browser safari` drives it through safaridriver; never
  run, because remote automation is off on studio (Safari > Settings > Advanced >
  "Show features for web developers", then Developer > "Allow remote
  automation", and `safaridriver --enable` once).
- **Native regressions:** default gate 800/800 identical on studio (Metal, vs
  `cleanup-baseline-def`) and linux (Vulkan, vs `p5fb-vk-eacp-def`); 0 warnings
  on both. Windows: 0 MSVC warnings on `win`, default gate 800/800 identical on
  `win-desktop` (D3D12, vs `p5fi-eacp-def`), flares query against GPU worst max
  difference 1.

**Live site** (https://eyalamirmusic.github.io/QuakeEACP/, from `fbfaf40f`; the
first Pages run built in 3m15s and deployed in 9s). Smoke test against the live
URL in headless Chrome on studio (WebGPU on Metal), all passing:

- The files load with correct MIME types; the only 404 is `favicon.ico`.
- The archive.org demo fetch works from the github.io origin (**verified**): a
  302 to ia801803, then a 200 of 46,856,806 bytes in 4.2 s, no CORS errors
  (archive.org echoes the origin back).
- Menu 58.8 fps; q3dm1 at 60.0 fps (900 frames in 15 s); 0 WebGPU validation
  errors.
- A reload reuses IndexedDB: no new download, ready in 1.5 s.
- Still unverified: Safari 26+ (remote automation is off on studio), pointer
  lock and Escape by hand, the player's own paks.
- CI warnings on the first run: the `actions/cache` restore and save failed on a
  GitHub service error, so emsdk was downloaded fresh; checkout, cache,
  upload-artifact, setup-emsdk and deploy-pages target the deprecated Node 20
  (remaining work step 4.7).

**As built: Linux/macOS bring-up (early Phase 7).** The Phase 4
tree, with the null renderer, built against eacp `146b7640` and MakeASound
`34a0241` (both `develop`, fetched by CPM).

- **Linux** (`linux`: Fedora Asahi 45, aarch64, 16K pages, gcc 16.2, CMake 4.3,
  Ninja). The checkout is `~/Code/QuakeEACP`, built in `~/Code/QuakeEACP/build`
  (kept).
  - Commands: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    -DQEACP_PLATFORM=EACP`, then `cmake --build build`. It built 1337/1337 steps on
    the first try once SDL was out of an EACP-only configure (below):
    `ioquake3-eacp`, `ioq3ded`, the game `.so`s and the QVMs.
  - The SDL client is **not built** there. The box has no SDL2 development files
    (`sudo dnf install sdl2-compat-devel` provides them). The default
    `QEACP_PLATFORM=BOTH` now stops with that advice instead of a bare
    `find_package` error.
  - `ldd ioquake3-eacp`: libc/libm/libstdc++/libgcc_s, wayland-client/cursor,
    libdecor, xkbcommon(-x11) and the xcb family. **No SDL, no GL, no OpenAL.**
    Vulkan (volk), audio (miniaudio) and curl are loaded at run time.
  - Smoke tests on the Q3A demo data (`regression/fetch_demo_data.sh`, which now
    works, into `~/Data/q3demo`):
    - `ioq3ded +map q3dm1 +addbot sarge` runs the map with a bot and quits
      cleanly.
    - `ioquake3-eacp +map q3dm1` on the KDE Wayland session (`WAYLAND_DISPLAY=wayland-1`)
      boots on Vulkan (Apple M1 Max, swapchain 2560x1440, mailbox). It opens
      MakeASound at 48 kHz float32 stereo, loads the map and bots, enters the game,
      takes console commands from the tty, and `quit` shuts it down with exit 0.
  - Warnings: only the stock ones, gcc 16 LTO `-Wstringop-overflow` in
    `botlib/l_memory.c` and opus. The eacp C++ is clean.
- **macOS** (built on `macbook`: M5 Max, Xcode 27.2, Apple clang 21, CMake 4.4,
  Ninja; run on studio). The checkout is `~/Code/QuakeEACP` on `macbook`, built in
  `build` (kept).
  - The default configure (`QEACP_PLATFORM=BOTH`) built 1534/1534 steps:
    `ioquake3.app` (SDL/GL, renderer dylibs inside), `ioquake3-eacp.app` (Metal),
    `ioq3ded`, the game dylibs and the QVMs.
  - The `.app` uses eacp's plist template (`eacp_bundle_plist_template`), not
    `Info.plist.in`. It is filled from ioq3's identity: bundle id
    `org.ioquake.ioquake3-eacp`, `PRODUCT_VERSION`, the `quake3_flat.icns` icon in
    `Contents/Resources`, and the copyright. The codesign post-configure step
    covers it like every installed target (only when `APPLE_CERTIFICATE_ID` is
    set). Locally it is linker-signed ad hoc.
  - `otool -L`: system frameworks only (Metal, QuartzCore, AppKit/Cocoa,
    CoreAudio/AudioToolbox, GameController, IOKit, …), libc++ and libobjc.
    **No SDL.**
  - **R3 is handled.** The architectures are a cache default (native locally,
    `arm64;x86_64` under `$CI`), set before `project()` so ioq3 and eacp agree.
    ioq3's global IPO is set after the `CPMAddPackage` calls. eacp turns on
    Release LTO for its own libraries itself, which is its policy, not a leak. A
    universal build (`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"`, LTO on) built
    1535/1535 steps, and every binary is `x86_64 arm64`.
  - Smoke tests on studio with the demo data: `ioq3ded` runs q3dm1. `ioquake3.app`
    reaches the game on GL (Apple M4 Max) with MakeASound sound. `ioquake3-eacp.app`
    boots on Metal, opens MakeASound at 44.1 kHz, loads q3dm1, enters the game and
    quits with exit 0.
  - Warning: `ld: reducing alignment of section __DATA,__common from 0x8000 to
    0x4000`, on all three executables. It comes from ioq3's own C, and the SDL
    exe has it too.
- **G10 fallback timer** (`code/eacp/FallbackTimer.{h,cpp}`, owned by `App`).
  - `View::update` stamps the time. A 60 Hz eacp `Threads::Timer` calls
    `view.update({})` itself once update has been silent for 100 ms, and only after
    the display link's first tick, so the engine still starts on a sized window.
    Input polling and the quit check therefore run the same on fallback frames.
  - It prints when it takes over and when it hands back.
  - It is on for macOS and Linux. On Linux, eacp's Wayland `GPUView` deliberately
    stays idle while the surface is hidden: no frame callbacks, so the gap is the
    same. It is compiled out on Windows (D3D12 keeps ticking, Phase 4).
  - Checked on macOS with a temporary test build that called
    `setContinuous(false)` 18 s in and back on 6 s later. The timer took over
    within 0.1 s, console commands kept running while paused, and it handed back
    on resume.
  - Not checked: a real minimise or occlusion. Studio's screen was locked, and
    System Events got no window from the process. Also not checked: anything
    on Linux.
  - **Since 5a's integration**, the engine's frame runs in
    `View::render`, so the timer watches `render` instead (stamped at its end,
    so a long frame such as the engine's start is not taken for a stall) and
    calls `View::stepWithoutFrame`: input, the quit check and `QEACP_Frame`
    with no `GPU::Frame` open. renderergl2's eacp backend then drops every draw
    and clear, opens no pass, presents nothing and refuses readbacks (G21);
    texture and buffer uploads still land. Still compiled out on Windows.
  - Run for real on Linux (`linux`): with the KDE session locked, KWin sends no
    frame callbacks after the first frame; the timer took over, the menu run
    went on frame-less to its `quit` and exited 0 (its gate frames are black,
    as nothing was rendered). In a run whose headless KWin went away mid-run,
    it took over and the engine quit cleanly too. A take-over and hand-back
    pair was seen under gdb, where the engine's start took over 100 ms. Not
    run on macOS: studio was locked again, osascript has no assistive access,
    and `NSRunningApplication.hide` is refused while locked.
- Shared CMake changes:
  - `cmake/libraries/sdl.cmake`, `renderer_gl1.cmake` and `renderer_gl2.cmake` now
    skip SDL and the GL renderers unless the SDL client is built. 5a keeps the eacp
    exe's renderer in its own `renderer_gl2_eacp.cmake`, so the guard doesn't touch
    it.
  - `cmake/compilers/gnu.cmake` keeps ioq3's C-only warning flags
    (`-Wstrict-prototypes`, `-Wimplicit`, `-Werror-implicit-function-declaration`, …)
    on C/ObjC. gcc had warned on every eacp C++ file.
  - Windows (`win`, a fresh `C:\Build` tree, since removed) still configures and
    builds all 1750 steps with no warnings.
- Not verified yet (all in remaining work step 1, top): X11 (only Wayland ran);
  gamepads and keyboard/mouse input on both platforms (no one at the boxes); a
  `.app` launched from Finder or `open`, with no `+set fs_basepath` (the default
  basepath goes through `Sys_StripAppBundle`, unchanged but not exercised); G8's
  macOS modifier keys.

---

## 4. Pipeline cache and shader composition (design notes)

**Pipeline key** (the Quake3e idea: `vk_find_pipeline_ext` over a `Vk_Pipeline_Def`):

```
program family + permutation bits      (generic 6 bits, lightall 7, fog 3, …)
GLS blend src/dst, depthmask, depth func/test, polymode   (stateBits minus ATEST)
cull (front/back/none, mirror-flipped), polygon offset on/off, colorWriteMask
vertex layout id (attrib mask + vertex/bone animation streams)
target signature (color formats, depth/stencil format, sample count)
global config hash (latched cvars that were #defines)
```

Keep it as a 64-bit packed key into a flat hash map of `RenderPipeline`. In practice
Q3 content produces a few hundred live keys per map. Warm them by drawing each
registered shader once in `RE_EndRegistration` (which already "draws a tiny polygon
with each texture").

**Permutations as composition.** Each GLSL `#ifdef` becomes a C++ `if` on a flags
struct evaluated **while `define()` records the graph**. The shader text never sees
the branch.

```cpp
struct GenericFlags { bool deform, tcgen, vertexAnim, boneAnim, fog, rgbaGen; };
struct GenericShader : ShaderProgram {
    explicit GenericShader(GenericFlags f, const RendererConfig& c) : flags(f), config(c) { compile(); }
    void define() override {
        auto pos = flags.vertexAnim ? lerpPositions(...) : flags.boneAnim ? skin(...) : position;
        if (flags.deform) pos = deformVertexes(pos, normal, u.deformGen, u.deformParams, u.time);
        auto uv = flags.tcgen ? tcMod(tcGen(...), u.texMatrix) : texCoord;
        ...
    }
};
```

The shared pieces are free C++ functions over EDSL handles, written once:
`deformVertexes`, `tcGen`, `tcMod`, `rgbaGen`, `fogFactor`, `skin`, `lightAllBRDF`
(the specular model per gloss mode) and `parallaxOffset`.

Latched-cvar defines go in a `RendererConfig` captured at `R_Init`, because a
`vid_restart` rebuilds. Values that change without a restart (`r_parallaxMapOffset`,
`r_deluxeSpecular`) are **uniforms, not `overrideConstant`s**: on D3D12 every distinct
override value set is a run-time FXC compile, and precompiled DXBC covers the defaults
only (G15).

The 75 uniforms become a per-family uniform struct, filled from the existing
`uniformBuffer` cache.

**Conventions to fix once, in the backend, not in callers:**

- **Clip z** is [0,1] in eacp, [-1,1] in GL. Adjust the projection in
  `GL_SetProjectionMatrix` (`Maths::Mat4` is right-handed with [0,1]; reversed-Z is
  available).
- **Clip y is up.** Framebuffer, viewport, scissor, `fragmentCoordinate`,
  `Texture::read` row 0 and texture v=0 are all top-left on every backend.
- **No flip** for uploaded images, or for `gl_FragCoord`-style lookups into eacp
  targets.
- **Flip** when sampling render targets with GL-derived coordinates: fullscreen-quad
  texcoords, `FBO_Blit` boxes, `CopyTexSubImage` offsets, viewport/scissor y, and
  `glReadPixels`-order readbacks. Do it in the RHI.
- **Front face:** eacp's default (CCW in clip space, y up) already matches GL's.
  Change it only if the backend y-flips the projection. The mirror cull flip
  (`GL_Cull`'s `isMirror`) carries over.

---

## 5. Risks and expected eacp gaps

Numbered `G#` so eacp issues can refer to them. G1–G15 are from an audit of eacp
`origin/develop` @ `4c42f99e`; G16 on were found during the port, and their statuses
are as of when they were found. G25–G29, G33–G39, G41–G49 and G58–G69 are unused. Gaps marked
"ours" are in this port, not eacp. Rows marked **no-goal** are kept as a record and
are not worked on; filing eacp issues is a non-goal.

| # | Gap / risk | Status | Where it bites | Workaround |
| --- | --- | --- | --- | --- |
| G1 | **Depth clamp** has no pipeline field | **workaround** (5e); open in eacp on all backends (D3D12 hard-codes `DepthClipEnable=TRUE`) | sun shadow cascades (`VPF_DEPTHCLAMP`): their depth fill, drawn by the generic program (not `shadowfill`, which is `r_dlightMode 2`'s) | 5e: `QEACP_GENERIC_DEPTHCLAMP` while `RHI_SetDepthClamp` is on: the vertex goes out at clip z = w/2 (never near- or far-clipped) and the fragment writes `clamp(z/w, 0, 1)` from an interpolated (z, w), which is exactly GL's clamp; it costs early depth testing on those draws and would lose a polygon offset (the depth fill draws none). eacp: `RenderPipelineDescriptor::depthClamp` (Metal `setDepthClipMode`, D3D12 `DepthClipEnable=FALSE`, Vulkan `depthClampEnable`) |
| G2 | **Wireframe** (`GLS_POLYMODE_LINE`) | **no-goal**; open (fill mode hard-coded; WebGPU has no polygon mode) | `r_showtris`, debug only | Cut, or line topology |
| G3 | **RGTC/BC4/BC5** | **closed** (BC4/BC5 added) | `r_ext_compressed_textures` normal maps | — |
| G4 | **Many small streaming uploads per frame.** Q3 flushes `tess` per shader change (thousands of draws). | **addressed** (`StreamingBuffers` on the D3D12 upload heap; dhewm3 gap 28 closed) | the VAO cache, 2D | Measure early on `win`. |
| G5 | **D3D12 run-time HLSL compile** of hundreds of permutations | tooling exists (`EACP_SHADER_SET`, `D3D12PipelineCache`, `ShaderWarmUp`); override recompile cost remains (G15) | hitches on first sight of a shader | Precompile the default config, warm up at registration |
| G6 | **Cube render target per-face pass** with mips, and cube sampling with LOD in `lightall` | **supported, used** (5f-B: `ColorTarget::slice` on a cube with `beginMultiTargetPass`, the face's depth plane, per-face `generateMipmaps`, `sampleLevel` on `TextureCube`; RGBA8 cubes, so the sRGB mip caveat does not arise), except GPU mips on WebGPU (G14) | cubemaps | A face is drawn with clip y negated and the front face reversed (GL's row 0 is the viewport's bottom) |
| G7 | Fragment-coordinate builtin (dhewm3 gap 27) | **closed** (top-left, pixel centres at .5, all backends) | SSAO, shadowmask (screen-space lookups) | — |
| G8 | Modifier keys, mouse buttons 4/5, wheel | **partial**: Windows/Linux view callbacks deliver modifier keys, macOS doesn't (dhewm3 gap 9; workaround since Phase 4: `Input::syncModifiers` polls the window's modifiers each frame on macOS, not yet pressed by hand, remaining work step 1); the rest is a **no-goal**: `MouseButton {Left,Right,Middle,Other}`, so no `MOUSE4/5` (gap 15); wheel is on view callbacks but `GameInput` has no scroll event (gap 31); `backendOwnsKeys/Mouse` are private (gap 30) | `K_SHIFT`/`K_CTRL`/`K_ALT` binds, `MOUSE4/5`, `MWHEEL` | Wheel from view callbacks; file the rest |
| G9 | Text input / IME vs positional keys | **partial**, IME a **no-goal**: `KeyEvent::characters` works for `SE_CHAR`; no desktop IME/composition | console typing, `SE_CHAR` | `KeyEvent::characters`, as dhewm3 did |
| G10 | Display-link continuous mode pauses | **open, broader**: on macOS it also stops when the window is minimised, ordered out or fully covered, with no opt-out (dhewm3 gap 13). On Linux/Wayland `GPUView` stays idle while the surface is hidden (no frame callbacks) | gate captures, listen servers, net and sound stall | Windows: none needed, as D3D12's `GPUView::update` keeps ticking while minimised (checked in Phase 4). macOS and Linux: **done**, `code/eacp/FallbackTimer` steps the engine at 60 Hz after 100 ms without a `render` (early Phase 7; since 5a's integration through `View::stepWithoutFrame`, G21). `caffeinate`/`SetThreadExecutionState` during captures |
| G11 | **EDSL uniform arrays** | **workaround** (5c; README's `Array<T,N>` has no type) | bones (`MAX_GLSL_BONES`) | 5c: bone rows streamed per draw into a `Uniform<InputBuffer>`, `read4` ×3 per bone |
| G12 | **EDSL per-vertex multi-stream and integer vertex attributes** | **workaround** (5c; per-vertex slot 0 only; extra slots per-instance only) | MD3 two-position lerp, IQM bone indexes | 5c: a storage side buffer per static vao indexed by `vertexId` (all MD3 frames; IQM indexes and weights as floats) |
| G13 | **8-slot codegen texture budget** shared with samplers; baked sampling has no anisotropy/mip-filter choice | **no-goal**; open, within budget | `lightall` (7 bundles; 5f-B: 7 textures of 8 with the cube) | Share samplers across textures; fixed sampling per family |
| G14 | **WebGPU**: no occlusion queries, no GPU mip generation, no readback inside a frame | **worked around** in the renderer (`web-port`), no eacp change | flares, sun rays, mips (cubemaps too), gate captures | mips by render passes (`generateMipsByPasses`, bit-identical to Metal's `generateMipmaps` over the gate); flares' depth test and fade on the GPU (`r_flareGpuTest`); sun rays without their query; gate frames read from the canvas in JS |
| G15 | **D3D12 override-constant recompile**: each distinct override value set is a run-time FXC compile; precompiled DXBC covers defaults only | **no-goal**; avoided (uniforms) | any `overrideConstant` changed at run time | Uniforms instead (§4) |
| G16 | **No uncapped `GPUView` update mode**: `update` runs at most once per display refresh (found in Phase 4) | **no-goal** (performance) | `timedemo` is capped at the display rate (32 Hz on `win-desktop`, through its remote display adapter); the eacp gate and benchmarks need it uncapped | None while each `Com_Frame` is tied to a present: needs an uncapped mode (present without vsync, update as fast as possible) |
| G17 | **`KeyCode` gaps** (found in Phase 4) | **no-goal**; open: no Insert, Pause, PrintScreen, ScrollLock, NumLock, F13–F15 or Menu; keypad Enter arrives as Return on Windows | binds on those keys; `K_KP_ENTER` | None |
| G18 | **No `WM_XBUTTON*` handling on Windows** (found in Phase 4; see G8) | **no-goal**; open | `MOUSE4`/`MOUSE5` | None |
| G19 | **`WM_SYSKEYDOWN` goes to `DefWindowProc`** on Windows (found in Phase 4) | **open**, not tested (remaining work step 1): a lone Alt or F10 may open the window's system menu and take the keys | Alt and F10 binds | Handle `WM_SYSKEYDOWN`/`WM_SYSKEYUP` as key events and swallow them (keeping Alt+F4) |
| G20 | **`quake3://` protocol handler on macOS** (found in early Phase 7). The SDL client gets the URL through `SDL_DROPFILE` (`sdl_input.c`) and declares `CFBundleURLTypes` in `Info.plist.in`. The eacp app has neither, and it is not checked whether eacp exposes an open-URL (Apple event) callback | **no-goal**; open | connect-to-server links on macOS. `--uri` on the command line (Windows/Linux) still works through `sys_main.c` | Add `CFBundleURLTypes` with `eacp_append_plist_xml`, and route eacp's open-URL event (if there is one, else file it) to `Sys_ParseProtocolUri` |
| G21 | **A `Frame` exists only inside `GPUView::render`** (found in 5a) | **workaround** | the engine frame has to run inside `render`, so whatever steps the engine without a render (Phase 7's macOS/Wayland fallback timer) has no frame to draw into | 5a runs `QEACP_Frame` in `render`. The fallback timer calls `View::stepWithoutFrame`, whose draws the backend drops (no frame open: no pass, no present, no readback); uploads still land. Run on Linux. Or eacp could let an app begin a `Frame` on demand |
| G22 | **No device limits query** for the largest texture size (found in 5a) | **worked around** on the Web: the page's device's `maxTextureDimension2D` (eacp's WebGPU.js asks for the adapter's highest limits; 16384 on studio's Chrome), 8192 without one | `glConfig.maxTextureSize`, which decides when images are scaled down | 16384 hard-coded on the desktops (the D3D12 and Metal floor) |
| G23 | **Every GL texture becomes RGBA8 on the CPU** (found in 5a) | **workaround**, partly closed in 5d: `GL_RGBA16F`/`GL_RGB16F` are `RGBA16Float` and `GL_R32F` `R32Float`; the RHI still converts `GL_RGB`/`GL_LUMINANCE`/`GL_ALPHA` sources and the internal-format swizzles into RGBA8 before upload, and `GL_RGBA16` (HDR `.hdr` lightmaps, absent from retail data) to RGBA8 | memory, and 16-bit images | Map `GL_R8`/`GL_RG8`/`GL_RGBA16` to eacp formats when content needs them |
| G24 | **Linux `GPUView`: stopping continuous mode from inside `update()` is a use-after-free** (found integrating 5a with Phase 7) | **workaround** | `setContinuous(false)` reassigns `stampedTick`, the `DisplayLink::timedTick` closure that is running `update()`; the closure (and the `this` it captured) is freed, and the tick's `render()` goes through it. `View::quitIfEngineHas` did this on the engine's quit: SIGSEGV in `GPUView::Native::render`, caught by ioq3's handler, exit code 2 (3 of 3 menu runs) | The view no longer stops continuous mode on quit (`render` does nothing once quitting, and `Apps::quit` ends the loop). eacp: defer the reassignment, or keep a copy of the callback while it runs |
| G30 | **A texture with `mipLevels` and null pixels is silently invalid** (found in 5b) | **workaround** | the pixel-pointer `Texture` constructor refuses `mipLevels` with no pixels (documented: "a texture only the CPU fills, there being no chain to take") and gives an invalid texture with no message; 5a made every mipmapped image that way, and they all drew white | Create from an empty `TextureSubresource` span (`Device::makeTextureFromSubresources`' shape) and upload each level with `updateSubresource`. eacp: say so in a debug message, or accept null pixels with `mipLevels` as "uploaded later" |
| G31 | **`r_dlightMode 2` (dlight cube shadow maps)** is not drawn by the eacp backend (found in 5c) | **closed** (5f-B) | shadowed dlights: `R_RenderDlightCubemaps` renders 6 views per dlight, copied into cube faces | The latch is gone; the views and the face copies (`QEacpR_CopyToCubeFace`) run as on GL. `shadowfill` is not written: the views are `VPF_DEPTHSHADOW` too, so only their depth prepass draws and `RB_RenderShadowmap` is unreachable, in GL as well, and nothing samples the cubes; GL's mode 2 picture is mode 1's (800/800), and eacp's is too |
| G32 | **Flare occlusion costs a wait per view** (found in 5c) | **no-goal** (performance), ours | `r_flares 1`: `QEacpR_TestDepths` flushes the frame and waits for the query results, as the GL readback stalled | Read the previous frame's results instead (a frame of latency, as Quake3e does), at the cost of the gate's determinism (R8) |
| G40 | **No depth-only render target** (found in 5d): a depth plane belongs to a colour target (`TextureDescriptor::depth`; `DepthTarget` names another target's plane) | **workaround** (5e), as GL does | the sun's four shadow maps and the projected shadows (5e/5f): GL's FBOs there carry a dummy RGBA8 colour renderbuffer anyway (the engine's own FIXME), so the same works here at the same cost | 5e: the dummy renderbuffer is the target owning the shadow map's plane (5d's `depthOwner`), made with `sampleableDepth`; a depth image no FBO draws into (`tr.renderDepthImage` with `r_hdr 0`) is its own slot as an RGBA8 target whose colour nothing reads. eacp: a depth-only texture kind would save the colour plane |
| G50 | **Wayland: a `Window::setSize` right after the window maps does not stick** (found running 5b on Vulkan, under a headless KWin) | **workaround** | `GLimp_Init` resizes the 2560x1440 window to the mode (640x480); the window keeps its old size until a second request. Likely a configure that still names the old size, which `WaylandWindow::configure` takes as the floating size (not traced further). The host's resize check then ran a `vid_restart` mid-timedemo | `IN_Frame` asks for the mode's size again with a fixed `r_mode` instead of restarting (only `r_mode -2` restarts). eacp: ignore a configure size older than the client's last `setSize` for a floating window, or let `setSize` win |
| G51 | **Captures differ between arm64 and x86_64 whatever the renderer** (found running 5b on Metal and Vulkan) | **no-goal**; open, by nature | perceptual comparisons against the Windows captures: frames 356-366 of the gate demo show a bot in a different animation pose (worst mean 6.5), GL against GL as much as Metal/Vulkan against D3D12 | Compare backends within one architecture (macOS GL is the reference for Metal and Vulkan), or read the 356-366 window as known. The cause (the QVM interpreter on arm64 against the x86_64 JIT, or libm) is not investigated |
| G52 | **Scene captures (`gate scene`) are not repeatable with HDR on** (found integrating 5c/5d) | **no-goal**; open, gate method (not a renderer bug) | `RB_ToneMap` recomputes the target levels only every 6th `tr.frameCount`, and the count at a scene's capture depends on how many frames the map load drew, so two runs of one exe can tonemap with different levels: the `portal` scene (a bright animated portal) moved 3-10 in mean between runs of the same exe on D3D12 and Vulkan, `md3lerp` 0.27 on Metal. On Metal (only), a run also sometimes lands one fixed-time frame off, shifting time-animated shaders (the torch, the portal's lights) by the same amount, even with `r_autoExposure 0` | Compare scenes with `--set r_autoExposure 0` (then the same exe is repeatable, and GL against eacp is 0.002-0.005), and read a Metal GL-against-eacp scene diff of about 0.27 as this; the timedemo gate is unaffected (cold start, frames by snapshot). A fix: a scene autoexec that pins the levels phase, or the Metal host's frame stepping (G10/G21) looked at |
| G53 | **Sun shadow edges differ from GL's by a level or two** (found in 5e) | **no-goal**; open, by nature (not a bug found) | `r_forceSun 1` GL against eacp: 0.017-0.022 average mean against 0.002-0.007 without the sun; the worst frames (194-196, 384-395, about 9% of pixels) are shadow edges and, when the player stands on an edge, the whole view weapon (its mask is one point a few units ahead of the eye, so it takes one edge value) | Measured on D3D12: not the PCF rotation (`r_shadowFilter 0` gives 0.019 against 0.022) and not depth precision (eacp's depth planes are 32-bit float on every backend, GL's 24-bit fixed; quantising the cascades, the reference and the view's depth to 24 bits changed nothing measurable, so it was not kept). Left: the hardware comparison filter's sub-texel weights and rounding, which differ between APIs as between drivers |
| G54 | **A depth copy is a draw** (found in 5e) | **no-goal** (performance), ours; eacp has no depth blit or copy | the MSAA depth resolve and the direct-to-window depth copy (`QEacpR_CopyDepth`): a pass with a full-plane quad writing fragment depth, only when the view's depth is read (sun, SSAO); and the frame target is always `sampleableDepth`, which on D3D12 is a typeless resource and a pair of barriers per pass that attaches it | Make the frame target sampleable only when `r_hdr 0` without MSAA has a sun (a redefinition, as targets are now); eacp: `Frame::copyDepth` (and a depth resolve), which D3D12 and Vulkan have natively |
| G55 | **SSAO's noise is not GL's, pixel for pixel** (found in 5f-A) | **no-goal**; open, by nature (not a bug found) | `r_ssao 1` GL against eacp: average mean 0.07 (Metal) to 0.17 (D3D12) over 10-20% of pixels, against 0.002-0.007 without SSAO; with MSAA 0.35 on D3D12 | `ssao_fp.glsl` rotates its taps per pixel by `mod(123456789., 1e-7 + 256. * dot(tex, r))` and its `sin`/`cos`: a float32 quotient near 10^4 whose rounding (FMA contraction, the driver's compiler, `sin` of an argument in the thousands) decides the angle, so each backend's compiler draws its own noise of the same strength. The SSAO itself is the same picture (the feature moves GL by mean 2.27 over 40% of pixels, eacp by 2.28). Would need a hash-based rotation in both GLSL and EDSL to match exactly |
| G56 | **Sun rays are weaker on macOS, on GL and Metal alike** (found in 5f-A) | **no-goal**; open, not investigated | `r_drawSunRays 1` changes the picture by mean 0.036 on macOS (GL and Metal: the same numbers) and 0.137-0.140 on Windows GL, D3D12 and Vulkan (worst frame 183: 2.06 against 5.7-5.8), so Vulkan against macOS's GL reference reads 0.118 | Each backend matches its own platform's GL (D3D12 0.007, Metal 0.002), so not an eacp backend bug; something platform-dependent before the backend (the window, the sun-ray FBO formats). Compare Vulkan with a Linux GL build to place it |
| G57 | **eacp with MSAA is not repeatable on D3D12** (found integrating 5f) | **no-goal**; open, not investigated | `r_ext_framebuffer_multisample 4`: two cold runs of one exe are 781-789/800 hash-identical, a different handful of frames each run, by 1-22 levels (perceptual mean 0.000); plain MSAA against `p5d-eacp-msaa` 784/800, the sun with MSAA against `p5e-eacp-sun-msaa` 785/800, so it predates 5f. Without MSAA every capture is 800/800 | Compare MSAA captures with `--perceptual`. Not yet checked on Metal and Vulkan, nor on GL; the resolve (eacp's) or the driver's MSAA rasterization would be the places to look |
| G70 | **Cube sampling is always seamless** (found in 5f-B) | **no-goal**; open, by nature; eacp has no per-sampler seamless switch (Metal and Vulkan are seamless, D3D12 always) | `r_cubeMapping` against GL's default `r_arb_seamless_cube_map 0`, which filters each face alone: 0.024 against 0.012 (D3D12) and 0.016 against 0.002 (Metal) with seamless GL, the difference along face edges in the low mips | Compare against GL with `r_arb_seamless_cube_map 1`; GL's non-seamless filtering is the artefact, not eacp's |

| # | Risk | Where it bites | Workaround |
| --- | --- | --- | --- |
| R1 | **C/C++ boundary**: ioq3 is C99 and headers lack `extern "C"` | everything in `code/eacp/` | the narrow bridge header (Phase 0 item 7) |
| R2 | **Renderer as DLL** duplicates eacp statics | `USE_RENDERER_DLOPEN` | Static link for the eacp exe (Phase 0 item 4) |
| R3 | **Global LTO + universal macOS arch** applied to eacp | build time, link failures | Scope them (Phase 0 item 5) |
| R3b | **MSVC runtime mismatch** (`/MD` implicit in ioq3) and global `add_compile_definitions` reaching C++ deps | link errors, odd macro collisions | Pin `CMAKE_MSVC_RUNTIME_LIBRARY`; target-scope the definitions (Phase 0 items 5, 9) |
| R3c | ioq3's CMake assumes it is top-level (`CMAKE_SOURCE_DIR`) | embedding ioq3 elsewhere | Keep ioq3 as the root; deps via CPM (Phase 0 item 11) |
| R3d | Windows box sessions: ssh lands in session 0 (no desktop) | anything that opens a window, including the gate | Run graphical work on `win-desktop` |
| R4 | `Com_Frame` blocks in `NET_Sleep` for pacing | stutter under `GPUView::update` | `com_maxfps 0` + non-blocking sleep (the emscripten precedent) |
| R5 | GL-vs-eacp **conventions** (z range, y origin, winding) | every pass | One place in the RHI (§4) |
| R6 | **Showcase content**: retail/OA lack normal/spec/parallax maps and `q3gl2_sun` | demonstrating the port | `r_genNormalMaps`, `r_forceSun`, an HD/PBR pack (open question) |
| R7 | Cross-backend comparisons cannot be hashes | the gate | Perceptual metric with per-profile thresholds (dhewm3 used max/mean diff) |
| R8 | Occlusion-query latency and auto-exposure history | gate determinism | Pin them in the gate profile (Phase 1) |

---

## 6. Proposed scope cuts

- **renderergl1** is not ported. It stays in the SDL reference exe; vanilla mode
  (5g) is a non-goal.
- **`r_shadows 2`** (stencil shadow volumes, immediate mode, `tr_shadows.c`). Keep
  `r_shadows 1` (blob/projection) and `r_shadows 4` (pshadows).
- **Debug drawing**: `R_DebugPolygon`, the debug axis, `r_showtris`/`r_shownormals`
  wireframe, `r_measureOverdraw` (stencil readback). The cvars stay registered and
  inert, as in dhewm3.
- The **OpenAL** backend and **EFX**. Q3's software mixer is the reference sound.
- `r_preferOpenGLES`, the GL context negotiation, and the `#version 100/120` GLSL
  fallbacks.
- **Mumble link** stays (`libmumblelink.c` is not SDL), but it is Windows/Linux only
  and untested.

---

## 7. Open questions for you

1. **CI gate data.** The local gate runs on the fetched Q3A demo pak
   (`regression/fetch_demo_data.sh`). For the CI gate (remaining work step 2): may
   CI fetch the Q3A demo pak (id's demo EULA, private CI only), or must it be
   OpenArena (redistributable; not yet checked that ioq3 runs `baseoa`'s QVMs)?

The other questions from the original plan concerned dropped work (showcase
content, the vanilla bar, upstream tracking and naming after Phase 6) or are
settled by what was built (native DLLs and QVMs both on the desktops, QVMs only on
the Web; Windows, macOS, Linux, then Web; `ioq3ded` with no eacp).
