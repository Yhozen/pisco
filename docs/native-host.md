# The native host: hardware ray tracing

A browser's WebGPU has no ray tracing. The native host draws with the same back end (`web/gpu/backend.js`) and the same
WGSL as the page, on [wgpu](https://github.com/gfx-rs/wgpu) in place of the browser's WebGPU. wgpu has ray queries on
Vulkan and on Direct3D 12. It is Node with an add-on in Rust, so everything but the drawing is the Node host as it was.
It has a window for a person (`SW_WINDOW`); without one, frames go into a hidden canvas, and a session's shots are PNG
files.

## Use

```sh
tools/build-native-gpu.sh                  # the add-on for this machine, into target/native-gpu
tools/build-native-gpu.sh windows          # for Windows, with llvm-mingw (rustup target add x86_64-pc-windows-gnullvm)
SW_GPU=native SW_CLOCK=16667 SW_SESSION=<session.json> node web/run-node.mjs out/<app>/app.wasm <exe>
SW_GPU=native SW_WINDOW=full SW_SAVES=<folder> node web/run-node.mjs out/<app>/app.wasm <exe>   # to play it
pisco run <app> --window                                                                       # the same, an installed app
RAYS_PARTS=oracle,native,none tests/gfx/rays.sh
tests/gfx/window.sh
```

- `SW_GPU_BACKEND=vulkan|dx12|metal` and `SW_GPU_NAME=<a part of its name>` choose the GPU; without them it is the first
  one with ray queries, a discrete one before the others. `SW_GPU_RAYS=0`: as on a GPU without them.
- `SW_WINDOW=full` is full screen, `SW_WINDOW=1280x720` a window of that many of the screen's pixels. F11 changes between the
  two (on a Mac Control+Command+F: F11 is the system's there). In full screen the mouse is the game's at once, in a window with the first click into it; another window in front
  frees it.
- **From PISCO Play** a game whose recipe has `[run] native` opens in this window with a click, where the add-on is there
  ([spec/local.md](spec/local.md#a-window-of-its-own)); its page waits until the window is closed. `pisco run <app>
  --window` gives it the same arguments. An image's translated shaders are read from its drive. A kit has the add-on when
  made with `pisco kit <folder> --native target/native-gpu`, and a release's kit for Windows has it. The licences of what is linked into it
  are in a file beside it (`tools/native-licenses.mjs`).
- Direct3D 12 needs Microsoft's `dxcompiler.dll` and `dxil.dll` beside the add-on (`tools/setup-toolchain.sh dxc`; the
  build copies them). Without them its device has no ray queries.
- `SW_GPU_PIPELINES=<file>` keeps the pipelines a run drew with, and the next run makes them while the app starts.
- `SW_SHADER_STORE=<folder>` keeps the shaders translated as an app ran.
- `SW_GPU_LOAD=1` says at each shot how busy the threads and the GPU were; with `2`, the pipelines too. A
  [debug run](debug-runs.md#levels) keeps the totals in every sample, and the pipelines in its last.
- To look into a frame: `SW_GPU_APART=<folder>` keeps a picture of what each pass wrote, `SW_GPU_HITCHES=<ms>` says what each
  longer frame waited for ([spec/host.md](spec/host.md)).
- To keep how a run went, each frame's time and the host's counters, as files: `SW_DEBUG_RUN=<folder>` ([debug-runs.md](debug-runs.md)).
- On Linux, Mesa's llvmpipe has ray queries from 24.3 on, on the processor: enough for the tests.

## The parts

| Part | What it does |
|---|---|
| `crates/native-gpu` | wgpu 31 as a Node add-on: objects by number, a pass's commands as words in one call |
| `web/gpu/native.mjs` | WebGPU's objects over it (`GPUDevice`, encoders, `navigator.gpu`), with `createBlas`, `createTlas` and `buildAccelerationStructures` added |
| `web/gpu/native-host.mjs` | starts the back end in `web/run-node.mjs` |
| `web/gpu/window.mjs`, `crates/native-gpu/src/window.rs` | the window: a frame shown, the keyboard and the mouse (winit) |
| `crates/native-gpu/src/sound.rs` | the mixer's ring on the sound card (cpal) |
| `web/browser/input.js` | keys and mouse into the app's ring, for the page and the window |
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

**A ray query may be given to a function.** wgpu itself writes each operation on one so, and naga takes a query on a function's own variable
only. Such functions are put in place of their calls first (`web/gpu/spirv-inline.js`). One that returns in the middle is refused.

**An app is told only what is there.** The back end's device says what it can do before the first record is read
(`GPU_H_FEATURES`). Without `GPU_FEATURE_RAYS` the Vulkan device has none of the 8 extensions, so in the page an app sees
the device it saw before.

**Direct3D 12** has ray queries as `RayQuery` in HLSL (DXR 1.1). dxil-spirv makes the same SPIR-V operations of them, and the
rest is as for Vulkan. A device says raytracing tier 1.1 and shader model 6.5. A compacted structure is the same one under a second address, for Vulkan too: it saves no memory. Its
instances may be in a buffer that is the GPU's only; wgpu wants them on the processor, so they are read back, which waits
for the GPU at each such build. Where the app copied them there from its own memory, as wgpu does, they are known from the copy
(`web/gpu/copied.js`) and nothing waits.

**On Metal the builds are put in order by a patch.** A top level structure names those in it by numbers, which Metal does not take for a
use of them, and wgpu 31 does no more (gfx-rs/wgpu#9215). So one could be built before what it holds was there, and rays missed those
things: `vkrays` was wrong in 7 of 60 runs on an M1. By that issue an M5 Pro misses all of them when the two are in different submissions.
`tools/build-native-gpu.sh` builds the add-on on a Mac with `crates/native-gpu/wgpu-hal-metal.patch`: each build waits for the one before it, by
a fence. Then 0 of 80, and 0 of 20 on an M5 Pro. The lists are encoded on several threads, so the fence is signalled once by a list of its own
before any other can wait for it. It goes once wgpu has this itself.

**A raytracing pipeline becomes a compute shader** (DXR 1.0: a state object and `DispatchRays`). wgpu 31 has such pipelines on Vulkan
alone, and has no arguments in their shader tables. So none is made. The ray generation shader is called for each ray of a compute
dispatch, and `TraceRay` is a function: a ray query that asks the any-hit shaders and then calls the closest hit or the miss shader.
Which shader stands in which record of the tables is written into the shader ([the rules](spec/shaders.md#a-raytracing-pipeline)).
Its parts are `rt/gdk/d3d12_rays.c` (the state object), `web/gpu/rays-pipeline.js` (the tables, at the dispatch), `rays-state.js` (the
name of the shader) and `rays-join.js` (the shader, made by `tools/shader-prep.mjs`). Our own program, `fixtures/d3d12/pipeline.c`,
prints what NVIDIA's and Intel's drivers do.

**A lost device is told** as in the page (`GPU_H_LOST`, [spec/host.md](spec/host.md)). wgpu does not answer a map it could not
wait for, so `native.mjs` answers all that waits once the loss is said, and what is asked after it. `device.destroy()` loses the
device on purpose: `tests/gfx/device-lost.sh` does so where the add-on and a GPU are. No driver was seen to lose one here.

**A pipeline's values are written into the WGSL.** Where a pipeline sets overrides, the add-on makes them constants first. naga 31 puts
them in itself otherwise, and four shaders of Metro Exodus came out broken ("Expression can't be introduced").

**No check of an indirect dispatch's size** on Vulkan. wgpu makes one of more than 65,535 groups a side nothing. Direct3D 12 has that limit on
paper too, but Unreal Engine 5 asks for 160,000 at once, and its picture is right only when they run. (On the Direct3D 12 back end wgpu needs the check for its own
built-in values, so there it stays.)

**wgpu has a thread of its own.** The back end's calls are gathered there and answered by events, as a browser's are by its GPU
process, so the page's thread pays for none of the encoding and submitting. What is read back is read where it is mapped. An
error is an `uncapturederror`, or the answer of its error scope.

**No counter in loops.** wgpu bounds every loop with a counter of its own. NVIDIA's Vulkan compiler gave a shader of Metro Exodus Enhanced
Edition wrong values with it ([what was seen](metro-exodus-enhanced.md#what-it-asked-for)), so it is left out; the checks of
indices stay. A shader with an endless loop then hangs the GPU until Windows resets it, as it does on Windows itself.

### Shaders translated as an app runs

An app of Direct3D 12 may make a shader nobody has seen before. The add-on has dxil-spirv as a library beside it (`pisco-dxil`, from
`tools/dxil-wgsl/dxil2spv.cpp`) and naga in it, and the back end asks them for a shader that has no translation beside the app
(`web/gpu/dxil-translate.js`, the same steps as `tools/shader-prep.mjs`). `SW_SHADER_STORE` keeps the results in a folder named by the translator's own
bytes: another translator makes them again. Without the library a shader needs its translation before the run.

### Dispatches side by side

WebGPU has each dispatch of a pass wait for the last where both write one resource. Direct3D 12 waits only where the app says so. For its
apps the add-on leaves wgpu's waits out and puts one where the app had a barrier (`GPU_L_BARRIER`, `crates/native-gpu/src/order.rs`). wgpu has no way to
say that, so its Vulkan device gets three functions of ours in its table.

### What is sent together

Encoding is done by up to four threads, and one ("gpu line") sends what they made, in order (`line.rs`). While the GPU has work it holds
small lists back and sends up to 48 as one: each submission costs that thread 0.1 ms, and the GPU a pause. The bytes an app wrote go as copies of
Vulkan's own, one command for each buffer (`raw.rs`). Up to 96 lists may owe the app their answers, where a page allows 16: a frame of
Unreal Engine 5's is about 75 lists.

How many submissions the GPU has before lists are held back depends on the back end: one, on Metal 24. On an M1, frames a second (two
or three runs each; made-up frames: small passes, three frames in flight):

| Submissions queued first | 1 | 24 | no end |
|---|---|---|---|
| Horizon's forest, about 12 submissions a frame | 343, 361 | 454, 459 | 449, 437 |
| made-up frames of 12 submissions | 547, 547 | 1199, 1204 | 1192, 1194 |
| made-up frames of 90 | 176, 177 | 174, 174 | 157, 157 |

So holding back pays with many small submissions there too, and costs a game with few of them a fifth of its speed. Why the GPU stands still then
was not looked into. No game with as many submissions as Unreal Engine's was run on a Mac's native host.

### The window

**The window is the page's canvas.** The back end draws a frame at the size it is shown at, as it does for the page, into
a texture; the add-on draws that in the middle of the window, black around it, with the pointer over it when the app
shows one. In full screen it shows the newest frame at each refresh, in a window on Windows each frame at once (waiting for the
refresh there stopped every twelfth frame for 280 ms). It waits for none: an app that asks for vertical sync waits by its
own clock (`rt/clock.c`), at the screen's rate, which it is told with the screen's size (`SW_DISPLAY`). The window's
events come on a thread of their own, and the sound card asks for its frames on another, so a long frame holds back
neither a key nor a sound.

**On a Mac** AppKit tells of a window on the process's first thread only, which is Node's. So the window's loop has no thread of its
own there: the page's thread looks after it every 4 ms, between its own jobs (`window_look`). Three things follow. A key waits up
to 4 ms, or for the job under way. While its edge is dragged the picture stands still. And each frame is shown at a refresh
(Metal has no way to show the newest one untorn), so an app faster than its screen waits for it. wgpu asks the window from
the add-on's thread whether it is covered, which AppKit does not promise to allow (gfx-rs/wgpu#10627); nothing was seen of it. Full screen is the system's own,
in a space of its own, without the Dock and the menu bar. Command+Q closes the window as its button does. The screen stays on while the app runs. The
process is called "node" in the Dock: a name and an icon need an application around it.

**Closing it** puts an event in the app's ring, and the app's window gets a `WM_CLOSE`: a game keeps its settings and ends.
One that has not ended five seconds later is ended. An app that reads no such ring (a console's) is ended at once.

## Checked

`fixtures/vulkan/vkwindow.c` shows a picture and says what its window is told. `tests/gfx/window.sh` drives it on an X server
that shows nothing: the picture's pixels, 17 lines of keys, buttons, wheel, motion and the end, which the same program
said on Windows 11 with the same input, a window made smaller, closed, and closed on an app that takes no notice. The
sound's reader passes the page's test (`tests/audio/ring.mjs native`): 16 of 16. On Windows, with real key presses and an
RTX 5080 Laptop (2026-12-29): `vkwindow` in pisco's window is told each key, button, notch and pixel once; vkQuake at
2560x1600, full screen, over Vulkan and Direct3D 12, played from its menu, no silence for want of frames in the sound,
and its settings written when it is closed.

`fixtures/vulkan/vkrays.c` traces scenes and prints a letter a ray: instances turned, scaled and slanted, vertices
moved by a compute shader and their structure updated, triangles that are not opaque, masks, and one query started four
times. These print the same 86 lines: Mesa's llvmpipe and NVIDIA's own driver on Windows with the C program, and pisco on
llvmpipe, and on an RTX 5080 Laptop through Vulkan and through Direct3D 12. A fourth picture was added on 2026-12-30: two structures compacted
as wgpu does it, the first ones destroyed, and the first picture must come again. Pisco prints it on an M1; no driver was asked yet.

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

**On a Mac** (M1, macOS 27, 60 Hz, 2026-12-30), looked at: `vkwindow` in a window and in full screen, its colours and edges right,
2880x1800 of the screen's pixels. vkQuake in full screen with `r_rtshadows 3`, standing in `lq_e0m4`: 60 frames a second; two runs of 9 s each way,
95 % of the frames came within 17.1 and 17.3 ms of the last when each waits for the refresh, 22.0 and 23.0 ms when shown at once.
It went on while another application was in front. `vkrays` prints there the lines it prints elsewhere; `fixtures/d3d12/rays.c` was not run there. There is no test of the window that runs by itself on a Mac.

**Metro Exodus Enhanced Edition** ([metro-exodus-enhanced.md](metro-exodus-enhanced.md)), a game lit by Direct3D 12's ray queries: its
first level's opening, at 49.5 frames a second in 1920x1200, and next to the real one.

## What it found

- wgpu 31 gives Metal a geometry's own transform by rows, and Metal reads it by columns (gfx-rs/wgpu#11430): no ray met `vkrays`' strip of
  triangles on a Mac. There `web/gpu/rays.js` copies it turned.
- naga 31's HLSL keeps a ray query's "finished" across its next start, so on Direct3D 12 only the first ray of a loop was
  traced. Shaders with ray queries are made without that check there (`crates/native-gpu/src/lib.rs`). naga's main branch
  has it right; the next wgpu needs no exception.
- naga's HLSL works out again, in a loop's `continuing` part, what the body worked out, after the counters have changed: a
  loop ended a round early. `web/gpu/native-wgsl.js` keeps such values in variables, for Direct3D 12 and Metal.
- naga goes by an integer's type where SPIR-V goes by the operation, and dxil-spirv writes every integer unsigned: in any
  shader of DXIL `int(-9.5)` was 0. `rewriteDxil` (`web/gpu/spirv-prep.js`) casts around the twelve operations it concerns. The
  last two were shifts to the right (2026-12-30): `x >> 31` of a negative number was 1, not all ones.
- A demo played at exactly the rate it was recorded at is no comparison: whether a message is read in this frame or the
  next hangs on a float's last bit, and the real game then differs from itself.

## Not there yet

- Sound on Linux: cpal needs ALSA's headers there, which the build does not ask for. A window on Wayland itself (it is XWayland's).
- A gamepad, and input for what is no Windows program (a console's, React Native's): the window fills the Windows ring only.
- An app image: the back end reads an app's translated shaders from a folder here, not yet from an image's drive. PISCO
  Play needs that ([launcher/PLAN.md](../launcher/PLAN.md)).
- The pointer in a menu begins in the picture's corner until the mouse moves: on Windows it is where it was before.
- Direct3D 12 as the back end for shaders with 16-bit integers: naga 31 stops at a float made one of them when it writes HLSL.
- Of raytracing pipelines: callable shaders, boxes, collections, arguments that differ from one record to the next, and Vulkan's
  (`VK_KHR_ray_tracing_pipeline`). With Direct3D 12 or Metal as the back end every instance has the first hit group: wgpu takes its number on
  Vulkan only.
- Rays in a browser: the same calls answered by a tree of boxes walked in WGSL.
- Boxes as geometry, vertices other than three floats, structures serialized or built on the processor.
