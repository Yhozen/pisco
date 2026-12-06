# Guest memory: wasm32 or wasm64

A guest address is an offset in linear memory (`GP(a)` in `rt/cpu.h`). The build picks the width:
`WIDTH=wasm64 tools/build-app.sh <exe> <out>` (default `wasm32`). The lifter moves images based above 4 GiB
(`0x140000000`, the Windows default) to `0x10000000` using their relocations (`--base` overrides).

A wasm64 build is for a 64-bit Windows app on `base/windows-x64` only, and needs a C library for wasm64, which
wasi-sdk does not ship: `tools/setup-toolchain.sh wasm64` builds one (below). `pisco build` has no width yet: a
recipe cannot ask for wasm64, so an image is always wasm32.

## Memory past 4 GiB (MEM0, 2026-12-06)

`fixtures/memory64` is a mingw x86-64 program (`memory64.exe [--stride=N|--dense] [GiB...]`). For each size it
VirtualAllocs one region and checks it: a word every MiB, each a function of its offset; bytes, 8-byte and
16-byte (SSE) stores across every 4 GiB offset and every 4 GiB address inside the region; SSE loads, stores and
arithmetic at the top; `lock xadd`, `lock cmpxchg`, `lock or`, `xchg` and `lock cmpxchg16b` from 4 threads,
100,000 times each; 4 threads each writing and reading its own quarter; a list of 16,384 nodes spread over the
region in a random order, followed. Every line it prints but `addr:` is independent of where the region is, so it
is compared with Wine's (`fixtures/memory64/expected.txt`). `tests/run.sh memory64` runs it.

| size | Wine | Node, wasm64: highest address | resident (whole process) |
|---|---|---|---|
| 3.9 GiB | same lines | `0x109aaffff` | 312 MiB |
| 4 GiB | same lines | `0x11011ffff` | 287 MiB |
| 4.1 GiB | same lines | `0x11677ffff` | 320 MiB |
| 5 GiB | same lines | `0x15011ffff` | 308 MiB |
| 8 GiB | same lines | `0x21011ffff` | 287 MiB |
| 12 GiB | refused on this machine (`VirtualAlloc`: 8) | `0x31011ffff`, the program's own checks pass | 321 MiB |

Each size runs in a process of its own; every 4 GiB address inside the region is checked too (1 to 3 of them).
The machine has 8 GB and no swap: Linux's overcommit check refuses Wine a 12 GiB commit at once. A dense run
(`--dense`: every byte written) of 8 GiB or more needs a bigger machine, and is still to do.

What it took:

- **A C library for wasm64.** The first runtime was freestanding and could be built either way (§3.2 of
  [journey.md](journey.md): the measurements below); when it was rewritten on wasi-libc with threads (§3.3) the
  wasm64 option went, as wasi-libc is wasm32 only. The repository's history starts after that (its first commit
  already builds wasm32 alone). `tools/wasm64/build-sysroot.sh` now builds wasi-libc (wasi-sdk 34's commit) and
  compiler-rt's builtins (LLVM 23.1.0, wasi-sdk 34's) for `wasm64-wasip1-threads` with wasi-sdk's clang, after
  `tools/wasm64/port-wasi-libc.py`: WASI's pointers and sizes as `intptr_t` (64 bits in wasm64, unchanged in
  wasm32), `<wasi/api.h>`'s wasm32 layout asserts kept for wasm32, the thread entry and stack pointer in i64,
  a pointer-wide `a_cas_p`. About two minutes; `~/tools/wasm64-sysroot-34`.
- **The hosts.** A host reads the module's memory import: a 64-bit one gets a 64-bit shared memory of the
  module's maximum (16 GiB, the JS API's cap; `web/memory64.mjs`). Node's WASI and `host` functions take its
  pointers as BigInts, an iovec as two u64s ([spec/host.md](spec/host.md)).
- **The runtime.** It compiles for wasm64 as it is: host pointers and guest addresses are both 64 bits there.
  A region of 1 MiB or more (VirtualAlloc, big stacks) comes straight from `memory.grow`, not from malloc, so
  it is not written to zero it (`rt/core.c`): before, `rt_valloc` cleared every region, which would have made
  all of 8 GiB resident. A released region is reused, and zeroed then only where a page is not zero already
  (reading a page never written costs nothing on Linux). In wasm32, a request of 4 GiB or more now fails; it
  wrapped to a small block before.
- **`lock cmpxchg16b`** was lifted only for a machine's image, and as two plain halves: it is now lifted for every
  app, under one of 64 spin locks chosen by the 16-byte line (`rt/cpu.h` `X16_LOCK`), as wasm has no 16-byte
  atomic. The fixture's 4 threads count 400,000 exact.
- **Two bugs that wasm32 hid.** `strcasestr` and `malloc_usable_size` were called undeclared, so as functions
  returning `int`: in wasm64 the linker found a signature mismatch and made the call a trap (declared in
  `rt/rt.h`). `fixtures/cxx/eh.cpp` read `e.what()` after its catch block, when the exception is freed; in wasm64
  the exception dispatcher's next allocation took that block. It now compares inside the catch.

The regression apps built as wasm64 in Node: hello 7/7, threads 9/9, cxx 7/7, dll 7/7.

Times (ms) of the fixture's 1 GiB case, Node: wasm32 2,590 (the region zeroed by `memset`), wasm64 492.

## In Chrome (MEM1, 2026-12-06)

The page reads the memory import as Node does (`web/browser/main.js`): a 64-bit module gets a 64-bit shared memory
of its maximum, or of 8 or 4 GiB if the browser refuses that. The workers take BigInt pointers as Node's do, and a
pooled thread's start argument is passed as two 32-bit halves of the control array (`web/browser/worker.js`).
Headless Chrome (Google Chrome on Linux, WebGPU on SwiftShader), `tools/run-chrome.mjs`, the same `app.wasm`:

| size | highest address | resident (Chrome and all its processes) | fixture time |
|---|---|---|---|
| 4.1 GiB | `0x11677ffff` | 1,741 MiB | 502 ms |
| 8 GiB | `0x21011ffff` | 1,725 MiB | 379 ms |
| 12 GiB | `0x31011ffff` | 1,779 MiB | its checks pass |

What it prints is what Node prints, so Wine's (`tests/run.sh memory64` checks 4.1 and 8 GiB). The sum is over
every Chrome process (browser, GPU, renderer, utilities), counted each 50 ms; it does not grow from 4.1 to 12 GiB, as
only the touched pages are resident. The 1 GiB case:
wasm32 1,396 ms, wasm64 276 ms. As in Node, the regions are touched a word every MiB; a dense 8 GiB run in Chrome
is still to do on a bigger machine.

## Reserve, commit, decommit (MEM2, 2026-12-06)

An engine reserves a big range and commits it in pieces as it needs them. `rt/kernel32.c` keeps, for each region
VirtualAlloc gave, a bit a page (4 KiB) for committed and one for decommitted since last zeroed:

- `VirtualAlloc(0, n, MEM_RESERVE)` takes the range (`rt_valloc`) and commits nothing. With `MEM_COMMIT` too, all
  of it is committed. Either way the pages cost no memory until they are written.
- `VirtualAlloc(a, n, MEM_COMMIT)` inside a region marks its pages committed and returns `a` rounded down to its
  page. A page decommitted before is zeroed then (Windows gives it back zero).
- `VirtualFree(a, n, MEM_DECOMMIT)` marks the pages reserved (size 0: from `a` to the region's end). `MEM_RELEASE`
  gives the whole region back.
- `VirtualQuery` answers the run of pages in the same state from the address: `MEM_COMMIT` with the commit's
  protection, or `MEM_RESERVE` with none. Protection is one for the reservation and one for its commits;
  `VirtualProtect` is not kept.

A decommitted page is not given back to the system. Wasm has no way to do it: memory only grows, and the proposal
that would discard pages (`memory.discard`) is not in browsers or Node. A decommitted page that was written stays
resident until it is committed again or its region is released and reused; both zero it, writing only the pages
that are not zero already (`rt_zero_pages`). A page that was never written costs nothing, committed or not.

`memory64.exe --reserve=<GiB>` reserves, commits 1 MiB at every GiB, 128 KiB across every 4 GiB offset and the last
64 KiB, writes and reads them, queries states and sizes at and between them, decommits one piece and commits it
again (zero), then decommits the whole region (`fixtures/memory64/expected-reserve-*.txt`: Wine's output).

| run | where | resident (whole process) | output |
|---|---|---|---|
| `--reserve=12` | Wine | 6 MiB | the reference |
| `--reserve=12` | Node, wasm64 | 100 MiB | the same lines |
| `--reserve=12` | headless Chrome, wasm64 | 1,730 MiB (every Chrome process) | the same lines |
| `--reserve=3` | Wine | | the reference |
| `--reserve=3` | Node, wasm32 | 85 MiB | the same lines |

Wine refuses a 12 GiB `MEM_COMMIT` on this machine (above) but takes a 12 GiB reservation. Node's resident memory
is mostly Node itself.

A wasm32 build could not reserve 2 GiB or more at once before. The C library's `sbrk` takes a signed 32-bit size,
so it refused 2 GiB or more. A 64-bit app's regions of 1 MiB or more now come from `memory.grow` in wasm32 too, as in
wasm64 (`rt/core.c`, `RT_SPANS`). A region that malloc gave is no longer zeroed with `memset`: only pages that are
not zero are written. The wasm32 apps run as before: `tests/run.sh node chrome doom` pass. Doom's 7,123 frames equal
native's, and frame 1817 differs as it did before (journey.md §3).

## The GPU above 4 GiB (2026-12-06)

With the high heap (`HIGH_HEAP=1`) everything the runtime allocates is above 4 GiB: the GPU ring, the fences, a
Direct3D 11 buffer's slots, the descriptor arena, a mapped staging texture, a D3D12 upload or readback buffer. The
GPU path assumed 32 bits in two places, and Direct3D 11 in wasm64 did not run in Chrome: the back end never read the
ring's first record (the compute fixture printed its feature level and nothing more until the timeout).

- **The JS side** indexed typed arrays with `a >>> 2` and `a >>> 0`, which wrap an address past 4 GiB: the ring's
  header, every record, descriptors, a texture's or a buffer's bytes, read-back. Addresses are now numbers to the
  end, word indices `a / 4`. A Uint32Array over a 16 GiB memory has 4 Gi elements and reads past 4 GiB in Node 24 and
  Chrome. `Guest.addr(lo, hi)` (`web/gpu/ring.js`) reads a ring address as `GP()` does: the low 32 bits in a 32-bit
  memory (the console's tags above them dropped, as before), all 64 in a 64-bit one. The hosts say which (`wide`).
- **The ring** carried three guest addresses in one word: a resource's backing (`GPU_R_RESOURCE`, word 11), a
  fence (`GPU_R_SIGNAL`, `GPU_R_WAIT`) and a read-back's destination (`GPU_R_READ_TEXTURE`). Each has a high word now,
  appended, so a record is laid out as before up to it: a resource record of 14 words (the front ends whose
  resources have no backing: DOS, the Ataris, PS5's video out, Android) reads as one with 0 there. `rt/gdk/d3d12.c`
  also cut a console resource's backing with `(u32)`; it is `(uptr)` now, `GP()`'s own reading. The rest already
  went as lo, hi pairs: command-list addresses, descriptor tables, root views, vertex and index buffers, constant
  buffer views, the console's memory operations.
- **D3D12's GPU-only buffers** got addresses from 8 GiB up, "above every guest address": not in wasm64, whose memory
  goes to 16 GiB. They start at 1 TiB there (wasm32: unchanged).

`tests/run.sh d3d11w64` builds the Direct3D 11 fixtures and `fixtures/d3d12/copy.c` (Direct3D 12: buffer copies
through the GPU, a fence signalled on one queue and waited on by another) as wasm64 with the high heap. In the null
back end's trace every buffer's guest memory is above 4 GiB (the lowest at `0x100165e00`, copy's upload buffer; in wasm32 they are below 10 MiB).

| fixture | Node, strict (wasm32 / wasm64) | Chrome: pixels more than 2 levels from Wine's (wasm32 / wasm64) |
|---|---|---|
| triangle | Wine's lines / the same | 0.00 % / 0.00 % |
| cube | the same / the same | 0.80 % / 0.80 % |
| rtt | the same / the same | 0.30 % / 0.30 % |
| textures | the same / the same | 0.00 % / 0.00 %, its lines Wine's |
| msaa | the same / the same | 0.00 % / 0.00 %, its lines Wine's |
| compute | the same / the same | its 64 items, sum and checksum Wine's, both |
| copy (D3D12) | Wine's lines / the same | Wine's lines, both |

## Measured (2026-11-24, Node 24 / V8, this VM, `fixtures/bench`, ms, best of 3)

| workload | native x86-64 | wasm32 | wasm64 | wasm64, memory above 5 GiB |
|---|---|---|---|---|
| calls (fib 32) | 7 | 40 | 40 | 46 |
| bytes (FNV, 64 MB) | 123 | 179 | 225 | 251 |
| sort (heapsort, 2M u32) | 325 | 968 | 1132 | 1332 |
| float (4x4 transform) | 34 | 90 | 131 | 139 |
| memory (20M random loads) | 181 | 220 | 227 | 234 |

- wasm64 costs 0–45 % over wasm32 here: 64-bit memories need explicit bounds checks.
- Growing a wasm64 memory past 5 GiB and touching ~200 MB of it: 157 MB resident. Address space that
  is never touched costs no RAM in V8 on Linux, so an app's large reservations are cheap in wasm64.

Again on 2026-12-06 with the runtime on wasi-libc (`fixtures/bench` built both ways, Node 24.22, best of 5) on a
machine shared with four other builds (load 6 on 4 cores), so the spread is wide: native, wasm32, wasm64 calls 5,
97, 72; bytes 211, 339, 301; sort 791, 1,787, 1,501; float 34, 120, 183; memory 243, 374, 374. No width is
faster across the board here; the quiet numbers above stand until a quiet machine measures again.

## What decides it for an app

- **wasm32 is enough** if the app's reservations plus commit fit below ~3.7 GiB (4 GiB minus the
  runtime and the low guard). Data point: Minecraft's GPU memory fit XCL's default 2 GiB unified window
  (XCL `HANDOFF.md`); its total commit and reservations are not known yet — the first run measures them.
- **wasm64 is needed** for anything larger, and for apps that reserve big ranges up front (XCL saw
  streaming pools reserved without commit and physical pages mapped into them).
- Browsers: wasm32 memories go to 4 GiB in Chrome, Firefox and Safari; wasm64 (memory64) is in Chrome
  133+ and Firefox 134+, capped at 16 GiB by the JS API, and **behind a flag in Safari**. A wasm64 build
  rules out WKWebView, so the macOS app would have to ship Chromium instead of using the system web view.

Plan: stay wasm32 by default, keep every guest address going through `GP()`, and switch per app when
the first run's peak shows it needs more.

## 32-bit apps: an image that must load low

A 32-bit exe usually wants `0x400000`, and an old one often has no relocations, so it cannot be moved above
the runtime as 64-bit images are. `tools/build-app.sh` gives such an app a gap instead (checked with
wasi-sdk 34's linker):

```
0 .. IMAGE_LOW            the runtime's own stack (--stack-first, -z stack-size: at most 8 MiB)
IMAGE_LOW .. IMAGE_HIGH   the app's images: the exe where it was linked, its DLLs after it
IMAGE_HIGH (to 1 MiB) ..  the runtime's data (--global-base), then its heap, which the guest's memory comes from
```

`IMAGE_LOW` / `IMAGE_HIGH` come from the lifter (`app.env`). Guest allocations stay below 2 GiB, as a program
that is not large-address-aware expects. Addresses below `0x10000` are not a trap in wasm: a null pointer
read returns the runtime's stack bytes (a known limit, as for 64-bit apps).
