<p align="center"><img src="docs/img/pisco.png" alt="PISCO logo: a glass of pisco on ice" width="160"></p>

<h1 align="center">PISCO</h1>

<p align="center"><b>Run anything, anywhere™</b><br>PISCO Imitates Systems, Compiles Originals.</p>

Pisco is distilled from wine, and this project owes a lot to [Wine](https://www.winehq.org): Windows PC apps are
checked against it screen by screen and call by call.

PISCO runs programs written for other systems in WebAssembly, in a browser tab or in Node. It recompiles their
x86 code ahead of time and supplies the system they were written for. "Anything, anywhere" is the goal; the
runtimes below are how far it has got. Nothing of an app is in this repository: you bring your own copy.

**[Changelog, with videos](https://yhozen.github.io/pisco/)** ·
[status and next steps](docs/status.md) · [the plan](docs/plan.md) · [the journey so far](docs/journey.md)

## What runs

Games, the big ones first, as far as they were seen to run. The speeds are frames a second in Chrome on an Apple M1 with
16 GB; each game's page says at which size and how they were measured.

| Game | Draws with | How far | Speed |
|---|---|---|---|
| [Gothic 1 Remake: Nyras Prologue](docs/gothic.md) (2025), the demo | Unreal Engine 5.4, Direct3D 11; Direct3D 12 as a choice in Chrome, and on the native host | the first conversation and the first quest; it saves and goes on; played by hand into the mine | about 16 in the first conversation, 1280x720, medium settings |
| [Shadow of the Tomb Raider](docs/shadow-of-the-tomb-raider.md) (2018) | Direct3D 11; its Direct3D 12 renderer draws the benchmark and a piece of the story | from its start to the flood after the first temple | 30 to 35 in open views, 1280x720 |
| [Rise of the Tomb Raider](docs/rise-of-the-tomb-raider.md) (2016) | Direct3D 11 | played by hand from the first mountain to London | about 35 on the first mountain, 1280x720 |
| [BioShock Remastered](docs/bioshock.md) (2016) | Direct3D 11, 32 bits | from a new game into its second level, its beginning by hand | about 79 at the dock, 118 and more in the lighthouse |
| [Metro Exodus](docs/metro-exodus.md) (2019) | Direct3D 11 and 12 | its menu, the opening of its first level and its first tunnel; not played further yet | about 60 in the opening with Direct3D 12, at its highest quality, 1920x1080 (on a PC, RTX 5080 Laptop) |
| [Metro Exodus Enhanced Edition](docs/metro-exodus-enhanced.md) (2021) | Direct3D 12 with ray tracing, on the [native host](docs/native-host.md) | its menu and the opening of its first level to the first tunnel, by scripts | 49.5 in the tunnel, 1920x1200 (on a PC, RTX 5080 Laptop) |
| [Desire](docs/desire.md) (2026) | Direct3D 12 | from its logo to its ending, by hand | about 38 |
| [Tag: The Power of Paint](docs/tag.md) (2008) | Direct3D 9 | through level 3, by hand | 60, the game's own limit |
| [Prey](docs/prey.md) (2006) | OpenGL, ARB programs | from its first level into the Sphere, by hand | not measured |
| [LUFTRAUSERS](docs/luftrausers.md) (2014) | SDL 2, OpenGL 2.1 | its fights, missions and hangar, by scripts; the save is kept | 30, the game's own rate (on a PC, RTX 5080 Laptop) |
| [SteamWorld Dig](docs/steamworld-dig.md) (2013) | SDL 2, OpenGL 2.1 | its first mine and up to the town, by scripts; a saved game goes on | 240, its display's rate, 1280x960 (on a PC, RTX 5080 Laptop) |
| [Volgarr the Viking](docs/volgarr-the-viking.md) (2013) | Direct3D 9 | its menu and into its first world, by a script, with its owner's Steam | 60 (on a PC, RTX 5080 Laptop) |
| [Super Meat Boy](docs/super-meat-boy.md) (2010) | Direct3D 9, shader model 3 | its first level, to the end, by a script; the save is kept | 60, the game's own rate (on a PC, RTX 5080 Laptop) |
| [Narbacular Drop](docs/narbacular-drop.md) (2005) | Direct3D 9 | playable, by hand | 103 to 355 |
| [Grand Theft Auto: San Andreas](docs/gta-san-andreas.md) (2004) | Direct3D 9 | its first streets, by hand | 26, the game's own limit (on a newer Mac) |
| [Horizon](docs/horizon.md) (2026), Minecraft: Java Edition in Rust | Vulkan (wgpu) | a new world, looked at; not played by hand yet | 172 to 192, its display's limit off, 2560x1440 |
| [vkQuake](docs/vkquake.md) 1.37 | Vulkan | its three demos, over and over | 805 to 838 |
| [Montezuma's Revenge](docs/montezumas-revenge.md) (1984) | the Atari 2600's cartridge | playable, by hand | not measured |

These have run by scripts only, most of them without a graphics card, so their speed is not known:

| Game | Draws with | How far |
|---|---|---|
| [Strife](docs/strife.md) (2015) | Direct3D 11 | its practice match against bots starts; the hero walks and learns an ability; the bots play on for ten minutes and more |
| [Crimsonland](docs/crimsonland.md) (2014) | Direct3D 11 | its first quest, to the end |
| [Shadow Warrior Classic Redux](docs/shadow-warrior.md) (2013) | OpenGL | the first levels of both episodes, with its owner's Steam |
| [Duke Nukem 3D: Megaton Edition](docs/duke-nukem-3d-megaton.md) (2013) | OpenGL | the first level, a game saved and loaded, with its owner's Steam |
| [Super Hexagon](docs/super-hexagon.md) (2012) | Direct3D 11 | rounds of its first level, with its owner's Steam |
| [Hammerwatch](docs/hammerwatch.md) (2013) | .NET Framework, OpenGL | its menus and first floor |
| [VVVVVV](docs/vvvvvv.md) (2010) | SDL 2, Direct3D 9 | the intro and its first rooms, a save and a load |
| [World of Goo](docs/world-of-goo.md) (2008) | SDL 2, OpenGL 2.1, 64 bits | its first level to the end by a script, a save and a load, with its owner's Steam |
| [Medal of Honor: Allied Assault's demo](docs/mohaa.md) (2001) | OpenGL | its menus and its level |
| [Thief Gold](docs/thief-gold.md) (1999) | Direct3D 6 | the start of its first mission, a fight with its guards by a script, a save and a load |
| [NAM](docs/nam.md) (1998) | DOS, VESA | its first level, a save and a load |
| [POSTAL](docs/postal.md) (1997) | SDL 2, Direct3D 9 | its menus and first level, a save and a load |
| [Duke Nukem 3D: Atomic Edition](docs/duke-nukem-3d.md) (1996), the DOS game in Megaton Edition | DOS, VESA | its first level, a save and a load |
| [Daggerfall](docs/daggerfall.md) (1996) | DOS, VGA | a new character, into the first dungeon |
| [The Elder Scrolls: Arena](docs/arena.md) (1994) | DOS in real mode, VGA | a new character, into the first dungeon; a save and a load |

**What this does not say.** None of these games was played to its end but Desire. The pictures of Gothic on Direct3D 11, both Tomb
Raiders and BioShock were not compared with those of a Windows PC.
How far each recipe is checked, and by which test: [the levels](docs/status.md#levels).

## Runtimes

A runtime imitates one system. An app's image is built FROM one of them (its base); what a recipe and an image
are is [the specification](docs/spec/README.md).

| Runtime (base) | Imitates | Runs, beside the games above |
|---|---|---|
| **Windows x64** (`base/windows-x64`) | 64-bit Windows: Direct3D 11 and 12, DXGI, Vulkan, OpenGL 2.1 with GLSL shaders, WASAPI, the C and C++ runtimes | Stockfish 19; Microsoft's SimpleTriangleDesktop and SimplePBR; [ezEngine](docs/ezengine.md)'s samples |
| **Windows x86** (`base/windows-x86`) | 32-bit Windows: Win32, GDI, Direct3D 6, 9 and 11, OpenGL, DirectInput, DirectSound, FMOD | |
| **Xbox Series** (`base/xbox-series`) | the GDK's console build: kernelx, XMem, XGameRuntime, D3D12.X, DirectStorage, XAudio2 | Doom as a console app; XCL's console test app, 50 of its 50 checks |
| **Linux x64** (`base/linux-x64`) | Linux at its system calls, for statically linked programs: files, memory, fork, exec, pipes | [fastfetch](docs/fastfetch.md), [neofetch](docs/neofetch.md) on bash and busybox, [cowsay](docs/cowsay.md) on perl |

Eight more are experimental, so what they promise may still change: **PS5** homebrew
([the raymarching demo](docs/ps5.md)), **DOS**, **.NET Framework** ([how](docs/dotnet.md)), **React Native**
([an Expo app](docs/react-native.md)), the **Atari 2600** and **800XL**, and Linux on **AArch64** and **RISC-V**.

The project began with Minecraft for the Xbox Series. That is still the Xbox runtime's goal; it waits for the game's
files ([first run](docs/first-run.md)).

## How it works

```
app (PE or ELF) ── lifter (once per build) ──► C ── clang ──► app.wasm ◄── linked with one runtime (rt/)
recipe + your copy of the app ── pisco build ──► app image (OCI layout) ──► a host: the browser page, or Node
```

- **The recompiler** (`crates/lifter`) turns an app's x86 or x86-64 code into C, one function per guest function,
  once per build. No x86 code is interpreted or translated while the app runs. (.NET and React Native apps bring no
  machine code: Mono and Hermes run them.)
- **A runtime** (`rt/`) answers what the app asks of its system: Win32, Direct3D and Vulkan calls, Linux system calls,
  the PS5's libraries. Graphics go to WebGPU, sound to an AudioWorklet, files to the image and OPFS.
- **`pisco`** (`crates/pisco`) builds a recipe and your own copy of an app into an app image, the same way
  every time, and runs it.
- **The hosts** (`web/`) are the browser page and Node. A guest thread is a worker over shared memory.
- **Checked against the real thing**: Windows apps against Wine running the same files, Linux apps against
  themselves run natively, console behaviour against [XCL](https://github.com/ivall/xcl)'s findings.

The details (each part of the runtime, the lifter, threads, exceptions, every setting):
[docs/how-it-works.md](docs/how-it-works.md).

## Try it

Needs Rust and Node 24; `tools/setup-toolchain.sh` fetches the rest.

```sh
tools/setup-toolchain.sh wasi mingw musl                   # wasi-sdk, llvm-mingw, musl, into ~/tools
cargo build --release -p pisco -p pisco-lifter
tools/build-fastfetch.sh                                   # fastfetch from its source, a static Linux program
target/release/pisco build recipes/fastfetch               # -> out/images/fastfetch
SW_TTY=100x30 target/release/pisco run out/images/fastfetch
tests/run.sh                                               # every test app; a step without its inputs is skipped
```

A game is built the same way, from its recipe and your own copy, and opened in your browser:

```sh
target/release/pisco build recipes/narbacular-drop --source <the installer>
target/release/pisco open out/images/narbacular-drop
```

`pisco build` makes the image of Gothic's demo too, from GOG's offline installer (9.2 GB), and needs about 14 GB of free disk for it.
It has not made those of the Tomb Raiders and BioShock yet: their code builds from the installed game, and their pages
say how. They all want a real graphics card and 16 GB of memory. More:
[building and running](docs/how-it-works.md#building-and-running), and each app's page.

## Docs

- [The plan](docs/plan.md): the structure, the runtimes, the rules a change follows.
- [Status and next steps](docs/status.md), by runtime. [The journey so far](docs/journey.md): what was built,
  measured and learned.
- [How it works](docs/how-it-works.md) · [app images and `pisco`](docs/images.md) ·
  [wasm32 or wasm64](docs/memory.md) · [hosts: the browser, its limits and a native host](docs/hosts.md) · [hardware ray tracing](docs/native-host.md)
- [What slows a port down](docs/what-slows-a-port.md) · [the speed of lifted code](docs/speed.md) ·
  [the picture and the graphics card](docs/rendering.md) · [the player's page](docs/player.md)
- [How a change is merged](docs/merging.md) · [the imports and Direct3D 12 methods answered for twelve early
  apps](https://yhozen.github.io/pisco/progress.html), a map last brought up to date on 2026-11-27
- [Developing on boat.dev sandboxes](docs/dev-machines.md) · [writing a changelog entry](changelog/README.md)

## Licence

GPL-2.0-or-later for our own code; code from other projects keeps its own licence (the shader tools from
[XCL](https://github.com/ivall/xcl) are GPL-2.0-only). See [LICENSING.md](LICENSING.md).
