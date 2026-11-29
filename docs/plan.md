# The plan (2026-11-27)

PISCO (PISCO Imitates Systems, Compiles Originals) runs x86 apps in WebAssembly. It is four kinds of parts (three
more runtimes, Linux x64, PS5 and Microvm x64, do not fit the drawing):

```
PISCO     recompiler (crates/lifter)  ·  packages (pisco: recipe FROM a base -> app image)  ·  hosts (browser, Node)
runtimes  Xbox Series (GDK, D3D12.X)       Windows x64 (DXGI, D3D12, PC GDK)       Windows x86 (Win32, D3D9, DirectInput, FMOD)
packages  Doom as a console app, XCL's   Stockfish, SimpleTriangleDesktop,       Narbacular Drop, Tag (next)
          test app; goal: Minecraft      SimplePBR
```

- **The recompiler** turns an app's x86 or x86-64 code into C, once per build (`crates/lifter`, both widths; a
  Windows PE, a static Linux ELF or a native PS5 executable).
- **Packages**: `pisco build` reads a recipe (`recipes/<app>/recipe.toml`) and the user's own copy of the app, and
  writes the app's image (an OCI image layout) `FROM` one base. What a recipe, a base and an image mean, apart from
  `pisco`, is the specification: [spec/](spec/README.md).
- **Runtimes** are peers. Each imitates one system and is one base (`bases/<runtime>/1/base.toml`), which lists its
  files: the core (`rt/*.c`) every Windows and console app links, plus its own folder (and `rt/gdk/`, which the two
  64-bit Windows-family runtimes share). The Linux runtime links only the core's files that imitate no system
  (`rt/core.c`, `rt/clock.c`, `rt/builtins.c`) and its own folder, and so does the PS5 runtime, with the GPU ring and the mixer. None of them is "the" runtime: what started as the goal, Minecraft on the Xbox Series runtime, is now that
  runtime's goal, one among several.
- **Hosts** run an image: the browser page (`web/browser/`, WebGPU) and Node (`web/run-node.mjs`, a null GPU).

## The runtimes

| Runtime | Base | Its files | Runs | Next | Its goal |
|---|---|---|---|---|---|
| Xbox Series | `base/xbox-series:1` | `rt/gdk/`, `rt/xbox-series/` | Doom (D3D12.X on WebGPU, XAudio2, GameInput, saves), XCL's console test app 50/50 | the rungs in [status.md](status.md#xbox-series) | Minecraft (Bedrock), the Xbox Series build |
| Windows x64 | `base/windows-x64:1` | `rt/gdk/`, `rt/windows-x64/` | Stockfish 19, Microsoft's SimpleTriangleDesktop and SimplePBR | Desire, a small D3D12 game on its own engine ([desire.md](desire.md)) | desktop D3D12 titles |
| Windows x86 | `base/windows-x86:1` | `rt/windows-x86/` | Narbacular Drop, playable; Tag: The Power of Paint into its second level (Direct3D 9 shaders as WGSL, D3DX's effects, FMOD Ex) | Medal of Honor: Allied Assault's demo, an OpenGL game on id Tech 3 ([mohaa.md](mohaa.md)) | 32-bit Direct3D 9 games of the 2000s |
| Linux x64 | `base/linux-x64:1` | `rt/linux-x64/` | fastfetch 2.71.0; neofetch 7.1.0 on bash and busybox, its processes forked and executed; cowsay on perl 5.44 ([fastfetch.md](fastfetch.md), [neofetch.md](neofetch.md), [cowsay.md](cowsay.md)) | threads, signals, a file system that can be written | statically linked command-line programs |
| Microvm x64 | `base/microvm-x64:1` | `rt/microvm-x64/` | Linux 6.18 and busybox lifted, an image: `/init`'s programs as on QEMU, a shell to type into, in Node and the page ([linux.md](linux.md)); a virtio disk; a network in Node | the network in the page | Linux itself, lifted, and its programs |
| PS5 | `base/ps5:1` | `rt/ps5/` | the raymarching tech demo v1.4 (CPU-drawn, AVX2 and FMA): its three scenes, pad and music ([ps5.md](ps5.md)) | more system functions, a GPU (AGC) app, images by `pisco build` | PS5 homebrew |

A new runtime is a new folder and a new base; a new app of an existing runtime is a recipe.

## The rules a change follows

1. **An app links only its base.** The base lists the runtime's files; nothing else does (`tests/run.sh layout`
   checks it). A recipe's `libraries` add files of its base only. The licence map (`LICENSING.md`) is by base.
2. **Built by `pisco`.** An app is a recipe plus the user's copy; `pisco build` makes its image the same way every
   time (two builds with empty caches give the same digest: `tests/run.sh images`). Workarounds for one app are
   recipe options (`[quirks]`, `[cpu]`, `[registry]`, `[dll]`), not changes everyone gets.
3. **Checked by `tests/run.sh`.** Every check has a step there; a step whose inputs (a game, an SDK) are not on the
   machine says so in one line and is skipped. Windows apps are compared with Wine running the same files (the
   oracle, `tools/oracle-wine/`); console behaviour follows XCL's findings; a Linux app is compared with itself,
   run on the Linux that builds it, for everything that does not depend on the machine.
4. **Nothing of an app in the repository.** No game files, installers, Microsoft DLLs, lifted output, shader dumps
   or screenshots: `out/` is ignored, and a recipe names a file by its sha256.
5. **Licences checked.** Our own code is GPL-2.0-or-later with SPDX headers; `reuse lint` passes; code from others
   keeps its licence and has a row in `THIRD_PARTY.md`.
6. **One pull request per milestone, none straight to `main`;** the docs (this file, `status.md`, `journey.md`, the
   app's page, the progress map) change in the same pull request as the code, and so does its entry in the
   changelog (`changelog/README.md`): a file there, a video only as a release.
7. **The specification changes with what it describes.** A new recipe key, config field, layer role, base key, host
   function or `SW_*` variable lands with its text in [spec/](spec/README.md), in the same pull request
   (`tests/run.sh spec` checks the lists). What an app depends on is written as the spec's, not as `pisco`'s.

## Now (2026-11-27)

| # | Milestone | State |
|---|---|---|
| A1 | the 32-bit side of the shared runtime made right (commit 2f16767's maths, printf, SList), the samples' tests reachable | done |
| A2 | a folder per runtime | done |
| A3 | a base per runtime, one list of the runtime's files, recipes for every base, `[quirks]` | done |
| A4 | these docs; the progress map by runtime | done |
| A5 | CI for the tests that need no game files, and `reuse lint` | done |
| T0 to T5 | Tag: The Power of Paint on the Windows x86 runtime: census and oracle, lift and start, the main loop, the shader translator, pixels, sound and input | done ([tag.md](tag.md#progress)) |
| T6 | Tag playable: played by hand on a real GPU through level 3 | done |
| L0 to L4 | a fourth runtime, Linux x64: the core's neutral parts apart, the lifter reads an ELF, a C library starts and finds a machine, fastfetch in Node and in the page | done ([fastfetch.md](fastfetch.md#progress)) |
| N0 to N3 | Linux processes (fork, execve, wait4, pipes), images of several programs, neofetch on bash and busybox in Node and in the page | done ([neofetch.md](neofetch.md#progress)) |
| D0 | Desire (DESI:Re v0.1) on the Windows x64 runtime: census, recipe (`pisco build` reads a zip and adds the user's C++ runtime DLLs), and the oracle (Direct3D 12 under Wine on lavapipe) | done ([desire.md](desire.md#progress)) |
| D1 | Desire lifted and started: the first frame in Node, strict, with Wine's seeds drawing Wine's maze | done ([desire.md](desire.md#progress)) |
| D2 | MSVC's FH4 exception tables in the lifter | done ([desire.md](desire.md#progress)) |
| D3 | Desire's main loop in Node on the virtual clock: keyboard and window messages for 64-bit titles | done ([desire.md](desire.md#progress)) |
| D4 | Desire's pixels in Chrome against Wine's | done ([desire.md](desire.md#progress)) |
| D5 | Desire playable by hand: played in Chrome on an M1 MacBook Pro, about 38 frames a second | done ([desire.md](desire.md#progress)) |
| M0 | Medal of Honor: Allied Assault's demo on the Windows x86 runtime: census, recipe (`pisco build` reads a Wise installer and the InstallShield 6 setup inside it), the oracle (OpenGL under Wine on llvmpipe) | done ([mohaa.md](mohaa.md#progress)) |
| M1 | the demo lifted and started in Node: MMX in the lifter, DLLs loaded on demand, input as window messages, OpenGL 1.1 on the GPU ring; strict, from the logos to the menu and into the level, its console log Wine's | done ([mohaa.md](mohaa.md#progress)) |
| M2 | MOHAA's demo in Chrome: OpenGL's viewports past the window, one more function found; the menus and the briefing within 0.4 of 255 of Wine's | done ([mohaa.md](mohaa.md#progress)) |
| M3 | MOHAA's sound: DirectSound for Miles, a Pentium III; the level's sound within 0.3 dB of Wine's | done ([mohaa.md](mohaa.md#progress)) |
| M4 | MOHAA's demo playable by hand: the docs and how to play it are done; playing it by hand on a real GPU is still to do | under way ([mohaa.md](mohaa.md#play-it)) |
| B0 | experimental, optional: development on boat.dev sandboxes (a snapshot with everything built, the tests on several sandboxes at once); cowsay ported that way | done ([dev-machines.md](dev-machines.md)) |
| B1 | the changelog on GitHub Pages drawn from `changelog/*.md` by a workflow on `main`, video releases published by it | done ([changelog/README.md](../changelog/README.md)) |
| K0 | Linux itself as an app, the groundwork: the kernel built from a pinned source with our configuration, read by the lifter (`--machine`), booted on QEMU as the oracle; stacks, memory and hardware measured | done ([linux.md](linux.md#progress)) |
| K1 | a sixth runtime, a small x86-64 machine (`rt/microvm-x64`, `base/microvm-x64`): its MMU, faults, interrupts and system calls as nested runs, the APIC's timer, a host stack per task; our own test kernel prints what QEMU prints, in Node and Chrome | done ([linux.md](linux.md#progress)) |
| K2 | Linux 6.18 lifted on it, booted to `/init` in Node in 0.9 s, the same on every run (runtime constants, static calls, the boot protocol, the IOAPIC) | done ([linux.md](linux.md#progress)) |
| K3 | busybox lifted with the kernel: `/init`'s programs (fork, exec, pipes, signals, files) print what they print on QEMU, in 2.5 s | done ([linux.md](linux.md#progress)) |
| K4 | the console typed into, in a terminal and in the page; `pisco build recipes/linux` (two builds the same) and `pisco run` | done ([linux.md](linux.md#progress)) |
| K5 | a virtio disk on the machine (`SW_DISK`): formatted, written and read again by Linux | done ([linux.md](linux.md#progress)) |
| K6 | programs at the same addresses (busybox and linux-hello), each lifted on its own and found by the hash of its code pages | done ([linux.md](linux.md#progress)) |
| K7 | signals delivered anywhere (nested runs for code sent elsewhere), tasks' stacks freed when they end: 4,000 programs in a row | done ([linux.md](linux.md#progress)) |
| K8 | real programs on the lifted Linux: fastfetch and cowsay on perl, beside busybox, as on QEMU | done ([linux.md](linux.md#progress)) |
| K9 | a program in a module of its own (a wasm side module the host loads): bash beside the GPL-2.0 kernel | done ([linux.md](linux.md#progress)) |
| K10 | programs lifted when they first run: in Node, a program of the initramfs no build lifted, found by its code page, lifted, cached and loaded | done ([linux.md](linux.md#progress)) |
| K11 | programs lifted from their image in memory (the auxiliary vector's headers, the segments as loaded): from the disk or anywhere | done ([linux.md](linux.md#progress)) |
| K12 | a distribution's program, position-independent and dynamically linked: Alpine's busybox, and musl's loader, lifted when they first run | done ([linux.md](linux.md#progress)) |
| K13 | libraries: one a program is linked against and one it opens (`dlopen`), each found below the code first met in it, lifted and loaded | done ([linux.md](linux.md#progress)) |
| K14 | a network: virtio's network device on the machine (`SW_NET`), unkernel's network stack (MIT) terminating its frames in Node; a lease, a name and a page fetched | done ([linux.md](linux.md#progress)) |
| P0 to P4 | apps by name ([spec/distribution.md](spec/distribution.md)): a store (`pisco install`, `list`, `run <name>`, `remove`), recipe sources (official `recipes/`, `owner/repo/app`, `@ns/app`, any git URL; a third party's may not run scripts), inputs kept by sha256 and fetched from a `url`, a registry (`pisco push`/`pull`, ghcr.io) for apps made only from this repository's sources, `[permissions] network` | done (`tests/run.sh store`) |
| S0 | a machine's state as one file: a running Linux snapshotted into an AgentFS database, gone on from it in Node or the page ([linux.md](linux.md#what-it-took-s0-the-machines-state-as-one-file), [research/state-as-a-file.md](research/state-as-a-file.md)) | done, a proof of concept |
| S1 | an app's saves in its state file: what a Windows or console app keeps (S:\\, its own folder) as AgentFS files under `/saves/<app>/`, beside a machine's snapshots, in Node (`SW_STATE`) and the page (`&state`); a running game's snapshot researched ([research/game-state.md](research/game-state.md)) | done (`tests/run.sh saves`) |
| S2 | the state file synced between devices through a Turso sync server (`SW_STATE_URL`, `&turso=`): every row numbered by what it is, the snapshots a tree of branches, a lease for the handoff, a plain `.db` exported and imported back ([research/state-sync.md](research/state-sync.md)) | done against this machine's `tursodb --sync-server` (`tests/run.sh sync`); Turso's cloud not checked |
| S3 | snapshots smaller and in the background: the runtime marks the pages it writes, so a snapshot after the first copies only what changed and the machine waits about 1.5 ms; chunks of 16 KiB; autosaves, the newest 30 kept; going back in the page without a reload ([linux.md](linux.md#snapshots-smaller-and-in-the-background)) | done (`tests/run.sh snapshot`) |
| S4 | continue anywhere: the page's state panel (the file, its snapshots as a tree, a `.db` dropped on the page), Teleport (a link and its QR code; the lease says where the machine went: take back or fork), a timeline to go back in time, autosave, the browser's features asked first; `pisco run --state`, `pisco state` ([linux.md](linux.md#continue-anywhere-one-file-opened-where-you-are)) | done (`tests/run.sh continue`); not yet on a real phone |
| S5 | the guest's files are AgentFS files: a folder of the state file mounted by Linux over virtio-9p (`SW_9P`), a 9P2000.L server over AgentFS's own rows, its fids in the machine's memory so open files go on across a snapshot; new files numbered by their paths, as S2's ([linux.md](linux.md#what-it-took-s5-the-guests-files-are-agentfs-files)) | done in Node (`tests/run.sh p9`); not in the page |
| S6 | the demo image (`recipes/linux-demo`): the same kernel, a busybox of 49 applets and sprout, a garden of our own, in 48 MiB of RAM (`run.memory`); a 9.5 MB module in brotli, compiled as it arrives, no worker pool for a machine's app ([linux.md](linux.md#the-demo-image-s6-a-slim-linux-and-a-garden)) | done (`tests/run.sh demo`) |
