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
| PS5 | `base/ps5:1` | `rt/ps5/` | the raymarching tech demo v1.4 (CPU-drawn, AVX2 and FMA): its three scenes, pad and music ([ps5.md](ps5.md)) | more system functions, a GPU (AGC) app | PS5 homebrew |
| DOS | `base/dos:1` | `rt/dos/` | Daggerfall into Privateer's Hold, with digital effects and FM music ([daggerfall.md](daggerfall.md)) | saving and loading in the page | 32-bit DOS extender apps |
| React Native (experimental) | `base/react-native:1` | `rt/react-native/` | the Expo counter: an Android build's Hermes bytecode on Hermes for WebAssembly, with React Native's native side ours (Fabric's tree, Yoga, the touches), in Node and the page ([react-native.md](react-native.md)) | images, `ScrollView`, `TextInput`, more of Expo's modules | React Native apps without native code of their own |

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
| K15 | the machine's state in a file, in Node: with `SW_STATE` a running Linux is snapshotted into an AgentFS database (only the pages it wrote since the last one) and goes on from it in another process; autosaves; an app's saves in the same file; the guest's files over virtio-9p (`SW_9P`). Off unless asked for: without `SW_STATE` no state code is imported ([linux.md](linux.md#what-it-took-k15-the-machines-state-in-a-file-node)) | done in Node (`tests/run.sh snapshot saves p9`; the import check in `microvm`) |
| K16 | the machine's state in the page: with `&state=` the player keeps a machine's snapshots (or an app's saves) in an AgentFS file in OPFS and goes on from the last when loaded again; the player's messages, version 2 (`snapshot`, `snapshots`, `restore`). Off unless asked for: without `&state=` the page fetches nothing of it ([player.md](player.md#the-apps-state-version-2)) | done (`tests/run.sh web` with `STATE_IMAGE`; the fetch check in `tests/player.mjs`) |
| K17 | a slim image for the demo (`recipes/linux-demo`): busybox with 49 applets and sprout, a garden in the terminal; a recipe's `run.memory` (48 MiB here) | done (`tests/run.sh demo`; [linux.md](linux.md#the-demo-image)) |
| P0 to P4 | apps by name ([spec/distribution.md](spec/distribution.md)): a store (`pisco install`, `list`, `run <name>`, `remove`), recipe sources (official `recipes/`, `owner/repo/app`, `@ns/app`, any git URL; a third party's may not run scripts), inputs kept by sha256 and fetched from a `url`, a registry (`pisco push`/`pull`, ghcr.io) for apps made only from this repository's sources, `[permissions] network` | done (`tests/run.sh store`) |
| P5 to P11 | apps for someone without the repository, on GitHub alone ([images.md](images.md#installing-pisco), [spec/distribution.md](spec/distribution.md#installing-an-app)): releases of `pisco` 0.2.0 with its kit (Linux and macOS, x86-64 and arm64; `packaging/install.sh`), the toolchain fetched by URL and sha256 when a build first needs it (`packaging/toolchain.lock`), the official images on ghcr.io (`packaging/registry.toml`, `tools/publish.sh`), `pisco install` that pulls what this repository builds and builds the rest, inputs fetched from their publishers (`url`, `size`; Tag and Narbacular Drop from DigiPen), listed sources (`sources.toml`), a catalogue on GitHub Pages (`tools/catalogue.mjs`) | done, unpublished: the workflows ran as dry runs; the owner cuts the first release ([images.md](images.md#cutting-a-release)) |
| P12 | an experimental release whose run host needs no Node: `web/run-node.mjs` compiled by Bun 1.4.5 (`tools/build-host.sh`, the four on one runner) into the kit's `bin/pisco-host`, which `pisco run` uses; tags `v<version>-bun.<n>`, prereleases beside the stable release ([images.md](images.md#the-experimental-bun-host)). Not for `base/microvm-x64` | done, unpublished, highly experimental: measured once (2026-12-03), then left out of the tests because Bun moves; the owner cuts it |
| U0, U1 | PISCO on a person's computer: a build a page can follow (`pisco install --json`), `pisco serve` on `127.0.0.1:7472` with its API ([spec/local.md](spec/local.md)), installs cancelled safely, `pisco open` on that one port (saves kept between runs); every installer a recipe's steps take apart read inside `pisco` (Inno Setup and cabinets by the `inno` and `cab` crates, as innoextract and cabextract give them), so no extractor is left to the person | done, unpublished: `tests/run.sh store`; on the four machines by `release.yml`'s `installers` job (tags and by hand) |
| W0, W1 | the page over plain files, and a player to embed: an image exported for any web server (`tools/web-export.mjs`: `drive.json`, each file once by its sha256, the page at `play/<version>/`; [spec/image.md](spec/image.md#an-image-over-http)), `tools/serve.mjs` compressing and answering ranges; the player's messages to the page around it ([player.md](player.md)): its states with the bytes its workers read, the keyboard's one rule for Esc, what the browser lacks said before anything is fetched | done, unmerged (`tests/run.sh web`) |
| W2 | `pisco open` without Node: `pisco` serves the player and an installed app as the tree of [an image over HTTP](spec/image.md#an-image-over-http) itself (`drive.json` and the files made from the layers, byte for byte what `tools/web-export.mjs` writes; `Range`, the isolation headers), and `pisco open` opens the player | done: `tests/run.sh store` (no Node on the PATH); Doom played in headless Chrome from it with no Node or Bun on the PATH |
| C1 | the sources of what we publish: every part of the official images, its licence (SPDX) and its exact source, once in `parts.toml`, checked against the build scripts (`tests/run.sh spec`), on the images as OCI annotations and in the catalogue; `tools/publish.sh` refuses an app without them ([spec/catalogue.md](spec/catalogue.md#parts)) | done, unpublished: the next release's images carry them |
| C3 | the catalogue's format written down (`index.json` schema 1 and a JSON Schema, [spec/catalogue.md](spec/catalogue.md)), and what a store needs added: a listing beside each recipe for a person (`listing.toml`, all 18; three apps with no recipe yet), `needs_gpu` and the level apart (derived), what a click fetches, the first picture's time, a poster and a recording (measured by `tools/publish.sh` per release); its home moved to `https://pisco.rccpr.tech/catalogue/`, GitHub Pages' frozen for 0.2.x | done, unpublished: the first measurements come with the next release |
| V0, E0 | Montezuma's Revenge, the first apps that are not x86: censuses, oracles (Stella, atari800) and recipes for the Atari 2600's and the Atari 800XL's versions | under way: the 2600's done but for its sound against Stella's; the 800XL's census says the runtime can be its OS, its oracle is not settled ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| V1 | a 6502 in the lifter, shared by both: cycles counted, banks, indirect jumps, interrupts | under way ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| V2 to V6 | an eighth runtime, the Atari 2600 (`rt/atari-2600`, `base/atari-2600`): the RAM as Stella's, the TIA's pixels and sound, the joystick, an image, played by hand | under way: Montezuma plays in Node and Chrome, its RAM and picture Stella's at every frame, its session through `pisco run` (`tests/run.sh montezuma2600`; [montezumas-revenge.md](montezumas-revenge.md#progress)) |
| E2 to E6 | a ninth runtime, the Atari 800XL (`rt/atari-800xl`, `base/atari-800xl`): the OS's work done by the runtime, ANTIC, GTIA, POKEY, an image, played by hand | under way: Montezuma starts and draws in Node and Chrome, not checked against an oracle yet ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| C0, C2 | the site on Cloudflare ([cloud/](../cloud/README.md), a pnpm workspace of its own): one Worker at pisco.rccpr.tech serving the pages and an R2 bucket's `/images/`, `/files/`, `/play/`, `/media/`, cross-origin isolated, with ranges and gzip copies (C0); apps that run from a link, the catalogue's page at `/` (C2) | C0 done; C2 done and checked locally (Doom and fastfetch from the Worker in miniflare, in headless Chrome: Doom's click 11.6 MB sent of 31.3 MB read); not deployed: the switch-over from the placeholder is the owner's (`cloud/README.md`) |
| S0 to S4 | the store's frontend ([cloud/apps/store/](../cloud/apps/store/PLAN.md), Effect UI): the frame with the logo, light and dark; the catalogue (`/apps`: search, filters kept in the address) and a page for each app, made at build time from the catalogue's `index.json` and then hydrated; the player in the app's page and on the home page, spoken to by its messages ([player.md](player.md)); "Do you have the file?" (`/check`: a person's file named by its sha256, read in a worker, never sent); "Get PISCO" (`/get`: the lines of the newest release, and a PISCO already running on the computer, found at `127.0.0.1:7472`) | done, on https://pisco.rccpr.tech (the pages put by `catalogue.yml` with each catalogue): `pnpm test` in `cloud/`; S5 (the library) is next |
| X0 | a build in the page, measured: the lifter, clang and wasm-ld (YoWASP's), innoextract and cabextract as WebAssembly in Chrome; Narbacular Drop from its installer to an `app.wasm` that plays its session, 515 s in the tab against 210 s natively, one 1.8 MB lifted function most of it ([research/builder-in-the-page.md](research/builder-in-the-page.md)) | done: research |
| X1 | building in the page (rung 3): a clang and wasm-ld for the page from wasi-sdk's own LLVM (the same objects as `pisco build`), the bases' runtime objects and wasi-libc published beside the images, the two generated tables in JavaScript, `/build?where=web` as the mocks draw it; an estimate of 2 to 3 weeks ([research/builder-in-the-page.md](research/builder-in-the-page.md#recommendation)) | backlog (the owner, 2026-12-04): its first step, the lifter's bodies in parts, is done (LP) |
| R0 | a recipe for every app that runs: Stockfish 19 (`recipes/stockfish`, its release zip fetched from GitHub), the PS5 demo (`recipes/ps5-raymarch`, its v1.4 zip; `pisco build` makes PS5 images) and Daggerfall (`recipes/daggerfall`, Steam's folder; `pisco build` makes DOS images) | done: Stockfish's bench (2,497,913 nodes) and the demo's smoke test through `pisco run` (`tests/run.sh stockfish ps5raymarch`); Daggerfall's image built and run from Bethesda's 1996 CD files only, not Steam's (`tests/run.sh daggerfall`) |
| LP | the lifter's bodies in parts: a function's body over 128 KB of C becomes parts the function runs in turn, so no piece of an app's C dominates its compile; Narbacular Drop's `pisco build` 210.0 s → 92.8 s on one machine, its slowest piece 186.8 s → 29.5 s, its files and session checkpoints unchanged ([narbacular-drop.md](narbacular-drop.md#what-the-lifter-makes-of-it-m1)) | done |
| TC0 | touch controls, a tracer bullet from a listing to a phone's screen: an experimental `[touch]` in an app's listing names the gamepad's controls it uses (Doom: two sticks, Fire, Use, Run, Menu; [spec/catalogue.md](spec/catalogue.md#touch)), the catalogue's `play` link carries them, and the player draws them on a touchscreen as the app's gamepad (`web/browser/touch.js`, [player.md](player.md#touch)); for a phone's browser, the memory's maximum falls back from 4 GiB and sound starts when a finger lifts | done: Doom plays by touch in headless Chrome with touch emulation (`tests/run.sh doominput`), and by hand on an iPhone (iOS 26.7, Chrome for iOS: 57 to 59 frames a second, sound, 4 GiB accepted, 2026-12-05). Open: a hidden page loses its GPU device and the picture stops; the site's own play link (`cloud/`) does not pass `touch` yet; an Android phone not tried |
| AR0 | an Android runtime, a spike: an app's x86-64 libraries read by the lifter, Dalvik bytecode to C and wasm against the JVM (a fixture's output equal; the app's 78,113 methods translated, about 21 MB of wasm), the app's own code started on AOSP's framework under Robolectric to its login screen (2,822 framework classes loaded), and a census of what it asks of Android ([research/android-runtime.md](research/android-runtime.md)) | done: research; no runtime is built, the rungs are proposed |
| S0 to S6 | a machine's state as one file, researched on a stack of pull requests (#85 to #90): a running Linux snapshotted into an AgentFS database (SQLite) and gone on from it in another process, Node or the page; an app's saves in the same file; the file synced through a Turso sync server, its snapshots a tree of branches; snapshots of only what changed (the machine waits about 1.5 ms); the guest's files over virtio-9p; a slim demo image ([research/state-as-a-file.md](research/state-as-a-file.md), [game-state.md](research/game-state.md), [state-sync.md](research/state-sync.md), [state-on-the-machine.md](research/state-on-the-machine.md)) | done: research; the code is at the tag `research/state-stack` (commit `3fe81caa`), nothing of it on `main`. It is taken again from `main` in pieces, state off unless asked for |
| RN1 | React Native apps without Android (route B): a runtime of our own on Hermes built for WebAssembly (`tools/hermes/build.sh`: Meta's release, patched for WASI), React Native's native side in JavaScript and C++ (`rt/react-native`), `base/react-native:1`; `pisco build` takes an Android build's `index.android.bundle` as it is ([react-native.md](react-native.md)) | done: the Expo counter counts taps in Node and Chrome, its frames recorded and the same in both (`tests/run.sh expocounter`); its first frame about 100 ms after the module starts in Node, 0.6 to 0.7 s after the player starts in headless Chrome; a touch to its frame 8 to 17 ms; played by hand in Chrome on a Mac (2026-12-06) |
