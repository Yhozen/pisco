---
date: 2026-12-04
measured:
  pisco: 0a715fc (main), with the lifter's one change below
  machine: a cloud VM, Intel Xeon @ 2.90 GHz, 2 cores with 2 threads each (4 logical CPUs), 8 GiB, Linux x86-64
  browser: headless Chrome 158.0.8127.88 (the only browser measured)
  native compiler: wasi-sdk 34 (clang 23.1.0)
  compiler in the page: "@yowasp/clang" 22.0.0-git20695-13 (npm), clang and lld 22 built for WebAssembly
  wasi shim in the page: "@bjorn3/browser_wasi_shim" 0.4.2
  extractors: innoextract 1.9, cabextract 1.11, built here for wasm32-wasip1 (build-extractors.sh)
  app: Narbacular Drop, DigiPen's narbacular_drop_setup.exe (sha256 0966948f…7121); hello32 (fixtures/hello, i686)
status: research (X0), done; building in the page is in the backlog (X1). The harness is in builder-in-the-page/; nothing of it is in web/. The lifter's fix it led to (LP) is in crates/lifter
---

# A build in the page: measured

Can a person drop their own installer on a web page and get a running app, with nothing installed (rung 3 of
[design/store.md](../design/store.md#rung-3-nothing-installed-your-own-file))? This page measures each step of
`pisco build` run in a tab, on hello32 and on Narbacular Drop, and says yes or no on the numbers.

## Short answer

- **Yes, it runs.** Narbacular Drop was built in a Chrome tab from DigiPen's installer to its `app.wasm` (extract,
  lift, compile on 4 workers, link) in **515 s**, against **210 s** for `pisco build` on the same machine. The module
  the tab made plays the recipe's session (menu to level, 6,256 frames) with the 14 recorded checkpoints. hello32
  builds in the tab in **8 s**.
- **Compiling is all of the cost, and one function is most of that.** The lift takes 2 s in the tab, the extraction
  6 s, the link 6 s. The 16 pieces of lifted C take 400 to 500 s, because one piece holds a single 1.8 MB function
  (a body six entry points share, about 180 KB of x86 code) that clang needs 156 s for natively and 379 to 498 s in
  the tab. Every other piece is 6 to 10 s natively and 1.7 to 1.8 times that in the tab.
- **The runtime is not the problem:** compiling the base's 36 runtime files takes 6.4 s of the 210 s. Publishing
  them compiled ahead saves little time but makes the page's compiler need no C library headers.
- **The tab needs about 1.1 GiB with one compiler, 1.8 GiB with four.** A build survives a closed tab at the
  granularity of a piece (objects kept in OPFS); the piece being compiled is lost.
- **Recommendation: build part of it now, not the whole store.** First fix the giant function in the lifter (it would
  make native builds about 3 times faster too), and use a compiler of the same LLVM as wasi-sdk's. Then a rung 3 build is
  about 3 minutes for Narbacular Drop on this machine (an estimate), and seconds for small programs.

## What was measured

All times are wall clock on the machine in the front matter unless said otherwise; "native" is the same step run by
`pisco build` or `native.sh` with wasi-sdk on that machine. Runs of the same thing varied by up to 25% (a shared VM).

| # | What | Native | In the tab (Chrome) | Notes |
|---|---|---|---|---|
| 1 | Lifter built for wasm32-wasip1 | — | 1.66 MB (400 KB brotli) | one change: no thread on wasm, a 256 MB stack instead |
| 1 | Lift Narbacular Drop (16 pieces, 15.9 MB of C) | 1.36 s | 1.95 to 2.1 s (Node's WASI: 2.56 s) | the 16 files are byte for byte the native lifter's |
| 1 | Lift hello32 (8 pieces) | under 0.1 s | 0.08 s | |
| 2 | Compile the base's runtime (36 files, windows-x86 with d3d9, dinput8, fmod3) | 6.4 s on 4 jobs | not done: compiled ahead | 3% of the native build; 4.3 MB of objects, 643 KB brotli |
| 2 | Compile the app's lifted C, 1 job | 265.8 s | 565.9 s | 2.13× |
| 2 | Compile the app's lifted C, 4 jobs | 202.6 s (`pisco build`: 200.3 s) | 408 to 499 s (3 runs) | the giant piece is the whole wall time |
| 2 | The giant piece (app_14.c, 2.4 MB) alone | 155.8 s | 379 s (alone), 364 to 498 s in full runs | 2.4×; native peak RSS 649 MB |
| 2 | A typical piece (app_4.c, 0.9 MB) | 6.2 s | 10.6 to 11.2 s | 1.8× |
| 3 | Start a compiler worker (fetch, compile, instantiate clang) | — | 0.6 s (1 worker) to 2.6 s (4 at once), from the HTTP cache | the first fetch is the download below |
| 3 | Link (wasm-ld) Narbacular Drop | 0.09 s | 5.3 to 6.6 s | same sizes as native's link; bytes differ (LLVM 22 against 23) |
| 3 | Compile all of hello32, 4 workers | 1.0 s | 6.3 s (3 s of it starting workers) | its output is the native build's |
| 4 | innoextract, Narbacular Drop (8 files, 40.6 MB) | 2.57 s | 5.7 to 5.9 s (Node's WASI: 1.70 s) | files byte for byte native innoextract's |
| 4 | innoextract, Tag (572 files, 79.1 MB) | 5.41 s | 4.37 s (Node's WASI: 3.73 s) | the same |
| 4 | cabextract, D3DX from Tag's cabinet | 0.05 s | not run in Chrome; Node's WASI: 0.08 s | the same DLL |
| — | **Narbacular Drop, installer to `app.wasm`, 4 workers** | **210 s** (`pisco build`, empty cache) | **514.9 s** | the module plays the session's 14 checkpoints |
| 5 | Peak memory of the tab's renderer (page and workers) | — | 1.07 to 1.17 GiB with 1 compiler, 1.65 to 1.79 GiB with 4 | Chrome as a whole: 2.3 to 2.9 GiB |
| 5 | Kept in OPFS | — | each object as it is made (8.4 MB for this app), `app.wasm` (10.1 MB) | quota reported: 10.7 GB; not persisted unless asked |
| 5 | A closed tab | — | closed after 6 pieces, opened again: 6 kept, 10 compiled, the same `app.wasm` | the piece being compiled is lost |

What was fetched, and what compresses ([builder-in-the-page/](builder-in-the-page/) has the files that made these):

| File | Raw | gzip -9 | brotli -9 | zstd -19 |
|---|---|---|---|---|
| clang and lld (YoWASP's `llvm.core.wasm`) | 74.5 MB | 22.5 MB | 16.8 MB | 15.7 MB |
| its resources (`llvm-resources.tar`: headers, wasip1's libc and libc++) | 29.6 MB | 4.2 MB | 2.8 MB | 2.7 MB |
| npm's package as fetched (both, gzip) | 26.9 MB | | | |
| the lifter | 1.66 MB | | 0.40 MB | |
| wasi-libc for threads (crt1, libc, libpthread, libsetjmp, builtins) | 3.9 MB | | 1.07 MB | |
| the base's runtime, compiled | 4.3 MB | | 0.64 MB | |
| innoextract, stripped | 0.99 MB | | 0.24 MB | |
| cabextract | 0.58 MB | | 0.25 MB | |

About 20 MB the first time with brotli (the toolchain is 85% of it), cached afterwards. Of YoWASP's resources the
page used only clang's own headers; the C library came from wasi-sdk's threads sysroot.

### What could not be measured

- **Other browsers** (Firefox, Safari) and a real laptop: only headless Chrome on this VM. The tab needs module
  workers, cross-origin isolation, OPFS and WebAssembly's exception handling (for innoextract).
- **A real network**: the files came from a server on the same machine. The download time is the sizes above over
  the person's connection.
- **Downloads and size limits a person would see**, and saving the result outside the browser (a ZIP, a folder): not
  built. AnyPS5's page (below) shows how.
- **Byte-for-byte equality with a native build**: not possible with YoWASP's clang (LLVM 22) against wasi-sdk 34's
  (LLVM 23). The tab's own builds are the same every time (`3f115fb3…` in all five Narbacular Drop runs).
- **Whether a build continues with the tab closed**: it does not, and no browser feature makes it (a worker ends with
  its last page). Resuming is what is offered.

## The steps

**1. The lifter in the tab.** `crates/lifter` builds for `wasm32-wasip1` with no change but one: its `main` runs the
lift on a thread with a 256 MB stack (the recursive walk to a jump table's bound), and WASI has no threads. On wasm
it now runs the lift on the main thread, and the link gives that thread the 256 MB stack. Native builds are
unchanged. In the page it runs on `browser_wasi_shim`, with the program in a folder in memory. It is 1.4 to 1.9
times slower than native, and 2 s is nothing beside the compile.

**2. The runtime compiled ahead.** Each base's runtime is ours, so its objects can be published beside the image's
files, once per base, guest width, library set and compiler. `pisco build` already caches them by exactly that key
(`build.rs` `compile_cached`). Two small generated files depend on the app: `imports.gen.c` (from
`tools/gen-imports.sh`) and `recipe.gen.c` (from `tools/recipe-gen.py`). The harness took them from the native build.
A real page would generate them in JavaScript (estimate: two days) and compile them in the tab (well under a
second). The app's own code is 97% of the compile.

**3. clang and wasm-ld in the tab.** [YoWASP's clang](https://github.com/YoWASP/clang) is the maintained build: on
npm, it follows LLVM's main branch, and it runs in a browser through its own WASI layer. It is single-threaded, so
parallel compiles are one worker each. Each worker fetches and compiles its own copy of the 74.5 MB module (0.6 to 2.6 s
once it is in the HTTP cache) and holds its own memory. The flags are `pisco build`'s; the lifted C needs
only `rt/cpu.h`, `avx.h`, `modules.h` and five wasi-libc headers. The page links with `wasm-ld` directly (the
arguments clang's driver gives it) against wasi-sdk's threads libraries. With 4 workers on this machine's 2 cores
each piece takes twice as long, as it does natively with 4 jobs.

**The giant function.** One function the lifter writes for Narbacular Drop, `b_4976ca` (shared by six entry points,
0x4976ca to 0x4c318e), is 1.8 MB of C, three quarters of `app_14.c`. clang's time report for that piece: 46% in
CodeGenPrepare, 18% in WebAssembly's register stackify and 18% in register coloring. All three grow faster than the
function. Measured natively on that function alone, in a file of its own:

| Flags | Seconds | Object |
|---|---|---|
| -O1 (today) | about 150 | 1.1 MB |
| -O1, `-mllvm -disable-cgp` | 79.6 | 1.1 MB |
| -O0 | 8.9 | 6.8 MB |
| the rest of `app_14.c` at -O1 | 4.3 | 0.28 MB |

`__attribute__((optnone))` on the function did not help: the back end's level is the file's. So the remedy belongs to
the lifter, not to the page: cap a body's size (split it at a block into functions that tail-call each other), or put a
body over a bound in a file of its own at a lower level. This decides rung 3 for Narbacular Drop. It would also cut the
native build on this machine from 200 s to about 60 s (an estimate: the other 15 pieces on 4 jobs).

*Done since (LP, 2026-12-04):* the lifter writes a body over 128 KB of C as parts, each a function of its own that
returns the label to go on at, run in turn by the function itself (`split_body` in `crates/lifter`). Narbacular
Drop's largest body is now 13 parts, spread over the 16 files. Measured on this machine: the slowest piece 186.8 s →
29.5 s (4 jobs), the lifted C 200.3 s → 82.8 s, `pisco build` 210.0 s → 92.8 s. The app's files are the lock's,
the session's 14 checkpoints are the recorded ones, and the session runs in 5.74 s against 5.66 s.

**4. Extraction in the tab.** No build of innoextract for the browser existed (searched), so one was made:
[build-extractors.sh](builder-in-the-page/build-extractors.sh) builds innoextract 1.9 with Boost 1.86, zlib,
bzip2 and liblzma for wasm32-wasip1. It needed a hand-written `configure.hpp`, `tzset` and `system` answered from
outside the sources, an 8 MB stack, and one kind of exception handling throughout. Chrome refuses a module that mixes
the old instructions with the new ones; Node accepts it. cabextract 1.11 builds with its own `configure` and no change.
Both give the native tools' files byte for byte. In the tab the extraction is about as fast as natively. It holds the
installer and every file in memory: 67 MB for Narbacular Drop, 137 MB for Tag, both well inside the 1 to 2 GiB the
compile needs. The Wise installer of MOHAA's demo (`build.rs` `unwise`) and zip inputs are Rust in `pisco`. They
were not tried; a zip reader in the page is ordinary.

**5. Memory and what is kept.** The renderer's peak is the page plus one clang per worker: 1.1 GiB with one, 1.8 GiB
with four (clang's linear memory for the giant piece is most of it; the native clang needs 649 MB for that piece).
That excludes phones and makes four workers the most worth starting on an 8 GB machine. Kept between visits, in this
origin's OPFS: the objects of a build under the sha256 of their source and flags (a build resumes there), the
`app.wasm` (10.1 MB), and the app's drive files (40.6 MB for Narbacular Drop) once a player reads its drive from
OPFS. The toolchain stays in the HTTP cache, which the browser may evict; Cache Storage or OPFS would keep it. OPFS
is not persisted unless the page asks (`navigator.storage.persist()`). A rung 3 build is per browser and per origin,
as the mocks say ("the app is kept in this browser only").

**6. The other way: the lifter writing WebAssembly itself.** Then no C compiler is fetched (20 MB) and the
giant-function problem goes away; the cost moves to the lifter. What clang does for the lifted C today and the
lifter would have to do itself:

- **structured control flow** from arbitrary `goto`s: a stackifier (or relooper), or a `loop` and `br_table` over
  every label (simple, slower);
- **registers in locals**: SROA keeps the `Cpu` struct's fields in wasm locals between calls (how-it-works.md); the
  emitter must load and store them around calls and exits itself;
- **flags computed only when read**: LLVM removes the flag arithmetic no branch reads, a large share of the code;
- **cpu.h and avx.h**: about 180 inline helpers (x87 with its precision and rounding, SSE, the AVX subset, MMX), each
  written again as an instruction sequence, or called (slower);
- **setjmp landing pads** for exceptions, written as wasm exception handling, and the `GUEST_*` variants (Linux's
  x87, the microvm's MMU and tail calls, DOS's segments, the Ataris).

Estimate, for one person who knows the lifter: **8 to 12 weeks** to a backend that runs Narbacular Drop's session and
the other bases' tests, with code an estimated 1.5 to 3 times slower than clang -O1's. Matching -O1's speed afterwards
is open-ended. A middle road is to emit Binaryen's IR (its relooper and optimizer, about 10 MB as WebAssembly): an
estimated 5 to 7 weeks, its compile time on 16 MB of code unmeasured. Neither is worth starting before the
giant-function fix, which makes the clang route fast enough. Neither is the first milestone.

## AnyPS5, the reference

[AnyPS5](https://boykopovar.github.io/AnyPS5/) converts PS5 apps to Windows or Linux executables wholly in the page.
What a rung 3 page should take from it: it says "Files stay on your device" before anything is chosen; it takes a
folder or ZIPs; it states its limits before the person acts (a 256 MiB budget for results kept in memory, 256 MiB per
executable); it asks the person to confirm before converting; and it offers three ways to save (in memory for small
results, a ZIP written to disk for large ones, which needs desktop Chrome or Edge, and a folder). Its page names no
technique. The numbers above give ours: about 20 MB fetched once, 1 to 2 GiB of memory while building, minutes of
building for a game, the result in this browser only unless saved.

## Recommendation

**Build part of it, after one change to the lifter.** In the tab today: the extraction (innoextract, cabextract), the
lift, the link, and compiling small programs, all measured and correct. Compiling a game like Narbacular Drop works,
but at 7 to 8 minutes on this machine, and the giant function sets that floor, not the browser.

The first real milestone (X1, an estimate of 2 to 3 weeks):

1. The lifter caps the size of a body, so no piece's compile is superlinear (`crates/lifter`; native builds gain too).
   Measured on Narbacular Drop: native build time, and the session's checkpoints unchanged. *Done (LP, above):
   the native build is 92.8 s; in the tab, an estimate of 3 to 4 minutes from the measured ratio.*
2. A clang and wasm-ld for the page built from wasi-sdk's own LLVM, so the page and `pisco build` make the same
   objects. Rule 2 (the same digest twice) then holds across the two. YoWASP's build recipe is the starting point.
3. The base's runtime objects and wasi-libc's published per release under the one origin, next to `/images/` (a
   TODO for the Page workspace's spec of an image over HTTP), and the two generated tables made in JavaScript.
4. The page: `/build?where=web` as the mocks draw it, for recipes whose inputs the person drops. The objects and the
   result are kept in OPFS, and an app built there is played by the same player.

What it is measured by: Narbacular Drop built in the tab with its `app.wasm` equal to `pisco build`'s, and the time
against the native build on the same machine. Before it, what the owner decides: whether rung 3 is worth 20 MB and
about 1.5 GiB of a person's machine for a few minutes.

## The harness

In [builder-in-the-page/](builder-in-the-page/):

- `native.sh`: each piece compiled natively, one at a time or N at once.
- `prep.sh`: the bundle the page reads: the lifter, the program, headers, wasi-libc, the runtime's objects, the
  native objects, a manifest of the flags.
- `page.html`, `page.mjs`, `compile-worker.mjs`: the steps in a tab, each reported as an `X0 {json}` line.
- `drive.mjs`: headless Chrome through its DevTools protocol, the renderer's peak memory from `/proc`, a tab closed
  and opened again.
- `build-extractors.sh`: innoextract and cabextract for WASI.

```sh
cargo build --release -p pisco -p pisco-lifter
target/release/pisco build recipes/narbacular-drop --source narbacular_drop_setup.exe --cache /tmp/ndcache
CARGO_TARGET_DIR=$HOME/wasm-target RUSTFLAGS="-C link-arg=-zstack-size=268435456" \
  cargo build --release -p pisco-lifter --target wasm32-wasip1
d=docs/research/builder-in-the-page
$d/prep.sh /tmp/bundle "/tmp/ndcache/extract/<sha>-innosetup/app/Narbacular Drop.exe" /tmp/ndcache/lift/<key> \
  /tmp/ndcache/rt /tmp/ndcache/gen --split 16 --builtin fmod.dll
(mkdir -p /tmp/m && cd /tmp/m && npm i @yowasp/clang@22.0.0-git20695-13 @bjorn3/browser_wasi_shim@0.4.2)
node $d/drive.mjs /tmp/bundle /tmp/m/node_modules "jobs=4"           # steps=, only=, resume=1, clear=1
# with the extraction too: $d/build-extractors.sh /tmp/x, then prep.sh again with
#   INSTALLER=narbacular_drop_setup.exe INNOEXTRACT=/tmp/x/innoextract.wasm
SAVE=/tmp/page.wasm node $d/drive.mjs /tmp/bundle /tmp/m/node_modules "jobs=4"   # the module, to run or compare
```
