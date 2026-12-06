# ezEngine on the Windows x64 runtime, toward Skyrim (2026-12-06)

ezEngine is an open-source C++ game engine (MIT, [github.com/ezEngine/ezEngine](https://github.com/ezEngine/ezEngine))
with a binary release for 64-bit Windows: the engine, its sample games and their transformed assets. This page is
the plan for running that release, unmodified, on the Windows x64 runtime through Direct3D 11 on WebGPU. It is the
reference workload before Skyrim Special Edition: the same API (Direct3D 11), the same kind of program (a native
C++ engine of many DLLs, worker threads, precompiled shader bytecode), and every file public, so every check can run
in CI. This page starts as the census and the oracle (milestone EZ0), measured before any runtime code was written
for the engine. The release's files, Wine's logs and screenshots stay outside the repository (under
`out/oracle/ez-*`): this page holds names and counts only.

## Why ezEngine, and not OpenMW

OpenMW (the Morrowind engine) was measured first, on 2026-12-06, from its 0.51.0 Windows installer and the Example
Suite's game template. It needs OpenGL 2.1 with GLSL 1.20 shaders, SDL2's window and LuaJIT, none of which a
Direct3D 11 game uses. ezEngine needs what Skyrim needs:

| | ezEngine 26.9 (Asteroids) | OpenMW 0.51.0 (the template) |
|---|---|---|
| Graphics | Direct3D 11 (`-renderer DX11`; Vulkan by default) | OpenGL 2.1, GLSL 1.20 built-ins |
| Shaders | 234 precompiled DXBC (shader model 5.0) in the release's cache | 64 GLSL files, assembled into variants at run time |
| Lifted instructions | 5.7 million | about 18 million (two FFmpeg DLLs crash the lifter) |
| System functions asked for | 458, 301 of them in the x64 runtime | 881, 373 of them in the x64 runtime |
| Input | one zip, fetched by sha256 | an NSIS installer and a Git LFS checkout |
| Wine (the oracle) | draws on llvmpipe | not tried |

## The release

| | |
|---|---|
| Zip | `ezEngine.Release.26.9.0.zip`, 315,571,993 bytes, sha256 `688ac219155e410ce6ae5c8ed7b5e17f25eb583c58f3babae5ec3a0815529d09` (GitHub's digest of the asset; the download matched it); one top folder `ezEngine.Release.26.9.0` |
| Unpacked | 17,330 files, 714 MB: `Code/` (the sources, 123 MB), `Data/` (406 MB: `Base`, `Content`, `Plugins`, `Samples`, `Tools`), `Output/` (192 MB: `Bin/WinVs2026Dev64`, `Lib`, `ShaderCache`) |
| Binaries | `Output/Bin/WinVs2026Dev64`: 128 files, the Dev configuration (optimised, asserts on), MSVC 14.51 (linker), image bases `0x140000000` / `0x180000000` with relocations, no PDBs. Seven sample programs (`AsteroidsGame`, `ComputeShaderHistogram`, `MeshRenderSample`, `PacManGame`, `RTSGame`, `ShaderExplorer`, `TextureSample`), `ezPlayer.exe` (runs any exported project), the editor and its tools |
| Shader cache | `Output/ShaderCache/DX11_SM50`: 340 `.ezPermutation` files and 234 `.ezShaderStage` files, each one DXBC container (160 pixel, 56 vertex, 16 compute, 2 geometry shaders, all shader model 5.0); `VULKAN` beside it |
| C++ runtime | not in the zip: `msvcp140`, `msvcp140_1`, `msvcp140_2`, `vcruntime140`, `vcruntime140_1` come from the user's redistributable. Every function the release imports from them is in 14.44.35211's (checked against the DLLs of `vc_redist.x64.exe` 14.44.35211) |
| Licences | ezEngine's code MIT (`LICENSE.md`); Microsoft's `d3dcompiler_47.dll` and `dxcompiler.dll` under their redistribution terms; FMOD (`fmod.dll`, `fmodstudio.dll`, used by Testing Chambers) under FMOD's licence; the sample assets under the licences in `Data/Content/LICENSE.md` |

The release starts on Vulkan. `-renderer DX11` loads `ezRendererDX11.dll` (imports: `D3D11CreateDevice`,
`CreateDXGIFactory1`) and `ezShaderCompilerHLSL.dll` (imports `D3DCompile` from `D3DCOMPILER_47.dll`) instead.

### The samples

What each one loads under Wine with `-renderer DX11` (`+loaddll`), and the lifter's counts for those modules (each
module lifted on its own; `Lua.dll` not counted):

| Program | DLLs it loads | Plugins (`LoadLibrary`) | Lifted instructions | Not lifted |
|---|---|---|---|---|
| `MeshRenderSample.exe` | 15 | `ezRendererDX11`, `ezShaderCompilerHLSL` | 4.7 million | AVX2 masked moves |
| `AsteroidsGame.exe` | 20 | and `AsteroidsPlugin` (loaded as a copy it makes, `AsteroidsPlugin.loaded`), `ezInspectorPlugin`, `ezParticlePlugin` | 5.7 million | 411, mostly `vpmaskmovd` |
| `ezPlayer.exe` with Testing Chambers | 37 | and twelve more (Jolt physics, AngelScript, visual scripts, RmlUi, FMOD, Kraut trees, procedural generation, terrain, AI) | 11.1 million | 1,166 |

The instructions not lifted are AVX2 (`vpmaskmovd`, `vmaskmovps`, `vmovntdq`, `vphaddd`) behind CPU checks: the
virtual CPU reports no AVX, so the engine takes its SSE paths. Compiled, the lifted C of four DLLs measured gave 16
to 18 bytes of wasm and 0.3 to 0.45 ms of clang per instruction: MeshRenderSample's module would be about 80 MB and
take about 30 CPU-minutes to build. The lifter did not finish `d3dcompiler_47.dll` in four CPU-minutes; it is
`builtin` in the recipes (shaders come from the cache).

### What they import

`pisco census` of each program with its recipe (the plugins lifted with it, `[code] load`), against
`base/windows-x64:1`:

| Program | Imports | Answered by the base | Between the lifted images | Not implemented |
|---|---|---|---|---|
| `MeshRenderSample.exe` | 2,432 | 353 | 1,868 | 211 |
| `AsteroidsGame.exe` | 3,369 | 355 | 2,800 | 214 |

Asteroids' 214, by DLL: kernel32 64 (processes, pipes and job objects of its file server, I/O completion ports,
thread-pool timers and waits, locale functions, `ReadDirectoryChangesW`), ws2_32 35 (`enet`, the inspector's
connection), user32 29 (raw input, display configuration, `SetWindowLongPtrW`, the cursor, DPI), the UCRT's time
18, advapi32 18 (the registry, `CryptGenRandom`), xinput 2, `D3D11CreateDevice` 1. `CreateDXGIFactory1` is
answered already.

## The oracle

Wine 11.22 (the oracle's, `tools/oracle-wine/`) runs the release from its unpacked folder, Direct3D 11 through
Wine's `d3d11` (wined3d on OpenGL) on Mesa's llvmpipe, in Xvfb. Microsoft's `d3dcompiler_47.dll` from the zip is
used (`WINEDLLOVERRIDES=d3dcompiler_47=n`): Wine's own does not compile ezEngine's shaders (`E5005: Function
"EvaluateAttributeAtSample" is not defined`). The adapter is wined3d's default description, "NVIDIA GeForce GTX
470", feature level 11.1.

```sh
O=tools/oracle-wine/oracle.sh; export ORACLE_DISPLAY=:78 ORACLE_SCREEN=1280x800 ORACLE_SOUND=0
$O prefix ez
mkdir -p ~/oracle/ez && unzip -q ezEngine.Release.26.9.0.zip -d ~/oracle/ez
B='Z:\home\<you>\oracle\ez\ezEngine.Release.26.9.0\Output\Bin\WinVs2026Dev64'
WINEDLLOVERRIDES=d3dcompiler_47=n $O start ez "$B\AsteroidsGame.exe" -renderer DX11 && $O play ez recipes/ez-asteroids/sessions/start.json; $O stop ez
```

| Program | Under Wine on llvmpipe |
|---|---|
| `TextureSample.exe` | draws its grid of textures; compiles one shader at run time (with Microsoft's compiler) |
| `MeshRenderSample.exe` | draws; compiles nothing |
| `AsteroidsGame.exe` | draws the four ships and the rocks at 1280x720; compiles nothing |
| `ComputeShaderHistogram.exe` | starts on Direct3D 11; compiles nothing |
| `PacManGame.exe`, `RTSGame.exe` | start on Direct3D 11; compile nothing; pictures not looked at |
| `ezPlayer.exe` + Testing Chambers, `Main.ezScene` | draws the first corridor with its lights, shadows and the HUD after about a minute; compiles nothing; 32 threads, at most 1.15 GB resident |
| `ShaderExplorer.exe` | ends: Wine has no `ReadDirectoryChangesExW` |

Testing Chambers' peak of 1.15 GB means no sample crosses 4 GiB on its own: Memory64 is checked by its own line
below, not by ezEngine.

### Sessions

Each recipe has `sessions/start.json` (the program from its start, a screenshot, a few inputs, Esc). Under Wine
the first frames take a few seconds on llvmpipe, Testing Chambers' scene about a minute; the sessions wait that
long.

## The images

Three recipes take the zip by its sha256 and URL (fetched from GitHub when not given) and the user's C++ runtime:

| Recipe | Program | Files |
|---|---|---|
| `recipes/ez-mesh-render` | `MeshRenderSample.exe -renderer DX11` | 1,198 |
| `recipes/ez-asteroids` | `AsteroidsGame.exe -renderer DX11` | 1,296 |
| `recipes/ez-testing-chambers` | `ezPlayer.exe -renderer DX11 -project ... -scene Scenes/Main.ezScene` | 4,370 |

A zip step takes only `files` now: the DLLs the program loads, the Direct3D 11 shader cache and the data folders
it mounts, each where the release has it (ezEngine finds its data from the exe's folder). Without it, `pisco` would
lift the editor's DLLs and Qt beside the exe. A recipe's `[code] load` now reaches `pisco census` too, so the
plugins' imports are counted.

```sh
pisco build recipes/ez-mesh-render --input redist=<folder>   # the zip is fetched from GitHub by its sha256
```

## The plan

Five lines of pull requests, each off `main`, each with its own gate. Only the EZ line is a stack.

| Line | Milestone | What it adds | Passes when | Needs |
|---|---|---|---|---|
| **EZ** | EZ0 | this page; the zip step's `files`; three recipes, listings and sessions; the oracle | the images' files build; Wine's sessions recorded | |
| | EZ1 | MeshRenderSample lifted and started in Node, strict, up to `D3D11CreateDevice`: the missing kernel32, UCRT, user32 and advapi32 functions it reaches; plugins loaded on demand, a plugin loaded from a copy of itself (`.loaded`) | its calls up to there are Wine's | |
| | EZ2 | its first frame | Chrome's picture against Wine's | EZ1, DX1, SH0 |
| | EZ3 | Asteroids played: raw input, XInput, the plugin's copy | `start.json` the same on every run; its pictures Wine's | EZ2 |
| | EZ4 | Testing Chambers in Node: Jolt, AngelScript, RmlUi, FMOD's DLLs on the runtime | it reaches its main loop, strict | EZ3 |
| | EZ5 | its pixels: particles, decals, shadows, post-processing | its shots within a few levels of 255 of Wine's | DX2 |
| | EZ6, EZ7 | sound (FMOD on WASAPI); played by hand | Wine's recording; frames a second on a real GPU | AU0 |
| **DX** | DX0 | small Direct3D 11 programs of our own (mingw, `fixtures/d3d11/`): a triangle, a textured cube with depth, render to texture with blending, a compute shader | Wine's pictures and numbers recorded | |
| | DX1 | Direct3D 11's device and immediate context on the GPU ring, as D3D12's records (shaders by digest, bindings by register); DXGI's swap chain for it | the first three fixtures equal Wine's in Chrome | SH0 |
| | DX2 | compute, UAVs, structured buffers, texture arrays and cubes, multisampling, queries, deferred contexts if a sample asks | the compute fixture's numbers; MeshRenderSample's and Asteroids' calls all answered | |
| **SH** | SH0 | DXBC (shader model 4 and 5) to WGSL in `tools/shader-prep.mjs`, on the contract below | all 234 cached shaders validate in naga; DX0's shaders translated | |
| | SH1 | shaders found in an app's files at build time (the release's cache), and those compiled at run time kept by `[warmup]` | the images carry their shaders; TextureSample's one compiled shader | |
| **MEM** | MEM0 | `fixtures/memory64`: a mingw x86-64 program that writes and verifies 3.9, 4, 4.1, 5, 8 and 12 GiB, patterns across the 4 GiB line, SIMD and atomics above it, several threads | Wine's output, and ours in Node built as wasm64 | |
| | MEM1 | the same in headless Chrome | 8 GiB verified | |
| | MEM2 | `VirtualAlloc`'s reserve, commit and decommit, `VirtualFree`, `VirtualQuery` | the fixture's sparse cases | |
| | MEM3 | a high-heap mode: the guest's heap placed above 4 GiB in a wasm64 build | Doom's and then Asteroids' sessions unchanged | |
| **AU** | AU0 | WASAPI's shared mode on `rt/mixer.c` | a tone fixture against Wine's recording | |
| **LF** | LF0 | the lifter: the FMA crash OpenMW's FFmpeg found (`avx.rs`), `d3dcompiler_47.dll`'s time, `vpmaskmovd` and the other AVX2 moves | the three crash cases lift; ezEngine's modules lift with no new traps | |

Later, not planned in detail yet: Monster Attack (a separate repository with a 51 MB release zip, MIT), PacMan
and RTS, the samples' shaders compiled at run time (Microsoft's `d3dcompiler_47.dll` lifted), and Skyrim Special
Edition from the user's own copy: `tools/census.sh` on its exe answers its imports, size and shaders in minutes.
Steam's executable is encrypted by its DRM wrapper as far as we know; the GOG build is the one to lift.

### What the attached roadmap said, and what changed

The roadmap that led here (ezEngine as the reference engine, then Skyrim) is kept, with these changes after
measuring: the release zip is the input, so ezEngine is not built from source (rule 2: a recipe names the user's
file by sha256); the oracle is Wine, not Windows tools; Microsoft's DirectX SDK samples are replaced by our own
fixtures (they would need MSVC); a "Compatibility Lab" project is postponed (it needs the editor and MSVC); no
ezEngine sample crosses 4 GiB, so Memory64 is proved by a fixture and by the high-heap mode instead.

### The shader contract (DX and SH)

The two lines meet where a shader's bytecode becomes WGSL. As for DXIL today (`tools/dxil-wgsl/dxil2spv.cpp`):

- A shader is named by its container's own 16-byte digest (bytes 4 to 20 of the `DXBC` container), in hex.
- `tools/shader-prep.mjs` writes `<digest>.wgsl` and `<digest>.json` into the image's `shaders/` folder; the GPU back
  end (`web/gpu/backend.js`) looks a shader up there by digest.
- The WGSL has one entry point, `main`.
- Bindings by register: constant buffer `b<r>` to `@group(0) @binding(r)`, shader resource `t<r>` to group 1,
  sampler `s<r>` to group 2, unordered access `u<r>` to group 3 (shader model 5.0 has no spaces; a space `s` adds
  `100 s`, as for DXIL).
- The JSON has the same fields as dxil2spv's: each resource's `kind`, `space`, `register`, `count`,
  `resourceKind`, `group`, `binding`; each vertex input's `semantic`, `index`, `location`.
- A pixel shader's inputs and a vertex shader's outputs are linked by location, from the signatures' registers.

## Working in parallel

The lines touch different files: DX `rt/gdk/d3d11*.c` and `web/gpu/`, SH `tools/`, MEM `fixtures/memory64` and
the hosts' memory set-up, AU `rt/gdk/`'s audio, LF `crates/lifter`. They meet in `rt/kernel32.c` (EZ1 and MEM2),
the base's `provides` list and the docs each pull request edits. The machine this was planned on has 4 cores and 8
GB, so only one large lift and compile runs at a time; the fixtures are small.

## Starting MeshRenderSample (EZ1)

The image: 4.7 million instructions lifted from the exe and its 17 DLLs (msvcp140 and vcruntime with them), 200 MB
of C in 8 files, a module of 76.8 MB as wasm32. Compiling it takes about 30 CPU-minutes, each file about 8 minutes
and 2.5 GB of clang's memory: on this 8 GB machine two at once beside other work is the limit, and once clang was
killed. A build that stops now leaves what it compiled for the next one ([images.md](images.md)).

Run in Node, strict, on the virtual clock, it stops at each function the runtime does not answer. What it needed,
in the order it asked:

- **Before it ran**, from the census (211 functions): the 64-bit runtime had little of a desktop. Now:
  - winsock and winmm, moved from the 32-bit runtime to `rt/windows/`, which both Windows runtimes link, with
    WSADATA, HOSTENT, fd_set and `INVALID_SOCKET` at a 64-bit app's widths; `accept`, `listen`,
    `getaddrinfo` (no name resolves), `WSAPoll`, `WSASendTo`, `WSARecvFrom`, `inet_pton` and `inet_ntop`
    (Tracy's and enet's);
  - the locale's functions (`rt/windows/locale.c`, also from the 32-bit runtime), with `CompareStringEx`,
    `LCMapStringEx`, `EnumSystemLocalesW`, `GetDateFormatW`, `GetTimeFormatW`;
  - `rt/windows-x64/desktop.c`: one monitor (`EnumDisplayMonitors`, `GetMonitorInfoW`, `EnumDisplayDevicesW`,
    `EnumDisplaySettingsW`), the system's metrics and settings, the cursor, raw input, `GlobalMemoryStatusEx`,
    the user's name and folders (`SHGetKnownFolderPath`), event tracing (providers register, sessions are
    refused), and the features this machine lacks (other processes, pipes, completion ports, folder change
    notifications, file mappings, links, the thread pool's timers) answered as Windows answers when they are not
    there, so the caller's fallback runs;
  - the window keeps what `SetWindowLongPtrW` puts in it (ezWindow's `this`), its place, and `SetWindowPos`;
  - the CRT: `qsort` and `bsearch` with the app's comparison, the time functions (`_time64`, `_localtime64_s`,
    `_mktime64`...), `_stat64`, `fgets`, `strncpy_s` and others;
  - LoadLibrary of a plugin's copy (`ezRendererDX11.loaded`) finds the lifted DLL;
  - the exe's path: an image's Windows app is told where its exe is (`SW_EXE`, `run.exe`), so `GetModuleFileName`
    answers `C:\ezEngine\Output\Bin\WinVs2026Dev64\MeshRenderSample.exe` and ezEngine finds `Data` from it; that
    folder and `C:\title` are one.
- **Tracy**, linked into the Dev build, refuses a CPU without an invariant time stamp counter: the virtual CPU
  now says it has one (CPUID 0x80000007), which it does (a steady 3 GHz count).
- **WinMain's** narrow command line.
- **The low 4 GiB.** Then ezFoundation prints `Reserved 3757.398 MB (18 vallocs, 282 heap allocs) of
  low-memory.` and fails: a Dev build reserves all the address space below 4 GiB at start, and the heap's
  blocks there, so that everything it allocates afterwards lies above it (a check for pointers cut to 32 bits).
  In wasm32 there is nothing above it. The recipe asks for wasm64 (MEM3's `[hints.pisco] width`); then the
  reservation ends at the first block above 4 GiB, as on Windows.

## Progress

- **EZ0** (census, recipes and oracle): a zip step's `files`; `pisco census` lifts a recipe's `[code] load`; three
  recipes with listings and sessions; the oracle runs the release on Direct3D 11; this page.
