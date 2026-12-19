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
| `aniso=<2..16>` | anisotropic filtering of that degree where the app filters a texture linearly | the app's own |
| `present=display` | the canvas has the screen's pixels; the frame is drawn into them by area | with `scale` |
| `present=frame` | the canvas has the frame's size; the page stretches it (as before) | without `scale` |

With no option nothing changes: the same records, the same frames, the same canvas.

With `tools/run-chrome.mjs` they go in `PAGE`: `PAGE='scale=2&aniso=16' node tools/run-chrome.mjs <image>`. At the
end of a run the page says what was done, when an option is not the default:

```
gpu picture: scale 2 (5 targets drawn larger, 1 writes and 3 read-backs in the app's pixels, 1 depth textures added),
anisotropy 16, the frame 640x480 into 539x404 by area (2x2 samples a pixel, as light)
```

## The passes of a frame

The apps this is for (Direct3D 9: `rt/windows-x86/d3d9_gpu.c`; OpenGL 1.1: `rt/windows-x86/opengl32.c`) send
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
- **Who sets the flag**: Direct3D 9 and OpenGL, whose shaders (ours, from the fixed function or from shader model 2)
  reach a target only by normalised coordinates. Direct3D 11, Direct3D 12 and Vulkan do not: their shaders read
  targets by pixel (`Load`, `SV_Position`, `texelFetch`), and a target of another size would be read wrong.

Limits:

- A line or a point is one texel wide, so it is thinner at a larger scale, and dimmer once averaged.
- A write to a depth buffer drawn larger, and a read of one, are left out and counted (`skipped`). No app here does
  either.
- A scale is lowered where the target would pass the device's largest texture (`maxTextureDimension2D`).
- It costs what it draws: `scale`² the texels to fill and to keep.

## Anisotropy

`aniso=<n>` gives a sampler `maxAnisotropy` n where the app filters linearly both when a texture is magnified and
when it is made smaller. WebGPU wants the filter between levels linear too, so it is made linear there; the levels
the sampler may read stay the app's. A sampler that takes the nearest texel either way is left alone: a font, a
lookup table, a game that wants its pixels square. A sampler that already asks for more keeps what it asks.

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
- Its bind group is found by the ids of its bindings in a 64-entry table on the pipeline's layout. The textures are
  checked when a group is made, and again after any resource is destroyed.
- The uniform block is copied word by word, with no view made for it.
- The pipeline, a vertex buffer at its offset and the index buffer are set only when they differ from what the pass
  has. The dynamic offset goes in a `Uint32Array`, not a new array.
- A record that finishes at once costs no promise (`ring.js`: it awaited every record). The writer is woken when the
  ring is empty, when an eighth of it was read, and before a record that takes its time: not once a record.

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
line ends with the GPU buffers the page makes for buffers, now and at most: Direct3D 11's constant buffers share slabs
of 4 MiB, one GPU buffer each ([ezengine.md](ezengine.md#what-direct3d-11s-constant-buffers-cost)).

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
- **OpenGL with a scale.** Its targets carry the flag; MOHAA's demo was not on the machine, so it has not been run.
- **Tag with a scale.** It needs its installer. It reads targets back and draws into float targets; those paths are
  checked by the fixture only.
- **Direct3D 11, Direct3D 12, Vulkan**: no render scale (above). Their forced anisotropy is written and not run.
- **The fixture under Wine.** Its expected lines were computed, not recorded from the oracle.
- **A default for an app.** The options are the player's. A recipe or a listing cannot ask for them yet; that would
  be a key in the spec.
- **Anything that guesses.** No temporal filter, no sharpening, no upscaler: each trades the app's pixels for
  invented ones. More samples and an exact filter do not.
