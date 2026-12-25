# Thief Gold (2026-12-25)

A 32-bit Windows game of 1999 on DirectDraw 4 and Direct3D 6 (Looking Glass Studios' Dark Engine), as Steam installs
it. This page is its census, what it asked of the Windows x86 runtime that no app had asked before, and how far it
plays. The game's files, lifted code, logs, pictures and sound stay outside the repository: this page holds names,
counts, sizes and hashes only.

Where it stands: its code builds from the folder Steam installed, and it runs in Node and in Chrome. **It draws its
menu, starts a new game, and gives the player the first mission**: the training room, its door, the corridor behind
it, with sound. A game saved there is loaded again in another run, in Node and in Chrome. From the start to the game's
own menu it runs in strict mode with nothing left unanswered, and its ten checkpoints come at the same frames on the
virtual clock, in Node and in Chrome. The number of Direct3D calls is the same too in 11 of 12 runs in Node, three at a
time; a run now and then has some tens fewer, of three million.

All of that is driven by scripted keys, on a machine without a GPU. Nobody has played it by hand yet, nor on a real
GPU, and no mission after the first was tried.

## The files

Steam's depot 211601: 140 files, 1,080,659,360 bytes. The program is there twice, 2,240,000 bytes each. `THIEF.EXE`
imports `ddfix.dll`, a fan's patch that writes over the program's code in memory when it starts. `THIEF_no_ddfix.EXE`
is the same program importing `ddraw.dll`: that is the one lifted, sha256
`4bd440f1c7c6810187cc8f13216f03218460055a545fbfc06810581f9b74b2b0`.

| | |
|---|---|
| Lifted | 18 images (the program, 16 script modules `*.OSM`, `DARKDLGS.DLL`), 64,305 functions, 2,269,335 distinct instructions, of which the program's 585,907 |
| Imports | 1,961, of which 351 are not implemented, most of them MFC's, for the dialogs |
| `app.wasm` | 47.1 MB |
| `pisco build` | 1,092 s on 4 cores with an empty cache, other runs beside it; the image has the same digest as one built from the cache |
| Libraries | `ddraw`, `dinput8`, `dsound` |

## What it asked for

- **DirectDraw 4 and Direct3D 6**, new in `base/windows-x86`, on the runtime's Direct3D 9
  ([spec/platforms/windows.md](spec/platforms/windows.md#directdraw-and-direct3d-6)). The menus are 640x480 in 16 bits,
  written straight on the front surface; the game is 800x600.
- **Free video memory that falls.** It makes a texture and asks what is left, to learn a texture's size. A constant
  answer made it free its textures and try again for ever.
- **A `Clear` of a part.** It clears the depth of 113x35 pixels each frame, for the gem that shows how lit the player is.
- **Code that writes over itself.** Its software texture mappers write 274 fields inside their own instructions, never
  an instruction itself. 273 are strides, addresses and shifts, and are followed
  ([spec/platforms/windows.md](spec/platforms/windows.md#code-that-writes-over-itself)). One is not: the target of a
  short jump, at 0x53f3ae, in a loop that tests depth in software. The session never runs that loop; what else may was
  not looked into.
- **`FindFirstFile` of the program's own folder.** Without an answer it opened none of its resource files.
- **One processor.** The lock of its heap reads who has it and then writes itself in. Two threads on two processors do
  that at the same time now and then, and the lock is held for ever: about half of the runs that recorded sound
  stopped. On Windows people give the game one processor for it. Its recipe says `[quirks] one_processor = true`
  ([spec/recipe.md](spec/recipe.md#quirks)); with it none of twenty runs in Node stopped, sixteen
  of them with sound.
- **winmm's `mmio*`** on a sound in memory.

## Play it

```sh
target/release/pisco build recipes/thief-gold --input game="<...>/steamapps/common/Thief Gold"
node tools/serve.mjs 8000 web out/images/thief-gold   # then http://127.0.0.1:8000/browser/index.html?image=/files/0/
```

In a desktop browser with WebGPU. Click the page to give it the mouse. The keys are the game's (`DARK.BND`): W forward,
A and D turn, Z and C step aside, Q and E lean, Esc the menu.

## Running it

```sh
SW_STRICT=1 SW_CLOCK=16667 target/release/pisco run out/images/thief-gold --session recipes/thief-gold/sessions/start.json
```

The session is 30 steps, 2,010 frames: New Game, Start Training, the first room, its door, the corridor, the game's
menu. No step of `tests/run.sh` runs it: it needs the game. What the runtime gained for the game is checked without
it: `tests/run.sh ddraw oneprocessor win32api`.

| Checkpoint | menu | new-game | briefing | start | room | walked | door | turned | corridor | game-menu |
|---|---|---|---|---|---|---|---|---|---|---|
| Frame | 241 | 376 | 535 | 862 | 1,102 | 1,192 | 1,672 | 1,762 | 1,912 | 2,010 |

| Measured on 4 cores, with no GPU | |
|---|---|
| Node, null GPU, the whole session | 7.6 and 7.9 s |
| the same, `room` to `corridor`, a frame | 3.9 and 4.2 ms on average |
| Node, the host's clock, the same place | 60 frames a second, the display's |
| headless Chrome on SwiftShader, the same place | 23 to 27 frames a second; its menus 108 to 134 on the virtual clock |

In the level each frame has about 230 draws and one read back of the picture from the GPU: the game locks the back
surface to draw on it. What that wait costs on a real GPU was not measured. The session makes 9 pipelines.

## Against Wine

The same session under Wine 11.22, on the host's clock. The room is there from the same place, the door opens, the
corridor and the menus are the same, by eye. By numbers, where the camera has not moved, the average difference of a
pixel's channel, of 255:

| Picture | Difference | |
|---|---|---|
| `new-game`, `briefing` | 0.14, 0.07 | at most 1 |
| `room` | 3.4 | 1.9 with ours cut to 16 bits, as Wine draws; the average offset is then 0.1 |

The reddish speckles on the wooden panels and the black torches are in Wine's pictures too. Once the player walks the
two are a little apart, since Wine's frames are not ours.

The sound: Wine's and ours have the same levels in the menu (-23 dB), the briefing (-16 dB) and the loud passage before
the door (-11 dB). The whole recordings are 0.5 dB apart where both sound. Second by second they do not line up well
(correlation 0.34).

## Not there

- **The films** (`MOVIES`, Indeo 5 through DirectShow) are not shown. Nor does this Wine show them.
- **The gamma ramp**, which the game's brightness setting uses, is kept and not applied.
- **`THIEF.EXE`** with ddfix, and the editor (`DROMED.EXE`), were not tried.
- **The missions after the first**, and a long play, were not tried.
