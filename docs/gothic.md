# Gothic 1 Remake: Nyras Prologue (2026-12-25)

A 64-bit Windows game of 2025 on Unreal Engine 5.4.3, by Alkimia Interactive for THQ Nordic: the demo of the remake of
Gothic, GOG's build 1.1. It is the first Unreal Engine 5 game PISCO runs. This page says what the game is made of, what
it asked of PISCO, what was measured, and what is not known.

It plays: the first conversation, the first quest, walking about, saving, and going on from the save. A person played it
on into the mine (2026-12-27). The machine is an M1 with 16 GB; every speed here is from headless Chrome on its own
graphics card. The game's files, shaders and disassembly stay outside the repository: this page holds names, counts and
sizes only.

What held up the work, and what the next port should do sooner: [what-slows-a-port.md](what-slows-a-port.md).

## The files

Installed, it is 7,566 files, 11,024,649,389 bytes; 7,661,212,320 of them are one archive, `G1R-Windows.ucas`. Every file
had the MD5 that GOG's installer gives for it, but two, which are empty. (This page said 2,390 files before 2026-12-29:
that copy lacked the German, Polish and Russian voices and the installer's other set-ups.) The programs:

| File | Size | What | Choice |
|---|---|---|---|
| `G1R-Win64-Shipping.exe` | 164,169,728 | the game and the engine: 64-bit, not packed or wrapped | lifted |
| `msvcp140.dll`, `vcruntime140.dll` and six more | | Microsoft's C++ runtime, from the installer's own redistributable | lifted |
| `fmod.dll`, `fmodstudio.dll` | 1,854,464, 1,521,664 | FMOD, the sound | lifted, loaded on demand |
| `libogg_64.dll`, `libvorbis_64.dll`, `libvorbisfile_64.dll` | 49,152, 1,714,176, 37,888 | Ogg Vorbis | lifted, loaded on demand |
| `OpenColorIO_2_3.dll` | 4,274,688 | colour tables | lifted |
| `steam_api64.dll` | 9,455,616 | the publisher's own wrapper of Steam's API | lifted, run as shipped |
| `THQGDSCore_x64_Release.dll` | 525,312 | the publisher's online service | lifted, run as shipped |
| `Galaxy64.dll` | 14,158,336 | GOG Galaxy's SDK | the library `galaxy`: nobody is signed in |
| `D3D12Core.dll` and others | | Direct3D 12's own runtime, layers for Vulkan, tools | not there for the game |

Bink, which plays the three opening films, is inside the exe. The game is run unmodified. What it is told of the store is
what a PC without its client is told; the wrapper then says by itself that the game may start.

## The recipe

[recipes/gothic-nyras-prologue](../recipes/gothic-nyras-prologue/recipe.toml) holds the choices above, and:

- `-dx11`: Direct3D 11 with shader model 5, which a browser can draw. Direct3D 12 is the recipe's other start: `&start=dx12`, or "Play with Direct3D 12" in PISCO Play ([below](#direct3d-12)).
- `processors = 8` ([below](#the-crash-that-came-rarely)).
- wasm64, the C in 160 files, and `-enable-gvn-memdep=false`: with it a file of 30 MB compiles in 46 seconds, without it
  not in 420.

- `[code] load` by whole paths: the engine keeps FMOD, Ogg Vorbis, Steamworks and its plugins' DLLs in folders of their
  own, none beside the exe.

`pisco build` makes the image in 20 minutes on an M1 with 4 jobs, 15 of them for the C (2026-12-28): 9.1 GB of files, most
of it one data file of 7.66 GB, and a module of 510 MB. An image holds a second copy of the app's files, so the build took
13.6 GB of the disk at most, 2.7 GB of it the cache. The installed folder it was made from lacked the voices of the other
languages.

Since 2027-01-02 the recipe reads GOG's offline installer itself: an `.exe` and three `.bin` files, 9.2 GB (1.1, build 81994), whose digests it holds. Before, it took the
installed folder; what GOG Galaxy installs has no `__redist`, and so not Microsoft's C++ runtime. `pisco build recipes/gothic-nyras-prologue --input installer=<the .exe>` took about 14 minutes, in two runs, on a
Core Ultra 9 290HX Plus with 14 jobs: 90 seconds to unpack 7,564 files, 2 minutes to lift and 9 for the C; 11.5 GB of image, about 13.7 GB of cache while it ran. The library `opengl32` is named since
then: the exe imports it, for a renderer of the engine's that is not used, and since 64-bit programs have that library (2026-12-30) the build was refused without it.

That image was opened with `pisco open` in Chrome 161 on the RTX 5080 Laptop (2027-01-02, asked for 1920x1080; the recipe's is 1280x720), a first visit in an empty profile with each
Direct3D: the menu, a new game, its two pages of text and the first talk in the camp, with no WebGPU error and no draw left out. Filmed for 40 s in the talk, one run each: on the first visit 22.5 pictures a second with
Direct3D 12 and 14.9 with 11, whose film begins while the camp's shaders are still made; on a later visit 33.8 with 11, in a quieter moment of the same talk. Direct3D 11 first showed a yellow
screen there, which was the page's fault and not the recipe's ([changelog](../changelog/2027-01-02-5-long-plays-keep-their-constants.md)).

Before that the recipe held the digest of the two folders `Engine` and `G1R` and the set-up of the runtime, 7,404 files and 10,906,052,985 bytes (2026-12-29). Built from that whole folder, the image is 11.4 GB, its module is the same to the byte as the day before, and the
build took 14.2 GB of the disk with its cache. It opens, and "Continue" loads a save up to the game's "Press any key"; the
Mac was in use, and the run was ended there for want of memory.

The first image was opened with `pisco open` in headless Chrome on the M1's graphics card. On a first visit the menu comes, and
a new game reaches the first camp. The game then runs at the settings it picks by itself, the highest at 1920x1080, and the
tab and the GPU process held 15.9 GB together when the run was ended, on a Mac with 16 GB. With medium settings at 1280x720,
kept from an earlier run, "Continue" loads a save at the mouth of the mine: 23.9 frames a second standing, 19.0 while
walking, no error of WebGPU's, 14.9 GB for the two. "Save Game" keeps a new save. The runs below are of modules built
by hand with the same choices.

## The lift

| | |
|---|---|
| functions | 418,352 in 12 images, 29,911,494 instructions |
| imports | 2,839, of which 772 are between the images |
| jump tables | 3,157 recovered; 1,723 `jmp reg` left as indirect calls |
| instructions not lifted | 46,399 (0.16 %) |
| AVX and later, lifted as traps | 19,535: the virtual CPU does not report AVX |
| places whose order other threads rely on | 155,246, from the images' own list |
| the module | 510 MB of wasm, one module |

Six times Shadow of the Tomb Raider's. The lift takes 63 seconds and 5.9 GB of memory, the compile 21 minutes with four
jobs.

## What it asked of PISCO

Each is a change of its own in the [changelog](../changelog/README.md), and none is for this game only:

- a lifted file declares only what it names, and switches with holes are read (2026-12-24-30 and -32);
- a switch that picks a global had a table of zeros: the menu could not be seen (-64);
- the Windows functions Unreal Engine 5 calls (-40), and a program three folders below its game's root (-63);
- pictures: draws that choose the target's layer (-42), arrays of constants (-49), textures over 8,192 (-48), elements of
  one and two bytes (-47), copies between formats, which made the textures sharp (-52), draws without a target (-53),
  geometry shaders that make triangles (-54), integers of either kind (2026-12-25-02);
- memory: small regions side by side (2026-12-24-50), one copy of a model (-51). The module's memory went from 6,200 to
  4,080 MiB;
- the time of the graphics card, which the game's own benchmark asks for (-55);
- the processors a program counts (2026-12-25-54), and masks of what is above zero (2026-12-25-55): the two faults
  below;
- the order between threads that the images' own lists ask for (2026-12-25-01).

## What runs

The three opening films with their sound, the menu with its music, a new game, the two pages of text, and the first camp.
Diego comes up to the player and talks, with the camera's cuts, moving faces, subtitles and answers to choose from (the
number keys choose, the right mouse button skips a line, and Space takes the first answer). His last answer brings the
first quest, "A Place to Sleep"; he walks away and the player goes where they like. The quest log, picking a thing up, the
pause menu and "Save Game" work; the save (480 KB) is kept by the browser, and in a new page "Continue" goes on from it.
The menu is there about 35 seconds after the page is opened.

Further on (2026-12-28, headless Chrome on the M1, the keys and the mouse sent by a script, one run of 37 minutes with no
error of WebGPU's): the way on from the mouth of the mine, the conversations with Ratford and with Drax, the quest
"Scavenger Hunt", a sword picked up, worn and used, and the first fight, three scavengers killed beside Drax. That ends
the hunt and brings the quest "Finding Jorik". A fight lost shows "Game Over", and a save loads from there.

## The crash that came rarely

About one or two world runs in ten ended with a memory fault or a jump to nowhere, between 80 and 130 seconds after the
start; with the processor kept busy by other programs, one in five. The address it jumped to was text, `EUni` or
`SlateUI`. A recorder around the engine's allocator and its command lists showed a 16-byte command and a 16-byte name at the
same place of one list's memory, and that memory taken by one thread while another executed the list.

The game had been told of one processor: the recipe named none, and `GetLogicalProcessorInformationEx`, which Unreal Engine
counts the cores with, was refused. Then the engine makes no render thread, and its game thread executes the commands.
Told of four or eight, "RenderThread 0" does it, as on a PC of today. The recipe says eight.

| processors | executes the commands | frames a second | the tab and the GPU process at most |
|---|---|---|---|
| 1 | GameThread | 9.7 | 7.1 + 5.9 GB |
| 4 | RenderThread 0 | 10.8 | 8.4 + 5.5 GB |
| 8 | RenderThread 0 | 10.7 | 8.8 + 5.2 GB |

(1920x1080, the medium settings, the first camp, one run each; the speed scatters by one frame a second from run to run.)

Since then 23 runs went into the world, most of two to three minutes, one of eight and one of twelve and a half, and none
crashed.

## The people who walked on the spot

Diego started towards the player, stood still after a few steps, and moved his legs without getting anywhere. So the first
conversation never began, and the game could not go on.

The engine keeps a map of where people can walk, in tiles, and makes the tiles around the player again as things move. It
packs each layer of a tile when it is made and unpacks it to use it. Every layer that packed to more than about 1,380
bytes failed to unpack, the tile was left empty, and whoever stood on it had no floor.

The program's own x86 code, run beside the lifted code on the same tile, packed it to 4,113 bytes; PISCO's WebAssembly made
4,099, which the x86 code could not unpack either. The same lifted C compiled for the Mac itself made the right 4,113. So
the fault was in the compiler that makes the WebAssembly: LLVM 23.1 took the mask of "above zero" for that of "below zero"
in the function that counts runs of code lengths. With the change (2026-12-25-55) all 268 layers of an eight-minute run
unpacked without a wrong byte, 70 of them above 1,380 bytes.

## The speed

The graphics card is the limit on an M1. At 1920x1080:

| settings | frames a second | the graphics card, a frame |
|---|---|---|
| highest, which the game picks by its own benchmark | 4.6 to 5 | 154 to 184 ms |
| medium | about 10 | 72 ms |

In play, after the first conversation, medium settings gave 8 to 13 frames a second.

At 1280x720, medium settings, the upscaler off, standing where the save of the first camp puts the player:

| | frames a second | a frame | the graphics card busy, a frame |
|---|---|---|---|
| answers when the whole frame has run | 16.0 | 62 ms | 42 ms |
| answers part by part (2026-12-25) | 19.7 | 51 ms | 44 ms |

With the view turned there: 15.7 and 18.5 frames a second, the card busy 46 and 48 ms. Both were measured in one run, the
page switched between the two ways every 15 seconds, twice each.

The card stood idle for a third of each frame. The game asks about 880 occlusion counts a frame, all in the first half of
the frame's one long list of commands (108,500 words), and waits for last frame's counts before it draws the next frame.
The page sent that list to the card in one piece from its second copy on: two copies of 1,796 bytes that the game reads
back come early in it, and after such a copy a list was sent in parts only if it had been cut there, which the second,
close behind the first, was not. And the runtime called a count there only once the whole list had run. Now such a list is sent in parts too, the page says after each part how far the answers are written, and the runtime
asks for a count by its own place in the list ([ezengine.md](ezengine.md), "Queries, without waiting"). What is left
is the card's own work: 44 to 48 ms a frame at this size.

The first turn of the view in a browser that has not run the game stood still for 45 seconds: 160 shaders were translated and
320 draws waited for theirs. With what the first run left in the browser, a run waited 8 seconds in all, 2.2 at the longest.

The page's own thread took 57 ms a frame and takes 22 since buffers are found by their addresses in one array. That did not
change the frame rate. Without any draw or dispatch a frame took 38 ms then (1920x1080, another run than the one below).

The game writes one buffer of 64 KiB about 21 times a frame. The runtime waited for the page at every second write, 8 to 11 ms
a frame in all, and sent the frame in 11.7 pieces. A buffer like that gets more memory to write into now
([ezengine.md](ezengine.md#more-than-two-slots)). In the demo at 1280x720, medium settings, at one place of one save, the waits went
from 10.4 a frame to 0.4, the pieces to 1.7, and the buffers' memory from 463.1 to 473.3 MiB. The frame rate stayed at
19.7 to 19.8, because the graphics card is the limit there. With the full-screen draws left out a frame took 37.5 ms and
takes 34.7; with every draw left out 27.8 and 24.8.

While the game waits for last frame's counts it asks for them in a loop. The thread that asks sleeps between two asks now,
1 ms at most ([ezengine.md](ezengine.md), "Queries, without waiting"). At one place of one save, at 1280x720, medium settings,
on an M1:

| medians of seven laps and more | a frame | the page and the game together | Chrome's GPU process |
|---|---|---|---|
| the thread asks without a pause | 49.9 ms (49.4 to 51.1) | 332 % of a processor core | 64 % |
| it sleeps between two asks | 50.5 ms (50.3 to 51.4) | 283 % | 61 % |

It was one run of a trial build of 2026-12-25, in which the runtime switched between the two ways every 200 frames. The trial
build had other changes too, to the page as well; the game was not measured with this change alone. The Mac did other work in
the background, which fell on both ways alike. About 22 ms of each frame are slept. The frame
rate is the same within the spread of the laps: the graphics card is the limit.

A lamp or a fire throws its shadows into a cube of six faces, 512 pixels each, which the game draws with one draw a mesh. Since
2026-12-25 they are drawn in one pass and not in six ([spec](spec/shaders.md#a-layer-of-the-target)). In the first
conversation, at 1280x720 and medium settings on an M1, in one run that switched between the two ways, twice each:

| | frames a second | the GPU's time a frame |
|---|---|---|
| a pass a face | 12.6 and 12.7 | 70 ms |
| one pass over a strip | 16.1 and 16.6 | 53 ms |

Two whole builds were compared on 2026-12-27 at the same view of the first conversation, at 1280x720 and medium settings, one
run each: 12.4 frames a second with the build of 2026-12-25, 16.3 with main at `e7c9ffd6`. The longest stop was 3.4 s and
is 2.6. Both had the shaders of earlier runs beside the game.

A first visit was measured on 2026-12-28: a browser that had never run the game and had no compiled shaders of the system's, the
shaders and the record of earlier runs beside the game, 1280x720 and medium settings, an M1. A save at the mouth of the mine is loaded
and the tunnel walked, 33 s by the same steps. The record has 1,647 pipelines, 129 of them compute pipelines, which it has
since that day ([rendering.md](rendering.md#pipelines)). By turns, with those lines and without, from the click on
Continue to the end of the walk:

| | frames over 250, 500 and 1,000 ms | the longest | waited for pipelines |
|---|---|---|---|
| without | 15, 6, 2 | 4.9 s | 10.4 s |
| with | 1, 1, 1 | 1.5 s | 0.6 s |
| without | 13, 4, 1 | 5.0 s | 8.7 s |
| with | 2, 2, 1 | 1.6 s | 0.9 s |

The walk ran at 23.5 and 22.9 frames a second with them, 18.2 and 19.8 without; the ways differed by a few steps, so these four
say less than the table. Making the pipelines ahead took 109 and 113 s with them, 103 and 105 without, while the game
started. 88 recorded pipelines had a shader without a translation beside the game: 77 were not used in these places (they
came from a run with other settings), and 11 need a vertex shader joined to a geometry shader, two pairs, whose translations could not be
shipped. They can since ([rendering.md](rendering.md#pipelines)). Four more first visits, by turns, the frame in which
the world appears:

| | that frame | of it for pipelines |
|---|---|---|
| without the pairs | 1,715 and 1,556 ms | 523 and 319 ms |
| with them | 1,343 and 1,417 ms | none |

What is left of it is the game's own work and the page's. The two runs with the pairs also stopped for 0.4 to 1.5 s twice each, near the end of
the walk, for compute pipelines that neither record had: the walk that made the record did not pass there.

Two whole builds were compared the same way the same day, by turns: main at `e7c9ffd6` with 1,079 shaders and a record of
1,391 pipelines, all of them draws', and main at `926bea3e` with what longer walks recorded, 1,261 shaders and
1,606 pipelines, 155 of them compute pipelines:

| | frames over 250, 500 and 1,000 ms | the longest | waited for pipelines | frames a second in the walk |
|---|---|---|---|---|
| `926bea3e` | 3, 1, 1 | 1.3 s | 0.3 s | 23.7 |
| `e7c9ffd6` | 26, 12, 4 | 5.8 s | 21.0 s | 9.5 |
| `926bea3e` | 1, 1, 1 | 1.5 s | none | 24.0 |
| `e7c9ffd6` | 15, 8, 4 | 5.9 s | 16.4 s | 13.8 |

Making the pipelines ahead took 117 s at that first start, and 86 s with the older record; about 16 s where the system
had compiled the shaders before. A place that no recorded walk passed can still stop a first visit.

When a draw meets a pipeline state for the first time, the page looks through the rest of the frame's list for pipelines to
ask for ahead ([rendering.md](rendering.md#pipelines)), also when nothing is missing. In a walk into the mine and two
turns of the camera there, 40 s, it did so 203 times, each time with nothing missing: 138 ms in all, 3.7 ms at the
most in one go. That is too little to change.

In the mine the graphics card stood idle for 5 to 10 ms of each frame. The game waits for last frame's occlusion counts,
and on a Mac Chrome held them back while it put a new picture on the screen. A frame's work is sent in pieces of 20 passes now
and the counts come in time: at five views in and around the mine 22 to 28 frames a second in place of 21 to 26, 6 to
15 % more. At the first camp, where the card is busy for most of the frame, it is 4 to 6 %
([rendering.md](rendering.md#a-list-in-pieces)).

The engine says of most of its render targets that a shader may write them, which on this card costs each of them its
compression. Those no shader has written are made without that now: 0.6 to 2.8 ms less work for the card in each frame, of 33 to
85 ms ([rendering.md](rendering.md#a-target-no-shader-writes)).

The engine makes about 110 tiny buffers a frame for its small meshes and lets them go again. They are parts of larger ones
now, and the page's thread stops half as often for its garbage: 6 times in 130 s in the mine, where it was 11, some
25 to 35 ms each on an M1 ([rendering.md](rendering.md#the-pages-garbage)).

The game does its benchmark again at each start until its settings file says `IsInstallationInitialized=True`. Whether the
game sets that by itself after a normal first start was not seen yet.

## Direct3D 12

The game's own default is Direct3D 12 with shader model 6 (2026-12-30). There Unreal Engine draws with Nanite, Lumen and virtual shadow
maps, which its Direct3D 11 path has not. The native host runs that ([native-host.md](native-host.md)); a browser's WebGPU has no 64-bit
atomics on textures. The PC is an RTX 5080 Laptop with a Core Ultra 9 290HX Plus and Windows 11, the picture 2560x1600. The game picks
the preset "Gothic" there by itself; "Alkimia Overdose" is the one above it, "High" the one below.

**Against the real game** on the same PC, from the same save in the first camp, turned to the same six views. Each picture is cut into
16x10 cells, and the number is how far a cell's brightness is from the real one's:

| preset | a cell differs by | all of the picture |
|---|---|---|
| High | 3.9 to 5.6 % | 99 % as bright |
| Gothic | 3.3 to 5.7 % | 98 to 102 % |
| Alkimia Overdose | 3.3 to 4.0 % | 99 to 102 % |

Two pictures of the real game are 1.9 to 12.8 % from each other: torches flicker and smoke drifts. In 12 more pictures of ours at "Gothic" a cell
differed by 3.5 to 8.0 %. One, at the first start of a new build, was 15 % too bright, and the next start was not; why is not known.

**The speed** in that camp, in frames a second, from 57 to 65 s after the start:

| preset | ours | the real game |
|---|---|---|
| High | 33 to 34.5 | 52.3 |
| Gothic | 28.2 to 29.1 | 44.7 to 45.2 |
| Alkimia Overdose | 11.9 to 12.9 | 16.9 (another recording, by a person who played) |

It is the same after four minutes. What makes the difference:

- **Power.** The laptop has about 140 to 160 W for the processor and the GPU together. The real game takes 38 W on the processor and gives the
  GPU 95 W. Ours takes 90 to 97 W on the processor, and the GPU gets 63 W and runs at 1.6 GHz, not 1.8. With seven busy threads beside it the real
  game keeps its 95 W; so the firmware gives the GPU its power where the processor needs little, and not otherwise. With the
  processor's clock held at 4.1 GHz ours makes 32.9 and 33.2 frames a second in the camp, where it makes 28.6 to 28.8 without; it then loads more slowly.
- **The processor's work** is 5.4 cores: about 3.1 are the app's own code, spread over hundreds of functions, 2.3 the back end's and the driver's.
- **The GPU's work** is about a quarter more cycles a frame than the real game's, and evenly so: with the fog off, with the shadows off, and
  with both.

What was tried and gave nothing (under 2 %): reading buffers in whole vectors, no index checks and no robust access, copies of buffers without a wait
between them, lists in pieces, other limits of the WebAssembly compiler, no bounds checks in it, 5 processors in place of 8, Windows' efficiency mode for
the threads. Of 319 waits between dispatches a frame that the app asks for, wgpu adds one.

**What it asked for:**

- **Shaders translated while it runs.** The engine makes most of its shaders as it meets a material, and a set translated before never had them
  all. Their draws and dispatches were left out: black shadows at "Alkimia Overdose", surfaces without their material, and ghosts behind all that moved,
  as the pass that says how far a pixel moved was missing. The native host translates them now
  ([native-host.md](native-host.md#shaders-translated-as-an-app-runs)).
- **Nanite.** The engine turns it on where a device says that it has 64-bit atomics on typed textures (`D3D12_FEATURE_D3D12_OPTIONS11`). Until
  the evening of 2026-12-30 ours did not, and the game drew its simple meshes; this page said otherwise.
- **Dispatches side by side.** Nanite has hundreds of them write one texture. wgpu has each wait for the last.
- **Geometry shaders that make triangles**, for the fog: each triangle into as many slices of Unreal's fog volume as it touches. 20 draws a frame
  were left out before. The fog takes 7 ms of the GPU in ours, and 5.6 ms in the real game.
- **Elements of 16 bits written by a pixel shader.** Lumen sorts its distance fields into a grid so. Nothing was written, the grid was
  empty, and the bounced light at "Alkimia Overdose" was too warm: a cell was 23 % from the real one's.
- **The GPU's memory.** At "High" and below the engine makes its textures' room smaller by what the adapter says it has. We said 4 GiB always, and they
  stayed blurred. The native host tells the real figure (`SW_GPU_MEMORY`).
- **A draw that reads the level it draws into**, once while it loads: it reads a copy.
- **A shift that keeps the sign.** Lumen marks a light that has shadows with `(x >> 31) & 16384`. naga 31 makes an unsigned shift of it where
  the type is unsigned, and dxil-spirv writes every integer so. No light had shadows in the bounced light then, and the sun lit the
  bottom of the canyon: brown walls, where the real ones are blue from the sky. 453 of the shaders had such a shift that
  mattered. (None of 20,000 of Metro Exodus Enhanced Edition's has.)
- **160,000 groups in one dispatch.** The engine builds its field of distances with them. wgpu makes a dispatch of more than 65,535 a side
  nothing, and Direct3D's documentation has the same limit, but the game asks for it. The field stayed full of holes.
- **The geometry shader of the colour table**: it passes its triangle on and chooses the slice. Without it every picture was black. Another
  gives its triangle to each of the 6 faces of a cube.
- **64-bit atomics on a texture**: Nanite's depth and triangle in one number.
- What a device says it can do, down to where the answer stands: feature level 12_1, shader model 6.6, waves, 64-bit integers.

**To run it**, as [the Enhanced Edition](metro-exodus-enhanced.md#run-it), with `-dx12` and the game's DLLs in `LOAD`; the Visual C++ ones in
`SW_DLLS`. Shaders without a translation beside the
game are translated as it runs; `SW_SHADER_STORE=<folder>` keeps them for the next run.

### Direct3D 12 in Chrome

The same path runs in Chrome too, Nanite with it, and is being worked on. The camp at "Gothic", 2560x1600, on the PC above, 2026-12-31:

| where | frames a second |
|---|---|
| Chrome 161 (Beta) | 20.6 |
| Chrome 159 | 17.0 |
| the native host | 28.9 |
| the real game | 44.7 to 45.2 |
| Chrome 161, Direct3D 11, at the same settings | 25.5 |

Compare speeds only with the same record of pipelines (below), and one run right after the other.

**Without Nanite** (`without=atomic-vec2u-min-max` in the page's address, or a graphics card that lacks that atomic) the engine draws its simple meshes: 28.4 and 28.7 frames a
second in the first view, 26 to 36 in others, and three views are 6.0 to 7.7 % a cell from the real game's. Its first visit translates some 2,800 shaders, and is slow until then.

**The pictures against the real game's**, in Chrome 161, the camera turned by a script until the view lies over the real one:

| preset | views | a cell differs by | frames a second |
|---|---|---|---|
| "Gothic" | 6 | 10.7, 4.5, 7.6, 6.0, 7.3 and 6.0 % | 20.3 to 20.9 |
| "High" | 4 | 3.4, 6.8, 7.8 and 5.1 % | 23.6 and 23.8 |
| "Alkimia Overdose" | 5 | 8.0, 7.9, 10.7, 8.2 and 7.3 % | 8.8 |

Two views more, one each of "High" and "Alkimia Overdose", were not lined up when the run ended, and say nothing. The light of the camp moves with time, in the real
game too: two of its own recordings at "Alkimia Overdose" are 10.4 % apart, and our first view of it is 2.3 % from the one and 8.0 to 11.7 % from the other. The
first view of "Gothic" is 2.7 % from the real one in some runs and 11 % in others, 8 to 10 % brighter then. In one earlier run the third view was 19.1 %, 10 % too bright; that is not explained for certain. Seen beside each other, what differs is the smoke, the torch's flame and the man's breath.

**Memory.** At "Gothic" some 6 to 7.5 GB of the PC's 32 stay free; it was 4.3 before the compute shaders' modules were let go (below). The game's own memory is 6.3 GB.

**What a browser needed besides:**

- **Nanite's 64-bit atomic** is WebGPU's `atomic-vec2u-min-max`, on a buffer. Numbers of 64 bits are pairs of 32, and a texture that shaders write so
  stays in a buffer of words, copied back when it is next used as a texture.
- **More than 65,535 groups in a dispatch**, which a browser leaves out without a word. They are folded into rows (`foldGroups` in `web/gpu/dxil-device.js`, `web/gpu/wide.js`). Lumen's rays at
  "Alkimia Overdose" are 199,556 and 313,456 groups, of shaders that were not put in rows at first: the camp was dark but for its torches, 57.9 % a cell
  from the real one. Without Nanite it was dark at "Gothic" too, for a shader asked for 132,024. Until 2027-01-02 a shader was looked at 32 times and then at one dispatch in 256, so a large one that came
  later could be lost: `fixtures/d3d12/groups.c` showed it, 96 small ones and then three large, all three lost. An audit found that in the code. Now every one is looked at, all those of one buffer of arguments together,
  18 on average. It costs nothing that can be measured: 20.3 frames a second, and 20.1 without, one after the other.
- **What of this a game's shaders need** is counted by `node tools/shader-needs.mjs <shaders folder> --used <record>`. Of the 1,723 that Gothic drew with, 304
  use the operations of a wave, 206 atomics on a texture, 85 of those the one of 64 bits, and 7 have more than 16 storage buffers.
- **The shaders are translated in the page**, by dxil-spirv and naga as WebAssembly (`tools/build-dxil-wasm.sh`, `web/gpu/dxil-wasm.js`). On 3,329 shaders they
  say what the native host's say, byte for byte (`tests/dxil-wasm.mjs <folder>`). A first start translates 3,830 of them and is slow in the camp, some 3
  frames a second, until they are made; the next start translates none.

**What made it faster**, from about 10 frames a second in the morning:

- The page's main thread does not hold the game's WebAssembly module, which a worker compiles (`web/browser/module.js`). V8 spent 38 ms on it at each full collection.
- No `num_workgroups` in a shader that is dispatched indirectly: 25 us each on the card with it, 2 to 6 without. What it would say comes in a uniform at a dynamic offset.
- The command buffers of a frame's 70 lists go in about 14 submits (`web/gpu/joined.js`), and 96 lists may be owed answers, not 16.
- Sets of descriptors with a texture kept as words are found again: 5,900 bindings a frame are worked out, not 21,000.
- A compute shader's module is let go once its pipeline is made, as a draw's was before (`KeptModules`). Chrome counts a module as 100 times its WGSL against the page's own heap.
  Those of Gothic were 2 GB and more, and with the game's memory the page was at Chrome's limit of some 9.2 GB: it collected garbage twice a second. It came with the record of
  pipelines, which grows when another preset is played: with 2,125 in it 20.5 frames a second, with 3,099 17. Now 20.9 with 3,099, and the page counts 3.3 GB.
- What is read back, 3.6 MB a frame, goes into memory that was used for it before (`web/gpu/answer-blocks.js`).
- Chrome 161 checks an indirect dispatch without a buffer of its own for each: 2.5 to 3 frames a second.

**What limits it now.** The game starts a frame when it has the counts of the last one. They come back 30 to 47 ms after their list, behind all that Chrome's GPU
process, 80 % busy, has before them. No thread of the game is more than 43 % busy.

**What was tried and gave nothing, or less:**

- 90 % of the 1,780 indirect dispatches a frame have no groups: Nanite's materials that are not in view. Without them it would be 24 frames a second. To ask the GPU for the
  groups before the pass is exact, and gave 17.8: what the game waits for comes later by as much. To go by the last frame's would leave out what has just come into view.
- All of Chrome's checks off: 21.6. So direct dispatches in the place of indirect ones cannot give more than that.
- Chrome 162 (Canary): 20.6, against 20.3 of Chrome 161 right after it.
- Small copies joined, smaller batches of command buffers, fences told before their own work is done: within the noise.

## What is not known

- Anything past the start of the quest "Finding Jorik": the demo was not played to its end.
- Its pictures were not compared with Windows'. Five of 1,200 made-up pixel shaders give another picture on the M1's
  graphics card than on the reference (`tools/diffcheck`).
- Its sound was recorded and measured, not compared with Windows'.
- On Direct3D 12: anything past the first camp, the presets "Low" and "Medium", and why the GPU needs a quarter more cycles.
