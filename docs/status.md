# Status and next steps, by runtime (2026-11-27)

PISCO is one recompiler, one package format and several runtimes ([plan.md](plan.md)). Each runtime has its own
apps, its own next steps and its own goal:

| Runtime | Runs | Next | Goal |
|---|---|---|---|
| [Xbox Series](#xbox-series) | Doom as a console app, XCL's console test app (50/50) | D3D12.X shaders from RDNA2 code | Minecraft, the Xbox Series build |
| [Windows x64](#windows-x64) | Stockfish 19, SimpleTriangleDesktop, SimplePBR; Desire, logo to ending, in Node and headless Chrome | Desire played by hand on a real GPU | desktop D3D12 titles |
| [Windows x86](#windows-x86) | Narbacular Drop, playable; Tag: The Power of Paint into its second level | Tag played by hand on a real GPU, then its later levels | 32-bit Direct3D 9 games of the 2000s |
| [Linux x64](#linux-x64) | fastfetch 2.71.0; neofetch 7.1.0 (bash, busybox); cowsay 3.8.4 (perl) | threads, signals, writes | statically linked command-line programs |
| [PS5](ps5.md) | the raymarching tech demo (CPU-drawn, AVX2): its three scenes, pad and music in the browser | more system functions, a GPU (AGC) app | PS5 homebrew |
| [Microvm x64](#microvm-x64) | Linux 6.18 and busybox lifted, as an image: `/init`'s programs print what they print on QEMU; a shell typed into in a terminal or the page; a virtio disk; a network in Node | the network in the page | Linux itself, lifted, and its programs |
| [DOS](daggerfall.md) | Daggerfall through character creation and into Privateer's Hold in Node and headless Chrome, with digital effects and FM music | saving and loading in the page | 32-bit DOS extender apps |
| [Atari 2600](montezumas-revenge.md) (experimental) | Montezuma's Revenge, playable in the page: its RAM and picture Stella's at every frame through two games to their end | its sound against Stella's | 2600 cartridges of the bank-switching schemes |
| [Atari 800XL](montezumas-revenge.md) (experimental) | Montezuma's Revenge's cartridge starts, draws and plays in the page, with no OS ROM; its recipe's session against atari800: 19 of 595 pictures equal | ANTIC's DMA, then pictures equal to atari800's | 8-bit cartridges |
| [React Native](react-native.md) (experimental) | the Expo counter, in Node and headless Chrome: its frames recorded, a touch to a frame in about 9 ms | images, `ScrollView`, `TextInput` | React Native apps without native code of their own |

## Levels

How far each recipe is checked, by the levels of [spec/sessions.md](spec/sessions.md#levels): **builds** (its
inputs give its files, the same twice; *locked* when its `recipe.lock` holds their tree digest), **starts** (its first
frame, or what it prints, as on the oracle), **plays** (its sessions' checkpoints and screens against the oracle's).

| Recipe | Base | Level | Oracle | Checked by `tests/run.sh` |
|---|---|---|---|---|
| hello32 | windows-x86 | starts | Wine | `images`, `win32` |
| narbacular-drop | windows-x86 | plays | Wine | `nd`, `ndgfx`, `ndplay`, `images` |
| tag | windows-x86 | plays (into level 2) | Wine | `tag`, `tagplay` |
| mohaa | windows-x86 | plays (menus and the level) | Wine | `mohaa`, `mohaagfx` |
| hello64 | windows-x64 | starts | Wine | `images` |
| simple-triangle-desktop | windows-x64 | starts | Wine | `st` |
| simple-pbr | windows-x64 | starts | Wine | `pbr` |
| desire | windows-x64 | plays | Wine | `desireplay`, `desire` |
| ez-mesh-render | windows-x64 | builds | Wine | none yet |
| ez-asteroids | windows-x64 | builds | Wine | none yet |
| ez-testing-chambers | windows-x64 | builds | Wine | none yet |
| stockfish | windows-x64 | starts (its bench: the nodes its release publishes) | its release's published bench | `stockfish`, `node` |
| doom | xbox-series | plays (its timedemo, frame by frame; its controls, by what the game does) | the same Doom built natively | `doom`, `doominput`, `images` |
| linux-hello | linux-x64 | starts | this Linux | `linux`, `images` |
| fastfetch | linux-x64 | starts | this Linux | `fastfetch` |
| neofetch | linux-x64 | starts | this Linux | `neofetch` |
| cowsay | linux-x64 | starts | this Linux | `cowsay` |
| ps5-raymarch | ps5 (experimental) | starts (its smoke test: 180 frames, 3 scenes) | the project's screenshots | `ps5raymarch` |
| daggerfall | dos (experimental) | builds | DOSBox | `daggerfall` |
| linux | microvm-x64 (experimental) | starts (`/init`'s programs) | QEMU | `kernel` |
| montezumas-revenge-2600 | atari-2600 (experimental) | plays (its session and two games, RAM and picture at every frame) | Stella (ale-py) | `montezuma2600` |
| montezumas-revenge-800xl | atari-800xl (experimental) | starts (its session to its end; 19 of its 595 pictures atari800's) | atari800 (libatari800, AltirraOS) | `montezuma800xl` |
| expo-counter | react-native (experimental) | plays (0, then 1 and 2 after two taps; the same frames in Node and Chrome) | none yet (its frames as first recorded, not against Android's) | `expocounter` |

montezumas-revenge-2600, montezumas-revenge-800xl, narbacular-drop, ps5-raymarch, stockfish and tag are locked
(narbacular-drop and tag from DigiPen's own download, ps5-raymarch and stockfish from their projects' GitHub
releases, which their recipes name as `url`). daggerfall's input, Steam's folder, is not pinned: the player's saves
are written into it. The two others whose inputs are pinned (mohaa, desire's download)
are locked with `pisco build --lock` from the user's own copies; desire's C++ runtime input is not pinned.

## Shared: the recompiler, the core runtime, the packages

- **Gate A (CPU and OS layer on synthetic apps): passed** in Node and headless Chrome — our own apps
  (Rust, C++ with libc++/libunwind, a multi-image app with a DLL) and XCL's console test app (46 of its
  50 checks in Node, where the 4 that read pixels back cannot pass; all 50 in Chrome, below).
- wasm32 vs wasm64 measured (`docs/memory.md`).
- **Research, an Android runtime** ([research/android-runtime.md](research/android-runtime.md)): one third-party
  app measured for a runtime with no kernel and no system image. The lifter reads its x86-64 libraries; its Dalvik
  bytecode goes to C and wasm (a fixture's output the JVM's); its own code starts on AOSP's framework under
  Robolectric, to the login screen. Not built: the class library, a collector, threads, the graphics natives.
- **Research, a machine's state as one file** ([research/state-as-a-file.md](research/state-as-a-file.md) and the pages
  it links): measured on a stack of pull requests (#85 to #90) kept at the tag `research/state-stack`, not merged. A
  running Linux was snapshotted into an AgentFS database and went on from it in another process, Chrome to Node and
  back; after the first, a snapshot of the demo image copied 158 of 1,092 chunks and the machine waited 1.3 to 1.8 ms;
  a second snapshot with 3 of 64 chunks changed pushed 59 KiB through a Turso sync server on this machine (its cloud
  not checked); the guest wrote 16 MiB into the file over virtio-9p in 2.3 s. An app's saves went into the same
  file. A running game's own snapshot is researched only: Doom's memory is 14.1 MiB of non-zeros, and a replay of its
  input reaches the same 7,156 frames. Nothing of it is on `main`; it is taken again in pieces, state off unless asked
  for.
- **The Android runtime** ([android.md](android.md)): one Android process on the system image's own ART and
  framework, with no Android system under it. Natively (the oracle, `android/`) a third-party app reaches its login
  screen and its login request is answered. On the lifted machine (`base/android-x64`, `recipes/android`, in Node)
  ART prints a hello program and exits 0, and the app's login screen matches the oracle's but for the text cursor's
  20 pixels; typed into, its login request's answer is the oracle's to the pixel. A library's lift is kept wherever
  the library is mapped (`pic_delta`): the first run lifts for about 45 minutes on 8 cores, and a run with the
  lifts kept lifts nothing and shows the login screen in 40 s. Signed in on the machine in Node, as one device from
  run to run (`SW_DISK_KEEP`), with today's date (`SW_DATE`) and the CA certificates on the disk. Its media plays
  there: video and AAC sound decoded by the host (ffmpeg in Node, WebCodecs in the page), and with ART's compiled
  code a live 1080p HEVC stream at about 31 new frames a second, its sound in step, 10 minutes without a restart.
  In the page (headless Chrome, from the exported tree, its network through a relay on the computer serving it):
  the app's first frame 14 s after it starts, signed in, a live stream's sound playing in step; no picture there
  (headless Chrome on Linux decodes no HEVC). The page's modules: only what a training run met, and what a run
  cannot foresee, 1,062 MB (`tools/android/page-lift.mjs`). In progress: typing in the page (AR4).
- **App images**: `pisco build` makes an image FROM one base per runtime (`bases/`), the only list of the
  runtime's files; one app of each base is built twice with empty caches to equal digests (`tests/run.sh images`).

## Xbox Series

- **Graphics, sound, input and saves on a console app: Doom** (step 3 of the graphics ladder; `fixtures/doom`,
  `docs/journey.md` §3.9). D3D12.X → WebGPU in headless Chrome, XAudio2 → AudioWorklet, GameInput from the page,
  XGameSave's folder kept in OPFS. Its `-timedemo` frames, read back from WebGPU, equal native doomgeneric's on
  every frame native draws deterministically. Video: `fixtures/doom/video.sh`. Its controls are checked by what the
  game does (shots, turns, moves) from the keyboard, the mouse under Pointer Lock and a gamepad, and native Doom given
  the same events plays the same game ([input.md](input.md)). It plays by touch too: its listing's controls drawn on a
  touchscreen as its gamepad, checked in headless Chrome and by hand on an iPhone ([player.md](player.md#touch)).
- **XCL's console test app: 50 of 50 checks** in headless Chrome (step 4 of the ladder; `docs/journey.md`
  §3.10, `tests/gfx/xcl.sh`): D3D12.X's UMA memory and console methods, DirectStorage, MFPlat, XG, XAudio2
  with XMA2 / Opus. What passing does not cover is listed in §3.10 (no raytracing, our own XG layout, no
  RDNA2 shaders yet).

### Next, toward its goal (Minecraft, the Xbox Series build), in the order it probably needs them

The graphics ladder is done up to Minecraft (steps 1–4: SimpleTriangleDesktop and SimplePBR, now Windows x64
apps; Doom; XCL's checks). What is left before and during step 5:

1. **The Minecraft files** (`docs/first-run.md`): every Minecraft-specific answer waits on them, among them
   which imports are missing, which shader stages it uses and whether it needs wasm64. `tools/census.sh
   <folder>/Minecraft.Windows.exe` answers those in minutes without running the game.
2. **Shaders, RDNA2 → WGSL**: the console ships GPU machine code. The census and the decoder exist
   (`crates/shaders`, from XCL); the translator is the big piece, with XCL's HLSL emitter (`gpu/recomp/emit.rs`)
   and its instruction tests as the reference. Steps 1–4 do not exercise it: their shaders are DXIL.
3. **WebGPU's limits**: no mesh shaders, no bindless heaps (XCL saw Minecraft use eight heaps of 73,727
   descriptors), no 64-bit atomics. The answer (per-draw bindings, compute emulation) is decided after the census.
4. **MSVC C++ exceptions**: FH3 works with the real `vcruntime140` (`docs/journey.md` §3.20), and FH4, which
   current `cl.exe` emits, with the real `vcruntime140_1` since Desire (MSVC 14.38) threw and caught through it
   ([desire.md](desire.md#progress), D2).
5. **Audio**: PCM, XMA2 and Opus voices play (FFmpeg); each XMA buffer is decoded whole when it is submitted,
   so XMA streamed across buffers is not handled, and XAudio2 has no device callbacks yet.
6. **Speed**: lifted code runs ~1–3× native ([speed.md](speed.md), and [research/daisy-speed.md](research/daisy-speed.md)
   for the first half of the work: flags are lazy and their helpers always inlined, registers stay in wasm locals
   across guest memory accesses, long loops reach V8's optimizing compiler). Stockfish 19 is about 2.1× native on the
   Linux machine (335 k nodes/s where its SSE4.1 build does about 700 k), and on an M1 at 0.79 of the speed of DAISY's
   Rosetta output. Next: registers as locals with a store and reload around calls out, cheaper guest calls, AVX2
   paths (the virtual CPU reports up to SSE4.2 and POPCNT, no AVX), wasm64 only when needed.

Done since the first version of this list: D3D12.X (Doom, XCL's checks), GameInput readings (keyboard and
gamepad, from the page), saves kept in OPFS in the browser and in a folder in Node (`SW_SAVES`).

## Windows x64

- **A real 64-bit Windows program** (Stockfish 19's official build, MinGW-compiled, 103 MB) runs bit-exactly:
  `bench` searches 2,497,913 nodes, the signature published with the release, at 335 k nodes/s in Node on
  the Linux machine and 493 k on an M1 (152 k and 203 k before the speed work, [speed.md](speed.md); Chrome not
  measured since: ~111 k before).
- **msvcrt.dll for 64-bit apps that import it directly**: `printf`, `fprintf`, `sprintf`, `_snprintf` with their
  arguments in the call, and `qsort`, equal to Wine's (`fixtures/crt64`, `tests/run.sh win64`). Still in the 32-bit
  runtime only, so a stub for a 64-bit app: `rand`, `srand`, `sscanf`, `_itoa`, `wcstombs` and a few more.
- **The graphics ladder's steps 1–2**: SimpleTriangleDesktop (both builds, through DXGI, with Microsoft's C++
  runtime DLLs lifted and MSVC C++ exceptions) and SimplePBR (DirectXTK12, PBR with image-based lighting, HDR)
  render in headless Chrome (§3.20, §3.21).
- **Desire** (DESI:Re v0.1, a maze escape on its author's C++20 / Direct3D 12 engine), the first third-party
  D3D12 game: census and oracle done ([desire.md](desire.md)). `pisco build` makes its image from the zip and the
  user's C++ runtime DLLs; under Wine it runs on vkd3d and lavapipe, and Wine's log gives the seeds of its random
  maze. In Node, strict, it now runs from its logo to the maze and its end pictures, with Wine's start-up calls
  and, from Wine's seeds, Wine's maze (D1: a window with a message queue, WIC on stb_image, D3D12 Memory
  Allocator's methods, shaders compiled by `pisco build`); its C++ exceptions, MSVC's FH4, are caught (D2).
  Played in Node on the virtual clock with the keyboard (D3): logo, GAME OVER, the goal, with Wine's apps and
  Direct3D 12 methods; in headless Chrome its still screens are within 0.3 of 255 of Wine's (D4). Next: played
  by hand in a desktop browser on a real GPU.
- **ezEngine 26.9** ([ezengine.md](ezengine.md)), the reference engine before Skyrim: its release's samples on
  Direct3D 11. Census and oracle done (EZ0): MeshRenderSample is 4.7 million lifted instructions and needs 211
  functions the base does not answer, `D3D11CreateDevice` among them; under Wine on llvmpipe the samples draw on
  Direct3D 11 from the release's precompiled shaders. Direct3D 11's fixtures of our own (DX0, `fixtures/d3d11`) run
  under Wine with real shader model 5.0 bytecode; what they print is recorded. Direct3D 11 itself (DX1,
  `rt/windows-x64/d3d11.c`) draws three of them in Chrome within 2 levels of Wine's pictures but for edge pixels,
  and runs the compute one with Wine's numbers (DX2). DX2's second part adds `GenerateMips`, cleared unordered access
  views, slices of arrays and cubes as targets, 4-sample multisampling with a real resolve, queries that do not wait
  (occlusion counted), and the context's `Get` methods: two fixtures more, both within 2 levels of Wine's pictures.
  Deferred contexts answer `E_NOTIMPL`; a geometry shader is made and a draw with one bound is skipped. Its shaders translate to WGSL (SH0): 183 of the 185
  different ones, the other two geometry shaders. The image carries them, translated at build time from a recipe's
  `[shaders] translate` (SH1). A DXBC shader the app compiles at run time is translated by the GPU back end, in the
  page and in Node, when it is first used (SH2). EZ1: MeshRenderSample runs in Node, strict, through Tracy's start
  and ezFoundation's first lines, to its reservation of the address space below 4 GiB, which a wasm32 build cannot
  give it; it is built as wasm64. EZ2: as wasm64 it draws its first frames in headless Chrome, the torus and sphere
  of Wine's picture, its own two shaders compiled by Microsoft's `d3dcompiler_47.dll` lifted with it and translated
  by the page. For EZ3, the 27 functions Asteroids and Testing Chambers imported that nothing answered are answered:
  the registry for 64-bit apps, XInput on the host's gamepad, `_open` and the CRT's other missing files and
  processes, and `D3DReflect` on DXBC, which reads each of the release's 234 cached shaders as Microsoft's did for
  ezEngine (`tests/run.sh d3dreflect`). DX3: Asteroids' frame draws in headless Chrome, its asteroids and four ships
  where Wine's picture has them: a depth buffer read as a float texture, a pixel shader's 17 textures folded under
  WebGPU's 16, empty slots read as zeros, and two fixes to `d3d11.c`'s tables (an image built before them draws
  too). On SwiftShader a full frame takes 3 to 8 seconds. EZ3's input: a 64-bit app gets raw input (`WM_INPUT`,
  `GetRawInputData`), which is how ezEngine reads its keys, and the legacy keyboard and mouse messages after it,
  with `WM_CHAR` from `TranslateMessage` for its console's text (`tests/run.sh rawinput`); played on Asteroids' image in Node (`start.json`: its keys reach the game and Escape
  ends it, after a session rule for a long frame, [ezengine.md](ezengine.md#asteroids-session-ez3-played)). The
  ships' colours, measured pass by pass (`&passprobe`): the scene under them is Wine's to within 3 levels, and the
  glow is the engine's bloom, which Wine's picture lacks and the editor's thumbnails, made on Windows, have. For
  EZ4, the 14 UCRT functions Testing Chambers' `ezPlayer.exe` imported that nothing answered are answered: the wide
  file functions, `fgetwc` / `fputwc`, and the time names and `_Strftime` msvcp140 uses; `fixtures/ucrt` prints what
  it prints under Wine (`tests/run.sh ucrt`), and the census of `ezPlayer.exe` names none missing (607 of its 4,971
  imports answered by the base). Its image starts in Node and reads its FMOD configuration, after two fixes: room
  for its 12,923 imports (the runtime's tables held 8,192 and the rest overran its locks) and `fxsave` lifted in
  programs. Then it stopped in FMOD's `memset`, on a switch whose sum lands in the base register (`add r9,rax; jmp
  r9`); the lifter recovers it now (LF3), and none of the other 912 `jmp reg` in its 41 modules is a switch. Then it
  asserted in ezFoundation's `ReplaceSubString`: a chunk of the function, an entry of its own, read the flags of the
  function's compare, and a lifted function's flags started at zero. A jump into a function that reads them first
  now passes them in the Cpu (LF4; 2,185 such jumps in the 41 modules). Then it loaded its scene, presented 1,101
  frames of its loading screen and stopped at its first indirect draw. DX4: `DrawInstancedIndirect`,
  `DrawIndexedInstancedIndirect` and `DispatchIndirect` read their arguments on the GPU (WebGPU's indirect calls
  take Direct3D 11's layouts), and every `ID3D11*` method ezEngine's renderer calls is answered or refused on
  purpose (`OpenSharedResource`, the hull and domain shaders, the geometry shaders' draws: the two geometry shaders in the release's
  cache belong to the loading and missing material and to Jolt's debug meshes). The run's 952 "inconsistent" texture
  writes were the null back end's check taking every texel as 4 bytes. `fixtures/d3d11/indirect` draws Wine's
  picture in Chrome, 0 % of pixels apart (`tests/run.sh d3d11`). In headless Chrome on an M1 it overflowed the stack
  while loading its scene: a loop in ezCore crossed the chunks of a function MSVC split, each lifted as a function,
  so every turn nested three calls. LF5 lifts a function's chained chunks with it, so the loop is `goto`s
  ([ezengine.md](ezengine.md#a-loop-across-chunks-lf5); `fixtures/switch`'s `lp1`, a million turns; in the 41
  modules 325,660 functions become 255,886, the same switches and `jmp reg`). Built again, it runs in Node, strict,
  for 50 minutes with no import unanswered (EZ4's gate), and it draws in Chrome on that M1 (Metal, `GPU=host`): the
  first room, its sky and shadows, the weapon and the text, after two fixes to the GPU back end (a buffer the GPU
  wrote is read back once a segment, not once a draw: 629 MB; a compute shader's storage texture takes the bound
  view's format, `r8unorm` with WebGPU's `texture-formats-tier1`). Its session's checkpoints fall on frames 830 and
  896, at 17.4 frames a second (1920 x 1080); Asteroids has 60.5 there. On the Mac an image builds in 3 to 6 minutes
  (25 to 55 on the cloud machine), with the same digests. Three fixes found with Chrome traces took it to 29.7
  frames a second: `Present` no longer waits a period after a late frame, a Direct3D 11 buffer the app cannot read
  is not read back from the GPU, and a call from one lifted image into another names its function instead of
  searching all 255,886 by address (LF6; `tools/run-chrome.mjs`'s `TRACE` and `tools/trace-top.mjs`). The page's
  thread and the GPU process limit it now. On the virtual clock two runs of Asteroids' session are now the same:
  `start` at frame 901, `shooting` at frame 1135, and no pixel of difference between the runs' pictures, after the
  clock's rule for threads and four more causes found by counting what moved it (sleeps before the first frame, the
  profiler's reads of the clock, a worker taken for an idle thread, a critical section left in between;
  [ezengine.md](ezengine.md#the-same-on-two-runs)). Testing Chambers reaches its checkpoints at the same frames on
  two runs (3597 and 3846); its clock differs by 4 ms and under 1 % of its pictures' pixels differ by more than 2
  levels. Asteroids' `start` has Wine's 26 rocks within a pixel of Wine's places and its four ships. Between the
  read-back change and its fix (bytes the GPU wrote are held, not uploaded over:
  [ezengine.md](ezengine.md#testing-chambers-frames-a-second-ez7-first-part)) Asteroids drew no ship or rock and
  Testing Chambers' room was dark. Its sound (EZ6) is at Wine's level: the ambience -24.3 dB for Wine's
  -25.9 and -25.0, the same peak, and the shot ([ezengine.md](ezengine.md#testing-chambers-sound-ez6)). Not yet: its
  pictures against Wine's level by level
  ([ezengine.md](ezengine.md#testing-chambers-the-main-loop-and-its-first-pictures-ez4-ez5-first-part)). Wine on
  llvmpipe draws a frame of the scene every few minutes once it is up, and never a loaded one in 20 minutes; its
  sound is an ambience at -26 dB ([ezengine.md](ezengine.md#wines-testing-chambers-ez5-ez6-the-oracle)).
- **WASAPI** (AU0, [ezengine.md](ezengine.md#sound)): Windows Core Audio's shared mode on the runtime's mixer, for
  FMOD Studio and miniaudio, which ezEngine's samples play through. `fixtures/wasapi` (two tones, polled and
  event-driven) prints Wine's 73 lines in Node, strict, on the virtual and the host's clock, and its sound is the
  same samples on every run (`tests/run.sh wasapi`).
- **Memory past 4 GiB** ([memory.md](memory.md#memory-past-4-gib-mem0-2026-12-06)): a 64-bit app can be built as
  wasm64 (`WIDTH=wasm64`); `fixtures/memory64` checks up to 12 GiB in Node and Chrome and prints what it prints under Wine
  (MEM0, MEM1); `VirtualAlloc` reserves, commits and decommits by the page, and a 12 GiB reservation committed in
  pieces answers as under Wine (MEM2). A recipe asks for wasm64 (`[hints.pisco] width`), and a high-heap mode puts
  the heap above 4 GiB; the test apps pass in it (MEM3).
- **Files' times**: a zip step's files keep their times in the image (the `app` layer's tar mtimes, not in the tree
  digest), and the runtime reports them (`host_mtime`; GetFileAttributesExW, FindFirstFile,
  GetFileInformationByHandle, `_stat64`). MeshRenderSample's shader cache stores its sources' times: with every
  file at one fixed time it took the cache for stale and called `D3DCompile`.

## Windows x86

### Narbacular Drop, the first app

An ordinary 32-bit Windows game, by the same route (recompiled ahead of time, no
Wine at run time). Wine is the oracle it is compared with. What the game needs, measured:
[narbacular-drop.md](narbacular-drop.md). Two halves:

- **Compatibility layer**: a 32-bit mode in the lifter, a runtime built per guest width, a Win32 desktop layer
  (`rt/windows-x86/`: user32, gdi32, registry, DirectInput 8, Direct3D 9, FMOD 3), Direct3D 9 on the existing GPU
  ring with shaders generated by the runtime.
- **Recipes and images**: a recipe per app (`recipes/<app>/recipe.toml`: `from` a base, the user's
  installer by sha256, CPU features, registry values, DLL choices) built into an OCI image layout: ordered
  file layers that map onto `rt/vfs.c`'s overlay, the module, content-addressed so lifting and compiling are
  cached. An app's own layers are built locally and never published.

| # | Milestone | Passes when | State |
|---|---|---|---|
| M0 | Groundwork: toolchain script, licence map, the Wine oracle, the census | fixtures and Doom pass again; the oracle replays the session from a fresh prefix; the census answers the open questions | **done** (2026-11-24) |
| M1 | 32-bit lifter and CPU | all 91 indirect jumps of the game resolved, only MMX / SSE / 3DNow left unlifted; `hello32` and an x87 app print what they print under Wine | **done** (2026-11-24): `hello` as a 32-bit program passes 7/7 and `fixtures/x87` prints the 27 lines it prints under Wine, in Node and in headless Chrome. On the game: 349,540 instructions lifted, all 88 jump tables recovered, 8,279 MMX / 3DNow instructions left out. 3 indirect jumps stay unresolved: they are not tables but the C++ exception machinery's jumps (see below) |
| M2 | Win32 process for a 32-bit guest | the game reaches `Direct3DCreate9` under `SW_STRICT=1` with the same import sequence as under Wine | **done** (2026-11-24): the game runs its C runtime's start-up, reads `File.Ore`, registers its class, creates and shows its window, and calls `Direct3DCreate9` from the same address as under Wine. Its calls up to there are Wine's: 81 steps, repeats folded (`tests/run.sh nd`). Our Direct3D 9 then declines; the game shows its own message box and exits cleanly |
| M3 | Headless main loop (null GPU, DirectInput, silent FMOD, virtual clock, session player) | the session reaches the level in Node; Direct3D method counts equal Wine's | **done** (2026-11-24): in Node, in strict mode, the game plays the `menu-to-level` session to its end on a virtual clock: 6,256 frames in 4 s, exit code 0, the same log on every run (`tests/run.sh nd`). Frame by frame it makes Wine's Direct3D 9 calls: 27 kinds of frame are identical on both sides and cover 94 % of Wine's frames; the others are the level's, which are Wine's minus the 9 text draws a frame D3DX makes under Wine and not here, where GDI draws no glyphs yet ([narbacular-drop.md](narbacular-drop.md)) |
| M4 | Pixels: Direct3D 9 on WebGPU | checkpoint screenshots match Wine's in headless Chrome | **done** (2026-11-24): in headless Chrome (WebGPU on SwiftShader) the session plays to its end in strict mode and a PNG is saved at each of its 13 checkpoints (`tests/run.sh ndgfx`). The eight still screens equal Wine's to one level in 255 once Wine's D3DX runs the code ours runs; the menu and the level differ from Wine's by less than two of Wine's own runs differ from each other. Second part: GDI draws text with Liberation Sans (built in, OFL) through stb_truetype, measured and drawn as Wine's GDI does (`tests/run.sh gdi`: every metric, ABC width, advance and placement equal), so D3DX's level app and hint appear where Wine has them, and the level's frames make Wine's Direct3D calls (73 kinds of frame identical, covering 11,851 of Wine's 11,857 frames). Left: Wine's TrueType hinting (glyph edges differ by up to half a pixel) ([narbacular-drop.md](narbacular-drop.md)) |
| M5 | Input, sound, persistence | a scripted session places portals; music in the captured video; files survive a reload | **done** (2026-11-24): the oracle has a sound device (a PipeWire null sink, recorded). FMOD 3 plays on XAudio2's mixer, factored out (`rt/mixer.c`), with WAV, Ogg Vorbis (stb_vorbis) and MP3 (minimp3) read through the game's own file functions; on the virtual clock the mix is the same on every run (`SW_AUDIO_WAV`). Against Wine's `+snoop`: the same functions, the first 177 non-per-frame calls identical with their results (channel handles included) up to the game's first random choice of a sound, per-frame calls equal phase by phase, sounds started by family equal but for footsteps and torch pops, whose times are random; the first level's loudness within 0.4 dB of Wine's recording. The page feeds the keyboard (scan codes) and the mouse under Pointer Lock. `level1-portals` places both portals and walks out of the cage, in Node and in Chrome (its level views within 1-2 levels in 255 of Wine's on average); `system.opt`, written on Quit, survives a rerun (`SW_SAVES`) and a reload (OPFS), equal to Wine's to the byte (`tests/run.sh ndplay`). Video with sound: `recipes/narbacular-drop/video.sh` (108 s, its audio track at -26.4 dB mean, -2.5 dB peak) ([narbacular-drop.md](narbacular-drop.md)) |
| M6 | Recipes and images | `pisco build` + `pisco run` from a clean checkout; identical digests on a second build | **done** (2026-11-25): `pisco` (`crates/pisco`) builds a recipe and the user's installer (sha256-checked, extracted with innoextract) into an OCI image layout with our own media types: the base's layer, one per library, the game's, the module, and a config with the exe, display, CPU, DLL choices and registry ([images.md](images.md)). Two builds with empty caches give the same manifest digest, for hello32 and Narbacular Drop; hello32 (FROM the same base) shares its base layer blob; a registry-only change rebuilds in about a second with nothing lifted, compiled or linked, the same module blob; the registry reaches advapi32 at run time from the config. `pisco run` plays menu-to-level in Node with the 13 checkpoints of `tests/run.sh nd`, and in headless Chrome with the still screens within 0.11 of 255 of the oracle's (`tests/run.sh images`). The installer's files equal the Wine install's but for `fmod.dll` (the oracle's is UPX-unpacked) |
| M7 | Playable in the browser | a full playthrough by hand on a real GPU | **done as a proof of concept** (2026-11-25): the image of M6, served by `tools/serve.mjs` and opened in Chrome on an M1 MacBook Pro, is played by hand: "so smooth", and mouse-look under Pointer Lock feels right. Measured with the page's `&stats=1` counter (the app's own presents a 3 s interval, not capped at the display's rate): 294 to 355 frames a second in lighter views (142 to 184 draws a frame), 103 to 174 in the heaviest (318 to 322 draws a frame), against 10 to 20 on the test machine's SwiftShader; no WebGPU error and no draw left out over 4.4 M draws. A full playthrough and a scripted level 1 were dropped from the milestone: a playable game was the proof of concept asked for. Not checked by hand: Esc and a re-click under Pointer Lock, the later levels |

Decided by the census: no x86 exception dispatch, no shader translation, no clip planes or stencil for the
first level; gdi32 text is needed (memory DCs, DIB sections, a real font); Uniscribe is not (D3DX falls back
to GDI). The runtime's stack sits where the game's fixed image must load (`0x400000`), so the 32-bit profile
needs its own memory layout.

What is left for Narbacular Drop, none of it needed to play: a scripted Quit from the pause menu (its items take a
click in a band a few pixels high, and a fast scripted move lands differently on Wine's clock and ours; the scripted
check quits from the main menu; by hand it was not tried), ADPCM WAVs, Doppler and reverb, deleting the game's own files across
runs, Wine's TrueType hinting (glyph edges differ by up to half a pixel), bold faces and other font families, a full
playthrough by hand and a recording of one. The installer's `fmod.dll` is never run: the runtime's FMOD answers.

What Windows desktop titles have since M6: a recipe `FROM` a base (`bases/windows-x86/1`) with named libraries, built
by `pisco` into an app image whose layers make the C: drive and whose config gives the registry to advapi32
([images.md](images.md)); both hosts run an image (`web/image.mjs`).

What they had after M5: FMOD 3 (`rt/windows-x86/fmod3.c`: samples, streams, channels as FMOD numbers them,
3D with several listeners) on the runtime's one sound output (`rt/mixer.c`, shared with XAudio2; mixed on the app's
thread under a virtual clock), sound files decoded by `rt/windows-x86/audio_decode.c`; input from the page (keyboard,
Pointer Lock mouse) through a ring `rt/input.c` drains when DirectInput reads; a writable top layer over the
app's own folder that the host keeps (`SW_SAVES/@game` in Node, OPFS in the browser). Not yet: ADPCM WAVs, Doppler,
reverb, the other FSOUND functions (none of the 33 imports is missing, but FMOD has hundreds), deleting an app's own
files across runs.

What they had after M4's second part: gdi32 text drawn for real (`rt/windows-x86/font.c`): every
face is Liberation Sans, regular or italic, built into the module (`#embed`, SIL Open Font License), measured as
Wine's GDI measures it and rasterised with stb_truetype (17 grey levels blended as Wine blends them, or one bit),
into the DIB section a memory DC holds: `TextOutA`, `ExtTextOutA/W` (glyph indices, opaque and clipped
rectangles, alignment, advances), `GetCharacterPlacementA/W`, `GetCharABCWidthsI`, `GetCharWidthI`,
`GetFontUnicodeRanges`, `GetTextMetricsA/W`. A 32-bit app's uninitialised heap blocks are filled with `0xCD`, the
same on every host. Not yet: bold faces (no file: bold asks get the regular face), other families (Times New Roman,
Courier New), TrueType hinting, rotated text.

What they had after M4's first part: Direct3D 9 drawn. The device's state at each draw
becomes fixed-function shaders written by the runtime as WGSL (`rt/windows-x86/d3d9_ffp.c`: a pure function of a state
key, checked natively with naga), a pipeline, bindings and data, sent as explicit records on the same GPU ring
D3D12 uses (`rt/windows-x86/d3d9_gpu.c`, `rt/gpu_ring.c`, `rt/d3d12_cmd.h`) to the one back end (`web/gpu/backend.js`
with `explicit.js`; in Node `null.js` checks every record and draws nothing). The browser host plays sessions on
the virtual clock and saves a PNG at each checkpoint; `tools/oracle-wine/shot-compare.py` sets them against the
oracle's. Not drawn yet, because no app here has asked: texture stages past the first, shaders, stencil, user
clip planes, table fog, `DrawPrimitiveUP`, formats other than `A8R8G8B8` / `X8R8G8B8`, a Clear of part of a target.

What they had at M3: Direct3D 9 as a null device (`rt/windows-x86/d3d9*.c`: every object with
its references, state and bytes, state blocks, statistics; its adapter, format support, capabilities and a new
device's state are the oracle's, asked with `tools/oracle-wine/d3d9probe.c`), DirectInput 8 (mouse and keyboard,
immediate and buffered), an input state with a session player (`SW_SESSION`), the app's clock (`rt_now_us`;
virtual with `SW_CLOCK`), FMOD 3 as on a machine without a sound device, gdi32 with memory DCs, DIB sections and
fonts whose text is measured by estimate and not drawn. Not yet: real glyphs, sound, input from the page, device
loss and `Reset`, shaders, cube textures, queries.

What they had at M2: a build profile of their own (`PROFILE=win32`: the core of `rt/`
plus `rt/windows-x86/`, without the console's libraries); `rt/windows-x86/` with the start-up side of kernel32 (version,
environment, code page 1252 tables), user32 (classes, one window, the messages of creating, sizing and showing
it, sent to the title's window procedure), an empty registry, GDI objects, and a Direct3D 9 that only reports;
the loader sets an image's security cookie, as Windows does; a recipe (`recipes/<app>/recipe.toml`) gives the
build the virtual CPU's features, registry values and the shipped DLLs the runtime answers for.

What 32-bit apps have since M1: the lifter reads PE32 and lifts 32-bit code (`app.env` tells the build the
width); the runtime is built per guest width (`-DGUEST_BITS=32`: arguments on the stack, stdcall clean-up from
`tools/stdcall-sizes.sh`, the TEB on `fs`, 4-byte loader writes); a low image gets a gap between the runtime's
stack and its data ([memory.md](memory.md)). Not yet for 32-bit guests: exception dispatch (the three
unresolved jumps of the game are `_JumpToContinuation` and friends in its C runtime, reached only when a C++
exception is thrown), MMX and 3DNow (left unlifted: a recipe's `[cpu]` leaves them out of CPUID, as Narbacular Drop's and Tag's do, so apps
take other paths), `fbld` / `fbstp`, the x87 tag word and 80-bit precision. (Imports were then only the four the two
test apps call; Narbacular Drop and Tag have brought the rest.)

### Tag: The Power of Paint (2008), the second app

DigiPen's game draws everything through 16 D3DX effects compiled at run time, and plays its sound through FMOD Ex.
Built by `pisco build recipes/tag` from the installer, with Microsoft's `d3dx9_35.dll` from the installer's cab
lifted beside the exe. Measured ([docs/tag.md](tag.md) has each milestone):

- start-up: the same calls as under Wine up to `Direct3DCreate9` (699 steps);
- D3DX's HLSL compiler, as lifted code, writes the same 46 bytecodes as under Wine; the Direct3D 9 shader translator
  (vs/ps 1.1 to 2.x to WGSL) takes all of them;
- `menu-to-level1` in Node, strict: the same 76 Direct3D methods as Wine's trace, 96 counted arguments with the same
  values; in headless Chrome, level 1 within 1.4 of 255 of Wine's screenshots on average (`tests/run.sh tag`);
- `level2-paint` in Node, strict: level 2, the gun, paint and erase; FMOD Ex's first 531 loads, plays and settings as
  Wine's; `TAG.ini` kept and read back (`tests/run.sh tagplay`).

Still to do: playing it by hand on a real GPU (T6 of [the plan](plan.md)); the later levels.

### Medal of Honor: Allied Assault's demo (2001), the third app

The first OpenGL game, on id Tech 3 (Ritual's version of the Quake III engine), with game code in DLLs the engine
loads itself and Miles Sound System 6.1c beside it ([mohaa.md](mohaa.md)). What it brought to the runtime:

- **The lifter**: MMX (eight registers of their own, `c->mm[]`; each operation the SSE2 one on the low half, the
  high unpacks and the packs arranged to agree; `fixtures/mmx` prints Wine's 63 lines), `push`/`pop` of DS, ES and SS
  in a flat address space, and Miles' hand-written mixer found as code (balanced segment saves are not data).
- **Images**: a `wise` extract step (a Wise installer and the InstallShield 5 / 6 cabinets inside it, read without
  running either), `[code] load` (DLLs an app loads itself from its folder or below it, lifted with it), `[files]`
  (the settings a setup step writes).
- **The process**: DLLs loaded on demand (DllMain at LoadLibrary, PROCESS_DETACH at the last FreeLibrary, the
  sections read again on a second load), files still open at the end saved as Windows would have written them,
  wsock32's ordinals that differ from ws2_32's (10, 11, 12).
- **user32**: input as window messages (`WM_KEYDOWN`, `WM_CHAR` from TranslateMessage, the mouse's), `GetMessageA`,
  timers, the cursor (moved by the page's motion under Pointer Lock, set by `SetCursorPos`), display modes.
- **OpenGL 1.1** (`[libraries.opengl32]`, `rt/windows-x86/opengl32.c`): immediate mode and client arrays packed into
  one vertex stream, two texture units with their environments as WGSL (`gl_ffp.c`, every key validated by naga in
  `tests/gfx/gl-ffp.sh`), alpha test, fog, polygon offset, one clip plane, `glDrawPixels`, `glReadPixels`, pixel
  formats and `SwapBuffers` in gdi32. Not yet: lighting, texture coordinate generation, stencil, display lists,
  `glCopyTexSubImage2D`.
- **DirectSound** (`[libraries.dsound]`): software buffers on the runtime's mixer (no hardware buffers, no 3D).

| # | Milestone | State |
|---|---|---|
| M0 | census, recipe, oracle | **done** (2026-11-27): the build's 801 files equal Wine's install |
| M1 | lift and start in Node | **done** (2026-11-27): strict, on the virtual clock, the engine plays its logos and reaches the menu (2,649 frames, 48,715 draws, no record the null back end finds inconsistent); its console log is Wine's but for what the machines are (CPU, renderer, pixel formats, sound) |
| M2 | OpenGL's pixels in Chrome | **done** (2026-11-27): the menu within 0.4 of 255 of Wine's screenshot on average, the menus and the briefing within 0.1 |
| M3 | Sound: Miles on DirectSound | **done** (2026-11-27): the level session's sound within 0.3 dB of Wine's recording on average, the same course (correlation 0.93) |
| M4 | Played by hand | under way: how to play it is in [mohaa.md](mohaa.md#play-it); by hand on a real GPU still to do |

## Linux x64

- **fastfetch 2.71.0** ([its page](fastfetch.md)), built from its source as one static x86-64 musl program: every
  instruction lifted, run in strict mode in Node and in headless Chrome, from the lifted program and from the image
  `pisco build recipes/fastfetch` makes (`tests/run.sh fastfetch`). In the page its logo and colours are drawn (the
  page knows a terminal's colour sequences).
- **`fixtures/linux-hello`** (`tests/run.sh linux`, a default step and in CI): stdio, `printf`'s floating point,
  `malloc` and `mmap`, `qsort`, a jump table, thread-local storage, `setjmp` / `longjmp`, files. What it prints of
  its C library is what the same program prints run natively; what it prints of the machine is `expected.txt`.
- **neofetch 7.1.0** ([its page](neofetch.md)) on bash 5.2.37 and busybox 1.36.1, each lifted into a module of its
  own: 83 processes a run (82 forks, 10 programs executed), in strict mode in Node and in headless Chrome
  (`tests/run.sh neofetch`). The page is a terminal (a cursor that moves).
- **cowsay 3.8.4** ([its page](cowsay.md)) on perl 5.44.0: six runs print what the same perl prints natively, in
  Node and in headless Chrome (`tests/run.sh cowsay`).
- **`fixtures/linux-proc`** (in `tests/run.sh linux`): fork, a pipe from child to parent, execve, a script run
  through its `#!`, wait4, a longjmp across a fork, against its native run.
- A process is an instance of its program's module with memory of its own; the host keeps the process table and
  the pipes (`web/kernel.mjs`). The file system is read-only, its root the app's folder or its image's drive, with
  a generated `/proc`, `/sys`, `/dev` and `/etc` (`rt/linux-x64/`). It links none of the Windows core: only
  `rt/core.c`, `rt/clock.c` and `rt/builtins.c`.

### Next

1. **Threads** (`clone` with `CLONE_VM`, futexes that wait): on the workers the Windows runtimes' threads already
   run on.
2. **Signals**: `SIGCHLD`, `SIGPIPE`, `kill` between processes (a shell with job control needs them).
3. **A file system that can be written** (a tmpfs the processes share), so that a program can keep a file.
4. **Position-independent programs** (static-PIE: `R_X86_64_RELATIVE`), so that a distribution's own static
   binaries can be apps, and function discovery good enough for a stripped one.
5. **Input**: the page's keyboard as standard input, and answers to a terminal's queries; then an interactive shell.
6. **Fork without copying everything**: a fork copies the whole memory (64 MiB for bash, about 20 ms).
7. **Smaller modules for large programs**: perl's is 34 MB, some of its code decoded into more than one function.

## Microvm x64

A runtime that imitates a small x86-64 machine, so that a real Linux kernel is an app ([linux.md](linux.md); the
reasoning and the measurements: [research/kernel-as-an-app.md](research/kernel-as-an-app.md)).

- **K0, done**: `tools/build-linux.sh` builds Linux 6.18.65 and an initramfs of busybox; the lifter reads `vmlinux`
  (10,853 functions; 3,958 instructions of the system not lifted yet); QEMU boots it as the oracle, and what
  `/init`'s programs print is recorded (`tests/run.sh kernel`).
- **K1, done**: the machine (`rt/microvm-x64`): a software MMU over the kernel's page tables, exceptions,
  interrupts and system calls as nested runs of lifted code, the local APIC's timer on a virtual clock, a 16550,
  and a host stack per kernel task (JSPI). `fixtures/microvm-hello`, our own test kernel, prints what QEMU prints,
  in Node and headless Chrome (`tests/run.sh microvm`, a default step). With the machine mode the lifter leaves 56
  of Linux's 602,001 instructions.
- **K2, done**: Linux 6.18 lifted (a 42 MB module) boots on the machine in Node to `Run /init as init process`, in
  0.9 s, the same on every run (`tests/run.sh kernel`, `recipes/linux/traces/boot.txt`). It took the kernel's
  runtime constants read from memory, its static-call trampolines decoded as it rewrites them, labels where its
  `int3` self-test returns, the boot protocol, an MP table, the IOAPIC and a CMOS clock.
- **K3, done**: busybox lifted into the kernel's module (`lifter --program`): `/init`'s programs (pipes, `fork`,
  `exec`, a file written and hashed, signals) print what they print on QEMU, in 2.5 s from Node's start; ten
  programs executed in 18 ms (`tests/run.sh kernel`).
- **K4, done**: the serial port's input (a terminal's keys, the page's, a pipe), idle that waits for keys, and
  `pisco build recipes/linux` (two builds with empty caches, the same manifest). A shell typed into answers as
  `recipes/linux/traces/console.txt`.
- **K5, done**: virtio's block device (`rt/microvm-x64/virtio.c`, `SW_DISK`): `/init` formats the disk, writes it
  and reads it again.
- **K6, done**: programs at the same addresses, each lifted on its own (`lifter --user`) and found by the hash of
  the code page that runs: busybox and linux-hello in one `/init`, as on QEMU.
- **K7, done**: a signal delivered on the way back from a fault or an interrupt (the handler runs on top, the
  interrupted code goes on after `sigreturn`); a task's stacks freed when it ends: 4,000 programs in a row.
- **K8, done**: fastfetch and cowsay on perl run on the lifted Linux beside busybox, as on QEMU; fastfetch reads the
  kernel's own `/proc`.
- **K9, done**: bash (GPL-3.0) in a wasm module of its own, loaded by the host beside the kernel's
  (`web/side.mjs`, `[hints.pisco] modules`), runs as on QEMU.
- **K10, done**: in Node, a program no build lifted is lifted when it first runs (`web/lift.mjs`, `out/lift-cache`).
- **K11, done**: the program's image is taken from memory at its entry point, so a static program runs from the disk
  or anywhere, lifted when it first runs.
- **K12, done**: Alpine's busybox, position-independent and dynamically linked, runs on musl's loader, both lifted
  when they first run, as on QEMU.
- **K13, done**: a program's own libraries, linked or opened with `dlopen`, are each lifted when their code is
  first met (`fixtures/linux-dyn`), as on QEMU.
- **K14, done**: a network in Node (`SW_NET=1`): virtio's network device and unkernel's network stack; a DHCP
  lease, a name looked up and a page fetched from the host.
- **K15, done in Node**: the machine's state in a file
  ([linux.md](linux.md#what-it-took-k15-the-machines-state-in-a-file-node)): with `SW_STATE=<file>` a running Linux is
  snapshotted into an AgentFS database and goes on from it in another process; after the first, a snapshot copies only
  the chunks whose pages were written; autosaves; an app's saves in the same file; a folder of the file shared with the
  guest over virtio-9p (`SW_9P`). Without `SW_STATE` no state code is imported (`tests/run.sh microvm`).
- **K16, done**: the same in the page, with `&state=` ([player.md](player.md#the-apps-state-version-2)): a
  machine's snapshots in an AgentFS file in OPFS, gone on from when the page loads again; the player says `snapshot`,
  `restored`, `snapshots` and `no-state`, and takes `snapshot`, `snapshots` and `restore` (version 2 of its
  messages). Without `&state=` the page fetches nothing of it (`tests/player.mjs`). The 9P share stays Node's.
- **K17, done**: a slim image for the demo, `recipes/linux-demo` ([linux.md](linux.md#the-demo-image)): busybox with
  49 applets and sprout, a garden in the terminal, at 48 MiB of RAM (a recipe's `run.memory`); its module is a third
  of the full image's. Not published.
- **Research, the tabc PoC**: Docker Hub's `alpine:3.24.4` (amd64) as a container on the lifted Linux, in a tab,
  its programs lifted ahead and carried by the image (`recipes/alpine`, `[lifter] lifted`), measured against tabc
  on the same machine and browser ([research/tabc-poc.md](research/tabc-poc.md)): level with tabc's own arm64 on
  compute, 6 to 50 times faster than tabc running the amd64 image, slower on processes, cold start and memory.
- **Research, speed and native paths** ([research/microvm-speed.md](research/microvm-speed.md)): lifted user code
  on the machine is 2 to 3 times flat memory, most of it the TLB check on every access (a lifter fix); a lifted
  x86-64 program runs as a task of unkernel's kernel with forks at 0.12 ms against 9; native hosts run the image's
  own kernel under KVM or FEX, and the GPU ring stays the one GPU contract.
- **Research, tabc with PISCO** ([research/tabc-pisco.md](research/tabc-pisco.md), `tools/tabc-pisco`): tabc 1.0.0
  with an amd64 image's programs lifted and run as tasks of its own kernel (`kw_run` patched to ask PISCO first),
  programs met for the first time lifted on the host by tabc's supervisor. Against tabc on the same machine and
  browser: compute 1.4 to 4 times faster, processes and memory about level, cold start about level.
- **Research, a Linux desktop in a tab** ([research/linux-gui.md](research/linux-gui.md), `tools/tabc-pisco`): tabc's
  page with a display (unkernel's framebuffer and evdev): Xorg, JWM or twm, xterm, xeyes and xclock, arm64 on kwemu
  and amd64 with PISCO. A program not lifted yet starts at once on qemu-user in the guest while the host lifts it (and
  its libraries) for the next run; a library is lifted once for every program (an address from its path, a canonical
  image). A signal's frame goes below x86-64's red zone (the lifted Xorg loads every font), a function the lifter
  missed is lifted again with the task asleep, and the lifter takes an address taken in code as an entry even inside
  the function it decodes (JWM on x86-64). With Xorg drawing into the framebuffer itself (`ShadowFB` off), the lifted
  desktop is faster than kwemu's on every measure (xterm's start, its scroll, `xsetroot`). A task that cannot go to
  qemu-user gets the functions at its address lifted shallow in about a second. GTK 3's `gtk3-demo` (60 libraries,
  glycin's Rust image loaders) maps its window; on the way, the lifter bounds Rust's jump tables (a range carried
  back, a table read up to the next object) and the page and supervisor stop waiting on held connections and stale
  locks.
- **Research, x86-64 paths** ([research/x86-paths.md](research/x86-paths.md)): why the lifted path is rough (a
  compiler in the run path, translation that must be complete, a foreign system-call ABI), why a lifted kernel is
  not a CPU, and the direction: an x86-64 front end in kwemu with the x86-64 ABI in the kernel (a fork of unkernel,
  pinned), unkernel's own SDK and page in tabc's place, the lifter as an optional accelerator for hot functions, a
  hosted cache for free packages; how a random AppImage runs.
- **Research, the fork measured** (x86-paths.md, section 8; `tests/run.sh x64`): it boots on unkernel's SDK and runs
  our process and libc tests as natively; two bugs reduced to small programs (scalar SSE arithmetic reads 16 bytes;
  `vdpps` and `vtestps` missing), integer code at 1.4 to 2.8 times aarch64's time, SHA-NI at about 1 MB/s.
- **Research, our fork** (x86-paths.md, section 9; `tools/x64/build-kernel.sh`, `tools/x64/patches`): the fork's
  head fixes both bugs and passes `tests/run.sh x64`. Our patch on it runs scalar SSE float in the decoded tier and
  the JIT, with wasm float arithmetic where it is the x86 result: `bench.c`'s float part takes 1.8 s instead of
  55.6 s (aarch64: 0.6 s). It is checked against the CPU on edge values and passes the fork's own suite.
- **Research, the amd64 desktop and go or no-go** (x86-paths.md, section 10): Debian amd64 built by the fork's recipe
  with our pins, X.Org, twm, xterm and GTK 3's demos on the fork's page in Chrome, nothing lifted. Memory operands, byte
  compares, rotates and immediate stores in the decoded tier and JIT: gtk3-demo's start 21.6 s to 14.8 s (arm64: 4.1 s).
  box64 crashes on our test programs and is 10 times slower to start one. Go, on our fork; the gap is the interpreter.
- **Research, upstream's x86-64 as the base** (x86-paths.md, section 11): unkernel's `x86-exp` runs x86-64 programs as
  tasks beside arm64 ones on one kernel; merged into Yhozen/unkernel's `poc2` it is the base now, with an "x86-64"
  folder in the page's launcher (Debian's amd64 Galculator and GTK 3 demo, Sublime Text's own x64 build). The
  interpreter goes on with the next block itself and takes a short way for long-mode memory operands: gtk3-demo's start
  8.5 s to 7.4 s in Node (arm64: 3.9 to 4.7 s), the calculator's window 12.3 s to 10.8 s after a click in the page.
  A second pass (upstream's `main` merged, randomisation off, ops for the commonest generic instructions, jumps inside
  a block, a block table and op arena of 16 MiB per CPU), measured again on a faster day: later starts 5.91 s to 4.27 s
  in Node, the first of a boot 6.28 s to 5.01 s; the calculator's window 7.2 s to 5.2 s after a click.
- **Next**: compiled code's calls out for the new ops, chains of blocks that end at compiled ones, the first start
  after a boot; `tools/x64` and `tests/run.sh x64` on the new base; translations kept across starts.

## Known limits

- 64-bit exceptions resume at the landing pads the lifter finds: GCC / LLVM LSDA, C scope tables, MSVC FH3 catch
  and cleanup funclets and catch continuations, and FH4's compressed tables (handlers named by a local
  `__GSHandlerCheck_EH4` too). 32-bit apps have no exception
  dispatch yet.
- AVX, AVX2, FMA and BMI are lifted (`avx.rs`, `rt/avx.h`; `tests/avx.sh` checks 162 results against the CPU),
  masked moves, non-temporal moves, gathers and `vfmaddsub` / `vfmsubadd` among them. A VEX instruction `avx.rs` does
  not handle still traps, and so do FMA4 and XOP (AMD's), AVX-512 (EVEX) and AES-NI. CPUID still does not report AVX, so apps that check it take their SSE paths; a PS5 app does not ask.
- A 64-bit `jmp reg` the lifter finds no table for is a call through the runtime: right for a tail call through a
  pointer, a stop (`no lifted function`) for a switch it did not recognise. `LIFTER_LIST_JMP=1` lists them; in
  MeshRenderSample's 18 modules none of the 64 left is a switch, nor of the 5 left in `d3dcompiler_47.dll`
  ([ezengine.md](ezengine.md#the-samples)). `tools/check-tables.py` reads a lifted image's MSVC tables again from the file and
  lists any jump whose cases differ.
- x87 is emulated with doubles (no 80-bit precision) for Windows and console apps, which run it at 53 bits; a
  Linux app's registers keep 64 bits (`rt/cpu.h` `fpx`), its transcendental instructions compute in doubles.
- Memory protection, guard pages and write watches do not exist; the VFS keeps S:\ and (Windows desktop apps) what a
  app writes in its own folder, not deletions of its own files.
- One wait list serves all waits (events, semaphores, mutexes, address waits): correct, not fast with many threads.
