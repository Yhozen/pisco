# Building in the page (X1 and the store's S6)

Rung 3 of [design/store.md](design/store.md#rung-3-nothing-installed-your-own-file): a person drops their own
installer on the store, the browser tab builds the app with nothing installed, keeps it, and plays it with the same
player. X0 measured that it could ([folded.md](folded.md#builder-x0)); X1 (BP1 to BP5) built the engine's part and
the store's S6 (BP6) the page's. The store's S6 is not the state research's S6
([folded.md](folded.md#state-as-a-file-s0)).

Status (2026-12-09): done, BP0 to BP7, but for Safari and a real laptop (the owner's). The story of each step is
folded: [BP1](folded.md#bp1-pisco-in-phases) (`pisco` in phases, `pisco gen`, `pisco` and the lifter for
WebAssembly), [BP2](folded.md#bp2-builder-in-a-page) (`web/builder/`), [BP3](folded.md#bp3-published-per-release)
(published per release), [BP4](folded.md#bp4-clang-wasm) (`clang-wasm-895aa2c`, the manifest digest of `pisco build`),
[BP5](folded.md#bp5-player-from-opfs) (the player from OPFS) and [BP6](folded.md#bp6-store-s6) (`/build?where=web`).
BP7, the other bases and browsers, is the [results](#results) below; what is left is [after them](#what-is-left).

What the owner decided: rung 3 is offered as "an experiment", for about 30 MB fetched once (measured: 25,712,374
bytes with gzip), 1 to 2 GiB of memory while it builds, and minutes for a game. It is not for phones. BP7's
measurements contradicted the memory ([results](#results)), so the store now says "Up to 7 GB of memory while it
builds: about 2.5 GB for a small app, more for a large game" in its place; the owner should confirm it.

## Where it lives

| What | Where | Checked by |
|---|---|---|
| a build in phases, each tool's job answered for the tab | `crates/pisco/src/page.rs`, `runner.rs`, `native.rs`; `pisco page <phase>` | `tests/run.sh pagebuild` |
| the generated C | `pisco gen` (`crates/pisco/src/gen.rs`) | `tests/run.sh gen` |
| the builder | `web/builder/` (`build.mjs`, `compile.mjs`, `clang-worker.mjs`, `wasi.mjs`, `opfs.mjs`, `drive.mjs`; `node.mjs` for Node) | `tests/run.sh pagebuild` |
| the compiler | `clang-wasm-895aa2c` (`tools/build-clang-wasm.sh`, `tools/clang-wasm/`, `.github/workflows/clang-wasm.yml`), pinned in `packaging/toolchain.lock` | `tools/clang-wasm/check.sh`, `pagebuild` |
| the bundle | `tools/builder-bundle.sh`; `release.yml` and `publish.yml`'s jobs `builder`; `tools/in-tab.mjs` | the workflows' dry runs |
| the player from OPFS | `web/image.mjs`'s `opfsSource`, `?app=<n>&from=opfs` | `tests/run.sh opfsplay` |
| the store's side | `cloud/packages/local/src/TabBuild.ts`, `kept.ts`, `probe.ts`; the store's `/build?where=web` | `pnpm test` in `cloud/`, `tests/run.sh storetab` |
| a build in headless Chrome, or in Firefox and WebKit | `tools/build-chrome.mjs`, `tools/build-browser.mjs` | by hand |

The contract: what is kept in OPFS, `builder.json` and `/files/sha256/` are in
[spec/image.md](spec/image.md#the-builder-in-a-page); the catalogue's `builder` and `in_tab` in
[spec/catalogue.md](spec/catalogue.md); the events in [spec/local.md](spec/local.md).

## What is decided

- **The page runs `pisco` itself.** `pisco` and the lifter are built for `wasm32-wasip1` and run on
  `browser_wasi_shim` over a kit held in memory: `bases/`, `rt/`, `apis/i686`, `kit.json`, and the recipes the page
  can build, as they are at the release's tag. What runs a tool (the lifter, clang, the link) goes through one
  boundary, so the tab's JavaScript runs those in workers. The memory's file system is case-sensitive, as Linux is.
- **The generated C in Rust:** `pisco gen imports|recipe|lifter-options`. A native build needs no python3.
- **The runtime is compiled in the page**, once (about 15 s), and kept in OPFS by `compile_cached`'s key, which is
  stable there (the root is always `/pisco`). No runtime objects are published.
- **Linking as the driver does.** The tab runs `clang -###` in its own clang (nothing is run by it), and runs the
  `wasm-ld` line it prints. The native build keeps the driver.
- **The compiler** is clang and lld for WebAssembly built from wasi-sdk 34's LLVM (`895aa2c896ad`), whose
  `--version` reads as wasi-sdk's: the page's manifest digest is `pisco build`'s. YoWASP's clang (`COMPILER=yowasp`)
  stays for development; its images differ in `build.clang` and `build.lift`.
- **Published per release, by content:** each part a blob at `/files/sha256/<hex>` (immutable, kept once, with a
  gzip copy), listed by `/play/<v>/builder.json`. The site and `pisco serve` send wasm there as `application/wasm`,
  so a module can be compiled as it arrives and its code kept.
- **The builder lives with the player**, in `web/builder/` (plain JavaScript), served under `/play/<v>/builder/`.
  The store reaches it through `TabBuild` in `@pisco-cloud/local`.
- **Its events are `pisco`'s `InstallEvent`s** ([spec/local.md](spec/local.md)), ending with `job`: the store's
  `BuildSteps` and `BuildProgress` draw them as they are, a kept piece as `step-done cached`.
- **Kept in this origin's OPFS**, apart from the player's saves (`pisco/`): `pisco-build/toolchain/`,
  `inputs/sha256/`, `cache/`, `images/<app>/<v>/` and `files/sha256/` (as served), `jobs/`. Written whole, then
  closed and moved to its name; one build at a time (the Web Lock `pisco-build`); `navigator.storage.persist()` asked
  when a build starts, and not waited for: Firefox asks the person, and its answer can be never. Until the browser
  grants it, OPFS data (the bundle, the cache, the apps built) can be evicted when storage runs short, and an evicted
  image ends the player with 125.
- **The player reads an image from OPFS** with `?app=<n>&from=opfs`.
- **The apps it builds:** a recipe of pinned, dropped files on a base the bundle has, with no `[warmup]`, no
  `[shaders] translate` or `pipelines`, no `width = "wasm64"`, no `copy` steps and no folder or Steam-only input
  (`tools/in-tab.mjs`): Narbacular Drop, Tag, MOHAA's demo, Stockfish, both Montezuma's Revenges and the PS5 demo.
  Prey's demo fits the rules and is left out by name: its build is too large for a tab ([prey-demo.md](prey-demo.md)).
  The catalogue derives it as a top-level `in_tab` per app. hello32 is built by the tests as a fixture, its input
  given by the test, outside this rule.
- **No input is fetched by the page:** DigiPen's URLs are `http` (an `https` page cannot fetch them), and GitHub's
  release files send no CORS headers. The person drops every input.
- **What the store says it takes**, before a build: the bundle's bytes (the catalogue's `builder.bytes`), "Up to
  7 GB of memory while it builds: about 2.5 GB for a small app, more for a large game", the minutes (the listing's
  `[build] seconds` times BP4's ratio), the tab kept open, the app kept in this browser only unless the browser needs
  the space. The memory is the whole browser's peak in Chrome with 3 compilers (2.4 to 2.5 GB for hello32, the PS5
  demo and the 2600's Montezuma's Revenge, 4.8 GB for Tag, 6.9 GB for Stockfish); a machine of 5 or more cores runs 4
  compilers, so it can be higher there. It replaces the owner's "1 to 2 GiB", which the measurements contradicted;
  the owner should confirm it.
- **A browser builds** when it is cross-origin isolated, has workers, OPFS files it can write (`createWritable`) and
  move (`FileSystemFileHandle.move`), and is not a phone (a coarse pointer and a window under 48rem): `canBuildHere`
  in `TabBuild.ts`. Elsewhere the store says so in one sentence and offers Get PISCO.

## The jobs

`pisco page <phase> <request.json>`, the phase one of `prepare`, `lift`, `compile`, `link`, `pack`. The request:

```json
{ "root": "/pisco", "recipe": "/pisco/recipes/hello32", "inputs": { "program": "/pisco-build/inputs/sha256/<hex>" },
  "cache": "/pisco-build/cache", "out": "/pisco-build/images/hello32/<v>",
  "tools": { "clang": "/wasi-sdk/bin/clang", "lifter": "/bin/lifter",
             "clang_version": "<clang --version's first line>" } }
```

Every input of the recipe is given by its id. `clang_version` answers the build's `clang --version` (in every key
and in the config). The answer, on stdout:

```json
{ "phase": "compile", "next": "link", "app": "hello32", "manifest": null,
  "progress": [ { "step": "system", "done": 0, "of": 31 } ],
  "jobs": [ { "id": 0, "phase": "compile", "tool": "clang", "what": "app.c", "argv": ["/wasi-sdk/bin/clang", "..."],
              "cwd": "/pisco-build/cache/lift/<key>.tmp1", "env": {}, "inputs": ["..."], "outputs": ["..."],
              "log": null, "then": [ { "rename": ["<from>", "<to>"] }, { "touch": "<file>" } ] } ] }
```

The caller runs every job (those of one phase may run side by side), writes its stdout then its stderr to `log` when
there is one, and after it succeeds does its `then` steps in order; a job that fails stops the build. Then it asks for
`next`. `tool` is `lifter`, `clang` or `wasm-ld`; a `clang` job without `-c` is a link: the caller runs `clang -###`
with the same arguments and runs the wasm-ld line it prints. `pack` writes the image and answers its `manifest`, with
`next` null. Each phase does again what the earlier ones did, finding it in the cache (the extraction, the lift, the
objects): asking for a phase whose earlier jobs have not run is an error. A phase may give jobs of a later one (a
stopped build's lifted C is compiled from the lift on); `cwd` and every path are the request's. The page refuses
what it does not build (above): `[warmup]`, `[shaders] translate` and `pipelines`, wasm64, copy steps, folder inputs, a machine's or
React Native's base, and under WASI a Linux base (its drive has links; WASI's `symlink` is not in the shim).

- `progress`: for each batch of a step's jobs, the pieces already done (kept) and of how many, as natively the step's
  first `progress` event says (the runtime's objects; the generated C is not counted in it).
- `cwd` null: the job has no folder of its own (the runtime's objects, the generated C, the link); run it at `root`.
- `inputs` names a job's main files only (the C it compiles, the objects it links), not the headers, the sysroot or
  the libraries: it says what must be written before the job, not all it reads.
- `env` maps names to values; a value null means the variable is unset for the job.

## The events

A build's events are `InstallEvent`s (`cloud/packages/local/src/events.ts`), each with `t`, the seconds since it
began, in this order:

| Event | When |
|---|---|
| `start` | `command: "build"`, `what` (the app), `pisco` (the bundle's version) |
| `step` `compiler`, `progress` (`bytes`, `total`), `step-done` | the bundle's parts read from `toolchain/`, or fetched and kept there; `cached` when none was fetched |
| `step` `check`, `step-done` | each input hashed and kept in `inputs/sha256/` |
| `step` `unpack`, `step-done` | `pisco page prepare`; `cached` when nothing new was extracted |
| `step` `read` (`program`), `step-done` | the lifter; `cached` when the lift was kept |
| `step` `compile`, `progress` (`done`, `of`), `step-done` | the lifted C, a piece at a time; the first `progress` counts the kept pieces as done; `cached` when all were |
| `step` `system`, `progress`, `step-done` | the runtime and the generated C; the first `progress` counts the kept objects as done (`pisco page`'s `progress`); `cached` when all were kept |
| `step` `pack`, `step-done` | the link, the image written, kept in OPFS |
| `log` | what `pisco` says (once, though each phase says it again), and a compiler's output (`stderr: true`) |
| `built` | `app`, `image` (`images/<app>/<v>`), `manifest`, `seconds` |
| `done` | `app`, `dir` (as `image`), `manifest`; every compiler has ended before it |
| `error` | `message`; the open step ends with `failed: true` |
| `cancelled` | on a stop (`{ stop: true }`): `id`, `app`, `removed: []`, `kept: []`, as the server says it (the open step goes back to waiting; no `step-done`); what was done stays in OPFS |
| `job` | always last: `id`, `app`, `state` `done`, `failed` or `cancelled` |

## The bundle

`tools/builder-bundle.sh <out> [<app>...]` writes it as the site publishes it
([spec/image.md](spec/image.md#the-builder-in-a-page)): `<out>/play/<v>/builder.json`, and each part at
`<out>/files/sha256/<hex>`, found from `builder.json`'s address as `../../files/sha256/<hex>`.

```json
{ "schema": 1, "pisco": "0.4.0", "compiler": "clang-wasm",
  "clang_version": "clang version 23.1.0-wasi-sdk (https://github.com/llvm/llvm-project 895aa2c8…)",
  "apps": [ { "name": "hello32", "inputs": [ { "id": "program", "sha256": [] } ] } ],
  "parts": { "pisco": { "sha256": "<hex>", "size": 2579456 }, "lifter": {}, "kit": {}, "sysroot": {}, "clang": {},
             "licenses": {} } }
```

`clang_version` is the line the build gives `pisco page` (in every lift key and in the config); the compilers check
that theirs says the same. A `builder.json` without `compiler` is YoWASP's (`clang.js`, `clang.core*` and
`clang.resources` in place of `clang`). The parts, raw and with gzip -9: `pisco` (`pisco.wasm`) 2.6 and 0.9 MB,
`lifter` 2.1 and 0.6, `kit` (a tar of `bases/`, `rt/`, `apis/i686/`, `kit.json` and `recipes/<app>/`) 7.2 and 1.8,
`sysroot` (a tar of wasi-sdk 34's `wasm32-wasip1-threads` C headers, `crt1-command.o`, `libc.a`, `libm.a`,
`libpthread.a`, `libsetjmp.a`, compiler-rt's builtins, `bin/clang.cfg` and clang's own headers, at wasi-sdk's own
paths) 12.5 and 2.0, `clang` 67.2 and 20.2: 91,557,132 bytes in all, 25,712,374 as the site sends them with gzip
(this commit's bundle; the catalogue's `builder.bytes`). `licenses` is not fetched by a build.

## Results

Measured on 2026-12-09 on one machine: 4 logical CPUs, 8 GiB, Linux, shared with other work (another session's
Chrome ran beside some of the builds, so times vary by a quarter or so). Every build from nothing: an empty
`pisco build` cache natively (`--cache` of its own), a new browser profile in the tab. The tab is
`/play/<v>/builder/` from `tools/web-export.mjs`'s tree (the builder of this commit, clang-wasm, 3 compilers), served
by `tools/serve.mjs` from the machine; `tools/build-chrome.mjs` drives Chrome, `tools/build-browser.mjs` Firefox.
Each input is its recipe's, fetched from its `url` and checked by its sha256, unless the row says otherwise.

| App (base) | Input | `pisco build` | Chrome 158 | Firefox 157 | Manifest in the tab |
|---|---|---|---|---|---|
| hello32 (windows-x86) | the tests' `hello.exe` | 5.4 s | 15.8 s; 723 / 2,286 MiB | 17.4 s; 878 / 1,569 MiB; played from OPFS, 7 checks pass | `sha256:a1bf5778…`, `pisco build`'s, in both |
| Narbacular Drop (windows-x86) | DigiPen's installer | 121.8 s (BP4) | 166.3 s; 1,359 / 2,568 MiB (BP4) | not run | `sha256:86648327…`, `pisco build`'s (BP4) |
| Tag (windows-x86) | DigiPen's installer | 648.2 s (its 16 pieces 621.6 s) | 601.7 s (compile 550.5 s); 3,436 / 4,536 MiB | 579.5 s (compile 518.1 s); 2,715 / 3,294 MiB | `sha256:703c0a76…`, `pisco build`'s, in both |
| MOHAA's demo (windows-x86) | its recipe has no `url`: not fetched | not run | not yet | not yet | not built |
| Stockfish 19 (windows-x64) | the project's GitHub release | 1,186.8 s (its 8 pieces 1,174.4 s) | 1,109.3 s (compile 1,073.7 s); 5,851 / 6,545 MiB | not run | `sha256:03165042…`, `pisco build`'s |
| Montezuma's Revenge (atari-2600) | Farama's ale-py 0.12.1 wheel from PyPI, the recipe's `where` (it has no `url`) | 30.1 s | 41.6 s; 728 / 2,295 MiB | 44.3 s; 1,052 / 1,627 MiB | `sha256:298020e5…`, `pisco build`'s, in both |
| Montezuma's Revenge (atari-800xl) | its recipe has no `url`: not fetched | not run | not yet | not yet | not built |
| PS5 raymarch demo 1.4 (ps5) | its author's GitHub release | 4.3 s | 15.9 s; 824 / 2,402 MiB | 16.2 s; 1,292 / 1,869 MiB | `sha256:e788b7e0…`, `pisco build`'s, in both |

The tab's times are the build's own (`built`'s `seconds`, from the page's start, the bundle read included). Memory is
the peak resident size sampled from `/proc`: in Chrome, the renderer that holds the page and its workers, then all
of Chrome; in Firefox, its largest process, then all of them. Each build fetched the whole bundle, 91,557,132 bytes
from the machine's server; the site sends the same parts as 25,712,374 bytes with gzip (the catalogue's
`builder.bytes` for this bundle). A kept bundle is read from OPFS (`step-done cached`).

What the numbers say:

- **Every app built in a tab has `pisco build`'s manifest digest**, in Chrome and in Firefox: the bases
  `windows-x64`, `ps5` and `atari-2600` needed nothing the bundle did not carry. `atari-800xl` and the Wise and
  InstallShield readers (MOHAA's demo) are untried in a tab: no input could be fetched.
- **A game with large pieces took about as long in the tab as natively** (Tag, Stockfish). An explanation, not
  measured: both wait on their largest pieces, each compiled by one clang alone. Small apps took 10 to 12 s more in
  Chrome and 12 to 14 s more in Firefox (Montezuma's Revenge 44.3 s against 30.1 s): the bundle read, its modules
  compiled, the runtime's objects (once; kept after).
- **Memory is not 1 to 2 GiB for every app.** Three compilers on Stockfish's pieces (145 MB of C) held 5.7 GiB in the
  renderer and 6.9 GB in all of Chrome, and Tag 3.4 GiB and 4.8 GB, on a machine of 8 GiB. The store said "1 to 2 GB"
  before every build; it now says "Up to 7 GB of memory while it builds: about 2.5 GB for a small app, more for a
  large game" ([above](#what-is-decided)). A machine of 5 or more cores runs 4 compilers, and can need more.

Other browsers (`tools/build-browser.mjs`'s probe, and the store's `/build?where=web` opened in each):

| Browser | Cross-origin isolated | OPFS `createWritable` / `move` | Module worker writes, moves, reads; Web Locks | The store's check | hello32 built and played from OPFS |
|---|---|---|---|---|---|
| Chrome 158 (headless, Linux) | yes | yes / yes | yes; yes | builds | yes (`tests/run.sh pagebuild`, `storetab`) |
| Firefox 157 (Playwright's, headless, Linux) | yes | yes / yes | yes; yes | builds | yes, 7 checks pass (WebGPU absent: hello32 needs none) |
| Firefox with `createWritable` or `move` taken away | | no | | "This browser cannot build apps here", Get PISCO | |
| Playwright's WebKit (`webkit-2370`, Linux) | did not start: the system lacks `libicu74`, `libflite1`, `libavif16`, `libjpeg-turbo8`, `libmanette-0.2-0`, `libenchant-2-2`, `libsecret-1-0`, `libhyphen0`, `gstreamer1.0-libav`; not installed system-wide, so skipped | | | | |
| Safari on a Mac, on an iPhone | left for the owner's Mac ([below](#what-is-left)) | | | | |

Found and fixed in Firefox: `navigator.storage.persist()` asks the person there, and its promise stays pending
until they answer. The builder's page and the store's `TabBuild` waited for it, so in Firefox a build did not
start; now it is asked and not waited for (`TabBuild.test.ts` holds it pending). The store's sentence for a browser
that cannot build now names Firefox beside Chrome and Edge.

Found and fixed in the store: `TabBuild` read `builder.json`'s `apps[].inputs` as strings, BP2's form, and refused
the bundle BP3 publishes (`{ id, sha256 }`, as [spec/image.md](spec/image.md#the-builder-in-a-page) says) with
"The builder could not be read from this site". It reads both now. `tests/run.sh storetab` found it: the store's run
from `/check` to playing, over a site made as a release publishes one (the bundle, the pages, the catalogue with
`builder`). It builds hello32 only: about 33 s for the whole step here, the bundle and the catalogue made and the
store's server started, of which 22 s from `/check` opened to the player's exit. The store's development server
now sends the site's isolation headers with the pages it renders too (Vite sent them only with files), so a build in
a tab works there. `tools/serve.mjs` now answers `<name>` with `<name>.html`, as the site does, so the store's built
pages can be served from the same tree as the builder (the Safari steps below).

## What is left

- **Safari, on the owner's Mac (a real laptop) and an iPhone.** The trees are made on Linux, where the bundle and
  hello32 build (llvm-mingw for x86_64 Linux, `lld-link` for `i686-pc-windows-msvc`, GNU tar), and copied to the Mac,
  which only serves them with Node and opens Safari. On Linux, in a checkout of this commit, after
  `tools/setup-toolchain.sh` (wasi, clang-wasm, mingw) and `pnpm install` in `cloud/`:

  ```sh
  cargo build --release -p pisco -p pisco-lifter
  (cd fixtures/hello && cargo build --release --target i686-pc-windows-msvc)
  tools/builder-bundle.sh out/bp7 && node tools/web-export.mjs out/bp7
  mkdir -p out/bp7-in && cp fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe out/bp7-in/
  curl -fLo out/bp7-in/Tag_setup.exe http://downloads.digipen.edu/arcade/downloads/043/Tag_setup.exe
  sha256sum out/bp7-in/Tag_setup.exe   # recipes/tag/recipe.toml's: bb69d916...
  tests/run.sh storetab                # leaves out/storetab/site: the bundle, the pages, the catalogue, hello.exe
  # the store's pages, made from that site's catalogue, put into the same tree (the build asks GitHub for the release)
  node tools/serve.mjs 8001 out/storetab/site & s=$!
  (cd cloud/apps/store && PISCO_SITE=http://127.0.0.1:8001 pnpm exec vp build)
  cp -r cloud/apps/store/dist/. out/storetab/site/
  kill $s
  ```

  Copy `out/bp7`, `out/bp7-in` and `out/storetab/site` to the same paths in a checkout of this commit on the Mac
  (for example `rsync -a out/bp7 out/bp7-in out/storetab <mac>:<checkout>/out/`). On the Mac, Node alone:
  `node tools/serve.mjs 8000 out/bp7 web out/bp7-in` and, in another terminal,
  `node tools/serve.mjs 8001 out/storetab/site`. Then in Safari:

  1. With the Web Inspector's console open:
     `http://127.0.0.1:8000/play/0.4.0/builder/?app=hello32&input=/files/1/hello.exe&auto=1`.
     Note the `BUILD` lines up to `job` (its `state`, `built`'s `seconds` and `manifest`, which should be
     `sha256:a1bf5778…` if `hello.exe` is the file of this machine's run), and the peak of "Safari Web Content" in
     Activity Monitor. If the page says it cannot build here, note what `crossOriginIsolated`,
     `'createWritable' in FileSystemFileHandle.prototype` and `'move' in FileSystemFileHandle.prototype` answer.
  2. Then `http://127.0.0.1:8000/play/0.4.0/?app=hello32&from=opfs&autostart=1`: hello32's 7 checks in the console.
  3. A game the same way: `app=tag&input=/files/1/Tag_setup.exe`; its manifest should be `sha256:703c0a76…`.
  4. The store's side: `http://127.0.0.1:8001/check`, and drop `out/storetab/site/files/e2e/hello.exe`: either "Build
     it in this tab (experiment)" builds it to Play, or `/build` says "This browser cannot build apps here".
  5. Optionally Playwright's WebKit on the Mac: `npx playwright install webkit`, then `node tools/build-browser.mjs
     webkit out/bp7 hello32 out/bp7-in/hello.exe` prints the probe and the time (the memory only on Linux).
  6. On the iPhone, once a release publishes the builder: the store's `/check` with a file it knows, and an app's page,
     show no "Build it in this tab" (a phone is not offered one). A page served over plain `http` from the Mac is not a
     secure context there, so the builder itself cannot be tried on the phone that way.

- **MOHAA's demo and the 800XL's Montezuma's Revenge in a tab**: their recipes have no `url`, so their inputs were
  not here. The Wise and InstallShield readers and the `atari-800xl` base are untried in a tab. With the files:
  `OUT=<dir> node tools/build-chrome.mjs out/bp7 mohaa mohaaspdemo.zip` against
  `pisco build recipes/mohaa --input installer=mohaaspdemo.zip`, and the same for `montezumas-revenge-800xl`.
- **What the store says of memory.** "Up to 7 GB of memory while it builds: about 2.5 GB for a small app, more for a
  large game" replaces the owner's "1 to 2 GiB", which the measurements contradicted; the owner should confirm it. A
  machine of 5 or more cores runs 4 compilers, so the figure can be higher there. Later: a figure per app, measured
  and kept in its listing as `[build] seconds` is, or a large piece compiled with fewer compilers beside it.
- **A game's build through the store**: `tests/run.sh storetab` builds hello32 only; the games were built through the
  builder's own page.
- **Reading by ranges from OPFS** is checked by BP5's measurement only: no image in the tests has a file over 64 MiB.
- **The whole cache is read from OPFS when a build starts**, and it grows with every app built (from BP2).
- **The builder's sweep of `.writing~` files** in another tab can remove a file the store is copying (from BP6).
- **WebKit on Linux** needs the system libraries above; the store's run end to end (`tools/store-tab-chrome.mjs`)
  drives Chrome only.

## Not in it

- Saving the result outside the browser (a ZIP or a folder, as AnyPS5 does).
- A tab's build handed to an installed PISCO.
- An input fetched by the page (no CORS).
- Phones.
- The lifter writing WebAssembly itself (8 to 12 weeks; [folded.md](folded.md#builder-x0)).
- brotli copies on the site.
- The macOS difference in case for Inno Setup's names: said, not fixed.
