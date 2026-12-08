# The plan (2026-11-27)

PISCO (PISCO Imitates Systems, Compiles Originals) runs x86 apps in WebAssembly. It is four kinds of parts (three
more runtimes, Linux x64, PS5 and Microvm x64, do not fit the drawing):

```
PISCO     recompiler (crates/lifter)  ·  packages (pisco: recipe FROM a base -> app image)  ·  hosts (browser, Node)
runtimes  Xbox Series (GDK, D3D12.X)       Windows x64 (DXGI, D3D12, PC GDK)       Windows x86 (Win32, D3D9, DirectInput, FMOD)
packages  Doom as a console app, XCL's   Stockfish, SimpleTriangleDesktop,       Narbacular Drop, Tag
          test app; goal: Minecraft      SimplePBR
```

- **The recompiler** turns an app's x86 or x86-64 code into C, once per build (`crates/lifter`, both widths; a
  Windows PE, a static Linux ELF or a native PS5 executable).
- **Packages**: `pisco build` reads a recipe (`recipes/<app>/recipe.toml`) and the user's own copy of the app, and
  writes the app's image (an OCI image layout) `FROM` one base. What a recipe, a base and an image mean, apart from
  `pisco`, is the specification: [spec/](spec/README.md).
- **Runtimes** are peers. Each imitates one system and is one base (`bases/<runtime>/1/base.toml`), which lists its
  files: the core (`rt/*.c`) every Windows and console app links, plus its own folder (and `rt/gdk/`, which the two
  64-bit Windows-family runtimes share, and `rt/windows/`, the desktop DLLs both Windows runtimes share). The Linux runtime links only the core's files that imitate no system
  (`rt/core.c`, `rt/clock.c`, `rt/builtins.c`) and its own folder, and so does the PS5 runtime, with the GPU ring and the mixer. None of them is "the" runtime: what started as the goal, Minecraft on the Xbox Series runtime, is now that
  runtime's goal, one among several.
- **Hosts** run an image: the browser page (`web/browser/`, WebGPU) and Node (`web/run-node.mjs`, a null GPU).

## The runtimes

| Runtime | Base | Its files | Runs | Next | Its goal |
|---|---|---|---|---|---|
| Xbox Series | `base/xbox-series:1` | `rt/gdk/`, `rt/xbox-series/` | Doom (D3D12.X on WebGPU, XAudio2, GameInput, saves), XCL's console test app 50/50 | the rungs in [status.md](status.md#xbox-series) | Minecraft (Bedrock), the Xbox Series build |
| Windows x64 | `base/windows-x64:1` | `rt/windows/`, `rt/gdk/`, `rt/windows-x64/` | Stockfish 19, Microsoft's SimpleTriangleDesktop and SimplePBR, Desire | ezEngine's samples on Direct3D 11 ([ezengine.md](ezengine.md)) | desktop D3D11 and D3D12 titles; Skyrim Special Edition |
| Windows x86 | `base/windows-x86:1` | `rt/windows/`, `rt/windows-x86/` | Narbacular Drop, playable; Tag: The Power of Paint, played through level 3 (Direct3D 9 shaders as WGSL, D3DX's effects, FMOD Ex) | Medal of Honor: Allied Assault's demo, an OpenGL game on id Tech 3 ([mohaa.md](mohaa.md)) | 32-bit Direct3D 9 games of the 2000s |
| Linux x64 | `base/linux-x64:1` | `rt/linux-x64/` | fastfetch 2.71.0; neofetch 7.1.0 on bash and busybox, its processes forked and executed; cowsay on perl 5.44 ([fastfetch.md](fastfetch.md), [neofetch.md](neofetch.md), [cowsay.md](cowsay.md)) | threads, signals, a file system that can be written | statically linked command-line programs |
| Microvm x64 | `base/microvm-x64:1` | `rt/microvm-x64/` | Linux 6.18 and busybox lifted, an image: `/init`'s programs as on QEMU, a shell to type into, in Node and the page ([linux.md](linux.md)); a virtio disk; a network in Node, and in the page through the computer serving it ([player.md](player.md#the-network)) | the steps in [status.md](status.md#microvm-x64) | Linux itself, lifted, and its programs |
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
8. **Finished work is folded.** When a milestone's story, a done row or an ended research spike is no longer needed
   to work on the code, and what is true now is written elsewhere, its text leaves the tree and a record in
   [folded.md](folded.md) keeps what was learned and the commit that has it in full (`tests/run.sh folded` checks
   the records and the links to them). Anything under way, next or not built stays.

## Now (2026-11-27)

| # | Milestone | State |
|---|---|---|
| A1 to A5, T0 to T6, L0 to L4, N0 to N3, D0 to D5, M0 to M3 | the runtimes apart (a folder and a base each, one list of a runtime's files, recipes for every base, CI, `reuse lint`); Tag: The Power of Paint played by hand through level 3; Linux x64 with fastfetch and neofetch; Desire played by hand; MOHAA's demo in Chrome with its sound | done ([tag.md](tag.md#progress), [fastfetch.md](fastfetch.md#progress), [neofetch.md](neofetch.md#progress), [desire.md](desire.md#progress), [mohaa.md](mohaa.md#progress); [folded](folded.md#plan-now-first-milestones)) |
| M4 | MOHAA's demo playable by hand: the docs and how to play it are done; playing it by hand on a real GPU is still to do | under way ([mohaa.md](mohaa.md#play-it)) |
| B0, B1, K0 to K17, P0 to P4 | development on boat.dev sandboxes (experimental); the changelog on GitHub Pages; Linux 6.18 and its programs lifted on the Microvm x64 runtime (a disk, a network, programs lifted when they first run, its state in a file in Node and the page, the demo image); apps by name (`pisco install`, a store, a registry) | done ([dev-machines.md](dev-machines.md), [changelog/README.md](../changelog/README.md), [linux.md](linux.md#progress), [player.md](player.md#the-apps-state-version-2), [spec/distribution.md](spec/distribution.md); [folded](folded.md#plan-now-machine-and-store)) |
| P5 to P11 | apps for someone without the repository, on GitHub alone ([images.md](images.md#installing-pisco), [spec/distribution.md](spec/distribution.md#installing-an-app)): releases of `pisco` 0.2.0 with its kit (Linux and macOS, x86-64 and arm64; `packaging/install.sh`), the toolchain fetched by URL and sha256 when a build first needs it (`packaging/toolchain.lock`), the official images on ghcr.io (`packaging/registry.toml`, `tools/publish.sh`), `pisco install` that pulls what this repository builds and builds the rest, inputs fetched from their publishers (`url`, `size`; Tag and Narbacular Drop from DigiPen), listed sources (`sources.toml`), a catalogue on GitHub Pages (`tools/catalogue.mjs`) | done, unpublished: the workflows ran as dry runs; the owner cuts the first release ([images.md](images.md#cutting-a-release)) |
| P12 | an experimental release whose run host needs no Node: `web/run-node.mjs` compiled by Bun 1.4.5 (`tools/build-host.sh`, the four on one runner) into the kit's `bin/pisco-host`, which `pisco run` uses; tags `v<version>-bun.<n>`, prereleases beside the stable release ([images.md](images.md#the-experimental-bun-host)). Not for `base/microvm-x64` | done, unpublished, highly experimental: measured once (2026-12-03), then left out of the tests because Bun moves; the owner cuts it |
| U0, U1 | PISCO on a person's computer: a build a page can follow (`pisco install --json`), `pisco serve` on `127.0.0.1:7472` with its API ([spec/local.md](spec/local.md)), installs cancelled safely, `pisco open` on that one port (saves kept between runs); every installer a recipe's steps take apart read inside `pisco` (Inno Setup and cabinets by the `inno` and `cab` crates, as innoextract and cabextract give them), so no extractor is left to the person | done, unpublished: `tests/run.sh store`; on the four machines by `release.yml`'s `installers` job (tags and by hand) |
| W0 to W2, X0, R0, LP, AR0, S0 to S6 (the state research), RN1, ST0, EZ0, EZ1, DX0, DX1, SH0, SH1, MEM0 to MEM3 | the page over plain files, the player's messages, `pisco open` without Node; a build in the page measured; recipes for Stockfish, the PS5 demo and Daggerfall; the lifter's bodies in parts; the Android and state-as-a-file research; React Native on Hermes; a Steam game as an input; ezEngine's census and MeshRenderSample started as wasm64, Direct3D 11's fixtures and device, DXBC to WGSL; memory past 4 GiB | done (on their pages: [player.md](player.md), [images.md](images.md), [research/builder-in-the-page.md](research/builder-in-the-page.md), [react-native.md](react-native.md), [research/android-runtime.md](research/android-runtime.md), [research/steam.md](research/steam.md), [ezengine.md](ezengine.md#progress), [memory.md](memory.md); [folded](folded.md#plan-now-later-done)) |
| C1 | the sources of what we publish: every part of the official images, its licence (SPDX) and its exact source, once in `parts.toml`, checked against the build scripts (`tests/run.sh spec`), on the images as OCI annotations and in the catalogue; `tools/publish.sh` refuses an app without them ([spec/catalogue.md](spec/catalogue.md#parts)) | done, unpublished: the next release's images carry them |
| C3 | the catalogue's format written down (`index.json` schema 1 and a JSON Schema, [spec/catalogue.md](spec/catalogue.md)), and what a store needs added: a listing beside each recipe for a person (`listing.toml`, all 18; three apps with no recipe yet), `needs_gpu` and the level apart (derived), what a click fetches, the first picture's time, a poster and a recording (measured by `tools/publish.sh` per release); its home moved to `https://pisco.rccpr.tech/catalogue/`, GitHub Pages' frozen for 0.2.x | done, unpublished: the first measurements come with the next release |
| V0, E0 | Montezuma's Revenge, the first apps that are not x86: censuses, oracles (Stella, atari800) and recipes for the Atari 2600's and the Atari 800XL's versions | under way: the 2600's done but for its sound against Stella's; the 800XL's census says the runtime can be its OS, its oracle is not settled ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| V1 | a 6502 in the lifter, shared by both: cycles counted, banks, indirect jumps, interrupts | under way ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| V2 to V6 | an eighth runtime, the Atari 2600 (`rt/atari-2600`, `base/atari-2600`): the RAM as Stella's, the TIA's pixels and sound, the joystick, an image, played by hand | under way: Montezuma plays in Node and Chrome, its RAM and picture Stella's at every frame, its session through `pisco run` (`tests/run.sh montezuma2600`; [montezumas-revenge.md](montezumas-revenge.md#progress)) |
| E2 to E6 | a ninth runtime, the Atari 800XL (`rt/atari-800xl`, `base/atari-800xl`): the OS's work done by the runtime, ANTIC, GTIA, POKEY, an image, played by hand | under way: Montezuma starts and draws in Node and Chrome, not checked against an oracle yet ([montezumas-revenge.md](montezumas-revenge.md#milestones)) |
| C0, C2 | the site on Cloudflare ([cloud/](../cloud/README.md), a pnpm workspace of its own): one Worker at pisco.rccpr.tech serving the pages and an R2 bucket's `/images/`, `/files/`, `/play/`, `/media/`, cross-origin isolated, with ranges and gzip copies (C0); apps that run from a link, the catalogue's page at `/` (C2) | done, deployed: the site moved from its placeholder to pisco.rccpr.tech on 2026-12-04, and a merge to `main` deploys it ([cloud/README.md](../cloud/README.md#deploying)); C2 was checked locally first (Doom and fastfetch from the Worker in miniflare, in headless Chrome: Doom's click 11.6 MB sent of 31.3 MB read) |
| S0 to S4 | the store's frontend ([cloud/apps/store/](../cloud/apps/store/PLAN.md), Effect UI): the frame with the logo, light and dark; the catalogue (`/apps`: search, filters kept in the address) and a page for each app, made at build time from the catalogue's `index.json` and then hydrated; the player in the app's page and on the home page, spoken to by its messages ([player.md](player.md)); "Do you have the file?" (`/check`: a person's file named by its sha256, read in a worker, never sent); "Get PISCO" (`/get`: the lines of the newest release, and a PISCO already running on the computer, found at `127.0.0.1:7472`) | done, on https://pisco.rccpr.tech (the pages put by `catalogue.yml` with each catalogue): `pnpm test` in `cloud/`; S5 (the library) is next |
| X1 | building in the page (rung 3): a clang and wasm-ld for the page from wasi-sdk's own LLVM (the same objects as `pisco build`), the bases' runtime objects and wasi-libc published beside the images, the two generated tables in JavaScript, `/build?where=web` as the mocks draw it; an estimate of 2 to 3 weeks ([research/builder-in-the-page.md](research/builder-in-the-page.md#recommendation)) | backlog (the owner, 2026-12-04): its first step, the lifter's bodies in parts, is done (LP) |
| TC0 | touch controls, a tracer bullet from a listing to a phone's screen: an experimental `[touch]` in an app's listing names the gamepad's controls it uses (Doom: two sticks, Fire, Use, Run, Menu; [spec/catalogue.md](spec/catalogue.md#touch)), the catalogue's `play` link carries them, and the player draws them on a touchscreen as the app's gamepad (`web/browser/touch.js`, [player.md](player.md#touch)); for a phone's browser, the memory's maximum falls back from 4 GiB and sound starts when a finger lifts | done: Doom plays by touch in headless Chrome with touch emulation (`tests/run.sh doominput`), and by hand on an iPhone (iOS 26.7, Chrome for iOS: 57 to 59 frames a second, sound, 4 GiB accepted, 2026-12-05). Open: a hidden page loses its GPU device and the picture stops; the site's own play link (`cloud/`) does not pass `touch` yet; an Android phone not tried |
| ST1 | a publisher lets owners run PISCO's build without building: their depot on Steam (B2), or the site serving it after a sign-in with Steam and their ownership check (B1) ([research/steam.md](research/steam.md#b-a-publishers-opt-in-designed-not-built)) | designed, not built: waits for a publisher, and on a stable host interface |
| L0 to L5 | PISCO Play, a launcher for games ([launcher/](../launcher/README.md)): a second client of the catalogue, the local API and the player's messages; its pages (`cloud/apps/launcher`, Effect UI) served by `pisco serve` at `/launcher/`, the parts the store's library (S5) shares in `cloud/packages/local`, an Electron window (`launcher/shell`) with `pisco://`, `pisco launcher` without it; the store's "Play on this computer" | proof of concept, done here ([research/launcher.md](research/launcher.md)): Doom from one click in the window (`pisco://play/doom` to its first picture), an install with its steps, a cancel; the AppImage runs. Not checked: the `.dmg`, a Mac, a controller |
| DX2 | Direct3D 11's compute: `Dispatch` on `L_DISPATCH`, which the back end now runs; structured buffers and unordered access views bound from tables ([ezengine.md](ezengine.md#compute-and-structured-buffers-dx2-first-part)) | first part done: the compute fixture's 64 items and sum in Chrome are Wine's. Second part done: `GenerateMips`, cleared unordered access views, arrays and cubes as targets, 4-sample multisampling, queries without waiting, the `Get` methods; the `textures` and `msaa` fixtures in Chrome 0 % of pixels more than 2 levels from Wine's. Left: deferred contexts, geometry shaders (refused) |
