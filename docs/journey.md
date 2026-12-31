# The journey so far (2026-11-25)

(Since §3.22 the project is PISCO, with several runtimes. The sections are kept as they were written, except a few
finished milestone logs, which are shortened here; their full text is in [folded.md](folded.md).)

A log of how this project came about, what was built, what we measured, what got in the way, and what we
learned. For the current state in one page see [status.md](status.md); for the first run on a real title see
[first-run.md](first-run.md).

## 1. The question

> How hard would it be to run the Xbox version of Minecraft on the web, or locally on macOS and Linux, using
> [XCL](https://github.com/ivall/xcl)?

**What XCL is** (four days old at the time, GPL-2.0-only, Rust): a Windows-only compatibility layer. It loads an
Xbox Series (GDK) game's x86-64 executable and runs that code *directly on the PC's CPU*. It replaces only
the console's own libraries (`kernelx`, XGameRuntime, `d3d12_xs`, …), forwards everything else to real Windows
and real D3D12, and recompiles the console's RDNA2 GPU code to HLSL → DXIL. Minecraft Preview (Bedrock, the
Xbox Series build) is listed as fully playable, offline and in trial mode.

**What we found about the obvious routes:**

| Route | State found in XCL's tracker | Verdict at the time |
|---|---|---|
| Linux: `xcl.exe` under Wine + vkd3d-proton | Runs since XCL PRs #92/#93; needs a **patched vkd3d-proton** (XCL swaps vtables of D3D12 objects, vkd3d-proton asserts on vtable identity, #175/#241) and a Wine with `userfaultfd` write watches. A heavy retail title reaches 30 fps; nobody had shown Minecraft. | moderate, mostly others' work |
| macOS: CrossOver + Apple's D3DMetal + Rosetta 2 | A fork (#258) reaches a retail title's menus on an M5 Max, with many workarounds (no `OpenExistingHeapFromAddress`, no FP64, 32-lane waves, instructions Rosetta lacks). Apple: **macOS 27 is the last release with general Rosetta.** | hard, with an expiry date |
| A browser tab | XCL needs a host x86-64 CPU, Windows itself, and D3D12. A browser has none of the three. | first judged "not realistic" |
| Bedrock without XCL | The Windows GDK build of Bedrock already runs on Linux under Proton with WineGDK (BedrockOnLinux 2.0, with sign-in and Realms); Xbox Cloud Gaming has a Minecraft page | a shortcut if the goal is only "Bedrock on Linux" |

## 2. The turn: build the operating system in WebAssembly

The answer "not realistic" was challenged: *you can implement the OS kernel on wasm.* That reframed the
problem into three parts we would build ourselves, each with a precedent:

1. **A CPU** — not an emulator but a **static recompiler** (the "lifter"): x86-64 → C → WebAssembly, ahead of
   time. Precedents: UEWASM (Unreal Engine games to wasm), the PS2 web recompilers. Dynamic emulators were
   ruled out by their own numbers (the fastest 64-bit one reports ~2 fps in 3DMark06).
2. **An operating system** — the Windows and console APIs the title calls, implemented in a runtime linked
   into the same wasm module. Precedent: VIctory's open PR #526 runs a title on native Linux with its own
   kernel32/ntdll/UCRT.
3. **A GPU API** — D3D12.X → WebGPU, with the console's shaders translated to WGSL. This is the risky part
   (WebGPU has no mesh shaders, no bindless heaps, no 64-bit integers, no shared CPU/GPU memory).

We also looked at [VIctory](https://github.com/Marvisak/VIctory) (GPL-3.0, one title, not Minecraft). It has
good ideas (its own D3D12.X objects instead of patching the host's, copying title memory to the GPU instead
of sharing it), but GPL-3.0 code cannot be mixed with XCL's GPL-2.0-only code. Once it was settled that the
new project may use GPL-2.0 code, **the project became GPL-2.0-only and XCL is its code donor**; VIctory
stays a source of ideas.

Both repositories are cloned (with XCL's macOS fork branches and its Linux PR) under the workspace's
`.context/repos/`.

## 3. What was built, step by step

### 3.1 The first slice: a Windows program running in Node
- Test title: Rust `no_std`, linked by `lld-link` into a real Windows PE with kernel32 imports.
- Lifter (`crates/lifter`, Rust, iced-x86 decoder): functions from `.pdata`, call targets, code pointers in
  data; one C function per guest function; registers and flags as C variables; `call`/`ret` push and pop the
  guest stack and use the wasm call stack for control.
- **7/7 checks** on the first evening. Bugs on the way: 8-bit registers numbered wrong (`spl` vs `ah`),
  functions only reachable through pointers in data, `__multi3` (128-bit multiply) missing in wasm.

### 3.2 wasm32 or wasm64 (measured, `docs/memory.md`)
- clang 15 crashed compiling SIMD for wasm64 → switched to **wasi-sdk 34** (clang 23).
- On a CPU benchmark (same source compiled natively for comparison): wasm64 costs **0–45 %** over wasm32;
  lifted code is **1.3–6×** slower than native on these workloads.
- Placing all guest memory above 5 GiB in wasm64 worked with **157 MB resident**: untouched address space
  costs no RAM in V8. But Safari only has memory64 behind a flag.
- Decision: **wasm32 by default**, switch per title. Images based at `0x140000000` are rebased below 4 GiB
  using their relocations.

### 3.3 A real runtime
- Rewritten on **wasi-libc with threads**: malloc, strings and formatting come from libc; in wasm32 a guest
  pointer *is* a runtime pointer, so guest `malloc` is the runtime's `malloc`.
- Windows process model: per-thread TEB (`gs` base), implicit TLS and TLS callbacks, handles, events,
  semaphores, mutexes, critical sections, SRW locks, condition variables, `WaitOnAddress`, one-time init.
- **One guest thread = one worker** over one shared memory. Node: the main thread only supervises, so an exit
  from any thread ends the process even while others block. Browser: see roadblock R3.
- Threads title: **9/9** in Node and in headless Chrome.

### 3.4 A real program: Stockfish 19
Chosen because it is a real, demanding 64-bit Windows program (the official MinGW build, 103 MB with its
neural net embedded), uses threads, a C++ runtime, file mappings, and has **a deterministic oracle**: its
`bench` node count is published in the release commit (`Bench: 2497913`).
- Census: 15,600 functions, **3.09 M instructions**, 181 imports. The "universal" binary carries ~8 copies of
  the engine for different CPUs; functions using AVX or later are left out, and the virtual CPU's CPUID
  reports SSE4.2 + POPCNT, so the engine picks its SSE path.
- Lifted: atomics (`lock` RMW, `xchg`, `cmpxchg` → wasm atomics), string instructions, bit operations,
  x87 (as doubles), CPUID, ~60 more SSE instructions.
- Image data is read from the user's `.exe` at start instead of being embedded in the generated C.
- First result: correct but slow (~3,000 nodes/s). A tick profile showed **90 % of the time in two NNUE
  functions** whose SSE helpers were scalar lane loops. Rewriting them on wasm SIMD (`pmaddwd` is
  `i32x4.dot_i16x8_s`, `pmaddubsw` is widening multiplies + a saturating pairwise add, …) and compiling at
  `-O2`: **105,700 nodes/s in Node, 110,800 in Chrome** (35× faster).
- **Result: 2,497,913 nodes — exactly the published signature**, in Node and in Chrome. Every instruction it
  ran was lifted correctly.

### 3.5 Exceptions (`rt/seh.c`)
- Windows x64 SEH over the image's own unwind tables: `RtlLookupFunctionEntry`, `RtlVirtualUnwind` (all
  unwind codes), `RaiseException` dispatch, `RtlUnwindEx`, `RtlCaptureContext`, vectored handlers,
  `__C_specific_handler`.
- Resuming: a lifted function with landing pads registers a `setjmp` landing tagged with its entry stack
  pointer; restoring a context finds that frame, loads the registers and `longjmp`s to the pad's label.
- The lifter finds landing pads in GCC/LLVM LSDAs and C scope tables.
- C++ title (llvm-mingw, libc++ + libunwind): **7/7** in Node and Chrome — throws through frames with
  destructors, `catch (...)`, `std::exception`, rethrow, throw inside a catch block, in a thread.

### 3.6 Several images: a title and the DLLs it ships
- The lifter loads the exe and every DLL beside it that it imports, rebases each into its own slot, binds
  imports between them at lift time, and emits a module table. The runtime reads each module from the
  title's folder by name, applies relocations per module, gives each its TLS index, runs `DllMain` on process
  and thread attach, and `LoadLibrary` / `GetProcAddress` see real modules.
- DLL title: **7/7** (static and dynamic imports, `DllMain`, `thread_local` in the DLL, an exception crossing
  from the DLL into the exe).

### 3.7 The console layer, checked against XCL's own console title
XCL's test title (a fake console executable importing kernelx, XGameRuntime, XMem, …) was built for
`x86_64-pc-windows-gnullvm` with llvm-mingw, together with its game DLL and llvm-mingw's `libunwind.dll`, and
lifted as one title.
- New modules: **VFS** (`rt/vfs.c`: console drives `G:` `GAME:` `D:` → the title's folder read-only, `S:`
  persistent local storage, `T:` temp; writes copy the file into an in-memory overlay; deletes leave
  whiteouts; listings merge), Win32 and ntdll **file APIs** over it, CRT streams over it, and **`rt/gdk.c`**:
  kernelx, XMem physical pages, XGameRuntime (task queues in all modes, XAsync, offline XUser, saves, PLS,
  package identity from `MicrosoftGame.config`, networking hints), the console screen (user32/DWM), a
  GameInput object whose COM methods are runtime functions.
- Imports nothing implements become **logging stubs** (E_NOTIMPL for the console's HRESULT APIs), as in XCL.
- Result: **28 of 50 checks in Node and in Chrome** — every CPU-side check except 3 that assume XCL's own
  above-4-GiB memory layout. The other 19 are D3D12.X, DirectStorage, Media Foundation and XAudio2: not
  started.

### 3.8 Ready for Minecraft
- `crates/shaders`: XCL's RDNA2 decoder (with its generated tables), its console shader container parser, and
  a `shader-census` tool that finds console shaders in any file of a title's folder. 19/19 tests, including
  XCL's LLVM corpus check of the decoder.
- `tools/census.sh`: one command for a title's lifter census, import status by DLL, and shader census.
- `docs/first-run.md`: the runbook for the day the files are here.

### 3.9 Graphics, sound, input, saves: Doom as a console title (2026-11-24)
The ladder agreed for graphics is SimpleTriangle → SimplePBR → Doom → XCL's graphics checks → Minecraft
(`.context/series-web/` in Horizon holds the plan and the research). This session went straight to the third
rung, Doom, because it needs the whole shared core anyway; SimpleTriangle and SimplePBR are still to do.
- **The title** (`fixtures/doom`): doomgeneric (pinned) and Freedoom, with a platform file written against the
  console's interfaces: `D3D12XboxCreateDevice`, display back buffers, the frame clock
  (`SetFrameIntervalX` / `ScheduleFrameEventX` / `WaitFrameEventX`), `PresentX`, GameInput (keyboard and
  gamepad), XAudio2 (Doom's sound effects as source voices) and XGameSave (its folder holds the config and
  saves). Our own header (`xbox.h`) declares them, with the console's slot order from XCL's findings. Built
  with llvm-mingw; the shader is DXIL from the public `dxc`, its root signature inside the shader.
- **D3D12 / D3D12.X front end** (`rt/d3d12.c`): COM objects with vtables generated from the PC layout
  (`rt/d3d12_layout.gen.h`) and the console's differences; command lists recorded as words; one ordered ring
  (`rt/d3d12_cmd.h`) of resources, root signatures, pipeline states, submissions, fences and presents.
  Descriptors are 32-byte records in guest memory; render-target and clear descriptors are copied into the
  stream when recorded, descriptor tables are read when the GPU runs them.
- **Back ends**: `web/gpu/null.js` in Node (completes fences and presents, checks every shader has a
  translation, writes a trace); `web/gpu/backend.js` in the page (WebGPU: passes opened lazily with pending
  clears, pipelines made at draw time per state, root signatures resolved per binding, CPU-visible buffers
  uploaded from guest memory when a submission uses them, presents drawn into the canvas).
- **Shaders**: `tools/shader-prep.mjs` finds every DXIL container in a title, `tools/dxil-wgsl/dxil2spv`
  (our driver over dxil-spirv's C API: fixed binding scheme by register, vertex inputs by signature row,
  `BaseVertex` dropped) and naga (`--keep-coordinate-space`) make `shaders/<digest>.wgsl` beside it.
  SimpleTriangleDesktop's two shaders go through too (inputs `SV_Position`@0, `COLOR`@1).
- **XAudio2** (`rt/xaudio2.c`): voices mixed in C into a 48 kHz stereo ring in shared memory on wall-clock
  time; the page plays it with an AudioWorklet. **GameInput**: readings from an input block the page fills
  from the keyboard and the Gamepad API. **Saves**: `S:\` is handed to the title from OPFS at start and every
  change goes back (a folder with `SW_SAVES` in Node).
- **Checks**: `-timedemo demo1` with `-hashframes` (time advances only by Doom's own sleeps, so every run
  draws the same frames) against doomgeneric built natively for Linux:
  - in Node, the title's framebuffer matches native on every frame native draws the same way on every run;
  - in Chrome, the frame **read back from WebGPU** equals the title's framebuffer on all 7,155 presented
    frames, and native on all 7,123 stable frames.
  The other 33 frames (the opening melt, and a few single pixels) are frames where Doom draws bytes of its own
  zone headers, which hold pointers: native Doom disagrees with itself on them from run to run (address
  randomisation), and frame 1817 matches once native's memory is placed below 4 GiB like ours.
- **The video** (`fixtures/doom/video.sh`, `out/doom/video/doom-pisco.mp4`): headless Chrome with WebGPU on
  SwiftShader, every frame read back from WebGPU, with the audio track from the mixer ring: title screen and
  attract demo, a new game from scripted keys, the automap, a save, a page reload (a new title process), the
  save loaded back. About 35 frames per second on the CPU-only renderer.

### 3.10 XCL's console checks, all 50 (2026-11-24)
The ladder's fourth rung: XCL's own console test title (`tests/testtitle` of github.com/ivall/xcl, its D3D12.X,
DirectStorage, Media Foundation and XAudio2 checks). Before: 28 of 50. Now **50 of 50 in headless Chrome**
(WebGPU on SwiftShader, every graphics check reading pixels back from the GPU) and 46 of 50 in Node (the 4
checks that read rendered pixels need the WebGPU back end). `tests/gfx/xcl.sh` runs it.
- **The GPU-visible region**: graphics memory (XMemAlloc / XMemVirtualAlloc with a graphics memory type,
  descriptor heaps, buffers) is ordinary linear memory whose address carries a tag above 4 GiB
  (`rt/gdk.c`). wasm32 keeps only an address's low 32 bits, so the title sees the console's region (16 GiB
  up, XCL's four windows) and every access lands in the block. Blocks come first fit from arenas, so
  neighbours are adjacent and merge when freed, as the checks expect.
- **UMA**: on the console device every buffer is guest memory and its GPU address is its CPU address;
  heaps have memory, buffers placed in them alias it, `CreatePlacedResourceX` makes a resource of the title's
  own memory. The back end treats guest memory as the truth: a segment of work uploads the ranges it reads
  and reads back the ranges it writes before anything later runs. Segments end at the console list's memory
  operations (`Write32/64BitValue…X`, `FillMemoryWith32BitValueX`, `CopyMemoryToMemoryX`, `Wait32/64BitValueX`),
  which then run on guest memory in order (`web/gpu/memops.js`, shared with the Node back end).
- **The rest of the console device and list**: `CreateCommandQueueX`, `CreateCommandListX` (the DMA list's
  short vtable), `CreateGraphicsPipelineStateX`, `CreateDerivedPipelineStateX` (patch parts as XCL found them),
  page pools, `GetFrameStatisticsX`, `KickoffX` (the words recorded so far are submitted; later they are
  replayed as state only), `RSSetDepthBiasX` (a pipeline variant; XCL's rule that all-zero turns it off),
  `DrawIndexedX` from title memory, occlusion queries (one WebGPU query per draw, summed per D3D12 query:
  WebGPU cannot nest them), `AllocateUploadMemory`, the AS descriptor format; unmodelled console slots log and
  return 0, as in XCL.
- **New libraries**: `d3d12_xs!D3D12CreateDevice` and `D3D12SerializeRootSignature`, IDXGIDevice1 and its
  adapter (`rt/dxgi.c`), MFPlat's device manager and `MFResetDXGIDeviceManagerX`, DirectStorage
  (`rt/dstorage.c`: file and memory sources, physical-page destinations, status arrays, fences, cancellation
  by tag), XG's texture computer, and `D3DCompile` served from shaders compiled ahead of time:
  `tools/hlsl-prep.mjs` takes the sources a run logs, compiles them with `dxc` and translates them.
- **Textures in title memory** follow CPU writes by hashing their bytes before work uses them (wasm has no
  write protection).
- **XMA2 and Opus**: FFmpeg's decoders (7.1.5, LGPL, built for wasm by `tools/build-ffmpeg-audio.sh`, wrapped
  by `rt/audio_codec.c`) decode a buffer to PCM16 when it is submitted. The wasm build's output is
  bit-identical to a native `ffmpeg` on XCL's packets (6,080 and 960 samples).
- **Bugs found on the way**: XAudio2's structures are packed (a buffer's context is at +36, `SamplesPlayed`
  at +12; Doom's own header had the same mistake); each worker's `performance.now()` counts from its own
  start, so times compared across threads were wrong (one clock for all threads now); `CopyTextureRegion`
  without a box left the box flag unwritten; the allocation size of a 2D array counted one slice.
- **What passing does not mean** (kept honest):
  - Raytracing: only the surface the check looks at (no raytracing tier, the AS descriptor, the two list
    slots). WebGPU has no raytracing.
  - XG's layout is ours (subresources one after another), not the console's tiling: textures a title lays out
    through XG at run time are right, textures tiled ahead of time by Microsoft's tools would not be.
  - A graphics reservation over 1 GiB gets address space only (wasm32 has 4 GiB in all); committing in it fails.
  - A pipeline with a console (RDNA2) shader is created but its draws are skipped: no RDNA2 → WGSL yet.
  - `D3DCompile` knows only sources prepared ahead of time; a new one fails and is logged.
  - A `Wait…X` holds the whole ring (every queue) while it waits; destroyed buffers keep their memory;
    DirectStorage runs on `Submit`, without zlib or BCPack; WebGPU's constant depth bias is an integer.

### 3.11–3.12 A second kind of title: an old Windows PC game, and 32-bit code (2026-11-24)

The question changed from "an Xbox title" to "any Windows game", with Narbacular Drop (2005, 32-bit, Direct3D 9,
DirectInput 8, FMOD 3) as the first. Wine became the oracle (`tools/oracle-wine/`). One traced session showed what
the game uses: 81 Win32 functions of the 186 it imports, no exceptions, no shaders, fixed-function Direct3D 9. Our
own code became GPL-2.0-or-later then ([LICENSING.md](../LICENSING.md)), so code can come from Wine and DXVK.
Milestone M1 gave the lifter a 32-bit mode (PE32, hard and soft function entries, Visual C++ jump tables, x87
precision control) and the runtime a 32-bit guest; the C for 64-bit titles did not change by a byte. Each milestone,
M1 to M7, is in [narbacular-drop.md](narbacular-drop.md) (M2 and M3: [folded](folded.md#narbacular-drop-m2-m3)). Most of R15 to R35 in §4 come from this work, and its
numbers are in §6. The full sections 3.11 to 3.19 are [folded](folded.md#journey-narbacular-m1-m7).

### 3.13 The game starts: a Win32 process for a 32-bit guest (2026-11-24)

Milestone M2. A Win32 start-up layer (now `rt/windows-x86/`) ran the game from its entry point to
`Direct3DCreate9` with the same 81 steps as under Wine, compared by `tools/oracle-wine/trace-diff.py`. The one
difference on the way was the stack-protection cookie (R23). Full text [folded](folded.md#journey-narbacular-m1-m7).

### 3.14 The main loop without a screen: a null Direct3D 9, input, a clock (2026-11-24)

Milestone M3. A null Direct3D 9 device, whose answers come from a probe run under Wine (`d3d9probe.c`), DirectInput
and a virtual clock (`SW_CLOCK`) took the game from its menu into its first level in Node: 6,256 frames, the same log
on every run (R25 to R28). Full text [folded](folded.md#journey-narbacular-m1-m7).

### 3.15–3.19 Pixels, text, sound, an image, played by hand (2026-11-24 to 2026-11-25)

Milestones M4 to M7. The runtime writes Direct3D 9's fixed-function pipeline as WGSL and draws through the same GPU
ring as D3D12. GDI draws text in Liberation Sans. FMOD 3 plays on the one mixer (`rt/mixer.c`). `pisco build` makes
the game an image ([images.md](images.md)). Played by hand in Chrome on an M1: 103 to 355 frames a second. Full text
[folded](folded.md#journey-narbacular-m1-m7).

### 3.20 Step 1: SimpleTriangleDesktop, both builds (2026-11-24)
Microsoft's SimpleTriangleDesktop (Xbox-GDK-Samples), built for Windows by clang-cl and by the real MSVC, runs in
headless Chrome and draws its triangle through WebGPU. `tests/gfx/st.sh` checks it.
- **The C++ runtime DLLs** (`msvcp140`, `vcruntime140`, `vcruntime140_1`, 14.44 redistributable, fetched from
  Visual Studio's package manifest, never committed) sit beside the exe and are lifted with it, as decided.
  The GDK's service DLLs (`libHttpClient`, `XCurl`, `WinPixEventRuntime`) are not: their calls fail offline.
- **Lifter**: SSE4.2's string compares (`pcmpistri`/`pcmpestri`/…: the STL's string search), checked against
  the CPU on 14.4 million random cases with no difference; an AVX instruction now traps where it is instead of
  dropping its whole function (vcruntime's `memcpy` and `memset` have AVX branches the SSE path never takes);
  switch bounds carried through `lea`/`and`/`shr` (memset's tables); MSVC C++ exceptions (below).
- **The PC GDK's XGameRuntime**: `xgameruntime.lib` loads the runtime DLL and reaches each API as a method of a
  COM object `QueryApiImpl` hands out by class and interface id; the families the sample uses forward to the
  console functions (async, XGame, XSystem). The ids and slots are read from the sample's own code.
- **DXGI** (`rt/dxgi.c`, `rt/d3d12.c`): factory, one adapter (the WebGPU device), `CreateSwapChainForHwnd`
  with back buffers that are textures of the D3D12 device, `Present` (60 Hz with a sync interval, or
  `SW_PACE=off`), `ResizeBuffers`, `GetCurrentBackBufferIndex`; `d3d12.dll` imported by ordinal (#101).
- **Windows / CRT pieces** it needed: SList functions, `EncodePointer`, `RtlPcToFileHeader`, `CreateEventExW`,
  the "C" locale's ctype table, wide `printf`, `_wfsopen`, `_wsplitpath_s`, `fgetpos` (it always said 0, so
  `std::ifstream` read empty shader files), and bugs where an import read its arguments again after calling
  back into the title (`XAsyncRun`, `XTaskQueueTerminate`, `__C_specific_handler`).
- **Checks**: frame 120 read back from WebGPU has the clear colour (65,65,65) and a triangle of exactly
  259,200 pixels (960 × 540 / 2) whose centre is 187,137,137, the sample's red/green/blue vertices weighted
  ½, ¼, ¼ and sRGB-encoded; both builds draw the same pixels. The soak (150 s) hashes every frame the same with no
  WebGPU error: 816 frames in one run, 2,378 in another (the count depends on the machine; the test asks for 600).
- **MSVC C++ exceptions (FH3)**: the lifter makes the language handlers named in unwind info, the catch and
  cleanup funclets of each FuncInfo, the functions a throw's ThrowInfo names (destructor, copy constructor)
  and the catch continuations (`lea rax,[continuation]` in each catch funclet) into entries and resume
  points; `RtlUnwindEx` runs consolidated unwinds (vcruntime's `__CxxCallCatchBlock`), and unwinding out of
  a catch block leads back into its function, so a throw inside a catch finds the outer `try`.
  `fixtures/msvc/eh.exe` passes 6 / 6 with Microsoft's real `vcruntime140.dll`, lifted.
- **Not covered**: FH4 (`__CxxFrameHandler4`, what current `cl.exe` emits) is not tested: no `cl.exe` here,
  and clang emits FH3; the MSVC build of the sample throws nothing in normal play.

### 3.21 Step 2: SimplePBR (2026-11-24)
Microsoft's SimplePBR (desktop x64), built by clang-cl with all of DirectXTK12 (`tools/build-gdk-sample-pbr.sh`:
DirectXTK12's 154 shaders compiled by the public dxc, as its `CompileShaders.cmd` does), renders its scene in
headless Chrome: the toy robot, the lettered blocks and the floor with image-based lighting, the HDR skybox
(blurred), sprite-font text, through an HDR target and a tone-mapping pass into an R10G10B10A2 swap chain.
`tests/gfx/pbr.sh` checks it.
- 25 draws a frame (indexed meshes, BC1/BC3-style textures and their small mips, cube maps, constant buffers,
  descriptor tables, a sampler heap); 84 of the exe's 101 DXIL shaders translate, and none of the 17 that do
  not (DirectXTK effects passing arrays between stages) is used by the sample.
- New on the way: `CheckFeatureSupport` answers for root-signature 1.1, format info, GPU address bits,
  architecture1 and zeros for options it does not know; the thread pool's work objects (`ResourceUploadBatch`);
  the C math library in double and float; wide character classes; `rsqrtss` / `rcpss`.
- Back end: buffers carry 64 KiB of room past their end (the translated shaders declare constant buffers at
  D3D12's 64 KiB limit and WebGPU checks the bound range against it); block-compressed copies cover whole 4x4
  blocks (mips smaller than a block); frames in formats other than 8-bit RGBA are converted before they are read
  back (R10G10B10A2 read as bytes had made the first recording look psychedelic). The recorder drops a frame
  cut short when the page stops.
- Checks: 234 frames read back from WebGPU, all equal after start-up (the scene is static without input), 5,800
  draws, none skipped, no WebGPU error. By eye the frame (`out/pbr-shots/frame.png`) shows what the sample's own
  screenshot (`media/image3.PNG`) shows, from the sample's default camera; that screenshot was taken from another
  position, so it is not used as a pixel reference. The title text is greyer than in Microsoft's screenshot.
- Speed: about 2.2 frames per second at 1920x1080 on SwiftShader (CPU rendering), ~56 draws per second.

### 3.22 The scope changes: PISCO, runtimes as peers (2026-11-25)
The project began as "the Xbox Series build of Minecraft in a browser tab", and the sections above read that way.
By now it runs three kinds of title: console titles (Doom, XCL's), 64-bit Windows programs (Stockfish, Microsoft's
two samples) and a 32-bit Windows game (Narbacular Drop). It was renamed PISCO (PISCO Imitates Systems, Compiles
Originals) and reorganised as what it had become ([plan.md](plan.md)): one recompiler, one package format, several
compatibility runtimes that are peers, and hosts. Minecraft is now the Xbox Series runtime's goal, one among several;
the next title is a Windows x86 one (Tag: The Power of Paint).
- **A folder per runtime**: `rt/` keeps the core every title links; `rt/gdk/` what the Xbox Series and Windows x64
  share; `rt/xbox-series/`, `rt/windows-x64/`, `rt/windows-x86/` (was `rt/win32/`) each runtime's own. `gdk.c`,
  `d3d12.c` and `dxgi.c` were split by their sections; each build profile kept the same imports to the name.
- **A base per runtime**, and the bases are the only list of the runtime's files (`pisco sources`;
  `tests/run.sh layout`); `tools/build-title.sh` takes `BASE=` instead of `PROFILE=`. A Windows x64 title no longer
  links the console's libraries (two calls the core makes into them have a stub, as on Windows x86). One title of
  each base is built as an image twice with equal digests (hello32, hello64, Doom, Narbacular Drop).
- **Commit 2f16767 (steps 1 and 2) made to conform**: it had added Win64-only code to files every title links. The C
  maths, printf's argument reader, ucrt's `__stdio_common_*`, the SList and lock cells now follow the guest's width;
  `fixtures/crt32`, a 32-bit program on `msvcrt.dll`, prints what it prints under Wine (and showed msvcrt's
  three-digit exponents, `1e+004`). Direct3D 9's GPU buffers lost the 64 KiB tail meant for D3D12's. The samples'
  tests became `tests/run.sh st` and `pbr`, which say why they skip when the samples or SDKs are not there.
- **Per-title workarounds are recipe options**: Narbacular Drop's heap fill is `[quirks] heap_fill = 0xCD`.

### 3.23 Tag: The Power of Paint, a title whose shaders are compiled while it runs (2026-11-25)

Tag hands 16 HLSL effects to Microsoft's D3DX at start-up. D3DX comes from the installer's cab and is lifted
beside the exe like any other code; its compiler, run as lifted x87 code, writes the same 46 bytecodes as under
Wine, and a Direct3D 9 shader translator (`rt/windows-x86/d3d9_sm.c`) turns them into WGSL. What the comparison with
Wine found along the way was rarely where we looked first:

- 32-bit `GetSystemInfo` was written with the 64-bit layout, 12 bytes too long: it overwrote a saved EBP, and D3DX's
  preprocessor failed far from the cause.
- `HeapSize` answered malloc's rounded-up size; the CRT grows its `atexit` table when `HeapSize` says it is full,
  so the start-up's calls differed from Wine's until it answered the size asked for.
- Every translated shader carried `bitcast<f32>(0x7f800000u)` for `log 0`. naga accepts it; Chrome's Tint refuses a
  constant expression that is not finite, so in Chrome no title shader compiled at all.
- With the shaders running, every wall was flat grey. The guess was the lighting; the shader, run on the CPU from
  its WGSL, was right. The cause was a texture: each wall's paint map is a render target the game fills from a
  system-memory copy with `UpdateTexture`, and bytes written into a render target never reached the GPU.
- FMOD Ex: Tag's `fmodex.dll` keeps a finished channel's handle valid and names a sound by its file name without
  folders. Our first FMOD Ex, written from the documentation, did neither, and the game polled dead channels and
  loaded sounds again.

The plan's save check, "AutoSave.xml survives a reload", rested on a census line that was wrong: `AutoSave.xml` is a
level shipped with the game and never written. What Tag writes is `TAG.ini`.

### 3.24–3.25 A fourth runtime, Linux: fastfetch and neofetch (2026-11-26)

The Linux runtime imitates the kernel at the `syscall` instruction. unkernel, the kernel compiled to wasm with an
aarch64 emulator for programs, was weighed as the way to run them and not taken: it would have used nothing of
PISCO. fastfetch ran first. neofetch, a bash
script, needed processes: fork copies the memory into a new instance, and the child enters the guest at return
addresses. [neofetch.md](neofetch.md) has what neofetch took, and fastfetch's is
[folded](folded.md#fastfetch-what-it-took); the full sections are [folded](folded.md#journey-linux-runtime-fetch).

### 3.26 Desire: a Direct3D 12 game on its own engine, and MSVC's FH4 (2026-11-26)

Desire (DESI:Re v0.1), a small maze escape on its author's C++20 / Direct3D 12 engine, is the Windows x64
runtime's first third-party game ([desire.md](desire.md)). It came as a zip with no installer and without
Microsoft's C++ runtime, compiles its HLSL with `D3DCompile` when it starts, reads PNGs through WIC and draws its
maze from `std::random_device`. Wine ran it on vkd3d and lavapipe from the first try, which made it the first
Direct3D 12 oracle. What the comparison found:

- **Random, but repeatable**: Wine's relay of its own `msvcp140` prints what `_Random_device` returned. Our `rand_s`
  never asks the host; given those two values, the maze the lifted `mt19937` writes is Wine's, byte for byte.
- **MSVC's two-level switch** (a byte index table, then a table of offsets) was read with a bound from the wrong
  compare: 35 of Desire's tables were left as indirect jumps, and one of them was the first stray jump.
- **Long log lines were cut at 1 KiB**: the shaders `D3DCompile` logs for compilation reached dxc half written,
  and dxc's errors pointed into Japanese comments that had nothing to do with it.
- **FH4** needed two things: the lifter reading the compressed FuncInfo4 (most functions name a local
  `__GSHandlerCheck_EH4`, not the import), and `RtlUnwindEx` clearing the dispatcher context's `ScopeIndex` for
  each frame. `__C_specific_handler` had left its count there, and FH4's handler aborts on a state it did not set.
- Under Wine on lavapipe the game runs at 2 to 6 frames a second, and its frame time is capped at 0.1 s: held keys
  do not mean distances there, so the walk to the goal is checked in our runtime only, on its virtual clock.

### 3.27 Faster machines, and cowsay (2026-11-27)

Asked what slowed the work most, the answer from the sessions before was compiling lifted C, not the tests. Boat.dev
sandboxes were tried, as an experimental option ([dev-machines.md](dev-machines.md)): a snapshot with the toolchains, the builds and
pisco's caches (`tools/boat.sh bake`, ten minutes), sandboxes from it with this working tree in 15 seconds, and the
test steps on seven of them at once (75 seconds for all, where one machine took a quarter of an hour).

The sandboxes are Ubuntu with gcc 13. The same programs built there showed what one compiler had hidden: a jump
table's bound far from its jump (busybox's `rpm`), and gcc 13's `notrack` jumps, which the lifter did not take for
switches, so perl's parser became a recursion. cowsay, on perl built from its source, was the task that measured
it all: 14 minutes from the first command on a fresh sandbox to six runs equal to native perl in Node and Chrome.

### 3.28 The changelog from files (2026-11-27)

The changelog on GitHub Pages was edited by hand on the `gh-pages` branch after each merge, apart from the code it
described. Now each pull request adds its entry as a file in `changelog/` (the idea of
[changesets](https://github.com/changesets/changesets), without versions: the files stay, the page is drawn from all
of them), and on `main` `.github/workflows/changelog.yml` draws the page again with `tools/changelog.mjs` and publishes
the draft release that holds the entry's video. The eleven entries written by hand became the first eleven files.

### 3.29 Medal of Honor: Allied Assault's demo: OpenGL, and Miles (2026-11-27)

The demo of Medal of Honor: Allied Assault, on Ritual's version of the Quake III engine, is the first OpenGL title
and the first whose game code is DLLs the engine loads itself ([mohaa.md](mohaa.md)). It came as a zip around a Wise
installer around an InstallShield 6 setup; `pisco build` now reads both formats without running either. Under Wine it
ran on Mesa's llvmpipe once Mesa's extension list was cut to 2001's: the engine copies it into a 4 KiB buffer. What the
comparison found:

- **MMX had been lifted as SSE**: an MMX instruction the lifter recognised was emitted on `xmm0`-`xmm7`, silently.
  The engine's memory fill needs MMX whatever the processor says, so MMX got registers of its own, and a fixture
  written in assembly (a compiler of today makes SSE2 of MMX's intrinsics).
- **wsock32 is not ws2_32 by number**: three ordinals differ, and the engine's `ioctlsocket(FIONBIO)` had been an
  `inet_addr`, which left its socket blocking.
- **The engine reads the mouse buttons from the messages' `MK_*` bits**, and Narbacular Drop's menu, once window
  messages arrived at all, followed them: a mouse DirectInput holds exclusively gets none, on Windows and now here.
- **OpenGL viewports may reach past the window**; WebGPU's may not. The menu's room was drawn squeezed until the
  vertex stage learnt to keep OpenGL's mapping for the part inside.
- **A triangle turns the same way on the screen in every API**: the front face had been turned over, and nothing in
  the menus (culling off) showed it; the level's ground and crates were missing.
- **Configure.exe**, which the first start runs and which writes the settings for the machine it finds, is not run:
  the recipe gives the files it wrote under Wine, and the oracle starts every run from that state.

### 3.30–3.34 Linux itself as an app, K0 to K4 (2026-11-27)

The kernel is lifted like any other app, on a runtime that imitates a small machine (`rt/microvm-x64/`). Compiling it
to wasm and running User-Mode Linux were weighed (that research is [folded](folded.md#kernel-as-an-app)). A
300-line kernel of our own tested the machine first. Then Linux 6.18 (636,773 instructions, one 42 MB module)
booted, ran busybox's `/init` and gave a shell (`pisco build recipes/linux`). One fix reached every 64-bit app: the
emitters had taken control registers for general ones (`mov cr3, rax` wrote RBX). The later
steps are [folded](folded.md#linux-on-the-machine), as are K0 to K3 ([folded](folded.md#linux-k0-k3)) and the full sections
([folded](folded.md#journey-linux-kernel-k0-k4)). It was removed on 2026-12-21, [below](#what-we-took-out-the-lifted-linux-and-android-2026-12-21).

### 3.35 Daggerfall on a DOS runtime (2026-11-28)

The lifter reads the 32-bit LE program inside `FALL.EXE`. The DOS runtime supplies the extender and hardware
services it uses. The renderer patches instructions and copies lighting routines to the heap, so the lifted code
reads the patched fields where the routines run. The game reaches Privateer's Hold in Node and headless Chrome,
with sound through the lifted HMI drivers. [The Daggerfall guide](daggerfall.md) has the run instructions and
comparison with DOSBox.

### 3.36 An Atari 2600 cartridge, checked against Stella (2026-12-01)

Montezuma's Revenge (Parker Brothers, 1984) is the first app that is not x86. The lifter reads its 8 KB as 6502
code at every byte, a C function for each 1 KB unit in each of the four windows Parker Brothers' E0 scheme maps it
into. The `atari-2600` runtime draws the TIA's picture as the beam goes, from the cycles the lifted code counts, and
runs the RIOT's timer and the TIA's two voices. Stella, through ale-py, is the oracle: `tests/run.sh montezuma2600`
plays two games from seeds to their end and the recipe's session through `pisco build` and `pisco run`, and the
RAM and the picture are Stella's at every frame. [The Montezuma page](montezumas-revenge.md) has the plan and the
numbers.

### 3.37 The Atari 800XL's cartridge, with no OS ROM (2026-12-01)

The 800XL's Montezuma is a 16 KB cartridge at 0x8000, the same 6502 lifted by the same front end. Its census found no
call into the OS's ROM: the game counts only on the OS's reset and its vertical blank (the shadow registers copied
into ANTIC and GTIA, the joystick, its own routines called). The `atari-800xl` runtime does that work in C, and no
OS ROM is needed. ANTIC reads the display list a line at a time, GTIA draws the players
over the playfield, POKEY plays four voices. The game starts, draws and plays in the page; its colours are atari800's
NTSC generator fitted to the screenshots people know. No oracle checks it yet.

### 3.38 Doom's shooting, and GameInput's mouse (2026-12-04)

Asked whether Doom shoots, we measured it by the game's own state: ammunition, the weapon's state and the player's
angle after every frame (`-probe`). In headless Chrome with DevTools input, Ctrl (left or right), a gamepad's B and
its right trigger fired on `main`, and had since the first commit; a click and the mouse's motion did nothing,
because GameInput had no mouse. GameInput now answers mouse readings, and a console app's keyboard and mouse are the
state desktop apps already read (`rt/input.c`), so sessions play on the console runtime too. Native doomgeneric,
given the events the console build gave Doom, plays the same game, probe line for probe line. [input.md](input.md)
has the table, the fixes and what is still missing.

### 3.39 Direct3D 11's shaders, translated by our own code (2026-12-06)

ezEngine's release ships its shaders as DXBC (shader model 5.0), which the DXIL path (dxil-spirv, then naga) does
not read. The first try was vkd3d-shader to SPIR-V, then naga: vkd3d read every shader, and naga's SPIR-V reader
refused 173 of 240 for nine different reasons, each a rewrite of SPIR-V words. DXBC's flow control is already
structured, as WGSL's is, so `tools/dxbc-wgsl/dxbc2wgsl.mjs` writes WGSL straight from the bytecode. All 183 of the
release's shaders that WebGPU has a stage for translate and are valid, and a compute shader of ours gives what
Direct3D 11 gives under Wine, word for word, in Chrome. [ezengine.md](ezengine.md#the-shaders-sh) has the measurements.

### 3.40 Memory past 4 GiB, as wasm64 (2026-12-06)

The wasm64 build of §3.2 had gone when the runtime moved to wasi-libc (§3.3), which is wasm32 only. MEM0 brings it
back for 64-bit Windows apps: wasi-libc and compiler-rt's builtins built for wasm64 here (`tools/setup-toolchain.sh
wasm64`, a port of about 60 lines of edits), hosts that give such a module a 64-bit memory, and `WIDTH=wasm64` in
`tools/build-app.sh`. `fixtures/memory64` writes and checks 3.9 to 12 GiB sparsely (patterns across the 4 GiB
line, SSE and atomics above it, 4 threads, a list over the whole region) and prints what it prints under Wine, in
about 300 MiB resident. On the way: `rt_valloc` zeroed every region with `memset` (8 GiB resident for an 8 GiB
VirtualAlloc), and `lock cmpxchg16b` was not lifted for desktop apps at all. MEM1 runs the same `app.wasm` in
headless Chrome, which gives an 8 and a 12 GiB 64-bit shared memory as Node does. MEM2 gives `VirtualAlloc` its
reserve, commit and decommit by the page; wasm cannot give a page back to the system, so a decommit only marks it. [memory.md](memory.md#memory-past-4-gib-mem0-2026-12-06)
has the numbers.

### 3.41 Speed, after a comparison with DAISY (2026-12-07)

Asked whether DAISY (a recompiler of Windows programs to macOS ones) is better, we measured both on an M1: its
Rosetta path ran Stockfish 3.3 times as fast as PISCO in Node, and its own benchmark 1.5 times as fast; its lifted
arm64 path ran Stockfish at 0.4 times PISCO's speed. What its lifted path does right became changes here: guest
memory is an object of its own to the compiler, so registers stay in locals; a comparison is one compare; the
flags' helpers are always inlined. A loop in a function called once never reached V8's better compiler, so such a
loop now counts its rounds and its function calls itself to go on in the better code.

The work was done twice the same day, in two pull requests that did not know of each other (#196 and #197). Each
had found things the other had not: #196 a lifting bug in `pextrw` that made Stockfish do its NNUE's work twice,
lazy flags, and a faster start; #197 that the flags' helpers stayed calls, a narrower rule for which loops count,
and the direction flag a loop must carry. Each alone made Stockfish 1.7 to 1.9 times as fast on the Linux machine;
together, 2.2 times (152 k to 335 k nodes a second), with a module a third smaller than #196's. On the M1: 203 k
before, 493 k now, 6.1 times DAISY's lifted output and 0.79 of its Rosetta one. DAISY's benchmark is still faster
under both of DAISY's paths. Putting the two together found one more thing neither had: a loop with a call inside
never counted in #197, and a jump into another function's entry had been taken for a loop.
[speed.md](speed.md) has the choices measured and dropped on the way, the numbers, and what is left (calls).


### 3.42 The picture, and a pass that was measured late (2026-12-18)

Asked to make the old games look better, the host got three options that leave the app alone
([rendering.md](rendering.md)): a render scale for Direct3D 9's and OpenGL's targets, anisotropy where the app
filters linearly, and the frame drawn by area into the screen's own pixels. The app still sees 640x480 and reads
back the pixels it expects; a frame at twice the scale, averaged, is the old frame but for its edges.

The pass that draws the frame onto the canvas was written first and measured second. Its first version, with loops
and a `pow` a texel, made Narbacular Drop's session 2.4 times slower on the software GPU the tests run on. Rewritten
as an exact box filter from bilinear samples, then with its loops unrolled, it still cost 9 to 22 ms a frame there.
So the old 1:1 copy stays the default until the pass is measured on a real GPU, and the tests' frames and times are
what they were. The profile of the
draw path, taken before anything was changed, said the opposite of what was expected: the software GPU, not our
code, is the limit on that machine. The page thread's share was halved all the same, since a real GPU leaves it as
the cost; that it helps there is not measured.
The speed gate on that busy machine failed once and passed once, within its noise (on GitHub's runner it passed:
-0.8 % in Narbacular Drop's level), and the new draw and ring reader were merged behind a switch: `SW_GPU_DRAWS=before` takes the old ones, and the fixture checks both give the same
pixels.

A fixture found a fault in a checker: the null back end compared a depth buffer with level 0 of a texture when the
pass draws into level 1.

### 3.43 Prey, and what a review found (2026-12-21)

Prey (2006) came as its demo first, then as the retail game ([prey-demo.md](prey-demo.md), [prey.md](prey.md)). The
engine's start asked for about forty Win32 functions, half of them DirectInput 7's; the work was OpenGL: buffer
objects, ARB programs as WGSL, cube maps, S3TC, the stencil test. The retail game was then played by hand on a Mac
into the Sphere, and one thing was seen: the television in the first bar stopped the game. It is a film inside a pack,
read as it plays, and each MiB of it was a request that the game's thread waited for.

The code was read again before it was merged, area by area, with a test written for each fault. The game had shown
none of them. A fragment program's position was wrong at any render scale but 1. A check that every one of the demo's
programs passes naga had given it none without an alpha test, because a zero byte cut the file's name short. A recipe
that names a file twice emptied the file in the user's own folder, through a link. And the draws read each array again
for every use: a frame made like a level's took 5.9 ms of the app's thread, 1.2 after.

### What we took out: the lifted Linux and Android (2026-12-21)

The machine of 3.30 grew to K17: a disk, a network, programs lifted when they first ran, snapshots, a demo image. ART
ran on it, and one Android app reached its live channel. Then it was measured against an emulator doing the same work
in the same tab: 4.2 s to the first output against 1.3, twice the memory, forks 4 to 15 times slower, and nothing ran
that had not been lifted before. The owner called it a dead end, and a good lesson. Its two runtimes, its recipes and
the experiments on it left the tree at the commit tagged `archive/microvm-android`. What they taught is
[folded](folded.md#microvm-removed).

### 3.44 A game that asks Steam (2026-12-25)

Shadow Warrior Classic Redux came as a Steam copy, and asks Steam before it opens a window. The rule until then left
no way: PISCO does not answer in Steam's place, and does not change the game. The owner would not have ownership faked
and asked for proof of it instead. The proof is on the player's computer already: the Steam client they are signed in
to. `pisco` asks it that one question and passes on the answer ([research/steam.md](research/steam.md#a-game-that-asks-steam)).

A probe came first, on a real Steam. The call that looks made for it, `BIsSubscribedApp`, said yes to an app that does
not exist, so the question became the one Steam's own library asks: may this account play this app. The reviews then
found no false yes in the question itself, but several ways to put something else in its place, each through a variable
of the environment: `SW_ROOT`, `LD_PRELOAD`, `PISCO_LAUNCHER`, `PISCO_NPM`. A list of bad variables was never whole;
a list of the few allowed ones is.

The port has a limit no other had: the game cannot be run past the question on a machine of ours. So the runtime was
filled from the other side. What the game and its SDL import was read off, and called by programs of ours whose
expected lines come from Windows' and OpenGL's own documents ([shadow-warrior.md](shadow-warrior.md)).

### 3.45 VVVVVV, and a tune that was only as loud as the tune (2026-12-25)

An SDL 2 game ([vvvvvv.md](vvvvvv.md)) asked for 74 functions that were not there, nearly all of them SDL's,
and then played as under Wine. Its sound was compared by loudness, as each game's before it: 0.94 correlation. A gap of
2.4 dB made us look again, with the game's own music file beside the recording, and what we had recorded was not the
music. On the host's clock it was, to a tenth of a dB. The virtual clock's step was longer than SDL's piece of sound.
Loudness over a second says that something plays, not that it is right.

### 3.46 Megaton, and a DLL read for one word (2026-12-26)

The second game that asks Steam ([duke-nukem-3d-megaton.md](duke-nukem-3d-megaton.md)) was built with an SDK of 2014.
There a program calls `SteamUser()` and gets an object whose methods' places depend on the SDK's version, and nothing in
the call says which. Only the game's own `steam_api.dll` knows, and it is the one file that is not run. So it is read, for
the name of the version and no more. The person's Steam still gives the only yes.

### 3.47 POSTAL, whose program we build (2026-12-25)

POSTAL (1997) is free on Steam, but the program Steam ships ends when Steam's client is not there, and PISCO never
answers in its place. Its publisher had released the source under the GPL, with a configuration that has no Steam in it.
So the recipe takes the data from the person's copy and the program from that source ([postal.md](postal.md)).

The game found none of its files at first. The paths in its settings file ended in a CR: the runtime had never
translated a text file's line ends, and no app had shown it. Then a virtual function was missing. The lifter had read
another function's jump table as code, past a call that does not return, and the table's last bytes swallowed the
function's first. Both have a fixture now. The first one also corrected an expected answer of ours, written by hand
from the documentation: Wine prints the CR we had left out.

### 3.48 Super Hexagon, as far as Steam's question (2026-12-27)

A 32-bit game on SDL2 and FNA3D ([super-hexagon.md](super-hexagon.md)). Its first act is to ask Steam, and
no signed-in Steam has been asked about it yet, so nothing past that question has run. What it stands on was tested in its place: a program
of our own on the same `SDL2.dll` and on FNA3D, whose shaders Microsoft's HLSL compiler, lifted, compiles while it runs. Its
pixels in Chrome are Wine's.

- **A number is not a pointer.** `SDL2.dll` is moved to a low address, where numbers in its tables look like addresses of its
  code. The lifter believed them, and five real functions were lost behind false ones. The DLL's own relocations say which
  words are pointers.
- **Ask Wine before believing a memory.** Some answers of `DrawText`, `SetLayeredWindowAttributes` and `_vsnwprintf` were
  written from what we thought Windows does. A review doubted them, Wine was asked, and it answers otherwise.
- **A clean merge is not a right one.** Two ports had written `DrawTextW` at the same time. Git put both in without a word.

### 3.49 NAM, a second DOS game (2026-12-25)

NAM (1998) is on the Build engine, whose drawing loops are assembly that writes over its own instructions, in the code
itself. Two faults looked alike from outside. A jump to `base + 16 * n` stopped the game with an address, and was found
in a minute. A shift count taken from the file and not from memory drew the helicopter's rotor as dashed lines, which
passed for barbed wire until the same view stood beside DOSBox's. The lifter now checks that what it writes for a
patched instruction reads the patch. [The NAM guide](nam.md) has the rest.

### 3.50 Arena, a DOS game in real mode (2026-12-25)

The Elder Scrolls: Arena (1994) is 16-bit code, packed by PKLITE. Real-mode code returns where it likes, so a lifted
function ends by saying where the program goes on, and its caller looks whether that is its own next instruction.
Three things stood between the lift and the game:

- **The view was black.** Arena writes the code of each row of a wall into its data and calls it. That code is not in
  the file. The runtime runs the few forms Arena writes, and stops at any other.
- **A rat stood in a black box.** One of those forms is an `and` whose zero flag the next jump reads. All of them now
  keep it.
- **There was no music.** Miles' library runs its drivers from the clock's periodic interrupt, not from the timer.
  The runtime had only the timer.

A new game goes from the intro into the first dungeon in Node and headless Chrome, and a saved game loads after the page
is opened again. [The Arena page](arena.md) has the numbers and what has not been played.

### 3.51 LUFTRAUSERS, and a test that no key had to pass (2026-12-27)

A game with GLSL shaders of its own ([luftrausers.md](luftrausers.md)) stopped at "no lifted function" when its first
flight began: a function that ends in a `throw` has its jump table right after it, and the lifter read the table as code.
Its hangar looked broken as well, as no key opened it. It was locked: the game opens it with the first new part, and a
pilot of random keys won one. The test of the port passed at once, and a reviewer showed why that said little: with every
key taken out of its session it passed too. The shots are taken by the clock, and two of the game's three files are
written before any key. The next version passed with a plane that never took off. The game's own log settled it: it says
when the plane first hits something.

### 3.50 SteamWorld Dig, and OpenGL 2.1 (2026-12-27)

SteamWorld Dig (2013) is a small game in its files and asks for a lot: SDL 2, OpenAL Soft, and OpenGL 2.1 with GLSL
into framebuffer objects ([steamworld-dig.md](steamworld-dig.md)). The runtime told every app OpenGL 1.1, and an app
that is told more takes another path, so 2.1 is a recipe's option and the earlier games are told what they were.

Its first mine stopped at a function the lifter had turned down: it ends in a call that does not return, and the bytes
behind the call are a table. The log of what was turned down, read against the disassembly, gave three more like it
before the game met them. The recipe named the four until the lifter ended such a function where its table starts.

The test program of our own found what the game did not show. A uniform that a shader declares and never reads was
said to be there; by OpenGL's rules it is not. The expected line had been written by hand from the rules, before the
first run.

### 3.51 Super Meat Boy, and a check that heard nothing wrong (2026-12-25)

Super Meat Boy ([super-meat-boy.md](super-meat-boy.md)) asked for shader model 3 and for XAudio2 2.7. Its music played
at the right loudness and was noise: its ADPCM blocks run over the ends of its buffers, and each buffer was read from
its start. A check of the loudness passed it; the spectrum showed it. The lines of `tests/audio/xaudio27.sh` that
would have caught it were written after.

Three runs of 27 also stopped for good, only on the virtual clock. It looked like a deadlock of the game's threads. It was
our clock: with one thread computing and the rest waiting for ever, it jumped 24 days.

In Chrome it stopped too, at its title: not in the first session tried, then in 3 runs of 3. The first guess was the clock again. It was the page: it had 32 workers
ready, the game wanted some 45 at once, and those over were refused. A fixture that asked again until it got its threads had
passed over the same refusals since it was written.

## 4. Roadblocks

### Resolved
| # | Roadblock | What it was | Resolution |
|---|---|---|---|
| R1 | clang 15 crashed on wasm64 SIMD | an LLVM backend bug (`insert_vector_elt` with an i64 index) | wasi-sdk 34 (clang 23) |
| R2 | Embedding a 100 MB image in C | the first lifter wrote the image's bytes into the generated C | the runtime reads sections from the user's own file at start; the lift holds only code |
| R3 | Threads hung in Chrome | a worker cannot start a nested worker while it blocks in `Atomics.wait` (the child needs the parent's event loop) | a pool of workers started by the page ahead of time, claimed through a shared control array (Emscripten's approach) |
| R4 | `switch` statements | jump tables in many shapes: base register loaded far earlier (GCC), bound compared in memory, index copied before the compare, bounded by `and`, targets in `.cold` parts, MSVC's image-relative tables | recovery follows the registers backwards; tables without a bound are rejected; 223 → 363 tables in Stockfish, 715 in XCL's title |
| R5 | Garbage decoded as code | values in data that look like code pointers led to decoding junk, then to links against functions that do not exist | entries that do not decode become trap stubs; direct calls and fall-throughs reference only real entries; the runtime reports a stray jump if one is ever taken |
| R6 | Data imports | `__initenv`, `_fmode`, … are variables, and were bound before the C runtime had allocated them | the C runtime is initialised before imports are bound |
| R7 | libunwind's exception protocol | `RtlUnwindEx` must walk from its caller through the dispatcher's frames back into the throwing frames, and libunwind does a nested ("collided") unwind from inside an unwind handler; the runtime's dispatcher is native code, not a guest frame | handler calls get a sentinel return address and the context the walk should continue from, emulating Windows' dispatcher frames |
| R8 | 35× too slow | scalar loops for SIMD helpers | wasm SIMD intrinsics with the same semantics, `-O2`; `restrict` on the CPU state so registers stay in wasm locals between calls |
| R9 | Rust's standard library on the console title | stack-overflow handler (vectored exceptions), stdout through `ntdll!NtWriteFile`, locks through `WaitOnAddress` | implemented |
| R10 | Half-filled vtables (Doom) | tables of method names divided by 8: a pointer is 4 bytes in wasm32 | `sizeof a / sizeof *a` |
| R11 | Stack arguments one slot early | `ARG(4)` is already at `RSP+0x28`; reading later ones by hand shifted them, `GetCopyableFootprints` returned size 0 and the upload buffers were 1 byte, so frames overwrote the WAD's file record | every argument through `ARG(n)` |
| R12 | A `switch` in `P_GiveAmmo` | the index was copied (`mov r9d, edx`) more than 24 instructions before the jump | the look-back window is 64 instructions (37 tables recovered in Doom) |
| R13 | 33 Doom frames differ from native | Doom draws bytes of its zone headers (pointers) in the opening melt and at a few column ends | shown to be Doom's own nondeterminism: native differs from itself there; not an emulation error |
| R14 | Black frames in Chrome | the back end skipped the first word of each command list, so `SetPipelineState` was lost | fixed; the page can log draw statistics (`&stats=1`) |
| R15 | No mouse motion reached the game under Wine | with no window manager nothing gives Wine's window the X input focus, and without it Wine reads no raw motion: DirectInput saw buttons with zero movement | the session player sets the focus itself, and moves the pointer only by relative steps (a warp arrives as one huge movement) |
| R16 | Wine's installer run failed twice | a first boot stopped at the Mono prompt left a prefix that cannot load 32-bit programs; the C locale cannot create the one file whose name has `©` | no Mono / Gecko, `LANG=C.UTF-8`, and `oracle.sh prefix` recreates a half-made prefix |
| R17 | `+snoop` logged no FMOD calls | the DLL is UPX-packed: when it loads, every export still points at zeros, and snoop skips those | unpack it first (`upx -d`); it behaves the same |
| R18 | `dxc` for Linux needs glibc 2.38 and Docker was not running | the Doom fixture compiles one HLSL shader | the Windows `dxc.exe` under the oracle's Wine, with paths given the `Z:` drive |
| R19 | A false function entry silently breaks a branch | flags live in the lifted function, and a jump to another entry becomes a call; without an exception table, words in data that look like code addresses can point into the middle of a function | hard and soft entries: only the entry point, exports and call targets cut a function |
| R20 | `fxch st(i)` exchanged st(0) with itself | the emitter read the first operand, which is always st(0) | the last operand; found when the 32-bit x87 work compared against Wine (no 64-bit test title used it) |
| R21 | The 32-bit `hello` crashed under Wine itself | Rust's `raw-dylib` imports stdcall functions under their decorated names (`_WriteFile@20`) on x86; kernel32 exports plain names | `import_name_type = "undecorated"`, and Wine's crash debugger turned off so a crash ends the run instead of waiting |
| R22 | 64-bit division in a 32-bit program with no C runtime | the compiler calls Visual C++'s helpers (`__aulldiv`, ...: arguments on the stack, removed by the callee) | thunks in the fixture around a shift-and-subtract division |
| R23 | Five calls Wine never showed | the game's C runtime made a stack-protection cookie from the clock, the process and thread ids, the tick count and the performance counter | Windows' loader sets the cookie named in the image's load configuration directory, and so does Wine; now ours does too (a fixed value) |
| R24 | Wine's trace lacks some calls altogether | thread and process ids, the last error, locks, interlocked operations and the performance counter never appear in a relay trace | the comparison leaves those out of our side too; the list is in `trace-diff.py`, from a whole session's trace |
| R25 | D3DX's font could not be created; the game then called through a null pointer | on Windows 2000 and later D3DX requires gdi32's `GetCharABCWidthsI`, `GetCharWidthI` and `GetFontUnicodeRanges`, found with `GetProcAddress`; Uniscribe is the optional part | the three functions; `usp10.dll` stays absent |
| R26 | A level frame had 9 indexed draws fewer than under Wine | D3DX copies each glyph from a GDI bitmap into a texture and draws nothing for a glyph whose bitmap is empty; our GDI draws no text yet | left as it is, measured (a box per glyph brings the calls back); real glyphs come with the pixels |
| R27 | D3DX "loaded" Direct3D's debug DLL | module names were matched as substrings, so `d3d9d.dll` was `d3d9.dll` | desktop titles' DLL names are matched exactly |
| R28 | The start-up test would have traced the main loop for five minutes | since M3 the game no longer stops at Direct3D | a session of one empty step (`SW_SESSION_STEPS='wait 0'`) ends the run at the first frame |
| R29 | Still screens differed from Wine's by one to nine levels of 255, red and blue more than green | Wine's CPU has MMX and SSE and D3DX decodes and resamples pictures with them; the recipe's CPU has neither, and D3DX's plain code rounds differently | an oracle run with D3DX's processor-specific code turned off (three registry values it reads): the still screens then agree to one level, the rasterisers' rounding |
| R30 | Is a difference in a moving scene an error? | the oracle's clock is real, ours virtual: a menu with flickering lights and a level with a walking creature are shot at other moments | measured what two runs of Wine differ by (more than ours differs from either), and took a series of shots to find the creature where the oracle has it |
| R31 | The first level crashed, sometimes | the game tests a field (`0x41d9cb`) before it sets it (`0x41da5e`); in a zeroed heap block the camera is never attached and the next frame reads through a stale index. Whether it crashed depended on what the heap had held | a 32-bit title's heap blocks not asked to be zeroed are filled with `0xCD` (the same on every host); Wine crashed the same way once sounds were loaded, until its heap fills blocks too (`warn+heap`) |
| R32 | No sound to compare with | the oracle had no sound device, so `FSOUND_Init` failed and the game loaded no sounds; ALSA's `null` plugin is not paced (Wine played 7 times faster than real time) | a PipeWire null sink run as the user, paced by its dummy driver, recorded by ffmpeg |
| R33 | The session's mouse moved differently under Wine | X's pointer acceleration scaled every motion event over 4 pixels | the session player turns acceleration off |
| R34 | Two clean builds differed by two bytes | wasm-ld writes the output file's name into the module, and `pisco` linked to a temporary name | link as `title.wasm` in a folder of its own |
| R35 | A scripted Quit from the pause menu | its items take a click in a band a few pixels high, and a fast move lands differently on Wine's real-time frames and on our virtual clock | the scripted check quits from the main menu |

### Open
| # | Roadblock | Why it matters | Plan |
|---|---|---|---|
| O1 | **Graphics beyond the ladder** | D3D12 / D3D12.X → WebGPU works for Doom, XCL's checks, SimpleTriangleDesktop and SimplePBR (vertex, index and constant buffers, descriptor tables, BC textures, DXGI swap chains); compute, raytracing (WebGPU has none) and Minecraft's own patterns are untested | Minecraft's census, then its first frames |
| O2 | **Shader translation** RDNA2 → WGSL | the console ships GPU machine code, not portable shaders | the census tells which stages and instructions Minecraft needs; XCL's HLSL emitter is the reference; mesh/NGG programs may need compute + indirect draws |
| O3 | **WebGPU limits** | no mesh shaders, no bindless heaps (XCL saw Minecraft use eight heaps of 73,727 descriptors), no 64-bit integers, no shared memory | per-draw bindings traced from each shader (VIctory's approach), compute emulation where needed; decided after the shader census |
| O4 | MSVC C++ exceptions | FH3 works with the real vcruntime (§3.20); FH4, which current `cl.exe` emits and Minecraft likely uses, works since Desire threw through it (docs/desire.md, D2) | build an FH4 test title with `cl.exe` (on the MSVC build machine) |
| O5 | Audio codecs | PCM, XMA2 and Opus voices decode (FFmpeg); XMA buffers are decoded whole at submit, each buffer on its own; GameInput has no device callbacks yet | stream XMA across buffers when a title needs it |
| O6 | Speed | 1.3–6× native on micro-benchmarks; a game needs headroom | lazy flags, registers across calls, AVX2 paths, wasm64 only if needed |
| O7 | **The Minecraft files** | every Minecraft-specific answer (imports, memory, shaders, whether it needs `msvcp140` from its package) waits on them | run `tools/census.sh` first (`docs/first-run.md`) |
| O8 | macOS app | if Minecraft needs wasm64, WKWebView (Safari's engine, memory64 behind a flag) cannot run it | ship Chromium in the app instead of the system web view |

## 5. What we learned

- **Lifting a kernel does not make a CPU.** Linux itself, lifted, booted in under a second and ran a distribution's
  programs, and Android's ART ran on it. But each program on it still had to be lifted before it could run, and each
  memory access went through a software TLB. An emulator under a kernel compiled from its source starts any program
  at once ([folded](folded.md#microvm-removed)).
- **Static recompilation of real 64-bit Windows code to wasm works, bit-exactly.** The deterministic
  benchmark matching its published signature is the strongest evidence we have; it also showed that the hard
  parts are not individual instructions but control flow (jump tables, landing pads) and the OS contract.
- **A deterministic oracle is worth more than any number of unit tests.** Stockfish's node count and XCL's
  own test title told us when something was wrong and when it was fixed.
- **Performance problems are concentrated.** A tick profile put 90 % of the time in two functions; one change
  to the SIMD helpers gave 35×. Profile before optimising.
- **wasm32 is the right default.** wasm64 works and untouched address space is free, but it costs up to 45 %
  and rules out Safari.
- **The browser's thread model needs a pool.** Workers cannot rely on each other's event loops.
- **Windows' exception model can be emulated faithfully** — including unwinding through native dispatcher
  frames — with `setjmp` landings in lifted functions and sentinel frames for handler calls.
- **XCL is the best donor**: its test title is an oracle for console API behaviour, and its decoder and
  container parser came over with their tests passing. Some of its checks encode its own design (memory above
  4 GiB) rather than the console's behaviour; those we do not chase.
- **Measure the title before designing for it.** The import table said 186 functions, exceptions and a shader
  compiler; one traced session said 81 functions, no exceptions and no shaders for the first level, and that
  text and render-to-texture are needed. The plan follows the trace, not the import table.
- **An oracle has to see what the title sees.** Wine without a sound device ran a game that loaded no sounds, and
  with an accelerated pointer a game that moved differently; each comparison was only as good as the oracle's setup.
- **A title's own bugs look like ours.** Uninitialised memory that happened to be non-zero under Windows and Wine
  crashed it here; the fix was to make the runtime's heap hand out the same kind of leftovers on every host.
- **Headless numbers are the software rasteriser's.** The same build that ran at 12 frames a second on SwiftShader
  ran at 100 to 350 on a laptop's GPU. Where the time goes on a real GPU was not profiled.
- **Process lessons** (our own mistakes): `| head` on a build pipeline killed builds midway; editing runtime
  files while a background build was reading them broke a build; a research subagent once wrote a scratch file
  (`/tmp/x`) despite being read-only. Run long builds in the background, wait for them, then edit.

## 6. Numbers in one place

| What | Value |
|---|---|
| Stockfish 19 `bench` | 2,497,913 nodes (= published signature); 196,438 nodes/s in Node, 12.7 s; 470,062 on an M1 (before the speed work, [speed.md](speed.md): 112,833 and 220,507; 110,800 in Chrome then) |
| Stockfish lift | 15,931 functions, 2.94 M instructions after AVX-only functions are left out, 363 jump tables, 0 unlifted |
| Stockfish compile | 16 parts in ~8 minutes on 4 cores (`-O2`); a relink takes seconds |
| Micro-benchmark, lifted vs native | DAISY's benchmark 1.5–1.6× native after the speed work (1.3–6× on ours before); wasm64 0–45 % slower than wasm32 (measured before it) |
| XCL console title | 50 / 50 checks in Chrome (WebGPU), 46 / 50 in Node (no pixels there) |
| Our test titles | hello 7/7, threads 9/9, C++ exceptions 7/7, DLL 7/7, benchmark checksums 5/5 |
| 32-bit test titles | hello (i686) 7/7; `fixtures/x87` 27 lines equal Wine's output; both in Node and Chrome |
| Narbacular Drop, started | 274 calls from the entry point to `Direct3DCreate9`: the same 81 folded steps as under Wine |
| Narbacular Drop, menu to level | 6,256 frames (104 s of its time) in 4.2 s in Node; 7.2 M Direct3D 9 calls, 70 methods; 27 kinds of frame identical to Wine's, covering 94 % of Wine's 11,857 frames |
| Narbacular Drop, drawn | in headless Chrome on SwiftShader: 529,685 draws in 8,650 passes over 6,256 frames, 31 vertex and 8 fragment shaders, 33 pipelines; about 4 minutes (menu 18 to 25 frames a second, still screens 60 to 75, level 13); still screens within 1 level of Wine's (with D3DX's plain code), menu and level within what two runs of Wine differ by |
| Narbacular Drop, text | every GDI measurement equal to Wine's; 73 kinds of frame identical, covering 11,851 of Wine's 11,857 frames |
| Narbacular Drop, sound | the first 177 FMOD calls equal Wine's with their results; the first level's loudness within 0.4 dB of Wine's recording; the same samples on every run |
| Narbacular Drop, image | 49 MB (game layer 40.6 MB, module 9.8 MB); the same digest from two clean builds; first build about 400 s, a registry-only rebuild 0.8 s |
| Narbacular Drop, played by hand | Chrome on an M1 MacBook Pro: 294 to 355 frames a second in lighter views, 103 to 174 in the heaviest; no WebGPU error over 4.4 M draws |
| Narbacular Drop, lifted | 3,955 functions, 349,540 instructions, 88 jump tables, 96.2 % of `.text`; 8,279 MMX / 3DNow instructions not lifted; 3 indirect jumps unresolved (C++ exception code) |
| Doom (console title) | 871 functions, 37 jump tables, 0 unlifted; 7,156-frame timedemo matches native on all 7,123 frames native draws deterministically, in Node and read back from WebGPU in Chrome; ~35 fps in headless Chrome on SwiftShader |
| Runtime imports implemented | 464 functions (before graphics) plus the D3D12 / D3D12.X objects, XAudio2 and GameInput readings across kernel32, ntdll, msvcrt, ucrtbase, kernelx, XMem, XGameRuntime, user32, DWM, GameInput, oleaut32, advapi32 |

## 7. Where everything is

The repository's layout today is in [how-it-works.md](how-it-works.md) (the runtime's files, building and running)
and [plan.md](plan.md) (the parts, the runtimes and their bases). The map that stood here predates the Linux, DOS,
microvm, Atari and PS5 runtimes; it is [folded](folded.md#journey-where-everything-is).
