# Super Meat Boy (2026-12-25)

A 32-bit Windows game of 2010 (Team Meat's PC version, on an engine of its own) on Direct3D 9. This page is its census,
what it asked of the Windows x86 runtime that no app had asked before, and how far it plays. The game's files, lifted
code, logs and pictures stay outside the repository: this page holds names, counts, sizes and hashes only.

Where it stands: its code builds from the folder Steam installed, and it runs in Node and in Chrome. A session of
scripted keys goes from the start through its scenes, the title, the menus and the level select, plays level 1-1 to its
end, and goes on to 1-2, in strict mode with nothing left unanswered. The game writes its save, and reads it back when it is
started again. On a graphics card it draws its 60 frames a second. **No person has played
it yet, and nothing is compared with Wine or Windows.**

## The files

Steam's app 40800: 43 files, 496 MB. `SuperMeatBoy.exe` is a PE32 of 3,333,632 bytes, sha256
`e5c6ccf86ae3424d130727567f53df2863f63d8f0736011c9a3ac96b722d6699`; its window says v1.2.5. The recipe pins the 26 files the game reads, by their tree digest. It
names them one by one because the game keeps its log, its settings and its saves in the same folder (`UserData`): a copy
that was played is taken too. One whose `buttonmap.cfg` was changed is not. The set-up files are left out.

It also needs two DLLs of Microsoft's that are not in the folder: the game's own set-up files stop at D3DX 42 and its exe
imports `d3dx9_43.dll`, which loads `D3DCompiler_43.dll`. Both come from two cabinets of Microsoft's DirectX
redistributable of June 2010, which the recipe pins. They are lifted with the game.

| | |
|---|---|
| Lifted | the exe, `steam_api.dll`, `d3dx9_43.dll`, `D3DCompiler_43.dll` |
| Imports | 446, of which 43 are not implemented (none was called in the runs below) |
| `app.wasm` | 36 MB; about 14 minutes on 4 cores the first time |
| Libraries | `d3d9`, `dinput8`, `xaudio2` |
| Steam | `steam_api.dll` runs as it is and finds no Steam, as on a PC where Steam is not running; the game goes on without achievements or leaderboards |

## What it asked for

- **Direct3D 9's shader model 3.** D3DX compiles its shaders at the start, for the newest model the device says it has.
  The two stages meet by the semantics they declare; vPos, vFace, `texldl` and 224 pixel constants
  ([windows.md](spec/platforms/windows.md#direct3d-9)).
- **A sampler with no texture** reads black. Its draws were left out before.
- **A depth buffer smaller than the target**, in its first frames: drawn without depth, and a clear asked then is done when
  the buffer is next used.
- **XAudio2 2.7**, a COM class (`rt/windows-x86/xaudio2_7.c`): 2.9 is another interface. Effects and music are Microsoft's
  ADPCM.
- **Its music's buffers cut its blocks.** Blocks of 140 bytes come in buffers of 102,400: a block that a buffer's end cuts
  goes on in the next. Read as whole blocks from each buffer's start, the music was noise, at the right loudness: a
  check of loudness passed it, its spectrum did not. Of 200 blocks looked at, 200 had a valid header where the carried
  stream puts them and 2 where the buffer's start does.
- **The display's modes.** It draws at the largest mode `EnumDisplaySettings` lists. That was 1600x1200 whatever the
  recipe's `display` said: now the modes that fit the display, and its own size.
- **DirectInput's list of devices** (mouse and keyboard), `xinput9_1_0.dll`, thread-pool waits and timer queues, event
  tracing, SSPI (for the curl inside it), a window station.

A fault of ours that was not the game's: on a virtual clock, 3 runs of 27 stopped answering. When the frame thread waits
and another thread computes for a second, the clock goes to the earliest time a thread waits for. With all the others
waiting for ever, that was 24 days away. A wait of an hour or more no longer counts
([sessions.md](spec/sessions.md#time); a pull request of its own, #607). 30 runs of 30 ended
with its first version; what was merged was not run so many times.

A second one stopped it in Chrome only, just after the title: 3 runs of 3 of one session, where an earlier one had got to
level 1-2. The game starts some 45 loaders at once. The page keeps 32 workers ready and refused 6 of the game's
starts, which Windows does not do. The game does not ask again, so its music waited for ever for a loader that was not
there. Now a start waits for the next worker ([memory.md](memory.md)).

## Play it

Microsoft's `directx_Jun2010_redist.exe` has to be unpacked into a folder first (it is a self-extracting cabinet).

```sh
target/release/pisco build recipes/super-meat-boy --input game="<...>/steamapps/common/Super Meat Boy" --input directx=<the unpacked folder>
node tools/serve.mjs 8000 web out/images/super-meat-boy   # then http://127.0.0.1:8000/browser/index.html?image=/files/0/
```

In a desktop browser with WebGPU. The keys are the game's: the arrows move, Space jumps and chooses, Shift runs, Esc goes
back. A gamepad reaches it through XInput: tried with a scripted stand-in, not with a real one.

## Running it

```sh
SW_STRICT=1 SW_CLOCK=16667 target/release/pisco run out/images/super-meat-boy --session recipes/super-meat-boy/sessions/level1.json
```

The session is keys and waits. The game loads on threads of its own while its frames go by, so how many frames the
loading takes depends on the machine: 1,000 to over 2,000 were seen. The first wait (120 s of its time) is long for
that. What says it got there is the log, which has the game's own debug lines (`Loading SMB Level: 1-1`, then `1-2`),
and the save, `UserData/savegame.dat`, which it writes when a level is finished. (Its threads write those lines
through one buffer, so now and then one line overwrites another: in 1 run of 3 the first of the two was lost. The level
was played and saved all the same: the save is the surer sign.) No step of `tests/run.sh` runs it: the game's level is "builds"
([status.md](status.md#levels)).

| Measured on 4 cores, with no GPU | |
|---|---|
| Node, null GPU, the whole session, strict | 13,284 frames, 2,113,942 draws in 35,443 passes (the draws of the loading screens differ from run to run), 21 shaders, 24 pipelines, 0 records inconsistent |
| Node, null GPU, the host's clock, 15 s in level 1-1 | 900 frames, 60.0 a second; one core busy |
| Node's memory | 2.5 GB at most |
| Windows' Chrome on an RTX 5080 Laptop, 1280x720, strict, the real clock (2026-12-31) | 59.9 frames a second over 33 s of level 1-1, its replay and the start of 1-2, no WebGPU error, no draw left out; the title 1 to 2 minutes after the page was opened |
| headless Chrome on SwiftShader | 3 to 16 frames a second; from the start to the end of level 1-1 with a stand-in gamepad for the menus and the walking and keys for the jumps, its save written, and read back at the next start; 1,443,429 draws, none skipped, no WebGPU error |

Its 24 pipelines are made while it loads: `pipelines.txt`.

The run on the graphics card was made by keys sent from outside the page (`tools/steer.mjs`), menus included, each picture
looked at: 1-1 played to its goal, 1-2 begun and its walls climbed. After 1-1 the page was loaded anew: the chapter then said
2 % where it had said 0 %, and the level list had the level's time.

## Not there

- **A comparison with Wine**, of its pictures, its Direct3D calls and its sound.
- **XAudio2's effects and filters.** The game was not seen to ask for one.
- **Steam's achievements, leaderboards and level portal's downloads.**
- **What Windows does** with a depth buffer smaller than the target, and with an ADPCM block cut by the end of a buffer: both
  are read from what this game does, not measured there.
- **The levels after 1-2**, its replays and its level editor were not tried.
