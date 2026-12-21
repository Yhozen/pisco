---
date: 2026-12-11
measured:
  pisco: 6c13974  # main; tests/gpucost is this note's, the back end is unchanged
  mac: Apple M1, 16 GB, macOS 26.6.2, on battery, Low Power Mode off, load average 2.3 to 3
  chrome: 158.0.8127.108 on the Mac (headless, WebGPU on Metal, "apple metal-3"); 158.0.8127.88 on the cloud machine (SwiftShader)
  node: 20.17.0 on the Mac, 24.22.2 on the cloud machine
  dawn: npm webgpu 0.6.2 (Dawn's node bindings)
read: Dawn at 7d2ccdc, wgpu 31.0.1, Apple's Metal documentation and feature set tables of 2026-10-23, Metal shader converter 4.0 beta, DXMT 0.81, mtld3d 0.19.0
status: research; one benchmark (tests/gpucost), nothing changed in rt/ or web/gpu
---

# The GPU: what stands between the ring and Metal, and what each way past it is worth

A Mac's GPU is already used through Metal: Chrome's WebGPU is Dawn, and Dawn's back end there is Metal. This note
measures what the layers above Metal cost on an M1, says what that means for the frames PISCO draws there, and
lists the ways to remove those costs, up to a back end that calls Metal itself.

## Short answer

- **Draws are not the cost.** Through Chrome on the M1 a draw with a bind group and a vertex buffer set is 0.85 µs,
  start to end. Testing Chambers' 840 draws are under a millisecond a frame.
- **Bytes are.** `writeBuffer` through Chrome is 0.24 ms a MiB: three copies. The back end uploads every buffer
  range a submission reads, changed or not ([ezengine.md](../ezengine.md)). Testing Chambers' trace has the page 17 %
  in `writeBuffer` and the GPU process 83 % busy; at these rates that is about 100 MiB a frame and nearly all of the
  GPU process's time. It is arithmetic from the trace, not a count.
- **Then pipelines, bind groups and passes.** A pipeline from a new shader is 132 ms through Chrome and 32 ms with
  Dawn in the caller's process. A bind group made is 1.6 µs; a render pass about 70 µs beyond its draws.
- **So the first fix needs no new host**: upload only the bytes that changed. Direct3D 11's writes are all calls
  the front end sees.
- **What a back end on Metal adds** is not faster draws. It is no copies (the GPU reads guest memory, which Apple
  silicon's unified memory allows), no bind groups (argument buffers are Direct3D 12's descriptor tables), pipelines
  kept between runs, and what WebGPU lacks (heaps of buffers, 64-bit integers, geometry stages).
- **Dawn's node bindings are not a fast path**: 1.4 to 1.7 µs a call on the calling thread, so a draw is slower
  through them than through Chrome's two processes.

## What was measured

`tests/gpucost/run.sh`: the same WebGPU calls from one script (`bench-core.mjs`), 4,000 draws a frame that
rasterise nothing, in a page of headless Chrome and in Node on Dawn's bindings. "Call" is the calling thread's time
to the end of `queue.submit`, "done" the time to `onSubmittedWorkDone`; microseconds a unit, the least of three
runs' medians. On the Mac (`GPU=host`):

| a unit, call / done, µs | Chrome → Metal | Chrome, validation skipped | Dawn in Node → Metal | Dawn in Node, null back end |
|---|---|---|---|---|
| draw, nothing else set | 0.02 / 0.25 | 0.03 / 0.28 | 0.27 / 0.40 | 0.22 / 0.23 |
| draw with a bind group and a vertex buffer set | 0.11 / 0.85 | 0.12 / 0.81 | 1.73 / 1.89 | 1.38 / 1.39 |
| the same, the pipeline set too | 0.12 / 1.10 | 0.12 / 1.06 | 2.19 / 2.43 | 1.74 / 1.75 |
| the same, a new bind group made for each draw | 1.06 / 2.44 | 1.10 / 2.25 | 7.57 / 8.02 | 7.38 / 7.77 |
| the draws from a render bundle made once | 0.00 / 0.39 | 0.00 / 0.39 | 0.33 / 0.45 | 0.00 / 0.01 |
| a render pass of its own for every 20 draws (64 x 64) | 4.10 / 89.4 | 3.95 / 84.1 | 50.9 / 107 | 36.6 / 36.7 |
| `writeBuffer` of 80 bytes | 0.13 / 1.07 | 0.14 / 1.08 | 2.93 / 3.10 | 2.18 / 2.19 |
| `writeBuffer` of 4 MiB | 135 / 1,125 | 135 / 1,150 | 434 / 863 | 119 / 137 |
| `writeBuffer` of 32 MiB | 1,150 / 7,720 | 1,140 / 7,835 | 3,566 / 5,798 | 1,158 / 1,177 |
| a blended triangle over 1920 x 1080, 40 in one pass | 0.38 / 50.0 | 0.38 / 48.5 | 1.48 / 43.6 | |
| the same, each in a pass of its own | 2.50 / 102 | 2.25 / 97.4 | 14.2 / 92.5 | |
| a render pipeline from a shader not seen before | 131,885 | 131,390 | 31,945 | 126 |

- **A draw** costs the page 0.1 µs and the GPU process 0.7. Dawn's `skip_validation` changes nothing.
- **An upload** is 0.036 ms a MiB on the page and 0.2 in the GPU process. Dawn's source says why: the wire's client
  copies the bytes into the command, the GPU process copies them to a staging buffer, and the GPU copies that to the
  buffer (`src/dawn/wire/client/Queue.cpp`, `BufferBase::UploadData`). In one process it is 0.18 ms a MiB; the copy
  alone is 0.037. From shared memory, which is what the back end writes from, the page's cost is the same (the
  cloud machine's Chrome: 4.17 ms against 4.16 for 32 MiB).
- **A pass** is about 70 µs beyond its draws on a target of 64 x 64. At 1920 x 1080, a pass cut in two costs 52 µs
  more: one more layer of pixels at the M1's 41 gigapixels a second.
- **A new pipeline** takes four times as long through Chrome as in one process.
- **Dawn's node bindings** cost twelve to fifteen times Chrome's page side per call.

The cloud machine has no GPU (SwiftShader costs 12 to 25 µs a draw by itself), so only its calling-thread
numbers mean anything: 0.07 to 0.4 µs a draw in Chrome's page, 4 µs through the node bindings.

## What it says about Testing Chambers

The trace in [ezengine.md](../ezengine.md#testing-chambers-frames-a-second-ez7-first-part): about 840 draws a frame,
24 to 29 ms a frame, the GPU process's main thread busy 83 %, the page's thread 17 % in `writeBuffer` and 13 %
making bind groups. At the rates above:

| | a frame | from |
|---|---|---|
| 840 draws with their state | 0.7 to 0.9 ms | measured rate |
| bind groups | about 3,400 made: 3.4 ms on the page, 2 ms in the GPU process | 13 % of the page's thread at 0.95 µs each |
| uploads | 100 to 125 MiB: 4.4 ms on the page, 21 to 26 ms in the GPU process | 17 % of the page's thread at 0.036 ms a MiB |

The uploads alone account for the GPU process. `web/gpu/backend.js` marks each vertex buffer, index buffer and
constant buffer a draw uses (`useBuffer`, `bufferAt`) and uploads them at the segment's end: a mesh's buffers go
up again on every frame it is drawn. The plan's "one write a segment" joins the calls; a call is 1 µs, and the
bytes are what cost. The count that would settle it, bytes uploaded a frame, is not in `&stats=1` yet.

## The ways past, cheapest first

1. **In the page.**
   - Upload what changed. Direct3D 11: `Map`, `UpdateSubresource` and the copies are calls, so the front end can
     send the ranges written since a buffer's last use. Direct3D 12's upload heaps and the console's memory have
     no such calls: there, compare with a copy, or keep uploading what a draw reads.
   - Fewer bind groups: dynamic offsets for constant buffers (one group serves every draw that differs only in
     where its constants are), WebGPU's immediates for root constants (in Chrome since 149; 64 bytes by default),
     groups kept across segments.
   - Fewer passes: no pass of its own for a clear, a depth copy or a mip level where the neighbours can take it.
   - Pipelines made before the frame that needs them.
   - The back end in a worker with an `OffscreenCanvas`: its calls and presents leave the page's main thread.
2. **The launcher's own Chromium** (PISCO Play is Electron and sets its switches): `LSSupportsGameMode` and
   full screen for macOS's Game Mode; Dawn's toggles through `--enable-dawn-features` and
   `--disable-dawn-features` (`metal_enable_vertex_pulling` is on by default, `disable_robustness` off). None was
   tried on a game here.
3. **A WebGPU implementation in the app's process, called from native code**: wgpu or Dawn under a back end in Rust
   or C++, the ring and the WGSL as they are. An upload loses one copy of three and a new pipeline three quarters
   of its time. Not through Dawn's node bindings. wgpu 31 on Metal has arrays of a million textures and of
   buffers, 64-bit integers, immediates of 4,096 bytes and shaders passed through as MSL or a metallib; it has no
   pipeline cache there. What its validation costs a draw on an M1 was not found and not measured.
4. **Guest memory as the GPU's buffer.** Metal wraps memory it did not allocate
   (`makeBuffer(bytesNoCopy:)`: a page-aligned pointer, 16 KiB pages, one mapping), and on Apple silicon the CPU
   and the GPU then see the same bytes with no call between. Uploads and read-backs of buffers end. Both layers
   reach it: Dawn's `HostMappedPointer` (experimental; its Metal back end calls `newBufferWithBytesNoCopy`), and
   wgpu's `create_buffer_from_hal` around a buffer the host made. The front end's rule that a slot is not written
   while a submission may read it has to hold until the GPU is done, not until the upload. mtld3d (Direct3D 9 on
   Metal for arm64 Wine) does both things PISCO would: its game thread writes fixed records that native threads
   replay, and it wraps the guest's vertex, index and texture pages this way.
5. **Metal itself, no WebGPU between.** What only this gives:
   - Descriptor tables as argument buffers. Tier 2 on an M1: a million textures and no limit on buffers a stage,
     laid out as a C structure, so a table is written when the app writes a descriptor and a draw passes its
     address. No bind group is ever made. Metal 4 (macOS 26, an M1 included) binds only this way
     (`MTL4ArgumentTable`), has command buffers that are reused and committed from any thread, barriers "that
     map well to barriers in other APIs", and a render pass that goes on across command buffers.
   - Pipelines kept: binary archives harvested on the machine (`MTL4PipelineDataSetSerializer`) load without a
     compile on the next run. Dawn keeps only the generated MSL; wgpu nothing.
   - Shaders without WGSL in between: Apple's Metal shader converter turns DXIL and its root signature into a
     metallib whose tables are 24-byte entries, and emulates geometry and tessellation stages with mesh shaders.
     It reads no DXBC, runs on macOS and Windows only, and its licence is Apple's (for software "for use on
     Apple-branded products"): a tool the user installs, not a part of PISCO. DXMT's `airconv` goes from DXBC to
     a metallib (LGPL).
   - The pass structure Apple's GPUs want: loads and stores only where needed, passes joined.
   - `CAMetalLayer` straight to the display in full screen, `CAMetalDisplayLink` for a variable refresh rate,
     MetalFX's spatial upscaler (colour only) for a frame drawn smaller than the screen.

## A back end on Metal against the ring

| The ring ([rt/d3d12_cmd.h](../../rt/d3d12_cmd.h)) | WebGPU today | Metal |
|---|---|---|
| a buffer with backing in guest memory | uploaded when a submission reads it, read back when one writes it | a no-copy buffer over those pages |
| a texture with backing (the console's) | hashed at each use, written again when the hash moves | a blit from the no-copy buffer when it moved |
| root signature, tables of 32-byte descriptors | each binding resolved per draw, a bind group made or found | an argument buffer entry per descriptor; a draw sets table addresses |
| pipeline state with DXIL or DXBC | WGSL made at build, a pipeline per target format met | a metallib made at build; the pipeline from an archive |
| a depth texture read as a float | copied to a float texture in a pass of its own | sampled where it is |
| `GPU_L_MEM_*`, `DrawIndexedX` (the console's memory) | done on guest memory between flushes; indices copied to a buffer | the same memory, read by the GPU |
| read-backs, query results | a staging buffer and `mapAsync` | written by the GPU into guest memory |
| present | a blit into the canvas, then the browser's compositor | the layer's drawable |

What Direct3D has and an M1's Metal lacks: logic operations, border colours beyond three presets, a sampler's
LOD bias and the depth bounds test (both only from Apple10, the M5), 64-bit atomics (from Apple9), a 24-bit depth
format, a switch for primitive restart, stream output and conservative rasterisation (no API found).

## How a native back end could arrive without a new host

`napi_get_arraybuffer_info` gives an add-on the address of a `SharedArrayBuffer` since Node 22.21 and 24.9, and V8
grows a shared wasm memory in place. So the Node host can keep the app, its files and its saves as they are and
load an add-on that owns the window (SDL 3: window and events on the main thread, `SDL_Metal_GetLayer` for the
layer), reads the ring from a thread of its own and wraps guest memory. Game Mode goes to the app that declares
`LSSupportsGameMode`, not to a child it starts: the window has to be that app's.

## Not a foundation

- Apple's D3DMetal: x86-64 only, under Rosetta, licensed for non-commercial distribution; macOS 28 runs no Intel
  software but "legacy games".
- Vulkan on Metal as the route: on an M3 Pro, GFXBench's Aztec High scores 14,416 on Metal, 11,672 on KosmicKrisp
  and 10,864 on MoltenVK (LunarG's figures); Steamac's Direct3D 11 on Metal objects ran one game at 117 frames a
  second against 41 through DXVK, Venus and KosmicKrisp (its own figures, an M1 Max).

## Limits

- One Mac, on battery, in use. One scene's trace, and its upload volume inferred, not counted.
- The benchmark's draws draw nothing; a pipeline's time is until its promise settles; four bind groups a draw is
  assumed in the estimate.
- Not measured: wgpu or Metal called from native code, any toggle on a game, a game after the upload fix.
- A window that is not visible drops Chrome's renderer to the background band (its source; not measured).

## Reproduce

```sh
tests/gpucost/run.sh               # SwiftShader: the calling thread's numbers only
GPU=host tests/gpucost/run.sh      # a machine with a GPU (a Mac: Metal); RUNS, N, L, FRAMES, CHROME
```

## Sources

- Dawn: [the wire](https://github.com/google/dawn/blob/main/docs/dawn/overview.md),
  [toggles](https://github.com/google/dawn/blob/main/src/dawn/native/Toggles.cpp),
  [host-mapped pointers](https://github.com/google/dawn/blob/main/docs/dawn/features/host_mapped_pointer.md);
  Chrome: [immediates and what ships](https://developer.chrome.com/blog/),
  [render bundles](https://developer.chrome.com/docs/modern-web-guidance/guides/performance/large-scene-rendering.md.txt)
- wgpu 31.0.1: [Metal's features](https://github.com/gfx-rs/wgpu/blob/v31.0.1/wgpu-hal/src/metal/adapter.rs),
  [`create_buffer_from_hal`](https://github.com/gfx-rs/wgpu/blob/v31.0.1/wgpu/src/api/device.rs)
- Apple: [no-copy buffers](https://developer.apple.com/documentation/metal/mtldevice/makebuffer(bytesnocopy:length:options:deallocator:)),
  [argument buffers](https://developer.apple.com/documentation/metal/improving-cpu-performance-by-using-argument-buffers),
  [Metal 4's core API](https://developer.apple.com/documentation/metal/understanding-the-metal-4-core-api),
  [binary archives](https://developer.apple.com/documentation/metal/metal-binary-archives),
  [load and store actions](https://developer.apple.com/documentation/metal/setting-load-and-store-actions),
  [feature set tables](https://developer.apple.com/metal/Metal-Feature-Set-Tables.pdf),
  [Metal shader converter](https://developer.apple.com/metal/shader-converter/),
  [Game Mode](https://developer.apple.com/documentation/bundleresources/information-property-list/lssupportsgamemode),
  [macOS 27's release notes](https://developer.apple.com/documentation/macos-release-notes/macos-27-release-notes)
- [DXMT](https://github.com/3Shain/dxmt), [mtld3d](https://github.com/athei/mtld3d),
  [KosmicKrisp's figures](https://indico.freedesktop.org/event/12/contributions/538/attachments/377/541/KosmicKrisp_Production_Ready.pdf),
  [Steamac's](https://github.com/fxgl/steamac/blob/HEAD/manual/vulkan-drivers.md)
- Node-API: [`napi_get_arraybuffer_info`](https://github.com/nodejs/node/blob/main/doc/api/n-api.md);
  SDL 3.4: [`SDL_metal.h`](https://github.com/libsdl-org/SDL/blob/release-3.4.22/include/SDL3/SDL_metal.h)
