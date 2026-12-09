# Building in the page: the plan (X1 and the store's S6)

Rung 3 of [design/store.md](design/store.md#rung-3-nothing-installed-your-own-file): a person drops their own
installer on the store, the browser tab builds the app with nothing installed, keeps it, and plays it with the same
player. X0 measured that it works ([research/builder-in-the-page.md](research/builder-in-the-page.md), and its
numbers in [folded.md](folded.md#builder-x0)): Narbacular Drop built in a Chrome tab in 515 s against 210 s natively,
hello32 in 8 s, 1.1 to 1.8 GiB of memory while building. The lifter's change it asked for first (LP) is done.

Status (2026-12-09): BP1 ([below](#bp1-pisco-in-phases-and-for-webassembly)), BP2 ([below](#bp2-the-builder-in-a-page)),
BP3 ([below](#bp3-published-per-release)), BP4 ([below](#bp4-the-compiler-of-pisco-builds-own-llvm): Narbacular Drop
built in Chrome with `pisco build`'s manifest digest), BP5 (the player from OPFS) and BP6 (the store's side,
[below](#bp6-the-stores-s6)) done; the others planned. X1 (BP1 to BP5) is the engine's part, the store's S6 (BP6)
the page's. The store's S6 is not the state research's S6
([folded.md](folded.md#state-as-a-file-s0)).

What the owner decided: rung 3 is offered as "an experiment", for about 30 MB fetched once, 1 to 2 GiB of memory
while it builds, and minutes for a game. It is not for phones.

## What changed since X0

Read against the code on 2026-12-08, the research page's recommendation needed these corrections:

1. **Extraction is Rust inside `pisco`** (`crates/pisco/src/installers.rs`: the `inno` and `cab` crates, our Wise,
   InstallShield and zip readers). X0's innoextract and cabextract for WASI are not needed.
2. **The same objects are not the same digest.** The image's config records clang's `--version` line (also in the
   lift key), `pisco`'s version when it read an Inno Setup installer or a cabinet (`build.tools`), the lifter's
   source hash (`kit.json`) and any `LIFTER_*` or `PISCO_TRACE_PC` setting; every object names its compiler in its
   `producers` section.
3. **The generated C is bash and python** (`tools/gen-imports.sh`, `tools/stdcall-sizes.sh`,
   `tools/recipe-gen.py`), which a page cannot run. `imports.gen.c` also needs llvm-mingw's stdcall sizes for every
   32-bit app (`apis/i686`, which a kit carries) and the exact order of `LC_ALL=C sort -u`.
4. **No recipe's `url` can be fetched by a page:** DigiPen's are `http` (an `https` page cannot fetch them), and
   GitHub's release files send no CORS headers. In the tab, the person drops every input.
5. **The player read images from the server only** (`web/image.mjs`, `web/browser/worker.js`); BP5 changed that.
6. **X0's compile times predate c669b2c3** (its `-mllvm` limits); they are measured again.
7. **The site sends gzip, not brotli:** the first fetch is about 30 MB, not 20.

## What is decided

- **The page runs `pisco` itself.** `pisco` and the lifter are built for `wasm32-wasip1` (their dependencies build
  for it) and run on `browser_wasi_shim` over a kit held in memory: `bases/`, `rt/`, `apis/i686`, `kit.json`, and
  the recipes the page can build, as they are at the release's tag. What runs a tool (the lifter, clang, the link)
  goes through one boundary, so the tab's JavaScript runs those in workers. The build's file-system code stays; the
  memory's file system is case-sensitive, as Linux is.
- **The generated C in Rust:** `pisco gen imports|recipe|lifter-options`, the same bytes as the three scripts, which
  it replaces. A native build then needs no python3.
- **The runtime is compiled in the page**, once (about 15 s), and kept in OPFS by `compile_cached`'s key, which is
  stable there (the root is always `/pisco`). No runtime objects are published.
- **Linking as the driver does.** The tab runs `clang -###` in its own clang (nothing is run by it), and runs the
  `wasm-ld` line it prints. The native build keeps the driver.
- **The compiler**, in two steps: YoWASP's clang (`@yowasp/clang`, pinned) while the page is built; for done, a
  clang and lld for WebAssembly built from wasi-sdk 34's LLVM (`895aa2c896ad`), with wasi-sdk's settings so that
  `--version` reads the same, pinned in `packaging/toolchain.lock`. The test: the page's manifest digest is
  `pisco build`'s. If a 32-bit host makes other code, the fallback is the same tree and config with another module,
  and the page says "built in this browser", not PISCO's own bytes.
- **Published per release, by content:** each part a blob at `/files/sha256/<hex>` (immutable, kept once, with a
  gzip copy), listed by `/play/<v>/builder.json`: `pisco.wasm`, `lifter.wasm`, the kit as a tar, clang and lld,
  and the C part of wasi-sdk 34's `wasm32-wasip1-threads` sysroot. The site and `pisco serve` send wasm there as
  `application/wasm`, so a module can be compiled as it arrives and its code kept.
- **The builder lives with the player**, in `web/builder/` (plain JavaScript), served under `/play/<v>/builder/`.
  The store reaches it through a service in `@pisco-cloud/local`.
- **Its events are `pisco`'s `InstallEvent`s** ([spec/local.md](spec/local.md)), ending with `job`: the store's
  `BuildSteps` and `BuildProgress` draw them as they are, a kept piece as `step-done cached`.
- **Kept in this origin's OPFS**, apart from the player's saves (`pisco/`): `pisco-build/toolchain/`,
  `inputs/sha256/`, `cache/`, `images/<app>/<v>/` and `files/sha256/` (as served), `jobs/`. Written whole, then
  closed; one build at a time (a Web Lock); `navigator.storage.persist()` asked when a build starts.
- **The player reads an image from OPFS** with `?app=<n>&from=opfs`.
- **The apps it builds:** a recipe of pinned, dropped files on a base the bundle has, with no `[warmup]`, no
  `[shaders] translate`, no `width = "wasm64"`, no `copy` steps and no folder or Steam-only input. First
  `windows-x86` (Narbacular Drop, Tag, MOHAA's demo), then Stockfish, Montezuma's Revenge and the PS5 demo. The
  catalogue derives it as a top-level `in_tab` per app (not `page`, which names a maker's web page in `get`).
  hello32 is built by the tests as a fixture, its input given by the test, outside this rule.

## The order

| # | What | Passes when |
|---|---|---|
| BP0 | this page; the research page folded; the links | `tests/run.sh folded spec` |
| BP1 | `pisco` in phases, the generated C in Rust, `pisco` and the lifter for `wasm32-wasip1` | `tests/run.sh build store images layout spec`; the layers and the configs (lifter hash and lift key aside) of Narbacular Drop, Tag and hello32 unchanged; `pisco page prepare` for hello32 under Node's WASI |
| BP2 | `web/builder/` with YoWASP's clang | `tests/run.sh pagebuild`: hello32 built in Node's WASI and in headless Chrome, its app layer and config (compiler aside) `pisco build`'s, its 7 checks pass; a stopped build goes on from its kept pieces; Stockfish's and the PS5 demo's lifted C the native lifter's |
| BP3 | the bundle made and published per release; the catalogue's `builder` and `in_tab`; the spec | the two workflows on a branch write a tree `pnpm put --dry-run` takes; the smoke test fetches `builder.json` and a wasm blob, isolated, as `application/wasm` |
| BP4 | clang and lld from `pisco build`'s own LLVM | Narbacular Drop built in headless Chrome has `pisco build`'s manifest digest, and hello32 in `tests/run.sh pagebuild`; the times against a native build measured again |
| BP5 | the player from OPFS | hello32 and Doom's first picture played from OPFS in headless Chrome |
| BP6 | the store's S6: `/build?where=web` | Scenes for every state; a Story; `pnpm test`; in headless Chrome, from `/check` to playing; screenshots |
| BP7 | the other bases; Firefox, Safari, a real laptop; the results | a table of apps and browsers, with numbers |

BP0 first. BP4 starts at once beside BP1: it needs nothing else, a try takes hours, and it decides done. Then BP2;
then BP3 and BP5 side by side; BP6 can start on a stand-in builder once BP2 fixes the worker's messages. One pull
request each; the spec changes with what it describes.

The cost, in a person's working days: BP0 1, BP1 6 to 9, BP2 5 to 6, BP3 3, BP4 5 to 8, BP5 2, BP6 6, BP7 3; 31 to
38 in all. X1 alone (BP1 to BP5) is 21 to 28 days, about 4 to 5 weeks, more than the 2 to 3 weeks first estimated:
X0 did not count the scripts in Rust, `pisco` itself on WASI, or a compiler built to match.

## BP1. `pisco` in phases, and for WebAssembly

- `pisco gen imports|recipe|lifter-options`. Like the scripts: `IMP(...)` lines sorted and made unique as raw text
  before they are rewritten (`gen-imports.sh`), names split at `@` as `stdcall-sizes.sh`'s awk does, `apis/i686`
  read through a callback that natively fills `out/apis/i686` with `llvm-nm` as today. A test compares its output
  with the scripts' for every recipe and `build-app.sh`'s fixtures; then `tools/build-app.sh` uses it, and the
  scripts leave `packaging/kit.toml` and `publish.yml`.
- `build.rs` in phases, each tool run through a `Runner`: `prepare` (the recipe, the inputs, extraction, `[files]`,
  the tree and its lock, the census, the lift's arguments), `lift`, `compile` (each job's command and output, kept
  ones left out), `link`, `pack`. Natively the `Runner` starts processes as now; `pisco page <phase>
  <request.json>` runs one phase and writes the jobs it needs, for the tab to run. `clang --version` comes through
  it too.
- `pisco` for `wasm32-wasip1`: its 13 uses of `std::os::unix`, `libc` and `kill` by target; clippy's
  `disallowed-methods` on the code `pisco page` runs (a process or a thread compiles for WASI and fails only when
  it runs).
- The lifter for `wasm32-wasip1`: its 256 MB stack set in `crates/lifter/build.rs` for that target alone;
  `capstone-sys` behind a default feature, `a64`, left off there (an AArch64 ELF is refused, saying so).
- Inno Setup's names that differ only in case make another tree on macOS than on Linux. The page follows Linux; a
  test keeps it so, and the difference on macOS is a known one.

Done (2026-12-08). What was measured:

- `pisco gen` (`crates/pisco/src/gen.rs`) writes the scripts' bytes: `tests/run.sh gen` takes the scripts from git
  and compares 226 files: every recipe's `recipe.gen.c` and lifter options, and 171 import tables (9 lifted folders,
  `tools/build-app.sh`'s fixtures among them, with each of the 13 bases' runtimes; each recipe's runtime with a 32-bit
  and a 64-bit one). The one difference is the generator's name in `recipe.gen.c`'s
  first line, a comment. The kit's `apis/i686` made in Rust is the script's (458 files, `diff -r`), and so are the
  tables of `out/apis/i686` made with `llvm-nm`. The scripts are gone; a native build needs no python3.
- The images are the same. Built with an empty cache before and after, hello32, hello64 and linux-hello have the same
  base, app and module layers, and the same config but for `build.lifter` and `build.lift` (the lifter's
  `Cargo.toml` changed, so its hash did). Narbacular Drop's and Tag's installers were not on the machine: their
  images were not compared.
- `cargo build --release --target wasm32-wasip1 -p pisco -p pisco-lifter` needs no C compiler: `pisco.wasm` is 2.6 MB,
  `lifter.wasm` 2.1 MB. The lifter's 256 MiB stack is `crates/lifter/build.rs`'s link argument for wasm targets;
  `capstone-sys` is the default feature `a64`, and is not a dependency for wasm (an AArch64 ELF is refused, saying
  so). Under WASI `pisco` has no symlinks, modes, `kill` or process id (`pid()` is 1: one build at a time).
- `tests/run.sh pagebuild` runs `pisco.wasm` in Node's WASI: `pisco page prepare` checks and extracts hello32's
  input (0.1 s, no job), then lift (1 job), compile (41: 8 of lifted C, 31 of the runtime, 2 generated), link (1, run
  as `clang -###`'s wasm-ld line) and pack (none) give the manifest digest `pisco build` gives.
- clippy's `disallowed-methods` (`Command::new`, `thread::spawn`, `thread::scope`, `thread::Builder::spawn`) is
  denied in `build.rs`, `gen.rs`, `runner.rs`, `page.rs` and the modules they use (`recipe`, `oci`, `census`,
  `installers`, `steam`, `store`); natively the jobs run in `native.rs`. `kit` and `toolchain` keep their processes
  (cargo, git, curl, tar): `pisco page` calls only their file reading.
- Inno Setup: `installers::inno_write`'s test keeps two folders whose names differ in case as two, and of two files
  with the same bytes the later name (ignored on macOS).

### The jobs

`pisco page <phase> <request.json>`, the phase one of `prepare`, `lift`, `compile`, `link`, `pack`. The request:

```json
{ "root": "/pisco", "recipe": "/pisco/recipes/hello32", "inputs": { "program": "/pisco-build/inputs/sha256/<hex>" },
  "cache": "/pisco-build/cache", "out": "/pisco-build/images/hello32/<v>",
  "tools": { "clang": "/wasi-sdk/bin/clang", "lifter": "/bin/lifter", "clang_version": "<clang --version's first line>" } }
```

Every input of the recipe is given by its id. `clang_version` answers the build's `clang --version` (in every key
and in the config). The answer, on stdout:

```json
{ "phase": "compile", "next": "link", "app": "hello32", "manifest": null, "progress": [ { "step": "system", "done": 0, "of": 31 } ],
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
what it does not build (above): `[warmup]`, `[shaders] translate`, wasm64, copy steps, folder inputs, a machine's or
React Native's base, and under WASI a Linux base (its drive has links; WASI's `symlink` is not in the shim).

- `progress`: for each batch of a step's jobs, the pieces already done (kept) and of how many, as natively the step's
  first `progress` event says (the runtime's objects; the generated C is not counted in it).
- `cwd` null: the job has no folder of its own (the runtime's objects, the generated C, the link); run it at `root`.
- `inputs` names a job's main files only (the C it compiles, the objects it links), not the headers, the sysroot or
  the libraries: it says what must be written before the job, not all it reads.
- `env` maps names to values; a value null means the variable is unset for the job.

## BP2. The builder in a page

- `web/builder/build.mjs`: a module worker per build that runs `pisco.wasm` and `lifter.wasm` over the kit in
  memory and posts the events. `compile.mjs`: the compilers, largest piece first (from X0's `compile-worker.mjs`),
  clang's `WebAssembly.Module` compiled once and posted to each. `opfs.mjs`: what is kept, as above.
  `drive.mjs`: `drive.json` from the layers, by `web/image.mjs`'s `driveIndex`.
- `min(4, hardwareConcurrency - 1)` compilers, one where `navigator.deviceMemory` says under 8 (only Chrome has it;
  without it, nothing is refused). Every worker ends before `done`, so the player has the memory.
- `tools/builder-bundle.sh` makes the bundle from a kit and wasi-sdk 34. `browser_wasi_shim` and `@yowasp/clang`
  in `THIRD_PARTY.md` and REUSE.

Done (2026-12-08). What was measured, on the X0 machine's kind (4 logical CPUs, 8 GiB, headless Chrome), hello32:

| | Native `pisco build` | `web/builder/` in Node | in headless Chrome |
|---|---|---|---|
| a build with nothing kept | 5.0 s | 21.6 s | 27.9 s |
| of it: the bundle read (98 MB, from a server on the machine in Chrome) | | 1.9 s | 4.1 s |
| the lifted C (8 pieces) / the runtime (31 files and 2 generated) | | 8.2 s / 14.7 to 17.7 s | 5.2 s / 17.2 s |
| peak memory | | 1.3 GiB (the process and its threads) | renderer 1.3 GiB, all of Chrome 2.8 GiB |

Three compilers (`min(4, 4 - 1)`). Compiling the runtime is most of the time, as X0 said (about 15 s once; kept after).
The Node and Chrome builds give the same manifest (`sha256:9d1e88aa…` at this commit), and so does a build stopped and
taken up again: YoWASP's clang makes the same objects every time. `tests/run.sh pagebuild` checks:

- **hello32 in Node and in Chrome**, each stopped after a compiled piece (in Chrome the page is closed and opened
  again) and built again: the second build's `read` is `step-done cached`, its `compile` begins with the kept pieces
  counted as done. The image's base and app layers, its `drive.json` and its config are `pisco build`'s, but for
  `build.clang` and `build.lift` (YoWASP's clang 22.1.6 against wasi-sdk's 23); its module (1.80 MB, as wasi-sdk's)
  passes hello32's 7 checks. The build in Chrome is then played from OPFS by BP5's player
  (`/play/<v>/?app=hello32&from=opfs`), and its 7 checks pass there too.
- **A tab closed while the cache was being written**: a write to OPFS fails once (in Node), in the lifted folder
  pisco moved into place, in an extraction, and between `.kept.json`'s removal and its new copy's move; the next
  build succeeds, with the same manifest (and in the last, with the cache kept).
- **Stockfish's and the PS5 demo's programs**, only when their recipes' zips (from GitHub) are given as
  `PAGEBUILD_STOCKFISH` and `PAGEBUILD_PS5` (without them, and so in CI, this check is skipped), lifted by `lifter.wasm`
  in Node's WASI and by the native lifter: the same files. Stockfish is 9 files, 145.1 MB of C, in 6.3 s against 4.6 s
  natively; the PS5 demo 9 files, 0.5 MB.

How it is made:

- `build.mjs` asks `pisco page` for each phase and runs its jobs; it says its own events, from the jobs (`pisco page`
  prints none). `wasi.mjs` holds the files: the kit at `/pisco`, the build's at `/pisco-build`, the sysroot at
  `/wasi-sdk`. The shim makes a file exactly as long as each write needs (a copy of the whole file per write); here
  it grows by half again, and a file written is marked so that only what changed goes to OPFS.
- `clang-worker.mjs` loads YoWASP's `bundle.js` from its text with its address replaced, and answers its fetches with
  the modules the build's worker compiled once and posted. A compile runs `clang` with `--sysroot=/wasi-sdk/...`
  (the native jobs rely on wasi-sdk's default sysroot); YoWASP's clang has no folder to run in, so a job's files of
  its own `cwd` are also put at `/`, where its relative names lead. A link runs `clang -###` and the `wasm-ld` line it
  prints, with compiler-rt's builtins named at `/wasi-sdk/...` (YoWASP's own `/usr` is over anything put there).
- `opfs.mjs`: pisco's cache is read from OPFS into memory when a build starts, and written back after each phase and
  each job. pisco trusts a folder of its cache that is there (an extraction, a lift), so OPFS never keeps half of one: a
  sync writes what is new or changed, then `cache/.kept.json` (every file with its size, every folder), and only then
  removes what pisco removed or moved away. A build takes only what `.kept.json` lists, drops a folder (`lift/<key>`,
  `extract/<key>`, ...) whole when a file it lists is missing or of another size, and removes what it does not list.
  `.kept.json` is written as `.kept.json.writing~`, the old one removed, and the new one moved to its name: a tab closed
  between the two leaves the new list whole under the other name, which the next build reads. `getFileHandle` makes a
  file at once, empty, so any other file is written as `<name>.<random>.writing~` and moved to its name when closed; a
  browser without `FileSystemFileHandle.move` is refused, and a build begins by removing every `*.writing~` below
  `pisco-build/` (a part of the toolchain can be 75 MB). A closed tab's worker can still hold one open for a moment when
  the tab is opened again (Chrome refuses its removal with `NoModificationAllowedError`): it is left, for the next build
  to remove, and a name of its own keeps a new write off it. A kept file (an input, a drive's file, a blob, a part) is
  taken by its name and its size. A `jobs/<id>.json` still `running` when a build begins (its tab was closed) is marked
  `failed`, or `cancelled` if a stop had been asked.
- `drive.mjs` keeps the image as `tools/web-export.mjs` writes one: `images/<app>/<v>/` with `index.json` (removed
  first, written last), the manifest, the config and the module under `blobs/sha256/`, and `drive.json`; its files
  once in `files/sha256/`. The file layers' tars are not kept. `jobs/<id>.json`: the app, the inputs' sha256, the
  state, the times, the manifest.
- `index.html` and `page.mjs`: the builder's own page, for development and the tests (`?app=&input=&auto=1`);
  `tools/build-chrome.mjs` drives it in headless Chrome. Stop asks the worker (`{ stop: true }`): the build ends
  `cancelled` at the next piece. One build at a time (a Web Lock, `pisco-build`); the page asks
  `navigator.storage.persist()`.

### The events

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

### The bundle

`tools/builder-bundle.sh <out> [<app>...]` writes it as the site publishes it
([spec/image.md](spec/image.md#the-builder-in-a-page)):
`<out>/play/<v>/builder.json`, and each part at `<out>/files/sha256/<hex>`, found from `builder.json`'s address as
`../../files/sha256/<hex>`.

```json
{ "schema": 1, "pisco": "0.3.0", "clang_version": "clang version 22.1.6 (https://codeberg.org/YoWASP/llvm-project a8982d30…)",
  "apps": [ { "name": "hello32", "inputs": ["program"] } ],
  "parts": { "pisco": { "sha256": "<hex>", "size": 2579456 }, "lifter": {}, "kit": {}, "sysroot": {}, "clang.js": {},
             "clang.core": {}, "clang.core2": {}, "clang.core3": {}, "clang.core4": {}, "clang.resources": {} } }
```

`clang_version` is the line the build gives `pisco page` (in every lift key and in the config); the compilers check
that theirs says the same. Since BP4 the default bundle's compiler is clang-wasm: `"compiler": "clang-wasm"` and one
part `clang` in place of `clang.js`, `clang.core*` and `clang.resources`
([BP4](#bp4-the-compiler-of-pisco-builds-own-llvm)); a `builder.json` without `compiler` is YoWASP's, as below. The
parts, raw and with gzip -9: `pisco` (`pisco.wasm`) 2.6 and 0.9 MB, `lifter` 2.1 and 0.6, `kit` (a tar of `bases/`, `rt/`, `apis/i686/`, `kit.json` and `recipes/<app>/`) 7.2 and 1.8, `sysroot` (a tar of
wasi-sdk 34's `wasm32-wasip1-threads` C headers, `crt1-command.o`, `libc.a`, `libm.a`, `libpthread.a`,
`libsetjmp.a` and compiler-rt's builtins, at wasi-sdk's own paths) 4.4 and 1.4, YoWASP's `bundle.js` and four
modules 74.8 and 22.7, and clang's own headers (`include/*.h` of YoWASP's resources) 7.4 and 0.6: 98.4 MB, 27.9 MB
with gzip. The npm package is fetched once and checked by its sha256; `browser_wasi_shim`'s `dist/` is in
`web/third_party/`.

What is not done here: Narbacular Drop, Tag and MOHAA's demo in the tab (their installers were not on the machine;
BP7); the whole cache is read from OPFS when a build starts,
which grows with every app built. The shim counted an argument's characters for its size, not its bytes (a name
that is not ASCII would overflow): `wasi.mjs` answers `args_sizes_get` itself.

## BP3. Published per release

- `release.yml` makes the bundle (with llvm-mingw for `apis/i686`, as its kits job) and attaches
  `builder-<v>.tar.gz`; `publish.yml` puts the blobs and `play/<v>/builder.json`; `tools/web-export.mjs` copies
  `web/builder/`. The recipes go in as they are at the tag (`pisco recipe --json`, which the catalogue has, lacks
  the extraction steps).
- The uploader and `pisco serve` send wasm under `/files/` as `application/wasm`.
- The catalogue: `builder` (`pisco`'s version and the bytes, once that version's `builder.json` is published) and
  each app's `in_tab`, derived. [spec/catalogue.md](spec/catalogue.md), its schema and `tests/catalogue.mjs`;
  [spec/image.md](spec/image.md) and `cloud/README.md` for `/files/` and `builder.json`; the licences (wasi-libc,
  compiler-rt, LLVM) in `THIRD_PARTY.md` and `cloud/REUSE.toml`.
- Tests run on `tools/serve.mjs` over a `web-export` tree. `pisco serve` does not serve the bundle: on a computer
  with PISCO, rung 2 builds.

Done (2026-12-09), but for a run of the two workflows on GitHub, which the pull request starts (their dry runs):

- `release.yml`'s job `builder` runs `tools/builder-bundle.sh` (wasi-sdk and llvm-mingw from
  `tools/setup-toolchain.sh`) and packs the tree as `builder-<v>.tar.gz`; the draft release waits for it and
  attaches it beside the kits. `publish.yml`'s job `builder` takes it from the release, adds the pages
  (`tools/web-export.mjs`, which now copies `web/builder/` but `node.mjs` to `play/<v>/builder/`) and puts the tree
  as the apps' are. In a dry run it makes the bundle itself and runs `pnpm put --dry-run` (new: the tree read and
  checked as for a put, each object said with its type, nothing sent, no secret needed), and fails unless
  `pisco.wasm` goes as `application/wasm`. Here: 53 objects, 98.9 MB, 28.1 MB as stored compressed.
- The recipes the page builds are `tools/in-tab.mjs`'s: it reads each `recipe.toml` as written, since `pisco recipe
  --json` lacks the extraction steps and `[shaders]`. The bundle's kit carries those and hello32; the catalogue's
  `in_tab` is the same function. Today: Narbacular Drop, Tag, MOHAA's demo, Stockfish, both Montezuma's Revenges
  and the PS5 demo, as this plan names them. A listed source's app is never `in_tab`: its recipe is not in the kit.
- The catalogue's `builder` is given only when the site's `builder.json` is the release's (`catalogue.yml`
  compares them). Its `bytes` is what a first build fetches with gzip, each part as the uploader stores it (its gzip
  -9 copy where that is at least a tenth smaller): 27,905,229 bytes for this bundle, against 98.5 MB raw.
- A file under `/files/` that starts with `\0asm` is `application/wasm` from the uploader (`objects.ts`), the Worker
  (which sends the type stored), `pisco serve` and `tools/serve.mjs`; any other is octet-stream. Each was checked by
  planting the bug: the site's test (`site.test.ts`, the same `builderIsServed` the smoke test runs), `pisco`'s unit
  test, and `tools/serve.mjs` from main against this one over the bundle. The smoke test checks `builder.json` and
  `pisco.wasm` (a Range of it) once the catalogue names a builder, and is skipped before.
- `tests/run.sh pagebuild` now serves the web-export tree with `tools/serve.mjs` (builder.json, `pisco.wasm` as
  `application/wasm`, the kit as octet-stream, the builder's page, all isolated) and builds hello32 in headless
  Chrome from `/play/<v>/builder/`, as the site will serve it: the same manifest as in Node, its 7 checks pass.
- The compiler stays YoWASP's; BP4 adds the switch to `tools/builder-bundle.sh`.
- After review: the site served only `/play/<v>/index.html` for a folder, so `/play/<v>/builder/` was a 404. Now any
  folder below `/play/<v>/` is its `index.html`, and `/play/<v>/builder` is sent to `/play/<v>/builder/`;
  `builderIsServed` fetches the page too (the site's test failed with the old mapping).
- The licence texts go with what is published: a part `licenses` in `builder.json` (a tar of `<who>/<file>`:
  wasi-libc's and compiler-rt's at the commits wasi-sdk 34 builds, YoWASP's package licence and README, LLVM's,
  clang's and lld's at YoWASP's commit; each pinned by sha256 in `tools/builder-bundle.sh`). A build does not fetch
  it, and the catalogue's `bytes` leaves it out. `browser_wasi_shim`'s `LICENSE-MIT` and `LICENSE-APACHE` are now in
  `web/third_party/`, and `tools/web-export.mjs` copies the `LICENSE*` of each `third_party/` folder a page takes.
  YoWASP's package says Apache-2.0 in its README and ISC in its `package.json`; `THIRD_PARTY.md` says both.
- With `--builder`, an app is `in_tab` only if that `builder.json`'s `apps` names it with the inputs its recipe has.
- `publish.yml`'s job `builder`, by hand, runs when `apps` is empty or names `builder`, and a real run checks out
  the release's tag first, so the pages are the bundle's. `builder-<v>.tar.gz` is in the release's `SHA256SUMS`.
- An object already in the bucket is skipped by `pnpm put` and keeps the type it was put with (`cloud/README.md`).

## BP4. The compiler of `pisco build`'s own LLVM

- `.github/workflows/clang-wasm.yml`, by hand: clang and lld for `wasm32-wasip1` from LLVM `895aa2c896ad`, with
  wasi-sdk 34's CMake settings, after YoWASP's recipe; one module for both; a release of its own, pinned in
  `toolchain.lock` and read by `tools/setup-toolchain.sh`. If one runner's six hours are not enough: two stages
  with a cache, or once by hand on a large machine.
- Early: one lifted piece and one runtime file compiled by it in Node's WASI, against wasi-sdk's objects.
- The reference build runs with `LIFTER_*`, `PISCO_TRACE_PC`, `PISCO_HIGH_HEAP` and `WASI_SDK` unset.

Done (2026-12-09): Narbacular Drop built in headless Chrome by `web/builder/` with this compiler has `pisco build`'s
manifest digest, and so has hello32 in `tests/run.sh pagebuild` (in Node and in Chrome). The builder's compiler is
now clang-wasm by default (`COMPILER=yowasp` keeps BP2's).

- The gate, measured on the same 4-core, 8 GB machine, Chrome headless, 3 compilers, from an empty OPFS:

  | App | `pisco build` natively | in Chrome | Manifest |
  |---|---|---|---|
  | hello32 | 10.1 s | 24.2 s (6.8 s of it the bundle's 91.5 MB from a local server, and its modules compiled) | `sha256:3deef6a2...`, the same |
  | Narbacular Drop | 121.8 s (its 16 lifted files compiled in 108.5 s) | 166.3 s (compile 130.1 s, the runtime 17.3 s; peak memory: renderer 1,359 MiB, Chrome 2,568 MiB) | `sha256:86648327...`, the same |

  Narbacular Drop's installer is the one its recipe's URL gives (the page is given the file; it fetches nothing).
  In Node, `tests/pagebuild-builder.mjs` builds hello32 from nothing in 12 to 15 s (2 compilers), and in Chrome
  stopped after a piece and opened again it goes on from OPFS (11.6 to 27.1 s), with the same manifest; the
  player then plays it from OPFS, its 7 checks passing. X0 had Narbacular Drop at 515 s in a tab against 210 s
  natively with YoWASP's clang, before c669b2c3's limits.
- How the builder runs it (`web/builder/clang-worker.mjs`): as a plain WASI command through `wasi.mjs`, as
  `pisco.wasm` is; `argv[0]` is `/wasi-sdk/bin/clang` (an empty file there, and `wasm-ld` beside it), and the
  bundle's `sysroot` carries `bin/clang.cfg` and `lib/clang/23/include`, so it reads its config, sysroot and headers
  as wasi-sdk's clang does; a job's folder is given by `-working-directory`, its output by its whole path; a link
  is the module's `clang -###`, then the wasm-ld line it prints, run by the same module. The shim answers
  `readlink` with `ENOTSUP`, which made `realpath` fail, so clang did not know its own folder and found neither
  `clang.cfg` nor its headers: in the compilers' workers only, `readlink` of a file that is not a link answers
  `EINVAL`, as an OS does.
- `tools/builder-bundle.sh`: `COMPILER=clang-wasm` (default) or `yowasp`, and `builder.json` says
  `"compiler": "clang-wasm"` (BP2's bundles, without it, are YoWASP's). The parts with clang-wasm, raw and gzipped:
  `pisco` 2.6 and 0.9 MB, `lifter` 2.1 and 0.6, `kit` 7.2 and 1.8, `sysroot` (now with clang's headers and
  `clang.cfg`) 12.5 and 2.0, `clang` 67.2 and 20.2: 91.5 MB, 25.5 MB with gzip, against YoWASP's 98.4 and 27.9.
- Seen once in three runs of `tests/pagebuild-builder.mjs`: Node 24.22 stopped with a V8 fatal error ("Check
  failed: jit_page_->allocations_.erase(addr) == 1", in `UnregisterWasmAllocation`) while a build cut short ended
  its worker threads. The two runs after it passed whole. Not seen in Chrome. Since, a compiler in Node is asked to
  exit after the job it has (`node.mjs`; `terminate()` only if it has not within 5 s), and the build waits for every
  compiler's end before it returns (`Pool.end()`); in a page `terminate()` stays. Four runs since: no such error.

- `tools/build-clang-wasm.sh`: LLVM at `895aa2c896ad`, fetched shallowly (one commit, 23 s); `llvm-tblgen`,
  `llvm-min-tblgen` and `clang-tblgen` for this machine (5.5 minutes on 4 cores); then LLVM, clang and lld
  cross-compiled by wasi-sdk 34 for `wasm32-wasip1`, single-threaded, as LLVM's multi-call `llvm-driver` holding
  only clang and lld (its names: `clang`, `clang++`, `wasm-ld`, `ld.lld`, `lld-link`, `ld64.lld`, `lld`). What
  makes it wasi-sdk's clang: `LLVM_VERSION_SUFFIX=-wasi-sdk` (wasi-sdk's `cmake/wasi-sdk-toolchain.cmake`), the
  repository and revision of the `--version` line set (`LLVM_FORCE_VC_*`), the default target `wasm32-wasip1`,
  `MinSizeRel` with assertions off, the WebAssembly target only. The host side follows YoWASP: mmap emulated, no
  setjmp, an 8 MiB stack first, memory up to 4 GiB, no LTO.
- YoWASP's port of LLVM's Support library to WASI is not upstream: `tools/clang-wasm/llvm-wasi.patch` is their
  patch for LLVM 22.1, refreshed for this commit. Five things had changed in LLVM since and needed the same kind of
  guard. One was a bug in the port: on WASI, closing a file returned whatever `errno` was left over, so every
  compile of a file past a few kilobytes failed with "IO failure on output stream: Invalid argument" (an earlier
  `readlink`'s `EINVAL`). The patch changes what the host program calls, not what clang or lld make.
- On a GitHub runner the cross build took 61 minutes (3,632 s, ccache nearly cold), well inside one job's six hours,
  so no second stage; with ccache warm, 3 minutes. Locally on 4 cores and 8 GB: 75 minutes. The module is
  67,183,823 bytes, 20.3 MB gzipped; it imports only `wasi_snapshot_preview1`. Released as `clang-wasm-895aa2c`
  with its licences (`clang-wasm-895aa2c-LICENSES.txt`: LLVM's, clang's, lld's, libc++'s, libc++abi's,
  compiler-rt's, wasi-libc's and musl's, which `tools/build-clang-wasm.sh` writes beside it), both pinned in
  `packaging/toolchain.lock` (`[clang-wasm]`: the module under the key `wasm32-wasip1`, with its size, which is
  checked, and `license`); `pisco toolchain fetch clang-wasm` and `tools/setup-toolchain.sh clang-wasm` fetch both,
  and a folder without them is fetched again.
- The workflow runs by hand (`fresh`: no ccache restored, for a release candidate) or for a tag
  `clang-wasm-build-*` (always fresh: `workflow_dispatch` reaches only what is on the default branch). Its artifact
  has the module, its licences, their sha256 and `inputs.sha256` (the script's, the patch's, the workflow's and
  wasi-sdk's clang's sha256, the commit and the run), and each file has a build provenance attestation.
- Where the published module comes from: run 48187659408 built it first (from b1307c6b, before the review's patch
  fix to `sys::Wait` and the licences step). Run 48204052484, from fbf2ff69 (tag `clang-wasm-build-1`, `fresh`: no
  ccache, 0 of 2,757 compiles from a cache, 3,707 s), whose `tools/build-clang-wasm.sh`, `llvm-wasi.patch` and
  workflow are byte-identical to this pull request's (sha256 `51ee6e78...`, `f95dfa72...`, `adfc708f...`), built
  the same bytes again: sha256 `aae67343...`, and the same `clang-wasm-895aa2c-LICENSES.txt`. That file was
  written again afterwards from the same sources with wasi-libc's cloudlibc licence (BSD-2-Clause) added
  (`59162cc2...`); the module was not rebuilt.
  `sys::Wait` is not linked into the module (nothing calls it), so the fix changed no byte; and two runners, one
  with ccache and precompiled headers' history and one without, gave the same module. Its attestation:
  `gh attestation verify clang-wasm-895aa2c.wasm -R Yhozen/pisco`.
- Checked under Node's WASI (`tools/clang-wasm/check.sh`, the module given wasi-sdk's clang's path as `argv[0]`, so
  both read the same `clang.cfg`, headers and sysroot). The `--version` line is the same, and the whole output is
  too. hello32, built natively through `tools/clang-wasm/logging-sdk.sh` (a wasi-sdk whose clang logs each
  command; the manifest digest, `sha256:ad4cb50b...`, is the same as without it): all 41 compiles run again by the
  module (8 lifted pieces, 31 runtime files, 2 generated) give the same object bytes. The link, done as the page
  will do it (the module's `clang -###`, then the `wasm-ld` line it prints, run by the module), gives the same
  `app.wasm` (1,802,081 bytes). So a 32-bit host made the same code here; the fallback was not needed.
- `tests/pagebuild.mjs` with `CLANG_WASM=<module>` (`tests/run.sh pagebuild`): `pisco.wasm`'s phases in Node's WASI
  with every clang and wasm-ld job run by the module (3 at a time, the machine's cores) give hello32's image with
  `pisco build`'s manifest digest (`sha256:77d61e22...`, after BP1's lifter hash). Time, on the same 4-core machine:
  `pisco build` 7.8 s natively; the phases from the lift to the image 62.4 s, of which compile 61.5 s (41 jobs) and
  link 0.9 s; about 8 times. Each job starts a Node that compiles the 67 MB module again; a page compiles it once
  per worker.
- One compile at a time on the same machine: 102 to 140 s in the module against 15 to 19 s natively for hello32's
  41 compiles, about 7 times.
- Narbacular Drop (its installer fetched by its recipe's URL, built natively through the logging wasi-sdk in 277 s):
  all 59 compiles replayed by the module give the same objects, and the link the same `app.wasm` (8,864,105 bytes).
  One at a time, its compiles took 461 s in the module against 269 s natively, 1.7 times: with large lifted pieces,
  the compile itself outweighs starting Node and compiling the module.

## BP5. The player from OPFS

Done (2026-12-08); `tests/run.sh opfsplay` passes.

- `web/image.mjs` reads through a source: `httpSource` (the server, as before) or `opfsSource(app, version)`, the
  same tree in `pisco-build/images/<app>/<v>/` and `pisco-build/files/sha256/`. Blobs are checked against their
  digests either way, and the workers check each file against its sha256 as before. Where the workers take a file
  (`worker.js`, and the shaders in `main.js`) they get `files`: the server's folder of files, or for an OPFS image
  a map from each hash to a blob URL (`URL.createObjectURL` of the OPFS `File`), made when the drive is loaded.
- A worker's synchronous XHR to such a blob URL works, so no worker has to hold the OPFS handles for the others.
  Measured in headless Chrome 158 on Linux: a 100 MiB file read whole in 1.49 s (status 200); a Range of 4 KiB gives
  206 with its `Content-Range`, in 1.5 ms; 100 ranges of 1 MiB in 1.69 s; a 10-byte file read 1000 times in 4.9 s
  (5 ms a read); 2000 `getFile` and `createObjectURL` made side by side in 1.3 s. In the runs of the test the map
  took 9 to 164 ms for hello32's 19 files, 10 to 90 ms for Doom's 27.
- Writing into OPFS is the slow side (for BP2 and BP6): 2000 one-byte files written one after another with
  `createWritable` took 45 s, 23 ms a file; the test's copy of hello32 and Doom, 56 files and 32.4 MiB, 8 at a time,
  1.6 to 10.6 s.
- `?app=<n>&from=opfs`, in [player.md](player.md): the version is the page's, as for `?app=`.
- What the player trusts, and so what a writer of `pisco-build/` (BP2, BP6) must do:
  - each file in `files/sha256/` has the size `drive.json` gives, or the image is refused at load (125). A copy
    stopped part way leaves files empty or short, and this catches them without reading their bytes;
  - `index.json` is the commit point: it is written last, and removed first when an image is written again in place.
    Nothing else ties `drive.json` to the manifest, so a writer that left a new `index.json` beside an old
    `drive.json` would play a mixed image without an error;
  - a file changed or removed while an app plays makes its blob URL fail. The worker then says so and treats the
    file as missing, as a 404 over HTTP. So a build never rewrites a file in `files/sha256/` (its name is its hash,
    so it has no reason to), and a removal counts what other images still use.
- The bytes read from OPFS are counted in the player's `fetching`, as from the server. The store (BP6) shows them
  as read, not fetched, for an app built in the tab.
- `tests/run.sh opfsplay`: hello32 and Doom copied into OPFS by a page of the same origin, then played from there
  with the server holding none of their files: hello32's 7 checks pass, Doom's fifth frame is a picture (1.2 to 6.7 s
  after the page was opened), and no request for `images/` or `files/` reaches the server. A file of hello32's left
  empty in OPFS ends the player with 125 before the app starts. No image in it has a file over 64 MiB, so the read
  by ranges from OPFS is checked by the measurement above only.

## BP6. The store's S6

- `@pisco-cloud/local`: `TabBuild`, provided once for the whole store (`entry.client.ts`) so a build goes on from
  page to page: `supported`, `start({ app, version, input })` (a Stream of events), `stop`, `built`, `remove` (a file
  another image uses stays), `space`; over `/play/<v>/builder/`, `<v>` the catalogue's `builder.pisco`; a stand-in
  for tests.
- From `/check` to `/build`: the file is copied into OPFS by its sha256 before the first step, and
  `/build?where=web&app=<a>&input=<sha>` names it, so a reload finds it, and a build a reload stopped is offered to
  go on.
- `Build.ts` for the web: no job is not "lost" there; Play and the end come from the builder. Its words: "Building
  in this tab", "Keep this tab open", "Built in this browser"; Stop: "What was done is kept; building again starts
  from there".
- Before it starts, what it costs, as [AnyPS5](https://boykopovar.github.io/AnyPS5/) says it: about N MB fetched
  once and kept by the browser (`builder.bytes`; none when kept), 1 to 2 GB of memory, about M minutes (the
  listing's `[build] seconds` times BP4's measured ratio, said to be an estimate; "a few minutes" without one), the
  tab stays open, the app is kept in this browser only, the file goes nowhere. Then "Build it here".
- No file yet: the drop zone, with the file's name, size and where to get it. A browser without what it needs
  (OPFS writes, module workers, cross-origin isolation): one sentence and Get PISCO.
- Where it starts, for apps with `in_tab`: `/check`'s exact match, "Build it in this tab (experiment)"; an app's Free
  and Your copy panels, "Try building it in this tab (experiment)". Whether PISCO is on the computer comes from
  `ReadServedHere`, or from asking `127.0.0.1` once the browser has allowed it: asking on every dropped file would
  make Chrome ask the person each time.
- `/library` on the web: "Built in this browser", each with Play and Remove, and the space they take, above the
  card that says where the computer's library is. An app's page: "Play (built in this browser)".
- The changelog gets one entry here, as this is what a person sees.

Done (2026-12-09), on BP2's builder (PR #249) and before BP3: the site publishes no `builder` yet, so the store
offers nothing there until it does.

- `cloud/packages/local/src/TabBuild.ts`: the service over the browser's parts (`layerWith`; `layerBrowser` gives
  the browser's: the worker of `/play/<v>/builder/build.mjs`, driven as `web/builder/page.mjs` drives it, OPFS, Web
  Locks), `layerAbsent` (the prerendered pages) and `layerFake` (the page's tests: a build's events are what the test
  offers, and Stop answers as the builder does, `cancelled` then `job` cancelled). Beyond the list above it has
  `look` (what the browser has for one app), `building` (the app this tab builds), `keep` and `free` (the compiler's
  parts and the cache).
  - The build is held by the service: a page that comes back to it, with or without the file in its address,
    follows it from its first event. A build that ended between the page's look and its follow (`NotBuilding`)
    sends the page back to looking, which shows Play or the card. It gets an id of the store's (`<app>-<time>`), so
    the store knows its `jobs/<id>.json`.
  - One at a time: a second app in this tab, or any build while another tab holds the lock `pisco-build`, is
    refused; the page says "A build is running in another tab of this browser. One at a time." with nothing to press,
    and asks the lock again every 3 s, to show the card once that build ends.
    `look` asks the lock before and after it reads the builds, and says a build written down as `running` was
    stopped (`interrupted`) only when both answers say the lock is free.
  - Remove and free take the same lock (`ifAvailable`): while a build runs they do nothing and say "A build is
    running in this browser; remove it when it ends." The builder does not write a file of `files/sha256/` that is
    there already, so a removal during a build could take one the build counts on. A removal counts the files of
    every image, those still being written too, and says the bytes it gave back.
  - Stop: the builder stops at its next piece. The lifter runs in one go (a game's takes minutes), so a builder that
    has not ended 10 s after Stop is ended here: the store writes its `jobs/<id>.json` `cancelled`, says that the
    step it was in is done again next time, and the next visit offers to go on.
  - `keep` hashes the file as it copies it (a `TransformStream` in the pipe to the disk, so nothing of a large file
    is held), and a file that is not the sha256 it was checked as is not kept. Not handled: the builder's sweep of `.writing~` files when a build starts could remove a file the
    store is copying at that moment, in another tab; the copy then fails and the person drops the file again.
  - A browser builds when it is cross-origin isolated, has workers, OPFS files it can write and move, and is not a
    phone (a coarse pointer and a window under 48rem). On a phone the entry points are not shown.
- `kept.ts` reads and changes OPFS for it; `probe.ts`'s `piscoHere` asks 127.0.0.1 only when the browser has allowed
  the site already.
- The catalogue's `builder` and each app's `in_tab` are read where they are, optional both (`app.ts`,
  `Catalogue.ts`), and are in [spec/catalogue.md](spec/catalogue.md) as written from BP3 on; what is kept in OPFS,
  the lock and the `.writing~` rule are in [spec/image.md](spec/image.md).
- The minutes before it starts are the listing's `[build] seconds` times BP4's ratio, Narbacular Drop's 166.3 s in
  Chrome against 121.8 s natively (X0's was 515 s against 210 s); said as an estimate.
- On `/check` the file is kept in OPFS when "Build it in this tab (experiment)" is pressed, then the build's page
  opens with `input=<sha256>`. On `/build?where=web` with no file, the file dropped there is read for its sha256,
  kept only if it is the app's, and the address replaced to name it. `/build` made at build time is empty: it is
  the page of every build's address, `?where=web` too.
- What changed from the mock (`docs/design/store/build.html`, web): the list of what it costs takes the place of the
  comparison table, and there is no overall bar; before it starts, the steps are shown without a head.
- Tests: `BuildInTab.scene.test.ts` (each state, and a page that follows the build without the file),
  `BuildInTab.story.test.ts` (`update`), `InTab.scene.test.ts` (the entry points, a phone, PISCO here, a build
  running), the library's section in `Library.scene.test.ts`, `packages/local/test/kept.test.ts` (OPFS in memory),
  `TabBuild.test.ts` (the browser's layer with a stand-in worker: a page that comes back, a worker that fails, the
  stop's 10 s, one at a time, no removal during a build) and `probe.test.ts` (when 127.0.0.1 is asked).
- `tools/store-tab-chrome.mjs`: from `/check` to playing in headless Chrome. Run on the store built against a local
  tree (BP2's `web/` as `play/0.3.0/`, its bundle's `builder.json` and blobs, and the site's catalogue with `builder`
  and hello32 as an app with `in_tab` and its `hello.exe`): the file dropped on `/check`, kept, built, played from
  OPFS, its 7 checks passed; 59 to 62 s from the drop to Play, about 3 s of it the 98 MB bundle from the machine's
  own server; `/library` lists it. With `RELOAD=1` the page reloaded while it compiled: "Go on building" was offered
  and the build ended with the same manifest (`sha256:9d1e88aa…`), 77 s in all.
- Left for after BP3: the same run against `web-export`'s tree and the site's own catalogue (its `builder.bytes`
  then the gzip size, about 28 MB, where the local run said 98 MB raw), a step in `tests/run.sh`, and a game's
  build (BP7).

## BP7. The other bases, other browsers, the results

Stockfish, Montezuma's Revenge (both Ataris), the PS5 demo and MOHAA's demo built in the tab and compared with
`pisco build`; Firefox and Safari (what works, what the page says where not); the owner's Mac's numbers. The results
go here; then this page is folded.

## Not in it

- Saving the result outside the browser (a ZIP or a folder, as AnyPS5 does).
- A tab's build handed to an installed PISCO.
- An input fetched by the page (no CORS).
- Phones.
- The lifter writing WebAssembly itself (8 to 12 weeks; [folded.md](folded.md#builder-x0)).
- brotli copies on the site.
- The macOS difference in case for Inno Setup's names: said, not fixed.
