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
| Lifted instructions | 5.7 million | about 18 million, and 6.5 million more in two FFmpeg DLLs that crashed the lifter before LF0 |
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

The instructions not lifted were AVX2 (`vpmaskmovd`, `vmaskmovps`, `vmovntdq`, `vphaddd`) behind CPU checks: the
virtual CPU reports no AVX, so the engine takes its SSE paths. LF0 lifts them: of the 992 AVX traps in ezEngine's
modules 3 are left (AVX-512 in `RmlCore.dll`), besides FMOD's AVX-512 code on `zmm` registers. Compiled, the lifted C of four DLLs measured gave 16
to 18 bytes of wasm and 0.3 to 0.45 ms of clang per instruction: MeshRenderSample's module would be about 80 MB and
take about 30 CPU-minutes to build. The lifter did not finish `d3dcompiler_47.dll` in four CPU-minutes (a bug: a
switch's bound taken from another value's compare); since LF0 it lifts in 13 seconds, 2.3 million instructions. Since
EZ2 the three recipes lift it with the app, for the shaders a sample compiles at run time.

The lifter recovers every MSVC switch in the 18 modules MeshRenderSample loads and in `d3dcompiler_47.dll` (LF1,
LF2): `tools/check-tables.py` finds 0 wrong and 0 missing cases in them. None of the `jmp reg` left (64 in the 18
modules, 5 in `d3dcompiler_47.dll`; `LIFTER_LIST_JMP=1` lists them) is a switch. [how-it-works.md](how-it-works.md)
says how; the measurements are [folded](folded.md#ezengine-lf1-lf2-switches).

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

### Sound

A sample's `RuntimeConfigs/Plugins.ddl` names its sound plugin. Testing Chambers and RTS load `ezFmodPlugin`
(`fmod.dll` and `fmodstudio.dll`, FMOD 2); PacMan loads `ezMiniAudioPlugin` (`MiniAudio.dll`); MeshRenderSample and
Asteroids load neither. Both end in WASAPI:

- `fmod.dll` imports `CoCreateInstance` from ole32 and nothing of sound. Its outputs, by the source files named in
  it, are WASAPI (Windows' default), ASIO, WinSonic, no sound and a WAV writer. Its messages name
  `IMMDeviceEnumerator`, the device's property store and its format (`PKEY_AudioEngine_DeviceFormat`).
- `MiniAudio.dll` imports only kernel32 and the C runtime. It loads ole32 itself and tries WASAPI first, then
  DirectSound, then WinMM.

No sample uses XAudio2. AU0 adds WASAPI's shared mode (`rt/windows-x64/wasapi.c`); FMOD's own calls are EZ6's.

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
python3 tools/oracle-wine/zip-times.py ezEngine.Release.26.9.0.zip ~/oracle/ez   # the files' NTFS times, or the engine compiles its shaders again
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
| `ezPlayer.exe` + Testing Chambers, `Main.ezScene` | draws the first corridor with its lights, shadows and the HUD after about a minute, then a frame every few minutes ([below](#wines-testing-chambers-ez5-ez6-the-oracle)); compiles nothing; 32 threads, at most 1.15 GB resident |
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
| | EZ1 | MeshRenderSample lifted and started in Node, strict, up to `D3D11CreateDevice`: the missing kernel32, UCRT, user32 and advapi32 functions it reaches; plugins loaded on demand, a plugin loaded from a copy of itself (`.loaded`) | its calls up to there are Wine's (done: [below](#toward-the-first-frame-ez2)) | |
| | EZ2 | its first frame | Chrome's picture against Wine's (done: [below](#toward-the-first-frame-ez2)) | EZ1, DX1, SH0 |
| | EZ3 | Asteroids played: raw input, XInput, the plugin's copy | `start.json` the same on every run; its pictures Wine's | EZ2 |
| | EZ4 | Testing Chambers in Node: Jolt, AngelScript, RmlUi, FMOD's DLLs on the runtime | it reaches its main loop, strict | EZ3 |
| | EZ5 | its pixels: particles, decals, shadows, post-processing | its shots within a few levels of 255 of Wine's | DX2 |
| | EZ6, EZ7 | sound (FMOD on WASAPI); played by hand | Wine's recording; frames a second on a real GPU | AU0 |
| **DX** | DX0 | small Direct3D 11 programs of our own (mingw, `fixtures/d3d11/`): a triangle, a textured cube with depth, render to texture with blending, a compute shader | Wine's pictures and numbers recorded | |
| | DX1 | Direct3D 11's device and immediate context on the GPU ring, as D3D12's records (shaders by digest, bindings by register); DXGI's swap chain for it | the first three fixtures equal Wine's in Chrome | SH0 |
| | DX2 | compute, UAVs, structured buffers, texture arrays and cubes, multisampling, queries, deferred contexts if a sample asks | the compute fixture's numbers; MeshRenderSample's and Asteroids' calls all answered | |
| | DX4 | indirect draws and dispatches with their arguments on the GPU; every `ID3D11*` method ezEngine's renderer calls answered or refused on purpose; the null back end's check of texture writes by the format's blocks | `fixtures/d3d11/indirect` Wine's picture and numbers in Chrome (done: [below](#indirect-draws-and-the-renderers-calls-dx4)) | DX2 |
| | DX5 | the same Direct3D 11 and DXGI for a 32-bit program (`base/windows-x86`'s library `d3d11`), from one source; the display as a DXGI output, full screen | `fixtures/d3d11-many` built for both widths: the same lines, the same GPU trace, the same shot in Chrome (done: [below](#direct3d-11-for-a-32-bit-program-dx5)) | |
| **SH** | SH0 | DXBC (shader model 4 and 5) to WGSL in `tools/shader-prep.mjs`, on the contract below | all 234 cached shaders validate in naga; DX0's shaders translated | |
| | SH1 | shaders found in an app's files at build time (the release's cache), and those compiled at run time kept by `[warmup]` | the images carry their shaders; TextureSample's one compiled shader | |
| **MEM** | MEM0 | `fixtures/memory64`: a mingw x86-64 program that writes and verifies 3.9, 4, 4.1, 5, 8 and 12 GiB, patterns across the 4 GiB line, SIMD and atomics above it, several threads | Wine's output, and ours in Node built as wasm64 (done: [memory.md](memory.md#memory-past-4-gib-mem0-2026-12-06)) | |
| | MEM1 | the same in headless Chrome | 8 GiB verified (done: [memory.md](memory.md#in-chrome-mem1-2026-12-06)) | |
| | MEM2 | `VirtualAlloc`'s reserve, commit and decommit, `VirtualFree`, `VirtualQuery` | the fixture's sparse cases (done: [memory.md](memory.md#reserve-commit-decommit-mem2-2026-12-06)) | |
| | MEM3 | a high-heap mode: the guest's heap placed above 4 GiB in a wasm64 build | Doom's and then Asteroids' sessions unchanged (done for the test apps and the fixture's image: [memory.md](memory.md#wasm64-images-and-the-high-heap-mem3-2026-12-06); Doom not, below) | |
| **AU** | AU0 | WASAPI's shared mode on `rt/mixer.c` | a tone fixture against Wine's recording | |
| **LF** | LF0 | the lifter: the FMA crash OpenMW's FFmpeg found (`avx.rs`), `d3dcompiler_47.dll`'s time, `vpmaskmovd` and the other AVX2 moves | the three crash cases lift; ezEngine's modules lift with no new traps | |
| | LF1 | the lifter: MSVC's switches (index tables of bytes or words, the image base as the address's index, functions in chunks, a compare on a path decoded late); `LIFTER_LIST_JMP` | `fixtures/switch` in Node; every switch in MeshRenderSample's modules recovered (done: [above](#the-samples)) | |
| | LF2 | the lifter: a switch in a cold chunk chained to its function (d3dcompiler_47), a bound through copies and constants on the one path to the jump; no cases shared through the image base; `tools/check-tables.py` | `fixtures/switch` in Node; every switch in `d3dcompiler_47.dll` recovered (done: [above](#the-samples)) | |
| | LF3 | the lifter: a switch whose sum lands in the base register (`add r9,rax; jmp r9`, the C runtime's `memset` in FMOD's DLLs) | `fixtures/switch`; no switch left among the 914 `jmp reg` of Testing Chambers' 41 modules (done: [below](#fmods-memset-lf3)) | |
| | LF4 | the lifter: the flags a jump leaves for a chunk entered from another lifted function (`cmp; jne chunk` ... `chunk: jbe`, ezFoundation's `ReplaceSubString`) | `fixtures/switch`'s three flag checks in Node; in the 41 modules only the entries that read them and the jumps there change (done: [below](#flags-into-a-chunk-lf4)) | |
| | LF5 | the lifter: a function MSVC split into chunks (an exception-table entry and the ones chained to it) lifted as one, so a loop across its chunks does not grow the host's stack (ezCore's bounding box, Testing Chambers in Chrome) | `fixtures/switch`'s `lp1`, a million turns, in Node; in the 41 modules the same switches and `jmp reg`, 0 wrong cases (done: [below](#a-loop-across-chunks-lf5)) | |
| | LF6 | the lifter: a call or a thunk's jump through an import slot bound to another image lifted with it names the function (64-bit code; 32-bit code since 2026-12-20, [bioshock.md](bioshock.md#calls-by-address)) | `fixtures/dll`'s import and thunk; Testing Chambers' `rt_call` from 53 % of its thread to 4.5 % | LF5 |

Later, not planned in detail yet: Monster Attack (a separate repository with a 51 MB release zip, MIT), PacMan
and RTS, and Skyrim Special Edition from the user's own copy: `tools/census.sh` on its exe answers its imports, size
and shaders in minutes. Steam's executable is encrypted by its DRM wrapper as far as we know; the GOG build is the one to lift.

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
  end (`web/gpu/backend.js`) looks a shader up there by digest. A DXBC shader that is not there (one the app compiled
  at run time) the back end translates itself, from the bytes in the pipeline state (SH2).
- The WGSL has one entry point, `main`.
- Bindings by register: constant buffer `b<r>` to `@group(0) @binding(r)`, shader resource `t<r>` to group 1,
  sampler `s<r>` to group 2, unordered access `u<r>` to group 3 (shader model 5.0 has no spaces; a space `s` adds
  `100 s`, as for DXIL).
- The JSON has the same fields as dxil2spv's: each resource's `kind`, `space`, `register`, `count`,
  `resourceKind`, `group`, `binding`; each vertex input's `semantic`, `index`, `location`.
- A pixel shader's inputs and a vertex shader's outputs are linked by location, from the signatures' registers.

## The Direct3D 11 fixtures (DX0)

Four small programs of our own (`fixtures/d3d11`, C built by llvm-mingw) say what Direct3D 11 does before
ezEngine does: each makes a 320 x 240 window, presents ten frames (`--frames N`) and ends. With `--save` it reads
its last frame back through a staging texture and writes it as `<name>.png`, and prints its checksum and five
pixels.

| Program | What it uses |
|---|---|
| `triangle` | `D3D11CreateDeviceAndSwapChain`, an immutable vertex buffer, an input layout, a vertex and a pixel shader |
| `cube` | `D3D11CreateDevice`, then `CreateDXGIFactory1`'s `CreateSwapChain` (as ezEngine); 24 vertices, 36 16-bit indices, a D24S8 depth buffer, a texture written by `UpdateSubresource`, a linear sampler; the vertex shader's constant buffer at b0 mapped with `DISCARD` every frame, the pixel shader's own b0 a default buffer; the default depth and rasterizer states |
| `rtt` | the swap chain from the device's own factory (`IDXGIDevice`, adapter, `GetParent`); two half-transparent quads blended into a 128 x 128 render target, that texture on a quad with point sampling at t2 and s1, a band blended over it inside a scissor rectangle; triangle strips |
| `compute` | a compute shader (16 threads a group, 4 groups): a structured buffer read through a shader resource view, a constant buffer, 64 items written through an unordered access view, copied into a staging buffer, mapped and printed |

Their nine shaders are HLSL, compiled to DXBC for shader model 5.0 by Microsoft's `d3dcompiler_47.dll` (the
release's) under Wine: `hlslc.exe`, ours, calls its `D3DCompile` (`fixtures/d3d11/build.sh`). The bytecode goes
into the programs as bytes, so `tools/shader-prep.mjs` finds it in the exe as it finds an app's. Nothing compiled
is kept in the repository: the DLL is the user's.

Under Wine (llvmpipe) all four run and print what `fixtures/d3d11/expected.txt` holds, the same on every run:
the frames' checksums and the 64 items (`value = 21 i + 107`, `i / 2`, `i - 32`). `tests/run.sh d3d11` builds
them, runs them under Wine and compares; the pictures stay in `out/oracle/d3d11/`.

## Direct3D 11 on the GPU ring (DX1)

`rt/windows/d3d11.c` is `d3d11.dll`: the device, the immediate context, buffers, 1D, 2D and 3D textures, the
four kinds of views, the state objects, input layouts, shaders, queries, `Map` and `UnmapSubresource`, copies and
draws. Its COM vtables are made from mingw-w64's headers (`tools/gen-d3d11-layout.py` writes
`d3d11_layout.gen.h`: each class's newest interface and the IIDs it answers). DXGI's swap chain
(`dxgi_swapchain.c`) now takes a Direct3D 11 device in `CreateSwapChain`, and `IDXGIDevice`, `GetAdapter` and
`GetParent` lead from the device to the factory, as ezEngine goes.

### Why Direct3D 12's records

The context writes the records Direct3D 12's front end writes (`rt/d3d12_cmd.h`): resources, root signatures,
pipeline states, command lists of `L_*` words. The back end then has one path for both APIs: shaders found by
digest, bindings resolved by register through a root signature, buffers kept in guest memory and uploaded per
batch, read-backs. Direct3D 11's state maps onto those records at draw time, as Microsoft's D3D11On12 and Wine's
vkd3d do. Direct3D 9's explicit records were the other choice; they describe a WebGPU pipeline directly, so a
Direct3D 11 shader's register bindings would have to be worked out in the runtime, a second time.

- **Pipeline states.** At a draw the bound shaders, input layout, blend, rasterizer and depth states, topology
  type and target formats are a key; a cache of keys gives a `R_PSO` made once.
- **Bindings.** One root signature for all draws: per stage (vertex, pixel) a table of 14 constant buffers, 8
  unordered access views and 128 shader resources, and a table of 16 samplers, with the stage's visibility. Tables
  are written into a 4 MiB arena in guest memory when a stage's bindings change.
- **Buffers.** In guest memory. A dynamic or constant buffer has several copies (slots; up to 1 MiB in all):
  `Map` with `DISCARD` and `UpdateSubresource` move to a slot the GPU is not reading (known from the ring's tail
  against each batch), so they do not wait. `NO_OVERWRITE` writes in place; `READ` waits for the GPU. Every write
  of the CPU's to a buffer but a staging one is reported (`GPU_RESOURCE_REPORTED`: `Unmap`, `UpdateSubresource`),
  and the back end keeps what it sent of the buffer until a report
  ([below](#what-a-frame-sends-of-direct3d-11s-buffers)).
- **Textures.** On the GPU only: `R_WRITE_TEXTURE` for initial data, `UpdateSubresource` and a written `Map`;
  `R_READ_TEXTURE` for a staging texture's `Map` with `READ`, which with `D3D11_MAP_FLAG_DO_NOT_WAIT` answers
  `DXGI_ERROR_WAS_STILL_DRAWING` until the bytes are there.
- **Batches.** The context sends its words at `Present`, at a `Map` that waits, at `Flush`, and when its buffer
  fills. The back end starts each batch afresh, so each batch begins with the root signature and all state.
- **Lifetimes.** The context holds every object bound to it; a released object's memory is freed two presents
  later.
- **Swap chain.** One back buffer for Direct3D 11 (as its `DISCARD` model shows the app); `Present` sends the
  batch and presents it.

### A change to the shader contract

Direct3D 11 binds each stage's registers separately: the vertex shader's b0 and the pixel shader's b0 can be two
buffers. Their WGSL says the same `@group(0) @binding(0)`. The back end now resolves a binding against the root
parameters visible to the stage asking (`D3D12_SHADER_VISIBILITY`), and when the two stages of a pipeline whose
root signature has per-stage parameters share a group and binding, it moves the pixel shader's bindings up by 500
(its module, its JSON's `binding`s). Shader model 5.0's registers stay below 128, WebGPU's binding limit is 1000.
The translator (SH) is unchanged: it keeps writing the register as the binding.

### Measured

`tests/run.sh d3d11` (needs `d3dcompiler_47.dll` and Wine; Chrome and `tools/shader-prep.mjs` for the third part):

| | triangle | cube | rtt |
|---|---|---|---|
| Node, strict: prints what Wine prints (feature level, frames) | yes | yes | yes |
| Chrome (SwiftShader) against Wine (llvmpipe): pixels more than 2 levels apart | 0 % (largest 1) | 0.80 % (largest 89) | 0.30 % (largest 128) |
| The program's own read-back in Chrome: its five pixels against Wine's | within 1 | equal | within 1 |

The cube's differing pixels are its silhouette and the far face's linear filtering, where the two rasterizers and
samplers round differently. The rtt's are two rows: point sampling of the 128 x 128 texture falls exactly on a texel
edge there (3 pixels for 2 texels), and the two pick different texels. Everywhere else both are within one level.
The WGSL came from the SH line's translator, which is not on `main` yet; until it is, the Chrome part is skipped.

### Not yet

The hull, domain and geometry stages, stream output, deferred contexts, `GenerateMips`, multisampling
(`ResolveSubresource` is a plain copy for now), texture arrays and cubes as render targets: DX2 and later. Queries
are answered by waiting for the GPU. (DX2's second part, below, did all but the stages, stream output and deferred
contexts; deferred contexts came on 2026-12-18, [below](#deferred-contexts).)

## Compute and structured buffers (DX2, first part)

- **Dispatch.** `Dispatch` and `DispatchIndirect` write `L_DISPATCH` after the compute root signature (bind point
  1: a table of 14 constant buffers, 64 unordered access views and 128 shader resources, and one of samplers), its
  tables and a compute pipeline state made once for each shader. The back end runs each dispatch in a compute pass
  of its own; Direct3D 12's `Dispatch` goes the same way now.
- **Buffers in tables.** A buffer's shader resource or unordered access view in a table is bound as a storage
  buffer, from its first element: the view's words are first element, count, element bytes (the structure's, 4 for
  raw, else the format's), flags, as Direct3D 12's front end writes them. Before, only root views were bound.
- **Slots.** A structured buffer's slots are a whole number of elements, so a view of a dynamic one written with
  `DISCARD` points at the slot in use: its table is written again when the slot moves. The slots of any other buffer are a
  multiple of 256 bytes apart, which elements of 12 bytes (`R32G32B32_FLOAT`, `_UINT`, `_SINT`) do not divide. A view of
  those carries the bytes left beside its first element (`GPU_VIEW_REST_SHIFT` in `rt/d3d12_cmd.h`). Until 2026-12-25
  they were cut off, and in two of three slots the view began 4 or 8 bytes early. `tests/run.sh d3d11typedgfx` checks it.

Measured: in Chrome the compute fixture prints what it prints under Wine, its 64 items, their sum (49184) and its
frame's checksum (`tests/run.sh d3d11`). Node runs it strict; the null back end runs no shaders, so its numbers
there are zeros and are not compared.

## Levels, arrays, multisampling, queries and the state read back (DX2, second part)

- **`GenerateMips`.** `L_GENERATE_MIPS` (texture, view format, first level, levels, first slice, slices): the back
  end renders each level from the one above it, each texel the average of the 2 x 2 above (`textureLoad`, so 32-bit
  float formats need no filtering feature), slice by slice. Not for 3D textures nor integer or unrenderable formats
  (counted as skipped).
- **`ClearUnorderedAccessViewUint` / `Float`.** A buffer's view is filled in guest memory, in order with the GPU's
  work: `L_MEM_FILL` when the element repeats one word, else its first element is written and copied over the rest,
  doubling (`L_MEM_COPY`); a raw or structured view repeats the first value, a typed one has a value a component. A
  texture's view is `L_CLEAR_UAV` (its descriptor, four values, float or not): render passes that clear each slice.
  A texture with unordered access is made renderable for it when its format can be (`R11G11B10` where the device has
  `rg11b10ufloat-renderable`, the `snorm` and the 16-bit `unorm` formats where it has `texture-formats-tier1`);
  Uint's values go into a float or normalised format as each channel's bits.
- **Arrays and cubes.** A render target or depth view of one slice (`FirstArraySlice`) or one depth slice of a 3D
  texture (WebGPU's `depthSlice`), at any level: the pass's size is the level's. A clear that no draw uses keeps its
  view. Shader resource views of arrays and cubes were bound already (by the WGSL's texture type).
  `CopySubresourceRegion` between slices and levels takes the slice from the subresource, the depth from the box.
  `UpdateSubresource` with a box was already done.
- **Multisampling.** WebGPU has 4 samples or 1. A texture of 2, 8 or 16 samples is made with 4 (said once in the
  log); `GetDesc` still answers what was asked, and `CheckMultisampleQualityLevels` one level for 1 and 4 samples
  only, none for compressed formats. Multisampled textures have one level and one slice (WebGPU's rule).
  `ResolveSubresource` is `L_RESOLVE` (destination, subresource, source, subresource, format): a render pass with the
  source as its attachment and the destination as its resolve target, through a texture of its own when the
  destination cannot be rendered to. Direct3D 12's `ResolveSubresource` writes it too (it was a copy). A
  multisampled swap chain is not made.
- **Queries, without waiting.** `GetData` answers `S_FALSE` until the commands of its batch up to the query's `End`
  have run and the counts asked for up to it are in guest memory (it flushes the batch unless
  `D3D11_ASYNC_GETDATA_DONOTFLUSH`), then the data; so no query is answered before one that ended earlier. Until
  2026-12-25 it was the whole batch that had to have run: a count asked early in a frame was answered with the frame's
  last ([gothic.md](gothic.md#the-speed)). The back end reads on while counts are on their way
  ([spec/host.md](spec/host.md#rings), `GPU_H_SETTLED`; `web/gpu/counts.js`): until 2026-12-20 it waited for them before
  the next record, and the page and the GPU worked in turns
  ([bioshock.md](bioshock.md#the-frame-rate-at-the-dock)). At most `GPU_ANSWERS_DUE` (96) are owed at once: until
  2026-12-21 an answer stopped counting a step before the ring stopped owing it, and a reader that read on in between
  (the null back end, once it read Direct3D 9's records with no promise) owed 17. A long list is sent to the GPU in
  parts, where its targets change (2026-12-20), and the ring says how far the parts' answers are written (2026-12-25).
  An event is done when its whole batch has run, as before: a program takes it as a fence and then writes the buffers
  used before it without waiting, and a write goes by the batch. A timestamp is the
  GPU's time since 2026-12-24 ([below](#timestamps)). Since 2026-12-25 a thread that asks for one query's answer in a loop
  sleeps until the back end has written more, 1 ms at most, and looks again (`rt_gpu_asked_again`, `rt/gpu_ring.c`):
  after 32 asks within 100 us, and then after the next 32. Before, it asked on without a pause. The count is the query's
  own and begins again at its `End`. A program that asks once a frame, asks many queries once each, or does more than
  about 3 us of work between two asks is not put to sleep, and neither is one that
  asks with `D3D11_ASYNC_GETDATA_DONOTFLUSH` for a batch that is not sent. What it does to a game is in
  [gothic.md](gothic.md#the-speed); what it slows is [below](#short-work-between-two-asks). An occlusion query or predicate
  counts for real: `Begin` and `End` are Direct3D 12's `L_QUERY_BEGIN` / `L_QUERY_END` around the draws, and `End`
  resolves the count into a 16-byte buffer of the query's in guest memory. The back end keeps the counts across
  submissions now (a fourth word on `L_QUERY_BEGIN` says "go on counting": a query still open when a batch is
  sent begins again in the next), and follows a list's begins, draws and resolves in their order (`web/gpu/counts.js`): a
  query used twice in one batch answered with the sum of both until 2026-12-20. When the device is lost, every draw in a
  query counts as one sample seen and the program goes on. `tests/run.sh d3d11queries d3d11queriesgfx`. Pipeline
  statistics answer zeros. `SetPredication` is still ignored.
- <a id="short-work-between-two-asks"></a>**What the sleep between two asks slows.** Measured on 2026-12-25 with a probe
  that is not in the repository (Node, answers 5 ms late, on an M1, the 64-bit build; the 32-bit build is alike).
  - Work between two asks: steps of 5 us have 97 % of the wait (99 % without the sleep), of 10 us and more 100 %. A first
    rule, from the 64th ask within a millisecond on and then at every ask within 100 us of the last sleep, left steps of
    5 to 14 us 5 to 10 % of the wait, and was not kept.
  - A lock held around each ask (`EnterCriticalSection`, `GetData`, `LeaveCriticalSection` in a loop). The thread sleeps
    with the lock held, so another thread that wants it waits longer. In 100 waits of about 9 ms each a second thread
    that took the lock every 200 us got it 4,586 times without the sleep, after 0 us on average and 68 us at worst; with
    it 324 times, after 2.4 ms on average and 19.5 ms at worst. No game is known to do this.
- <a id="timestamps"></a>**Timestamps.** Until 2026-12-24 a timestamp was the CPU's time at `End`. An engine that measures
  the card with them saw almost nothing between two: Unreal Engine's benchmark at a game's first start gave 10,331 on an
  M1, where a card has some 50 to 500, and chose the highest settings. `End` is now a record in the list
  (`GPU_L_TIMESTAMP`), and the value is the GPU's, in nanoseconds; the disjoint query's frequency is 10^9 and it is never
  disjoint. WebGPU writes times only where a pass begins and ends, so (`web/gpu/times.js`):
  - From the first timestamp on every pass is timed, until 64 presents have come without one. At that first one the page
    waits once for what the GPU still has to do. An app without timestamps has none of it.
  - `End` ends the open pass. The time is the latest end of the passes before it: on an M1 a pass's vertices are worked
    on while the last pass's pixels are, so a pass's begin says little.
  - A timestamp with no pass before it in its submission is no earlier than the begin of the first pass after it: what
    the GPU waited between two frames is then not in the second one's time. A submission without a pass gets one that
    clears a texel (a pass with nothing in it has the time 0 on an M1).
  - The values never go back. Two with nothing between them are the same.
  - The time of copies, and of the page's own drawing of the frame, shows only as far as a pass waits for it.
    Chrome rounds each time to about 0.1 ms, unless it was started for development.

  It is the CPU's time as before where the device has no `timestamp-query`, on a virtual clock (`SW_CLOCK`: its runs send
  the same records each time) and in Node. Direct3D 12's timestamps are not done: `ResolveQueryData` writes 0 for them.
  `tests/run.sh d3d11times d3d11timesgfx`.

  Measured on an M1 (`fixtures/d3d11-times`): 32 triangles over 1024 x 1024 pixels 19.8 ms, 64 of them 39.4 ms, nothing
  0.0 ms. A frame of 20 passes of 50 small draws took 1.44 and 1.48 ms with no timestamp, 1.61 and 1.64 ms with 2, 2.00
  and 2.06 ms with 20 (two runs of 1,500 frames each; `D3D11TIMES_PARTS=cost GPU=host tests/gfx/d3d11-times.sh`).
- **The state read back.** The `Get` methods of the context (`IAGetInputLayout`, `IAGetVertexBuffers`,
  `OMGetRenderTargets`, `RSGetViewports`, `PSGetShaderResources` and the rest, for the vertex, pixel and compute
  stages) answer what is bound, each object with a reference; the geometry, hull and domain stages answer nothing
  bound.
- **Refused.** `CreateGeometryShaderWithStreamOutput`, `CreateHullShader` and `CreateDomainShader` answer
  `E_NOTIMPL` (WebGPU has no such stages). `CreateGeometryShader` makes the shader since 2026-12-08, and a draw with
  one bound is skipped ([below](#the-geometry-shaders); ezEngine's cache has 2).
  `CreateDeferredContext` answered `E_NOTIMPL` too, until 2026-12-18 ([deferred contexts](#deferred-contexts)).

Two fixtures more (`tests/run.sh d3d11`):

| Program | What it uses |
|---|---|
| `textures` | a 16 x 16 texture written by four `UpdateSubresource` boxes, its levels by `GenerateMips`, each level copied by `CopySubresourceRegion` and printed; a 32 x 32 array of 3 slices: one cleared through a view of that slice, one drawn into through a view of it with a depth test against slice 1 of a depth array, one with a box written and a box copied from another slice; a cube map of 6 faces, one cleared and one drawn into through views of one slice; a texture and a buffer cleared through unordered access views (raw, `R32G32B32A32_UINT`, `R32_UINT`); every frame the last draw's state read back with 15 `Get` calls, `ClearState`, and set again from what was read |
| `msaa` | a render target and a depth buffer of 4 samples, three triangles crossing at different depths, `ResolveSubresource` into the back buffer; an event, two timestamps in a disjoint query, two occlusion queries (one around a triangle in front, one around a triangle hidden behind) |

Measured, Chrome (SwiftShader) against Wine (llvmpipe):

| | textures | msaa |
|---|---|---|
| Pixels more than 2 levels apart | 0 % (largest difference 1) | 0 % (largest 1) |
| What it prints (levels, cleared views and buffer, state, queries; not the checksum) | Wine's | Wine's |
| Node, strict (null back end: without pixels read back and the occlusion counts) | Wine's | Wine's |

The anti-aliased edges are there in both: the resolved frame has 28 colours under Wine and 30 in Chrome, where a
single sample would give only the background's and the three triangles' 4.

## Direct3D 11 for a 32-bit program (DX5)

A 32-bit game of the 2010s draws with Direct3D 11 as a 64-bit one does. `base/windows-x86` now has it as the
library `d3d11` (`d3d11.dll`, `dxgi.dll`), from the files `base/windows-x64` links: one source, compiled for each
guest.

### Where the files are

- `rt/windows/d3d11.c`, `rt/windows/dxgi_swapchain.c` (were in `rt/windows-x64/`): `rt/windows/` holds the desktop
  DLLs both Windows runtimes share (plan rule 1: a base lists files, and these two bases list this folder).
- `rt/dxgi.c`, `rt/dxgi.h` (were in `rt/gdk/`): DXGI's device and adapter, in the core, because three runtimes use
  them (Windows x64, Windows x86, Xbox Series) and the 32-bit base does not list `rt/gdk/`. On the 32-bit base the
  three files are the library's, so an app that does not ask for `d3d11` links none of them.
- `rt/gdk/mfplat.c`: Media Foundation's device manager, which shared a file with DXGI's device; the 64-bit
  runtimes' only.

### What a guest's width changes

- **Objects and vtables.** An object starts with a pointer of the guest's size, and a vtable's slots are that
  size. A 32-bit method is stdcall: it removes its arguments. `tools/gen-d3d11-layout.py` writes, for every method of
  every interface, the bytes a 32-bit caller pushes: it compiles each as a stdcall function with the header's own
  parameters (llvm-mingw's i686 clang) and reads the number from the name the function gets. 421 slots of Direct3D
  11 and 131 of DXGI have their size that way, the ones the runtime does not implement too, so a call it does not
  answer still leaves the stack right.
- **Structures with a pointer** are laid out by the guest's width: `D3D11_SUBRESOURCE_DATA`,
  `D3D11_INPUT_ELEMENT_DESC` (32 bytes or 28), `D3D11_MAPPED_SUBRESOURCE`, `DXGI_SWAP_CHAIN_DESC` (its window at 48
  or 44), `DXGI_ADAPTER_DESC`, `DXGI_OUTPUT_DESC`.
- **A 64-bit argument by value** takes two slots of a 32-bit caller's stack (`CreateFence`'s value,
  `EnumAdapterByLuid`'s LUID), so what follows it is one slot later.
- **What only one base has** is asked for by a weak function: Direct3D 12 (a swap chain for a command queue) is
  the 64-bit runtimes'; a display with modes and a window that goes full screen are the 32-bit runtime's.

What the runtime keeps inside (a pipeline state, a table of bindings, the records on the GPU ring) is the same for
both, so the GPU back end sees no difference.

### DXGI, as a game goes through it

`D3D11CreateDevice` with a list of feature levels; `QueryInterface` for `IDXGIDevice` and `IDXGIDevice1`;
`GetAdapter`; `GetParent` for the factory as `IDXGIFactory`, `IDXGIFactory1` and `IDXGIFactory2`; `EnumOutputs`,
`GetDisplayModeList` and `FindClosestMatchingMode`; `CreateSwapChain` and `CreateSwapChainForHwnd`; `Present` and
`Present1`; `ResizeBuffers`; `ResizeTarget`; `SetFullscreenState` and `GetFullscreenState`; `GetDesc`, `GetDesc1`,
`GetFullscreenDesc`, `GetHwnd`; `MakeWindowAssociation`. And `dxgi.dll` loaded by name with `CreateDXGIFactory1`
found by `GetProcAddress`, as a game's look at the machine does.

On the 32-bit base the desktop is one output with 16 modes (640x480 to 1920x1200, 60 Hz), `ResizeTarget` sizes the
window and sends `WM_SIZE`, and `SetFullscreenState` makes the window fill the screen at the swap chain's size and
puts it back. The 64-bit base's window is the page's canvas: it had no output then (since Rise of the Tomb Raider's
start it has one, the screen user32 tells of), and its swap chains stay windowed, as before.

For a 64-bit app these answers changed, each toward what DXGI does:

- `GetDesc` and `GetDesc1` of a Direct3D 11 swap chain give the usage, the swap effect and the window it was made
  with (they gave fixed values and no window); `GetDesc` of a Direct3D 12 queue's gives its window.
- `ResizeBuffers` of a Direct3D 11 swap chain with a size of 0 takes the window's client area (it kept the old
  size), and its flags become the swap chain's.
- `Present` with `DXGI_PRESENT_TEST` shows nothing and leaves the current back buffer as it is (it presented).
- `IDXGIDevice1::GetMaximumFrameLatency` gives what `SetMaximumFrameLatency` set.
- `GetHwnd`, `GetFullscreenDesc`, the swap chain's `GetParent` and `GetWindowAssociation` are answered (they were
  `E_NOTIMPL`).

Everything else is as it was. Checked against `main`'s runtime, the same programs lifted on both: the seven
fixtures of `fixtures/d3d11` (with stand-in bytes for their shaders, in Node) and `fixtures/d3d12/copy.c` print the
same lines, log the same and write the same GPU trace (2,165 lines in all, addresses apart); a Direct3D 12 program
with three swap chains (`swap12.c`, below) prints 63 of its 81 lines the same, and the other 18 are the answers
listed here.

### The fixture

`fixtures/d3d11-many` is one C program built for both widths (llvm-mingw). It needs no shader compiler: `sm4.h`
writes shader model 4 bytecode and its container, with DXBC's checksum (checked against 200 containers Microsoft's
compiler made: all 200 the same). It starts as above, makes 309 different shaders at run time (7 vertex, 302
pixel), and draws 365 times a frame: 300 cells, each with its own pixel shader, with constant buffers, ten textures
and ten samplers in one shader, a texture's levels from `GenerateMips`, `discard`, blend, depth, cull and scissor
states, a dynamic vertex buffer mapped with `NO_OVERWRITE` and `DISCARD`, `UpdateSubresource`, two occlusion
queries and an event query, a 4-sample target resolved, `CopyResource`, and `ResizeBuffers` twice.

`swap12.c`, beside it, is a 64-bit Direct3D 12 program without shaders: the swap chain's file serves a command
queue's swap chains too, and nothing else in the default tests makes one. It makes three (by
`CreateSwapChainForHwnd` with a size and with 0 x 0, and by the older `CreateSwapChain`), reads their descriptions
and buffers, presents, resizes, and asks for full screen.

### Measured

`tests/run.sh d3d11many` (Node, a default step) and `d3d11manygfx` (headless Chrome), 60 frames each:

| | 64-bit, `base/windows-x64` | 32-bit, `base/windows-x86` |
|---|---|---|
| Node, strict: the lines of `expected.txt` Node can print | 12 of 12 | 12 of 12 |
| Shaders translated at run time | 309 | 309 |
| Presents; records the null back end finds inconsistent | 60; 0 | 60; 0 |
| The GPU trace: 303 pipelines, 21,900 draws each with all its state, 722 clears, copies, resolves and queries | | the same |
| Chrome (SwiftShader): the frame read back, 52 pixels and its checksum | `expected.txt`'s | `expected.txt`'s |
| Chrome: the shot | | the same, byte for byte |
| Chrome on an Apple M1's GPU (`GPU=host`): the lines, the shot | the same as SwiftShader's | the same as SwiftShader's |
| The display's lines (`--display`: the output, its modes, `ResizeTarget`, full screen and back) | | 6 of 6, in Node and Chrome |
| `swap12`, Node, strict: the lines of `expected-swap12.txt` | 81 of 81 | |

The traces are compared without their addresses (a 32-bit guest's memory is elsewhere). Where a batch of commands
ends depends on how far the host has read, and the context says all its state again after it, so the streams are
not compared line by line: each draw is compared with the whole state it is drawn with. An occlusion query's answer is compared as "samples passed or
not": WebGPU does not count them, and the M1's GPU answers 1 where SwiftShader answers 64.

On the M1's GPU the 60 frames ran at about 30 a second for either width (365 draws a frame, the virtual clock, so
as fast as it goes); that is one run, not a benchmark.

### Not yet

- **The seven fixtures of `fixtures/d3d11` as 32-bit programs** (`tests/run.sh d3d11x86`, `D3D11_ARCH=i686`) have
  not run against Wine: the machine this was written on has neither Wine nor `d3dcompiler_47.dll`. Built for i686
  with stand-in bytes for their shaders, all seven run in Node on `base/windows-x86` and print the 21 lines of
  `fixtures/d3d11/expected.txt` that Node can print.
- **Speed with thousands of shaders**: each is translated when the app makes it; nothing was measured beyond the 309.

## What a frame sends of Direct3D 11's buffers

A game draws a level from a few large buffers made once, with a constant buffer or two written for each draw and
some vertices written each frame. The back end took a Direct3D 11 buffer's bytes from guest memory in every segment
that read them, from the vertex buffer's offset to its end: the whole pool, each segment. Measured on
`fixtures/d3d11-many/pools.c`, a program of our own that draws so (3,072 draws a frame: 2,816 from an immutable pool
of 65,536 squares, 4 MiB of vertices and 1.5 MiB of indices; 128 from a default buffer of 1,024 squares, one
rewritten a frame by `UpdateSubresource`; 127 from a dynamic ring mapped with `NO_OVERWRITE` and `DISCARD`; one from a
dynamic buffer mapped once; each draw's vertex shader constants by `Map` with `DISCARD`, its pixel shader's by
`UpdateSubresource`), 32-bit, 12 frames:

- **Reported writes.** `d3d11.c` marks every buffer but a staging one `GPU_RESOURCE_REPORTED` (`rt/d3d12_cmd.h`) and
  reports each write of the CPU's with `GPU_L_BUFFER_HOME` after it: at `Unmap` of a buffer mapped for writing (all
  of the slot: which bytes the app wrote is not known), and after `UpdateSubresource` (its box; all of the new slot
  when the buffer moved to it with the old one's bytes). A dynamic buffer is no longer `GPU_RESOURCE_WRITE_ONLY`: the
  GPU never writes one, so its bytes may be compared.
- **What the back end keeps** (`web/gpu/sent.js`, for both back ends): what it sent of such a buffer is current until
  a report touches it, by blocks of 256 bytes (a byte each). A range read is widened to whole blocks; the blocks not
  current are sent, runs of them up to 4 KiB apart in one write. A buffer the app has written is compared page by page
  with a copy of what the GPU has (`shadow.js`, as vkQuake's mapped buffers were), so a dynamic ring bound from an
  offset to its end sends the pages written. Bytes the GPU wrote stay held, as before. Direct3D 12's buffers, which an
  app writes with no call, are sent each time as before; Vulkan's kept ones are kept by the same blocks now.
- **The account.** Both back ends count what they send, a frame each, by kind (static, dynamic, mapped, guest memory,
  root constants, textures, explicit records' writes): `stats.sent` in the page (`&stats=1`), a `gpu sent:` line at
  the end of a run in the page and in Node, and a `sent` line at each present of Node's trace. Node's null back end
  counts what the page's would send: each segment's vertex and index buffers, the constant buffers and buffer views of
  its tables, root views, indirect arguments, copies' sources.
- **`SW_GPU_VERIFY=1`** (a debug variable): every kept buffer gets its copy at creation, all it is sent goes through
  the copy, and at each use the blocks counted as current are compared with guest memory. A block that differs is said
  once it is still different and unreported 6 presents later (the app may be up to three frames ahead, writing bytes a
  later report covers): the buffer, its kind, the byte and its two values, the call that should have reported it, and
  the buffer's last report. `pools.c --late` writes a vertex of the buffer mapped once with no `Map`; it is said.
- **`DO_NOT_WAIT` on a staging texture.** `Map` for reading waited for the GPU in every case. Now a read back is asked
  for (`GPU_R_READ_TEXTURE`) and the place in the ring after it kept; without waiting, `Map` answers
  `DXGI_ERROR_WAS_STILL_DRAWING` until the back end has passed it and
  the answers of the queries before it are written. A texture mapped so once has its read back asked for
  at each copy into it, so a game that copies a frame's measurement and maps it a frame later finds it there; one that
  maps it right after the copy waits, as on Windows.

| `pools32.exe`, 12 frames | before (`main`) | after |
|---|---|---|
| sent, the first frame (Node's count; the page counts the same) | 17,616 KiB | 7,842 KiB (6,502 with `SW_GPU_VERIFY`) |
| sent, each frame after it | 21,491 KiB in 6,155 writes | 1,454 KiB in 14 writes (673 static: the pixel constants' ring; 781 dynamic) |
| the page's thread, working, a frame: SwiftShader | 14.5 ms (6.5 frames a second) | 10.7 ms (6.9) |
| the same on an M1's GPU (`GPU=host`) | 15.5 ms (49 frames a second) | 11.9 ms (58) |
| of that, `writeBuffer` (`GPU=host`, 12 s) | 2,198 ms | 373 ms |
| the frame read back in Chrome, its 10 cells | checksum `14ffc285` | the same |
| a `Map` without waiting | always the bytes, after a wait | `DXGI_ERROR_WAS_STILL_DRAWING` until they are there; 9 of 11 there when first asked for in Node |

The page's times are one 12 s trace each (`TRACE=<file> node tools/run-chrome.mjs ...`, `tools/trace-top.mjs`: the
page's main thread less its idle samples, over the presents counted in that window), on a machine other builds kept
busy. `fixtures/d3d11-many`'s `many64.exe` sends 131 KiB a frame in 5 writes where it sent 44 KiB in 438: more bytes
(whole blocks and pages), far fewer calls. Its GPU trace is the same as before, each of its 21,900 draws with all its
state; so is `pools32.exe`'s, all 36,864 draws, once the tables' places in the arena and the order of the read backs
are left out (both follow when the GPU was done).

What a frame cost the page then, on the M1's GPU, was the bind groups: `bindGroups` and `createBindGroup` were 4.6 ms
of the 11.9, because each draw's constant buffers are at another slot, so each draw's group was a new one. Now the draw
gives their places and the group stays ([rendering.md](rendering.md#constants)).
Not done either: the copy of a whole slot when `UpdateSubresource` writes part of a buffer the GPU is still reading
(it is then sent whole, compared page by page). The wait when a constant ring's 1,024 slots were all in flight (three
times a frame here) is gone: constant buffers' slots come from slabs now ([below](#what-direct3d-11s-constant-buffers-cost)).
`tests/run.sh d3d11pools` (Node, a default step) and `d3d11poolsgfx` (Chrome) check it; `tests/run.sh sent` checks
`sent.js` alone.

### A buffer read back while the page reads on

Rise of the Tomb Raider copies 24 bytes into a staging buffer each frame and maps it in the next one (4,464 Maps in
200 s: every one of the copy of the frame before, 32 ms after it, and none with `D3D11_MAP_FLAG_DO_NOT_WAIT`). The page
waited for those bytes before it read the next record: 13.4 of a frame's 33 ms, in which it drew nothing. Since
2026-12-22 they come home as a query's counts do (`GPU_RESOURCE_READ_LATE`, [spec/host.md](spec/host.md#rings)):

- **The page** reads on when a list's only bytes to read back are of staging buffers that the CPU reads. They are put
  into guest memory in the order they were asked for, together with the counts, at most 16 lists of them owed. A copy
  that takes such a buffer's bytes from guest memory waits for them. A buffer destroyed since is not written. A lost
  device writes nothing and the ring goes on, so no `Map` waits for ever. Vulkan's lists wait as before. For what a
  Direct3D 12 list writes to a read back heap the next fence waits since 2026-12-24, and not the page.
- **`Map`** waits until the last batch that used the buffer is settled, and for no later one. Before, it waited for
  everything sent. A `Map` that only reads waits, since 2026-12-25, for the batch's commands up to the last copy that
  used the buffer, and not for the rest of a batch sent in parts; after any other use of the buffer, and to write, it
  waits for the whole batch as before. With `DO_NOT_WAIT` it answers `DXGI_ERROR_WAS_STILL_DRAWING` until then, and never waits; before, it
  could still wait once the batch had been read. `SW_D3D11_STATS=1` says how many frames old the copies are that an app
  maps, and how long it waited.

`fixtures/d3d11-queries/reads.c` checks it for both widths, in Node and in Chrome (`tests/run.sh d3d11queries`,
`d3d11queriesgfx`). At Rise's ledge ([its page](rise-of-the-tomb-raider.md#the-choices)) the game ran at 30.2 and 30.5
frames a second before (two runs) and at 33.8, 33.8 and 34.0 after (three), and the GPU was busy 93 % of the time, not 84.
The tab's memory is the same: 3.5 to 3.8 GiB before and after.

**A clear and then a partial write.** `ClearUnorderedAccessView` on a buffer fills guest memory when its batch runs. An
`UpdateSubresource` of a part of the buffer before that took the other bytes to the buffer's next slot from guest memory as
it was, so the clear was lost. Now such a write stays in the slot and waits for the clear's batch (`cleared` in `d3d11.c`),
as one of a slot the GPU wrote does. `fixtures/d3d11-many/stays.c`, row 1, checks it: of its 4 such cells 2 were wrong, and
the 4 cost 2 waits a frame more. No game is known to do it.

### A clear and a copy that do not wait for the list

Without its draws a frame of Rise of the Tomb Raider still took 18 ms at the ice pillar. It was not the 60 Hz of the
display (`SW_PACE=off`: 17.6). The page, the GPU and the game waited for each other once a frame, in two places
(`web/gpu/backend.js`, only for lists of Direct3D 11):

- **The clear.** The game clears 3.5 MiB of a buffer to one word through a view, each frame. The page waited for all the
  work before, filled guest memory, and sent the bytes again. Now what that work still reads of the buffer is sent first,
  guest memory is filled at once, and the GPU's copy is filled at its place in the list (`fillInOrder`). The app cannot
  read such a buffer, and every write of it is reported, so nothing else can see the fill early
  ([spec/host.md](spec/host.md#rings)). A fill of any other buffer waits as before, and so does a clear to several words.
- **The copy.** The 24 bytes above came home when the whole list had run, though the copy is early in it. Now the work up
  to the copy is sent on its own at the next draw or dispatch (`cut`). It costs a submit, so it is done only where 16 KiB
  of the list are still to come and as many lie between two cuts.

Neither is enough alone: with only the clear changed the wait went from the page to the game (27.5 ms a frame, 27.0
before). With both the pillar takes 23.9 to 24.3 ms (two starts, 26.8 to 27.1 before in two) and the GPU is busy 98 to
99 % of the time, not 91; where the page and the game never waited for the 24 bytes, a trial that hands out old ones, it
took 23.5. The page submits 5.6 times a frame there, 4.8 before. `fixtures/d3d11-many/clears.c` checks both for both
widths (`tests/run.sh d3d11cbs`, `d3d11cbsgfx`): clears between draws, before and after copies and partial writes, over
1 MiB, to 0, and one whose buffer moves to another slot after the back end has read the clear, which takes the other
half from guest memory.

## What Direct3D 11's constant buffers cost

BioShock Remastered ([bioshock.md](bioshock.md)) got its Direct3D 11 device and swap chain, then ran out of memory
at its 3,685th of 50,176 constant buffers. A buffer had its memory from `CreateBuffer`: a dynamic one, or a constant
buffer (which `UpdateSubresource` writes), a ring of up to 1,024 slots and up to 1 MiB, so that the CPU could write it
again while the GPU read the slot before; and the back end made a GPU buffer of the ring and 64 KiB more (a constant
buffer view may read 64 KiB from where it begins). The game writes 9,728 of its constant buffers, its most written 56
times a frame (the bring-up track's count over 74,517 frames, with rings cut to 16 KiB: 12 waits for the GPU a frame,
and about 4 GiB of GPU buffers on a real GPU). Now (`rt/windows/d3d11.c`, "constant buffers' slots"):

- **Slabs.** A constant buffer of up to 64 KiB has no memory of its own. Its one slot is cut from a slab: 4 MiB of
  guest memory, one buffer to the back end, with the 64 KiB past its end. The slabs of slots of up to 64 KiB grow with
  what they hold: a new one is half of all the slabs of its kind so far, from 4 up to 32 MiB. A draw's bind group names the
  buffers its constants are in, so many small slabs meant many groups. Slots of a size are cut a run at a time, 64 of
  them (64 KiB at most), and given in the run's order; a run is given again, after the others of its size, when half of
  it is free. So what a frame writes lies together, and goes to the GPU in few writes. Default and immutable constant buffers share
  slabs (`GPU_RESOURCE_WRITE_ONLY`: a copy's writes stay on the GPU), dynamic ones share others. A slot is its
  buffer's size, rounded up to 256 bytes.
- **A slot when first used.** A constant buffer gets its slot when it is first written or bound: its initial data
  (kept until then) or zeros, reported whole (`GPU_L_BUFFER_HOME`), since the slot may have been another's.
- **A new slot at a write the GPU may still read.** `Map` with `DISCARD`, or `UpdateSubresource`, on a slot that a
  batch not yet run used takes another slot of its size and lets the old one go; it is free again once that batch has
  run. The CPU does not wait. A slot no such batch used is written where it is.
- **Other buffers' memory when first used.** A default or dynamic buffer made without data gets its memory, and the
  back end its resource, when it is first written, bound or given a view. Only buffers that hold constant buffers get
  the 64 KiB past their end on the GPU.
- **Arenas of tables.** A draw that binds a constant buffer at another slot writes its stage's table into an arena of
  4 MiB; a full arena waited for the GPU (a draw a slot: 3,072 draws filled one in three frames). The context now goes
  on in another arena the GPU is done with, or a new one, up to 8.
- **The account.** `SW_D3D11_STATS=1` (a debug variable) says at the end of a run and each 1,000 frames: the module's
  memory, the buffers' own memory (now, at most), the constant buffers made and given a slot, the slots held, free and
  let go, the slabs and arenas, and the waits for the GPU (all, to write a buffer, the most in a frame). Both back
  ends' `gpu sent:` line ends with the GPU buffers the page makes (now, at most), in Node too.

Measured on `fixtures/d3d11-many/cbs.c`, a program of our own: 50,000 constant buffers (32 bytes, every 8th 1 KiB,
every 64th 4 KiB), a fifth of them written before their draws (Map with `DISCARD` and `UpdateSubresource`, 2,944 a
frame, all 10,000 in 12 frames), two of them 32 times a frame each, the immutable ones of a row drawn with their
initial data, one never written drawn with (zeros):

| `cbs.c`, 12 frames, in Node | before | after |
|---|---|---|
| 32-bit | `CreateBuffer` fails at buffer 14,086 (`E_OUTOFMEMORY`) | all made; the module's memory 66 MiB, 12 MiB of it in 3 slabs and 12 in 3 arenas |
| 64-bit | fails at buffer 13,422 | the same; the module's memory 258 MiB (the base's own is most of it) |
| GPU buffers (the page's) | not reached: a ring and 64 KiB each | 4, 12.2 MiB |
| waits for the GPU | | none |
| the frame read back in Chrome, both widths | | every cell right, checksum `0e9e1b81` |

In Chrome the same program takes 2 slabs or 3, 8.1 or 12.2 MiB of GPU buffers, by how far the page is behind. A slot
let go is free again once the page has read the batch that used it, and a program is at most three frames ahead of the
page (`rt_gpu_present`, as DXGI's frame latency). The third slab is made when three frames of slots wait at once: 4,811
of them, 1,604 a frame, beside the 10,066 the buffers hold. A run of 12 frames meets that or does not; with 600 frames
(three runs) and 4,000 all runs had the third slab, by frame 279 at the latest, and none a fourth.

`pools.c` (above), 32-bit, 60 frames: 15.0 MiB of GPU buffers; 1,489 KiB sent a frame in 7.5 writes (1,454 in 14
before); 29 waits for the GPU, all at the default pool written a square a frame (two slots of its own: the slot it
moves to was read the frame before), at most one a frame. Its frame read back is the same (`14ffc285`), and so are
`many.c`'s; the two widths' traces of `many.c` are the same draw for draw, with each table's place counted from its
arena's beginning. `tests/run.sh d3d11cbs` (Node, a default step) and `d3d11cbsgfx` (Chrome) check it.

The game itself, built from its folder (`tests/gfx/bioshock.sh`'s build) and run in Node, strict, on the virtual clock,
with `SW_D3D11_STATS=1`: it makes its 50,176 constant buffers and goes on to its frames, 31,000 in the 3.5 minutes it
was left on. 9,728 constant buffers were given a slot, all in one slab of 4 MiB; the buffers' own memory is 32.7 MiB
(its seven dynamic vertex buffers of 1 MiB, two slots each, and the rest); the module's memory 1,312 MiB; no wait for
the GPU.

Not done: a default buffer of more than 4 KiB keeps memory of its own ([one slot, or two](#one-copy-of-a-buffer-written-once)), and a write
that comes back to a slot the GPU may still read waits, as `pools.c`'s default pool does (a small vertex or index buffer
no longer: [below](#small-default-buffers-written-many-times-a-frame)). Dynamic vertex and index buffers take their slots from the
slabs now ([below](#what-direct3d-11s-dynamic-buffers-cost)).

## What Direct3D 11's dynamic buffers cost

When a new game starts, BioShock Remastered makes 1,348 more dynamic vertex and index buffers, 1,363 in all, 81 MiB
by their sizes. Each had a ring of 1 MiB divided by its size, at least two slots: 1,245 MiB of the module's memory,
and as much again in GPU buffers. The module's memory reached 3,677 MiB of the 4,096 a 32-bit program has. Now (`rt/windows/d3d11.c`, "slots from the slabs"):

- **Dynamic buffers in the slabs.** A dynamic buffer of up to 4 MiB that is a vertex, index or constant buffer (no
  view, no misc flag) takes its slots from the slabs of dynamic buffers, as a dynamic constant buffer does: slots of
  256-byte multiples up to 64 KiB, of 16 KiB multiples above. It has one slot at a time; `Map` with `DISCARD` on a
  slot a batch not yet run used takes another, and the old one is reused once that batch has run. `NO_OVERWRITE`
  writes where it is. Larger slots are cut from slabs of their own, so that small ones do not wait behind them.
- **The batches the GPU has run.** Whether the back end had passed a batch was a signed difference of two positions
  in the ring, which are 32-bit and wrap. Textures go through the ring: the game sends 4 GB of them in its first 1,400
  frames, and a batch more than 2 GiB behind the tail looked not yet run, so no slot let go came back. On `main`, the
  game held 550,132 constant buffers' slots it no longer used (140 MiB of slabs) until the positions came round; with
  its dynamic buffers in the slabs too, it ran out of memory at frame 1,380. Now a position is behind the tail when it
  is not within the ring's size (16 MiB) ahead of it, and the context keeps the last batch known run, so a batch once
  seen run stays so. A staging texture's read back is checked the same way.
- **What is current, a group of blocks at a time** (`web/gpu/sent.js`). A dynamic buffer is reported whole at each
  `Unmap` (which bytes the app wrote is not known) and a draw reads it from its offset to its end, so each report
  made every block of 256 bytes of it not current, one at a time, and each draw made them current again: in a Chrome
  trace of the game's first level, `stale` alone was 11 % of the page's thread. The back end now also counts the
  current blocks of each group of 64 (16 KiB): a group wholly in a range is set at once, and one already so is
  passed. On a bench of that pattern (four dynamic buffers of 1 MiB, 120 reports and 360 reads a frame, Node, four
  runs each) the account took 4.6 to 6.7 ms a frame where it took 7.6 to 11.9, `stale` 0.20 to 0.24 ms where it took
  0.50 to 0.72. What is left there is the comparison, page by page, of the range a draw reads after each report.
- **The account.** `SW_D3D11_STATS=1` now also says where the program's memory is: the heap functions' blocks (now,
  at most), `VirtualAlloc`'s regions, file mappings, and Direct3D 11's own by kind (buffers by usage, the bytes of
  their slots for the bytes asked for; slabs; constant buffers' initial data; tables; shaders' bytecode; input
  layouts; textures' memory for `Map`; textures, which are on the GPU only); for a 32-bit app, what fills the module's
  memory ([memory.md](memory.md#what-fills-it-bioshock-remastereds-first-level-2026-12-19)); and the dynamic vertex and
  index buffers: how many, how many written more than once, their writes (with `DISCARD`, with `NO_OVERWRITE`), a
  frame and in the most.

Measured on `fixtures/d3d11-many/dyn.c`, a program of our own: 1,400 dynamic buffers, 83 MiB (1,050 vertex buffers:
every 25th 1 MiB, every 5th 96 KiB, the others 24 KiB; 350 index buffers of 8 KiB), each written once when made; a
frame draws 2,560 squares from them, 384 from 64 vertex buffers written twice a frame with `DISCARD` (the second
time while the GPU may still read the first) and an index buffer written once a frame, and 128 from a buffer of 1
MiB written a square at a time with `NO_OVERWRITE`. 12 frames, in Node:

| `dyn.c`, 12 frames | before (`main`) | after |
|---|---|---|
| the module's memory, 32-bit (64-bit) | 1,449 MiB (1,641) | 140 MiB (333) |
| the buffers' guest memory | 1,416 MiB of their own, at most | none of their own; 108 MiB in 27 slabs |
| GPU buffers (the page's), at most | 1,416 MiB | 27, 110 MiB |
| waits for the GPU in a frame | 4, to write a buffer: the 1 MiB one, two slots | none |
| sent, the first frame | 24,504 KiB | 7,264 KiB |
| sent, each frame after it | 3,092 KiB in 66 writes | 1,231 to 1,463 KiB in 129 writes (Chrome's count, Node's) |
| the frame read back in Chrome, both widths | every cell right, checksum `79af9645` | the same |

The slabs hold 25 MiB more than the buffers ask for: the slots let go while the GPU may still read them (3 MiB a
frame of the 64 buffers written twice, 1 MiB of the streamed one), and the end of a slab where the next large slot
did not fit. `cbs.c`'s numbers are the same as before (12 MiB in 3 slabs), and so are `pools.c`'s frame (`14ffc285`)
and `many.c`'s traces; `pools.c` sends 1,541 KiB a frame where it sent 1,482 (its ring of 256 KiB moves from slab
slot to slab slot).

The game, built from its folder (`tests/gfx/bioshock.sh`'s build) and run in Node, strict, on the virtual clock,
with `SW_D3D11_STATS=1`, on a session of our own: 3 seconds, Enter four times (a new game), then 20 minutes. The menu
is frame 3,000, before the new game loads; the level's surface is the end of the run:

| BioShock Remastered | before (`main`) | after |
|---|---|---|
| the module's memory at the menu | 1,852 MiB | 1,714 MiB |
| the module's memory at the surface | 3,677 MiB | 2,370 MiB |
| of it, the game's heap blocks (at most) | 1,697 MiB (1,869) | 1,697 MiB (1,869) |
| dynamic vertex and index buffers' own memory | 1,245 MiB for 81.3 MiB asked (1,363 buffers) | none |
| slabs | 144 MiB (constant buffers' slots, 550,132 of them unused) | 116 MiB in 29 (constant and dynamic buffers') |
| GPU buffers (the page's) at the end | 3,399, 1,392 MiB | 2,029, 118 MiB |
| waits for the GPU | none | none |
| sent a frame | 1,112 KiB in 123 writes | 1,108 KiB in 162 writes |

Of the 1,363 dynamic vertex and index buffers, 26 are written more than once; the others once. They were written
13.6 million times in 49,001 frames: 481,862 with `DISCARD`, 13.1 million with `NO_OVERWRITE`; 339 times a frame at
the surface, 1,481 in the frame with the most. What the 2,370 MiB are: the game's heap blocks 1,697 MiB; Direct3D
11's 130 (116 of slabs, 8 of tables, 5.6 of shaders' bytecode); no `VirtualAlloc` region or file mapping; textures,
155 MiB, are on the GPU only. The rest is in [memory.md](memory.md#what-fills-it-bioshock-remastereds-first-level-2026-12-19):
257 MiB of it was a range of addresses nothing used, which the heap has now (2,113 MiB in the level).
`tests/run.sh d3d11cbs` (Node, a default step) and `d3d11cbsgfx` (Chrome) check `dyn.c` as they check `cbs.c`.

### Small default buffers written many times a frame

A default vertex or index buffer had two slots of its own, which was enough for the many that are written once. Rise of
the Tomb Raider writes one of 64 bytes with `UpdateSubresource` three times or more in a batch, with draws in between.
The third write found both slots in use by words not sent yet, so the runtime sent the batch and waited for all of it:
twice a frame, 11.5 ms each on the first mountain. Since 2026-12-22 (`rt/windows/d3d11.c`, "default vertex and index
buffers that move to the slabs"):

- **It moves the first time it would wait.** A default vertex or index buffer of up to 64 KiB with no other use (no view,
  no stream output, no misc flag) then takes its slots from the slabs, as a default constant buffer does, and its own
  memory is let go two presents later. Buffers written once stay where they are. In Rise one buffer moves.
- **A limit.** At most 16 MiB of moved buffers' slots may be let go and still be in use by the GPU (`MOVED_MOST`). At that
  the runtime waits for the oldest batch among them, and only for that one.
- **A wait that is left** (a buffer above 64 KiB, or with another use) is for the batch that used the slot last, not for
  everything sent.

#### One copy of a buffer written once

Since 2026-12-24 a default buffer has one slot, not two. The first write that finds the GPU still reading it moves a small
vertex or index buffer to the slabs, as above; any other gets its second slot then (`more_slots`): new memory for two, a
new resource for the back end, and the old one let go as a destroyed buffer's is. Gothic 1 Remake, an Unreal Engine 5 game,
makes 13,602 default buffers in the first minutes of its world, 380 MiB by their sizes: they take 384 MiB of the module's
memory instead of 766, and as much less on the GPU. The runtime's line (`SW_D3D11_STATS=1`) says how many got a second slot;
`d3d11cbs` checks the number.

`fixtures/d3d11-many/moves.c` and `stays.c` check it for both widths (`tests/run.sh d3d11cbs`, `d3d11cbsgfx`): 416 writes a
frame with a draw after each, and no wait; a buffer of 64 KiB written 1,024 times in a batch, and the slabs stay at 20 MiB.
At Rise's ledge the game ran at 34.7 to 35.4 frames a second in five runs where it ran at 33.8 to 34.0; in two more, with
the Mac busy (load 5 to 6), at 32 and at 30 to 31. The GPU is busy 95 to 96 % of the time, so it is what limits the game there now.
The tab's footprint there was 3.5 to 4.1 GB in five runs of 150 s with this, against 3.5 to 3.9 before. In two runs it was
4.4 to 4.75 GB, and in one of 10 minutes it rose to 4.9 GB in the second minute. A forced collection of the page's
JavaScript heap gave 0.7 GB of that back at once; for the 8 minutes after it the footprint stayed at 4.05 to 4.13 GB. The
page allocates 175 MB a second in this scene, and its thread is almost never idle now (1 % of the time, 13 to 19 before).
That V8 collects later for that reason is a guess.

#### More than two slots

Two slots are too few for a buffer that shaders read through a view and that is written many times a frame: every second
write waited for the back end, and sent the batch for it. Since 2026-12-25 such a buffer gets twice as many each time a
write finds all of them in use (`more_slots`), up to 2 MiB of them (`SLOTS_MOST`): 32 slots of 64 KiB. At the limit it
waits for the slot used longest ago. A buffer of more than 512 KiB keeps its two. Dynamic buffers have the slots they
had. What it gave Gothic 1 Remake is in [gothic.md](gothic.md#the-speed). The runtime's line says how many times a buffer
got more than two. `stays.c` writes three buffers of 64 bytes with another use 16 times a frame each, and one of 64 KiB 64
times: with two slots a buffer its four frames wait 279 times to write a buffer, with more 64 times. Of the 16 a
frame that are left, one is the large buffer's, at its limit. What it costs: the GPU's buffer grows with the guest's
memory (the page makes it the same size), a buffer keeps its slots until it is released, and the limit is each buffer's:
nothing limits the sum over all of them.

#### Small buffers are parts of a slab from the start

An engine may make small buffers anew each frame for its small meshes, fill them when it makes them, draw once and let
them go. Unreal Engine 5 does: Gothic 1 Remake makes about 110 a frame of 12 to 48 bytes, 22 of them for indices and
the others for vertices that shaders can read too. Each was a GPU buffer made, asked for and destroyed, and a bind group that no later
frame could use again. It also makes 4 dynamic ones of 64 bytes a frame that shaders read, which had 1,024 slots of their own
each, 256 KiB. Since 2026-12-28 (`rt/windows/d3d11.c`, `in_slabs`):

- **Which ones.** A default or immutable buffer of up to 4 KiB (`SMALL_MOST`) and a dynamic one of up to 64 KiB, when it is only of
  vertices, of indices or read by shaders, in any mix: typed, raw or structured. No unordered access, no stream output,
  no indirect arguments. (Constant buffers, and dynamic vertices and indices, were there before.)
- **A view follows its buffer.** A table says of a view the slab's number and the element where the slot begins, and
  the bytes left where elements do not divide a multiple of 256. It is written again when the slot is another one.
- **A copy between two of them** can be a copy within one GPU buffer, which WebGPU refuses. The page takes it through a buffer
  of its own (`GPU_L_COPY_BUFFER`). Direct3D 12 allows such a copy too, and there the page had an error before.
- **Queries' answers** are 8,192 to a buffer, not one each. A query's place is used again once the GPU is done with it.

`d3d11typed` reads 24 such buffers side by side, writes a part of one, copies one into another and one into itself.
`d3d11cbs` draws with buffers that move to the slabs, and again with small ones (`--small`), which are there from the start.
What it gave is in [rendering.md](rendering.md#the-pages-garbage).

A frame of a game can be captured and drawn again without the game (`SW_GPU_CAPTURE`, `tools/gpu-replay.mjs`:
[rendering.md](rendering.md#a-frame-captured-and-drawn-again)), in Node and in the page, to measure what it costs each
back end. A capture holds the game's data: it stays in `out/`.

## Deferred contexts

`CreateDeferredContext` (and `CreateDeferredContext1` to `3`) makes a deferred context since 2026-12-18, where it
answered `E_NOTIMPL`. Any thread may record on one. Nothing it records reaches the GPU ring until the immediate
context executes the list (`rt/windows/d3d11.c`, at the end).

- **Recording.** Each method that draws, dispatches, copies, clears, updates, begins or ends a query, or sets state is
  written down with its arguments as the method reads them, and copies of the memory they point at: the arrays of
  buffers, views and samplers, viewports, rectangles, colours, boxes and `UpdateSubresource`'s bytes. Each object a
  call names is held until the list is released. A setter also changes the deferred context's own state, which its
  `Get` methods answer. A deferred context has a vtable of its own: `Deferred_<method>` where there is one, else the
  immediate context's method. The immediate context's methods are the same as before.
- **Map.** `Map` with `WRITE_DISCARD` gives memory of the list's own, and `WRITE_NO_OVERWRITE` after it in the same
  list gives the same memory. When the list is executed, what that memory holds is written as a `Map` with `DISCARD`
  and an `Unmap` of the immediate context would write it, so a buffer's write is reported as before
  ([above](#what-a-frame-sends-of-direct3d-11s-buffers)). `NO_OVERWRITE` with no `DISCARD` before it in the list, and
  any other map, answer `E_INVALIDARG`. `GetData` answers `DXGI_ERROR_INVALID_CALL`.
- **`FinishCommandList`** hands the calls over in a command list. With `RestoreDeferredContextState` the next list
  begins with the deferred context's state; without it, the state is cleared.
- **`ExecuteCommandList`** makes the list's calls on the immediate context, through the same methods, on the thread
  that calls it. The immediate context's state is cleared before and after, or kept when `RestoreContextState` asks.
  A list executed on a deferred context is written down like any other call.
- **A driver without command lists.** `CheckFeatureSupport(D3D11_FEATURE_THREADING)` still says `DriverCommandLists`
  false: the lists are made again on the immediate context, as Direct3D 11's runtime does for such a driver. So
  `UpdateSubresource` with a box, on a deferred context, reads its data moved by the box's place, as that runtime
  does. Its documentation tells apps to move the pointer back by as much; `pools.c` does.

The fixture is `pools.c --deferred` (`tests/run.sh d3d11pools`, `d3d11poolsgfx`). A second thread records each
frame's 3,072 squares on a deferred context, one list a frame, while the immediate context executes the frame
before. The ring is mapped with `DISCARD` first in each list. The immediate context's state is kept on odd frames
and cleared on even ones. Measured:

| | Immediate | Deferred |
|---|---|---|
| The frame read back in Chrome (SwiftShader), both widths | `14ffc285` | `14ffc285` |
| Sent the first frame, then a frame (`SW_GPU_VERIFY=1`, 0 writes missed) | 6,502 KiB, then 1,453.7 KiB | 6,498 KiB, then 1,443.5 KiB |
| Node, null back end, 60 frames of `pools32.exe`, two runs | 35.2 and 36.3 ms a frame | 36.1 and 36.4 ms a frame |

Not done: the calls are made again one by one on the thread that executes the list, as a runtime without driver
command lists does, so recording on other threads saves the immediate thread only the app's own work.
`ClearView` with rectangles, the hull, domain and stream output stages, and tiled resources do what the immediate
context does with them (nothing, or a line in the log).

## The shaders (SH)

### SH0: DXBC to WGSL

`tools/shader-prep.mjs` reads a DXBC container with an `SHDR` or `SHEX` chunk (shader models 4.0 to 5.0) as well as
a DXIL one, and writes the contract's two files for it. The translator is our own: `web/gpu/dxbc2wgsl.js` (its
command line `tools/dxbc-wgsl/dxbc2wgsl.mjs`), about 600 lines of JavaScript, DXBC straight to WGSL; naga validates what it writes when naga is on the `PATH`.

**Choosing the translator.** Measured on 2026-12-06 on the 240 containers then in the census's cache folder (the
release's 234 and six that Wine's runs wrote):

| Route | What it gave |
|---|---|
| vkd3d-shader 1.19 (`vkd3d-compiler`, LGPL-2.1-or-later): DXBC to SPIR-V, then naga to WGSL | vkd3d read all 240. naga's SPIR-V reader refused 173 of its modules: typed and structured buffers as texel buffers (112), `SPV_KHR_shader_draw_parameters` (21), `OpIsNan` (14), `PointSize` (11), an extended instruction (8), storage images without a format (4), geometry (2), a storage class (1). With vkd3d patched to declare buffers as storage buffers, the 112 became other refusals: integer additions of mixed signedness (48), NaN or infinite constants (about 30), the sample mask's type, UAV declarations |
| DXVK's DXBC compiler (zlib) | the same SPIR-V route into naga's reader; the compiler is part of DXVK, with no tool of its own. Not tried |
| our own, DXBC to WGSL | all 232 shaders that are not geometry shaders translate; naga validates every one; Chrome makes a pipeline of every one its adapter's limits allow; a compute fixture's 256 results are Direct3D 11's |

Each refusal of the SPIR-V route is a rewrite of SPIR-V words before naga, and the list did not get shorter as it
was worked down. DXBC's flow control is structured (`if`, `loop`, `switch`, `break`, `continue`), as WGSL's is, so a
direct translation is short, and it needs no native tool: nothing for `pisco`'s kit to carry, and it can run in the
page. vkd3d's disassembler (`vkd3d-compiler -b d3d-asm`) was kept as a reference while writing it; it is not used.

**How it translates.**

- Registers (`r`, `v`, `o`, `x`) and the rows of a table (`icb`,
  [spec/shaders.md](spec/shaders.md#a-table-of-constants)) are `vec4<u32>`, as the bytecode is typeless; each
  instruction reads its operands as `f32`, `i32` or `u32` by `bitcast`. Float immediates are literals; a NaN or an
  infinity is `_bf(<bits>)`, a function call, because Tint refuses a constant expression that is not finite, and so are the
  literals of an instruction WGSL would evaluate while compiling (1/0, the root of a negative).
- The body is `fn run()`; `main` copies the stage's inputs into registers, calls it and builds the outputs.
- Vertex inputs are at their signature register as location. A vertex shader's outputs and a pixel shader's inputs
  are at their register too, one `vec4` each: `u32` or `i32` and `flat` if an element of the register is an integer.
- No flip: Direct3D's and WebGPU's clip space both have y up and depth 0 to 1, and both put the framebuffer's
  origin at the top left. `SV_Position` read by a pixel shader gets `w`, not WGSL's `1/w`.
- `discard` is WGSL's (a demote, so derivatives keep working); derivatives' uniformity is not enforced
  (`diagnostic(off, derivative_uniformity)`), as Direct3D does not.
- A texture is `texture_depth_*` only if it is compared (`sample_c`, `sample_c_lz`, `gather4_c`); a sampler is a
  `sampler_comparison` then.
- Structured and raw buffers are `array<u32>`, `array<atomic<u32>>` when an atomic touches them; signed minimum and
  maximum and compare-exchange are loops of `atomicCompareExchangeWeak`. Thread group memory the same.
- `ftoi` and `ftou` give Direct3D's results (NaN to 0, out of range to the ends; WGSL's stop at the last float
  inside the range). `udiv` by 0 gives all ones, as Direct3D does. `min`, `max` and `saturate` of a NaN are
  Direct3D's too. The values the WGSL promises, and the check that measures them against a reference interpreter
  of the bytecode, are [docs/spec/shaders.md](spec/shaders.md).

Not translated (the translator says why): geometry, hull and domain shaders (WebGPU has none of those stages),
subroutines, UAV counters (`Append`, `Consume`, `IncrementCounter`), shader model 5.1, doubles, `lod`, 1D texture
arrays. None of them is in ezEngine's cache but the geometry shaders. Indexed inputs and outputs (`dcl_indexRange`)
are arrays, and `SV_ClipDistance` is WGSL's `clip_distances` (docs/spec/shaders.md). Approximated, and named in the
JSON's `notes`: `EvaluateAttributeAtSample` and `EvaluateAttributeAtCentroid` read the attribute as interpolated
(WGSL has no such functions), `SV_PrimitiveID` reads 0, a multisampled 2D array is read as its first layer,
`SV_CullDistance` is dropped, and so is `SV_ClipDistance` on a device without `clip-distances`.

**ezEngine's cache** (`tests/run.sh dxbc`):

| Stage | Files | Different | Translated, naga valid | Pipelines in Chrome (SwiftShader) |
|---|---|---|---|---|
| pixel | 160 | 126 | 126 | 119; 7 bind 17 sampled textures, over the adapter's 16 |
| vertex | 56 | 41 | 41 | 41 |
| compute | 16 | 16 | 16 | 15; one has 32 x 32 threads, over the adapter's 256 |
| geometry | 2 | 2 | not translatable: WebGPU has no geometry stage | |

**The test.** `tests/run.sh dxbc` compiles our HLSL (`fixtures/dxbc`) with the release's `d3dcompiler_47.dll` under
Wine (`tools/dxbc-wgsl/hlslc.c`), translates it and the cache, and validates every WGSL with naga. In headless
Chrome it makes each one into a pipeline (a pixel shader behind a vertex shader that writes its inputs) and runs
`cs_ops.hlsl`, 67 results of arithmetic, conversions, bit operations, flow control, thread group memory, atomics, raw
buffers and a texture array's loads, samples, offsets, gathers and size: its 256 words must be what Direct3D 11 wrote
under Wine (`fixtures/dxbc/cs_ops.expected`, `tools/dxbc-wgsl/record.sh`; the 20 words of float arithmetic within
2^-10, as `sin` and `log` differ between GPUs). It is skipped without the release's zip.

**What the DX line needs to know.** The JSON has dxil2spv's fields and a few more:

- A vertex shader's outputs are declared `@interpolate(perspective, center)` (floats) or `@interpolate(flat)`. WebGPU
  wants a pixel shader's inputs to match exactly, and only the pixel shader knows (centroid, `noperspective`,
  `nointerpolation`). Its JSON lists `varyings` (`semantic`, `index`, `location`, `interpolation`); a pipeline's
  vertex shader is made with each `@location(n) @interpolate(...)` replaced by the pixel shader's. A vertex
  shader's JSON lists its `outputs`.
- `SV_VertexID` and `SV_InstanceID` are WebGPU's `vertex_index` and `instance_index`, which count the base vertex
  and the first instance; Direct3D 11's do not (`BaseVertexLocation`, `StartInstanceLocation`). As for DXIL. (Since
  2026-12-22 the back end draws without them: docs/spec/shaders.md#the-number-of-a-vertex-and-of-an-instance.)
- A storage texture is declared with a format the translator picks from its return type (the resource's `format`
  in the JSON: `rgba16float`, `rgba8unorm`, `rgba32uint`, or `r32*` when it is read); WebGPU wants the view's
  format there, so the back end rewrites that declaration.
- A UAV texture an atomic touches (ComputeShaderHistogram's `InterlockedAdd` on a `RWTexture2D<uint>`) is
  `array<atomic<u32>>`, its texels one word each, x fastest, then y, then the layer (`texels: true`), with its size
  (width, height, layers) as a `vec4<u32>` uniform at `@group(3) @binding(64 + r)` (kind `uavsize`).
- A typed `Buffer<T>` is read four words an element (a 32-bit four-component view); a typed UAV buffer one word.
- Limits to ask the adapter for: 17 sampled textures in one stage (seven pixel shaders) and 1,024 invocations a
  workgroup (32 x 32).
- `texture_2d<f32>` sampled with a `sampler` makes a layout with filterable floats (`layout: 'auto'`): a 32-bit
  float or depth texture bound there needs `float32-filterable` or an explicit layout.

### SH1: the image carries its shaders

A recipe names the places in the app's files that hold shaders (docs/spec/recipe.md#shaders):

```toml
[shaders]
translate = ['C:\ezEngine\Output\ShaderCache\DX11_SM50']
```

`pisco build` runs `tools/shader-prep.mjs` on the extracted files under those places. The result goes into the
image's `shaders` layer: `shaders/<digest>.wgsl` and `.json` in the folder of the app's exe, where a `[warmup]`'s
shaders also go. The result is cached by the tools' digests and the files' digests. `shader-prep` reads every
file and keeps the DXBC and DXIL containers in it, so ezEngine's `.ezShaderStage` files need no unpacking.

For `recipes/ez-mesh-render`, `--files-only`: 234 DXBC containers in 574 files, 183 translated, 2 not translatable
(the geometry shaders), 0 failed, in 7.9 s. The second build takes them from the cache. A place that matches no
file is an error.

The shaders the app compiles at run time are SH2's, below.

### SH2: shaders compiled at run time

MeshRenderSample compiles its two sample shaders with `D3DCompile` when it starts; they are not in the release's
cache, so no image has their WGSL. With Microsoft's `d3dcompiler_47.dll` lifted with the app, `D3DCompile` gives
real DXBC (shader model 5.0), and the GPU back end translates it when it first sees it.

- **The bytes were already there.** `d3d11.c` keeps a copy of each shader's bytecode from `CreateVertexShader`,
  `CreatePixelShader` and `CreateComputeShader`, and every `R_PSO` record carries its shaders' whole containers
  (as Direct3D 12's do: `D3D12_SHADER_BYTECODE`, pointer made an offset into the record). The ring did not change.
- **The translator moved** to `web/gpu/dxbc2wgsl.js`, with no Node module in it, so the page and Node's host load
  it. `tools/dxbc-wgsl/dxbc2wgsl.mjs` is its command line; `tools/shader-prep.mjs` gives the same bytes as before
  (the release's 183 shaders, compared file by file). `tools/web-export.mjs` exports it, as `backend.js` imports it.
- **The back end** (`backend.js`, `shader(digest, bytes)`): when `shaders/<digest>.wgsl` and `.json` are not there
  and the container is DXBC with `SHDR` or `SHEX`, it translates the container and uses the result as it would the
  files. It says so once a shader: `gpu: shader <digest> translated at run time (<ms> ms)`. A translation that
  throws is logged and the shader draws nothing, as one without files did. (Since 2026-12-26 the page translates first and
  asks for the files only where it cannot: [rendering.md](rendering.md#what-it-does-now).) DXIL is still translated ahead of time
  only (dxil2spv and naga are native tools). Direct3D 12's pipeline states carry their blobs the same way, so a
  DXBC shader there is translated too.
- **Node's null back end** (`null.js`) translates such a shader as well, so a run in Node fails on a shader the
  translator cannot take instead of counting it as missing.

**Measured.** `tests/run.sh rtshaders` (`tests/gfx/runtime-shaders.sh`): `fixtures/d3d11-runtime` draws with three
of the release's DXBC shaders, taken from its zip's cache when the test runs (a vertex shader from `SV_VertexID`, a
pixel shader that writes its texture coordinates, one that samples a texture); no Wine is needed. In Node the null
back end translates the three. In Chrome (SwiftShader), run once with their WGSL made by `shader-prep` and once
without `shaders/`: the second run translates all three in the page (3.3, 0.3 and 0.4 ms), and the frame read back
(checksum `7ba6e98d`) and the session's shot are the same, byte for byte. In Node, the release's 183 translatable
shaders take 1.05 s in all, a median of 0.55 ms and at most 97 ms for one.

## Working in parallel

The lines touch different files: DX `rt/windows/d3d11.c`, `dxgi_swapchain.c` and `web/gpu/`, SH `tools/`, MEM `fixtures/memory64` and
the hosts' memory set-up, AU `rt/gdk/`'s audio, LF `crates/lifter`. They meet in `rt/kernel32.c` (EZ1 and MEM2),
the base's `provides` list and the docs each pull request edits. The machine this was planned on has 4 cores and 8
GB, so only one large lift and compile runs at a time; the fixtures are small.

## Toward the first frame (EZ2)

EZ1 and EZ2 are done. MeshRenderSample, built as wasm64 (its Dev build reserves the low 4 GiB; see MEM3 under
[Progress](#progress)), runs strict in Node and draws its torus and sphere in headless Chrome as under Wine. Its own
two shaders are compiled by the lifted `d3dcompiler_47.dll` and translated by the page (SH2). Its module is 106.7 MB
of wasm and builds in about 25 minutes on 4 cores and 8 GB. The virtual clock moves when a thread sleeps, and
ezEngine's three worker threads sleep in their wait loops, so its startup takes hundreds of virtual seconds
(`Startup Engine (3906 sec)`). The run is still the same each time. What it needed, step by step:
[folded](folded.md#ezengine-ez1-ez2).

## What Asteroids and Testing Chambers import (EZ3, first part)

A census of `AsteroidsGame.exe` and `ezPlayer.exe` against `base/windows-x64:1` named 27 functions nothing
answered. They are answered now, without building either image (each takes the machine for most of an hour):

- **The registry** (fmod): `RegOpenKeyExA`, `RegQueryValueExA`, `RegCloseKey`,
  `RegEnumKeyExA`, `RegQueryInfoKeyA`. The 32-bit runtime's registry moved to `rt/windows/registry.c`, so a 64-bit
  app reads the base's and the recipe's `[registry]` too; an `HKEY` is pointer-sized there. A key's subkeys are
  the keys of the values below it.
- **XInput** (`ezGameEngine.dll`), `rt/windows-x64/xinput.c`: `XInputGetState` reads controller 0 from the host's
  first gamepad, the block GameInput reads (`rt/pad.c` opens it once for all), as XInput's buttons,
  triggers and sticks; without a gamepad, or for controllers 1 to 3, `ERROR_DEVICE_NOT_CONNECTED`.
  `XInputSetState` accepts a vibration and plays nothing. Nothing loads XInput by name, so it has no module handle.
- **The CRT**: `_open`, `_wopen` and `_close` (zlib's `gzopen`), with descriptors from 3 up that `_read`, `_write`,
  `_lseeki64` and `_fdopen` now take; `freopen`, `freopen_s`, `tmpnam`, `tmpfile` (Lua, Tracy, ezTexture);
  `system`, `_popen` and `_pclose` fail as with no command processor; `rand` and `srand` are MSVC's generator;
  `_crt_at_quick_exit` registers nothing that would run.
- **kernel32**: `GetDriveTypeW` (C: is fixed), `PeekNamedPipe` (no pipe exists), `SetThreadAffinityMask`,
  `SystemTimeToTzSpecificLocalTime` (UTC is the local time, as elsewhere in the runtime).
- **ole32's `CLSIDFromString`** reads `{xxxxxxxx-...}`; anything else is `CO_E_CLASSSTRING`. **shlwapi's ordinal
  12** is `SHCreateMemStream`: an `IStream` on memory (DirectXTex in `ezTexture.dll`). **ws2_32's `WSAIoctl`**
  answers `FIONBIO` and `FIONREAD` and fails the rest with `WSAEOPNOTSUPP`.
- **`D3DReflect`** (`ezShaderCompilerHLSL.dll`), `rt/windows-x64/d3dreflect.c`: an `ID3D11ShaderReflection` on a
  DXBC container, its constant buffers, variables and types as objects with Direct3D's vtables, at 64-bit
  Windows' layouts. `rt/windows-x64/dxbc_reflect.h` reads RDEF, the signatures (ISGN, OSGN, PCSG and their
  shader model 5.1 forms), SHEX's version and thread group, STAT and SFI0, as Wine's d3dcompiler does.

The check: every cached shader of the release carries, after its bytecode, what `ezShaderCompilerHLSL` made of
Microsoft's `D3DReflect` (resources, constant buffer layouts, vertex inputs). `tests/d3dreflect.c` runs the same
steps on what `dxbc_reflect.h` reads: all 234 shaders give the same bytes (1,762 resources, 3,943 constants, 145
vertex inputs; `tests/run.sh d3dreflect`). A container made in the test checks the fields ezEngine does not keep.
With rows and columns swapped in the reader, the check fails at the first shader with a vector. A shader
`tools/hlsl-prep.mjs` compiles is DXIL (dxc), which has no RDEF, so this `D3DReflect` refuses it. An image
that lifts Microsoft's `d3dcompiler_47.dll` (EZ2) uses that DLL's own `D3DReflect` instead.

## Raw input (EZ3, input)

ezEngine's `ezInputDeviceMouseKeyboard_Win` (`Code/Engine/Core/Platform/Win/InputDevice_Win.cpp`) registers the
keyboard (page 1, usage 6, `RIDEV_NOHOTKEYS` or 0) and the mouse (usage 2) with no target window. It reads keys
only from `WM_INPUT`: `GetRawInputData` asked for the size with no buffer, then for the record, which must be
that size. A key's slot comes from `MakeCode` and `RI_KEY_E0`; `RI_KEY_BREAK` says it is up. The mouse's motion
comes from `WM_INPUT` too (`lLastX`, `lLastY`, relative). Its buttons come from `WM_LBUTTONDOWN` and the others
(the engine's compatibility mode is on), its position from `WM_MOUSEMOVE`, the wheel from `WM_MOUSEWHEEL`, and
text from `WM_CHAR`.

Before, `RegisterRawInputDevices` answered TRUE and nothing was ever sent, and the 64-bit runtime sent no input
messages at all. Now `rt/windows-x64/desktop.c` turns `rt/input.c`'s events (the page's, a session's) into
messages when the window's queue is read (`rt/gdk/window.c` calls it; the Xbox runtime does not have it):

- a `RAWINPUT` record for each key, motion, button or wheel turn of a usage the app registered: a 24-byte header
  (type, size, device, `wParam`), then `RAWKEYBOARD` (40 bytes in all) or `RAWMOUSE` (48). The scan code is the
  `MakeCode`; an extended key (arrows, right Ctrl and Alt, the keypad's Enter and /) has `RI_KEY_E0`. The record
  goes as `WM_INPUT` (`RIM_INPUT`, its handle in `lParam`) to `hwndTarget` or the window in front.
  `GetRawInputData` gives `RID_INPUT` or `RID_HEADER`, the size with no buffer, `ERROR_INSUFFICIENT_BUFFER` for a
  buffer too small, `ERROR_INVALID_HANDLE` for an old or wrong handle. The last 256 records are kept.
- then the legacy message, unless the usage was registered with `RIDEV_NOLEGACY`: `WM_KEYDOWN`, `WM_KEYUP` and
  their `SYS` forms with Windows' `lParam`, `WM_MOUSEMOVE`, the button messages and `WM_MOUSEWHEEL`. The keys and
  buttons they report are those down as of that event.
- `TranslateMessage` of a `WM_KEYDOWN` that makes a character posts `WM_CHAR` (of a `WM_SYSKEYDOWN`,
  `WM_SYSCHAR`), with the key's `lParam`, first in the queue, so it comes right after its key. The character is
  `rt/input.c`'s `input_char_of`, the table the 32-bit runtime already used (a US keyboard, Caps Lock off, no dead
  keys, Num Lock on), as Windows' `kbdus` table has it: Shift picks the upper row; Ctrl makes a letter its control
  code, `[` `\` `]` 27 28 29, Shift+6 30 and Shift+- 31; Esc, Backspace, Tab, Enter and Space have theirs, Ctrl+Enter
  10 and Ctrl+Backspace 0x7F; the keypad makes its digits and `*` `+` `-` `.` `/`, with their virtual keys
  (`VK_NUMPAD0`.., `VK_MULTIPLY`..). Shift and Ctrl are read as of the key's event, not as of the call: a session can let go of Shift
  before the app reads the key. It returns nonzero for the four key messages, as the documentation says. With
  `RIDEV_NOLEGACY` there is no `WM_KEYDOWN`, so no `WM_CHAR` either.
- `RIDEV_REMOVE`, `RIDEV_PAGEONLY` and `RIDEV_EXCLUDE` are kept as Windows keeps them. The cursor starts at the
  window's centre; the mouse's motion and `SetCursorPos` move it, and `GetCursorPos` reads it.

`fixtures/rawinput` registers as ezEngine does and prints each message it gets while a session plays: A, Up,
right Ctrl, Alt; Shift+A, 1, Space, Enter, Backspace, Esc, F1, Ctrl+C, Ctrl+Enter, Ctrl+Backspace, Ctrl+[, the
keypad's 7 and +, Alt+X; a motion, two clicks, then Q, after
which it asks for keys without legacy messages and removes the mouse. In Node, strict, on the virtual clock, it
prints 55 `WM_INPUT` records, 57 legacy messages and 15 characters, the same twice (`tests/run.sh rawinput`).
`expected.txt` was checked by hand against the Win32 documentation, not made under Wine: the oracle's player is
not paced by frames, so a motion would split into other steps. The character lines were checked against the pages
of `WM_CHAR` (wParam the character, lParam the key's; Backspace 0x08, Enter 0x0D, Esc 0x1B), `WM_SYSCHAR` (Alt+X:
`x`, 0x78, with lParam's bit 29) and `TranslateMessage` (only a key going down makes one): A 0x61, Shift+A 0x41,
1 0x31, Space 0x20, Ctrl+C 0x03, Q 0x71, and none for Up, right Ctrl, Alt, Shift, left Ctrl, F1, a key going up,
or the A pressed after `RIDEV_NOLEGACY`. The new key lines (Shift 0x2A, left Ctrl 0x1D, F1 0x3B, and the rest)
were checked against the scan codes of a US keyboard, as the first ones were. The session names Backspace
`BackSpace`, its X keysym, which the session reader now knows, and the keypad's keys `KP_7`, `KP_Add` and the
rest. Ctrl+Enter 0x0A, Ctrl+Backspace 0x7F, Ctrl+[ 0x1B, the keypad's 7 0x37 (`VK_NUMPAD7` 0x67) and + 0x2B
(`VK_ADD` 0x6B) were checked against `kbdus` and the virtual-key codes page. The 32-bit `TranslateMessage` now
also returns nonzero for any of the four key messages, as the 64-bit one does.

Not done, and not needed by Asteroids as far as its source shows: Num Lock off (the keypad as arrows), Pause (`RI_KEY_E1`) and Print Screen's two-key forms, `GetRawInputBuffer`,
`GetRawInputDeviceList`, `GetRawInputDeviceInfo`, `GetRegisteredRawInputDevices`. Asteroids' image was not built
for this change (it takes most of an hour), so `start.json` has not been played on it yet.

## What Testing Chambers imports from the UCRT (EZ4, first part)

`pisco census` of `ezPlayer.exe` with `recipes/ez-testing-chambers` named 14 functions of the Universal C runtime
that nothing answered. They are answered now, again without building the image:

- **Files by wide name** (api-ms-win-crt-filesystem): `_wremove`, `_wrename`, `_wrmdir` and `_wchdir`, their
  UTF-16 names as UTF-8 as the kernel32 W functions take them. The narrow `_rmdir` and `_chdir` came with them,
  and `remove` and `rename` now set errno as the UCRT maps the system's errors (ENOENT, EACCES, EEXIST, ENOTEMPTY,
  else EINVAL). `_wchdir` and `_chdir` move the current folder to a folder that is there, as `SetCurrentDirectoryW`
  does (`vfs_chdir` in `rt/vfs.c`): names with no drive start there afterwards.
- **`fgetwc` and `fputwc`**: two bytes a character in a stream opened with `b`, one in a text stream through the
  "C" locale (above 255, `fputwc` fails with EILSEQ). `getwc` and `putwc` are the same functions now.
- **The time names** (api-ms-win-crt-time, msvcp140's `time_get` and `time_put`), `rt/ucrt_time.c`: `_Getdays` and
  `_Getmonths` (`:Sun:Sunday:Mon:...`), `_Gettnames` (one `__lc_time_data` block with its strings, so one `free`
  frees it: 43 narrow names, the calendar type, a reference count, the 43 wide, `en-US`), their `_W_` forms, and
  `_Strftime` and `_Wcsftime` with the block given or the "C" locale's. As the UCRT's, the narrow ones use the
  block's wide names, and in the "C" locale `%c` is C99's `%a %b %e %T %Y`; a locale's `%c`, `%x`, `%X` and `%r`
  expand its pictures (`dddd, MMMM dd, yyyy`). `strftime` and `wcsftime` of the UCRT go through the same code.

The check is `fixtures/ucrt` (`tests/run.sh ucrt`): a mingw x64 program that calls each through the API sets. Its
183 lines under Wine's ucrtbase (5 dates, 8 formats, data of its own, the file calls and their errno) are what it
prints in Node, strict. The census now ends `4971 imports: 607 base, 4364 lifted with the app`: none missing.

### Testing Chambers started (EZ4)

The image (wasm64, `split = 32`) took 44 minutes to build with `JOBS=1` (resumed once, after the two-hour limit on a
background command). Run strict in Node it printed nothing and used no CPU. A Node report (`node
--report-on-signal`, then `SIGUSR2`) gave the app thread's stack: `main`, `rt_thread_new`, `pthread_mutex_lock`,
waiting on `rt_wait_lock` before any thread but the first existed. The image has 12,923 imports, counting the
plugins' (Asteroids has 3,394); the runtime's tables in `rt/process.c` held 8,192, and the rest were written over
the statics after them, the lock among them. The tables now hold 32,768, and an image with more stops with a
message.

Then it loads its plugins and reads its FMOD configuration (`Mode = 5.1, Channels = 32`), and stops at
`fxsave` in `fmod.dll` (RVA `0xc0f99`): FMOD reads `MXCSR_MASK` from the saved area. The lifter knew `fxsave` and
`fxrstor` only in a kernel's image; programs get the same call now (`rt/cpu.h`'s `fxsave`,
mask `0xFFFF`). The other 160 instructions the lifter leaves out of Testing Chambers are AVX-512 behind a
`cpuid` test (ours reports none), port I/O and a few `rcr` forms in data read as code.

### FMOD's memset (LF3)

Then the run stopped at `indirect call or jump to 0x13903978, which is no lifted function`, in `fmodstudio.dll`'s
`memset` (RVA 0x1037f0, from the static C runtime). For 16 bytes or fewer it jumps through a table of 17 offsets
from the image base, in `_RDATA`:

```
cmp r8,0x10; jbe 0x103900            (at the function's start)
0x103900: mov rdx,r9; lea r9,[__ImageBase]; mov eax,[r9+r8*4+0x1752c0]; add r9,rax; add rcx,r8; mov rax,r11; jmp r9
```

The sum lands in the base register, not in the one the entry was loaded into, so the lifter did not see a table.
Cases 0 to 15 still ran, because each starts after a `ret` and its padding and had been taken for a function; case
16 follows a `ret` with no padding. The lifter now also takes `add T,X; jmp T` with X loaded from `[T+I*4+rva]`
(T the image base). The bound is the `jbe` into the table's block, as before. `fixtures/switch` has the form as
`sw10`, with the table in `.rdata`; in Node all ten checks pass (`tests/regress.sh switch`). `fmod.dll` has the same `memset` (RVA 0x1237f0). No other module has it: they
use the C runtime's DLLs.

All 41 modules lifted alone, with `LIFTER_LIST_JMP=1` (a jump counts once in each function that holds it; the
whole program's lift has 914 too):

| Module | Before | After | | Module | Before | After |
|---|---|---|---|---|---|---|
| Jolt | 710 | 710 | | Lua | 5 | 5 |
| freetype | 51 | 51 | | vcruntime140 | 5 | 5 |
| AngelScript | 25 | 25 | | d3dcompiler_47 | 5 | 5 |
| zstd | 20 | 20 | | vcruntime140_1, msvcp140 | 4 each | 4 each |
| fmod | 18 | 17 | | ozz, Recast, ezRendererDX11, ezAngelScriptPlugin | 3 each | 3 each |
| RmlCore | 13 | 13 | | fmodstudio | 3 | 2 |
| ezFoundation | 9 | 9 | | 24 others | 1 or 2 each, 30 | 30 |

914 before, 912 after; tables 4,115 and 4,117. The 869 different jumps left were sorted by the last instruction
before the jump, in its function, that writes the jump's register:

- 715 read a pointer from a global. 698 of them are Jolt's: `mov rax,[Allocate]; jmp rax`, its allocator's hooks.
- 88 read a pointer from memory through a register: a virtual method, a member, a callback or a saved
  pointer on the stack. One reads an array
  of 61 function pointers in `ezVisualScriptPlugin.dll`; every entry is a lifted function.
- 15 copy a register, a pointer argument (`mov rax,rdx; jmp rax` in the runtime's unwinding thunks, zstd's
  callbacks).
- 47 are the first instruction of their function: Control Flow Guard's dispatch (`jmp rax`) and a thunk that jumps
  to an argument.
- 4 are in a chunk of a function MSVC split, after the epilogue; the parent loaded the register before it jumped
  there.

None is a switch. `tools/check-tables.py` finds 0 wrong and 0 missing cases in each of the 41 modules, which
include `d3dcompiler_47.dll` and LF1's 17 DLLs. Only `fmod.dll` and `fmodstudio.dll` lift to other C, and only in
`memset`.

### Flags into a chunk (LF4)

Then Testing Chambers asserted: `PopBack ... trying to pop 4294967288 elements`, in ezFoundation's
`ezStringBuilder::ReplaceSubString` (RVA 0x391640). MSVC shrink-wraps the function: the code that saves r14 is a
chunk with a `.pdata` entry of its own, its unwind information chained to the function's, and the function enters
it after a compare whose flags the chunk reads:

```
cmp ebp,r12d; jne chunk
chunk: mov [rsp+0x70],r14; jbe 0x3917f0
```

Every `.pdata` entry is a lifted function, and a jump to one is a call. A lifted function's flags are a local that
starts at zero, so the chunk's `jbe` saw CF and ZF clear and took the path for a longer string: it asked to pop
4 - 12 elements, 4294967288 as unsigned. The lifter now finds the entries whose code may read a flag before it
writes it (a call, a return or a jump through a pointer ends a path; a jump into another entry reads what that entry
reads, so the set grows until it holds). Such an entry starts from the flags in the Cpu (`c->jf`, a field of `rt/cpu.h`'s Cpu), and a jump to it
from another function, conditional or not, or a run into it, stores them there first. A call passes none.

Putting the chunk's code back into its parent would also work where one function jumps there. It was not done: a
`.pdata` entry cuts functions everywhere else in the lifter (LF1 and LF2's chunks rely on it), a chunk can be
reached from a chunk (fixture `fl2`), and the store changes two kinds of line only.

In the 41 modules lifted alone (`LIFTER_LIST_FLAGS=1` lists the entries): 1,125 of 325,660 functions start from
`c->jf`, 298 of them reached by a jump that passes the flags; the other 827 are chunks whose parent holds their code
and runs on into it. 2,185 jumps store the flags: 398 conditional, 1,787 a `jmp` or a run into the entry. 22
of the modules have such a jump; ezTerrainPlugin has 916 (`comiss xmm1,xmm0; jmp chunk` ... `chunk: seta al`, an
inlined compare repeated). The C differs only in those lines (3,310 of 19.1 million); with them taken out, every
module's lines are the same as before. The lift takes as long (37 s for the 41, 5.4 s for `d3dcompiler_47.dll`).

`fixtures/switch` has the shape three times: `fl1` enters its chunk by a `jne` (the `jbe` above), `fl2` by a `jmp`
to a chunk that jumps on to another chunk (a `jl`), `fl3` by a `jmp` after a `comiss` (a `seta`). In Node, lifted
before the change, the three fail; after it, all 13 checks pass (`tests/regress.sh switch`).

### A loop across chunks (LF5)

Then Testing Chambers stopped in headless Chrome on an Apple M1 while it loaded its scene: `RangeError: Maximum
call stack size exceeded`, the wasm stack repeating `f_1155427c → f_11554268 → f_11554290 → f_1155427c`. Node's
64 MB stack got through. The three are ezCore.dll's RVAs 0x25427c, 0x254268 and 0x254290, blocks of one loop in
`ezGeometry::ComputeFaceNormals` (0x254230 to `inc edi; cmp edi,esi; jl 0x254230` at 0x254294), a ladder of
`comiss; jbe; movaps; jmp` that keeps a bounding box. The function is four exception-table entries: 0x2541a0 to
0x2541d4, and three whose unwind information is chained to it (0x2541d4, 0x2542cd, 0x25438c). The loop is in the
second.

Every exception-table entry was a lifted function, and the code of each ended at its range. The first entry's
code runs on into the second, so the lifter decoded the loop as part of it; each `jmp` there (to 0x254268,
0x25427c, 0x254290) left the first entry's range and made its target an entry, which then cut the loop into three
functions. A jump to an entry is a call and a return (wasm has no tail call there), so each turn of the loop nested
three calls.

The rule now: a family of entries (one whose unwind information is not chained, and the entries chained to it) is
one function. Its root is the entry; it holds every range of the family, so a jump between its chunks is a `goto`.
A chained chunk's start is no entry unless something else names it (a call, a pointer in data, an export, a jump
from another function), or no code of its family reaches it (76 in the 41 modules, 55 of them in
`d3dcompiler_47.dll`: the ones looked at are an `int3` of padding or a jump table, each with an exception-table entry
of its own, or code no path the lifter followed reaches). Such an entry holds the family's ranges too, so a loop it runs into stays in it; its C may repeat the
family's (`d3dcompiler_47.dll`'s chunk at RVA 0x32c18a is 11 bytes, `mov ecx,[rbp+0x3e8]; jmp` back into its
function, and 696 KB of C, in parts). A jump table in a family is still read against the code of its own
range, as when each chunk was a function: in `d3dcompiler_47.dll` the code just before a chunk in address order
was another chunk's, and its compare bounded a table at 2 instead of 9 and its `lea` made two switches share their
cases, until the view was cut to the range and to the code that runs into the jump. A catch's continuation in a
chunk is a landing pad of the function. `split_body` cuts a merged body over 128 KB as any other.

Testing Chambers' 41 modules, each lifted alone, before and after:

| | Before | After |
|---|---|---|
| functions | 325,660 | 255,886 |
| entries inside a family other than its root | 69,864 | 90 |
| instructions decoded (a run-on decoded again by each entry) | 14.1 million | 8.6 million |
| C | 594 MB | 375 MB |
| switches in the C (one jump in several functions counts in each) | 4,117 | 1,443 |
| different switches; different `jmp reg` left | 1,430; 869 | 1,430; 869 |
| entries that start from the Cpu's flags (LF4); jumps that store them | 1,125; 2,185 | 9; 6 |
| the lift, the 41 one after another | 21.1 s | 14.2 s |

The 41 modules have 43,988 chained chunks in 15,636 families. ezCore.dll alone: 20,271 functions before, 17,342
after; 2,932 entries inside families before (2,207 chunks' starts and 725 other addresses), 3 after; 0x254268,
0x25427c and 0x254290 are no functions, and the loop is labels and `goto`s in `f_115541a0`. Its largest family is
47 KB of C. The largest merged body of the 41 is a family of `d3dcompiler_47.dll`'s (RVA 0xa4480), 703 KB of C,
written as 12 parts; no body over 128 KB has landing pads (those are not cut into parts). `tools/check-tables.py`
finds 0 wrong and 0 missing cases in each module. The 9 entries LF4 still marks are in `d3dcompiler_47.dll` (4,
the only module where a jump still stores the flags, 6 times), ezTexture (2), RmlCore, freetype and ezCore (1
each), most of them chunks no code of their family reaches.

`fixtures/switch` has the shape as `lp1`: its first chunk holds the loop's head and runs on into the second, every
turn jumps from the second chunk to the middle of a third far away and back to the middle of the second, and the
back edge crosses the second chunk's start. Lifted before the change, a million turns overflow Node's stack
(`RangeError`); after it, they pass, with the result of the same loop in C. `fl1` to `fl3` now lift as one function
each and pass no flags; `fl4` keeps LF4's path, a jump after a compare to an entry of another function. 38 functions
before, 27 after; all 15 checks pass (`tests/regress.sh switch`).

For other 64-bit Windows titles this changes what chained unwind information says and nothing else: MSVC's
chunks are lifted with their functions, and an address in a chunk is no longer a function the runtime can enter
unless something above names it. An indirect jump the lifter did not resolve that lands on a chunk's start would
now stop with `no lifted function`, where it ran before; the 869 `jmp reg` left in the 41 modules are the same
jumps before and after, and LF3 found none of them a switch.

## Asteroids' first frame on the GPU (DX3)

Asteroids as wasm64 ran in headless Chrome and drew black. Its frame needed six things of the back end
(`web/gpu/backend.js`) and two of `rt/windows/d3d11.c`. Measured on SwiftShader, the WebGPU CI and these runs
use.

- **A depth buffer read as a float texture.** ezEngine reads its 1280x720 depth (`D24_UNORM_S8_UINT`) through an
  `R24_UNORM_X8` view as `Texture2D<float>`, with a filtering sampler. WebGPU binds depth only as `texture_depth_*`,
  or as an unfilterable float texture with no filtering sampler. WebGPU refused 10 bind groups, and each took its
  command buffer with it. Two designs were weighed. The translator could emit `texture_depth_2d`, but the
  bytecode does not say depth; only the view does, at bind time, and shaders are made once per digest. So the back
  end does it at bind time instead: where a translated shader has `texture_2d<f32>` and the view is of a depth
  texture, it binds an `r32float` copy (`r16float` without `float32-filterable`). A small render pass makes the copy
  from the depth aspect, again only when the depth was written since. Draws that write depth, clears and copies
  count the writes (`gen`). Asteroids makes about 1.5 copies a frame. The copy also leaves the depth free to
  be the pass's attachment while it is read.
- **17 sampled textures in a pixel shader.** SwiftShader's adapter allows 16 a stage, as do many real GPUs in Chrome.
  Of the release's 189 different shaders (`tools/shader-prep.mjs` on its cache), 7 pixel shaders declare 17 sampled
  textures, and all 17 are read in the code, so dropping unused declarations would not help. At run time most
  of them are empty or the same: in the forward pass of `a0d27266...`, 10 of the 17 slots hold no view. So the back
  end makes the shader again for a draw whose stage would be over the limit: a register bound to the same view as
  an earlier one (or empty, as an earlier empty one of its type) reads that one, and its declaration goes. The
  pipeline is cached by that mapping. Asteroids' draws need 4 mappings; 7 to 12 different textures remain.
- **Empty slots read zeros.** Direct3D 11 reads 0 from an unbound view or constant buffer, and a default sampler
  (linear, clamped) from an unbound sampler. The back end skipped such draws (696 in 100 frames). It now binds a
  1x1 texture of zeros of the shader's type, or a 64 KiB buffer of zeros.
- **Tables as long as the shader's registers.** `d3d11.c` wrote a stage's table only up to the last view set: t0
  to t17. The forward shader reads up to t24, and the back end read t18 to t24 from the sampler table after it. Now
  each shader's highest `t` and `s` registers are read from its `dcl_resource` and `dcl_sampler` tokens at
  creation (25 and 12 for the release's largest), and the tables have that many rows, empty ones null. The back end
  also treats a descriptor of another kind as null, so images built before this change draw too.
- **`BufferEx` views.** ezEngine's structured buffers come as `D3D11_SRV_DIMENSION_BUFFEREX` (11). `d3d11.c` passed
  the 11 on, and the back end took only 1 as a buffer's view. `d3d11.c` now sends 1; the back end takes 11 too.
- **Empty vertex buffer slots.** The asteroids' input layout uses slots 0, 1 and 6 (instance data). WebGPU wants
  every slot below the last one set, and Direct3D 11 reads zeros from an empty one: they get the buffer of zeros.

After these, WebGPU reports no errors, and the frame has the asteroids and the four ships where Wine's picture
has them. The ships glow more than in Wine's picture (the bloom), not looked into yet. SwiftShader takes 3 to 8
seconds a frame for the whole frame (20 full-screen passes besides the scene). Before, a frame took milliseconds
only because WebGPU had refused most of its work. The page's screenshots (`SHOTS_AT`) wait for the GPU: at 300
and 420 seconds of a run, the 420 one has the frame.

## The ships' colours (EZ3, pictures)

Our frame's ships looked more saturated than in Wine's picture, with a wide red glow. Measured, nothing is wrong
in our frame: Wine's picture has no bloom. The page's `&passprobe=<s>@<u>,<v>;...` (`web/gpu/probe.js`) logs, for
one frame, each full-screen draw's targets, textures and constant buffers at the given points. At the red ship's
centre, frame 64:

- The scene (`rgba16float`, the forward pass's result) holds (8.48, 1.10, 1.08). Tonemapped without bloom, by
  `Tonemap.ezShader` with the frame's constants (exposure 1, white point 11.2, saturation 1, contrast identity),
  that is (249, 165, 163) in sRGB. Wine's picture has (250, 164, 166). The magenta ship: (8.61, 0.31, 6.27) gives
  green 97 and blue 242; Wine has 77 to 109 and 241. So the forward pass is Wine's, and Wine adds nothing to it.
- The bloom (`R11G11B10_FLOAT`, 640x360 down to 20x11 and back) adds (5.1, 0.67, 0.61) there. The first
  downscale gives 2.53 for an expected 0.3 x 8.5 (threshold 1, intensity 0.3). Its tint per level, (0.75, 0.80, 1)
  at the smallest, comes from the engine's constant buffer. The textures are bound as the shaders' `RDEF` names
  them (`NextColorTexture` t0, `ColorTexture` t1). The tonemap of scene plus bloom computed by hand is
  (255, 190, 187); the target holds (255, 191, 190).
- In Wine's picture the pixel next to a ship is the background, (3, 20, 34). The editor's own thumbnail of the
  Player1 material, made on Windows, has a glow of the same hue as ours: (184, 79, 59) at its rim, then
  (128, 49, 40) and (86, 32, 29) outwards; ours, left of the red ship, (177, 79, 79), (149, 62, 65), (115, 48, 52).

So the pictures differ by the bloom only, and Windows draws the bloom. Why Wine's frame has none was not looked
into. Its picture is no reference for the post-processing; the scene under it is.

## Asteroids' session (EZ3, played)

`sessions/start.json` waits 15 s, then player one turns, thrusts and shoots for 2.9 s, and Escape quits. Played in
Node on the virtual clock, the whole session first ran inside the game's second frame: ezEngine presents a frame,
then loads its world, and more than 19 s of the app's time passed meanwhile. Counted in a trial build, it was not
the reads that moved the clock (31 ms in the whole session) but `Sleep`: Tracy's own thread (TracyClient.dll)
calls `Sleep(10)` and `Sleep(20)` in a loop, and each sleep moved the clock at once, as fast as the host ran the
loop (below, [the clock and threads](#the-clock-and-threads-ez3)). Every key went down and up between two frames,
and the game saw none. The session player
(`rt/input.c`) now begins a step that was due more than a second before the frame that reaches it at that frame
([sessions.md](spec/sessions.md#time)); frames that come regularly never meet the rule, and `tests/run.sh rawinput`
prints what it printed.

Now, in Node (no GPU), the `start` shot falls on frame 2 and `shooting` on frame 6, on two runs; Escape ends the
game, which unloads its plugins and exits. The two runs' logs differ in one line's place (a worker thread's
message). A frame of the game was about 0.6 s of its own time on this clock, for the same sleeps; Wine's run had
about 60 frames a second, so the session was played in coarser steps than Wine's. Its pictures in Chrome, and LF4's
effect on them (the same ezFoundation), are next.

## The clock and threads (EZ3)

Asteroids played `start.json` (a 15 s wait, 2.9 s of keys, Escape) in 6 frames, in Node and in Chrome: the `start`
shot at frame 2, `shooting` at frame 6. Under Wine the same session is about 60 frames a second. In Chrome the
frame-2 picture still showed the engine's loading placeholders, and two runs differed. Counted in a trial build:
during the session `Sleep` was called 4,194,304 times and moved the clock 34,270 s; reads of the clock moved it
31 ms. The sleeps were `Sleep(10)` and `Sleep(20)` in a loop from TracyClient.dll (return address RVA 0x5d92, Tracy's
own thread) and `Sleep(0)` from ezFoundation.dll (RVAs 0x3b5967, 0x3b5a15). A thread that sleeps in a loop made the
app's time run as fast as the host ran that loop.

The rule now ([sessions.md](spec/sessions.md#time), `rt/process.c`): the thread that presents frames is the frame
thread. Until the first frame nothing changes. After it, only the frame thread's sleeps (and its reads, 64 in a
row) move the clock; another thread's `Sleep` waits until the clock gets to its time, and `Sleep(0)` only yields.
Waits with a time-out end on the clock's time, on any thread; WASAPI's event is a sleep to the stream's next period.
Every thread that waits or blocks is counted; when all of them are, the clock moves to the earliest wake time, so a
frame thread that waits for a sleeping thread (a join at exit, an event another thread sets after a sleep) goes on.
A thread that only spins (64 `Sleep(0)` or reads since the clock last moved) counts as waiting. If the frame thread
waits and nothing changes for a second of the host's time, the clock moves on anyway, and the log says so
(not to the end of a wait of an hour or more: [sessions.md](spec/sessions.md#time)).

`fixtures/clockthreads` (`tests/run.sh clockthreads`) has the three kinds of thread: one calls `Sleep(10)` in a loop,
one waits 500 ms on an event nobody sets, sleeps 250 ms and signals the main thread, one spins on `Sleep(0)`, while
the main thread presents 120 frames, waits for the second thread twice, sleeps 100 ms and waits 40 ms. Before, the
first wait for the second thread printed 46,386,613 ms on one run and 47,564,193 ms on the next; now every time it
prints is the frames times 16.667 ms plus what the main thread waited and slept, the same on every run, also with 16
runs at once on 4 cores.

### The same on two runs

Played again in Chrome on the M1 (`GPU=host`, `SW_CLOCK=16667`), Asteroids' session had its frames: `start` at frame
661 on one run and 660 on the next, `shooting` at 837 on both. The pictures were close and not the same: 76 % of the
pixels 1 or 2 levels apart, all over the frame (the tonemapper's noise follows the time), 0.66 % more. Counted in a
trial build, four things still moved the clock by other amounts on each run:

- **Sleeps before the first frame.** Every sleep still moved the clock then, and Tracy's thread ran its loop while
  the engine started: `Startup Core` took 2,768 s of the app's time on one run and 2,534 s on the next. Now the
  app's first thread is the frame thread until a thread presents.
- **The frame thread's reads.** After 64 reads of the clock in a row each read moved it a millisecond, for an app
  that waits by reading. ezEngine's profiler reads the clock in every scope: about 450 times a frame on the main
  thread (7,921 in the busiest of the first 128 frames), and not the same count on two runs. That was 5 ms a frame:
  736 ms in 128 frames on one run, 737 on the next. Now reads move the clock only after 16,384 since it last moved
  for another reason.
- **A worker's reads.** 64 reads also counted a thread as spinning, that is as waiting. A worker at work on a task
  looked idle, and while the main thread waited for the task the clock jumped to Tracy's next wake: 49 jumps
  (393 ms) in 768 frames on one run, 43 (342 ms) on the next. Now another thread's reads count for nothing. A thread
  that calls `Sleep(0)` in a loop counts only while it goes on, twice after each change of the other threads' waits.
- **A critical section.** A thread that found one taken was counted as blocked, though its owner might have left
  it in between. With every other thread idle the clock then jumped: 6 times on one run, 9 on the next, 3 to 10 ms
  each. Now the thread waits on a condition and tries the section again at each leave (`cs_lock`, `rt/kernel32.c`).

With these, twice: the clock reads 2,326,709 us before frame 128 on both runs (127 frames and the 210 ms the main
thread slept), `start` falls on frame 901 (the session's 15 s are 900 frames after the first), `shooting` on frame 1135 (234
frames later: the 3.9 s of keys and wait), and the two runs' pictures are the same, every pixel of both. A second
pair of runs with a later build gave the same frames and again no pixel of difference.

Those pictures had the background only. From the change that stopped the read backs
([below](#testing-chambers-frames-a-second-ez7-first-part)) no ship or rock was drawn, on either clock, and nothing
set the shots against Wine's: the mean colour was (2, 19, 31) for Wine's (11, 26, 39). With that fixed, twice
again: frames 901 and 1135, no pixel of difference, and `start` has what Wine's has. Counted as groups of pixels
brighter than 100, of 40 pixels or more (`tools/shot-objects.mjs`): Wine's picture has its 26 rocks and 4 ships,
ours the same 26 rocks, each centre within a pixel of Wine's (640, 14 for Wine's 641, 14; 748, 641 on both), and
three ships at x 373, 462 and 642 for Wine's 373, 463 and 643. Ours counts 28 groups for Wine's 30: two rocks
touch, and the fourth ship's glow touches a rock (the bloom, [above](#the-ships-colours-ez3-pictures): a ship is
47 x 40 pixels at that level for Wine's 36 x 22). So the world needs no `random` values in the session: it is the
same on Wine and here.

Testing Chambers needed two more:

- Its main thread waits for FMOD's threads by calling `Sleep(0)` in a loop, and FMOD's threads wait for the clock.
  The frame thread's `Sleep(0)` counted for nothing, so with the first thread as the frame thread the run stopped
  after `FMOD Live-Update is enabled`, one thread at 100 %. Now the frame thread is counted when it spins, as the
  others are.
- While the page compiles the scene's shaders, the main thread asks a Direct3D 11 event query whether it is done
  (ezEngine's fence), `Sleep(0)` between: 6.4 million times in a run. Counted as idle, it let the clock run: 48.0 s
  in 9,751 jumps on one run, 41.2 s in 8,379 on the next. Now a `GetData` that answers "not done" tells the clock
  the host is at work (`rt_clock_host_busy`), and a thread that asks again is not idle.

Testing Chambers twice, after them: the first frame at 4.393 s of the app's time on both runs (91 jumps of 1 ms,
the wait for FMOD), `main` at frame 3597 and `walked` at frame 3846 on both. Its clock is not the same to the
microsecond: 182 jumps on one run and 184 on the next while the scene loads, 4 ms apart from frame 256 on. There the
main thread sleeps 0 while every other thread waits and one wakes within a millisecond; whether a worker had gone
to wait or took the task at once is the engine's own race. Its pictures differ too, a little: `main` has 0.65 % of
its pixels more than 2 levels apart (13,558, most of them in five places of the frame), `walked` 0.53 % (11,068).
Both show the lit room (mean level 52 and 60 of 255). The scene's loading is the host's time: 60 s of the app's
time took 91 s of the Mac's (3,597 frames, 39.6 a second).

Before the held bytes ([below](#testing-chambers-frames-a-second-ez7-first-part)) `main` was dark on both runs
(mean level under 10) and 59.7 % of its pixels differed: the buffers the GPU fills for the lights were written over
with old bytes, not the same ones on each run. That was read here as a scene still coming up; it was not.

`fixtures/clockthreads` has these cases too: its sleeping thread starts before the first frame, the main thread
reads the clock 1,000 times a frame, a worker spins on `Sleep(0)`, then computes a job and reads the clock while the
main thread waits for it, and the main thread sleeps 0 until a thread that slept 300 ms sets a flag. Frame 120
prints 3,940.040 ms. On the rule before, the fixture does not end.

## Indirect draws and the renderer's calls (DX4)

Testing Chambers in Node, strict, presented 1,101 frames (its loading screen) and stopped at its first frame of the
scene: `d3d11.dll!ID3D11DeviceContext4::DrawInstancedIndirect` had no answer.

- **Indirect draws.** `DrawInstancedIndirect`, `DrawIndexedInstancedIndirect` and `DispatchIndirect` write
  `L_DRAW_INDIRECT`, `L_DRAW_INDEXED_INDIRECT` and `L_DISPATCH_INDIRECT` (`rt/d3d12_cmd.h`): the buffer and the offset
  into it, from the slot the buffer is at. Direct3D 11's argument layouts are WebGPU's, so the back end calls
  `drawIndirect`, `drawIndexedIndirect` and `dispatchWorkgroupsIndirect` on the buffer as the GPU has it: arguments a
  compute shader wrote are read there, and the CPU never waits for them. `DispatchIndirect` used to wait for the GPU and
  read the counts; ezEngine calls it too. Every buffer already had `GPUBufferUsage.INDIRECT`, so
  `D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS` needs nothing more. The page now asks for `indirect-first-instance`
  (SwiftShader has it); without it WebGPU skips an indirect draw whose first instance is not 0, and the back end says
  so once. Direct3D 12's `ExecuteIndirect` writes the same words, for a signature of one draw, indexed draw or dispatch.
  With a count buffer, or a signature that sets anything else, it is not answered.
- **Texture writes "outside" a texture.** The run's 10 lines `gpu: a write to texture N level L outside it` and its
  summary `952 of the records were inconsistent` came from the null back end's check, not from `d3d11.c`: the check
  took every texel as 4 bytes and every level at its own size. A BC1 or BC4 row is 8 bytes a block of 4 texels, an
  `R8` row 1 byte a texel, and a level of a compressed texture smaller than 4 x 4 is written as one whole block, as
  WebGPU's `writeTexture` takes it. The check now reads the format's block size and bytes (`dxgiBlock` in
  `web/gpu/null.js`). The levels the log names fit: all levels of one texture (8-byte blocks or a 1- or 2-byte
  format), levels 10 and 11 of another (2 x 2 and 1 x 1). The fixture below writes an 8 x 8 BC1 texture of 4 levels
  and a 6 x 6 `R8` texture of 3: the old check counted all 7 writes inconsistent, the new one none, and Chrome reads
  the levels back as Wine does.

### What ezEngine's renderer calls

`Code/Engine/RendererDX11` of the release's sources (26.9), every call through an `ID3D11*` pointer, against the
vtables of `d3d11.c` (a method without an `IMP` is a stub that stops the program):

| Interface | Methods ezEngine calls | Answered |
|---|---|---|
| `ID3D11Device`, `ID3D11Device3` | 25: `CreateBuffer`, `CreateTexture2D`, `CreateTexture3D`, the four `Create...View`, `CreateInputLayout`, the six `Create...Shader`, `CreateBlendState`, `CreateDepthStencilState`, `CreateRasterizerState`, `CreateRasterizerState2`, `CreateSamplerState`, `CreateQuery`, `CheckFormatSupport`, `CheckMultisampleQualityLevels`, `CheckFeatureSupport`, `QueryInterface`, `OpenSharedResource` | all. `CreateGeometryShader`, `CreateHullShader` and `CreateDomainShader` refuse (`E_NOTIMPL`); `OpenSharedResource` refuses since DX4 (it was a stub; ezEngine opens a shared texture only for the editor) |
| `ID3D11DeviceContext` | 56: the `Set` methods of the vertex, hull, domain, geometry, pixel and compute stages (shader, constant buffers, resources, samplers; compute's views), the four `IASet`, `OMSetRenderTargets`, `OMSetBlendState`, `OMSetDepthStencilState`, `OMGetDepthStencilState`, the three `RSSet`, `Draw`, `DrawIndexed`, `DrawInstanced`, `DrawIndexedInstanced`, `DrawInstancedIndirect`, `DrawIndexedInstancedIndirect`, `Dispatch`, `DispatchIndirect`, the two `Clear...View`, `CopyResource`, `CopySubresourceRegion`, `ResolveSubresource`, `Map`, `Unmap`, `Begin`, `End`, `GetData`, `Flush`, `QueryInterface` | all, the two indirect draws since DX4. The hull, domain and geometry stages take what is set and draw without it |
| resources, views, shaders, states, queries | `QueryInterface`, `Release`, `SetPrivateData`, `GetDesc` | all |
| `ID3DUserDefinedAnnotation` | `BeginEvent`, `EndEvent`, `SetMarker` | all (dropped) |
| `ID3D11Debug`, `ID3D11InfoQueue` | with a debug device only | `QueryInterface` answers `E_NOINTERFACE`; ezEngine checks and goes on |

So nothing ezEngine's renderer calls is a stub now. Of the 379 slots of `d3d11.c`'s 24 vtables, 37 had no answer;
24 have one now: the two indirect draws; `DrawAuto` (nothing: stream output is not drawn, so no buffer holds
vertices for it); `ClearView` of a whole render target or unordered access view (of rectangles: said once and not
done); the hull, domain and geometry stages' `SetConstantBuffers1` (taken, as their other `Set` methods);
`FinishCommandList` (`DXGI_ERROR_INVALID_CALL`, as on an immediate context) and `ExecuteCommandList` (no list can
exist); `CheckCounter` and `CreateCounter` (no counters, as `CheckCounterInfo` says); `RegisterDeviceRemovedEvent`
and `UnregisterDeviceRemoved` (the device is never removed); `Get/SetHardwareProtectionState`;
`CommandList::GetContextFlags`; and, refused with `E_NOTIMPL` and the object null, said once each:
`OpenSharedResource`, `OpenSharedResource1`, `OpenSharedResourceByName`, `OpenSharedFence`, `CreateFence`,
`CreateDeviceContextState`, `ClassLinkage::GetClassInstance` and `CreateClassInstance`.

Left as stubs, 13:

| Methods | Why |
|---|---|
| `CopyStructureCount` | the hidden counter of an append or consume view is not kept (`CSSetUnorderedAccessViews`' initial counts are ignored); a count written as 0 would be wrong |
| `UpdateTileMappings`, `CopyTileMappings`, `CopyTiles`, `UpdateTiles`, `ResizeTilePool`, `TiledResourceBarrier`, `Device::GetResourceTiling` | tiled resources: `CheckFeatureSupport` answers tier 0, so an app does not make them |
| `Signal`, `Wait` | they take an `ID3D11Fence`, which `CreateFence` refuses |
| `SwapDeviceContextState` | it takes a state `CreateDeviceContextState` refuses |
| `WriteToSubresource`, `ReadFromSubresource` | for a default texture mapped with no pointer (11.3's CPU access to a texture's own memory), which `Map` does not do |

### The geometry shaders

The release's cache has two geometry shaders, `GeometryShader_2396C3D4` and `GeometryShader_4DF46E53`. Four
shaders of `Data/Base/Shaders` have a `[GEOMETRYSHADER]` part: `FallbackMaterial`, `ColMeshMaterial`,
`HitBoxVisualization`, `SkeletonVisualization`. The cache holds permutations of the first two only: three of
`FallbackMaterial` (forward, depth only, depth only with an orthographic camera) and two of `ColMeshMaterial`
(forward, depth only). Each geometry shader takes a triangle and gives it a flat normal from its edges, for meshes
drawn without normals (`ColMeshMaterial`'s also gives each vertex its barycentric coordinates, for an outline); with
`CAMERA_MODE_STEREO` it would also pick a layer of the target.

- `FallbackMaterial` is the shader of `Base/Materials/Common/LoadingMaterial` (the `Loading_D` texture) and
  `MissingMaterial`: what a mesh shows while its own material loads, or when it has none. The failing permutation in
  the log, `060D1B15`, is its depth-only one with an orthographic camera: a directional light's shadow map.
- `ColMeshMaterial` is `Base/Materials/Common/ColMesh`, Jolt's collision meshes drawn for debugging.

So no permutation with a geometry shader draws the scene once it is loaded. Two answers were weighed:

- **`E_NOTIMPL`.** `ezShaderPermutationResource` then logs two errors and leaves the permutation invalid;
  `ezRenderContext::ApplyContextStates` fails for it, and the draw is skipped. A mesh whose material is still loading
  is not drawn, rather than drawn with the loading texture. Kept until 2026-12-08: the permutation it left half made
  (three bind group layouts and a pipeline layout) made the engine assert as it exited, `Allocator 'GALDevice' leaked
  4 allocation(s)`. Since then the shader is made, `GSSetShader` and `GSGetShader` keep it, and a draw with one bound
  is skipped, said once: the same draws are skipped as before, and the permutation is whole.
- **A shader object that does nothing.** The program would be valid and bound, and the draw would go from the vertex
  to the pixel shader. For Direct3D the vertex shader writes no normal (`USE_NORMAL` is defined for its WGSL build
  only); the pixel shader reads the one the geometry shader writes. Such a draw would be refused by WebGPU (an input of
  the fragment stage no vertex output gives) or read another output in its place: a failure later, in the back end,
  or a wrong picture, where `E_NOTIMPL` skips the draw cleanly.

If a scene needed one: this kind of geometry shader (one triangle in, the same triangle out, a value computed from
its three vertices) can be answered without a geometry stage. A compute pass runs the vertex shader for every vertex
of the draw into a buffer (the indices expanded), a second runs the geometry shader, translated as a function of
three vertices, for each triangle, and the draw is then a non-indexed draw of the output with a vertex shader that
reads it. (A geometry shader that makes one strip of each point needs no such pass, and is drawn since 2026-12-22;
any other of points, lines or triangles, since 2026-12-24, by a vertex shader that reads its vertices itself:
spec/shaders.md. ezEngine has not been run since.) For the flat normal alone (not the barycentric coordinates), the pixel shader could instead take
`cross(dpdx(WorldPos), dpdy(WorldPos))`. Neither is built.

### The fixture

`fixtures/d3d11/indirect` draws three rows of squares from a buffer of arguments. Every frame a compute shader,
dispatched by `DispatchIndirect`, writes the arguments of two of the draws into it through a raw unordered access
view; the third draw's are the buffer's initial data. A square's row comes from its vertex id, and its place and
colour from a buffer stepped per instance, so a wrong first vertex, base vertex, first instance or count moves,
recolours or drops squares. Its pixel shader multiplies by a texel of level 2 of the BC1 texture (2 x 2) and of
level 1 of the `R8` texture: a level not written leaves the squares black. The vertex shader does not read
`SV_InstanceID`: Direct3D 11's leaves out the first instance, and the translator's (WebGPU's `instance_index`)
counts it, a difference of the SH line's.

Measured (`tests/run.sh d3d11`): under Wine it prints the 14 words of the buffer and the same checksum on two runs; in
Node, strict, it prints Wine's lines but the words (no compute shader runs there); in Chrome (SwiftShader) it prints
Wine's words and its frame has 0 % of pixels more than 2 levels from Wine's, the largest difference 0. The other
six fixtures and `copy` pass as before; `compute` and the indirect dispatch go through the reworked dispatch path.

## Testing Chambers: the main loop, and its first pictures (EZ4, EZ5 first part)

**In Node** (no GPU), strict, on the virtual clock, alone on the machine: Testing Chambers loads its plugins, starts
FMOD, loads `Scenes/Main.ezScene` and its navmesh tiles, and presents frames until the run is stopped, 50 minutes
later. No import was left unanswered: EZ4's gate. It logs `Player died.` once and one refused shader (below). A run
beside another heavy one once stopped with `memory access out of bounds` in `calloc`; alone it did not, and it is
not explained (the machine has 8 GB).

**In Chrome** three things stopped it, one after the other:

- **The stack.** `RangeError: Maximum call stack size exceeded` while the scene loads: [LF5](#a-loop-across-chunks-lf5).
  Node's larger stack had got through the same loop.
- **A staging buffer of 629 MB.** The back end reads back every buffer the GPU wrote in a segment (a compute shader's
  output, a copy), so that the app's memory has it. It noted a range each time a buffer was bound for writing, and
  copied each note: a buffer bound in many draws was read back once for each. WebGPU's default `maxBufferSize` is
  256 MB, the staging buffer was invalid, and the page stopped at `mapAsync`. The ranges of a buffer are merged
  first now, as its uploads already were (`web/gpu/backend.js`).
- **A storage texture of one channel.** The translator declares a storage texture in a format it takes from the
  shader's type (`rgba8unorm` for a unorm one). The engine binds an `R8_UNORM` texture of the screen's size there.
  WebGPU's core has no `r8unorm` storage texture; `texture-formats-tier1` has (written only), and
  `texture-formats-tier2` lets a shader read and write more formats. The page asks for both, a texture of such a
  format gets `STORAGE_BINDING`, and a compute shader is made again with the formats of the views it is bound with
  (`storageAs`, one module a set of formats). Without the features the bind group is refused as before, and the
  dispatch is skipped. A pixel shader's storage textures are not handled yet; none has met one.
- **An empty slot among the render targets** (targets 0 and 2 bound, 1 not) was read as a view: skipped now.

Then it draws: the corridor of the first room, the sky, the shadows of the columns, the barrels, the weapon, and the
`Health` and `Ammo` text.

### On a Mac's GPU

The cloud machine has no GPU (SwiftShader: seconds a frame), so these runs are on a Mac: an Apple M1 (8 cores,
16 GB), macOS 26, Chrome 158, WebGPU on Metal, `GPU=host node tools/run-chrome.mjs <image>` (headless, the real
clock). The page gets 48 sampled textures a stage there, so Asteroids' 17 need no folding.

| | Asteroids (1280 x 720) | Testing Chambers (1920 x 1080) |
|---|---|---|
| image built (`JOBS=6`) | 274 s; 196 s after LF5 | 512 s; 365 s after LF5 |
| the same on the cloud machine (4 cores, `JOBS=2`) | 25 to 46 minutes | about 55 minutes |
| frames a second | 60.5 | 17.4 as first drawn, 29.7 after the fixes below |
| `start.json`, the real clock | `start` at frame 891, `shooting` at 1,115; Escape ends it | `main` at frame 830 (68.4 s), `walked` at 896 |

The images built on the Mac have the manifest digests of the ones built on Linux (measured before LF5, both
recipes): a build does not depend on the machine. `tools/wasm64/build-sysroot.sh` needed two changes for macOS
(bsdtar has no `--wildcards`; BSD `xargs -I` refuses a long command).

In Asteroids' session player one's ship turns, thrusts away and shoots. In Testing Chambers' the player walks down
the corridor (`w` for two seconds).

### Testing Chambers' frames a second (EZ7, first part)

Chrome traces of 8 seconds in the first room (`TRACE=<file>` of `tools/run-chrome.mjs`, read with
`tools/trace-top.mjs`), each after the fix before it. The frames a second are the session's, between its two
checkpoints:

| | Frames a second | What the trace showed |
|---|---|---|
| as first drawn | 17.4 | the app's thread: 26 % asleep in `Present`, 14 % and 8 % waiting for the page, 35 % in `rt_call` |
| `Present`'s pacing | 19.2 | then 45 % waiting in `rt_gpu_present` and 17 % in `rt_gpu_drain`; the page's thread half idle |
| no read back of buffers the app cannot read | 29.5 | then 33 % in `rt_call` and 20 % in an import thunk; the page's thread 55 % in the browser's own code |
| LF6, direct calls between the images | 29.7 | `rt_call` 4.5 %; 22 % and 8 % waiting for the page again; the page's thread 83 % busy |

- **`Present`'s pacing** (`rt/windows/dxgi_swapchain.c`) took a frame that came later than its time as a new
  start and then waited a whole period: an app slower than the display waited 16.7 ms after every frame. A late
  frame now goes on at once.
- **Read backs.** Every Direct3D 11 buffer has its bytes in guest memory, and the back end read back each one the GPU
  wrote, waiting for the GPU at the end of the segment (`mapAsync`). An app can map only a buffer with
  `D3D11_CPU_ACCESS_READ` to read it. `d3d11.c` marks the others `GPU_RESOURCE_WRITE_ONLY` (`rt/d3d12_cmd.h`), and the
  back end leaves what the GPU writes to them on the GPU. Testing Chambers binds such buffers for writing in most
  segments; its read backs went to none (`&stats=1`). `tests/run.sh d3d11` passes as before (the `compute`
  fixture copies to a staging buffer to read, as Direct3D 11 asks).
- **Held bytes.** That was half of it, and it broke the pictures. Guest memory was still what every segment uploads
  from, so the next segment that used such a buffer put the old bytes back over what the GPU had written.
  ezEngine fills a buffer it cannot map by a copy on the GPU from a temporary one (`CopySubresourceRegion`).
  Asteroids' objects go that way: from that change on its frames had the background only, with the same 30 draws a
  frame and no error. Testing Chambers' room was dark. Found by the count of bright objects in a shot (none, for 30
  in Wine's), then by taking `web/gpu/backend.js` back to the last picture that had them. Now the back end holds the
  ranges the GPU wrote of such a buffer (`r.held`): an upload leaves them out until the app writes them again.
  `d3d11.c` says so with `GPU_L_BUFFER_HOME` (`rt/d3d12_cmd.h`) at `UpdateSubresource` and at `Map`. A `Map` that
  keeps the buffer's other bytes has them read back first, the one case that waits for the GPU; a partial
  `UpdateSubresource` of a held buffer stays in its slot. A buffer's clear, done in guest memory, takes its range
  back by address. After it: Asteroids as [above](#the-same-on-two-runs), Testing Chambers lit, still no read back
  in a run of it (`readbacks: 0` in 2,468 frames), 34.3 frames a second up to `main` and 47.6 from there to `walked`
  on the host's clock. `fixtures/d3d11/indirect` now fills its instance buffer so: a copy on the GPU whose second
  half is wrong, then that half by `UpdateSubresource`.
- **LF6: calls between the images.** ezEngine is 41 DLLs. A call from one into another went through its import slot,
  `rt_call`, and `rt_dispatch`'s search of all 255,886 lifted functions by address (18 steps). One call site,
  `ezHashedString::operator==` called from ezRendererCore, was 22 % of the app's thread, and one import thunk of
  ezRendererDX11 (`ezGALResourceBase::GetParentResource`) 20 %. The lifter binds those slots itself (10,349 of the
  12,923 imports are between the images), so a `call [slot]` and a thunk's `jmp [slot]` now name the function,
  after a compare of the slot's value with the address the lifter bound (an app that writes its import table still
  gets what it wrote): 123,244 sites. `fixtures/dll` has both forms (`tests/regress.sh dll`: 8 passed). A cache of
  the targets found last (pull request 197 has one of 1,024 entries; tried here with 16,384, on the image as first
  drawn) gave 18.2 frames a second for 17.4: while the app's thread waited for the page, the search was not what
  limited the frame.

A frame of the first room is about 840 draws, one dispatch and 2.5 copies of the depth buffer to a float texture
(`&stats=1`), in one segment, with no read back. What limits it now is the page's thread and the GPU process (60 %
busy): `writeBuffer` is 20 % of the page's thread, the browser's own code under WebGPU's calls 38 %. On the app's
thread `ezResourceManager::FreeUnusedResources` is 21 % (not looked into). Next, in this order: the uploads (one
write a segment), bind groups kept across segments, the depth copies.

Against Wine's picture of the same checkpoint (`out/oracle/ez-tc`, llvmpipe): the same place and view. Wine's is
darker, its sky is pink and the weapon is still the outline the engine draws while a mesh loads; ours has the sky's
clouds and the weapon. They are not compared pixel by pixel yet, and Wine's was taken while the scene was still
loading.

### Threads that did not sleep

A Chrome trace of the run on the M1 (the host's clock, seconds 45 to 57) had three threads busy that should have
been waiting: the mixer's (a loop that mixes, then sleeps 5 ms) and two of the app's, in `Sleep`. None showed lifted
code: their time was the page's `poll_oneoff`, its clock and the wrapper that turns a wasm64 import's arguments into
numbers. Counted in the page, each called `poll_oneoff` 7.5 to 12 million times in 43 s, every time with a time of 0.

The cause is in the wasm64 C library we build ([memory.md](memory.md)): its `poll_oneoff` still cut its pointers to
32 bits. With the high heap a thread's stack is above 4 GiB, so the host read the sleep's time from the address less
4 GiB (zeros), did not wait, and wrote its count of events there, a word of zeros below 4 GiB, where the guest's
memory is. The main thread's stack is below 4 GiB, so its sleeps were right, and so were all of a build without the
high heap. `fixtures/wasapi` built as ezEngine's images are shows it in Node too: 1.28 million calls in one run, 2
with the library fixed.

With the fixed library (the image linked again, 13 s):

| | before | after |
|---|---|---|
| frames a second up to `main` | 34.3 | 36.4, 36.1 |
| frames a second up to `walked` | 47.6 | 48.3, 47.9 |
| the three threads, in a trace | busy | 99 % waiting in `poll_oneoff` |
| the page's thread: the browser's own code | 57.7 % | 17.8 % |
| the page's thread: idle | 15.4 % | 21.4 % |
| the app's thread: `rt_call` | 25.5 % | 8.7 % |

(The traced runs themselves: 28.0 and 44.2 frames a second before, 34.9 and 42.5 after.) Few frames gained, three
cores given back. What the frame waits for now is the GPU process: its main thread is busy 83 % of the trace
(9,940 ms of 11,900), while the page's thread is in `writeBuffer` 17 % and making bind groups 13 %. Whether the
zeros written below 4 GiB caused a fault we saw (the `calloc` one above) is not known.

### Asteroids on the virtual clock, in Chrome

`SW_CLOCK=16667`, twice: `start` at frame 2 and `shooting` at frame 6 both times, as in Node. The pictures are not
the same: 14.4 % of `start`'s pixels differ (the engine's loading outlines at frame 2; one run has a ship loaded,
the other none) and 4.8 % of `shooting`'s. Six frames are too few: the session is over before the game has loaded.
What moved the clock was counted in a trial build: `Sleep` was called 4,194,304 times and moved it 34,270 s, clock
reads 31 ms. The sleeps are Tracy's thread (`TracyClient.dll`, `Sleep(10)` in a loop) and ezFoundation's `Sleep(0)`.
A thread that sleeps in a loop makes the app's time run as fast as the host runs the loop. With the clock's rule
for threads ([above](#the-clock-and-threads-ez3)) two runs are the same: `start` at frame 901, `shooting` at frame
1135, no pixel of difference.

### Not yet

- The geometry shaders' draws are skipped (`FallbackMaterial`'s depth-only permutation, Jolt's debug meshes).
- Testing Chambers' pictures against Wine's, level by level (EZ5's gate), with an oracle picture taken after the
  scene has loaded: llvmpipe cannot give one ([below](#wines-testing-chambers-ez5-ez6-the-oracle)). Wine on the Mac,
  with its GPU, was the next try; it is not being used for now, so EZ5 stays open.
- More frames a second (EZ7: the page's side, above), and the scene played by hand.

## Wine's Testing Chambers (EZ5, EZ6: the oracle)

The oracle as [above](#the-oracle): Wine 11.22, Direct3D 11 through wined3d on Mesa 24.2.6's llvmpipe, 1280x800, on
the cloud machine (4 cores, 8 GB), with the sound device. Only the recipe's files were unpacked (416 MB). A shot every
30 s for 8 minutes, then every 60 s for 20 minutes.

**The files' times.** `unzip` sets a file's time from its DOS time, which it reads as local time: on this machine
every file was 2 hours newer than the shader cache says. ezEngine then logged 110 `Detected file change` lines and
compiled its shaders again under Wine. `tools/oracle-wine/zip-times.py` sets the times from the NTFS field, in whole
seconds, as `pisco build` does: no such line, nothing compiled. The NTFS time with its fractions was not enough (69
`Detected file change, but exact file is not known`).

**When the picture stops changing.** At 30 s it shows `Loading: 92%`; by 60 s the first corridor, the HUD (`Ammo:
0`), the weapon as its outline, a pink sky. Then it does not change: the shots from 60 s to 520 s are the same to the
bit, the walk and the click included. `TRACE=+fps` says why: the loading screen draws 2 frames a second, the first
frames of the scene 1, and a minute later a frame takes longer than the time between two shots.

- One llvmpipe thread is busy, the rest of the process idle. 70 % of that thread was Mesa decoding BC7 texels one at a
  time (`extract_unorm_endpoints`, `fetch_rgba_unorm_from_block`). With llvmpipe made to refuse BPTC formats (a
  patched copy of `libgallium` in `LD_LIBRARY_PATH`: Mesa's GL front end then decodes them once, at upload, with the
  same decoder), the time is in the fragment shaders' own code.
- Even so, in 20 minutes the picture changed once, between 540 and 600 s: the weapon drawn, a blue-grey sky with
  clouds, `Ammo: 1`. The room stays dark: the exposure adapts over frames, and there are few.
- wined3d's Vulkan renderer on lavapipe (`WINE_D3D_CONFIG=renderer=vulkan`) draws the scene by 30 s, with the glow
  of the lights, and then no change until 150 s (0.08 frames a second).

So no length of `start.json`'s first wait gives a loaded scene on this machine. The session is not changed. A
loaded picture of Wine needs a real GPU under Wine.

**Two Wine runs.** At 60 s and 120 s, three runs showing the same frame of the scene differ in 0.35 % of their pixels
by more than 2 levels, 0.28 % by more than 8, at most 254; half the pixels differ by 1 level. The pixels that differ
are meshes loaded in one run and still outlines in the other. A run that had shown one frame more differs from them
in 17.4 % of its pixels by more than 2 levels, 9.0 % by more than 8. What differs by its nature: which meshes and
textures are loaded at a frame, the sky before its texture is loaded, the exposure (it adapts with frames, and
Wine's frames are far fewer than ours), `Ammo` (shown once the weapon is loaded).

**Sound.** FMOD plays through Wine's PulseAudio driver from the loading screen on. The recording starts 9 to 23 s
after Wine (its first seconds are silence, until FMOD opens the device) and then never falls silent: an ambience,
the same on both channels, 1-second RMS between -21 and -33 dB, mean -26.2 dB, peaks -10.9 dB. It is shorter than
the run (439 s of 525, 1,062 of 1,235): its time is not the wall's. The click came while a frame took minutes; no
shot can be told from the ambience, and `Ammo` did not change. `audio-compare.py` reads ours (`SW_AUDIO_WAV`, float)
as it is; it aligns 1-second envelopes by correlation, which a steady ambience leaves loose, so for this scene the
mean level is what compares (Python takes minutes for seven minutes of sound).

**What Wine logs** (warnings on, a 2-minute run): 2,762 times each `shader_sm4_read_instruction_modifier Unhandled
resource type 12` and `data type 6` (the structured-buffer modifier of `ld_structured`, ignored); 192
`CheckFormatSupport ... partial-stub`; 17 `Multisample resolve is not fully supported for typeless formats`
(`R16G16B16A16_TYPELESS` resolved as float 15 times, as unorm twice: the HDR target, which can change the picture);
`Backend can't handle opcode dcl_stream` once (the geometry shader ours refuses); `Ignoring MultisampleEnable`; line
patterns not supported; four critical sections waited for more than 5 s (threads waiting for the one that draws).
Nothing from FMOD, the sound driver or the HLSL compiler.

## Testing Chambers' sound (EZ6)

The session in Node on the virtual clock, with `SW_AUDIO_WAV`: the checkpoints at frames 3597 and 3846, as in
Chrome, and 75.3 s of sound. Measured second by second with `tools/wav-levels.mjs`, as Wine's recordings were
([above](#wines-testing-chambers-ez5-ez6-the-oracle)):

| | Wine, two recordings | Ours |
|---|---|---|
| sound from | second 18 and 23 of the recording (Wine's start, then FMOD's) | second 0 |
| a second's RMS | -33.3 to -21.1 dB; -37.8 to -21.2 dB | -27 to -21 dB (seconds 1 to 60) |
| the ambience once steady | -25.9 dB (seconds 40 to 400); -25.0 dB (45 to 230) | -24.3 dB (seconds 1 to 60) |
| peak, the ambience | -10.9 dB | -10.9 dB |
| the two channels | the same | the same (apart by 0.028 at most) |
| the shot | not heard: the click came while a frame took minutes | second 62: left -17.7 dB, right -22.4 dB, peak -4.1 dB |

The ambience is a loop of about 19 s in ours; the same rise and fall shows in Wine's seconds, whose time is not the
wall's. Wine's first 20 seconds are 3 to 5 dB lower (the loading screen, then the scene); ours starts at the
scene's level. After the walk ours falls to -27 to -31 dB: the player has moved from the source. So FMOD on WASAPI
on the mixer gives the engine's sound at Wine's level, and the shot Wine could not give. Not compared: the sound
sample by sample (Wine's recording drops time, and the ambience has nothing to align by).

Two faults on the way, neither in the sound:

- **`SW_AUDIO_WAV` with threads.** The first recording was 75 s of silence. In Node each thread has the host's
  functions of its own, and each kept its own count of what it had written and opened the file anew. On the
  virtual clock the mixer runs on whichever thread moves the clock, so ezEngine's threads wrote over each other's
  seconds. Now the file is made once and each thread adds where it ends (`web/run-node.mjs`). This now has a test:
  `fixtures/wasapi --threads` plays each tone on a thread of its own while the main thread waits, and in
  `tests/run.sh wasapi` three threads mix (the two tones' threads, 48,000 and 47,520 frames, and the main thread
  960, when it finds the others waiting and moves the clock). The recording must be 2.0 s, each second at -15 dB,
  the samples of the run without threads, on two runs. With `audio_dump` as it was the file's header said 0.02 s
  (the last thread to open it wrote the last 960 frames) and the check fails; with the fix it passes.
- **Node on arm64.** Under Node 24.22 on the M1 (V8 13.6, arm64) Testing Chambers stops after `ezGALDevice::Init`,
  on either clock: a loader thread walks a list that never ends, in `ezPreprocessor`'s destructor under
  `ezShaderManager::ReloadPermutationVarConfig`, and the main thread waits for it. With `--liftoff-only` too. The
  same image runs in Chrome on that Mac, in the same Node built for x64 on that Mac (Rosetta), and in Node 24.22 on
  x64 Linux. So it is that build of the engine, and the recording was made with the x64 Node. Not looked into
  further.

## With main's lifter (the merge)

The branch was merged with `main` after its speed work (pull requests 196 and 197, [speed.md](speed.md)).

- **One fault of the two together.** `main`'s loop that enters its function again puts its entry after the
  function's `Flags f={0};`. LF4 writes `Flags f=c->jf;` in a function a jump passes the flags to, so the lifter
  stopped on ezEngine (`a function's flags`). It now finds either.
- **The lift key.** `LIFTER_AGAIN=0` and the lifter's other switches were not part of `pisco build`'s lift key: a
  build with one took the cache of a build without. They are now.
- **The build takes 8 times longer.** Asteroids' 16 files of C on the M1, 6 at a time: 198 s before the merge,
  1,715 s after (the image the same otherwise: 325 MB of C for 262 MB, 113 MB of objects for 96 MB). With
  `LIFTER_AGAIN=0`: 1,592 s, so the loops that count (28,024 in 16,445 functions) are 7 % of it. One file alone:
  40 s as lifted before the merge (16 MB of C), 386 s after (20 MB), and 394 s with `main`'s higher limits for
  clang's memory analysis, so they are not it either. What is left is the C itself: every flag helper inlined, and
  guest memory as an object of its own, which lets clang keep the registers out of the `Cpu` across guest stores.
  That is what made Stockfish faster; on ezEngine's code clang pays for it.
- **Which pass.** `-ftime-report` on that one file: `GVNPass` is 357 s of 392 s (91 %). Tried on the same file, on
  the M1: its memory dependence bounded (`-memdep-block-number-limit=20`: 388 s; `=50` with
  `-memdep-block-scan-limit=50`: 389 s), so the limits are not what it spends; `-enable-load-pre=false`: 190 s;
  `-enable-gvn-memdep=false`: 37 s, the time before the merge, and an object of 6,662,919 bytes for 6,668,926. So
  the time is GVN's search for the store a load depends on, and without it the code is the same size.
- **What it costs at run time.** Stockfish (`main`'s yardstick) built both ways on the 4-core Linux machine, nothing
  else running: its build 1,320 s, and 459 s without the search; `bench`, three runs each taken in turn, 343,733,
  355,777 and 362,963 nodes a second, and 329,975, 338,654 and 338,058 without: 5.3 % slower, the same 2,497,913
  nodes. So it is not the default. A recipe's `opt` now takes LLVM's own options after clang's level
  ([spec/recipe.md](spec/recipe.md)), and the three ezEngine recipes say `-mllvm -enable-gvn-memdep=false`. What
  ezEngine loses at run time is not measured yet (its frame waits for the GPU process, not for its own thread).
  Asteroids built so on the 4-core Linux machine, two compiles at a time: its 16 files of C in 868 s (the image in
  907 s), and its session twice in Node, strict, on the virtual clock: `start` at frame 901 and `shooting` at 1,135
  both times, the frames of the build before the merge. Testing Chambers the same way: its 32 files in 1,423 s (the
  image in 1,568 s), `main` at frame 3,597 and `walked` at 3,846 on two runs.
- **On the M1, so built** (2026-12-08, the branch at 4c7cb44): Asteroids in 214 s (its C in 171 s; 1,753 s before
  the option), Testing Chambers in 358 s (275 s). Both images have the digests of the Linux machine's builds, to the
  byte. In Chrome on the M1's GPU, each session twice on the virtual clock: Asteroids' two shots the same to the
  pixel, their mean colour that of the build checked before the merge (13.33, 27.99, 39.42); Testing Chambers'
  `main` and `walked` 0.24 % and 0.02 % of pixels more than 2 levels apart (0.65 % and 0.53 % before), mean levels
  52 and 60 as before. On the host's clock Testing Chambers ran at 37.1 frames a second up to `main`.

### The exit (fixed)

After Escape the engine asserted as it exited, `Allocator 'GALDevice' leaked 4 allocation(s)`
(`ezMemoryTracker::DeregisterAllocator`): the permutation whose geometry shader was refused ([above](#the-geometry-shaders)).
With the shader made, the exit went on and did not end: the app's main thread waited for ever in
`ezTaskSystem::WaitForCondition`. A CPU profile of the stuck run (Node, `--cpu-prof`) gave the whole chain:
`ezGameApplicationBase::Deinit_UnloadPlugins`, `ezPlugin::UnloadAllPlugins`, `ezPlugin::EndPluginChanges`,
`ezStartup::PluginEventHandler`, `ezStartup::ReinitToCurrentState`, then `ezUtilities`' config file resource
subsystem starting again, which sets its missing-resource fallback, which waits for a resource the shutting-down
resource manager never loads. On Windows that subsystem is gone by then: `ezUtilities.dll` is imported by plugins
only (Kraut's), the plugin's last `FreeLibrary` frees it too, and its static objects (the subsystem's registration)
are destroyed. Our loader loaded the DLLs a plugin imports but never freed them. Now each on-demand module that
imports another holds one reference to it, as Windows' loader counts them (`rt/process.c`), and `fixtures/dll`
checks it: a plugin loaded with `LoadLibrary` brings the DLL only it imports, one `FreeLibrary` of two keeps both, the
last frees both (it fails without the change). Testing Chambers' session in Node now ends with status 0, no assert,
no leak, its checkpoints at the same frames.

## Progress

- **EZ0** (census, recipes and oracle): a zip step's `files`; `pisco census` lifts a recipe's `[code] load`; three
  recipes with listings and sessions; the oracle runs the release on Direct3D 11; this page.
- **DX0** (the Direct3D 11 fixtures): four programs of our own with real shader model 5.0 bytecode, their output
  and pictures under Wine (`tests/run.sh d3d11`).
- **DX1** (Direct3D 11 on the GPU ring): `d3d11.dll` on Direct3D 12's records, the swap chain on a Direct3D 11
  device, per-stage bindings in the back end; triangle, cube and rtt in Chrome against Wine's pictures.
- **DX2**, first part (compute): dispatches, structured buffers and unordered access views from tables; the
  compute fixture's numbers in Chrome are Wine's.
- **DX2**, second part: `GenerateMips`, unordered access views cleared, slices of arrays, cubes and 3D textures as
  targets, multisampling with a real resolve, queries without waiting (occlusion counted), the context's `Get`
  methods; geometry, hull and domain shaders and deferred contexts refused with `E_NOTIMPL`. The `textures` and
  `msaa` fixtures in Chrome are Wine's pictures (0 % of pixels more than 2 levels off) and print what Wine prints.
- **SH0** (DXBC to WGSL): `tools/dxbc-wgsl/dxbc2wgsl.mjs` through `tools/shader-prep.mjs`; the release's 234 cached
  shaders, 185 different: 183 translated and valid in naga, the two geometry shaders not translatable; a compute
  fixture's results Direct3D 11's in Chrome (`tests/run.sh dxbc`).
- **SH1** (the image carries its shaders): a recipe's `[shaders] translate`; `ez-mesh-render`'s image has its 183
  translated shaders in its `shaders` layer.
- **SH2** (shaders compiled at run time): a DXBC shader without WGSL in the image is translated by the GPU back end
  from the bytes its pipeline state carries, in the page and in Node (`web/gpu/dxbc2wgsl.js`); a fixture's frame is
  the same, byte for byte, as with the WGSL made ahead of time (`tests/run.sh rtshaders`).
- **AU0** (WASAPI's shared mode): `rt/windows-x64/wasapi.c` answers `CoCreateInstance` of the device enumerator
  with one render endpoint (its friendly name and the engine's format in its property store), the audio client
  (versions 1 to 3) and its services: the render client, the clock, the session's and the stream's volumes, the
  session control. A stream is a source of `rt/mixer.c`: PCM of 8 to 32 bits or float, up to 8 channels, any rate
  with `AUTOCONVERTPCM` (linear interpolation). An event-driven stream's event is signalled every 10 ms the mixer
  plays. On the virtual clock a wait on that event moves the clock to the stream's next period, as a `Sleep` does
  (`rt_wait_device`, from `rt_wait`). The device's numbers are Wine's: periods of 10 and 2.67 ms, a buffer of at
  least three periods, the same error codes for calls out of order. `fixtures/wasapi` plays 440 Hz in the mix
  format, polling the padding, then 660 Hz as 16-bit PCM at 44.1 kHz, waiting on the event. In Node, strict, it
  prints Wine's 73 lines on the virtual clock and on the host's; its sound is two seconds at -15.1 dB, the same
  samples on two runs; Wine's recording sounds 2.6 s at -16.8 dB (Wine plays on the wall clock and underran on the
  busy machine it was recorded on). Not done: exclusive mode, capture devices, device notifications,
  `IAudioEndpointVolume`, `ActivateAudioInterfaceAsync`. On the host's clock the mixer runs 50 ms ahead, so a
  stream whose buffer is shorter than that starts with a gap.
- **MEM3** (wasm64 images, the high heap): a recipe asks for a 64-bit memory with `[hints.pisco] width = "wasm64"`.
  The samples' Dev build reserves all of the low 4 GiB at start ("Reserved 3757 MB of low-memory"), which ends a
  wasm32 build, as nothing is ever above 4 GiB there. `memory64.exe --lowmem` does the same: as wasm64 it reserves
  3,894 MB, its next blocks are past 4 GiB, and it uses 86 MiB. So the samples are built as wasm64. Doom
  (`xbox-series`) is not built as wasm64: its graphics memory carries tags above bit 32 (`rt/xbox-series/xmem.c`),
  which wasm32 drops and wasm64 would read as addresses.
- **MEM**, the GPU above 4 GiB: the GPU ring's guest addresses 64 bits where they were 32 (a resource's backing, a
  fence, a read-back's destination), the back ends' reads of a 64-bit memory past 4 GiB, D3D12's GPU-only addresses
  above wasm64's 16 GiB. The Direct3D 11 fixtures and a Direct3D 12 one built as wasm64 with the high heap print and
  draw what their wasm32 builds do, in Node and Chrome, against Wine's (`tests/run.sh d3d11w64`;
  [memory.md](memory.md#the-gpu-above-4-gib-2026-12-06)).
- **EZ2** (the first frame, [above](#toward-the-first-frame-ez2)): MeshRenderSample as wasm64 draws its torus and
  sphere in headless Chrome as under Wine. On the way: LF1 and LF2's switches, a zip's times kept (the shader
  cache is used), Microsoft's `d3dcompiler_47.dll` lifted for the sample's own two shaders, translated at run
  time (SH2), a fence on an empty batch, and an sRGB back buffer presented as its bytes.
- **EZ3**, first part (the imports, [above](#what-asteroids-and-testing-chambers-import-ez3-first-part)): the 27
  functions Asteroids and Testing Chambers import that nothing answered; `D3DReflect` reads the release's 234
  cached shaders as Microsoft's did (`tests/run.sh d3dreflect`). Neither image is built yet.
- **DX3** (Asteroids' first frame on the GPU, [above](#asteroids-first-frame-on-the-gpu-dx3)): a depth buffer read
  as a float texture through a copy, a stage's textures past WebGPU's 16 folded where they are the same view,
  empty slots as zeros, tables as long as the shader's registers, `BufferEx` views, empty vertex buffer slots. The
  frame shows Wine's asteroids and ships in headless Chrome.
- **DX4** (indirect draws, [above](#indirect-draws-and-the-renderers-calls-dx4)): `DrawInstancedIndirect`,
  `DrawIndexedInstancedIndirect` and `DispatchIndirect` with their arguments on the GPU; every method ezEngine's
  renderer calls answered or refused on purpose, 24 of the 37 stubs of `d3d11.c` answered; geometry shaders kept
  refused (loading material and debug meshes only); the null back end's texture-write check by the format's blocks.
  `fixtures/d3d11/indirect` in Chrome is Wine's picture and numbers.
- **EZ3**, input ([above](#raw-input-ez3-input)): raw input for 64-bit apps, `WM_INPUT` and `GetRawInputData` at
  64-bit Windows' layouts, with the legacy keyboard and mouse messages after it unless `RIDEV_NOLEGACY`;
  `fixtures/rawinput` prints the same 40 messages on every run (`tests/run.sh rawinput`). Not yet played on
  Asteroids' image.

- **EZ4**, first part (the UCRT, [above](#what-testing-chambers-imports-from-the-ucrt-ez4-first-part)): the 14
  functions of the Universal C runtime `ezPlayer.exe` imports that nothing answered: the wide file functions,
  `fgetwc` / `fputwc`, the time names and `_Strftime`. `fixtures/ucrt` prints Wine's 183 lines. The image is not
  built yet.
- **EZ4**, started ([above](#testing-chambers-started-ez4)): the image built; room for its 12,923 imports, which
  overran the runtime's tables of 8,192 and its locks after them; `fxsave` in programs, for FMOD.
- **LF3** (FMOD's memset, [above](#fmods-memset-lf3)): a switch whose sum lands in the base register, in the C
  runtime's `memset` of `fmod.dll` and `fmodstudio.dll`. None of the other 912 `jmp reg` in Testing Chambers' 41
  modules is a switch.
- **LF4** (flags into a chunk, [above](#flags-into-a-chunk-lf4)): a jump into another lifted function that reads
  the flags first passes them in the Cpu; ezFoundation's `ReplaceSubString` took the wrong path without them. 2,185
  such jumps in Testing Chambers' 41 modules. The image is not built again yet.
- **LF5** (a loop across chunks, [above](#a-loop-across-chunks-lf5)): a function's chained chunks are lifted with
  it, so a jump between them is a `goto`; ezCore's bounding-box loop, which overflowed Chrome's stack, is one
  function. In the 41 modules 325,660 functions become 255,886, LF4's 2,185 flag stores 6.
- **EZ4** (the main loop, [above](#testing-chambers-the-main-loop-and-its-first-pictures-ez4-ez5-first-part)):
  Testing Chambers in Node, strict, loads its scene and presents frames for 50 minutes with no import unanswered.
- **EZ5**, first part (the same section): its scene draws in Chrome on an Apple M1's GPU, after LF5, a readback
  merged a buffer, and storage textures in the bound view's format; its session's two checkpoints at 17.4 frames a
  second. Asteroids there: 60.5 frames a second.
- **EZ7**, first part ([above](#testing-chambers-frames-a-second-ez7-first-part)): 17.4 to 29.7 frames a second:
  `Present`'s pacing for a late frame, no read back of a buffer the app cannot read, and **LF6**, direct calls
  between the lifted images (123,244 sites). The page's thread and the GPU process limit it now.
- **EZ5, EZ6: the oracle** ([above](#wines-testing-chambers-ez5-ez6-the-oracle)): the release unpacked with its NTFS
  times (`tools/oracle-wine/zip-times.py`), so that Wine compiles no shader; Testing Chambers under Wine on llvmpipe
  measured: a frame every few minutes once the scene is up, two runs 0.35 % apart (more than 2 levels) on the same
  frame, its sound an ambience at -26 dB.
- **Held bytes** ([above](#testing-chambers-frames-a-second-ez7-first-part)): what the GPU wrote of a buffer the
  app cannot read is held, not uploaded over. Asteroids' shots have Wine's 26 rocks at Wine's places again, and
  Testing Chambers' room is lit; two runs of Asteroids on the virtual clock are the same, every pixel
  ([above](#the-same-on-two-runs)).
- **The merge with `main`** ([above](#with-mains-lifter-the-merge)): one fault of LF4 with `main`'s loops fixed;
  ezEngine's build takes 8 times longer with `main`'s lifter.
- **EZ6** ([above](#testing-chambers-sound-ez6)): Testing Chambers' sound in Node on the virtual clock against
  Wine's recordings: the ambience at -24.3 dB for Wine's -25.9 and -25.0, the same peak (-10.9 dB), the same on
  both channels; the shot is heard in ours. `SW_AUDIO_WAV` now holds what several threads mix.
