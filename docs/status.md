# Status and next steps, by runtime (2026-12-27)

PISCO is one recompiler, one package format and several runtimes ([plan.md](plan.md)). Each runtime has its own
apps, its own next steps and its own goal:

| Runtime | Runs | Next | Goal |
|---|---|---|---|
| [Xbox Series](#xbox-series) | Doom as a console app, XCL's console test app (50/50) | D3D12.X shaders from RDNA2 code | Minecraft, the Xbox Series build |
| [Windows x64](#windows-x64) | Stockfish 19, SimpleTriangleDesktop, SimplePBR; Desire, logo to ending; ezEngine's samples; vkQuake (Vulkan); Crimsonland's first quest; on Direct3D 11 Rise of the Tomb Raider, played by hand to London, Shadow of the Tomb Raider, to the flood after its first temple, and Gothic 1 Remake's demo, its first quest | the images of the two Tomb Raiders made by `pisco build`; their pictures beside Windows' | desktop D3D12 titles |
| [Windows x86](#windows-x86) | Narbacular Drop, playable; Tag: The Power of Paint, played through level 3; Prey (2006), played by hand from its first level into the Sphere; Grand Theft Auto: San Andreas, played by hand in its first streets; [VVVVVV](vvvvvv.md), its first rooms, a save and a load as under Wine; [Thief Gold](thief-gold.md) (1999), its training and the start of its first mission by scripts, at 57 frames a second on an RTX 5080 Laptop; POSTAL, into its first level ([postal.md](postal.md)); [Super Meat Boy](super-meat-boy.md) (2010), its first level by scripted keys; [SteamWorld Dig](steamworld-dig.md) (2013), its first mine by a session of keys; [LUFTRAUSERS](luftrausers.md), its fights, missions and hangar by scripted keys | Tag's later levels; MOHAA played by hand on a real GPU; Prey's later levels against Wine's; Thief Gold played by hand | 32-bit Direct3D 9 games of the 2000s |
| [Linux x64](#linux-x64) | fastfetch 2.71.0; neofetch 7.1.0 (bash, busybox); cowsay 3.8.4 (perl) | threads, signals, writes | statically linked command-line programs |
| [PS5](ps5.md) | the raymarching tech demo (CPU-drawn, AVX2): its three scenes, pad and music in the browser | more system functions, a GPU (AGC) app | PS5 homebrew |
| [DOS](daggerfall.md) | Daggerfall through character creation and into Privateer's Hold in Node and headless Chrome, saved and loaded in Chrome, with digital effects and FM music, its inventory used; [NAM](nam.md), its intro, menus and levels, saving and loading, in both; [Duke Nukem 3D: Atomic Edition](duke-nukem-3d.md) on its first level at 800x600, with its saves; [Arena](arena.md), in real mode, from its intro into its first dungeon, saved and loaded again in the page | NAM and Duke Nukem 3D played by hand; Arena against DOSBox, and past its first dungeon | DOS games, with a 32-bit extender or in real mode |
| [Atari 2600](montezumas-revenge.md) (experimental) | Montezuma's Revenge, playable in the page: its RAM and picture Stella's at every frame through two games to their end | its sound against Stella's | 2600 cartridges of the bank-switching schemes |
| [Atari 800XL](montezumas-revenge.md) (experimental) | Montezuma's Revenge's cartridge starts, draws and plays in the page, with no OS ROM; its recipe's session against atari800: 19 of 595 pictures equal | ANTIC's DMA, then pictures equal to atari800's | 8-bit cartridges |
| [React Native](react-native.md) (experimental) | the Expo counter, in Node and headless Chrome: its frames recorded, a touch to a frame in about 9 ms | images, `ScrollView`, `TextInput` | React Native apps without native code of their own |
| [.NET Framework](dotnet.md) (experimental) | Hammerwatch: its menus and first floor, in Node and headless Chrome, on Mono's interpreter | Mono's ahead-of-time compiler | .NET Framework games of the early 2010s |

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
| prey-demo | windows-x86 | builds (locked; its menu and first level run; against Wine by eye only) | Wine | `preydemo` |
| prey | windows-x86 | builds (locked; its key dialog and first levels run; the first level's view beside Wine's) | Wine | `prey` |
| vvvvvv | windows-x86 | plays (its first start, the intro, two rooms, a save and back into it; not played by hand yet) | Wine | `vvvvvv` |
| gta-san-andreas | windows-x86 | builds (played by hand on a real GPU, through its menu into the first streets; a session of scripted keys, `recipes/gta-san-andreas/sessions/start.json`, run by hand: no step runs it, and nothing is compared with Wine's yet) | none yet | none yet |
| steamworld-dig | windows-x86 | builds (its first mine to the pickaxe, by a session of scripted keys, run by hand in headless Chrome and on a graphics card, there by keys up to the town, and its saved game goes on; a walk in it in Node; one view beside Wine's; no step runs it) | Wine | none yet |
| super-meat-boy | windows-x86 | builds (locked; a session of scripted keys plays its first level to the end and saves, `recipes/super-meat-boy/sessions/level1.json`, run by hand in Node; the same level by keys on a graphics card, 60 frames a second: no step runs it, and nothing is compared with Wine's yet) | none yet | none yet |
| thief-gold | windows-x86 | builds (its menus and training run in Node and Chrome by a session of scripted keys, `recipes/thief-gold/sessions/start.json`, run by hand: no step runs it; its pictures beside Wine's in [thief-gold.md](thief-gold.md#against-wine); on an RTX 5080 Laptop a script played into Lord Bafford's Manor at 57 frames a second and fought its guards, and a save was loaded after a restart) | Wine | none yet |
| super-hexagon | windows-x86 | plays, by script, in Chrome on a graphics card (from the owner's Steam copy, after their Steam's yes: [super-hexagon.md](super-hexagon.md)) | Wine | `fna3d` (its libraries, in a program of our own) |
| volgarr-the-viking | windows-x86 | builds (it asks the person's Steam client at its start and exits without its yes; with it, by keys on a graphics card, the menu and into the first world, 60 frames a second, [volgarr-the-viking.md](volgarr-the-viking.md#seen)) | none yet | none yet |
| postal | windows-x86 | starts (its menus, its first level and a saved game, each checkpoint at its frame; the pictures beside Wine's by eye) | Wine | `postal` |
| bioshock-remastered | windows-x86 | builds (its code, from an installed folder; its image not yet made by `pisco build`; played in Chrome on a real GPU from a new game into its second level, its beginning by hand; nothing compared with Windows) | none yet | `bioshock` |
| strife | windows-x86 | starts (its practice match against bots; the first view beside Wine's, the hero walked by scripted mouse, by eye only; 50 to 59 frames a second as the match starts on an RTX 5080 Laptop, 33 to 37 after some minutes) | Wine | `strife` |
| shadow-warrior-classic-redux | windows-x86 | builds (its image; its menu and the first levels of both episodes run in headless Chrome on its owner's computer, past its question to Steam; its first level played by scripted keys in Chrome on an RTX 5080 Laptop; not played by hand, nothing compared with Windows) | none yet | `win32sdl`, `steam` (programs of our own) |
| luftrausers | windows-x86 | starts (the tutorial, fights, missions, the hangar and flights with new parts, by scripted keys in Node and headless Chrome; its first flight on a graphics card, 30 frames a second, the game's own rate; its pictures and sound beside Wine's) | Wine | `luftrausers` |
| duke-nukem-3d-megaton | windows-x86 | plays, by script, in Chrome on a graphics card: its first level, a game saved and loaded (locked; from the owner's Steam copy, after their Steam's yes) | none yet | none yet |
| hello64 | windows-x64 | starts | Wine | `images` |
| simple-triangle-desktop | windows-x64 | starts | Wine | `st` |
| simple-pbr | windows-x64 | starts | Wine | `pbr` |
| desire | windows-x64 | plays | Wine | `desireplay`, `desire` |
| metro-exodus | windows-x64 | builds (its code, from an installed folder; its image not yet made by `pisco build`; its menu and the opening of its first level in Chrome on a real GPU, with Direct3D 11 and 12; its first 45 seconds compared with Windows by number) | none yet | none yet; `dinput64`, `order` (programs of our own) |
| metro-exodus-enhanced | windows-x64 | builds (its code, from an installed folder; its image not yet made by `pisco build`; its menu and the opening of its first level on the native host with ray tracing; its first tunnel compared with Windows by number) | none yet | none yet; `rays`, `dxil` (programs and modules of our own) |
| rise-of-the-tomb-raider | windows-x64 | builds (its code, from an installed folder; its image not yet made by `pisco build`; runs in Node with no GPU; played by hand in Chrome on a real GPU from the first mountain to London; nothing compared with Windows) | none yet | `rottr` |
| shadow-of-the-tomb-raider | windows-x64 | builds (its code, from an installed folder; its image not yet made by `pisco build`; runs in Node with no GPU; played in headless Chrome on a real GPU from its start to the flood after the first temple; nothing compared with Windows) | none yet | `sottr` |
| gothic-nyras-prologue | windows-x64 | builds (its image by `pisco build`, 11.5 GB, starts a new game and loads a save in headless Chrome; its first conversations, a hunt with its first fight and a save run in headless Chrome on a real GPU, and it was played by hand past the first camp; from GOG's offline installer since 2027-01-02, and that image plays a new game into the first camp with Direct3D 11 and 12; its pictures on Direct3D 11 not compared with Windows') | none yet | none yet; `unreal64` (a program of our own) |
| vkquake | windows-x64 | builds (locked; its three demos run in Node, strict, and in Chrome on a real GPU; its pictures compared with the real one's on Windows, on the native host) | none yet | none yet; `vulkan`, `vulkanw64` (programs of our own) |
| crimsonland | windows-x64 | starts (its title beside Wine's; its menu and first quest, played by scripted keys in headless Chrome, by eye only) | Wine | `crimsonland` |
| world-of-goo | windows-x64 | builds; its first level plays to its end on a graphics card, with the owner's Steam (by a script; not compared with Windows) | none yet | none yet (`steam64` checks the library it asks Steam with; `opengl64`, `glglsl64`, `sdl64` and `longjmp64` what it runs on) |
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
| duke-nukem-3d | dos (experimental) | starts (its session to its end; one screen compared) | DOSBox | `duke` |
| nam | dos (experimental) | starts (locked; its session through the first level, a save and its own end, at recorded frames; the first view's pixels DOSBox's, compared by hand) | DOSBox | `nam` |
| arena | dos (experimental) | builds (its session runs to its end in Node and Chrome, through a new game to the first dungeon's rat; nothing is compared with DOSBox's yet) | none yet | `arena` |
| montezumas-revenge-2600 | atari-2600 (experimental) | plays (its session and two games, RAM and picture at every frame) | Stella (ale-py) | `montezuma2600` |
| montezumas-revenge-800xl | atari-800xl (experimental) | starts (its session to its end; 19 of its 595 pictures atari800's) | atari800 (libatari800, AltirraOS) | `montezuma800xl` |
| expo-counter | react-native (experimental) | plays (0, then 1 and 2 after two taps; the same frames in Node and Chrome) | none yet (its frames as first recorded, not against Android's) | `expocounter` |
| hammerwatch | dotnet (experimental) | builds (locked; a session through its menus and the first floor, the draws at its checkpoints as first recorded; the first floor in Chrome on an RTX 5080 Laptop, by scripted keys) | none yet | `hammerwatch`; the runtime alone, `dotnet` |

duke-nukem-3d-megaton, hammerwatch, montezumas-revenge-2600, montezumas-revenge-800xl, nam, narbacular-drop, prey, prey-demo,
ps5-raymarch, stockfish, super-meat-boy, tag, vkquake and vvvvvv are locked (narbacular-drop and tag from DigiPen's own download, ps5-raymarch
and stockfish from their projects' GitHub releases, which their recipes name as `url`; vkquake from its GitHub release and
LibreQuake's data; duke-nukem-3d-megaton,
hammerwatch, nam, prey, prey-demo, super-meat-boy and vvvvvv from a user's own copies). daggerfall's, arena's, duke-nukem-3d's and postal's inputs, Steam's folders,
are not pinned: the player's saves are written into them. The two others whose inputs are pinned (mohaa, desire's download)
are locked with `pisco build --lock` from the user's own copies; desire's C++ runtime input is not pinned.

## Shared: the recompiler, the core runtime, the packages

- **Gate A (CPU and OS layer on synthetic apps): passed** in Node and headless Chrome — our own apps
  (Rust, C++ with libc++/libunwind, a multi-image app with a DLL) and XCL's console test app (46 of its
  50 checks in Node, where the 4 that read pixels back cannot pass; all 50 in Chrome, below).
- wasm32 vs wasm64 measured (`docs/memory.md`).
- **Research, ended**: an Android runtime spike, its Dalvik bytecode turned into C
  ([folded](folded.md#android-runtime-spike-ar0)), and a machine's state as one file
  ([folded](folded.md#state-as-a-file-s0)); an app's saves in such a file stayed
  ([player.md](player.md#the-apps-state-version-2)).
- **Removed on 2026-12-21**: Microvm x64, a small imitated x86-64 machine that ran Linux itself lifted, and the
  Android runtime on it. Both worked; both were too slow and too large, and only ran what had been lifted before.
  What they taught, their numbers and the last commit with the code: [folded](folded.md#microvm-removed).
- **The picture** ([rendering.md](rendering.md), experimental options of the player): `scale=<1..4>` draws a
  Direct3D 9 or OpenGL app's targets with that many texels a pixel while the app keeps the size it asked for;
  `aniso=<2..16>` filters anisotropically where the app filters linearly; `present=display` draws the frame by area
  into the screen's own pixels (the default only with a scale: the pass costs a software GPU 9 to 22 ms a frame and
  is not measured on a real one). With no option Narbacular Drop's 13 shots are the same bytes as before; at `scale=2` they are
  1280x960 and, averaged, the plain ones within 2 of 255. A draw on the explicit records costs the page's thread half
  of what it did (2,000 draws a frame: 13.2 ms to 6.5 ms); `SW_GPU_DRAWS=before` takes the old draw and ring reader. Checked by `tests/run.sh picture` on a Direct3D 9 program
  of our own. Measured on SwiftShader only: no frame rate of a real GPU; OpenGL and Tag not run with a scale.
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
   so XMA streamed across buffers is not handled. XAudio2 calls its engine's and its voices' callbacks in passes of
   10 ms (`tests/run.sh xaudio2`).
6. **Speed**: lifted code runs ~1–3× native ([speed.md](speed.md), and [the first half of the
   work](folded.md#daisy-speed-196): flags are lazy and their helpers always inlined, registers stay in wasm locals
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
  arguments in the call, `qsort` and `_fstat64`, equal to Wine's but for `_fstat64`'s errno, which is Microsoft's
  (`fixtures/crt64`, `tests/run.sh win64`). Still in the 32-bit runtime only, so a stub for a 64-bit app: `rand`,
  `srand`, `sscanf`, `_itoa`, `wcstombs` and a few more.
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
  Direct3D 12 methods; in headless Chrome its still screens are within 0.3 of 255 of Wine's (D4). Played by hand
  in Chrome on an M1 at about 38 frames a second (D5).
- **ezEngine 26.9** ([ezengine.md](ezengine.md)), the reference engine before Skyrim: its release's samples on
  Direct3D 11. Census and oracle done (EZ0): MeshRenderSample is 4.7 million lifted instructions and needs 211
  functions the base does not answer, `D3D11CreateDevice` among them; under Wine on llvmpipe the samples draw on
  Direct3D 11 from the release's precompiled shaders. Direct3D 11's fixtures of our own (DX0, `fixtures/d3d11`) run
  under Wine with real shader model 5.0 bytecode; what they print is recorded. Direct3D 11 itself (DX1,
  `rt/windows/d3d11.c`) draws three of them in Chrome within 2 levels of Wine's pictures but for edge pixels,
  and runs the compute one with Wine's numbers (DX2). DX2's second part adds `GenerateMips`, cleared unordered access
  views, slices of arrays and cubes as targets, 4-sample multisampling with a real resolve, queries that do not wait
  (occlusion counted), and the context's `Get` methods: two fixtures more, both within 2 levels of Wine's pictures.
  Deferred contexts record on any thread and are executed on the immediate context (since 2026-12-18); a geometry
  shader is made, and a draw with one is skipped unless it makes triangle strips (docs/spec/shaders.md). Its shaders translate to WGSL (SH0): 183 of the 185
  different ones, the other two geometry shaders. The image carries them, translated at build time from a recipe's
  `[shaders] translate` (SH1). A DXBC shader the app compiles at run time is translated by the GPU back end, in the
  page and in Node, when it is first used (SH2). What the WGSL computes is checked against a reference interpreter
  of the bytecode on random inputs (`tests/run.sh dxbcdiff`, docs/spec/shaders.md); BioShock Remastered's shader
  cache: all 18,460 different shaders translate, naga validates them, and on an Apple GPU 17,834 agree on every value
  and 626 differ only after a NaN, an infinity or the like. EZ1: MeshRenderSample runs in Node, strict, through Tracy's start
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
- **Sound on 32-bit Windows through FMOD Ex lifted** (for BioShock Remastered, whose 65 sound banks are FSB5 files
  of Vorbis that only FMOD's own DLL decodes): winmm's wave output (the four kinds of callback, loops, pause, reset,
  the position), DirectSound 8 (`IDirectSound8`, `IDirectSoundBuffer8`, position notifications, dsound.dll's
  ordinals, COM's class), msacm32 as a system without codecs, no capture device. `fixtures/winaudio` prints 67
  lines in Node on both clocks and its recording holds its 11 tones, the same samples twice (`tests/run.sh
  winaudio`). `fixtures/fmodex` drives the game's own `fmodex.dll` (FMOD Ex 4.44.53) lifted with it (`tests/run.sh
  fmodex`, with the game): through DirectSound and through WinMM its 2D sine, 0.8 s of a bank's Vorbis music and a
  sine through FMOD's reverb are the samples FMOD's own WAV writer output writes, 92 ms (DirectSound) and 71 ms
  (WinMM) behind the program's clock; its WASAPI output finds no Core Audio, as on Windows XP. FMOD picks
  DirectSound itself. Its SSE resampler needed `cvtpi2ps` from memory in the lifter (#365).
- **Memory past 4 GiB** ([memory.md](memory.md#memory-past-4-gib-mem0-2026-12-06)): a 64-bit app can be built as
  wasm64 (`WIDTH=wasm64`); `fixtures/memory64` checks up to 12 GiB in Node and Chrome and prints what it prints under Wine
  (MEM0, MEM1); `VirtualAlloc` reserves, commits and decommits by the page, and a 12 GiB reservation committed in
  pieces answers as under Wine (MEM2). A recipe asks for wasm64 (`[hints.pisco] width`), and a high-heap mode puts
  the heap above 4 GiB; the test apps pass in it (MEM3).
- **Vulkan's core** (VK1, [no-mans-sky.md](no-mans-sky.md#progress)): `vulkan-1.dll` in `base/windows-x64`
  (`rt/windows-x64/vulkan.c`, `vulkan_cmd.c`; its structs' layout generated from Khronos' `vk.xml`,
  `tools/gen-vulkan-layout.py`): Vulkan 1.1, one device on WebGPU, memory in guest memory, buffers and images as
  the ring's resources, command buffers (and secondary ones), copies, fills, updates and clears, fences, binary and
  timeline semaphores, events; pipelines from SPIR-V, descriptor sets, render passes, draws, dispatches, queries,
  blits (VK2); the surface and the swapchain on the page (VK3). `tests/run.sh vulkan` (a
  default step, so on every pull request too, with SwiftShader): the six fixtures print in Node and Chrome what
  MoltenVK and SwiftShader print, and Chrome's shots are their pictures.
- **vkQuake** ([vkquake.md](vkquake.md)): a public Vulkan game (SDL3, MSVC, the UCRT) from its recipe plays its three
  demos in Node, strict, windowed or full screen. In Chrome it draws them too (67 of its 77 SPIR-V
  modules translate; the other 10 need features the device does not report): about 110 frames a second on the
  M1's GPU at first, 805 to 838 since the work on what a draw costs ([its page](vkquake.md#next)).
- **Hardware ray tracing** ([native-host.md](native-host.md)): a native host, wgpu under Node, has Vulkan's ray queries and
  acceleration structures. vkQuake's ray traced shadows on an RTX 5080 Laptop are the real vkQuake's in 116 of 120 pictures,
  on Vulkan and on Direct3D 12. Direct3D 12's
  `RayQuery` prints in our own program what NVIDIA's and Intel's drivers do. It has a window, input and sound, and vkQuake
  is played in it. PISCO Play starts a game on it.
- **Metro Exodus Enhanced Edition** ([metro-exodus-enhanced.md](metro-exodus-enhanced.md)), GOG's build, lit by ray tracing alone: a
  first iteration on the native host. The opening of its first level runs, its first tunnel at 49.5 frames a second in 1920x1200 on an
  RTX 5080 Laptop, and looks as the real one does there. Open: its texts are Ukrainian, as in the 2019 game.
- **Metro Exodus** ([metro-exodus.md](metro-exodus.md)), GOG's build: a first iteration. It starts, and the opening of its
  first level runs at about 60 frames a second with Direct3D 12 (about 45 with 11) at its highest quality, 1920x1080, on an RTX 5080
  Laptop. On the native host its ray tracing works too (`DispatchRays`): the tunnel at about 60, in 1920x1200, the light as in the
  real game. Next: played past the first tunnel, its image made by `pisco build`.
  Open debt: its texts are Ukrainian ([what is known, and four guesses](metro-exodus.md#open-debt-its-texts-are-ukrainian)).
- **Rise of the Tomb Raider** ([rise-of-the-tomb-raider.md](rise-of-the-tomb-raider.md)), GOG's build: census
  done (RT0), and its code builds from an installed folder (RT1): `tests/run.sh rottr` lifts its six images (3.87
  million instructions, 77 not lifted, 958 jump tables) and compiles a wasm64 module of 67 MB in about 2 minutes on
  the M1. A 64-bit game on Direct3D 11 or 12 with FMOD Ex and Scaleform in its exe, GOG's
  stand-in for Steam's API over Galaxy, and no copy protection. The base answers 421 of the 601 imports that are
  not the game's own DLLs. The 113,373 shaders of its archives are DXBC; `dxbc2wgsl.js` translates all but the 88
  hull and 146 domain shaders and 341 that use `lod`, and of the exe's 900 all but its 66 geometry shaders and 7
  others. The engine reserves 3 GiB at start, so it is a wasm64 app. Direct3D 11 first; its Direct3D 12 path is the
  last milestone (RT7). Its start in Node, strict (RT2), with `-nolauncher` and Direct3D 11:
  - Galaxy's sign-in fails as without a client, and Tobii finds no tracker.
  - The game makes its Direct3D 11 device and a 1920x1080 swap chain; the scene itself it draws at 1280x720.
  - It then ran 18,000 frames, five minutes of its time, with no GPU behind it and every GPU record consistent
    (`ROTTR_FRAMES=18000 tests/run.sh rottr`). That is RT3's half in Node.

  In Chrome on an M1 it was played by hand from the first mountain to London (2026-12-22), at about 35 frames a second
  on the mountain ([its page](rise-of-the-tomb-raider.md#played-in-chrome)). Next: its image made by `pisco build`, its
  pictures beside Windows', and Direct3D 12 (RT7).
- **Shadow of the Tomb Raider** ([shadow-of-the-tomb-raider.md](shadow-of-the-tomb-raider.md)), GOG's build: brought up
  on 2026-12-24 on a branch of its own. Its eight images build (4.89 million instructions, 38 not lifted), and
  `tests/run.sh sottr` starts it in Node: 900 frames, strict, from main's code. In headless Chrome on an M1, on Direct3D
  11, it was played by keyboard and mouse from its start to the flood after the first temple, two fights with groups
  of guards among it, at 30 to 35 frames a second at open views. Its speech, missing at first, is in the recorded sound
  (judged by spectrograms) since its recipe has the thread pool's work run first (`pool_work_first`). Its pictures were
  not compared with Windows'. The speed, the memory and what is not known are on its page. Its second renderer,
  Direct3D 12, draws its menu and its benchmark in headless Chrome, at 24 frames a second on average where Direct3D 11
  had 23 ([its page](shadow-of-the-tomb-raider.md#direct3d-12)).
- **Gothic 1 Remake: Nyras Prologue** ([gothic.md](gothic.md)), GOG's build: the first game on Unreal Engine 5 (5.4,
  Direct3D 11). Its twelve images build (29.9 million instructions, 46,399 not lifted) into one module of 510 MB. In
  headless Chrome on an M1 it plays its films, its menu, the first conversation and the first quest; it saves, and goes on
  from the save in a new page. At 1920x1080 it draws 4.6 to 5 frames a second at the settings it picks by itself and 8 to
  13 at medium: the graphics card is the limit. At 1280x720 and medium settings, which its recipe does not choose, the first
  conversation runs at about 16. It was played by hand past the first camp into the mine, whose tunnel was measured on a first visit.
  `pisco build` makes its image from GOG's offline installer, whose digests the recipe holds, and `pisco open` plays it. A script
  played it on past the first fight. Its pictures on Direct3D 11 were not compared with Windows', and it was not
  played to its end. On the native host it runs with its default, Direct3D 12 (Nanite, Lumen, virtual shadow maps), into the first camp: 28 to
  29 frames a second at the preset it picks, 2560x1600, on an RTX 5080 Laptop, where the real game makes 45. Its light and its materials there are the
  real game's at three presets.
  On Direct3D 12, its second way to start, it plays in Chrome on an RTX 5080 laptop with Nanite: 20 to 21 frames a second at 2560x1600
  and the preset "Gothic", the real game 45 ([its page](gothic.md#direct3d-12)).
- **Crimsonland** ([crimsonland.md](crimsonland.md)), Steam's version 1.3.5.2: its four images build (796,814
  instructions, 6 not lifted) into a module of 13.7 MB, and `pisco build` makes its image from an installed copy. In
  headless Chrome with no graphics card its first quest was played to its end, and the profile is kept; Steam's library
  runs as shipped and finds no Steam. `tests/run.sh crimsonland` plays its session in Node. It was not run on a graphics
  card, and nothing past the first quest was seen.
- **Strife** ([strife.md](strife.md)), Steam's version 1.1.3.0: its 31 images build (9.0 million instructions) into a module of
  168 MB, and `pisco build` makes its image from an installed copy. Its practice match against bots starts in Node and in
  headless Chrome with no graphics card, where the first view is Wine's to the eye, the hero walks and learns an ability.
  `tests/run.sh strife` builds it and starts the match in Node. On an RTX 5080 Laptop it draws 50 to 59
  frames a second as the match starts and 33 to 37 after some minutes. It no longer fills its 4 GiB of memory
  ([why it did](strife.md#its-memory)). Nobody has played it by hand; by script the hero has fought and died.
- **World of Goo** ([world-of-goo.md](world-of-goo.md)), Steam's build: SDL2 and OpenGL 2.1. Its six images build (1.02 million
  instructions, none left out). It asks the Steam client on the computer at its start (ST2), and
  without a yes it ends before its window. With one (2026-12-31, an RTX 5080 Laptop, Chrome) its first level was built and finished by a script at 60 frames
  a second, and the save was there after a new start. Nobody has played it by hand, and no other level was tried. The base has an OpenGL for 64-bit programs now (the library `opengl32`: GLSL shaders to WGSL, framebuffer objects), checked on a program
  of our own too.
- **Files' times**: a zip step's files keep their times in the image (the `app` layer's tar mtimes, not in the tree
  digest), and the runtime reports them (`host_mtime`; GetFileAttributesExW, FindFirstFile,
  GetFileInformationByHandle, `_stat64`, `_fstat64`). MeshRenderSample's shader cache stores its sources' times: with every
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
- **OpenGL 2.1 for 64-bit programs** (the library `opengl32`, `rt/windows-x64/opengl32.c`): GLSL 1.10 and 1.20 become WGSL when a
  program is linked (`gl_glsl.c`, validated by naga), textures with mipmaps, framebuffer objects, buffer objects, several contexts.
  `tests/run.sh opengl64` reads its pixels back in Chrome, at `scale=2` too, and checks what 33 groups of GLSL expressions give. Not done:
  the fixed-function pipeline, the stencil test, GLSL functions and arrays ([the list](spec/platforms/windows.md)). World of Goo draws with it.
- **A game that asks Steam** (the library `steam`, `rt/windows-x86/steam.c`, `rt/windows-x64/steam.c`): the Steam client on the player's computer is
  asked and its answer passed on, in Node and in `pisco open`'s page ([research/steam.md](research/steam.md#a-game-that-asks-steam);
  `tests/run.sh steam steam64`). It answers a recent SDK (1.62), and for 32 bits the DLLs of 2013 to 2015, whose functions
  give the interfaces; no game with those has run after a yes yet. `pisco-steam` itself was run on a signed-in Steam on Linux
  (one yes, one no, both right) and on Windows (17 yes, two no, all right). Next: on a Mac.

M0 to M7 are done (2026-11-24 to 2026-11-25): the census and the Wine oracle, the 32-bit lifter, the Win32 process,
the session on a virtual clock in Node, Direct3D 9 on WebGPU and GDI text, FMOD 3 with input and saves, the image
(`pisco build`, `pisco run`), and M7 as a proof of concept: played by hand in Chrome on an M1, the full playthrough
dropped from the milestone. What each milestone measured and what the census decided:
[narbacular-drop.md](narbacular-drop.md) (M2 and M3: [folded](folded.md#narbacular-drop-m2-m3)); the milestone table: [folded](folded.md#status-nd-milestones).

What is left for Narbacular Drop, none of it needed to play: a scripted Quit from the pause menu (its items take a
click in a band a few pixels high, and a fast scripted move lands differently on Wine's clock and ours; the scripted
check quits from the main menu; by hand it was not tried), ADPCM WAVs, Doppler and reverb, deleting the game's own files across
runs, Wine's TrueType hinting (glyph edges differ by up to half a pixel), bold faces and other font families, a full
playthrough by hand and a recording of one. The installer's `fmod.dll` is never run: the runtime's FMOD answers.

What the Windows x86 runtime gained at each milestone (the 32-bit build, the Win32 process, Direct3D 9 first null and
then drawn, DirectInput, GDI text, FMOD 3, a writable layer for saves, images `FROM` a base) is described in
[narbacular-drop.md](narbacular-drop.md), [tag.md](tag.md) and [mohaa.md](mohaa.md); the list by milestone:
[folded](folded.md#status-windows-x86-by-milestone). What 32-bit apps still lack is under [Known limits](#known-limits).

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

Played by hand in Chrome on an M1 on 2026-11-26, through level 3 at the game's own cap of 60 frames a second (T6 of
[the plan](plan.md)). Still to do: the later levels.

### Medal of Honor: Allied Assault's demo (2001), the third app

The first OpenGL game, on id Tech 3 (Ritual's version of the Quake III engine), with game code in DLLs the engine
loads itself and Miles Sound System 6.1c beside it ([mohaa.md](mohaa.md)). What it brought to the runtime:

- **The lifter**: MMX (eight registers of their own, `c->mm[]`; each operation the SSE2 one on the low half, the
  high unpacks and the packs arranged to agree; `fixtures/mmx` prints Wine's 63 lines, two of `cvtpi2ps` added later, and 28 of SSSE3's on MMX registers, which a real CPU gave), `push`/`pop` of DS, ES and SS
  in a flat address space, and Miles' hand-written mixer found as code (balanced segment saves are not data).
- **Images**: a `wise` extract step (a Wise installer and the InstallShield 5 / 6 cabinets inside it, read without
  running either), `[code] load` (DLLs an app loads itself, lifted with it), `[files]`
  (the settings a setup step writes).
- **The process**: DLLs loaded on demand (DllMain at LoadLibrary, PROCESS_DETACH at the last FreeLibrary, the
  sections read again on a second load), files still open at the end saved as Windows would have written them,
  wsock32's ordinals that differ from ws2_32's (10, 11, 12).
- **user32**: input as window messages (`WM_KEYDOWN`, `WM_CHAR` from TranslateMessage, the mouse's), `GetMessageA`, a message queue for each thread,
  timers, the cursor (moved by the page's motion under Pointer Lock, set by `SetCursorPos`), display modes.
- **OpenGL 1.1** (`[libraries.opengl32]`, `rt/windows-x86/opengl32.c`): immediate mode and client arrays packed into
  one vertex stream, two texture units with their environments as WGSL (`gl_ffp.c`, every key validated by naga in
  `tests/gfx/gl-ffp.sh`), alpha test, fog, polygon offset, one clip plane, `glDrawPixels`, `glReadPixels`, pixel
  formats and `SwapBuffers` in gdi32. For id Tech 4 ([Prey](prey.md)): the combine environment, cube maps, texture
  coordinate generation, S3TC (kept as blocks where the GPU has them), buffer objects, ARB vertex and fragment
  programs as WGSL (`gl_arb.c`, every stage validated by naga in `tests/gfx/gl-arb.sh`), the stencil test with two
  sides, and copies of the window into a texture. For Shadow Warrior: the state put aside and back (`glPushAttrib`),
  textures read back (`glGetTexImage`), a window that changes its size. `tests/gfx/opengl.sh` draws with each in a program of our own and
  reads the pixels back in Chrome: the ones OpenGL's rules give. Not yet: lighting, display lists; vertices kept on
  the GPU ([prey-demo.md](prey-demo.md#not-done)).
- **OpenGL 2.1**, for an app whose recipe asks for it (`[quirks] opengl = "2.1"`; [SteamWorld Dig](steamworld-dig.md)):
  GLSL 1.10 and 1.20 as WGSL (`gl_glsl.c`, every stage validated by naga in `tests/gfx/gl-glsl-x86.sh`), programs with
  their uniforms and attributes (`opengl21.c`), framebuffer objects, blend equations, generated levels, texels packed
  in 16 and 32 bits. `tests/gfx/opengl.sh` reads their pixels too. What is not done is on
  [the platform's page](spec/platforms/windows.md#opengl).
- **DirectSound** (`[libraries.dsound]`): software buffers on the runtime's mixer (no hardware buffers). For a 32-bit
  program its 3D sound is mixed too (`DSBCAPS_CTRL3D`, `IDirectSound3DBuffer`, the primary buffer's
  `IDirectSound3DListener`): distance, the cone, the side as stereo panning, the Doppler shift, deferred settings.
  `fixtures/dsound3d` prints 118 lines and its recording holds 37 tones, a scene each, at the levels Microsoft's
  documentation gives where it gives one (`tests/run.sh dsound3d`; not compared with Wine yet). A 64-bit program is
  refused `DSBCAPS_CTRL3D`. Not measured on Windows, and said so in the source and the fixture: how far to the side
  a source above or below the listener is; what `SetAllParameters` says of a distance of 0 or less; whether a buffer
  muted past its greatest distance goes on playing unheard, as it does here (Microsoft: it "will stop playing");
  what is played of a buffer whose bytes are not whole frames; what an interface released once more than it is held
  says (0 here); what is heard of a source whose position, velocity or cone direction is no number. Such a vector is
  taken and read back, which Wine's tests expect of Windows for a position, and the mixer goes on with the last one
  that was numbers. Known to differ from what Wine's tests expect of Windows: `SetOrientation` takes a front and a
  top that are parallel or of no length. One source for both widths (`rt/windows/dsound.c`); `base/windows-x64` has
  the library too.
- **Direct3D 11 and DXGI** (`[libraries.d3d11]`): the 64-bit base's, from the same sources
  (`rt/windows/d3d11.c`, `rt/windows/dxgi_swapchain.c`, `rt/dxgi.c`), with the display as one DXGI output, its
  modes, `ResizeTarget` and full screen. A program of our own (`fixtures/d3d11-many`: 309 shaders made at run
  time, 365 draws a frame) built for both widths prints the same lines, and its GPU traces show the same draws, each
  with the same state (`tests/run.sh d3d11many`); in Chrome the two shots are the same bytes (`d3d11manygfx`). Deferred contexts
  record on any thread: 3,072 squares a frame recorded by a second thread and executed by the immediate context
  give the same picture ([ezengine.md](ezengine.md#deferred-contexts)). A buffer is sent to the GPU
  once and then where a reported write changed it (`GPU_RESOURCE_REPORTED`; `SW_GPU_VERIFY=1` checks the reports):
  3,072 draws a frame from a 5.5 MiB pool send 1.4 MiB a frame, where they sent 21 MiB; `Map` with `DO_NOT_WAIT` on a
  staging texture answers `DXGI_ERROR_WAS_STILL_DRAWING`, and the page reads on while a staging buffer's bytes come home
  (`tests/run.sh d3d11pools`, `d3d11queries`;
  [ezengine.md](ezengine.md#what-a-frame-sends-of-direct3d-11s-buffers)). A constant buffer has no memory until first
  written or bound, then one slot of its size from slabs shared by all, a new one at each write the GPU may still
  read, without waiting: 50,000 constant buffers, a fifth of them written, take 12 MiB where the 32-bit program ran out
  of memory at the 14,087th (`tests/run.sh d3d11cbs`; [ezengine.md](ezengine.md#what-direct3d-11s-constant-buffers-cost)).
  A default vertex or index buffer of up to 64 KiB goes there the first time a write of it would wait. Dynamic vertex and
  index buffers take their slots from the slabs too: BioShock Remastered's 1,363 took 1,245 MiB
  for 81 MiB asked, and its module's memory at the level's surface is 2,370 MiB where it was 3,677; the batches the
  GPU has run are no longer misjudged after 2 GiB of the ring ([ezengine.md](ezengine.md#what-direct3d-11s-dynamic-buffers-cost)).
  Some frames of an app can be captured in Node or the page and drawn again by either back end (`SW_GPU_CAPTURE`,
  `tools/gpu-replay.mjs`: the fixture's replayed frame is the live one, byte for byte;
  [rendering.md](rendering.md#a-frame-captured-and-drawn-again)).

| # | Milestone | State |
|---|---|---|
| M0 | census, recipe, oracle | **done** (2026-11-27): the build's 801 files equal Wine's install |
| M1 | lift and start in Node | **done** (2026-11-27): strict, on the virtual clock, the engine plays its logos and reaches the menu (2,649 frames, 48,715 draws, no record the null back end finds inconsistent); its console log is Wine's but for what the machines are (CPU, renderer, pixel formats, sound) |
| M2 | OpenGL's pixels in Chrome | **done** (2026-11-27): the menu within 0.4 of 255 of Wine's screenshot on average, the menus and the briefing within 0.1 |
| M3 | Sound: Miles on DirectSound | **done** (2026-11-27): the level session's sound within 0.3 dB of Wine's recording on average, the same course (correlation 0.93) |
| M4 | Played by hand | under way: how to play it is in [mohaa.md](mohaa.md#play-it); by hand on a real GPU still to do |

### Super Meat Boy (2010), the first with shader model 3

Built from the folder Steam installed and two of Microsoft's cabinets ([super-meat-boy.md](super-meat-boy.md)). It brought
Direct3D 9's shader model 3, XAudio2 2.7 with ADPCM, the display's modes, and registered waits and timer queues. Scripted
keys play level 1-1 to its end in strict mode, and its save is read back at the next start. On an RTX
5080 Laptop it draws 60 frames a second, there too with the first level played by keys. Still to do: played by a person, a
real gamepad, and a comparison with Wine.

### Shadow Warrior Classic Redux (2013), a game that asks Steam

The Build engine on OpenGL 1.1 and SDL 2, from the folder Steam installs ([shadow-warrior.md](shadow-warrior.md)). Its
image builds, and it starts in Node, strict, through its crash reporter and both of Microsoft's C++ runtimes to its
question to Steam ([research/steam.md](research/steam.md#a-game-that-asks-steam)). There it ends on a computer without
Steam. With its owner's Steam signed in it was accepted, and in headless Chrome its films, its menu and the first levels
of both episodes ran. A game saved in a level was there after the page was loaded again, and went on. Its effects and
its music are in the sound Node records. No stand-in's yes is used with the game. What it imports was checked with
programs of our own (`tests/run.sh win32sdl`, `rawinput`, `opengl`). Still to do: played by hand; game controllers.

### LUFTRAUSERS (2014), GLSL 1.20 on OpenGL 2.1

An engine of its maker's own on SDL 2, OpenAL Soft and OpenGL 2.1, from the folder Steam installs
([luftrausers.md](luftrausers.md)). Its seven images build into a module of 27.9 MB, with Microsoft's C++ runtime of 2010
out of Microsoft's own setup program. In headless Chrome with no graphics card scripted keys played its tutorial, fights,
missions, the hangar and flights with new parts, and the save is kept. The still screens and the sound agree with
Wine's. Steam's library runs as shipped and finds no Steam. `tests/run.sh luftrausers` plays its session in Node. On an
RTX 5080 Laptop its first flight drew 30 frames a second, the game's own rate. Still to do: a gamepad, played by hand.

### BioShock Remastered (2016), the first Direct3D 11 game

A 32-bit Unreal Engine 2.5 game on Direct3D 11, GOG's build: 22 GB installed, with Havok, FMOD Ex, Bink and a Flash
interface ([bioshock.md](bioshock.md) has the census, the choices and the start's progress). Its code builds: ten
images lifted together (the exe, the game's DLLs, Microsoft's C++ runtimes of 2012 and 2017 and its HLSL compiler),
4.7 million instructions, a module of 93 MB. GOG Galaxy is answered as on a PC without the Galaxy client: nobody is
signed in. In Chrome on an M1 it plays from a new game through Welcome to Rapture into its second level, the Medical
Pavilion, steered by a script; a person played its beginning and found it playable. It saves and loads. At the dock it
draws about 79 frames a second, in the lighthouse 118 and more. The 50,176 constant buffers it makes filled the module's
memory at first; now one costs nothing before it is written.

What it brought to the runtime so far:

- **The process**: a DLL starts after the DLLs it imports from; the Universal C runtime's start-up tables read at
  the guest's pointer size; an image placed high (the exe sits at `0x10900000`) gets the initial memory it needs. The
  257 MiB of addresses below it are the heap's ([memory.md](memory.md#32-bit-apps-an-image-that-must-load-low)): the
  level takes 2,113 MiB of the 4 GiB where it took 2,370.
- **The version of Windows** an app is told is the registry's
  ([spec](spec/platforms/windows.md#the-version-of-windows)); the recipe says Windows 7 SP1.
- **user32**: the wide forms of the window functions, 64 window classes, class and window data, properties, the
  system's colours, posted messages, the focus and the parent functions; dialogs answer that they are not made.
- **Others**: the user's folders (`SHGetFolderPath`), `CreateDIBitmap`, global atoms, `lstrlen` and `lstrcmp`,
  XInput 1.3 (the host's gamepad since [VVVVVV](vvvvvv.md)), DirectInput's Unicode interfaces, `COMCTL32`, `IMM32` and `ole32`'s small functions for
  32-bit apps too (`rt/windows/`), a library `galaxy`; the video adapter's memory through Windows Management
  (`rt/windows-x86/wmi.c`). `fixtures/win32api` calls them (`tests/run.sh win32api`).
- **Pipelines as a game meets them** ([rendering.md](rendering.md#pipelines)): the page asks for the rest of a
  frame's new pipelines with the first one missing and waits for them together (one of the game's shaders took
  103 ms to compile on an M1, one after another before); it keeps a record of the pipelines a run drew with and makes
  them in the background at the next start, or from a recipe's `[shaders] pipelines`; `&pipelines=skip` draws on
  without them. Measured on `fixtures/d3d11-pipes` (`tests/run.sh d3d11pipes d3d11pipesgfx`), not yet on the game.

| # | Milestone | State |
|---|---|---|
| BS0 | census, the choices for each library | **done** (2026-12-18) |
| BS1 | builds | its code, from an installed folder (`tests/run.sh bioshock`); the recipe names the installer and its steps, and `pisco build` has yet to make its 22 GB image |
| BS2 | starts in Node, strict | as far as the Direct3D 11 device and swap chain (2026-12-18), where the memory was full; since then past it |
| BS3 | the first frame, in Node and then Chrome | frames in Node (74,517 in a run, 2026-12-18), and in Chrome on an M1's GPU the logos' films and the main menu, drawn as they should be (2026-12-19; [bioshock.md](bioshock.md#in-chrome)): first with the buffers' rings cut to 16 KiB by hand, then with the code as it is, once a constant buffer cost nothing before it is written. Its other dynamic buffers followed: 2,372 MiB of the module's memory in the first level ([bioshock.md](bioshock.md#the-constant-buffers)) |
| BS4 | the menu, sound, a level | the menu answers the keyboard and the mouse; a new game loads its first level and plays its opening (the film in the plane, the title, the sea from under water), once the recipe says four processors: on one the game waits for ever for task threads it did not start ([bioshock.md](bioshock.md#the-task-threads)). At the surface it shows the hint to move; with the fire, the plane's tail, the lighthouse and the sky. After long frames the game drowned its player there, as on some Windows PCs: its recipe holds the clock at 50 ms a frame ([bioshock.md](bioshock.md#the-opening-and-long-frames)). Then the whole first level and the change to the second ([bioshock.md](bioshock.md#past-the-first-door)) |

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

## Research

- **x86-64 programs in a tab.** The lifted Linux was measured against tabc and against a kernel compiled to wasm, and
  lost to both ([folded](folded.md#tabc-poc), [folded](folded.md#tabc-pisco)). The direction is an x86-64 front end in
  kwemu on a fork of unkernel, measured and patched ([research/x86-paths.md](research/x86-paths.md)): `tools/x64`
  builds the fork's kernel with our patches (`tools/x64/patches`), and `tests/run.sh x64` runs our process and libc
  tests on it against their native runs. Summaries: [folded](folded.md#status-microvm-x86-research).
- **Research, formal verification** ([research/formal-verification.md](research/formal-verification.md),
  `tools/proofs`, `tests/run.sh proofs`): which prover fits which part of PISCO, and a proof of concept in four. A SAT
  solver (CBMC) on the lifter's own output for 1,506 instruction forms, against Intel's manual written as C and
  tested on the CPU: 1,472 proved for every input, 29 shown wrong (rotates of a byte by 8, OF after `shld`, a 32-bit
  `shld` by 0, divisions whose quotient does not fit, a 64-bit `idiv` that stops), 5 open. All 29 fixed in
  `rt/cpu.h` and the lifter: then 1,494 proved, 0 wrong, 12 open (divisions and the 64-bit multiplications, which
  the solver does not finish). `tests/run.sh insn`, a default step, runs the forms on the CPU against the lifted C
  and the specification, no prover needed; `tests/run.sh insn32` does the same for 2,110 forms of 32-bit code
  (`rcl`, `rcr`, the #DE cases; 416 on memory: addressing modes, the stack, `enter`, string instructions,
  `lock`; 267 x87 at control words 0x27F, 0x07F and 0xE7F; the flags' upper half, DF and NT through `popfw` and
  `popfd`, a segment register read), lifted as a Windows program and as a DOS program and
  run on the CPU in 32-bit mode and as wasm: 71 x87 forms differ, by class (arithmetic ignores RC, rounds twice at
  24 bits and has a double's exponent; NaN payloads; 80 and 64-bit values through a double; `fscale` out of range;
  the transcendentals near multiples of pi/2); listed, not fixed (`fisttp` out of range, `fprem`'s partial remainder
  and atomics on an operand that is not aligned, which trapped in wasm, were); the double rounding and the
  exponent's range as classes told by the value, in any form (since 2026-12-12, when the nightly met them in 12
  more). `_ftol` agrees.
  The vector unit's forms run there too, on the CPU and as wasm, with YMM and MXCSR in the
  state: 1,403 SSE to SSE4.2, AVX, AVX2 and FMA forms (moves, bitwise, float arithmetic, compares, conversions,
  MXCSR's modes, integer arithmetic, shifts, packs, shuffles, permutes, dot products, string compares, crc32, fused
  multiply-adds). Found: conversions ignored MXCSR's rounding mode, `dpps` and `dppd` summed in another order,
  `vmovddup` on ymm cleared the high half, `vmovmskpd xmm` read it, and `pcmpestri` with REX.W, `vaddsubpd`,
  `vhsubpd`, `vpermilpd` by a register and `vpclmulqdq` were not lifted (fixed); two NaN sources give the second's
  NaN (also `haddps`, `haddpd`, `addsubpd`, by clang version), RCP and RSQRT at denormals, RC, FTZ, DAZ in
  arithmetic, and FMA, which rounds twice, differ (listed). `tests/run.sh insnseq` runs random functions of those
  forms, with diamonds, loops past AGAIN's 256 rounds and conditions read far from their flags, lifted under the
  defaults, `LIFTER_AGAIN=0` and `LIFTER_LOCAL_REGS`, against the CPU natively and as wasm: a rotate by CL of 0
  was taken as a write of CF, and a loop's carry was lost when it entered its function again (fixed).
  `tests/run.sh insnseq32` does the same for 32-bit code with the games' x87 code (compares read through `fnstsw`
  and `sahf`, the stack across branches and loops, `_ftol`, 24-bit precision compared exactly), as a PE32 and an LE:
  the lifter now writes the sum for `xadd` of a register with itself. `rep movsd` copies backward in order as wasm,
  even when one store overlaps the next load ([the nightly finding](research/formal-verification.md#backward-rep-movsd-with-overlapping-operands-2026-12-31)).
  The same facts in Lean 4 and Rocq, `mulhu64` proved where the solvers give no answer, and the GPU ring model-checked in
  TLA+: it holds without its timeouts. The same process on the RV64 and AArch64 front ends (#216), with Unicorn
  (QEMU's cores) where the CPU stood: the integer forms proved but the multiplies and divides (RV64 298, AArch64
  1,155: `sbfiz`'s undefined C and 8 forms not lifted, fixed); the floating-point and SIMD forms run against the
  manuals in C (RV64 152: NaN-boxing, NaNs, rounding modes, FCLASS; AArch64 674: Arm's NaNs, `fnmadd`'s signs, 35
  not lifted; all fixed). Now 0 forms differ, on this host and as wasm: `tests/run.sh rv64insn` and `a64insn`,
  default steps. Not covered: FPCR (AArch64's rounding mode), the exception flags, a proof of the floating point.
  Then arm64e's instructions (iOS 27's code; #268, 2026-12-10): pointer authentication with its keys off, RCpc,
  `fjcvtzs`, LSE, CRC32, FlagM, Darwin's registers; then (2026-12-11) FEAT_FP16, AES, PMULL, SHA-1/256/512, SHA-3,
  SM3, SM4 and the NEON forms Apple's compilers emit (98 Homebrew arm64 programs: 29,278 words refused, now 2,340,
  all SVE or data), MTE with tag access off, FCMA, FHM, FRINTTS, I8MM, the ID registers. Every word of iDroid's ISA
  census classes is lifted, and its probes, its commpage's features and its emulated registers. 1,403 + 1,507 forms
  run in Unicorn's max CPU, 0 differ; 16 have undefined behaviour in C (tools/proofs/a64/known.txt). Not lifted: SVE, SME (iDroid tells iOS it has neither); not run: iOS itself
  (Darwin's system calls, Mach-O).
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

- `tests/run.sh bigapp` sometimes hangs in CI, in the half with Chrome: a page prints nothing and is stopped after 600 s.
  Seen three times: twice on 2026-12-21 (runs 50854755758 and 50906494163, two branches with nothing in common), and
  on 2026-12-22 (run 50973858052, first attempt), the first since the step says which page it was. That was the second
  of `pisco open`'s three, the one that reads ranges. The server logs each request as it has read it, and had logged
  none: the page's own address was never asked for, or the request did not reach the server whole. So it was not
  bigread, nor the reading of large files. The build and the half in Node
  passed that time, and the same commit passed when run again. Cause not known. Since then `run-chrome` says at a timeout
  what Chrome answered to `Page.navigate` and which address the page is at: the next hang's log has both.
- Metro Exodus shows its texts in Ukrainian; on Windows they are English. A check of the game's own is not passed here. Cause not
  known; left open on 2026-12-29 ([what was ruled out, and four guesses](metro-exodus.md#open-debt-its-texts-are-ukrainian)).
- A movie Bink 2 plays through DirectSound loses about a second of its sound on a virtual clock, at other places in
  each run; on the host's clock it is whole. Cause not known ([spec/sessions.md](spec/sessions.md), Time).
- A malformed cabinet can stop `pisco` with a panic of the `cab` library (0.6.0) where an error should be said: a file
  whose place is past its folder's data. Seen with cabinets made for it, in a recipe's `cab` step. An input's sha256 is
  checked first, so it takes a recipe that names such a file, or an `unpinned` input that is one.
- 64-bit exceptions resume at the landing pads the lifter finds: GCC / LLVM LSDA, C scope tables, MSVC FH3 catch
  and cleanup funclets and catch continuations, and FH4's compressed tables (handlers named by a local
  `__GSHandlerCheck_EH4` too).
- 32-bit exceptions ([how-it-works.md](how-it-works.md), "Exceptions in 32-bit code"; `tests/run.sh seh32 seh32dll`):
  - A fault of the CPU (an access violation, a division by zero, an illegal instruction) is not raised as an
    exception: it stops the app, as before. Only what the app raises itself is dispatched (`RaiseException`, `throw`).
  - A handler that continues at another address than the raise's can only continue at a landing pad.
  - A `longjmp` of the lifted C runtime finds its function by the stack pointer and the place to resume at. If a
    function calls itself and the inner call was entered above the `setjmp`'s stack pointer (after the caller dropped
    a call's arguments), the inner one is taken. Not seen; the fixtures do not build such a case.
  - The runtime's own `msvcrt.dll` has no `_except_handler4_common` (an exe built by Visual C++ 2005 or later calls
    it): such an app takes Microsoft's C runtime DLL, lifted.
  - A program built by GCC's MinGW (its unwinder returns to the landing pad) does not unwind. llvm-mingw's does.
  - Vectored handlers are not called for a 32-bit app.
- 32-bit apps: 3DNow is not lifted (the virtual CPU does not report it, so apps take other paths). Direct3D 9 has no
  device loss and no `Reset`, and `CreateQuery` answers `D3DERR_NOTAVAILABLE`. It draws without the stencil test and
  user clip planes, table fog as vertex fog, and a `Clear` of part of a target clears all of it; its fixed-function
  draws use texture stage 0 only; a draw samples only `A8R8G8B8`, `X8R8G8B8` and floating-point (`R16F` to
  `A32B32G32R32F`) textures, and one with another format (DXT, 16-bit colour) is left out. GDI draws no rotated text.
- AVX, AVX2, FMA and BMI are lifted (`avx.rs`, `rt/avx.h`; `tests/avx.sh` checks 162 results against the CPU),
  masked moves, non-temporal moves, gathers and `vfmaddsub` / `vfmsubadd` among them. A VEX instruction `avx.rs` does
  not handle still traps, and so do FMA4 and XOP (AMD's), AVX-512 (EVEX) and AES-NI. CPUID still does not report AVX, so apps that check it take their SSE paths; a PS5 app does not ask.
- A 32-bit Windows app that writes over a byte the lifted code does not read (a jump's target, an instruction's first
  byte) runs the old instruction; the lifter says so when it lifts, where it sees the store. A DOS app is stopped there
  ([Daggerfall](daggerfall.md)). The same stop for Windows apps would change the C of Thief Gold, so it needs its session run.
- A 64-bit `jmp reg` the lifter finds no table for is a call through the runtime: right for a tail call through a
  pointer, a stop (`no lifted function`) for a switch it did not recognise. `LIFTER_LIST_JMP=1` lists them; in
  MeshRenderSample's 18 modules none of the 64 left is a switch, nor of the 5 left in `d3dcompiler_47.dll`
  ([ezengine.md](ezengine.md#the-samples), [folded](folded.md#ezengine-lf1-lf2-switches)). `tools/check-tables.py` reads a lifted image's MSVC tables again from the file and
  lists any jump whose cases differ.
- x87 is emulated with doubles (no 80-bit precision) for Windows and console apps, which run it at 53 bits; a
  Linux app's registers keep 64 bits (`rt/cpu.h` `fpx`), its transcendental instructions compute in doubles.
  `fbld` and `fbstp` are not lifted. `fnstenv` writes a tag word made from the stack's top (empty or valid: no
  zero or special tags), which is what an engine reads to see that the stack is empty (fixtures/x87, Wine's line).
- Memory protection, guard pages and write watches do not exist; the VFS keeps S:\ and (Windows desktop apps) what an
  app writes in its own folder, in the one it is started in and under its user's folders ([what is kept](spec/platforms/windows.md#what-is-kept)), not
  deletions of the image's files.
- One wait list serves all waits (events, semaphores, mutexes, address waits): correct, not fast with many threads.
