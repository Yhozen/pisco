# Grand Theft Auto: San Andreas (2026-12-22)

A 32-bit Windows game of 2004 on Direct3D 9 (Rockstar North's PC version, on Criterion's RenderWare). This page is its
census, what it asked of the Windows x86 runtime that no app had asked before, and how far it plays. The game's files,
lifted code, logs, pictures and videos stay outside the repository: this page holds names, counts, sizes and hashes only.

Where it stands: its code builds from the folder Steam installed, and it runs in Node and in Chrome. **It draws its
menu, plays its opening scenes, and gives the player the game**: on foot, on the bicycle and in a stolen car, in the
streets of Jefferson and Idlewood with their traffic, people, gangs, trains and police, with its radio and effects.
From the start to the street it runs in strict mode with nothing left unanswered, the same frames at each checkpoint of
two runs (some Direct3D calls more or fewer while it loads: not looked into). It was driven by scripted keys, on
Chrome's software GPU: it has not been played by hand on a real one, and not compared with Wine's pictures yet.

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

## Play it

```sh
target/release/pisco build recipes/gta-san-andreas --source "<...>/steamapps/common/Grand Theft Auto San Andreas"
node tools/serve.mjs 8000 web out/images/gta-san-andreas   # then http://127.0.0.1:8000/browser/index.html?image=/files/0/
```

In a desktop browser with WebGPU. Click the page to give it the mouse. The keys are the game's: W A S D or the arrows,
Return gets on and off, Shift jumps, Space sprints and pulls the handbrake, Esc pauses. The cheats typed in play work.

## Running it

```sh
SW_STRICT=1 SW_CLOCK=40000 target/release/pisco run out/images/gta-san-andreas --session recipes/gta-san-andreas/sessions/start.json
```

`SW_CLOCK=40000` and not 16667: the game's own frame limiter lets a frame through every 40 ms, and on a clock that
moves less a frame it reads the clock thousands of times.

| Measured on 4 cores, with no GPU | |
|---|---|
| Node, null GPU, start to `street-later` | 3,160 frames in 14 s |
| Node, null GPU, `alley` to `street` | 455 frames in 3.3 s: 7.3 ms a frame, 8.5 ms of CPU over all threads |
| Node, the host's clock, the same place | 25.6 frames a second: the game's own limiter |
| headless Chrome on SwiftShader, the same place | 3.4 frames a second, the CPU in SwiftShader |

At 3 frames a second a key pressed and let go within one frame is lost; cheats then have to be typed slowly.

## Not there

- **The two films** (`movies\Logo.mpg`, `GTAtitles.mpg`) are not shown: the game opens neither file nor asks COM for
  a player, and goes to its menu. Why is not known, nor whether it shows them under Wine.
- **The gamma ramp** is not applied (6 % from a straight line at most).
- **EAX** is refused: no reverb.
- **The raster's place** (`GetRasterStatus`) is always in the vertical blank, so that nobody waits for it. A game that
  waits for the blank to end would wait for ever.
- **Loading a saved game** was not tried. The settings and the statistics page the game writes are kept.
- **A comparison with Wine**: the session's pictures and Direct3D calls against the oracle's.
