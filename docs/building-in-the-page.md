# Building in the page: the plan (X1 and the store's S6)

Rung 3 of [design/store.md](design/store.md#rung-3-nothing-installed-your-own-file): a person drops their own
installer on the store, the browser tab builds the app with nothing installed, keeps it, and plays it with the same
player. X0 measured that it works ([research/builder-in-the-page.md](research/builder-in-the-page.md), and its
numbers in [folded.md](folded.md#builder-x0)): Narbacular Drop built in a Chrome tab in 515 s against 210 s natively,
hello32 in 8 s, 1.1 to 1.8 GiB of memory while building. The lifter's change it asked for first (LP) is done.

Status (2026-12-09): BP1 ([below](#bp1-pisco-in-phases-and-for-webassembly)) and BP5 (the player from OPFS) done;
BP4's compiler built and checked ([below](#bp4-the-compiler-of-pisco-builds-own-llvm)); the others planned. X1 (BP1
to BP5) is the engine's part, the store's S6 (BP6) the page's. The store's S6 is not the state research's S6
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
  `application/wasm`, so a module compiles as it arrives and the browser keeps its code.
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
{ "phase": "compile", "next": "link", "app": "hello32", "manifest": null,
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

## BP4. The compiler of `pisco build`'s own LLVM

- `.github/workflows/clang-wasm.yml`, by hand: clang and lld for `wasm32-wasip1` from LLVM `895aa2c896ad`, with
  wasi-sdk 34's CMake settings, after YoWASP's recipe; one module for both; a release of its own, pinned in
  `toolchain.lock` and read by `tools/setup-toolchain.sh`. If one runner's six hours are not enough: two stages
  with a cache, or once by hand on a large machine.
- Early: one lifted piece and one runtime file compiled by it in Node's WASI, against wasi-sdk's objects.
- The reference build runs with `LIFTER_*`, `PISCO_TRACE_PC`, `PISCO_HIGH_HEAP` and `WASI_SDK` unset.

Status (2026-12-09): the compiler is built and checked; the page that uses it (BP2) is not, so Narbacular Drop in
headless Chrome is still to do.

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
  so no second stage. Locally on 4 cores and 8 GB: 75 minutes. The module is 67,183,823 bytes, 20.3 MB gzipped;
  it imports only `wasi_snapshot_preview1`. Released as `clang-wasm-895aa2c` and pinned in
  `packaging/toolchain.lock` (`[clang-wasm]`, key `wasm32-wasip1`); `pisco toolchain fetch clang-wasm` and
  `tools/setup-toolchain.sh clang-wasm` fetch it.
- Checked under Node's WASI (`tools/clang-wasm/check.sh`, the module given wasi-sdk's clang's path as `argv[0]`, so
  both read the same `clang.cfg`, headers and sysroot). The `--version` line is the same, and the whole output is
  too. hello32, built natively through `tools/clang-wasm/logging-sdk.sh` (a wasi-sdk whose clang logs each
  command; the manifest digest, `sha256:ad4cb50b...`, is the same as without it): all 41 compiles run again by the
  module (8 lifted pieces, 31 runtime files, 2 generated) give the same object bytes. The link, done as the page
  will do it (the module's `clang -###`, then the `wasm-ld` line it prints, run by the module), gives the same
  `app.wasm` (1,802,081 bytes). So a 32-bit host made the same code here; the fallback was not needed.
- Time, one compile at a time on the same machine: 102 to 140 s in the module against 15 to 19 s natively for
  hello32's 41 compiles, about 7 times. That includes Node compiling the 67 MB module again for each command. The
  times against a native build in the page are measured when BP2 runs it.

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
