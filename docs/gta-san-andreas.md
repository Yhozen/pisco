# Grand Theft Auto: San Andreas (2026-12-24)

A 32-bit Windows game of 2004 on Direct3D 9 (Rockstar North's PC version, on Criterion's RenderWare). This page is its
census, what it asked of the Windows x86 runtime that no app had asked before, and how far it plays. The game's files,
lifted code, logs, pictures and videos stay outside the repository: this page holds names, counts, sizes and hashes only.

Where it stands: its code builds from the folder Steam installed, and it runs in Node and in Chrome. **It draws its
menu, plays its opening scenes, and gives the player the game**: on foot, on the bicycle and in a stolen car, in the
streets of Jefferson and Idlewood with their traffic, people, gangs, trains and police, with its radio and effects.
From the start to the street it runs in strict mode with nothing left unanswered. Its menu and its first scene come at
the same frame in every run (301 and 974); the three checkpoints after the game has loaded came within 7 frames of
each other in four runs (the alley at 2,247 to 2,251, the street at 2,695 to 2,702 and 3,145 to 3,152), with some
Direct3D calls more or fewer: the game reads its archives on a thread of its own, and what differs was not looked into. Those runs
are driven by scripted keys.
It was also played by hand, in Chrome on an Apple M5 Pro's GPU, for eight minutes: at the 26 frames a second its own
limiter allows, with nothing seen to be wrong. With the limiter off it is held to the display's 60
([below](#the-frame-rate)). Its pictures have not been compared with Wine's yet.

## The files

Steam's build 459558: 416 files, 4.6 GB. `gta-sa.exe` is a PE32 of 5,971,456 bytes, sha256
`15e3cfedba9a841df67d8194e7249afb493b0e10d6138fb8ebab2c136e543efb`. It imports no `steam_api.dll`.

| | |
|---|---|
| Lifted | 5 images, 39,382 functions, 1,606,955 distinct instructions; 2,652 not lifted (0.17 %), nearly all 3DNow!, which it takes only on a processor that says it has it |
| Imports | 497, of which the exe's 290; 15 of those were not implemented |
| `app.wasm` | 33 MB; about 13 minutes on 4 cores the first time |
| Libraries | `d3d9`, `dinput8`, `dsound`; it looks for Windows Media and QuickTime (for a player's own music) and goes on without them |

## What it asked for

- **Files.** The current folder is one: names, `C:name` and `GetFullPathName` are relative to it, and the game changes
  it for each file it opens. Its archives are read by a thread of its own at an `OVERLAPPED`'s offset.
- **Full screen.** The window is made the size of the display mode when a device is made or reset full screen. The game
  gives up when its window stays at another size.
- **Direct3D 9's fixed function.** Texture stages after the first; the operations of three arguments
  (`D3DTOP_MULTIPLYADD`, `D3DTOP_LERP`); a vertex shader with the fixed stages after it; DXT textures and the 16-bit
  and luminance formats; `StretchRect`; the stencil test; flat shading.
- **Table fog.** `D3DRS_FOGTABLEMODE` fogs each pixel by its own depth, whatever the vertex stage gave: by *w*, or by
  *z* when the projection leaves *w* alone. It was drawn as vertex fog, so people, whose vertex shader writes another
  value there, were flat shapes of the fog's colour.
- **DirectSound's 3D buffers**: distance, cones, panning and Doppler, with deferred settings.
- **32-bit forms** no app had: `pushfw`, `popfw`, and a segment register read.
- **The wait for the display.** It makes its device with no wait (`D3DPRESENT_INTERVAL_IMMEDIATE`) and resets it at
  once with `D3DPRESENT_INTERVAL_ONE`: its menu and its loading screens draw as fast as `Present` lets them.

## Play it

```sh
target/release/pisco build recipes/gta-san-andreas --source "<...>/steamapps/common/Grand Theft Auto San Andreas"
node tools/serve.mjs 8000 web out/images/gta-san-andreas   # then http://127.0.0.1:8000/browser/index.html?image=/files/0/
```

In a desktop browser with WebGPU. Click the page to give it the mouse. The keys are the game's: W A S D or the arrows,
Return gets on and off, Shift jumps, Space sprints and pulls the handbrake, Esc pauses. The cheats typed in play work.

The game holds itself to 25 frames a second. Options, Display Setup, Advanced, Frame Limiter turns that off: it then
runs at the display's 60, and the game keeps the setting. On a slow GPU, or none, add `&aniso=1` to the address, and
set Visual FX Quality lower on the same page.

## Running it

```sh
SW_STRICT=1 SW_CLOCK=40000 target/release/pisco run out/images/gta-san-andreas --session recipes/gta-san-andreas/sessions/start.json
```

`SW_CLOCK=40000` and not 16667: the game's own frame limiter lets a frame through every 40 ms, and on a clock that
moves less a frame it reads the clock thousands of times.

What that run checks, and what it does not. The session is keys and waits ([spec/sessions.md](spec/sessions.md)):
Return twice at the menu, Return in each of the first scenes, then forward. A wait ends when the session's clock has
passed it, and a checkpoint is logged then, with its frame, whatever the game shows. After the last step the runtime
ends the run with status 0. So a run whose menu was not up after 12 s, or whose new game stopped at a black picture,
logs the same five checkpoints and `session done: 21 steps`. The run fails in three ways. With `SW_STRICT=1` it stops
at a call the runtime does not answer. It stops at a trap. And in Node its status after the last step is 119, not 0,
when the null GPU back end found a Direct3D 9 record that WebGPU would refuse (a pipeline whose vertex layout is not
its shader's, a draw without its pipeline's bindings): the first ten are logged, each a line `pisco: gpu: ...`, and
the line `pisco: gpu (null back end): ...` at the end of the run ends `0 of the records were inconsistent` when there
were none. That check is of the records the game sent, not of its picture: none of the three looks at the picture.
Whether the game got to the street is read by a person, from the frame of each checkpoint against the numbers above
(301 and 974, then 2,247 to 2,251, 2,695 to 2,702 and 3,145 to 3,152) and from the pictures in Chrome. Nothing
records those frames in the recipe (Tag's and Narbacular Drop's sessions have a `traces/` file that a step compares)
and no step of `tests/run.sh` runs the session: the game's level is "builds" ([status.md](status.md#levels)). The
waits are for this clock. Without `SW_CLOCK` they are the host's time, and the keys may come before the menu does.

| Measured on 4 cores, with no GPU | |
|---|---|
| Node, null GPU, start to `street-later` | 3,148 frames in 13.8 s |
| Node, null GPU, `alley` to `street-later`, a frame | 7.7 ms (median), 9 to 12 ms (99 %), at most 14 |
| the same, the frame limiter off and the clock at 60 Hz | 6.5 ms (median), 10.5 ms (99 %), at most 14: none of 2,400 frames over 16.7 |
| Node, the host's clock, the same place | 24 to 26 frames a second, the game's own limiter. Off: 60, the display's ([below](#the-frame-rate)) |
| headless Chrome on SwiftShader, the same place | 3.4 to 4.0 frames a second, 4.9 with `aniso=1`: the CPU in SwiftShader |

At 3 frames a second a key pressed and let go within one frame is lost; cheats then have to be typed slowly.

### Where a frame goes

What the game's code takes leaves room for 60 frames a second on this machine; its long frames are the scenes it loads
on its way to the street (6 or 7 over 40 ms, the longest 86). The rest is the drawing. 20 frames of the street captured
(`SW_GPU_CAPTURE`) and drawn again on SwiftShader (`tools/gpu-replay.mjs --chrome`), about 300 ms each on two cores'
worth of CPU, with parts left out in turn:

| | ms a frame |
|---|---|
| 1,002 draws of three vertices into one pixel: Pisco's part and Chrome's | 27 to 33 |
| their 222,000 vertices | 53 |
| filling their pixels with one colour | 38 |
| the pixel shaders | 185, of which the texture reads 100 |

- **Its pipelines** are made while it loads: `pipelines.txt`, 393 of them
  ([rendering.md](rendering.md#direct3d-9-and-opengl)). A run to the street then had 2 left to make at a draw.
- **Its shadow volumes**, a third of its triangles, change no colour, and are drawn without writing any.
- **Its anisotropic filtering**, 16 times in 860 of the draws, is the one costly thing without a GPU: `aniso=1`.
- **Two frames less of delay** where the GPU is far behind, a present waiting more than 100 ms for it
  (`rt/gpu_ring.c`): at the same frame rate there. It was 20 ms: in a model of the app, the page and the GPU that cost
  frame rate where the app and the page together take longer than the GPU, with no way back.

### The frame rate

Three things hold the game's frames, and until 2026-12-24 only the first did:

- **Its frame limiter**, on as the game comes: 25 frames a second in play and in its scenes, not in its menu nor in
  its loading screens. It waits by asking for messages and reading the clock in a loop, 170,000 reads a frame on
  this machine: one core is busy the whole time.
- **The display.** The game asks Direct3D 9 to wait for it (`D3DPRESENT_INTERVAL_ONE`) while the limiter is on: its
  menu and its loading screens have no other limit. `Present` did not wait.
- **Nothing**, with the limiter off: the game resets its device with no wait when play begins, and runs as fast as
  the machine lets it. Its recipe says `[quirks] vsync = "forced"`: a present waits for a 60 Hz display whatever the
  game asked ([spec/platforms/windows.md](spec/platforms/windows.md#a-present-and-the-display)).

In Node with the null GPU, on the host's clock and four cores, one run each (`tools/perf/frames.mjs`; the CPU is that
of all the process's threads):

| | no wait (`SW_PACE=off`) | now |
|---|---|---|
| the menu, 8 s, two runs | 8,887 and 9,294 frames a second, 139 % of a core | 60.0 and 60.0, 6 and 7 % |
| the street, limiter on, 2 × 20 s | 26.2 and 26.2, 108 and 106 % | 26.2 and 26.2, 111 and 108 % |
| the street, limiter off, 2 × 20 s | 95.3 and 99.6, 114 and 113 % | 60.0 and 60.0, 73 and 67 % |

With the limiter on the wait hardly comes into play: 3 presents of those 40 s waited, 5 ms together. (Two earlier
runs, with other work on the machine, had 20 s at 24.3 and at 21.3.)

What the wait costs is in the loading screens. The game draws one frame for each piece it loads, about 300 of them,
and they are held to the display too, as the game asks: the screen before the menu takes about 5 s where it took 1,
and so does the one before a new game's first scene. `pace=off` in the page's address (`SW_PACE=off`) takes every
wait away.

### On a real GPU

One session by hand, from the menu through a new game into the streets: Chrome 159 on an Apple M5 Pro, 8 minutes, the
game's settings as they come (its limiter on), its archives in the browser before it began.

| | |
|---|---|
| in the game | 26 frames a second, the limiter's |
| in its menu, which has no limit | 6,000 to 7,200 frames a second |
| frames more than 50 ms after the one before | 36 of 52,383; the longest 199 ms |
| pipelines | 491 made. (The count then said all were asked for ahead of their draw: it counted one whose record came just before its draw as ahead.) |
| draws that waited for theirs all the same | 90, for 1.08 s together; the longest 95 ms |
| WebGPU errors | none |

That was before a present waited for the display: the menu is now held to 60 frames a second. What the game does
there with the limiter off, then or now, was not measured. The menu's frames found an endless loop in the page: they
send 2 GiB through the ring in seconds, and the look ahead (`web/gpu/ring.js`) then began from a place long gone. A new
game stopped at a black picture. `tests/run.sh pipelines` has the case.

## Not there

- **The two films** (`movies\Logo.mpg`, `GTAtitles.mpg`) are not shown: the game opens neither file nor asks COM for
  a player, and goes to its menu. Why is not known, nor whether it shows them under Wine.
- **The gamma ramp** is not applied (6 % from a straight line at most).
- **EAX** is refused: no reverb.
- **The raster's place** (`GetRasterStatus`) is always in the vertical blank, so that nobody waits for it. A game that
  waits for the blank to end would wait for ever.
- **Loading a saved game** was not tried. The settings and the statistics page the game writes are kept.
- **A comparison with Wine**: the session's pictures and Direct3D calls against the oracle's.
