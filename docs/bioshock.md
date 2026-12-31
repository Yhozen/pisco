# BioShock Remastered (2026-12-19)

A 32-bit Windows game of 2016 on Direct3D 11: Unreal Engine 2.5 with Havok, a Flash user interface, Bink movies and
FMOD Ex. This page is its census (milestone BS0), how its code is built (BS1), how far it starts in Node (BS2) and
what it draws in Chrome (BS3): what it is made of, what it asks of Windows, the choices made for each library, and
the start's progress one fix at a time. The game's files, Microsoft's DLLs, lifted code, logs and pictures stay outside the repository: this page
holds names, counts, sizes and hashes only.

Where it stands: its code builds from an installed folder, and it starts in Node in strict mode. In Chrome on an
Apple M1's GPU, with the code as it is, **it plays its logos' films and draws its main menu, which answers the
keyboard and the mouse** ([In Chrome](#in-chrome)). The game makes 50,176 constant buffers, which filled the
module's memory until a constant buffer cost nothing before it is written
([below](#the-constant-buffers)). A new game loads its first
level, plays its opening (the film in the plane, the title, the sea seen from under water) and gives the player the
game: at the surface, "Press W, S, A and D to MOVE", with the fire, the plane's tail, the lighthouse and the moon. In four of six runs in
Chrome the player drowned before it, as on some Windows PCs: the game's own fault when frames are long, which the
recipe's `longest_frame` keeps from it ([The opening and long frames](#the-opening-and-long-frames)). From there
one game was played by hand: into the lighthouse, down to the bathysphere, the ride with its film, the next
level's load and its first scene, with no WebGPU error ([The lighthouse and Rapture](#the-lighthouse-and-rapture)).
The game's saves are kept: the level's autosave and a save by hand are listed in the main menu of a new run and
load ([Saves](#saves)). Later runs went on through that level into the second, the Medical Pavilion
([Past the first door](#past-the-first-door)). A person can play it in their own Chrome from the unpacked folder, with no flag
([Play it in Chrome](#play-it-in-chrome)). The recipe names the installer and its steps, but `pisco build` has not
made its image yet.

## The files

GOG's offline installer, version 1.0.122872 (build 25715): Inno Setup 5.6.2 in GOG's Galaxy format, an `.exe` of
1,095,008 bytes (sha256 `6a88a9663dfeac1e310fcfdd8c864affc9bd845f45ce1972227f62fa82eed274`) with four `.bin` files
beside it, 15.7 GB in all. Installed, the game is 749 files and 22.26 GB: `Build\Final` (230 MB) and
`ContentBaked\pc` (the rest: 74 Bink movies, 5.95 GB; FMOD sound banks, 2.2 GB; 46 Flash files; the packages).

| File | Size | sha256 | What |
|---|---|---|---|
| `Build\Final\BioshockHD.exe` | 21,700,512 | `f508a3d568be683b3a3af68b59c4dce4f161362ea10ad6701f132f9706c69d2a` | PE32, linked 2018-10-09 with Visual C++ 2012, image `0x10900000`–`0x12016000` with relocations, TLS, subsystem version 6.0 (Windows Vista and later), large-address-aware; plain sections, no wrapper |
| `common.dll` | 25,600 | `039f7000853d6efac07ad0bd9fddc11eaf2bfed3aa96b2b68b63d1133e957018` | GOG's stand-in for Steam's API ([below](#galaxy)), built with Visual C++ 2017 |
| `Galaxy.dll` | 10,480,128 | `33f90c63b20e7c38c3246e32e45ec96a432a6007447099a76633100434975564` | GOG Galaxy's SDK 1.131.1 |
| `fmodex.dll` | 1,263,616 | `43e4ca76aed0aef796a9707c6e9348b053c93e5a28cb812aaba317584fc52160` | FMOD Ex, not packed |
| `bink2w32.dll` | 318,464 | `947893364f72432a8ea0052d41dd982a3369a47505cedd933e469f291b5d67a6` | Bink 2 |
| `amd_ags_x86.dll` | 94,208 | `446f8726d66190fe5f4229e9354be4ec0b9c65e93b20cf1966c7bfda865f30b6` | AMD's GPU services |
| `ShaderCache.pcs11` | 88 MB | | 20,419 compiled shaders ([below](#the-shader-cache)) |
| `BakedScripts\pc\*.U`, `*.ini`, `steam_appid.txt` | | | the engine's scripts and settings; `Startup.ini` names `..\..\ContentBaked\PC`, so the working folder must be `Build\Final` |

There is no launcher and no `steam_api.dll`.

Microsoft's DLLs the game needs are not installed by the installer's files; they are in the redistributables it
carries (`__redist`) and would be installed by their own set-ups. Here they are taken out and lifted with the game:

| DLL | Size | sha256 | From |
|---|---|---|---|
| `msvcr110.dll` | 875,472 | `b30160e759115e24425b9bcdf606ef6ebce4657487525ede7f1ac40b90ff7e49` | `MSVC2012\vcredist_x86.exe` (6,554,576 bytes, sha256 `b924ad8062eaf4e70437c8be50fa612162795ff0839479546ce907ffa8d6e386`), a WiX Burn bundle |
| `msvcp110.dll` | 535,008 | `c8d5572ca8d7624871188f0acabc3ae60d4c5a4f6782d952b9038de3bc28b39a` | the same |
| `vcruntime140.dll` | 87,360 | `f7ab3e530de4233c09ba669875d9d8f577582d01cb2c6b24f04a2309c88573c4` | `MSVC2017\vcredist_x86.exe` (14,611,496 bytes, sha256 `eb5f74215e4308d8f2b1d458e78f33050a779b9be19baaa2174de1be9be1b830`), a Burn bundle |
| `msvcp140.dll` | 462,120 | `742605a79dc9eddbdca5224d3e26c321eab5f48290dbefdb6f11ebdadcf717b6` | the same |
| `D3DCompiler_43.dll` | 2,106,216 | `2f23182ec6f4889397ac4bf03d62536136c5bdba825c7d2c4ef08c827f3a8a1c` | `DirectX\Jun2010_D3DCompiler_43_x86.cab` (931,471 bytes, sha256 `417eebd5b19f45c67c94c2d2ba8b774c0fc6d958b896d7b1ac12cf5a0ea06e0e`) |

## What the code imports

`BioshockHD.exe` imports 760 functions from 26 DLLs:

| DLL | Count | |
|---|---|---|
| `MSVCR110`, `MSVCP110` | 167, 113 | the C and C++ runtime of Visual C++ 2012 |
| `USER32`, `KERNEL32`, `GDI32` | 156, 142, 24 | windows of both kinds (ANSI and wide), menus, dialogs: the engine's own window library |
| `fmodex` | 61 | by C++ name: `System`, `Sound`, `Channel`, `ChannelGroup`, `DSP`, `Geometry` |
| `WSOCK32` | 21 | |
| `bink2w32` | 16 | |
| `dbghelp` | 11 | `StackWalk64`, the `Sym*` functions, `MiniDumpWriteDump` |
| `ADVAPI32`, `common`, `IMM32`, `ole32`, `SHELL32` | 7, 7, 6, 5, 4 | |
| `D3DCOMPILER_43` | 3 | `D3DCompile`, `D3DPreprocess`, `D3DReflect` |
| `COMCTL32`, `COMDLG32`, `amd_ags_x86`, `OLEAUT32`, `WINMM`, `XINPUT1_3` | 2 each | `InitCommonControls` and both XInput functions by ordinal |
| `d3d11`, `d3d9`, `DINPUT8`, `DSOUND`, `MSIMG32` | 1 each | `D3D11CreateDevice`, `Direct3DCreate9`, `DirectInput8Create`, `DirectSoundCreate8` (ordinal 11), `TransparentBlt` |

It does not import `dxgi.dll`: it loads it by name at start.

The other images: `fmodex.dll` imports KERNEL32 102, WINMM 22, WSOCK32 18, MSACM32 6, ole32 6, ADVAPI32 5,
USER32 2. `bink2w32.dll` imports KERNEL32 47, WINMM 12, USER32 8, ole32 2, and 19 from `mss32.dll` as delay imports
([below](#bink-and-mss32dll)). `amd_ags_x86.dll` imports KERNEL32 67, GDI32 3, USER32 1. `msvcr110.dll` imports
176 from KERNEL32 alone; `msvcp110.dll` 170 from `msvcr110.dll` and 37 from KERNEL32. `D3DCompiler_43.dll` imports
msvcrt 64, KERNEL32 41, GDI32 1. `common.dll` imports 8 from `Galaxy.dll`, KERNEL32 22, VCRUNTIME140 12, MSVCP140 1,
ADVAPI32 1 and 15 from the Universal C runtime's API sets. `Galaxy.dll`, which is not lifted, imports KERNEL32 173,
WS2_32 38, bcrypt 21, ADVAPI32 16, CRYPT32 12, USER32 8, GDI32 5, IPHLPAPI 2, MSWSOCK 2, SHELL32 1.

## The lifter

Ten images lifted together (the exe, `D3DCompiler_43`, `fmodex`, `amd_ags_x86`, `msvcr110`, `msvcp110`, `common`,
`vcruntime140`, `msvcp140`, `bink2w32`), with `Galaxy.dll` answered by the runtime:

| | |
|---|---|
| Functions | 161,166: 28,513 hard entries, 132,653 soft |
| Instructions | 4,712,103 distinct (the exe 3,499,179; `D3DCompiler_43` 472,233; `fmodex` 290,672; `msvcr110` 181,940; `msvcp110` 81,627; `msvcp140` 81,298; `bink2w32` 63,917; `amd_ags_x86` 20,193; `vcruntime140` 17,884; `common` 3,160) |
| Jump tables | 1,455 recovered; 89 indirect jumps left unresolved |
| Not lifted | 1,108 instructions (0.02 %), all in code only a soft entry reaches: port I/O (`Outsd` 215, `Outsb` 185, `Insb` 82, `Insd` 63, `In` 39), `Arpl` 154, 127 `Mov` forms, `Bound` 52, BCD arithmetic, 15 `Cvtpi2ps`, 10 3DNow. Each stops the app if it is reached; none was on the way to `D3D11CreateDevice` |
| Imports | 1,821, of them 570 between the images |
| Time | the lift 45 s; the C compiled in 862 CPU-seconds, 4 min 37 s with four compilers at once (0.18 ms an instruction) |
| Output | 32 C files; `app.wasm` 93 MB (wasm32); the build's folder 570 MB |

The exe's image ends at `0x12016000` and the DLLs are placed above it, to `0x12c58000` (300 MiB). A module's first
64 MiB of memory was not enough to hold that: the link now declares what the images need (the end of the images and
64 MiB more, when that is more than the default), and the hosts give a module the initial memory it declares
(`tools/build-app.sh`, `crates/pisco/src/build.rs`, `web/memory64.mjs`, `web/browser/main.js`).

`pisco census`'s "not implemented" count is too high when system DLLs are lifted from another folder
(`--dll-dir`): it counts their functions as missing. At its start the runtime says how many of the 1,821 imports
nothing answers: 235 before this work, 120 after it. Of the 120: KERNEL32 44 (timer queues, the console's input,
pipes, `CreateProcessW`, the heap's checks: most of them the C runtimes' own), USER32 35 (menus, `DrawText`,
`DrawEdge`, MDI windows), `dbghelp` 11, GDI32 10 (`BitBlt`, `TextOutW`, pens and lines), `MSACM32` 6, `WSOCK32` 3
(the asynchronous forms), `COMDLG32` 2, SHELL32 2, and one each of `d3d11` (`D3D11CreateDevice`, answered since by the library `d3d11`: 119 now), `DSOUND`
(`DirectSoundCreate8`), `MSIMG32`, `ole32`, `ADVAPI32`, `msvcrt` and the Universal C runtime. Most will never be
called; `SW_STRICT=1` names the ones that are.

## The shader cache

`ShaderCache.pcs11` holds 20,419 DXBC containers, 18,460 distinct: 508 `vs_4_0` and 17,952 `ps_4_0`, with the chunks
RDEF, ISGN, OSGN, SHDR and STAT; the largest is 11,204 bytes; 50 distinct opcodes; no geometry, hull, domain or
compute shader. At most 10 textures, 10 samplers and 1 constant buffer a shader. `web/gpu/dxbc2wgsl.js` translated
18,408 of them (3.8 s for all, 149 MB of WGSL) and naga 30.0.2 accepted every one; the other 52 stopped at
`dcl_indexRange`, and 398 carry the note that clip and cull distances are dropped.

The recipe translates it when the image is built (`[shaders] translate`): on 2026-12-19, `tools/shader-prep.mjs`
translated all 18,460 (none stopped at `dcl_indexRange` any more) and naga accepted every one, in 225 s on an M1;
the image's shaders layer gains 36,920 files, 173 MiB (20 MiB gzipped), against 22 GB of the game. A draw then
finds its shader's translation in the image instead of translating it, and a record of pipelines shipped with the
recipe can be made at a first run's start ([rendering.md](rendering.md#pipelines)). From a folder, the same
translation goes beside the exe: `node tools/shader-prep.mjs "<game folder>/Build/Final/ShaderCache.pcs11" --out
stage/shaders`.

## The choices

### The C and C++ runtime

Microsoft's own DLLs are lifted, as Tag's D3DX is: `msvcr110.dll` and `msvcp110.dll` for the exe, `vcruntime140.dll`
and `msvcp140.dll` for `common.dll`. They import only from KERNEL32 (and each other), and of `common.dll`'s 15
Universal C runtime functions the base lacked one (`_ismbblead`, not called at start). The Universal C runtime
itself (`ucrtbase.dll`) stays the runtime's, as for 64-bit apps.

This is the first 32-bit app here with a lifted DLL built on the Universal C runtime, and two things were wrong for
it ([progress](#progress)): `_initterm_e` and the `_onexit` table functions walked their tables in 8-byte steps, and
DLLs were started in the reverse of the order the lifter found them, so `msvcp110.dll` started before the
`msvcr110.dll` it calls into.

### D3DCompiler_43

Lifted from the cabinet, 472,233 instructions. Of its 64 imports from `msvcrt.dll` the base lacks one
(`_mbstrlen`). Its start-up runs; none of its three functions the exe imports was called before
`D3D11CreateDevice`.

### Galaxy

`common.dll` is GOG's replacement for Steam's API (its debug path names it `SteamWrapper_GA`): seven exports with
Steam's names (`SteamAPI_Init`, `SteamAPI_RunCallbacks`, `SteamUser`, `SteamUserStats`, `SteamApps`, `SteamFriends`,
`SteamUtils`) over classes named `NoDRM_SteamApps`, `NoDRM_SteamUser` and so on. It is the game's own code and is
lifted. What it does, read from its code:

- `SteamAPI_Init` always answers that it worked. It calls `galaxy::api::Init` with its client id, registers a
  listener for sign-in results and one for statistics, asks for a sign-in through the Galaxy client, and then calls
  `ProcessData` every 100 ms, at most 100 times, until its listener has an answer.
- Only when the sign-in succeeded does it ask for the user's id, their name, and their statistics and achievements.
  Every statistics call is guarded by that.
- Without a sign-in, the name it gives the game is Windows' user name (`GetUserNameA`).
- `SteamApps()->GetCurrentGameLanguage` asks Galaxy's `IApps` whatever the sign-in's result.
- `SteamAPI_RunCallbacks` calls `ProcessData` on every 10,000th call.

So the game is made to run without a Galaxy client, and the choice was between lifting `Galaxy.dll` and answering
for it. `Galaxy.dll` is 10.5 MB with its own networking and cryptography (it imports WS2_32, bcrypt, CRYPT32), about
2.2 million instructions more, to reach the one answer it can give here. The runtime answers instead
(`rt/windows-x86/galaxy.c`, the library `galaxy` of `base/windows-x86`, chosen by `[dll] "galaxy.dll" = "builtin"`),
as the SDK answers on a PC where the Galaxy client is not installed:

- The eight functions `common.dll` imports: `Init`, `Shutdown`, `ProcessData`, and the accessors `User`, `Friends`,
  `Stats`, `Apps`, `ListenerRegistrar`, which answer NULL before `Init` and after `Shutdown`.
- `IUser::SignedIn` is false. A sign-in is answered from the next `ProcessData`, once, with
  `OnAuthFailure(FAILURE_REASON_GALAXY_SERVICE_NOT_AVAILABLE)` to the listener it was given and to every registered
  one. `IUser::GetGalaxyID` is 0. `IApps::GetCurrentGameLanguage` is `"english"`, the SDK's own default.
- Every other method of the five interfaces (25, 39, 35, 4 and 3 slots) is a named slot that stops the run if it is
  called. None was.
- It never says anyone is signed in, owns anything or has an achievement. There is no code for those answers.

Measured in the start: one `Init`, one sign-in, one `ProcessData`, the failure delivered, and the game goes on (the
log's lines `galaxy: Init` and `galaxy: OnAuthFailure`). Not done: the SDK reads the installed language from
`goggame-<id>.info` beside the game; here the answer is always `"english"`, which is this install's language.

### FMOD

The game's `fmodex.dll` is lifted. The runtime's own FMOD Ex (`rt/windows-x86/fmodex.c`, written for Tag) has 23
functions; the game imports 61, among them `DSP`, `ChannelGroup` and `Geometry` methods, `getSubSound` and
`getOpenState`, and reads sound banks. In the start FMOD asks for the wave devices (`waveOutGetNumDevs`:
one, since #366; `waveInGetNumDevs`: none) and loads `dsound.dll`. The exe itself imports `DirectSoundCreate8` (ordinal 11), which
the runtime's DirectSound answers since #366. With it FMOD makes a DirectSound buffer in its start (98,304 bytes,
48 kHz, 16 bits, stereo), and Bink one for its film. Whether the game's sound is then heard is not measured yet.

### Bink and `mss32.dll`

`bink2w32.dll`'s 19 imports from `mss32.dll` (Miles, which the game does not ship) are delay imports: Windows'
loader does nothing about them when the DLL loads, and they are looked up when first called. Nothing is needed at
load here either, and `LoadLibrary` of a DLL that is not there already answers 0 with error 126, as Windows does.
`-nointro` is given in every run on this page; no movie was played yet.

### Input

- `XINPUT1_3.dll` (ordinals 2 and 3, `XInputGetState` and `XInputSetState`): the host's first gamepad since VVVVVV's port ([vvvvvv.md](vvvvvv.md)); no pad was connected in the runs here
  (`ERROR_DEVICE_NOT_CONNECTED`), as the 64-bit runtime answers. The start asked three times.
- `DINPUT8.dll`: the game asks for the Unicode interface (`IDirectInput8W`), which the runtime refused; the game
  did not check and called through a null pointer. The Unicode interfaces are now served by the same objects as
  the ANSI ones: they differ only in methods that carry text, none of which is implemented for either.
- `IMM32.dll`: no input method editor, as the 64-bit runtime answers (its file is now shared).

### The version of Windows

The exe needs Windows Vista or later. The base is Windows XP SP3 and its version was fixed in the code. The 32-bit
runtime now reads it from the registry key Windows keeps it in
(`HKLM\Software\Microsoft\Windows NT\CurrentVersion`: `CurrentVersion`, `CurrentBuildNumber`, `CSDVersion`), which
a recipe's `[registry]` can set ([spec](spec/platforms/windows.md#the-version-of-windows)); no new recipe key. The
recipe says Windows 7 SP1 (6.1.7601). The game's start reads `CurrentBuildNumber` from that key itself as well.

### The rest

- `dbghelp.dll`: not answered for 32-bit apps. Havok's stack tracer loads it by name, is told it is not there, and
  says so in the debug output; the exe's 11 imports from it were not called.
- `COMCTL32.dll`: `InitCommonControls` does nothing (the common controls are not here), `_TrackMouseEvent` accepts.
- `COMDLG32.dll`, `MSIMG32.dll`, `MSACM32.dll`, the menu and drawing functions of USER32 and GDI32: not called in
  the start, not answered.
- Dialogs are not made: `CreateDialogParam` answers as for a template that is not found. The game asks for its
  splash window that way, checks the answer and goes on without one.
- `amd_ags_x86.dll` is lifted. The game also looks for `atiadlxx.dll`, `atiadlxy.dll` and `nvapi.dll` by name, which
  are not there, as on a PC without those drivers.
- The registry: one key asked for that is not there, `HKCU\SOFTWARE\PersonalAudio\MyEars` (FMOD's).
- The user's folders are Windows XP's, under the base's `C:\Documents and Settings\player`: settings in
  `Application Data\BioshockHD\Bioshock`, saves under `My Documents\BioshockHD\Bioshock`.
- Memory and CPU features: nothing was needed beyond the base's defaults so far.

## Build and run from a folder

The recipe's steps read the installer (`tests/run.sh galaxy` measures them: 916 files, 22.4 GB, 139 s), but
`pisco build` cannot yet make an image that size, so the game is built from an installed copy. `tests/gfx/bioshock.sh` does all
of it and checks the start (`BIOSHOCK_DIR=<game folder> tests/run.sh bioshock`). By hand:

```sh
# a folder the module runs from: Build\Final as C:\title, ContentBaked beside it (the host keeps `..` inside the
# folder), and Microsoft's DLLs in WINDOWS\system32
mkdir -p stage/WINDOWS/system32
ln -s "<game folder>"/Build/Final/* stage/; ln -s "<game folder>/ContentBaked" stage/ContentBaked
cabextract -F D3DCompiler_43.dll -d stage/WINDOWS/system32 "<game folder>/__redist/DirectX/Jun2010_D3DCompiler_43_x86.cab"
# msvcr110.dll, msvcp110.dll, vcruntime140.dll, msvcp140.dll: out of the two vcredist_x86.exe (tests/gfx/bioshock.sh)

RECIPE=recipes/bioshock-remastered/recipe.toml SPLIT=32 JOBS=4 OPT="-O2 -mllvm -enable-gvn-memdep=false" \
  DLL_DIR=stage/WINDOWS/system32 tools/build-app.sh stage/BioshockHD.exe out/bioshock/wasm
SW_STRICT=1 SW_TRACE=1 SW_CLOCK=16667 node web/run-node.mjs out/bioshock/wasm/app.wasm stage/BioshockHD.exe -nointro
```

The build takes 365 s with four compilers at once, and the start 39 s to where it stops (an M1, Node 24;
with tracing of every call it is minutes).

In Chrome, from the same folder (`GPU=host`: the machine's own GPU, not SwiftShader; a session's shots go to
`out/bioshock/wasm/shots/`, which is not the repository's):

```sh
GPU=host SW_CLOCK=16667 SW_SESSION=<session.json> node tools/run-chrome.mjs out/bioshock/wasm/app.wasm stage/BioshockHD.exe -nointro
```

### Play it in Chrome

For a person, in their own Chrome, from the same two folders: the plain server on a port that stays the same, and
one address. Nothing of the game is copied: the stage is links, the module is 89 MiB.

```sh
node tools/serve.mjs 7480 web out/bioshock/wasm stage     # this machine only (127.0.0.1); Ctrl+C ends it
# http://127.0.0.1:7480/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/BioshockHD.exe&args=-nointro&embed=1
```

- `embed=1`: the picture fills the window. Without it the developer's page shows it small above its log.
- **Saves belong to the address**: the browser keeps them by the port and by the exe's path in the address. Another
  port, or `localhost` for `127.0.0.1`, starts without them.
- The first click on the picture gives the game the mouse and is not passed on; sound starts with the first key or
  click, the browser's rule; Esc gives the mouse back and the page sends the game an Escape, so its pause menu
  opens.
- The game draws 1280x720 and the page scales it. The page has no button for full screen; Chrome's own works.
- A tab is closed, the game is not ended, so `Running.ini` stays, and at the next start the game asks whether to
  put its options back. `MessageBox` shows nothing here and answers 1, neither yes nor no; the options stay.
- Each start shows about 35 s of black before the menu.

Tested in headless Chrome 159 with the flags Chrome has by itself (the runner's `--enable-unsafe-webgpu` and its
autoplay flag left out) and a new profile, the module built from main with #390, #391 and #392 in it, 22 minutes,
no WebGPU error:

- The main menu 34 s after the page is opened, 33 s of them before the Direct3D device.
- A new game by a scripted session to the lighthouse's hall, by hand to the lever, the ride, Welcome to Rapture and
  its autosave; the radio taken, then SAVE, New Save in the pause menu. The page closed.
- The address opened again: 9 kept files, CONTINUE in the main menu, LOAD GAME lists the save by hand above the
  autosave. The save by hand loaded: the same place, the radio gone; a walk of 142 s over the dock and through its
  hall. Closed and opened once more: CONTINUE loads the same save.
- The WebGPU features found are those the unsafe flag gives (among them `texture-formats-tier1`, which the game's
  signed-byte target is drawn into), so nothing is done without. In an earlier run of the same kind the page's
  audio context was `suspended` until one key was pressed, and `running` a second after.
- Not tested: a window on a screen.

The numbers are in [The lighthouse and Rapture](#the-lighthouse-and-rapture).

Chrome keeps no copy of what the page reads of the folders: `tools/serve.mjs` tells it to store nothing of a folder
it is given (#391). Its cache was 23 MiB after those 22 minutes, and the whole profile 230 MiB. Before, the cache
was 726 MiB after 6.5 minutes and 987 MiB after 19 minutes over two levels: copies Chrome could never use again,
since the server gave them no validator.

## Progress

How far the start gets in Node with `SW_STRICT=1`, after each fix. No C++ exception was thrown on the way to the
device.

| # | Fixed | Then the start stops at |
|---|---|---|
| 0 | (the first build) | the link: 327,691,632 bytes of memory needed at start, 64 MiB given |
| 1 | a module declares the initial memory its images need; the hosts give it | `msvcp140.dll`'s start: a call to address 0 from `_initterm_e` |
| 2 | the Universal C runtime's tables hold 4-byte entries in a 32-bit app (`_initterm_e`, `_initialize_onexit_table`, `_register_onexit_function`, `_execute_onexit_table`, and the pointers of `__p___argv`, `__p__environ`, `strtof`, `_wsplitpath_s`, `_wmakepath_s`) | `msvcp110.dll`'s start, which calls into a `msvcr110.dll` that has not started: a call through a pointer not yet decoded |
| 3 | a DLL is started after the DLLs it imports from, as Windows' loader does | the exe's own code: `SystemParametersInfoW` |
| 4 | `lstrlen`, `lstrcmp`, `SystemParametersInfoW`, `FindWindowEx`, `SHGetFolderPath`, the other functions of the first list below, and Galaxy | past Galaxy's sign-in, the main thread's name, the settings files, Havok's start: `CreateDIBitmap` (the splash picture) |
| 5 | `CreateDIBitmap`; dialogs answer that they are not made | past `Direct3DCreate9` and loading `dxgi.dll`: `InitCommonControls` |
| 6 | `COMCTL32` | `GetSysColor`, then `SetPropA`, `GlobalAddAtomW` (the log windows), then a call through the null `IDirectInput8W` |
| 7 | the system's colours, window properties, atoms, `CreateFontW`, DirectInput's Unicode interface, the wave device counts | past the two log windows, the "File Streaming" and "Flash Update" threads and FMOD's start: the game's own window is not made, its class was the 33rd to register and there was room for 32 (it registers 46) |
| 8 | 64 window classes; `GetFocus`, `SetActiveWindow`, `AttachThreadInput`, `SetKeyboardState` | `ImmAssociateContext` |
| 9 | `IMM32` | `D3D11CreateDevice`: the game's window is made (1030x800, a client area of 1024x768), AMD's and NVIDIA's libraries are looked for, and the device is asked for. Nothing answered for Direct3D 11 in a 32-bit app |
| 10 | Direct3D 11 and DXGI for 32-bit apps (the library `d3d11`) | **the memory is full.** The device is made (feature level 11_0), then a swap chain of 1920x1200 through `CreateSwapChainForHwnd`, and deferred contexts are asked for and refused. Then the game makes its pools of constant buffers. `HeapAlloc` refuses 2,067 bytes with the module's 4 GiB in use, `operator new` throws `std::bad_alloc`, and nothing catches it |

Past that stop, first with the rings of the buffers cut to 16 KiB by hand, a trial that was never in the code, and
since #373 with the code as it is ([the constant buffers](#the-constant-buffers)):

| # | Fixed | Then the start stops at |
|---|---|---|
| 11 | (the trial) | `SetMenu`: the window loses its menu when it goes full screen. Before it the game makes its render targets (1920x1200, its halves and quarters, squares of 1,024, 256 and 128) and sets the display mode |
| 12 | `SetMenu`, `GetMenu` (a window has no menu here) | `DSOUND.dll` ordinal 11, `DirectSoundCreate8`: the exe makes the device for Bink, then `SetCooperativeLevel` |
| 13 | `DirectSoundCreate8` (#366) | `OpenThread`: Bink opens its first film, makes a sound buffer of 106,496 bytes (44.1 kHz, 16 bits, stereo) and asks for a handle to its own thread |
| 14 | `OpenThread` | a call to address 0 at 0x10deabcf. The "Renderer" thread starts, pipeline states are made, and the exe compiles the Flash interface's vertex shader from source (`D3DCompile`, `vs_4_0`). The lifted compiler answers `E_OUTOFMEMORY` and the exe uses the blob it did not get. The runtime gave regions (`VirtualAlloc`) below 2 GiB only, to every 32-bit app |
| 15 | a large-address-aware exe (this one is) is given regions up to 4 GiB | **nothing: the game shows frames.** 74,517 frames presented in the 6 minutes 45 s the run was left on, each the same work: 383 buffer writes, Bink decoding on the game's thread, the picture's texture written, draws. What the picture is has not been seen: the run has the null GPU |

Two pixel shaders of those frames were not translated by the host then: `dcl_indexRange` (hashes
069c35f6948d6f69fb52cdb1a819c698 and 6f3c7c4038ba963e49396f47d98ee6df). The translator has had them since #369:
no shader of the menu or of the level's opening is left untranslated.

### The constant buffers

After the device the game makes 50,176 dynamic constant buffers (`D3D11_USAGE_DYNAMIC`, `D3D11_BIND_CONSTANT_BUFFER`):
7,168 each of 64, 320, 576, 832, 1,088, 1,344 and 1,600 bytes, 49 MB in all, and seven dynamic vertex buffers of
1 MiB. They are pools: 512 buffers of each size, fourteen times over. On Windows that costs the 49 MB.

The runtime keeps a ring of copies for a buffer the app writes again while the GPU still reads it: up to 1,024
copies, 1 MiB at most, in the module's memory (`rt/windows/d3d11.c`), and the back end makes a GPU buffer of the
same size with 64 KiB after it. So each of these buffers takes about 1 MiB. The module's 4 GiB are full after 3,685
of them; all of them would take 50 GiB, and as much again on the GPU.

Tried, not kept: with rings of 16 KiB the start goes on to its frames (the table above). Counted in that run, over
74,517 frames: the game writes 9,728 of the 50,176 constant buffers (as many as 19 of its 98 pools of 512), all of them within
its first 4,074 frames, and 15 other buffers. A frame has 383 buffer writes, 258 of them to constant buffers, so a
constant buffer is written once in 38 frames on average; the buffer written most is written 56 times a frame. With rings of
16 KiB the runtime waited for the GPU 12 times a frame, so small rings for every buffer are not the fix. A fix has
to make a buffer cost what it is used for: nothing until it is written, and copies as the writes ask for them. The
same holds for the back end's GPU buffers, 64 KiB longer than the ring each.

**That fix is in the code (#373)**: a constant buffer has no memory until it is first written or bound, then a slot
of its size in slabs shared by all ([ezengine.md](ezengine.md#what-direct3d-11s-constant-buffers-cost)). The game
runs from the code as it is. Two runs in Chrome on the M1's GPU, a new game up to the surface (2026-12-19), beside
a run with the trial:

| | The code as it is | The trial (rings of 16 KiB) |
|---|---|---|
| The module's memory at the main menu | 1,327 MiB | 2,077 MiB |
| in the level | 3,517 MiB of the 4,096 | 3,190 MiB |
| Constant buffers | 50,176 made, 12,288 given a slot: 20 MiB in 5 slabs | 16 KiB each |
| Waits for the GPU | none in 30,276 frames | 12 a frame (in Node) |
| Frames a second at the surface, 340 to 360 draws a frame | 92 to 114 | 60 to 70 |
| Sent to the GPU a frame at the surface | 0.96 MiB in about 120 writes | not counted |

**What is left is the other dynamic buffers.** Loading the level, the game makes 1,363 dynamic vertex and index
buffers, 81 MiB by their own sizes, 1,327 of them in one second. Each still gets copies up to 1 MiB: 1,197 MiB of
the module's memory after loading and 1,246 MiB at the surface, 15 times their size. The back end's GPU buffers go
from 19 of 48 MiB to 1,346 of 1,213 MiB in that second. That is why the module's memory more than doubles when a new
game starts, and why the level takes 330 MiB more than with the trial, whose 16 KiB a constant buffer were 784 MiB.
579 MiB of the module's 4 GiB were free in the first level.

**They take slots from the slabs too now (#381,
[ezengine.md](ezengine.md#what-direct3d-11s-dynamic-buffers-cost)).** A run in Chrome on the M1's GPU to the
surface: the module's memory is 1,488 MiB at the menu and 2,372 MiB in the level, where it was 3,517; the buffers
have 0.5 MiB of their own and 116 MiB in 29 slabs, for 51,539 buffers made; the back end has 2,029 GPU buffers of
118 MiB, where it had 3,368 of 1,266 MiB; and still no wait for the GPU.

## In Chrome

All of this is from a folder, in headless Chrome 159 on an Apple M1 (`GPU=host`: WebGPU on Metal) and on
SwiftShader. It was first seen with the buffers' rings cut to 16 KiB by hand; the code as it is gives the same
pictures since #373. Pictures are described, not kept.

What stopped it between "frames are presented" in Node and a picture, in order:

| # | Fixed | Then |
|---|---|---|
| 16 | (the first run in the page) | `D3DCompiler_43.dll` is not found: the page read no `c:/` name for an app run from a folder; Node reads them below the folder |
| 17 | the page reads `c:/` names below the folder | an exception in the first wait of a thread whose stack is above 2 GiB: the page's WASI functions took the address as a negative number |
| 18 | the page takes every address as unsigned | WebGPU refuses a texture: the game draws into one of signed bytes (`R8G8B8A8_SNORM`, the size of the screen), which WebGPU draws into only with `texture-formats-tier1` (the M1 has it, SwiftShader does not) |
| 19 | such a target is drawn into where the device can, else made of 16-bit floats | **the first picture: the main menu**, over a film of a lighthouse at night. Its eight entries and the version are filled rectangles |
| 20 | a texture of alpha only (`A8_UNORM`: the interface's text) reads as (0, 0, 0, alpha), not as red | the menu is drawn as it should be: NEW GAME, LOAD GAME, CREDITS, DIRECTOR'S COMMENTARY, MUSEUM, ADDITIONAL CONTENT, OPTIONS, EXIT, and "VERSION 1.0.122872" |
| 21 | (NEW GAME, on the host's clock) | the loading screen is drawn for 20 s, then no frame is presented, in Node as in Chrome: every thread waits and none works ([the task threads](#the-task-threads)) |
| 22 | the recipe says four processors (`cpu.processors`) | the first level starts and its opening plays |

The start took 200 s in the page, 39 s in Node. The page read a folder's file of more than 64 MiB with one request a
read, and the game reads its shader cache (88 MB) a few bytes at a time: 141,353 requests. Read by pieces of 1 MiB,
as an image's large files are, it is 1,066 requests and 41 s to the first frame.

Seen, on the M1's GPU and the same on SwiftShader:

- **Without `-nointro`**: 2K's logo, a film of a gramophone, the logos of 2K Australia and 2K Marin, "Powered by
  Unreal Technology", two pages of legal text, then the menu. All Bink films, drawn whole.
- **The menu** over its film. Down three times moves the highlight to DIRECTOR'S COMMENTARY. The mouse moves the
  game's own cursor (by 1.6 pixels for each pixel of motion, the game's doing), and a click on ADDITIONAL CONTENT
  opens the Challenge Rooms' page with its BACK and CONTINUE buttons, then the list of three rooms with a tool tip.
  Esc goes back, and Esc at the menu asks "Exit to Windows?" with YES and NO.
- **NEW GAME**: the brightness page (a picture, a slider, two buttons), "Select A Difficulty" with its four
  choices, then the loading screen: a green frame, pictures of the game that change, a quotation under each, for
  30 s.
- **The first level** (M1's GPU, the host's clock): a film of the plane's cabin, a hand with a cigarette; the title;
  then the game's own picture, the sea from under water with bubbles and a wreck going down; then the surface at
  night, where the game is the player's: black water with orange and white glints, orange smoke, and the hint
  "Press W, S, A and D to MOVE". The fire, the plane's tail and the lighthouse of that scene were not drawn then
  ([now they are](#in-the-level)). 86
  draws a frame in the film, 160 to 190 under water, 340 to 390 at the surface; 60 to 70 frames a second at the
  surface. No key was pressed there yet.
- **WebGPU refused three things in the level** ([below](#the-levels-draws)), 21,000 errors in 140 s, and the
  draws they belonged to were lost. It refuses none of them now.
- **Back at the menu.** In four of six runs in Chrome the game left the level about when the surface was reached: a
  loading screen, then its main menu, which answered the keys. The player had drowned:
  [the opening and long frames](#the-opening-and-long-frames). Four more runs, one without the draws' fixes below
  and three with them, left it the same way: the sea from below with the fire's orange light on its surface, a
  white picture for about a second, the loading screen, the menu.
- **New pipelines, a first run.** The game makes 1,388 pixel and 651 vertex shaders (about 430 and 120 different) on
  its loading screen; the 31 s after the plane's film meet most of the 389 pipelines of a run. With every draw waiting
  for its pipeline (`pipelines=wait`), the longest frame there was 2.3 to 2.8 s when no cache had compiled the
  shaders. The page now compiles the 430 pixel shaders ahead, two at a time, on the loading screen and during the
  film, at the loading screen's 24 to 25 frames a second. The numbers, and what a shipped record would do:
  [rendering.md](rendering.md#pipelines).
- **Where the page's thread goes** (a trace of 8 s over the loading screen and the menu that followed, 44 frames a
  second): busy 77 % of the time; 34 % of its samples are in `writeBuffer`, 11 % in `writeTexture` (the film), 12 %
  in the back end's own code. The GPU process's main thread is busy 19 % of the time.
- **The size.** At its first start the game takes the largest mode the DXGI output offers. That was 1920x1200,
  whatever the recipe's `display` said: its films, 1920x1080, had black bars above and below. The output now offers
  the modes that fit the recipe's display ([spec](spec/platforms/windows.md)), and the game makes its swap chain at
  1280x720: the films fill it.

Two pixel shaders of the menu's frames were not translated when these pictures were looked at (`dcl_indexRange`):
their draws were skipped. They are translated now (#369); the menu's picture was not compared again.

`fixtures/d3d11-formats` is a program of our own with the same four faults in it (`tests/run.sh d3d11formats`,
`d3d11formatsgfx`).

A fifth showed when a frame of the level was captured and drawn again (`SW_GPU_CAPTURE`): the page's back end read
a block-compressed texture's write as four times its bytes (its height in texels times a row of blocks). In a run
it only read past the record, and counted four times the bytes as sent in textures; in a replay, whose memory ends
where the GPU ring ends, it stopped the page. No number of this page comes from that counter. The fixture has such
a texture now, of two records, and its test draws a capture of it again.

### The level's draws

WebGPU refused three kinds of the level's draws. Each is now in `fixtures/d3d11-draws`, a program of our own,
with its neighbours (`tests/run.sh d3d11draws`, `d3d11drawsgfx`): what each pixel it reads back must be, and why,
is written in it.

- **Depth with a target bound and no pixel shader.** The game draws depth with no pixel shader and its scene's
  target (`R11G11B10_FLOAT`) still bound. WebGPU draws a pipeline only in a pass whose targets are the pipeline's,
  and the back end made one without a fragment stage, so with none. Such a pipeline now has an empty fragment
  stage with the pass's targets, each with a write mask of 0. A target that a pixel shader has no output for gets
  a write mask of 0 too (WebGPU refuses it otherwise): the translator lists a pixel shader's outputs.
- **Comparisons against a float texture.** The game's shadow map is a 1024x1024 `R32_FLOAT` target, compared
  against with `sample_c`; WebGPU compares only against a depth format. The back end binds a `depth32float` copy of
  it, made by a render pass from the texture, again when the texture was written since (drawn into, copied into or
  written from the CPU). The fixture compares against an `R16_UNORM` target and depth buffers' float views too.
- **Blending into `R32_FLOAT`.** WebGPU blends into 32-bit float targets only with the device's
  `float32-blendable`, which the page did not ask for; the pipeline (shaders d90daf48ab3c6d2935bd91263b01d32f and
  83657d8f0c7f546486aaef01e8f0c2d1) was not made and its draws were skipped. The page asks for it now (the M1 and
  SwiftShader have it). Without it such a target is written without blending, said once
  (`&without=float32-blendable` makes such a device).

The same session before and after (NEW GAME, no key, the M1's GPU, the host's clock: the films, the swim under
water, the menu again; 1.2 to 1.4 million draws a run):

| | before | after (three runs) |
|---|---|---|
| WebGPU errors | 7,045 | 0 |
| a pipeline without targets in a pass with one | 3,332 | 0 |
| an `R32Float` texture where a depth one is sampled | 5 | 0 |
| invalid command buffers and bind groups after them | 3,708 | 0 |
| pipelines not made (blending into `R32Float`) | 1 | 0 |
| draws skipped: no pipeline | 85 | 0 |

The surface was not reached in these runs (back at the menu, above). With the clock held it is
([in the level](#in-the-level)): the fire, the plane's tail, the lighthouse and the sky are drawn, and WebGPU
refuses nothing there.

One of four later runs skipped 3 draws for "no graphics pipeline state", in the frames in which the game leaves the
level. A run with a trial log showed the cause at the same moment: the game let go of a buffer on another thread,
and the runtime flushed the immediate context's words from that thread, in the middle of a draw being said on the
drawing thread (its pipeline state and tables went with the batch before). A resource's end now waits for the
context's next flush on its own thread. `fixtures/d3d11-draws` draws 2,000 times while another thread makes
buffers and lets go of them: before, 757 of its draws were skipped; the null back end (Node) now counts such a draw
as inconsistent. With main of 2026-12-19 (the constant buffers' slabs, four processors) and this, three runs of
the same session in one Chrome profile made 3.3 million draws each: no WebGPU error, no draw skipped. All three left
the level at the end of the swim (the machine busy with other builds: a load of 7 to 24).

### The task threads

The game has a task manager with four threads (`TaskManagerThread`), made the first time a task is handed over, and
only when Windows reports more than one processor (`GetSystemInfo`'s number, divided by a number from `cpuid`).
The code that hands a task over reads the manager's mode before the manager is made: the first time, it takes the
path for several processors whatever Windows said. On one processor the task is put in a queue no thread reads, and
the main thread waits for it without a time-out at the end of that tick. That is the stop at the end of the loading
screen: every thread waiting (a profile of each in Node), the main thread on an event that is made once and never
set.

The runtime told every app of one processor, which is what WASI's `sysconf` says. It now tells an app of the
processors its recipe names, `cpu.processors`, and of one when the recipe names none
([spec](spec/platforms/windows.md#the-processors)). This recipe says four. `fixtures/win32api` prints what the five
functions say, with a recipe that says nothing and with one that says four (`tests/run.sh win32api`).

### The opening and long frames

After the film in the plane the picture rises through the water for 31 s. In four of six runs in Chrome it then
reached the surface, dropped back under water, and 37 to 38 s after the film's end the game opened its entry level:
a loading screen, then the main menu. The game's script package has a death screen followed by `open entry`.
Players report the same of this release on Windows PCs, "the drowning glitch", and got past it with a lower
resolution. It is the game's fault, and it shows when frames are long.

What decides it was measured in Node, where nothing is drawn and a frame takes 4 to 7 ms. A local trial, not in the
code, made every present sleep after the film's end:

| Frames after the film | The game |
|---|---|
| 4 to 7 ms (no sleep), 4 runs | stays in the level; the surface's sounds start 31.1 s after the film |
| 43 ms for 30 s | stays |
| 59 ms for 30 s | stays |
| 80 ms for 30 s | leaves at 37.8 s |
| 143 ms for 30 s | leaves at 37.4 s |
| 275 ms for 28 s, 2 runs (one with W held) | leaves at 37.2 s |
| 4 frames of 255 ms | stays |
| 7 frames of 400 ms | leaves at 37.9 s |

The game counts no more than about 67 ms (1/15 s) of its own time for a frame: what a longer frame took beyond
that is lost to the player's rise, while the opening's camera and its end follow the real clock. A sound the game
starts 7.8 s after the film in a fast run starts 9.6 s after it at 80 ms a frame, 15.9 s at 143 ms and 26 s at
275 ms. 0.75 s lost is survived, 2.5 s is not. On a virtual clock (`SW_CLOCK`), where every frame is 16.7 ms
whatever it took, a run in Chrome reached the surface and stayed.

In Chrome the long frames are those in which pipelines are made: the level asks for 583 pipeline states in its
first 32 s, 326 of them in the first 10 s. The three runs that left by themselves had 1 to 39 frames a second for
6 to 20 s after the film; the run that stayed never fell under 49.

**The recipe now says `[quirks] longest_frame = 50`** ([spec](spec/platforms/windows.md#the-time-between-two-frames)):
between two frames no more than 50 ms pass on any clock the game reads, and the sound is mixed by the same clock.
A frame of 275 ms is then 50 ms for the camera as for the player, and the opening only takes longer. With it, in
Node:

| Frames after the film | The game |
|---|---|
| no sleep | stays; the surface's sounds start 31.2 s after the film |
| 80 ms for 30 s | stays; 41.1 s |
| 143 ms for 30 s | stays; 50.0 s |
| 275 ms for 30 s | stays; 55.8 s |

Each run was left on for two minutes or more after the film. The film itself keeps its length: with 143 ms a frame
for its first 25 s it took 68.0 s of the host's time, of which 15.5 s did not pass, so 52.5 s for the game, as in a
run that is not slowed. Its sound is mixed by the same clock. In a run that is not slowed 3.3 s do not pass up to
the film: frames of the loading screen and the change to the level.

In Chrome on the M1's GPU with the quirk, each run on a new profile (the page has no record of pipelines; macOS
keeps a Metal cache for the app across profiles, so these are not cold runs):

| Run | The game |
|---|---|
| the same trial: 3 to 5 frames a second for 28 s after the film | stays; the surface's sounds 57.5 s after the film; no entry level in the 107 s it was watched |
| the code as it is, 2 runs | stays, the hint to move on screen; the surface's sounds 32.5 s after the film in the run that logged them |

In those two runs no 3 s after the film had fewer than 89 frames a second: since the buffers' fixes the long frames
are far fewer than in the six runs above, which all had the trial's rings. A run in Chrome with the code as it is
and without the quirk was not made, so how often the game would still drown there is not known.

A page that stops: frozen for 15 s on the loading screen (Chrome's lifecycle state `frozen`, set through the
DevTools protocol; Chrome may put a tab left hidden into it), the page presented 14 frames and the mixer wrote
0.60 s of sound in those 15 s, and went on at 3.00 s every 3 s afterwards, 25 frames a second as before: the
game's time stood with its frames and did not jump. A tab that is only hidden was not tried: the back end does not
wait for the browser's frames, so it may well go on drawing there.

Not done: listening to what the sound does when the clock stands.

### Pipelines: waiting, or leaving draws out

A draw whose pipeline is not made yet can be waited for, or left out until the pipeline is there
(`[shaders] pipeline_wait`, [rendering.md](rendering.md#pipelines)). The recipe said 40 ms for a while, to keep
frames short enough for the player not to drown. With the clock held that reason is gone, so the two were looked
at again: two runs each in Chrome on the M1's GPU, a new profile each, a shot every second from the film in the
plane on (the shots themselves make a frame long once a second).

| | Waiting | 40 ms |
|---|---|---|
| Draws left out in the 36 s after the film | none | 742 and 475 |
| Frames over 50 ms in those 36 s; over 250 ms | 51 and 80; 1 and 3 | 77 and 63; none |
| Waits for pipelines in the whole run | 343 of 3.7 s in all and 354 of 6.3 s; the longest 190 and 205 ms | 265 of 3.3 s and 287 of 2.8 s; the longest 72 and 111 ms |
| The picture 9 to 19 s after the film | the cloud of the crash, chains of bubbles, in one run the luggage that sinks | the wreck's outline on plain green water: no cloud, few bubbles, no luggage |

With 40 ms the scene under water is poorer for about ten seconds in both runs, also in seconds in which the count of
draws left out does not move; why it stays so after the pipelines are made was not found. One way it could happen,
found by reading the back end: a draw left out added no samples to the occlusion query around it, so a query whose
draws were all left out answered 0, and a game that asks whether an object is seen that way hides it. The game does
ask, 14,000 to 42,000 times in the level's first half minute. A draw left out now counts as one sample; the picture
with 40 ms was not looked at again. Waiting costs frames of up to 0.2 s while the level's first pipelines are made, in
which the game's time stands and the sound stops; the picture is whole and the player rises as far as the camera.
**The recipe has no `pipeline_wait` now: the page waits.** In one of the waiting runs, rectangles darker than the rest
lay over the picture under water for 12 s; that is one of the scene's faults, not looked into.

### In the level

At the surface, a session's keys and mouse (run in Chrome on the M1's GPU, a shot every two seconds):

- W held for 12 s: the view moves over the water, and the hint changes from "Press W, S, A and D to MOVE" to "Use
  the MOUSE to LOOK around."
- The mouse moved right by 3,200 pixels in eight parts: the view turns, most in the first two.
- W again for 20 s, then D, A, S and the space bar: the picture changes with each.
- That run was before [the level's draws](#the-levels-draws) were fixed: the sky in one direction was a plain
  bright yellow and neither the wreck above water nor the lighthouse was seen.

The same session after those fixes (no WebGPU error in the run): fire on the water in several places with its
light on the waves, pieces of the wreck lit orange, the plane's tail standing out of the water, the lighthouse (a
dark tower with lit windows at its foot) to the right of the tail, and a night sky with clouds and the moon. The
lighthouse is about 1,200 pixels of the mouse to the right of the heading the player surfaces with. Two things
looked wrong, and are explained now: a flame in coarse blocks ([The textures' size](#the-textures-size)), which was
ours; and a picture almost all bright yellow or white where the player swims into the flames
([Inside the flames](#inside-the-flames)), in which no fault was found.

Sound, measured, not listened to (headless Chrome plays to no device):

- In Chrome on the host's clock the page's audio context is `running` and the mixer writes sound at the clock's
  rate. Its level over each 3 s, in dB of full scale (RMS): the main menu -32, the loading screen -31 to -57, the
  film in the plane -37 to -20, the level -19 to -24. No 3 s were silent. In the 27 s after the film 0.6 s were not
  mixed, the time the held clock stood.
- In Node on a virtual clock, where the mix can be written to a file (`SW_AUDIO_WAV`): -34 dB at the menu, -21 dB
  in the level, the highest sample at -4 dB, so nothing clips. Times in that file are not the game's: sleeps move a
  virtual clock at once.

What the page's main thread does at the surface, from a Chrome Performance trace of 8 s (342 to 362 draws a frame,
73 to 85 frames a second while traced, 92 to 114 without): it is busy 88 % of the time, about 11 ms a frame. Of the
thread's time: 35 % outside JavaScript (the browser's own code under WebGPU's calls), 19 % in the back end's
`drawWith`, 11 % in `stale` of `web/gpu/sent.js` (it walks a buffer's lists of pages at every reported write),
4 % in a WebAssembly module of the page's own, 3 % making bind groups, 2 % in `writeBuffer`, 0.4 % collecting garbage. The
GPU process's main thread is busy 27 %. A frame sends 0.92 to 0.96 MiB to the GPU in about 120 writes, all of it
dynamic buffers, no texture. The game's renderer thread waits 23 % of the time and spends 9 % in `GetData`, a
query's answer; the page's thread, with 12 % to spare, is the nearer limit.

With `-windowed` on the command line the game makes a swap chain of 1024x768 instead of 1920x1200 and its menu is
drawn in it, with black bars above and below as the game lays it out; the keys and the mouse work there too.

Memory and frames in the level are in [the constant buffers](#the-constant-buffers).

### The textures' size

The flames near the player were drawn as soft squares. The flame's texture was right, but small: 64x64 for a
flipbook of 4x4 pictures, so 16 texels for a flame that fills the screen. 485 of the level's 498 block-compressed
textures had a short side of 64. The game keeps each texture's larger mips in files of their own
(`BulkChunk0_<n>.blk`) and loads them on a thread, within a budget: the smaller of 1,500 MB and three quarters of
the adapter's `DedicatedVideoMemory` (`IDXGIAdapter::GetDesc`). That was 0 here, as on the console the same file
serves, so the budget was 0, and no texture was replaced by a larger one up to the surface. A desktop's adapter now
has 1 GiB of its own for a 32-bit program and 4 GiB for a 64-bit one
([spec](spec/base.md#the-video-memory-a-windows-program-sees)).

One run in Chrome with 1 GiB, up to the surface and 12 s of swimming, next to a captured frame from the same place
without it:

| | none | 1 GiB |
|---|---|---|
| textures replaced by a larger one | 0 | 24 |
| block-compressed textures with a short side over 64 | 6 | 30 |
| their memory on the GPU (all block-compressed ones) | 8 MiB | 43 MiB |
| all textures and buffers on the GPU | 284 MiB | 319 MiB |
| the module's memory | 2,388 MiB | 2,372 MiB |

The flames have their edges and tongues then. The larger mips came slowly all the same: 23 files opened in 200 s,
about one in 6 s in the level. That was [a signal that got lost](#the-file-readers-signal).

### The file reader's signal

The game reads its larger mips on a thread of its own (`0x10dad1e0`). When a file is read, the thread asks for the
texture and waits, with no time-out, for an auto-reset event. Once a frame the main thread makes the textures asked
for, and calls `SetEvent` and then at once `ResetEvent` on that event (`0x10bd0820`); nothing else ever sets it. On
Windows the thread that waits is released by `SetEvent`, and the `ResetEvent` changes nothing. Our thread was woken
and looked at the event after it had been cleared, so it waited for the next frame, and the next, until by chance it
was quicker. It holds its queue's critical section meanwhile, and the thread that chooses the textures waits for
that.

A signal now ends the waits it can before its call returns ([spec](spec/platforms/windows.md#waits)). Measured on the
same scene, NEW GAME up to the surface and standing there, 235 s in Chrome, one run each:

| | before | after |
|---|---|---|
| waits of the file reader that ended | 17 | 111 |
| in the level | one in 6.6 s | 1.1 a second |
| waited in all | 84.6 s | 0.9 s |
| the longest | 15.1 s | 0.04 s |

### The textures arrive

Played by a person in their own Chrome, the game's one fault was that its sharp textures came late. With the signal
mended the file reader waited for the page, not for the game. 156 of the 201 `BulkChunk` files are of 32 to 64 MiB,
and the page fetched a file of up to 64 MiB whole, for a texture of 0.7 MB. The server compressed each one first:
0.65 to 1.0 s to its first byte, for a transfer inside one machine. 106 textures, 171 MB, were 4.2 GB fetched.

Now a file above 1 MiB is read by pieces of 1 MiB as the app asks for them, neighbours in one request
([spec](spec/host.md)), and `tools/serve.mjs` sends a given folder's files as they are. Measured from the save in
Welcome to Rapture (CONTINUE, then standing still), in headless Chrome with a person's flags, the same module:

| | before | after |
|---|---|---|
| a texture's wait for its file, median / nine of ten under | 1,061 / 1,564 ms | 8 / 18 ms |
| textures read 5, 10, 20 s after the first | 6, 12, 22 | 130, 185, 358 |
| the 483 textures of the place (803 MB) all read | 114 of them in 115 s; 480 in 8.6 minutes, in the one run left that long, disturbed as said below | 28 to 30 s |
| the panels next to the player, in pictures at fixed times | soft at 10 s, sharp at 20 s | sharp at 5 s |
| a save by hand, from Enter to the file stored (two each) | 4.1 and 4.3 s | 1.6 and 1.6 s |
| the longest time without a frame round it | 3.6 s | 1.0 s |
| frames a second, 10 to 30 s after the first texture | 45 | 42 and 43 |
| a new game, from the last Enter to the opening's frames (one each) | 36 s | 30 s |
| CONTINUE to the first texture | 37.3 s | 37.1 to 37.6 s |
| kept by the threads that read files, all together, by the page's rules | 486 MiB | 146 MiB |
| the server's processor time in 200 s | 91 s | 7 s |

What is left of the 28 s is the game's: it asks for one texture at a time and waits for a frame between two, about
20 ms. The loading screens and the 30 s before the menu are hardly in the reads (1.5 s of CONTINUE's 37 s).

The game stops at its budget, 768 MiB (three quarters of the 1 GiB the adapter says): after those 483 it holds 762 MiB
of streamed textures, 889 MiB of all kinds. It makes room as the player moves: in a walk and a turn round the dock it
made 82 MB of textures and let go of 81.

**Seen on both pages and not explained:** two of these eleven runs came almost to a stop. With the new page one stood
still for about 15 s, 97 s after the level arrived; with the old page one fell to 7 frames a second from its first
minute in the level to its end, 10 minutes later, with gaps of up to 10 s. The reads are not it: they waited 0.3 s in
all in the first. Memory is tight: 40 s after the level arrived the tab owned 4.6 GB (the module's own memory is 2.3 of
it) and Chrome's GPU process 2.4 GB, of the Mac's 16, measured with nothing added to the page. The pages of these
eleven runs also carried a recorder of the reads, which held up to 1.5 GB more, the old page and the new one alike. The
Mac's memory was recorded in three of the runs. In the two good ones, with the new page, the system compressed 4 to 5
GB, hardly swapped, and stayed at its lowest pressure level; in the bad one, with the old page, it was at the next
level and swapped out up to 4,500 pages a second, from 30 s after the level's arrival, with 128 MiB of textures held.
In both bad runs the computer's screen had come on and gone off again by itself
within the minute before, which it did in none of the nine others; that is a coincidence in time, and its part was not
tested. There was other work on the computer. The same scene with the new page, twice more, once with 8 minutes of
standing (46 frames a second) before the walk (80 to 87): one gap over 0.25 s about 6 s after the first texture, as in
the other runs, and none after it.

### Calls by address

Most of the start, and of a load, is one thread that unpacks pictures. They are not the level's: they are inside the
menus' Flash files (`sharedlibrary.swf`, `pausePC.swf` and others), 86 pictures in the start (133 MB packed, 332 MB
unpacked) and 41 in the load (120 and 278 MB). `pausePC.swf` is packed as a whole too, and the game reads 125 MB of
that file of 32.5 MB, so it goes back to its beginning almost four times. The game hands its zlib one packed byte at a
time. Each byte is a call of `inflate`, a callback for the byte, four virtual calls in it (the position, the length,
the read, the position again) and two `memcpy`, through seven pointers in all.

Counted in a build made for it, the game's main thread:

| | the start, to the swap chain | the menu and the load | 35 s in the level |
|---|---|---|---|
| calls through a pointer | 876 million | 1,100 million | 320 million |
| to the same place as the last call from there | 98.9 % | 92 to 99.9 % | 97 % |
| to an import | 1.9 % | 0.3 to 3.5 % | 85 %, over half of them asking whether the GPU is done |
| of the others, not among the 1,024 targets found last | 0.016 % | 0.06 % at most | 2.0 % |

So a memory at each call would find no more than the one table, and the time was in the way there: `rt_call`, which
looked whether the target is an import, then `rt_dispatch`, with the table, the function's number and its pointer. Now
`rt_call` looks in the table first, and the table holds the function itself (`rt/rt.h`, `rt_call_found`). Two of the
seven calls go through an import slot to the lifted `msvcr110.dll`: the lifter now writes such a call as a call of that
function, for as long as the slot holds its address, as it did in 64-bit code (LF6).

The whole game built by both, the save in Welcome to Rapture, in headless Chrome, two runs each (an M1):

| | before | after |
|---|---|---|
| from the page's opening to the first frame | 30.0, 30.0 s | 25.2, 25.3 s |
| from the first frame through the menu to the arrival (13 s of it the menu's) | 51.1, 50.8 s | 45.1, 45.3 s |
| frames a second, 10 to 30 s after the arrival | 44.4, 44.4 | 44.1, 44.5 |
| the module | 93.55 MB | 93.91 MB |
| the build, four compilers at once | 231 s, 743 s of processor | 231 s, 750 s of processor |

Tried and left out, by the same two times: the table's entry as a number that fits in 32 bits (27.9 and 28.1 s, 48.1
and 48.1 s, without the named calls), and the look at the table written out at each of the 84,000 calls (24.6 and 24.7
s, 44.7 and 44.2 s, in the six files of 32 that hold that loop), which would make the module about 5.6 MB larger. What
is left of the start is the game's way of reading a byte; the frame rate in the level does not depend on these calls.
Stockfish, a 64-bit program with no DLL of its own: the module is 935 bytes larger (34.2 MB), the build took 441 s before and
443 after, and its benchmark is the same (549,800 and 550,300 nodes a second, the mean of eight runs each).

### A save by hand

SAVE in the pause menu, New Save, used to freeze the picture. Before it writes, the game asks the thread that chooses
the textures to stand still, and waits for its answer in a loop: the signal above, `Sleep(4)`, again (`0x10bd03e0`).
That thread waits for the critical section, and the file reader holds it until a signal reaches it. So the loop went
on until one did by chance.

Saved at the same spot, the bathysphere at the dock, in Chrome, on two builds that differ in the waits only:

| | before | after |
|---|---|---|
| saves by hand | 1 | 3 |
| the longest time without a frame | 68.1 s | 3.9 s |
| the file reader's longest wait for its signal | 56.5 s, about 10,000 signals | 0.12 s |

Before, the save was stored within 2 s of the end of that wait. After, each was stored about 5 s after the key. The
first of the three was made from the level's autosave, with the radio taken; a new run listed it (1.06 MB, under
`My Documents`) and loaded it: the same place, the hatch open, the radio gone, and the player walks. The file reader
kept the section for 5 s and more while it read one file after another, and a save waited for that. Since the files
are read by pieces a save is stored 1.6 s after the key ([above](#the-textures-arrive)).

### Inside the flames

Straight on from where the player surfaces, the picture is almost all yellow and white. It is still so with the
large textures, where the flames' shapes can be seen in it. A frame captured there, before the fix, was replayed
(`tools/run-chrome.mjs <capture folder>`) and its targets read between its draws, by a change to the page that is
not kept:

- No value is a NaN, an infinity or negative. The brightness is there before the bloom: the flames are sprites added
  to each other in a float target, the nearest at 8 times their texture's colour, and those the camera is in
  cover the screen. Two of the draws raise the target's mean red from 5.0 to 8.3.
- The shaders of the flames, the bloom and the tone mapping give what the reference interpreter gives
  (`tools/dxbc-wgsl/diffcheck.mjs`, three seeds), but after a NaN, an infinity or a value near the float's range.
- Such a frame has 226 draws, one looking 40 degrees to the side 869. Occlusion queries are not the reason: they
  hide 2 or 3 of 15 objects in the first (48 or 49 of about 142 in the second). The game takes an object as hidden
  when its count is 0 and waits for each answer, so the 0 or 1 that WebGPU gives is enough. The view is over open
  sea; that the game leaves the rest out itself was not followed in its code.

So it is taken as the game's own look. There was no picture from a Windows PC to compare with.

### The lighthouse and Rapture

One game was steered by hand from outside the page ([below](#steering-a-live-game)), in Chrome on the M1's GPU on
the host's clock: 25 minutes, 97,266 frames, no WebGPU error (2026-12-19, before #385 and #390).

- **The lighthouse.** Up its steps from the water and through its door, which shuts behind the player; the lights
  come on in the hall: the bust, the banner "No Gods or Kings. Only Man.". Through the doorway between the fluted
  pilasters, down one flight to a landing with a relief of two hands and a sun, then the flight that starts beside
  the relief, down to a landing at a rail over a domed room. Either of the two flights from there reaches the
  room's floor. Round the platform to the bathysphere's open hatch; inside, on the left, "Bathysphere Lever",
  "[E] Pull".
- **The ride.** The hatch shuts, the bathysphere goes down, the film "From the Desk of Ryan" plays on its screen
  and the city passes the window. Then the loading screen "WELCOME TO RAPTURE", "Game Saved.", and the scene at
  the dock seen from inside. The player's two bars appear, the hint "Pick up the RADIO" (E), Atlas speaks, and the
  player walks out.
- **The menus.** The main menu gains CONTINUE once there is a save. The pause menu (Esc): RESUME, SAVE, LOAD,
  OPTIONS, QUIT TO MAIN MENU, QUIT TO WINDOWS; SAVE is grey while a scene plays: at the dock until the radio is
  taken and Atlas has finished speaking, about 35 s later. In both the game draws its own
  cursor, which follows the mouse one to one; the entry under it lights up and a click presses it. The game takes
  the mouse as relative motion (`rt/windows-x86/user32.c` adds it to the cursor); the page sends nothing else, and
  only while it holds the pointer.

Frames a second in that run, the machine otherwise quiet:

| Where | Frames a second |
|---|---|
| the hall | 70 to 160 |
| the stairs and the domed room | 72 to 180 |
| at and in the bathysphere | 80 to 135 |
| the film | 97 to 122 |
| the city through the window | 50 to 114 |
| the dock, seen from the bathysphere (1,200 to 1,280 draws a frame) | 29 to 37 |
| at its windows | 70 to 86 |

The longest time without a frame was the level's load, under the loading screen. The module's memory, with the
heap below the exe used first (#385): 1,069 MiB at the main menu, 2,115 MiB in the lighthouse, 2,410 MiB in
Welcome to Rapture reached from it, and 2,317 MiB there when the level is loaded from the menu. Before #385 the
three were 1,488, 2,372 and 2,675 MiB.

Seen and not followed: a round lamp outside the bathysphere at the dock is a plain yellow-white disc; the dock is
very dark. In that run textures stayed soft for a while after a level's start, and a save by hand (SAVE, "New
Save") did not return: both were [the file reader's signal](#the-file-readers-signal), and the first also
[the page's reads](#the-textures-arrive).

With that mended (#390), the run of [Play it in Chrome](#play-it-in-chrome), with a person's flags:

| | |
|---|---|
| the flames at the surface | sharp from the first frame there (four pictures over 10 s) |
| the loading screen of a new game | 35 s |
| the loading screen of Welcome to Rapture, reached by the bathysphere | 24 s |
| the save by hand, loaded from the main menu | 44 s |
| a save by hand, from Enter to the file stored | 6 s, 4.3 s of them without a new frame |
| frames a second in the lighthouse, at the session's checkpoints | 46 to 86 |
| frames a second over the walk of 142 s at the dock | 72 on average (10,341 frames); 64 the median of windows of 3 s |
| the longest time without a frame in that walk | 0.54 s; 4 of over 0.25 s |
| the module's memory | 1,069 MiB at the menu, 2,115 in the lighthouse, 2,409 on arrival in Welcome to Rapture, 2,424 after the save, 2,315 with the save loaded in a new page |

### The frame rate at the dock

The dock of Welcome to Rapture, seen from the bathysphere, is the slowest place met: 1,310 draws a frame, 44 frames a
second on the M1 (2026-12-20). What a frame of 22.5 ms consisted of, measured over 20 s of standing there:

- The game's own work, 7.6 ms; then 15 ms of asking for an answer. The game draws with occlusion queries and asks for
  the answers with `GetData` in a loop.
- The page, 13 ms of encoding the frame's draws and 8.8 ms of waiting for the counts: about 2.5 ms until the
  GPU began, 6.0 while it drew, 0.7 until the page saw them. It read no further record in that time, so the page and the
  GPU took turns.
- The GPU was busy 6.1 ms of the 22.5.

Since then the page reads on while counts are on their way, and the ring says how far guest memory is written
([spec/host.md](spec/host.md#rings), `GPU_H_SETTLED`). Two runs of each with the same session, from a save at
the dock and from a new game in the lighthouse, headless Chrome on the M1's GPU, no WebGPU error:

| | before | after |
|---|---|---|
| the dock: frames a second | 44.0, 44.1 | 53.1, 52.8 |
| the dock: a frame, median | 21.8 ms | 19.1, 19.3 ms |
| the dock: the game waits for answers, a frame | 15.1, 15.0 ms | 11.0 ms |
| the dock: presents the GPU has not finished, at a present | 3.0 | 1.75 |
| the dock: from a present to its frame drawn, median | 48.6, 48.8 ms | 28.3, 28.4 ms |
| the water among the flames, 49 s: frames a second | 85.8, 86.2 | 122.7, 122.6 |
| from the water up the steps into the hall, 41 s: frames a second | 82.5, 82.9 | 118.5, 117.9 |
| the same: from a present to its frame drawn, median | 22.1 ms | 11.8 ms |
| standing in the hall close to a wall, 25 s: frames a second | 155.1, 155.3 | 236.9, 237.1 |

A module built before works with the page of after (44.0, 44.0 frames a second at the dock), and a module of after with
the page of before (44.2, 44.5): the gain needs the two.

The pictures are the same: six frames captured while the camera turns fast, drawn again by both pages
(`tools/gpu-replay.mjs --chrome`), have the same pixels, and the 610 counts written, 169 of them 0, are the same numbers.

Then two small steps in the page, each where a list's targets change (`between` in `web/gpu/backend.js`): the list so far
is sent once it has 200 draws more, so that the GPU begins while the page encodes the rest; and while counts are owed the
page's thread is let go each 2 ms, since a count that has come is written only when the thread is free. At the dock, two
runs each:

| | frames a second | from a present to its frame drawn: median | slowest 5 % |
|---|---|---|---|
| as above | 53.6, 52.8 | 27.8, 28.3 ms | 46.9, 47.5 ms |
| the thread let go | 54.6, 54.0 | 26.6, 26.8 ms | 45.2, 45.0 ms |
| parts of 150 draws | 54.4, 53.9 | 25.7, 25.7 ms | 39.2, 37.0 ms |
| parts of 300 draws | 55.3, 55.1 | 25.4, 25.5 ms | 48.7, 49.4 ms |
| both, parts of 150 | 57.5, 57.4 | 24.1, 26.5 ms | 45.1, 46.2 ms |
| **both, parts of 200** | **57.6, 57.9** | 26.8, 27.0 ms | 44.0, 44.9 ms |
| both, parts of 300 | 57.5, 57.1 | 26.1, 26.4 ms | 53.1, 52.1 ms |
| both, parts of 500 | 56.0, 55.7 | 26.7, 27.3 ms | 50.1, 49.7 ms |

It is the parts that can make some frames late to the screen, not the letting go, and their size decides it: 300 and 500
draws do, 150 and 200 do not. On the way from the water into the lighthouse's hall: 123.0 and 122.5 frames a second (118.5
and 117.9 without). A list of fewer than 200 draws is sent whole, and nothing is waited for: in the hall, 144 draws a
frame, 237.3 and 236.0 frames a second (236.9 and 237.1); `fixtures/d3d11-queries --frames 6000` with 10, 40 and 100
draws a frame, four runs each, 3,041, 2,957 and 2,789 (3,063, 2,980 and 2,779). What was left at the dock was the page's
encoding, about 13.6 ms a frame.

The pictures: six frames of a fast turn drawn again with and without have the same 602 counts, and five of the six the same
pixels every time. The first is not the same from one run to the next, without the parts either: in 1 of 12 runs 13 of its
2.8 million colour values were one step of 255 off, with the parts in 11 of 14 runs 1 to 3 of them. Why is not found.

Half of that encoding was bind groups: one for each draw, since each draw's constants are at a new place. Now the draw
gives the place and the group stays ([rendering.md](rendering.md#constants)): 646 groups in a run, where it was 1.78
million (counted with this page's first version).
At the dock, four runs of each in turn, the same module:

| | before | after |
|---|---|---|
| frames a second | 57.2, 56.5, 57.1, 56.5 | 77.8, 77.1, 76.9, 77.1 |
| a frame, the slowest 1 % | 50 to 55 ms | 22.3 to 23.3 ms |
| the page in the frame's lists | 17.5 to 18.1 ms | 11.3 to 11.5 ms |
| the game waits for answers, a frame | 9.2 to 9.4 ms | 4.7 to 4.8 ms |
| presents the GPU has not finished, at a present | 2.0 to 2.1 | 1.7 |
| from a present to its frame drawn: median | 26.7 to 27.8 ms | 16.9, 23.5, 17.0, 17.0 ms |
| the same, the slowest 5 % | 45.3 to 50.0 ms | 21.7, 29.4, 22.7, 22.4 ms |

That is 36 % more. (These rates stood here first as 48 to 49 and 69 to 70: the runs ended 2 to 3 s before the 20 s they
were counted over did. What is counted by the frame was right.) By a profile of the page's thread the encoding is
8.1 ms a frame now: 40 % the uploads, 21 % the bindings, 22 % the draws. The garbage is 335 MB a second where it was 384,
4.3 MB a frame for 6.6, and the page's heap holds about 250 MB where it held 750.

The rest of the garbage, by what makes it: a profile of 15 s at the dock with V8's inlining turned off (with it, a
function's garbage is counted under the one it is inlined into), 3,846 bytes a draw. The game sets its 7 vertex buffer
slots at each draw, in the captured frames 79 % of them to what they had, and the page made an object for each, found
its place twice and listed its range for the upload:

| bytes a draw | what |
|---|---|
| 336 | a slot's object, at each record that sets it |
| 429 | finding the slot's place in the buffers, twice a draw |
| 199 | its range listed for the upload |
| 123 | the slots a draw set, and what the pass has set |
| 373 | the bind groups' working out (not looked into) |
| 377 | sorting and sending the uploads |
| 248 | views of the list's words |
| 1,961 | many smaller ones |

Now a slot told what it has stays as it is, with its place, and the place is found once (`vertexSlot` in
`web/gpu/backend.js`); its range is still listed at each draw. Six frames of a fast turn drawn again make the same
51,250 calls of `useBuffer` and `setVertexBuffer` in the same order as before. At the dock, four runs each in turn: 77.1,
76.4, 77.0, 77.1 frames a second before, 79.4, 78.8, 79.4, 79.1 after (3 %), the slowest 1 % of frames 22.6 to 23.9 ms
before and 21.3 to 22.5 after.

Five minutes of walking about at the dock, 42,900 and 47,200 frames: the slabs of the constant and dynamic buffers are
164 MiB from the arrival to the end on both pages, so the program does not get further ahead of the page for it.

The captured frames drawn again by both pages, four runs each: the same 602 counts, five of six frames the same pixels, and
the first one of the same two pictures, in runs of both.

### Saves

The game writes below two of its user's folders, `Application Data\BioshockHD\Bioshock` and
`My Documents\BioshockHD\Bioshock`:

| File | Bytes | When |
|---|---|---|
| `Bioshock.ini`, `User.ini` (application data) | 25,587 and 96,992 | at the start, and when options change |
| `DoNotDelete.ini`, `Running.ini` (application data) | 0 | at the start; `Running.ini` is removed when the game ends |
| `Memory\CurrentGame\<level>.bsg` (application data) | 230,924 for the lighthouse | when a level is left |
| `SaveGames\<save>\mainsave.bsg`, `<level>.bsg`, `dlcontentinfo.pkg` (application data) | 699,661, one a level, 428 | while a save is made or loaded, then removed |
| `SaveGames\<save>.bsb` (my documents) | 1,033,769 for the autosave of the second level; 1,057,465 for a save by hand there | a save: the parts above packed into one file |
| `DeveloperFilms.txt` (my documents) | 243 | at the menu |

None of it survived a run until a Windows program's user folders were kept (#389,
[spec](spec/platforms/windows.md#what-is-kept)): the level's autosave was listed in the pause menu, and the main
menu of the next run had no save. With it, two runs in Chrome with one browser profile and one port: the first
stores 16 files and removes 4 again; the second starts with 7 files of 1.39 MB, its main menu has CONTINUE, LOAD
GAME lists "Welcome to Rapture (AutoSave)" with the date and time of the first run, and Enter loads it: the loading
screen, the arrival, the scene at the dock, the bars.

- **The date** in the list is the one written inside the save. In these runs it was
  UTC's. Since then a program's local time is the computer's ([spec](spec/platforms/windows.md#local-time)); the list
  has not been looked at again.
- **A kept file's time** is the time it was stored at (#392,
  [spec](spec/platforms/windows.md#what-is-kept)). Before, every kept file had one fixed time, in 2019. The game
  compares the time of its two settings files with that of `Default.ini` in its folder, and found them older at
  every start but the first: two message boxes, "BioShock Settings are out of date", which nobody sees here and
  which were answered 1. In three starts with the change there was none.
- **A save by hand** is a file of its own beside the autosave, named by its date (`12_20_2026_2_44_20.bsb`,
  1,065,550 bytes). LOAD GAME lists the newest first, and CONTINUE loads the newest.
- **Size.** A save holds one part for each level visited (231 KB for the lighthouse; `Default.ini` allows 2 MiB a
  level), so a late save is some MiB to tens of MiB. Every kept file used to be copied into the module's memory at
  the start: twenty late saves would have been 80 MiB or more of a 32-bit program's memory. A kept file is now
  read from the host as the game reads it, and copied only when the game writes into it
  ([spec](spec/platforms/windows.md#what-is-kept)). The game's start in Node with 200 MiB of kept files it never
  opens: 1,249 MiB of the module's memory before, 1,048 MiB after, as with none.

### Steering a live game

A scripted session (`SW_SESSION`) replays keys and mouse by the clock from NEW GAME; where the game's own timing
differs from run to run it drifts. The lighthouse's door was reached in three of five such runs. So one game was
kept open in headless Chrome and steered step by step, each step followed by a picture:

- `tools/run-chrome.mjs` starts Chrome with a DevTools port, which it prints with `STEER=1`. A second program sends
  `Input.dispatchKeyEvent` for keys; the page takes them as a person's.
- The page passes the mouse on only while it holds the pointer, and headless Chrome grants no pointer lock. The
  page's `document.pointerLockElement` is made to answer the canvas, and motion is sent as the page's own
  `mousemove` events with `movementX` and `movementY`. About 5,300 pixels are a full turn in this game.
- A picture is the frame the back end presents next (`swGpu.shot`), or a screenshot of the page.

That found the way in two sessions of 25 minutes. A save is the better start for a test since saves are kept.

### Past the first door

Played on 2026-12-21 in headless Chrome on the M1, steered as [above](#steering-a-live-game), with the module and
page of that day (main `222b5fa4`), from saves made by hand, in runs of 25 minutes: the debris broken with the
wrench, the first splicer killed and searched, a first aid kit used, the stairs, the lift, the Kashmir Restaurant
and the balcony of the theatre behind it, where a Little Sister is seen from above. The player died twice and came
back in a Vita-Chamber both times. The map opens and gives its hint.

| run | time | presents | draws | WebGPU errors, draws left out | longest gap between frames | gaps over 250 ms |
|---|---|---|---|---|---|---|
| to the first splicer | 1,478 s | 141,596 | 95 million | 0, 0 | 2.17 s | 16 |
| through Kashmir | 1,479 s | 192,008 | 76 million | 0, 0 | 1.66 s | 14 |

The long gaps are at loads and saves. Saves were made by hand on the way, about 1.1 MB each; each one that was loaded,
and one of the day before, loaded right, in the same run and in a browser started again.

Memory, sampled each 10 s: the tab between 1.2 and 3.2 GB, falling with each collection, with no growth over a run.
Chrome's GPU process had 1.0 to 2.2 GB in a run's first two to four minutes, while the game starts and a save loads,
and 190 to 770 MB after that (five runs).

The game's own vertical sync is off by default, and the page does not hold presents to the display: these places
ran at 90 to 230 presents a second. With it on, the runtime's 60 Hz grid held them at 61.

**The theatre, and the change to the second level.** On the lighting rig over the stage the steering first walked
straight into a hanging weight, three times, and the scene went no further: the weapon stays put away there and the
game does not save. It was not the frame rate (the same at 61 presents a second) and no thread waited on the host
(`tools/where.mjs`). The level's own package said why: the weights are plain meshes where the level puts them, and
the way across the rig turns left at the first one, between walls that are not drawn. It was the steering. A run
that reads the player's position from the module's memory and walks the level's own path crossed the rig, and went
on (one run of 2,052 s, the game's vertical sync on):

- the scene below plays: the splicer, the Big Daddy that kills it, the wrench back in the hand, saving allowed
  again; the revolver taken from the body, the padlock shot open;
- the Metro's hall: the alarm with its turrets and splicers, the gate to the Medical Pavilion open three minutes
  later as the level's script has it; the player died three times there and came back each time;
- the film with the gate shut behind, the door of the room where the game loads, and **the Medical Pavilion**: its
  loading screen, then its first room. From that door to the new level's first picture 20 to 22 s; the game
  autosaves on the way (2.1 MB), and shaders the page had not met are translated as they come (431 in the run).

| | the tab | Chrome's GPU process |
|---|---|---|
| before the change | 2.7 GB | 0.44 GB |
| while it loads | 3.6 GB at most, for one sample of 10 s | 0.47 to 0.62 GB |
| in the Medical Pavilion | 2.2 to 2.7 GB | 0.43 to 0.55 GB |

The module's own memory was 2,399 MiB before the change. The run: 117,001 presents, 64 million draws, no WebGPU
error, no draw left out; the longest gap between frames 2.9 s, at the load of the save it began from, 27 gaps over
250 ms (loads, saves, deaths). Four saves were made by hand, the last in the Medical Pavilion (2.1 MB; it holds
the first level's state too). Not done: these four loaded again, the autosave loaded, and anything past the
Medical Pavilion's first room.

## What it needs next

- **Played by a person** further: one person has played it in a window from the start to the lighthouse's hall and
  found it playable, the sharp textures slow to come (since made faster, [above](#the-textures-arrive)). Not yet
  judged by a person: the sound, full screen, a controller. Pipelines made before their draws, so that a first run has
  no frames of 0.2 s in which the sound stops ([above](#pipelines-waiting-or-leaving-draws-out)).
- **Beyond the Medical Pavilion's first room**: played from the start to there ([above](#past-the-first-door)),
  the change of level with it. Next: the second level played, its saves and the autosave loaded again, a level
  left and come back to.
- **A loading message**: the page is black for 25 s at the start. And the instructions should say to keep DevTools
  closed: with it open Chrome runs the module's code unoptimised, and the game is very slow.
- **The browser's memory in a level**: 4.6 GB in the tab and 2.4 GB in its GPU process, three times the module's own
  2.3 GB ([above](#the-textures-arrive)). Not worked on.
- **Kept files in the page**: the page still reads every kept file from OPFS at the start and holds it, outside
  the module's memory ([Saves](#saves)). Reading a file from OPFS when it is first asked for is not done.
- **CPU faults as exceptions.** Exceptions of 32-bit code work now (`tests/run.sh seh32`): the `fs:[0]` chain,
  `RaiseException`, `RtlUnwind`, C++ exceptions through the lifted `msvcr110.dll`, `__try`. None was thrown up to
  the level but those that name a thread. An access violation, a division by zero or an illegal instruction is not
  raised as an exception yet and stops the app; one of the game's `__except` blocks tests for an illegal
  instruction after a `cpuid` probe. It was not reached.
- **`pisco build` of the recipe**: an image of 22 GB. The recipe has not been built that way yet; its lift from
  the image's own files should be the one measured here, since the files are the same by sha256.
- Saves: made and loaded as far as the Kashmir Restaurant, made in the second level
  ([above](#past-the-first-door)); not yet loaded there, nor with a save of a Windows PC.

## Milestones

| # | Milestone | State |
|---|---|---|
| BS0 | the census: this page | done |
| BS1 | builds: the recipe, its code lifted and compiled | from an installed folder (`tests/run.sh bioshock`); the recipe's image not yet made by `pisco build` |
| BS2 | starts in Node, strict | as far as the Direct3D 11 device and swap chain; then the memory is full |
| BS3 | the first frame in Node (the null GPU), then in Chrome | frames in Node, and in Chrome the logos' films and the menu, drawn as they should be: first with the buffers' rings cut to 16 KiB by hand, and with the code as it is since #373 |
| BS4 | the menu, sound, a level | the menu answers the keyboard and the mouse; a new game loads its first level, plays its opening and shows the hint to move, with the fire, the plane's tail, the lighthouse and the sky drawn; the recipe holds the clock at 50 ms a frame, without which the game drowns its player after long frames. The first level played by hand to its end and the second begun; saves kept and loaded in a new run; playable in a person's Chrome from the folder. Sound not listened to |
