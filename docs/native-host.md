# The native host: hardware ray tracing

A browser's WebGPU has no ray tracing. The native host draws with the same back end (`web/gpu/backend.js`) and the same
WGSL as the page, on [wgpu](https://github.com/gfx-rs/wgpu) in place of the browser's WebGPU. wgpu has ray queries on
Vulkan and on Direct3D 12. It is Node with an add-on in Rust, so everything but the drawing is the Node host as it was.
There is no window yet: frames go into a hidden canvas, and a session's shots are PNG files.

## Use

```sh
tools/build-native-gpu.sh                  # the add-on for this machine, into target/native-gpu
tools/build-native-gpu.sh windows          # for Windows, with llvm-mingw (rustup target add x86_64-pc-windows-gnullvm)
SW_GPU=native SW_CLOCK=16667 SW_SESSION=<session.json> node web/run-node.mjs out/<app>/app.wasm <exe>
RAYS_PARTS=oracle,native,none tests/gfx/rays.sh
```

- `SW_GPU_BACKEND=vulkan|dx12|metal` and `SW_GPU_NAME=<a part of its name>` choose the GPU; without them it is the first
  one with ray queries, a discrete one before the others. `SW_GPU_RAYS=0`: as on a GPU without them.
- Direct3D 12 needs Microsoft's `dxcompiler.dll` and `dxil.dll` beside the add-on (`tools/setup-toolchain.sh dxc`; the
  build copies them). Without them its device has no ray queries.
- On Linux, Mesa's llvmpipe has ray queries from 24.3 on, on the processor: enough for the tests.

## The parts

| Part | What it does |
|---|---|
| `crates/native-gpu` | wgpu 31 as a Node add-on: objects by number, a pass's commands as words in one call |
| `web/gpu/native.mjs` | WebGPU's objects over it (`GPUDevice`, encoders, `navigator.gpu`), with `createBlas`, `createTlas` and `buildAccelerationStructures` added |
| `web/gpu/native-host.mjs` | starts the back end in `web/run-node.mjs` |
| `web/gpu/rays.js` | acceleration structures for the back end |
| `web/gpu/spirv-rays.js` | a SPIR-V module's ray queries and buffer addresses, as WGSL |
| `rt/windows-x64/vulkan_rays.c` | `VK_KHR_acceleration_structure` for the app |
| `rt/gdk/d3d12_rays.c` | Direct3D 12's: `ID3D12Device5`, `ID3D12GraphicsCommandList4` |
| `web/gpu/native-wgsl.js` | what wgpu's HLSL needs changed in the WGSL |

**A structure is known by its address.** An app builds one at an address, and an instance or a descriptor names it by that
address. The record (`GPU_L_RAYS_BUILD`, `rt/d3d12_cmd.h`) has the address and what it is built from; the back end keeps
wgpu's object under it. Direct3D 12 names them the same way, so its front end writes the same record. What a build reads
is copied into buffers of the structure's own first: wgpu takes whole vertices from buffers made for it.

**naga reads no ray query from SPIR-V**, and no pointer to a buffer. So each such instruction becomes a call of a function
that is only declared, before naga, and each call becomes WGSL's `rayQuery...` after. A call left over is an error. A
module that names a buffer by an address in its push constants gets a binding, and the back end binds what is there. An
address worked out in the shader is refused.

**An app is told only what is there.** The back end's device says what it can do before the first record is read
(`GPU_H_FEATURES`). Without `GPU_FEATURE_RAYS` the Vulkan device has none of the 8 extensions, so in the page an app sees
the device it saw before.

**Direct3D 12** has ray queries as `RayQuery` in HLSL (DXR 1.1). dxil-spirv makes the same SPIR-V operations of them, and the
rest is as for Vulkan. A device says raytracing tier 1.1 and shader model 6.5. That says more than there is: the tier also
means raytracing pipelines, and Direct3D 12 has no way to say "queries only". An app that makes a state object is refused it
(`E_NOTIMPL`), and the log says why. A compacted structure is the same one under a second address: it saves no memory. Its
instances may be in a buffer that is the GPU's only; wgpu wants them on the processor, so they are read back, which waits
for the GPU at each such build.

## Checked

`fixtures/vulkan/vkrays.c` traces three scenes and prints a letter a ray: instances turned, scaled and slanted, vertices
moved by a compute shader and their structure updated, triangles that are not opaque, masks, and one query started four
times. These print the same 86 lines: Mesa's llvmpipe and NVIDIA's own driver on Windows with the C program, and pisco on
llvmpipe, and on an RTX 5080 Laptop through Vulkan and through Direct3D 12.

`fixtures/d3d12/rays.c` is the same through Direct3D 12, with structures compacted, the first ones let go, and instances in the
GPU's memory. NVIDIA's and Intel's drivers on Windows 11 print the same 91 lines, 86 of them Vulkan's; so does pisco on
llvmpipe and on the RTX card over both. Microsoft's software device (WARP) draws the first two pictures the same and then
crashes; leaving out each of the program's features in turn did not change that, and why was not found.

**vkQuake's ray traced shadows** ([vkquake.md](vkquake.md)), against the real `vkQuake.exe` on Windows with the same card
(2026-12-29). Two demos recorded with the rocket launcher, a picture every 9 frames, 60 of each; 1280x720, `r_rtshadows 3`
(16 rays a texel and light), no anti-aliasing, no anisotropy, 0.0137 s a frame. "Same" is less than 0.1 % of the pixels
more than 4 of 256 apart.

| Compared | `lq_e0m4` | `lq_e0m5` |
|---|---|---|
| pisco on Vulkan, the real one | 58 of 60 same | 58 of 60 |
| pisco on Direct3D 12, the real one | 58 of 60 | 58 of 60 |
| pisco on Vulkan, on Direct3D 12 | 60 of 60 | 60 of 60 |
| the real one, itself again | 59 of 60 | 59 of 60 |
| the real one with shadows, without | 38 of 56 | 38 of 56 |

The last row is the control: the shadows change a third of the pictures. The two that differ, 19 and 55, are the same two
of both demos, and differ without shadows too, so the rays are not why. At 19 the real game differs from itself. At 55 an
explosion lights the whole picture, and pisco's is up to 7 of 256 brighter on average; why was not found.

**Speed**, the same machine, Vulkan, 1280x720: `timedemo demo1` runs at 383 and 386 frames a second with `r_rtshadows 3`,
and at 780 and 789 without. With shadows the card is 60 to 99 % busy (`nvidia-smi`), without them under 20: the rays are
what takes the time. vkQuake traces them for its lightmaps' texels, not for the screen's, so 1920x1080 costs little more
(a median of 244 in the recorded demos, 249 at 1280x720). The real one's speed was not measured.

## What it found

- naga 31's HLSL keeps a ray query's "finished" across its next start, so on Direct3D 12 only the first ray of a loop was
  traced. Shaders with ray queries are made without that check there (`crates/native-gpu/src/lib.rs`). naga's main branch
  has it right; the next wgpu needs no exception.
- naga's HLSL works out again, in a loop's `continuing` part, what the body worked out, after the counters have changed: a
  loop ended a round early. `web/gpu/native-wgsl.js` keeps such values in variables, for Direct3D 12 and Metal.
- naga goes by an integer's type where SPIR-V goes by the operation, and dxil-spirv writes every integer unsigned: in any
  shader of DXIL `int(-9.5)` was 0. `rewriteDxil` (`web/gpu/spirv-prep.js`) casts around the ten operations it concerns.
- A demo played at exactly the rate it was recorded at is no comparison: whether a message is read in this frame or the
  next hangs on a float's last bit, and the real game then differs from itself.

## Not there yet

- A window, input and sound of its own: today it is for sessions and tests.
- A game with Direct3D 12's ray queries: so far only our own program has run.
- Ray tracing pipelines (`DispatchRays`, DXR 1.0; `VK_KHR_ray_tracing_pipeline`): wgpu 31 has none on Direct3D 12.
- Rays in a browser: the same calls answered by a tree of boxes walked in WGSL.
- Boxes as geometry, vertices other than three floats, structures serialized or built on the processor, and for Vulkan
  structures copied or compacted.
