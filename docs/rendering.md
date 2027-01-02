# The picture: render scale, anisotropy, the display's pixels (2026-12-18)

PISCO draws what an app draws. A game of 2005 asks for a 640x480 back buffer, filters its textures as cards of 2005
did, and is shown today on a screen with ten times the pixels. This page is about what the host can do with that
without touching the app: draw its frame with more texels, filter its textures better, and put the frame on the
screen's own pixels. It also records what a draw costs the back end on the path those games take, and what was cut.

Nothing here changes what the app is told. It still gets the size it asked for, reads back the pixels it expects,
and its colours are the ones it chose. No effect is added: no bloom, no lighting of our own. The pictures are the
app's, with more samples.

Everything below was measured in headless Chrome on SwiftShader (a GPU drawn by the CPU, 4 cores): the machine had
no GPU. Frame rates on a real GPU are **not measured**. Where a number is SwiftShader's, it says so.

## The options

They are the player's ([player.md](player.md#options-the-query)), experimental:

| Option | Does | Default |
|---|---|---|
| `scale=<1..4>` | a Direct3D 9 or OpenGL app's targets are drawn with that many texels a pixel, each way | 1 |
| `aniso=<1..16>` | anisotropic filtering of that degree where the app filters a texture linearly; 1: none, not even the app's own | the app's own |
| `present=display` | the canvas has the screen's pixels; the frame is drawn into them by area | with `scale` |
| `present=frame` | the canvas has the frame's size; the page stretches it (as before) | without `scale` |

With no option nothing changes: the same records, the same frames, the same canvas.

With `tools/run-chrome.mjs` they go in `PAGE`: `PAGE='scale=2&aniso=16' node tools/run-chrome.mjs <image>`. At the
end of a run the page says what was done, when an option is not the default:

```
gpu picture: scale 2 (6 targets drawn larger, 1 writes and 4 read-backs in the app's pixels, 1 depth textures added),
anisotropy 16, the frame 640x480 into 539x404 by area (2x2 samples a pixel, as light)
```

## The passes of a frame

The apps this is for (Direct3D 9: `rt/windows-x86/d3d9_gpu.c`; OpenGL: `rt/windows-x86/opengl32.c`, `rt/windows-x64/opengl32.c`) send
*explicit records* on the GPU ring (`rt/d3d12_cmd.h`): a pass, a viewport, a draw with its pipeline, buffers,
bindings and uniform block. The back end (`web/gpu/explicit.js`) keeps the objects and the order. It adds no pass
between the app's and removes none:

| Pass | Whose | When |
|---|---|---|
| the app's passes | the app | as it opens them: Narbacular Drop's session has 8,650 in 6,256 frames, with 539,620 draws |
| the frame onto the canvas | the host | once a frame: a 1:1 copy, or the area filter below |
| the frame read back | the host | only for a test's shot, a recording or a hash |
| a write of the app's pixels into a target drawn larger | the host | only with `scale`, only when the app writes one (`UpdateSurface`, `ColorFill`) |
| a target drawn larger averaged down | the host | only with `scale`, only when the app reads one back (`GetRenderTargetData`, `glReadPixels`) |

Direct3D 10 to 12 have a back end of their own (`web/gpu/backend.js`). It opens a pass when the targets change, and here it does
add passes: a draw whose vertex shader chooses the target's layer takes a pass a layer, or, for depth alone (a cube of
shadows), one pass over a strip of all layers and a copy into each. When it does which, and what each costs, is in
[the spec](spec/shaders.md#a-layer-of-the-target). The pipelines for the strip are made in the background and no draw waits
for them.

## Render scale

A front end marks a resource `GPU_RESOURCE_SCALABLE` when the host may make it larger than it is told
([spec/host.md](spec/host.md#rings)). The back end then creates it with `scale` times the texels each way, and keeps
the app's size beside it:

- **What is drawn larger**: a 2D render target or depth buffer with one level and one layer. The back buffer, its
  depth buffer, a render target texture, a shadow map.
- **What is not**: a texture with more levels, a cube, a volume. A depth buffer used with one of those gets a
  second depth texture at that target's scale (`depthAt`). That is right as long as what is drawn there starts from
  a depth clear or does not test depth, the rule `d3d9_gpu.c` already has for a depth buffer larger than its target.
- **Records stay in the app's pixels.** A pass's viewport and scissor are multiplied. A write brings the app's
  pixels: they go into a texture of their own size and are drawn into the target, each one filling its `scale` x
  `scale` texels, in order with the passes (no submit). A read-back is the average of each pixel's texels.
- **The half-pixel offset** of Direct3D 9 is given in the app's pixels (`1/width`), so the geometry lands where it
  did: a frame at 2, averaged 2x2, is the frame at 1 but for the edges.
- **Who sets the flag**: Direct3D 9 and OpenGL, whose shaders (ours, from the fixed function, from shader model 2,
  from an ARB program or from GLSL) reach a target only by normalised coordinates. The two exceptions, an ARB fragment program that
  reads `fragment.position` (a heat haze looks up the frame's copy there) and a pixel shader of model 3 that reads
  `vPos`, divide it by the WGSL override `pisco_scale`, which the back end sets to the target's scale when it makes the
  pipeline: the program gets the app's pixels, in steps of 1/`scale`, and `vPos` their whole numbers. Direct3D 11, Direct3D 12 and Vulkan do not: their shaders read
  targets by pixel (`Load`, `SV_Position`, `texelFetch`), and a target of another size would be read wrong.

Limits:

- A line or a point is one texel wide, so it is thinner at a larger scale, and dimmer once averaged.
- A write to a depth buffer drawn larger, and a read of one, are left out and counted (`skipped`). No app here does
  either.
- A scale is lowered where the target would pass the device's largest texture (`maxTextureDimension2D`). A pipeline
  with `pisco_scale` made before that (the window grew, with the same programs) keeps the scale it was made with.
- It costs what it draws: `scale`² the texels to fill and to keep.

## Anisotropy

`aniso=<n>` gives a sampler `maxAnisotropy` n where the app filters linearly both when a texture is magnified and
when it is made smaller. WebGPU wants the filter between levels linear too, so it is made linear there; the levels
the sampler may read stay the app's. A sampler that takes the nearest texel either way is left alone: a font, a
lookup table, a game that wants its pixels square. A sampler that already asks for more keeps what it asks.

`aniso=1` takes away the app's own, for a renderer in software, which takes the samples one by one. San Andreas asks for 16 in most of the street's draws (860 of 1,002 in a captured
frame). On SwiftShader, 2 cores' worth of CPU, 20 frames of it drawn again (`tools/gpu-replay.mjs --chrome`) take 291 to
309 ms, and 212 to 215 with `aniso=1`.

On the D3D12-shaped path (`backend.js`: Direct3D 11 and 12, Vulkan) the same rule is applied to a sampler whose
filter is linear both ways and is not a comparison. That part has not been run: no such app was on the machine.

## The frame into the display's pixels

Before, the canvas always had the frame's size and the page stretched it with CSS (`image-rendering: pixelated`). A
640x480 frame in a 1008-pixel-wide box is 1.575 pixels a texel: some texels were one pixel wide and some two.

With `present=display` the canvas has the size of its box in the screen's own pixels (a `ResizeObserver` on
`device-pixel-content-box`), and the back end draws the frame into it. Each pixel of the canvas is the average of the
part of the frame it covers, by area, exactly:

- **Larger than the frame** (1 sample a pixel): every texel is a block of whole pixels, with a blend one pixel wide
  where two meet. Sharp, and even.
- **Smaller than the frame** (a render scale, or a small window): a true box filter. The texels a pixel covers along
  an axis are taken two at a time, each pair by one bilinear sample placed between the two by their shares: 2
  samples an axis up to three texels a pixel, 3 up to five, 4 beyond. The shader is generated for the count, with
  no loop.
- **As light.** An 8-bit frame holds display-encoded colours. It is read through its sRGB view and written through
  the canvas's, so an edge between a bright and a dark texel is not drawn too dark.

A shot, a recording and a frame's hash read the frame, not the canvas: a test sees what the app drew whatever the
window is. The mouse is mapped by the frame's size (`canvas.dataset.frame`), not the canvas's.

**It is not the default.** On a software GPU every pixel of a pass is the CPU's work. Narbacular Drop's first 901
frames, a 640x480 frame into a 672x504 canvas, SwiftShader:

| Present | Frames a second | A frame |
|---|---|---|
| `frame` (the 1:1 copy) | 62.6, 66.7 | 15.5 ms |
| by area, colours as they are | 40.3 | 24.8 ms |
| by area, as light | 26.5 | 37.7 ms |

The tests run there, and on a real GPU the pass has not been measured at all. So the page asks for it only when
told to, or with a render scale: a larger frame squeezed by the page's nearest stretch would throw its samples away.
Making it the default where the adapter is not a software one is one line in `web/browser/main.js`, for after a run
on a real GPU (`GPU=host`). The first version of this pass had loops and a `pow` a texel and made the whole session
2.4 times slower before it was measured; the numbers above are after it was rewritten twice.

## What a draw costs the back end

Profiled first (`TRACE=<file> node tools/run-chrome.mjs ...`, `tools/trace-top.mjs`), on a benchmark of our own:
`fixtures/d3d9/draws.c`, 2,000 small squares a frame, each with its own world matrix, the texture changed every 8th
draw. Ten seconds of it, SwiftShader:

| | Before | After |
|---|---|---|
| the app's thread | 97 % waiting for the back end | the same |
| the GPU process | 9.5 s of 10 busy | 9.4 s |
| the page's thread, working | 2,019 ms (13.2 ms a frame) | 1,033 ms (6.5 ms a frame) |
| of that: `draw` | 348 ms | 151 ms |
| `setBindGroup` | 171 ms | 35 ms |
| the ring's tail (`set`) | 126 ms | not listed (under 1 ms) |
| the garbage collector | 151 ms | 2 ms |
| frames a second | 15.3 | 15.9 |

The software GPU is the limit on this machine, so the frame rate hardly moves. What was cut is the page thread's
share, which is what a real GPU would leave as the cost:

- A draw is read from the ring's words where they are. It made an object, three arrays and a string before.
- Its bind group is found by the ids of its bindings in a table on the pipeline's layout: 64 entries, and twice as
  many whenever a draw puts out an entry that was still good, 4,096 at most (with 64 and no more, two textures whose
  ids are 64 apart, drawn in turn, missed at every draw, and so did 765 of 1,000 draws over 300 textures, the scene of `tests/explicit-draws.mjs`). The
  textures are checked when a group is made, and again after any resource is destroyed.
- The uniform block is copied word by word, with no view made for it.
- The pipeline, a vertex buffer at its offset and the index buffer are set only when they differ from what the pass
  has, a draw's stencil reference too. The dynamic offset goes in a `Uint32Array`, not a new array.
- A record that finishes at once costs no promise (`ring.js`: it awaited every record). The writer is woken when the
  ring is empty, when an eighth of it was read, and before a record that takes its time: not once a record. (The
  null back end in Node gave a promise for every record all the same until 2026-12-21: its `handle` was `async`;
  [speed.md](speed.md#narbacular-drops-drift-since-040-2026-12-21).)

Left as it is: the uniform blocks' upload, 256 bytes a draw (WebGPU's alignment for a dynamic offset), 230 ms of the
1,033.

### The switch

The new draw and the new reader are the default. The old ones are kept beside them: `SW_GPU_DRAWS=before` (a `debug`
variable, [spec/host.md](spec/host.md)) runs Direct3D 9's and OpenGL's draws as `explicit.js` `drawBefore` and reads
the ring as `ring.js` `runBefore`, in the page (`&SW_GPU_DRAWS=before`, or the variable with `tools/run-chrome.mjs`)
and in Node (the null back end's reader). The page says so in a `gpu:` line. It is there to tell a fault or a
slowdown of the new path from one of the rest; it goes once the new path has been run on a real GPU and by the
games. `tests/run.sh picture` runs the fixture with it too. Narbacular Drop's session with it: the same records, and
its 13 shots the same bytes as the new path's.

### What a frame sends

Both back ends count what they send to the GPU, a frame each, by kind (`web/gpu/sent.js`): `stats.sent` in the page
(`&stats=1`), a `gpu sent:` line at the end of a run (the page's console, and Node's, where the null back end counts
what the page's would send), and a `sent` line at each present of Node's trace (`SW_GPU_TRACE`). An explicit record's
writes (Direct3D 9's) are counted as `records` and `textures`, its uniform blocks as `constants`; nothing else of
those draws changed. Direct3D 11's buffers are sent once and then where a write was reported, and `SW_GPU_VERIFY=1`
checks that no write went unreported ([ezengine.md](ezengine.md#what-a-frame-sends-of-direct3d-11s-buffers)). The
line ends with the GPU buffers the page makes for buffers, now and at most: Direct3D 11's constant buffers and dynamic
vertex and index buffers share slabs of 4 MiB, one GPU buffer each
([ezengine.md](ezengine.md#what-direct3d-11s-dynamic-buffers-cost)).

In the page the line then has the copies of buffer views that shaders read through a texture
([spec/shaders.md](spec/shaders.md#the-module)), when there are any: how many, how many bytes went straight from the
buffer into the texture, and how many through a padded buffer first, which is a second copy of them. Whole rows
(65,536 bytes) of a view go straight when the view begins at a multiple of 16 bytes, a texel's size, which WebGPU asks of
`copyBufferToTexture`. The part of a row at a view's end goes through the padded buffer, for the zeros after it, and so
does all of a view that begins elsewhere. Views read as uniform buffers (images translated before 2026-12-24) are in the
count too: their bytes are counted as through the padded buffer, and are copied once.

### The page's garbage

At Rise of the Tomb Raider's ledge (1,231 draws a frame, 35 frames a second) the page's thread allocated 175 MB a second,
nearly all of it dropped within the frame. V8's sampling heap profiler, what is collected counted too, by function:

| MB a second | before | after |
|---|---|---|
| in all, four runs each | 174 to 178 | 42 to 44 |
| `flush`: the ranges a segment reads, an array each, sorted and merged in new ones | 26.5 | 0.4 |
| `bindGroups`: the bindings and groups of a draw in new arrays | 17.7 | 7.3 |
| `execute`, and the views of a list's words (`subarray`) | 21.4 | 5.2 |
| `constants`, `drawWith`, `draw`: a range listed for the upload, most of it | 30.4 | 5.3 |
| `sent.js`: a view for each write, a small array for each report | 28.6 | 2.0 |
| `knownPipeline`: a key made again in each pass | 9.2 | under 0.4 |
| `view`: a key string for each view asked for | 5.6 | under 0.4 |

(An inlined function's garbage is counted under the one it is inlined into.) What changed, in `web/gpu/`:

- A segment's ranges of a buffer are numbers in one array that the buffer keeps, sorted and merged in place
  (`sent.js` `mergeSpans`). A buffer whose bytes are all on the GPU is passed before that.
- `writeBuffer` gets the ArrayBuffer and a place in it. A buffer's copy (`shadow.js`) is filled by a `memory.copy` in the
  compare's module.
- A draw's bindings and groups, its arguments and what the pass has set are written over, not made again. The records that
  only set state are read where they are.
- The same target formats are the same array in each pass, so a pipeline's last draw is known again there.

Measured on an M1, headless Chrome, 1280x720, no other Chrome of the tests open. The frames in spans of 30 s from 61 s
on, the footprint from 120 s on:

| run | page | frames a second | median frame | garbage, MB a second | short collections, ms a second | the tab's footprint |
|---|---|---|---|---|---|---|
| 1 | after | 36.1 to 36.2 | 24.6 to 24.7 ms | 42.7 | 4.3 | 3.63 to 3.69 GB |
| 2 | before | 35.0 to 35.4 | 25.3 to 25.4 ms | 178.0 | 12.2 | 3.86 to 3.94 GB |
| 3 | before | 34.7 to 35.3 | 25.3 to 25.6 ms | 174.4 | 12.9 | 4.41 to 4.89 GB |
| 4 | after | 35.5 to 36.1 | 24.6 to 25.0 ms | 44.0 | 4.7 | 3.71 to 3.77 GB |

(Load 3 to 6, but in run 4 something else of the Mac's took it to 19 at 91 s: its 35.5.)

The GPU is the limit there (95 to 97 % busy), so the frames gain little: under one a second.

Four runs before those, in turn, had three other headless Chromes open, idle, 1.5 GB together: 34.5 to 35.2 frames and
175.1 and 175.3 MB a second before, 35.9 to 36.1 and 42.4 and 42.7 after. A run with the first half of the change, in the
same time, gave only 30.0 to 32.5, with more CPU time a frame in the GPU process too; why is not known.

The tab's memory: the old page's footprint jumps in half of its runs, within about two minutes: over 4.4 GB in 6 of 12
(up to 4.9), with or without the other Chromes. In the 4 runs with this it stayed at 3.6 to 3.9 GB. Four are too few to say
that it cannot jump. Where the old page does not jump, the gain is small: 0.25 GB between runs 1 and 2, and five
shorter runs of it from before lay at 3.6 to 4.0 GB, close to the new page's.

A captured frame drawn again by both pages: the same writes and draws, and 26 of 2,073,600 pixels one step of 255 off. Two
runs of the old page differ from each other by 47.

What is left, by its size: the bindings worked out again (500 a frame), the list's records, and the descriptors copied out
of guest memory (`slice`).

**What a full collection costs.** What outlives a few frames is freed only by a full collection of the page's heap. In Gothic 1
Remake's demo on an M1 one took 4 to 13 ms of the page's thread by itself, and then 20 to 26 ms in which V8 walks all
the compiled functions of the process. That is linear in their number: on a page made for it with 200,000 small functions a
collection takes 2.7 ms, and 0.5 ms without them. Where the module is held changes little: with the page's own reference
to it gone too, a stop was 19.7 ms in place of 22.5. So a game with much code pays for each one, and what helps is less
garbage of that kind. Half of it there came of GPU buffers made and ended in the same frame, their
bind groups, and a promise each. Small buffers are parts of larger ones now
([ezengine.md](ezengine.md#small-buffers-are-parts-of-a-slab-from-the-start)), and what ended is asked for once a submit. In
its mine, by turns, 60 s standing and 70 s turning in each run (1280x720, medium settings, on the charger):

| | full collections, standing and turning | short ones, ms in all | frames a second |
|---|---|---|---|
| before | 5, 6 | 925 | 24.6, 25.8 |
| after | 2, 4 | 363 | 24.3, 26.0 |
| before | 5, 6 | 915 | 23.9, 25.4 |
| after | 3, 3 | 362 | 24.7, 26.4 |

Buffers made a frame: 113 before, 4 after; bind groups 141 and 98 standing, 126 and 84 turning. By V8's sampling
profiler, what only full collections free was 338 MiB a minute before and 133 after. The card is the limit there,
so the frame rate does not say much.

**The tables behind it.** A draw whose bindings are not its pipeline's last ones looks two things up. What a descriptor
is (a view, a buffer's range, a sampler) is found by a hash of its eight words, in one table for each kind of binding
that all pipelines share. The bind group is found by a hash of the layout and of what it holds, then compared thing by
thing. Both were maps before: a table of 8,192 places for each binding of each pipeline, and a map in a map for each thing
a group holds. In Shadow of the Tomb Raider, with 2,000 pipelines of about 15 bindings, making and sweeping the groups'
maps was a tenth of the page's work. This and the slabs of small slots that grow (changed at the same time, measured together): at a
view where the page's thread is the limit 32 frames a second for 27, and 906 bind groups made a frame for 1,457 (an M1,
1280x720, one still scene).

**The formats of the views bound** are a part of a pipeline's key where a shader reads a typed buffer or a pixel shader
writes a storage texture, so they are asked for at every draw of such a pipeline, before the pipeline is known
(`web/gpu/view-formats.js`). Each time the root signature was searched for the binding, its descriptor copied out of guest
memory and the key's part put together again. Now each binding of a pipeline state keeps where it is, the words its part
follows from, and the part. The words are still read at each draw, where they are, and a texture is still asked for by
its id, so a view that changed is seen without a report of it. In Gothic 1 Remake's demo, a walk of 25 s with about 660
such questions a frame (an M1 on battery, three walks before and four after, a clock call in each question): 1.23 to
1.30 us a question before, 0.46 to 0.53 after. In the frames of over 90 ms, which have twice the draws, that is 2.4 ms a frame
before and 0.9 after. The number of such frames did not fall: 8 to 16 a walk before, 8 to 18 after, and 9 to 20 and
11 to 19 in twelve more walks by turns on the charger. The page says at the
end of a run how many were asked for and how many worked out (`gpu view formats:`). `tests/run.sh viewformats` compares
40,000 draws with an answer worked out from nothing, and `d3d11typedgfx` draws from a buffer made before each draw,
and with a shader that has no uniform buffer left, so that a view's place is in the key too.

**Buffers' bytes go through mapped buffers of the page's own** (`web/gpu/uploads.js`). `queue.writeBuffer` costs the page
about half a millisecond a MiB when the writes are small and many, and a frame of Gothic 1 Remake's demo has 360 to
400 of them, 6 MiB in all. A buffer that stays mapped takes the same bytes by a plain copy. The GPU then copies them to
where they go, in an encoder that is submitted before the segment's own, so the order is `writeBuffer`'s. After the
submit the buffer is asked for again. There are at most 16 of them, 2 MiB each. When none is free, for a write larger than
one, and for the first 64 KiB of a segment, `writeBuffer` is used as before. Measured by turns within one run, the camera
turning in full circles at the first camp (an M1 on the charger, 1280x720, medium settings, about 800 frames each way):

| draws a frame | `writeBuffer`, ms | mapped after 64 KiB, ms | the page's work before and after, ms |
|---|---|---|---|
| 400 to 1,400 | 2.8 | 1.0 | 21.9, 20.0 |
| 1,400 to 2,000 | 2.9 | 1.2 | 26.2, 24.3 |
| over 2,000 | 3.3 | 1.2 | 32.8, 29.3 |

(The times are those of the writes and the submits together.) The frames were not shorter for it: 50 to 63 ms both ways,
as the graphics card is the limit at these views on that machine. `tests/run.sh uploads` compares 3,000 segments with what
`writeBuffer` alone gives, on a stand-in for WebGPU, and `uploadsgfx` 300 in Chrome. The page says at the end of a run how much went this way (`gpu uploads:`).

**What the app has ended is asked for once a submit.** A buffer or a texture the app lets go may still be in use by the GPU, so
the page destroys it once `onSubmittedWorkDone` says that work is done. It asked that for each of them, a promise each, and
sent the copies that waited first, a submit of its own. Now all that ended before a submit goes with that submit: one
question, and no copy is sent early for it (`end` in `web/gpu/uploads.js`; 64 of them at most wait for a submit). Gothic 1
Remake's demo asked 111 times a frame and asks twice.

**Dispatches that follow each other are in one compute pass.** Each had a pass of its own. WebGPU keeps the order of what
the dispatches of a pass write and read, so the pass ends only where something else is recorded: a draw, a copy, a clear,
a texture's copy that a shader reads. The page says it at the end of a run: `gpu compute: <n> dispatches in <n> passes;
<n> pipelines (<n> ahead of their dispatches), <n> waits of <n> ms in all (the longest <n> ms)`.
A captured frame of Shadow of the Tomb Raider's menu, drawn again both ways, is the same byte for byte. What it gives in
frames a second is not measured alone.

### A target no shader writes

An app says of a texture what it may be used for, and Unreal Engine 5 says of most of its render targets that a shader
may write them. The page made each of those with WebGPU's usage for it (`STORAGE_BINDING`). Metal keeps a texture
compressed, without loss, only when its usage has no writes by shaders, says Apple's
[documentation](https://developer.apple.com/documentation/metal/optimizing-texture-data) of the A12's family of GPUs;
of Macs and later families it says nothing, so what counts here is the measurement on an M1 below. In Gothic 1
Remake's demo, in its mine, 66 textures had it, and 22 of them were never written by a shader. Passes drew into seven
kinds of those, some 18 times a frame into the ones of the picture's size.

So a render target is made without it (`web/gpu/storage.js`). At the first write by a shader it is made again with it,
and what it holds is copied, all levels and layers, in the encoder that is open. The clear of an unordered access view
is a render pass and needs no such usage. An app that makes such a target anew all the time and always writes it would
pay for a second texture each time: once four or more targets of one size and format were made and every one of them
was written, the next have the usage at once. A texture that is no render target has it from the start, and so have
Vulkan's.

Measured on an M1, the page switched between the two ways three times at each view, the run in and around the mine on battery
(1280x720, medium settings), the one at the first camp on the charger with heavier settings:

| | frames a second, with it | without | the GPU's work, ms a frame |
|---|---|---|---|
| the mouth of the mine | 21.7, 24.7, 24.5 | 24.7, 24.2, 24.8 | 39.2, 37.8 |
| turned there | 23.0, 22.8, 23.2 | 23.3, 22.3, 23.3 | 41.3, 40.7 |
| further in | 27.8, 28.7, 28.3 | 28.5, 29.3, 28.5 | 33.2, 32.5 |
| in the tunnel | 27.5, 25.6, 25.3 | 28.5, 29.1, 25.4 | 36.4, 33.6 |
| the way back | 23.7, 23.2, 23.6 | 24.0, 24.3, 24.6 | 40.6, 38.8 |
| the first camp | 14.7, 13.8, 14.5 | 15.0, 15.0, 14.8 | 64.7, 62.1 |
| turned there | 10.8, 11.5, 11.3 | 11.8, 12.0, 11.7 | 85.0, 82.6 |

29 targets were made without it, and 14 of them again. A trial in the mine on the charger before that gave the same: 0 to 4 %
more frames, and 0.5 to 1.9 ms less work for the GPU at each of the five views. Shadow of the Tomb Raider's menu made 56 without
it and 47 of them again, and ran at 37.4 to 37.7 frames a second with it, 37.6 to 38.5 without.

`&storage=made` gives every target the usage from the start, as before. The page says at the end of a run how many
were made without it and how many again (`gpu storage:`). `tests/run.sh uploads` tests the rule on a stand-in for
WebGPU, and `d3d11viewsgfx` and `d3d12gfx` each draw into a target, write it from a shader and read it.

### A list in pieces

On Apple's GPUs a list's work is sent in pieces of 20 passes, each by a submit of its own (`web/gpu/pieces.js`), while the app
asks for occlusion counts: when it did within the last 8 frames.

On a Mac, Chrome gives a new picture of a canvas to the screen only once the work submitted last is scheduled, and the main
thread of its GPU process waits for that. Until then the page is told of no work that is done and gets no bytes it reads
back. An app that waits for a frame's occlusion counts before it draws the next frame then waits too, and the GPU has nothing
to do. In a trace of Gothic 1 Remake's demo in its mine (an M1, 1280x720, medium settings) that thread waited so for
49 % of the time, 34 ms at the longest, and about 22 of 60 answers came more than 10 ms late. With the picture drawn into a
texture in place of the canvas none did, and the game ran at 24.4 to 25.4 frames a second, not 21.5 to 21.8.

What decides is how many passes a submit has. A small page of our own draws 88 passes and reads a count back early in the
frame. In one submit, or with 44 passes a submit, the answer came 10 to 11 ms before the frame's end; with 22, 12 or 6 passes
a submit about 32 ms before it. 8 long passes in one submit were not held back either (23 ms). Drawing the picture earlier in the frame, or laying the canvas under another element of
the page, did not help the game.

Measured on an M1 on battery (1280x720, medium settings), in one run in and around the mine and one at the first camp, the page
switched between the two ways two or three times at each view, frames a second:

| | in one submit | in pieces of 20 passes | |
|---|---|---|---|
| the mouth of the mine | 21.6, 22.3 | 23.6, 24.3 | +9 % |
| turned there | 21.0, 20.8 | 22.0, 23.0 | +8 % |
| further in | 24.7, 24.1 | 28.0, 28.3 | +15 % |
| in the tunnel | 24.6, 25.8 | 27.5, 28.2 | +10 % |
| the way back | 23.2, 23.3 | 24.6, 24.8 | +6 % |
| the first camp | 21.2, 21.5, 21.5 | 21.9, 22.5, 22.2 | +4 % |
| turned there | 15.7, 16.0, 16.0 | 16.8, 16.7, 17.0 | +6 % |

With heavier settings, at 14 and 10 frames a second, the same two views of the camp gained 2 and 8 %. The GPU was mostly busy a little
longer in pieces, 1.7 ms a frame at the most.

So it costs where an app does not wait for counts. Shadow of the Tomb Raider's menu has about 108 passes a frame and asks for
none: 38.0 to 38.3 frames a second in one submit, 37.5 to 37.6 in pieces, four times each by turns. The menu of Gothic 1
Remake's demo with the heavier settings went from 97 to 95. Such an app is not cut: with this rule Shadow's menu sends no piece, and
the mine's first two views gained 8 % in one more run.

The number 20 is from a trial at one view, three rounds: 23.5 to 24.1 frames a second in one submit, 24.2 to 24.5 with 40
passes, 25.4 to 25.8 with 20, 25.5 to 25.8 with 10, and 25.8 to 26.3 with no canvas at all.

A list of up to 20 passes is one submit, as before, and so are Direct3D 9's and OpenGL's draws, which have an encoder of their
own (`web/gpu/explicit.js`). The pieces are kept until the list's part ends and are sent then one after the other, so the
bytes that the work reads are there before the first of them, as before. `&pieces=<n>` sets the number for every list, with
counts or without, and 0 turns it off. On other GPUs it is off, as nothing was measured there. The page says at the end of a
run how many it sent (`gpu pieces:`). `tests/run.sh uploads` compares the commands and their order with those of one encoder
and checks the rule, and `d3d11queriesgfx` runs its queries, timestamps among them, with each pass in a piece of its own.

**Lists joined in one submit** are the opposite, for a browser's GPU process that pays for each submit: Gothic 1 Remake on Direct3D 12 records some 70 lists a
frame, and they go in about 14 submits (`web/gpu/joined.js`). That is done after a frame of more than 16 lists, and never while lists are cut in pieces. At first
(2027-01-01) every list in a browser waited up to 2 ms for others to go with. So five pieces of a list went in one submit again, and a fence behind a
single list was told 2.2 ms later; now each goes at once, and the fence is told after 0.05 ms (in Node with a made-up device, not on a Mac).

### Constants

A Direct3D 11 game writes a draw's constants to a new place nearly every time: a buffer written while the GPU may still
read it moves to another slot of its slab ([ezengine.md](ezengine.md#what-direct3d-11s-constant-buffers-cost)). With a
pipeline layout made by WebGPU (`'auto'`) the place is a part of the bind group, so each such draw had a group of its
own: at the dock of BioShock Remastered, 1,310 draws a frame, 1.78 million groups in a run, and the garbage of as many
JavaScript objects.

WebGPU can take the place with the draw instead: a dynamic offset. `'auto'` has none, so `web/gpu/layouts.js` makes the
layout. It works out each entry from the shader's WGSL, as `'auto'` does: the constant buffers as large as the shader
declares them, at dynamic offsets; a texture's kind, filterable when the shader reads it through a sampler. Draws with
their constants in the same slabs then have one group, and the page keeps no other account of it. Read at the draw:
where the slot is, whether the shader's declared size from there fits the buffer, and whether anything differs from what
the pass has.

- **Whose pipelines.** Those with DXBC shaders, compute pipelines too: Direct3D 11's, and since Shadow of the Tomb
  Raider's second renderer Direct3D 12's. There the place comes from a table, from a root view's address, or is that of a
  draw's root constants. Vulkan's and DXIL's shaders declare structs, which this does not read. Direct3D 9 and OpenGL
  draws always had one group and an offset.
- **The limit.** A device allows a number of such buffers in one pipeline: 8 uniform and 4 storage buffers at least, 10
  and 8 on an M1. The materials of Shadow of the Tomb Raider read up to 16 constant buffers in their two shaders. Those
  over the first number are read as storage buffers: the shader is made again with `var<storage, read>` for them, the
  largest first (`storedOf`). A stage's other storage buffers count with them (`maxStorageBuffersPerShaderStage`). A
  pipeline with still more has WebGPU's layout, and a group a draw, as before. One whose pixel shader writes a buffer or
  a texture has it too.
- **Samplers.** WebGPU takes no filtering sampler with a texture of whole numbers, which Direct3D gathers from with any.
  Such a sampler is bound without its filter, and the layout says so. A gather reads the same four texels either way.
  **A known limit:** when the shader samples a texture of floats through the same sampler, that one is read without its
  filter too. Of 5,425 shaders of Shadow of the Tomb Raider, 115 use a sampler with a texture of whole numbers, and 9 of
  those (compute shaders, the light in the mist) sample floats through it as well. The way out would be a second binding
  of that sampler, made by the translator. That is not done: every page would have to translate its kept shaders again.
- **The pipelines kept from earlier runs** ([below](#pipelines)) stay good: a pipeline's key does not name its layout,
  which follows from the shaders. A shader that reads constants from storage buffers has a name of its own, so the
  pipelines with such shaders are made once more. For the others the GPU's own cache of compiled shaders is not asked for
  anything new either: a first start with the new page after one with the old waited as long for its pipelines as a
  second start with the old (40 times, 48 ms in all, against 38 times, 39 ms).
- **A buffer that is too small.** A constant buffer has 64 KiB behind it on the GPU, so what a shader declares always
  fits, unless the app binds a buffer it made for something else. WebGPU refused such a group, and the whole list of
  draws with it. Now that draw alone is left out, and the page says how many (`gpu skipped:`).
- **A group WebGPU refuses all the same** (`web/gpu/group-check.js`) makes its whole list of commands invalid. After the
  device's first error every group but those of constants is made again, each in an error scope of its own. The log then
  names a refused group's shaders and what each slot held, once, and its draws alone are left out and counted. The lists
  sent until WebGPU answers are lost, and what they did once (an upload's mipmaps, say) is not done again. No scope is
  opened before the first error: one costs about 1.3 us on the page's thread and 20 us until its answer (an M1).

The page says it at the end of a run; seven minutes of BioShock Remastered, with a save loaded: `gpu constants: 1712
pipelines with a layout of their own, at most 10 constant buffers each, 8 with WebGPU's; 1631 bind groups of constants
made for 25227020 draws` (before storage buffers were used). `tests/run.sh d3d11cbsgfx` checks it on a program of our own
(`fixtures/d3d11-many/offs.c`), `d3d11viewsgfx` the compute pipelines (`fixtures/d3d11-views/views.c`), `tests/run.sh
pipelines` the layouts without a GPU. What it gives in a game:
[bioshock.md](bioshock.md#the-frame-rate-at-the-dock).

In Shadow of the Tomb Raider (an M1, 1280x720, the same still view) the storage buffers and the compute pipelines took the
bind groups made a frame from 906 to 224. The GPU is the limit there, 99 % busy: 29.8 frames a second before, 30.3 after.

### A frame captured and drawn again

A game's frame can be measured and looked at without running the game: the host writes what the GPU ring carried
for some frames, and a replay hands the same records to a back end.

```sh
# Node (the null back end) or the page (tools/run-chrome.mjs): 3 frames after 600 presents
SW_GPU_CAPTURE=out/captures/level SW_GPU_CAPTURE_FROM=600 SW_GPU_CAPTURE_FRAMES=3 node web/run-node.mjs <app.wasm> <exe>
SW_GPU_CAPTURE=out/captures/level SW_GPU_CAPTURE_FROM=600 SW_GPU_CAPTURE_FRAMES=3 node tools/run-chrome.mjs <app.wasm> <exe>
node tools/gpu-replay.mjs out/captures/level              # the null back end, in Node
node tools/gpu-replay.mjs --chrome out/captures/level     # the page's, on SwiftShader
GPU=host node tools/gpu-replay.mjs --chrome out/captures/level   # the page's, on the machine's GPU
# the 3 frames after a session's shot named "here", where a count of presents is not the same twice (the host's clock)
SW_SESSION=<session.json> SW_GPU_CAPTURE=out/captures/here SW_GPU_CAPTURE_AT=here SW_GPU_CAPTURE_FRAMES=3 node tools/run-chrome.mjs <app.wasm> <exe>
```

For each frame the replay says the time the back end took (in the page, until the GPU is done with the frame), what
it sent to the GPU (as [above](#what-a-frame-sends)), the pipelines made and the draws. The page's replay saves the
last frame as `<capture>/shots/gpu-replay.png`, and a capture made in the page saves the frame it ends on as the shot
`gpu-capture`, so the two can be compared byte for byte. `SW_GPU_TRACE` and `SW_GPU_VERIFY` work on a replay as on
the app.

**A capture holds the app's data**: its vertices, textures and shaders, as the game made them. It is written only
under `out/` (the hosts refuse another folder), which git leaves out. It never goes into a commit, a pull request, an
issue or a web service; what may be said of one is its counts and sizes.

What is in it (`web/gpu/capture.js`):

- **The window**: each record, and before it the guest pages it reads that changed since the capture last had them
  (tables and the descriptors in them, the buffers they and the vertex, index and root views name, indirect
  arguments, copies' sources, textures with backing). The pages are put into a memory of the capture's size at the
  same addresses, once the back end has handled the records before, so it reads what the app's back end read.
- **Before the window**, only what makes and fills objects: resources, root signatures, pipeline states, explicit
  shaders, samplers and pipelines, texture and buffer writes, and the copies, resolves, mip chains, blits and clears
  of the command lists. Work is let go once what it wrote is written again whole or destroyed, unless work kept after
  it reads that. What draws and dispatches wrote before the window is not there: a target drawn once, before the
  window, and only read in it, has its last clear or nothing. Nor are the GPU's writes to a buffer the app cannot read
  (`GPU_RESOURCE_WRITE_ONLY`) other than by a copy.
- **Waits** (`GPU_R_WAIT`) are not replayed: the records come in an order that was already right. A memory wait
  (`GPU_L_MEM_WAIT`) gets the bytes it waited for.

**A replay that stops** says so: when the back end is at one record for 60 s (in the page 200), the replay ends with
an error that names the record, the ring's tail and head, and how far into the capture it is (`web/gpu/replay.js`,
checked by `tests/replay.mjs`).

**The replay's end in Node** (2026-12-19). In two CI runs `many64.exe`'s replay was ended by its time limit of 600 s
after it had said all its results. It had not stopped in the ring. Processes sampled while they hung had their main
thread in `process.exit`, which joins V8's worker threads, and a worker in a compile (Sparkplug in one, Maglev in
another) that waited for the main thread to make a garbage collection
([nodejs/node#67596](https://github.com/nodejs/node/issues/67596)). Ending without `process.exit` hangs too, less
often: Node first waits for the tasks of the same workers. Any Node program of ours could end so, so they have one way
to end now, `leave(code)` (`web/leave.mjs`): it makes that collection, then calls `process.exit`. The output and the
exit codes are the same; it takes about 10 ms. The Node host, the tools and the tests that end after real work use it;
`tools/guard.mjs`, which is copied alone into other folders, does not. The replay of `many64.exe`'s capture on an M1
that was busy with other work, 8 at a time:

| how it ends | V8's worker threads | runs | hung |
|---|---|---|---|
| `process.exit` (before) | 1 | 240 | 8 |
| `process.exitCode`, without `process.exit` | 1 | 480 | 3 |
| `leave(code)` | 1 | 1,200 | 0 |
| `leave(code)` | 4 (Node's own) | 3,000 | 0 |

With Node's four workers the old end hung about once in 500 to 1,000 runs.

Measured on `fixtures/d3d11-many` (`tests/run.sh gpureplay`, and `gpureplaygfx` in Chrome), 3 frames each:

| | `many64.exe`, after 30 frames | `pools32.exe`, after 8 frames |
|---|---|---|
| the capture | 2.5 MiB; 352 of 527 records before the window kept | 23.5 MiB |
| null back end: the window's trace | the live run's, line for line (10,713 lines), but for what was sent | 9,216 draws, nothing inconsistent |
| SwiftShader: the last frame | the live run's, byte for byte; from Node's capture too | the live run's, byte for byte |
| SwiftShader: ms a frame (median) | 64 (303 pipelines made in the first) | 86 |
| an M1's GPU (`GPU=host`): the last frame, ms a frame | the live run's there, byte for byte; 11 | 22 |
| sent a frame, the same in every back end | 188.5 KiB | 3,638 KiB (the first frame sends the pools) |

What a back end sends of a buffer it compares page by page can differ from the live run's by a few pages: the app's
thread writes the buffer while the live back end reads it.

### Which draw first writes a wrong number

Where a picture turns white, black or full of squares, one draw writes a NaN, an infinity or a number far too large, and
later ones spread it. `&floatscan=<s>[,<limit>[,<frames>[,<all>]]]` (`web/gpu/floatscan.js`; from the console
`swGpu.floatScan(<limit>, <frames>, <all>)`) counts them on the GPU after each draw and dispatch, over every texel of the
float textures it wrote, and logs the draws after which a count grew: the shaders, the texture, the first texel with
each, the largest value, and what the draw read. With `<all>` every draw, clear and copy is logged in order. A replayed
capture takes it too. A scanned frame is slow: each draw ends its pass. Off, a draw pays one comparison.

## Measured

**Narbacular Drop** (`recipes/narbacular-drop/sessions/menu-to-level.json`, 6,256 frames, 13 shots; SwiftShader):

| | Untouched tree | Changed, no option | `scale=2` |
|---|---|---|---|
| the 13 shots | | the same bytes, all 13 | 1280x960; averaged 2x2 they are the plain ones within a mean of 0.4 to 2.0 of 255 |
| records | 8,650 passes, 539,620 draws | the same | the same |
| WebGPU errors, draws left out | 0, 0 | 0, 0 | 0, 0 |
| the session, three runs | 221, 225, 226 s | 200, 208, 230 s | 489 s (one run) |
| frames a second, the menu | 26.8 to 29.0 | 26.1 to 29.4 | 13.2 |
| frames a second, the level | 12.3, 12.3, 12.9 | 13.5, 14.3, 14.9 | 6.9 |

The runs of the two trees were taken in turn. With no option the level, where the draws are, is a tenth faster; the
rest is the same within what two runs of one tree differ by (the menu: 26 to 29). At 2 the software GPU fills four
times the texels and runs at half the rate or less.

In the level's shot at 2, 15 % of the app's pixels hold four texels more than 16 levels apart: detail and edges the
640x480 frame cannot hold. `aniso=16` changes nothing in this game: its menu is the same bytes. It asks for 16
itself on the one sampler that filters linearly with levels, and samples the rest by the nearest texel when a
texture is made smaller.

**The fixture** (`fixtures/d3d9/scene.c`, 320x240; SwiftShader):

| | Plain | `scale=2` | `scale=4` | `aniso=16` | `scale=2&aniso=16` |
|---|---|---|---|---|---|
| what the app wrote and drew on whole pixels, read back (two checksums) | 30d56705, 363ec9c5 | the same | the same | the same | the same |
| pixels between two colours: a 64x64 target read back | 0 | 80 | 120 | 0 | 80 |
| pixels between two colours: the triangle's edge in the frame | 0 | 200 | 298 | 0 | 200 |
| ground pixels showing level 0 of its texture | 13,068 | 20,424 | 25,652 | 30,028 | 33,792 |
| the sky, averaged, against plain (mean of 255) | | 0.62 | 0.64 | 0 | |

## Checked by

`tests/run.sh picture` (`tests/gfx/picture.sh`; not a default step: it needs llvm-mingw and Chrome, 35 s): the
fixture strict in Node with every record consistent, then in Chrome plain, with `scale=2`, `scale=4`, `aniso=16`,
both, `present=display`, and with `SW_GPU_DRAWS=before` plain and at `scale=2` (the same shots as the new path's,
byte for byte). Each run must print `fixtures/d3d9/expected.txt` (the two checksums are those of the
pictures `scene.c` describes, computed apart; they have not been printed under Wine yet), and each row has its own
checks: the table above, the shot's size, and what the back end says it did.

The null back end (`web/gpu/null.js`) took the fixture's pass on level 1 of a texture for inconsistent: it compared
the depth buffer with level 0's size. It now compares with the level drawn into.

`tools/oracle-wine/shot-compare.py --scale K` averages a shot drawn K times as large before it compares.

The ring's reader and the present are shared with the other path (Direct3D 11 and 12, Vulkan). `tests/run.sh vulkan`
covers it: its six fixtures pass in Node and in Chrome on the changed reader, with no option set.

The speed gate (rule 9: `rt/d3d12_cmd.h` gained a constant). `tests/run.sh cost` passes. `tests/run.sh perf` was run
on a 4-core VM that was not quiet: the same base code moved 13 % from one run to the next. Narbacular Drop's level
window failed once (+4.0 % of CPU time, +0.5 % of wall time) and passed once (+2.6 %). The fixtures failed once on
`bench float` (33 ms against 32, a clock of 1 ms) and passed once. The ring's two readers were then alternated on one
image, eight sessions each: the least time is the same (1.90 ms a frame in the level before, 1.88 after; 7,532 ms of
CPU for the session both). On GitHub's runner (the pull request's `proofs` run) the gate passed: Narbacular Drop's
level 1.386 ms a frame before, 1.375 after (-0.8 %), its tutorial +1.4 % (limit 10), Tag's gun window -0.7 %.

## Not done

- **A real GPU.** No frame rate here is a person's. The render scale's cost on hardware, and the area filter's, are
  to be measured on one (`GPU=host`); until then `present=display` is asked for, not given.
- **OpenGL with a scale.** Its targets carry the flag, and `tests/run.sh opengl` reads the right pixels back at
  `scale=2`, as `tests/run.sh opengl64` does with GLSL in a 64-bit program (a line is a texel wide there, so half
  a pixel); no game has been looked at with it.
- **Tag with a scale.** It needs its installer. It reads targets back and draws into float targets; those paths are
  checked by the fixture only.
- **Direct3D 11, Direct3D 12, Vulkan**: no render scale (above). Their forced anisotropy is written and not run.
- **The fixture under Wine.** Its expected lines were computed, not recorded from the oracle.
- **A default for an app.** The options are the player's. A recipe or a listing cannot ask for them yet; that would
  be a key in the spec.
- **Anything that guesses.** No temporal filter, no sharpening, no upscaler: each trades the app's pixels for
  invented ones. More samples and an exact filter do not.

## Pipelines

(2026-12-19.) A Direct3D 11 or 12 game makes its pipeline states as it meets them, and WebGPU makes a pipeline from
each, once for each topology, vertex stride and set of targets it is drawn with: Metal compiles its shaders then.
BioShock Remastered ships 18,460 shaders (`docs/bioshock.md`). Counted in Node (`SW_TRACE=1`): its start and menu
make 9 pipeline states, a new game and its loading screen 15, the intro film none, the first 32 s of its first level
583 (326 of them in the first 10 s; 204 shaders translated at run time), 90 s on the surface after that 14. Where the
583 came, a run in Chrome on an M1 showed 41 frames in 11.3 s. A burst of some 300 new states in 10 s is the case.
This part is `web/gpu/backend.js` and
`web/gpu/pipelines.js` (Direct3D 11 and 12, Vulkan); Direct3D 9's and OpenGL's explicit records are
[below](#direct3d-9-and-opengl).

### What a pipeline costs

On an Apple M1 (Metal), Chrome 159, a pipeline made from each of 300 of the game's pixel shaders (a vertex shader made
for each to feed it, blending, a depth target), with shaders no cache had compiled before:

| | each |
|---|---|
| `createRenderPipelineAsync`, one at a time | 103 ms (median 138, the longest 272) |
| `createRenderPipeline` (synchronous), one at a time | 111 ms |
| 8 asked at once | 29 ms (a batch of 8 waits 200 ms, median) |
| 30 asked at once | 18.8 ms (a batch waits 597 ms) |
| all 300 at once | 20.5 to 26.9 ms |
| the same 300 in a second run, the same browser profile | 0.5 ms (median 0.4) |
| the same 300, a new browser profile | 2.3 to 3.2 ms |

Two caches are behind the last two rows. Chrome keeps each pipeline Dawn compiled in the profile
(`Default/DawnWebGPUCache`: 6.0 MB for 60 of these, about 100 KB each; it is the browser's, not the page's, and we
cannot fill or empty it). macOS keeps Metal's compiled shaders for each app (`$(getconf
DARWIN_USER_CACHE_DIR)/com.google.Chrome.helper/com.apple.metal`) across profiles. So a second run of a game in the
same browser costs about 0.5 ms a pipeline whatever we do; the first run is what this part is about. A measurement of
a first run needs shaders compiled nowhere before: `fixtures/d3d11-pipes` takes `--seed` for that.

### Where the time goes: the pixel shader's first pipeline

The same page, 200 of the game's pixel shaders no cache had compiled, each with a vertex shader made to feed it, 8
pipelines asked for at once (three runs of different shaders):

| | each |
|---|---|
| a shader module (WGSL parsed and checked: `getCompilationInfo` awaited), 600 of them at once | 0.4 to 0.5 ms |
| the first pipeline of each pixel shader | 28 to 36 ms |
| another of each: no blending, a strip, other strides, another depth test | 3.9 to 4.2 ms |
| another of each, another vertex shader | 1.8 ms |
| the same, the vertex shader with a constant buffer, the targets 16-bit floats, the pixel shader's bindings moved up | 5.4 ms |

So the time is the pixel shader's first compilation, once, in whatever pipeline it first comes: not the module, and
not the pipeline's state. Making modules earlier gains about nothing. A pipeline made of each pixel shader as soon
as the app makes the shader (BioShock Remastered makes its shaders on its loading screen, long before its draws)
leaves each later pipeline of it 2 to 5 ms: foresight, below.

What carries over from a guess to the pipeline a draw asks for, with the game's own pairs of shaders, states and
vertex buffers (50 to 60 pixel shaders and the 25 or 26 vertex shaders of their most used pipelines, no cache had
compiled them, one pipeline at a time, the machine busy, which makes all of them slower than above):

| compiled before | the first real pipeline of a pixel shader | with a vertex shader not met before |
|---|---|---|
| nothing (3 runs) | 257 to 307 ms | 291 to 328 ms |
| each pixel shader, plain targets or the game's (7 runs) | 50 to 87 ms | 85 to 143 ms |
| the same, and each vertex shader with guessed vertex buffers, or its own with another stride (8 runs) | 45 to 71 ms | 77 to 116 ms |
| the same, and each vertex shader with the vertex buffers it is drawn with, no pixel stage or a plain one (2 runs) | 30 to 33 ms | 31 to 38 ms |
| each pixel shader with its own vertex shader, another target (1 run) | 14 ms | 13 ms |

So the targets' format does not matter, and the vertex buffers do, down to the stride: Metal compiles the fetching
of vertices into the vertex shader. In the game's record every slot's vertices are as far apart as its elements end
(180 of 180); which input layout a vertex shader will be drawn with is not known before its draws (below).

### What the back end did

A draw whose pipeline was not made waited for it: the ring stopped there, and the next new pipeline was asked for
only then. A frame meeting 30 new pipelines waited for 30 compilations one after another. Each new shader cost two
fetches (`.wgsl`, `.json`); each shader's WGSL was kept for the run, its module made when its pipeline state came (a
Direct3D 11 pixel shader's twice: as it is, and with its bindings moved up); every pipeline state's record had its two
containers copied, the vertex shader's kept; nothing was ever let go.

### What it does now

- **The rest of the list is asked for with the first.** When a draw meets a pipeline that is not made, the back end
  reads the rest of the list (the frame, for Direct3D 11) with a copy of the state a pipeline depends on (pipeline
  state, topology, vertex buffers' strides, index format, targets, depth bias, the views bound) and asks for every pipeline its draws
  will need that is not made or being made, all at once. Then it waits for the draw's. The draws after it find theirs
  made or nearly. The picture is the same: every draw is drawn, in its order. A draw whose shaders are not translated
  yet has its pipeline asked for when they are, if the list still runs.
- **The dispatches of the list too** (2026-12-26). A compute pipeline was made when its dispatch came, one after
  another. Now the same look ahead asks for those of the rest of the list, with the views bound at the compute bind
  point (a storage texture's format is a part of the pipeline). A dispatch works its own pipeline out from its own state
  when it comes, so a wrong look ahead costs a pipeline, not a result. A dispatch always waits, whatever `&pipelines=`
  says: later work reads what it writes. 12 new compute shaders in one list, each pipeline held back 400 ms by the test:
  the frame waits for about one of them, not for 12 (`tests/run.sh stops`).
- **Compute pipelines are in the record** (2026-12-28), as the draws' are, and the warm-up makes them too. Before,
  nothing made one before its list came. The same 12, each held back 400 ms, with a record of an earlier run: a dispatch waits
  1 to 2 ms, about 600 without (`tests/run.sh stops`, part `ahead`). A record from before has none: it is good as it is, and
  the page's own gets them at the next run. In Gothic 1 Remake 129 of 1,647 recorded pipelines are compute ones; on a first
  visit the frames longer than a quarter of a second went from 13 and 15 to 1 and 2 ([gothic.md](gothic.md#the-speed)).
- **A pair's translation can be shipped** (2026-12-28): a vertex shader joined to a geometry shader. Before, the warm-up
  looked for it in the page's own store alone, so on a first visit its pipelines were made at their draws
  (`tests/run.sh d3d11geometrygfx`, start 3).
- **The views bound are read ahead too** (2026-12-25). A pipeline depends on them where a shader reads a typed buffer
  (its format), where a pixel shader writes a texture or has more textures than a stage takes, and in a SPIR-V shader
  with texel buffers. Before, a draw of the last three was left to its own time, and one of the first had a pipeline
  made for a format it did not have. Where a typed buffer's view begins was a part of the pipeline too
  ([spec](spec/shaders.md#typed-buffers)). Gothic 1 Remake's walk through its first camp, 55 s after a save is loaded, on
  an M1 with a new browser profile and shaders the system had compiled before, one run each:

  | | before | now |
  |---|---|---|
  | pipelines made | 1,522 | 838 |
  | of them never drawn with | 541 | 0 |
  | waits | 839 | 358 |
  | waited in all | 29.8 s | 9.5 s |
  | frames a second, turning round / walking | 4.4 / 7.5 | 8.0 / 11.3 |

- **Holding only the draws that need a missing pipeline was not done.** The draws after one share its pass, its
  targets and its blending order; drawing them first changes the picture, and keeping them back until the pipeline
  comes is waiting with more code. A frame's time and skipping are the options below.
- **`&pipelines=`** (the page's query; `PAGE=pipelines=skip` with `tools/run-chrome.mjs`): `wait`, the default;
  `skip`: a draw whose pipeline is not made is not drawn (the pipeline is made meanwhile, and drawn with when it is
  there); `<ms>`: a frame waits for pipelines only until that many milliseconds after the last frame was shown (its
  own work counts), then skips. Skipping changes the picture: what a skipped draw would have drawn is missing from
  that frame, and from what later passes read of it (a shadow map, a G-buffer). It is off by default for that. What
  is drawn once and kept (a texture the app renders into a single time) stays without it, and no counter says so
  later. A draw skipped inside an occlusion query counts as one sample seen: left at 0, the query told the app that
  the thing was hidden, and the app itself left it out of the frames after (the fixture's image part: 25 of 30
  queries saw nothing, now none). BioShock Remastered makes 14,000 to 42,000 such queries in its level's first half
  minute.
- **A recipe's default**: `[shaders] pipeline_wait = <ms>` ([spec](spec/recipe.md#shaders)) goes into the image's
  config (`run.pipeline_wait`), and the page takes it as `&pipelines=<ms>` unless the query says another. An app
  that must keep its frames short says so in its recipe. An app that only counts its own time a frame need not: a
  recipe can hold its clock instead (`[quirks] longest_frame`), and then waiting costs it nothing but the wait.
  BioShock Remastered's recipe does that, and waits ([bioshock.md](bioshock.md#pipelines-waiting-or-leaving-draws-out)).
- **Foresight.** Direct3D 11's front end tells the page of each vertex and pixel shader as the app makes it
  (`GPU_R_SHADER_MADE`, [host.md](spec/host.md#rings)), with its bytes. The page compiles each new pixel shader once,
  in the background, on a pipeline it guesses: a vertex shader made to give exactly what it takes, and the targets,
  depth and primitive most drawn with in the records (a plain target of the output's kind where none fits). In the
  order the shaders were made, two at a time, none while draws have four or more pipelines being made; no draw waits
  for one. A shader made again, one already drawn with, or one a record has a pipeline of (the warm-up makes that
  one) is passed over: also one that neither the page's store nor the image had a translation of when the warm-up asked. Its
  recorded pipelines are made once the app has made their shaders (2026-12-29; below, the shaders kept). Metal keeps
  what it compiled of the shader, so the first pipeline a draw then asks for costs less (what carries over, and the
  game, below). `&foresight=0` turns it off.
- **No guess for a vertex shader.** It was tried, with a plain buffer for its inputs and with the first input layout
  the app made for its signature. The first gained nothing in the game's runs; the second was right for 10 of the
  39 vertex shaders a run guessed for and then drew with. The game's vertex shaders all take the same 13 inputs, and
  which buffers they come from depends on the mesh: it makes 18 of its 23 input layouts as its first draws come.
- **The counters**, in both back ends' stats: `stats.pipes` in the page (`made`, `asked` at a draw, `scouted` ahead
  of their draws, `compute`, `failed`, `waits`, `waited` ms, `longest`, `skipped`, shader `modules`,
  `modulesAgain`, `modulesCollected`, `collections`, `translated`
  here, `stored`, and the warm-up's), and `stats.frameGaps` (the longest time between two presents, how many over 50
  and 250 ms). The page says them in a line when the app ends:
  ```
  gpu pipelines: 400 made (20 at a draw, 380 ahead of their draws, 0 compute), 142 waits of 75607 ms in all (the
  longest 6673 ms), 0 draws skipped (wait), 104 shader modules (0 once more, 0 let go and freed, 104 shaders translated here, 0 from the page's store);
  warm-up: 0 of 0 recorded made (0 then used by a draw), 0 drawn with before; foresight: <n> of 100 pixel shaders
  compiled ahead (<n> then drawn with), <n> passed over; frames: the longest gap 6755 ms, ...
  ```
  (the fixture on SwiftShader, on a machine busy with other builds.) Node's null back end counts the different
  pipelines the lists' draws need, as the page keys them, and the shaders it was told of (`pisco: gpu pipelines
  (null back end): 400 different pipelines drawn with; 4 vertex and 100 pixel shaders made before their pipelines`).
- **The record and the warm-up.** The page records every pipeline drawn with (its key: the WebGPU descriptor with
  each module named by its shader's digest; [the format](spec/shaders.md#the-pipelines-record)) and how many frames
  used it. It keeps the record in its own storage, OPFS (`pisco-pipelines/<app>.txt.gz`, gzipped: 16,384 pipelines
  are about 10 MB of text and 150 KB stored), every 30 s while new pipelines come, every 5 s while they come fast (16
  or more since it was last kept: a run that ends without closing its page keeps them), and when the page is closed;
  it is sent nowhere. When the next run's first pipeline state comes, the page makes the record's pipelines in the
  background, six at a time, the first frame not waiting: a draw that meets one finds it made. It makes those the app
  met first first (`first`, the lowest frame number of the runs), so that a menu's do not come after a later place's
  that were drawn in more frames; past 8,192 pipelines the least used are left out. In the 4,241 pipelines of Shadow of
  the Tomb Raider's record, the 290 to 297 that its logos and menu draw with are all among the first 344 in this order;
  by use, 48 came after place 1,000, the last at 4,106. The warm-up is shorter too, as neighbours share shaders: about
  2,940 modules made instead of 3,650, 29 s instead of 35 to 36 (an M1 that had compiled them before, three runs each
  with no compile beside). Its draws waited as little in either order there. With shaders compiled nowhere before
  (`fixtures/d3d11-pipes`, `--seed`, 1,200 pipelines, three runs each), draws waited 81 to 175 ms in all, by use 244 to
  375 ms. Only the shaders the record names are fetched and only their modules made; for the first five it cannot have,
  the log says why (`gpu: warm-up: no shader <digest>:` no such file, or the request failed, with its message). So it
  does for a shipped record that breaks off: the warm-up then goes on with the page's own. `&warmup=0`: neither read
  nor kept (a run as the first). A recipe can ship a record as `[shaders] pipelines` ([spec](spec/recipe.md#shaders));
  `PIPELINES=<file> node tools/run-chrome.mjs ...` writes one out at the end of a run.
- **A record of a longer play** (2026-12-26). `swSavePipelines()` in the page's console gives the page's record as a
  download, `pipelines.txt`: digests and pipeline state, nothing of the shaders' text. `node tools/pipelines-record.mjs
  <record>... --shaders <folder> > pipelines.txt` makes one of several and refuses a text that is no record. It names the
  shaders of the record the folder has no translation of: the warm-up of a first visit passes over their pipelines. A
  page's record holds its earlier visits too, so two records of one page count the same frames twice. That changes only
  the order by use.
- **A DXBC shader is translated from its bytes at once** (2026-12-26). The pipeline state carries them. Before, the page
  first asked the server for the shader's two files, and the frame waited for the answer, also when it was that there are
  none. Now it looks in its own store, then translates (in Node 0.55 ms at the median for ezEngine's 183 shaders, the
  longest 97). The image's files are for a shader this page cannot translate (DXIL, SPIR-V, one its translator refuses),
  for the warm-up, which has a digest and no bytes, and for the case below. So an image's file of an older translator is
  drawn with only where the warm-up took it first. `fixtures/d3d11-pipes`, its 104 shaders nowhere beside it: 208
  requests before, none now.
- **The shaders the page translates are kept**, in the Cache API (`pisco-shaders-<the translator's digest>`, at most
  32,768, the browser may drop them), so a later run does not translate them again, and the warm-up can make their
  pipelines. After a change of the translator the store begins empty, and the record is still there: in that one run,
  where the image has no translations either, the warm-up cannot make most of the record at the start. It makes those
  pipelines later (`LateShaders`, 2026-12-29): when the app makes a vertex or a pixel shader the record names, the page
  translates it, and makes each recorded pipeline whose shaders are then all there, eight shaders at a time. The same holds
  for the first run of an image that has a record of pipelines and no translations of its shaders. Before, foresight
  guessed a pipeline for those pixel shaders. `fixtures/d3d11-pipes` on SwiftShader, the store emptied, one run each: 4 of
  400 pipelines made at a draw instead of 18, 62 waits instead of 86, 3.1 s of waiting instead of 3.3. Metro Exodus, which
  makes its shaders about 80 s before its first level: 43 frames a second in the level's first minute instead of 20 to 24
  ([metro-exodus.md](metro-exodus.md)).
- **When the store is emptied during a run** (the browser is short of space, or the player clears it), a translation that
  is needed again comes from the image's files, if their JSON says the same of the shader: then the WGSL has the
  same bindings. If it says another thing, or there is no file, the log says `its translation is gone`, and what needs a
  new module of that shader is not drawn until the page is loaded again.
- **Memory.** A shader's module is made when a pipeline first needs it, not when its pipeline state comes; a pixel
  shader whose root signature gives the stages parameters of their own always takes its bindings moved up (one
  module, whatever vertex shader it is drawn with, where it had two). Its WGSL is let go once its module is made and
  fetched again if another form of it is needed (one translated here is kept unless the store has it). A pipeline
  state's containers are read where the record has them; a shader's bytes are copied only the first time its digest
  is met, and the vertex shader's are not kept.
- **Modules are let go.** Chrome's GPU process holds much more for a module than for a pipeline (below), and a
  pipeline does not need its modules once it is made. So the page lets a module go when no pipeline is being made of
  it, but for the 128 used last (`KeptModules`, `web/gpu/pipelines.js`); every pipeline stays. Another pipeline of
  that shader makes the module again, its WGSL had again from the page's store or the image's files (above). A pipeline
  that is there already needs neither. The modules of compute shaders, and those of the explicit front end (Vulkan, Direct3D
  9), stay as before.
- **The collector.** WebGPU has no `destroy()` for a module: the memory comes back when JavaScript's garbage is
  collected. With a small heap that happens within seconds, with a large one it may take minutes. So when 256 modules
  let go are still there, the page asks for a collection, once until it is answered:
  `performance.measureUserAgentSpecificMemory()`, a standard function (it needs the page's cross-origin isolation).
  Chrome answers it after the next collection it does by itself, or does one when none comes. Where the function is
  missing, the page waits for the browser's own.

### A long frame, named

(2026-12-26.) `&hitches=<ms>` (off by default; with `tools/run-chrome.mjs`: `PAGE=hitches=100`) writes a line to the
console for each frame that took at least so long, about half a second after it, with what it waited for. From
`tests/run.sh stops`, where the test makes a file late:

```
gpu: a frame of 2692 ms (number 3, at 4.6 s): the app 2672 ms, pipelines 16 ms, the page 2 ms, shaders 2 ms; in it 4 pipelines
asked for, 15 shaders translated; files: thread 0 2672 ms (read late.bin at 2.0 MiB, 4 KiB)
```

A frame is the time from one present to the next. The ring has one reader, which presents too, so its waits never
overlap, and the parts before the first `;` add up to the frame:

| part | the reader waited for |
|---|---|
| `the app` | the app: the ring was empty |
| `pipelines` | a draw's pipeline |
| `shaders` | a draw's or a dispatch's shader: its files, the store, or its translation |
| `compute` | a dispatch's pipeline |
| `answers` | what the GPU gives back: counts, bytes copied for the app, a texture the app reads back, a fence |
| `the page` | nothing: its own work. In brackets the part of it in the calls that send to the GPU (`textures`, `buffers`, `submits`) and in `translations` |

- **`in it`**: what was asked for or done in the frame (pipelines, compute pipelines, shaders translated or read from the
  store, bytes of textures sent). They include the warm-up's and foresight's, which nobody waited for.
- **`meanwhile shader files`**: how long a request for a shader's file was under way.
- **`files`**: the app's threads that were in a call for a file, the longest first, each with its longest call. Calls
  under 1 ms are not told. These two overlap the frame and each other, and are not added to it. A thread that waits for a
  file need not be the one that held the frame up: only `the app` beside it says that the app was late.
- **`swStops()`** gives the last 1,000 such frames as objects.

What it does not tell:

- A wait the log does not wrap counts as the page's: the first submit of a timestamp query, a capture, the debug options.
- Work the page does while the ring is empty (a translation for foresight, a collection of garbage) counts as the app's, as
  the reader wakes late.
- Why the app was late, when no file is named: its own work, a lock, or a sleep.

Without the option nothing is timed or wrapped, in the page or in its workers. The lines name the app's own files.
`web/gpu/stops.js`; checked by `tests/run.sh stops`.

### Direct3D 9 and OpenGL

(2026-12-22.) Their pipelines come as records of their own (`GPU_R_SHADER`, `GPU_R_PIPELINE`), each just before the
first draw that needs it. The back end stopped the ring at each: for the shader's messages, then for the pipeline, so a
frame with 30 new ones waited for 30 compilations one after another. Now (`web/gpu/explicit.js`):

- **A record does not stop the ring.** A shader's messages are logged when they come. A pipeline is put in line and
  made in the background, six at a time.
- **A draw waits for its own pipeline only**, by the same policy as Direct3D 11's and 12's (`&pipelines=`). While it
  does, the records the app has written after it are looked through (`Ring.ahead`), every 4 ms as the app goes on
  writing: the shaders and pipelines they bring are made at once, and those their draws need are asked for together.
- **The record** ([its form](spec/shaders.md#direct3d-9s-record)). The app says what a pipeline is only at the draw, but
  the state of most of them is all the runtime needs to write their shaders. An image can ship the list of a run's
  (`[shaders] pipelines`): the runtime makes them at the first pass, while the app loads.
- **A colour that blending does not change is not written.** 0 x the source + 1 x the target is how a game of its time
  draws into the stencil buffer alone (San Andreas's shadow volumes, a third of its triangles). Such a pipeline has a
  write mask of 0 and no blending; the picture is the same bytes.
- **A pixel shader takes only the inputs it reads** (the fixed function's: the second colour, the coordinates and the
  fog factor are left out where they are not). The picture is the same bytes.

San Andreas, from its start to the street, meets 119 to 152 of them, 118 between its opening scenes and the first
street. With the record of four runs (393 pipelines of 133 shader stages: the street, weathers, night, cars, aircraft
and weapons), its menu on SwiftShader had 334 made in the background, with one wait of 190 ms at the first frame. On
an Apple M5 Pro, eight minutes of play made 491; 90 draws waited, 1.08 s together and 95 ms at most. (Both runs'
counts said none was asked for by a draw: a pipeline whose record came just before its draw was counted as asked for
ahead. It is counted as asked for by its draw now, when it is not made by then.) The same without the record was not measured; for Direct3D 11's, on an M1, see above and
below. `SW_GPU_DRAWS=before` brings the old way back, to compare.

### Measured

`fixtures/d3d11-pipes` (`tests/run.sh d3d11pipes d3d11pipesgfx`): 3,000 pipelines of WebGPU (1,500 pipeline states,
750 pixel shaders), new ones in every frame, on the M1 (Metal, Chrome 159), each run with shaders no cache had
compiled (`--seed`). Its shaders are cheaper to compile than the game's: about 4 ms a pipeline one at a time, 2.2 ms
asked together (about 100 ms and 19 ms for the game's, above).

30 new pipelines a frame, the app not held to 60 Hz (`SW_CLOCK`), 110 frames:

| | the run | a frame, median | the longest |
|---|---|---|---|
| before | 14.3 to 18.2 s | 139 to 187 ms | 167 to 245 ms |
| asked together (`wait`) | 6.6 to 7.4 s | 66 to 74 ms | 76 to 146 ms |
| the same, a second run in the same profile (the record warmed up, the shaders from the store) | 0.6 to 1.4 s | 6 to 13 ms | 15 to 28 ms |

6 new pipelines a frame, presents held to 60 Hz (`--vsync`, no virtual clock), 510 frames (8.5 s at 60 Hz), the
shaders in files beside the app as an image's are:

| | the run | a frame, median | the longest | draws skipped |
|---|---|---|---|---|
| before | 15.8 s | 32 ms | 56 ms | 0 |
| asked together (`wait`) | 9.7 s | 19.4 ms | 37 ms | 0 |
| `wait`, with a record shipped (its 3,000 pipelines, made from the start) | 8.8 s | 16.8 ms | 36 ms | 0 |
| `pipelines=skip` | 8.5 s | 16.3 ms | 38 ms | 8,643 |

The same, the shaders translated by the page (none beside the app), two runs each, alternated:

| | the run | a frame, median | the longest | draws skipped |
|---|---|---|---|---|
| `wait` | 11.2 to 11.5 s | 22.1 to 22.2 ms | 38 to 47 ms | 0 |
| `pipelines=20` (a frame waits until 20 ms after the last) | 10.7 to 10.9 s | 21.1 to 21.4 ms | 32 to 33 ms | 2,328 to 2,544 |
| `pipelines=skip` | 8.5 s | 15.9 ms | 33 ms | 5,720 to 5,805 |

With `pipelines=20` no wait was longer than 23 ms; a frame took up to 13 ms more than its 20 for its own draws.

With the record the ring waited 1.1 s in all, against 8.5 s without. Memory, 3,000 pipelines (the app not held):
the GPU process's largest RSS 1,081 MiB before, 724 MiB after (759 shader modules made, where there were 1,509). The
page's own process: 913 and 949 MiB, most of it the app's memory.

**Modules let go.** The same fixture, 3,000 pipelines of 754 modules, on the M1's GPU, the GPU process's footprint
(macOS's `footprint`) once all were made:

| | the GPU process |
|---|---|
| every module kept (before) | 673 to 678 MB, also after a collection |
| let go, a page with 25 MB of JavaScript | about 280 MB, within 13 s, by the collector's own run |
| let go, a page with 250 MB of JavaScript kept alive | 655 to 673 MB for the 75 s watched; 275 MB after a forced collection |
| the same, the page asking for a collection (as it is now) | 286 MB after 19 s, 268 MB after 94 s |

Large `ArrayBuffer`s that are never written were tried to bring the collector: dropped at once, 8 of 256 MB did
nothing; kept, 512 MB did nothing and 2 GB did, but V8 then counts them as heap until its next collection, which
comes later for it. The measuring function answered after 60 s where nothing else collected; the main thread stood
still for 94 ms once in one run and for no longer than 8 ms in the other (250 MB of JavaScript; mains power, load 2 to 5).

With `--apart` (1,200 pipelines, a shader's next one 300 pipelines later) 900 modules were made again. Five runs of
each, by turns, on mains power, load 3 to 6, macOS's cache having the shaders: the ring waited 569 to 592 ms in all,
where it waited 496 to 527 ms with every module kept. The longest wait (14 to 25 ms) and the longest gap between
frames (88 to 112 ms) were the same.

In a game (Rise of the Tomb Raider, 4,637 pipelines warmed up, with a test script in the page and not this code): the
GPU process's footprint in the menu was 6,285 MB, and 1,328 MB once the 2,594 modules were let go and a collection
was forced, every pipeline kept. The collector did not run by itself there in two minutes. So a module was about 2
MB and a pipeline about 57 KB. This code has not run in that game.

The machine was shared with other work while these ran; runs of the same build varied by up to a quarter, so the
ranges are of three to six runs where there are ranges.

#### BioShock Remastered

Its first level on the M1 (Metal, Chrome 159, the real clock): the 31 s after the plane's film, where the game meets
most of its pipelines. Frames over 67 ms count because the game itself loses time on them.

With Metal's cache warm from runs before, the page's own storage empty (a first run in a new profile) or kept (a
second one):

| | frames over 67 ms | time past 67 ms | the longest | draws skipped |
|---|---|---|---|---|
| `wait`, first run (2 runs) | 5, 6 | 254, 659 ms | 289 ms (the first) | 0 |
| `wait`, second run | 2 | 74 ms | 107 ms | 0 |
| `pipelines=40`, first run (2 runs) | 1, 1 | 5, 4 ms | | 406, 645 |
| `pipelines=40`, second run | 0 | 0 | | 69 |

That is not a first run on another machine: macOS keeps Metal's compiled shaders for each app, whatever the
profile, and the folder is the person's own Chrome's too, so a test must not empty it. For a cold run every shader
module the page made was given a branch no run takes, with a constant of that run's own: no cache had compiled it.

| every shader compiled nowhere before | frames over 67 ms | time past 67 ms | the longest | waited by its end | draws skipped |
|---|---|---|---|---|---|
| `wait`, `foresight=0` (3 runs) | 31 to 32 | 10.6 to 13.7 s | 2.3 to 2.8 s | 13.5 to 17.0 s | 0 |
| `wait`, foresight (1 run) | 21 | 5.8 s | 1.8 s | 8.5 s | 0 |
| `wait`, the shaders' translations and a record of 389 pipelines shipped (1 run) | 1 | 155 ms | 222 ms | 1.2 s | 0 |
| `pipelines=40`, `foresight=0` (2 runs) | 3 to 4 | 26 to 39 ms | 83 ms | 6.3 to 6.9 s | 2,155 to 2,350 |
| `pipelines=40`, foresight (1 run) | 2 | 10 ms | 72 ms | 4.3 s | 1,522 |
| `pipelines=40`, translations and record shipped (1 run) | 0 | 0 | 54 ms | 0.45 s | 1,209 |

The loading screen kept 24 to 25 frames a second with foresight and without. The game makes its shaders in about 3 s
when that screen starts; a foresight that did vertex shaders too compiled the 550 different ones in about 29 s, before
the film. A shipped record is by far the better first run: the warm-up makes the very pipelines the draws ask for,
where foresight makes their pixel shaders. The other work on the machine in those runs was not noted.

The same again, with and without foresight in turn, on a machine busy with other builds (the load average of its 8
processors as the level opened). These foresights compiled vertex shaders too, for the input layouts known then:

| `wait`, every shader compiled nowhere before | waited in the 31 s | the longest wait | the longest frame | load |
|---|---|---|---|---|
| foresight | 14.7 s | 0.89 s | 5.1 s | 94 |
| `foresight=0` | 21.3 s | 0.91 s | 7.5 s | 67 |
| foresight | 20.4 s | 1.03 s | 4.9 s | 84 |
| foresight | 16.7 s | 1.11 s | 3.9 s | 101 |
| `foresight=0` | 25.1 s | 1.11 s | 6.5 s | 117 |
| foresight as it is now, pixel shaders only, without a run beside it | 11.6 s | 0.50 s | 2.7 s | 58 to 87 |

So about a third less waiting in two pairs, and no shorter longest wait. The seconds themselves say more of the load
than of the game.

### Not done

- **A record shipped with BioShock Remastered.** It is the best first run measured above. A record names the shaders
  of the states one player met; how much of the game one covers was not measured.
- **A guess with the vertex shader the draws use.** A pixel shader compiled with its own vertex shader left its first
  real pipeline 14 ms, against 30 with a made-up one. Direct3D 11 does not say which two belong together before a
  draw binds them.
- **A quiet machine.** Foresight as it is now against `foresight=0`, in pairs, with nothing else running; and whether
  three or four shaders at a time, or the level's own targets in the guess, do better than two.
- **One fetch a shader** for the image's translations: they stay two files. One file would change every image's
  `shaders` layer and the spec of the translation; the browser's HTTP cache serves the second run.
- **Pipeline states by digest.** A Direct3D 11 pipeline state record still carries its two containers
  ([host.md](spec/host.md#rings)); the back end no longer copies or keeps them. Naming them by digest needs a
  change to the host interface and to the captures of `SW_GPU_CAPTURE`; not done.
- **Letting go more.** Pipelines are never dropped; at about 57 KB each in a game, thousands of them are some hundred
  MB. How many modules to keep (128) and when to ask for a collection (256) are guesses: a game's own run would tell
  how often a module is made again. The explicit front end's modules stay.
- **The warm-up on a real game.** It runs six at a time whatever the device; on SwiftShader it competes with the
  app's own pipelines (a second run of the fixture there waited about as long as the first).
