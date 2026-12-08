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
status: research (X0), done; its measurements are folded (docs/folded.md#builder-x0). The plan that follows from it (X1 and the store's S6) is docs/building-in-the-page.md. The harness is in builder-in-the-page/; nothing of it is in web/
---

# A build in the page: measured

Can a person drop their own installer on a web page and get a running app, with nothing installed (rung 3 of
[design/store.md](../design/store.md#rung-3-nothing-installed-your-own-file))? X0 ran each step of `pisco build` in
a tab, on hello32 and on Narbacular Drop. **Yes, it runs:** Narbacular Drop was built in Chrome from DigiPen's
installer in 515 s against 210 s natively, and its module plays the recipe's session with the 14 recorded
checkpoints; hello32 builds in 8 s. Compiling was nearly all of the time, and one giant lifted function most of
that (1.8 MB of C, about 150 s at -O1 natively), which the lifter now writes as parts (LP). The measurements, the giant function, and the other way (the lifter writing
WebAssembly itself) are in [folded.md](../folded.md#builder-x0). What follows is what the plan
([building-in-the-page.md](../building-in-the-page.md)) still stands on.

## What is fetched, and what compresses

([builder-in-the-page/](builder-in-the-page/) has the files that made these.)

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

About 20 MB the first time with brotli (the toolchain is 85% of it). The site sends gzip copies, not brotli, so
from it this is about 30 MB, cached afterwards. Of YoWASP's resources the page used only clang's own headers; the C
library came from wasi-sdk's threads sysroot.

## What could not be measured

- **Other browsers** (Firefox, Safari) and a real laptop: only headless Chrome on this VM. The tab needs module
  workers, cross-origin isolation, OPFS and WebAssembly's exception handling.
- **A real network**: the files came from a server on the same machine. The download time is the sizes above over
  the person's connection.
- **Downloads and size limits a person would see**, and saving the result outside the browser (a ZIP, a folder): not
  built. AnyPS5's page (below) shows how.
- **Byte-for-byte equality with a native build**: not possible with YoWASP's clang (LLVM 22) against wasi-sdk 34's
  (LLVM 23). The tab's own builds are the same every time (`3f115fb3…` in all five Narbacular Drop runs).
- **Whether a build continues with the tab closed**: it does not, and no browser feature makes it (a worker ends with
  its last page). Resuming is what is offered.

## What the steps need

**The runtime.** Each base's runtime is ours, and its objects do not depend on the app. Compiling the base's 36
files took 6.4 s of the native build's 210 s; X0's page took them compiled ahead. Two small generated files depend
on the app: `imports.gen.c` (`tools/gen-imports.sh`) and `recipe.gen.c` (`tools/recipe-gen.py`); X0 took them from
the native build. Since X0, read against the code (2026-12-08):

- `compile_cached`'s key (`crates/pisco/src/build.rs`) is per source file and its flags hold the checkout's
  absolute paths, so it cannot name objects published for everyone. The plan compiles the runtime in the page
  instead (about 15 s, once).
- `imports.gen.c` needs, for a 32-bit app, the stdcall sizes of llvm-mingw's import libraries
  (`tools/stdcall-sizes.sh`, `apis/i686`) and the exact order of `LC_ALL=C sort -u`. The registry is no longer
  compiled in.

**clang and wasm-ld in the tab.** [YoWASP's clang](https://github.com/YoWASP/clang) is the maintained build: on
npm, it follows LLVM's main branch, and runs in a browser through its own WASI layer. It is single-threaded, so
parallel compiles are one worker each; each worker fetched and compiled its own copy of the 74.5 MB module (0.6 to
2.6 s once in the HTTP cache) and held its own memory. The page linked with `wasm-ld` directly (the arguments
clang's driver gives it) against wasi-sdk's threads libraries. With 4 workers on this machine's 2 cores each piece
took twice as long, as it does natively with 4 jobs. Since X0: c669b2c3 added six `-mllvm` limits to
`pisco build`'s flags and changed the lifted C, so the compile times are measured again; the image's config records
clang's `--version` line and `pisco`'s version, so equal objects are not yet an equal digest.

**Memory and what is kept.** The renderer's peak is the page plus one clang per worker: 1.1 GiB with one, 1.8 GiB
with four (clang's linear memory for the giant piece was most of it; the native clang needed 649 MB for that piece).
That excludes phones and makes four workers the most worth starting on an 8 GB machine. Kept between visits, in this
origin's OPFS: the objects of a build under the sha256 of their source and flags (a build resumes there), the
`app.wasm` (10.1 MB), and the app's drive files (40.6 MB for Narbacular Drop) once a player reads its drive from
OPFS. The toolchain stays in the HTTP cache, which the browser may evict; Cache Storage or OPFS would keep it. OPFS
is not persisted unless the page asks (`navigator.storage.persist()`). A rung 3 build is per browser and per origin,
as the mocks say ("the app is kept in this browser only").

## AnyPS5, the reference

[AnyPS5](https://boykopovar.github.io/AnyPS5/) converts PS5 apps to Windows or Linux executables wholly in the page.
What a rung 3 page should take from it: it says "Files stay on your device" before anything is chosen; it takes a
folder or ZIPs; it states its limits before the person acts (a 256 MiB budget for results kept in memory, 256 MiB per
executable); it asks the person to confirm before converting; and it offers three ways to save (in memory for small
results, a ZIP written to disk for large ones, which needs desktop Chrome or Edge, and a folder). Its page names no
technique. The numbers above give ours: about 30 MB fetched once, 1 to 2 GiB of memory while building, minutes of
building for a game, the result in this browser only unless saved.

## The harness

In [builder-in-the-page/](builder-in-the-page/):

- `native.sh`: each piece compiled natively, one at a time or N at once.
- `prep.sh`: the bundle the page reads: the lifter, the program, headers, wasi-libc, the runtime's objects, the
  native objects, a manifest of the flags.
- `page.html`, `page.mjs`, `compile-worker.mjs`: the steps in a tab, each reported as an `X0 {json}` line.
- `drive.mjs`: headless Chrome through its DevTools protocol, the renderer's peak memory from `/proc`, a tab closed
  and opened again.
- `build-extractors.sh`: innoextract and cabextract for WASI (`pisco` reads installers itself now).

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

The harness's object key leaves out clang's version and `pisco build`'s newer flags (`-mllvm` limits,
`-ffile-prefix-map`), and runs the extraction, the lift and the link on the page's own thread; the plan's builder
does not.
