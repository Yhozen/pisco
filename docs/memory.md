# Guest memory: wasm32 or wasm64

A guest address is an offset in linear memory (`GP(a)` in `rt/cpu.h`). The build picks the width: a recipe's
`[hints.pisco] width = "wasm64"` for `pisco build`, `WIDTH=wasm64 tools/build-app.sh <exe> <out>` without one
(default `wasm32`). The lifter moves images based above 4 GiB (`0x140000000`, the Windows default) to `0x10000000`
using their relocations (`--base` overrides).

A wasm64 build is for a 64-bit Windows app on `base/windows-x64` only, and needs a C library for wasm64, which
wasi-sdk does not ship: `tools/setup-toolchain.sh wasm64` builds one (below).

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

A wasm64 build needs a C library for wasm64 (`tools/wasm64/build-sysroot.sh` after `tools/wasm64/port-wasi-libc.py`;
`tools/setup-toolchain.sh wasm64` puts it in `~/tools/wasm64-sysroot-34.1`) and hosts that make a 64-bit memory and take
BigInt pointers ([spec/host.md](spec/host.md), `web/memory64.mjs`). A 64-bit app's regions of 64 KiB or more (until
2026-12-24, of 1 MiB) come straight from `memory.grow` (`rt/core.c`, `RT_SPANS`) and are not written to zero them; a
released one is reused and zeroed only where a page is not zero (`rt_zero_pages`): [below](#small-regions-2026-12-24). A
Linux app's are still those of 1 MiB or more ([why](#who-may-grow-the-memory-2026-12-21)). In wasm32 a request of 4 GiB or more fails. `lock cmpxchg16b`
runs under one of 64 spin locks (`rt/cpu.h` `X16_LOCK`). How it was built and the bugs it found:
[folded](folded.md#memory-mem0-what-it-took).

The library's folder was `wasm64-sysroot-34` until 2026-12-07: the port read each import's declaration with its type
and name on one line, and `poll_oneoff`'s are on two, so its four pointers were still cut to 32 bits. A sleep
(`nanosleep`: `Sleep`, the mixer's thread) from a thread whose stack is above 4 GiB, as every thread but the first is
with the high heap, gave the host the address less 4 GiB: it read a time of 0 there, did not wait, and wrote its count
of events (a word of zeros) there. The thread span. Found in a Chrome trace of ezEngine's Testing Chambers
([ezengine.md](ezengine.md#threads-that-did-not-sleep)). The port now takes the two lines, counts the declarations it
read against those there, and stops if a wrapper still cuts a pointer or a size; `fixtures/memory64 --where`'s thread
sleeps five times 20 ms and checks the time (0 ms with the old library with the high heap, `tests/run.sh memory64`).
A new folder name, so the old library is not used by mistake.

## Who may grow the memory (2026-12-21)

Every thread of an app shares one memory. **One function hands out new memory, under one lock: `rt_memory_take`
(`rt/core.c`).** Nothing else in the runtime calls `memory.grow`, or takes the memory's size for the place of new pages.

| who asks it | for what | what it holds then |
|---|---|---|
| `sbrk`, called by `malloc` only (`rt/core.c` for 64-bit apps, `rt/process.c` for 32-bit ones) | the C heap and everything the runtime allocates | `malloc`'s lock |
| `span_take`, 64-bit apps | regions of 64 KiB and more, and all at multiples of that; a Linux app's of 1 MiB and more | `mem_lock` |
| the loader, by `rt_memory_past` | the place of an image linked above the runtime | nothing: there is one thread yet |

`end_lock` is the last one taken: nothing is locked under it. Two exceptions grow the memory without it, before the
app has a thread: the host for a snapshot (`web/state.mjs`), and the C library's own `sbrk` in the bases that are
neither 64-bit nor Windows.

**The end and the size.** `rt_memory_end()` is where the memory handed out ends. The module's memory goes on past it: when
less than 256 MiB is left there, it is grown to 512 MiB (32 and 64 until 2026-12-22). Near the module's most half of that is
tried, then a quarter, and so on, and last just what is needed: a request fails only when that fails. The memory figures of the logs (`SW_D3D11_STATS`, a refused allocation) are the end,
as before. The size a browser or `memory.size` shows is up to 512 MiB more; those pages are untouched.

**A Linux app has no reserve** (`GUEST_LINUX`, since 2026-12-24). Its processes have one thread each, so there is no other thread whose
note could be old. And a `fork` copies the memory whole, up to `memory.size`: the copy writes every page, so the untouched ones cost memory
there. With the reserve of 512 MiB, neofetch (82 forks) took Node to 14.9 GB in seven seconds on CI's machine, which has 16, and
was ended. `tests/run.sh linux` checks the size of each memory that `fixtures/linux-proc` is given.

For the same reason its `mmap` of less than 1 MiB is a block of `malloc`'s. While there is room, that is inside the 64 MiB a
process starts with, and not new memory at the end (for a day, from 2026-12-24 on, it was that from 64 KiB on). A process
whose small mappings fit there forks at 72 MiB, its stack's 8 included; with more of them `malloc` makes the memory larger.
The page gives an ended process's memory only to a process of just that size ([neofetch.md](neofetch.md)). A program of
60,000 blocks of 16 to 255 bytes, which musl's `malloc` takes partly in pieces of 64 KiB, forked seven times at 72, 72.06,
72.31, 72.56, 72.81, 73.06 and 73.25 MiB with the limit at 64 KiB, and seven times at 72 with it at 1 MiB (Node).

**Why ahead.** V8 lets a thread use pages that another has just added in plain loads and stores only. Its atomics,
`memory.copy` and `memory.fill` (`memcpy`, `memset`, `calloc`) check against the thread's own note of the memory's
size and trap ("memory access out of bounds") until it is renewed. `memory.size` reads the same note. A call to a function
renews it, and so does `memory.grow(0)`. Measured in Node 24 with 80 lines of C and none of the runtime, a page added on
one thread and used at once on another, wasm32 and wasm64: 10,000 of 10,000 pages work with a store; an atomic add, a fill
and a copy trap at the first or second page of every run. In Chrome 159 the same test never traps (18 of 18 runs). With the reserve, a page of a request
of 256 MiB or less was added by an earlier growth. A larger region may still have pages that are new: the thread that asked for it can use
them, and another one can after its next call.

**What the reserve does not cover.** A thread that the system stops for as long as others need to take more than the reserve
comes back with a note older than the reserve. `calloc` was hit by it: between the start of the library's `malloc` and its
lock nothing renews the note, so the block could lie in memory the thread did not know of, and the fill trapped. (Waiting
for the lock is safe: the loop looks at every turn.) Seen once in CI on 2026-12-22, in `memgrow` itself, and forced since
by `fixtures/memgrow/note.c`, the runtime before the fix and 32 MiB of reserve, runs that trapped. Node 24 on CI's machine at wasm32; Chrome
159.0.8154.113, headless, on one Mac, at wasm32 and wasm64 together:

| what the thread does in the new memory | Node | Chrome | now |
|---|---|---|---|
| takes blocks with `calloc`, 16 threads, beside 48 MiB of regions at a time | 15 of 40 | 0 of 20 | covered (0 of 40) |
| `rep stosb` on a pointer another thread hands it, after a long fill of its own | 5 of 5 | 0 of 20 | not covered |
| `lock xadd` there | 5 of 5 | 0 of 20 | not covered |
| the C library's `memset` there, a call | 0 of 5 | 0 of 6 | safe |
| a plain store there | 0 of 5 | 0 of 6 | safe |

The last four hold the thread in one long fill while 160 MiB are added, so they do not depend on chance. On that Mac Node
trapped in 12 of 12 runs of `rep stosb` and `lock xadd`, wasm64 included. So Chrome differs, not the machine. Why is not known,
and another version of Chrome or another browser may do as Node does. Since then the runtime
compares the end of each block and region it takes with the note, and renews it if it is older (`rt_memory_seen`,
`rt/rt.h`). **Not covered but by the reserve:** the copy inside the library's `realloc` when it moves a block, and an
atomic, `rep stosb` or `rep movsb` of the app on memory that another thread took. `malloc`'s own headers are plain stores.

**The reserve's size** (2026-12-22, Node 24.24 on CI's machine, wasm32; what is certain is half of what is grown). Resident is an idle 64-bit app's,
the time is of one grow with no other thread running:

| certain | `calloc` without the comparison | held cases (160 MiB) | resident | addresses | a grow |
|---|---|---|---|---|---|
| 32 MiB | 15 of 40 | 10 of 10 | 80 MiB | 10,265 MiB | 0.013 ms |
| 256 MiB | 0 of 40 | 0 of 10 | 80 MiB | 10,266 MiB | 0.014 ms |
| 1,024 MiB | 0 of 40 | 0 of 10 | 80 MiB | 10,266 MiB | 0.017 ms |

In headless Chrome on a Mac (159.0.8154.113) the page's process of an idle app, `VirtualAlloc` of 4 MiB and `malloc` of 2, three
runs each: 119 to 121 MB with each of the three sizes, wasm32 and wasm64. The page's own figure for the memory was 320, 768
and 2,304 MiB, so the reserve was there and cost nothing.

It is 256 MiB since then. That makes the cases above rarer in Node and does not end them: a thread that is held while others
take more than that still traps. Not measured: a large game at work with it, and Windows, where memory that is added and not
touched may count against the system's limit.

**A known limit: a region larger than the certain part.** Its pages are new when it is taken. The thread that took it knows of them;
another thread's first atomic or fill there can trap, if it has made no call since, where the engine behaves as Node does.
Rise of the Tomb Raider takes 3,072 MiB in one piece 1.0 s after its start ([the engine's own
reservation](rise-of-the-tomb-raider.md)), 84.4 MiB at 1.6 s, and then nothing of 64 MiB or more in the 200 s up to the first
level. No reserve covers 3 GiB sensibly, and in play nothing came near 256 MiB, so the size stays. Chrome 159 did not trap in the
held cases above.

**`malloc`'s heap.** wasi-libc's `malloc` assumes that nobody else grows the memory: it asks for a piece in two parts,
and reads the end of a new piece from `sbrk(0)`. Regions break both. So 64-bit apps have an `sbrk` of their own, under which
it asks for whole pieces, and which answers with the end of its last piece. A 32-bit app has no such regions: its
`sbrk` gives the addresses it gave.

**The stack of a thread that has ended** goes back, in 64-bit Windows apps (`thread_main`, `rt/process.c`): the range is a
region's, so it is released under `mem_lock` and a later thread or region takes it. This is after the last guest code of the
thread, whether its function returned or it called `ExitThread`, and before anyone who waits for it is told. The runtime has
no `TerminateThread`; a trap ends the app. A stack taken again is zeroed first, as a new one is. The thread's object,
its exit code and its thread block (TEB) stay, for a handle or another thread that reads them late. 600 threads, eight at a time: 600 stacks and
664 MiB before; 32 stacks at most after. The check in `fixtures/win64api` starts 240 ([why not more](#open)).

**In a 32-bit app** a stack is a block of the app's heap, so what becomes of it moves the blocks made later ([where the
heap starts](#32-bit-apps-an-image-that-must-load-low)), and when a thread ends is chance. The 32 threads that ended last are
therefore left as they are, and an app that never has more keeps its layout. Past them (2026-12-31) a new thread takes the stack of
the one that ended first, zeroed, and once no handle of that one is left its object, its TEB and its blocks of thread-local data are
freed (not while it owns a mutex). Until then all of it was kept: [Strife](strife.md#its-memory) starts a thread for each name it looks
up, and a thousand of them were a quarter of its 4 GiB. `fixtures/win32api` starts 240.

Until 2026-12-21 `span_take` read the memory's size and took the pages after it, and `malloc` had the C library's `sbrk`.
`fixtures/memgrow` (`tests/run.sh memgrow`): threads that take blocks and regions at once. With the old code its first
version failed in each of 10 runs, 64-bit: about 600 of 7,600 pieces lay on another. With one owner but no reserve, 6 of 70
runs trapped in `calloc`, in Node; with the reserve, none of 60, which was too few: CI saw one
(above). The program as it is now finds the race in every run too
(5 of 5), and the missing reserve in 3 of 30 at wasm32 and 5 of 30 at wasm64: a single pass says little about that one. Its
32-bit build passes on the old code as well.

### Open

- An earlier version of `memgrow`, 32-bit, ended in Node with "Maximum call stack size exceeded" now and then, on the
  old runtime and the new one. It had two threads that spin while they hand blocks to each other, a part since removed. The same
  program did not show it in 41 further runs, so there is no trace, and the cause is not known.
- **Node on Linux stalls when it has started some 430 to 600 workers**, one for each thread of the app. Measured on CI's
  machine (4 cores, Node 24.24) with 601 threads, eight at a time, twice each, whole runs in seconds:

  | stacks | host's clock | virtual clock |
  |---|---|---|
  | given back | 17.0, 62.8 | 15.9, 63.3 |
  | kept | 83.5, 60.5 | 67.6, 15.4 |

  A round of eight takes 0.15 s, then some rounds take 1 to 31 s, and after them it is mostly fast again. The runtime has
  asked for the worker by then and Node has not started it; the process is busy (90 to 134 s of kernel time in a
  slow run). On the virtual clock a stall of a second is answered with "the frame thread has waited a second of the
  host's time", and the clock moves. Not seen in a run's first 320 threads, nor on a Mac (8 cores). Why: not known.

  All of that is from before 2026-12-27, when the worker of an ended thread stayed until the app ended. Since then it goes, and
  2,000 threads, eight at a time, had no such stall on another machine (4 vCPUs, Node 24.22): the slowest round took 0.4 s. Not measured
  again on CI's.

- **The page keeps 32 workers ready for new threads** (`POOL`, `web/browser/main.js`), and starts the next one only when one
  is taken. An app that starts more at once waits for the next worker, some 20 ms, inside `CreateThread` (`spawn`,
  `web/browser/worker.js`). Until 2026-12-25 it was refused instead: `CreateThread` returned 0, which Windows does not do
  for that, and an app that did not ask again went without the thread. Node refused none of 1,500.

  32 is not the most an app can have: 256 threads that all stay were given (headless Chrome, 4 cores, 8 GB), for about
  1 GB of the computer's memory. When the page has asked the browser for every worker and none is ready after some 10 s, it has no
  more to give: that start is refused, and the next ones at once, until a worker is ready again. So an app is held 10 s for
  each time the page runs out, not for each thread. `pthread_create` holds the C library's lock of the thread list
  meanwhile, and a thread needs it to end. In a browser that queues new workers until old ones go, a start at that limit
  waits its 10 s and is refused, though threads were about to end. Chrome was not seen to do that.

  A refused thread gives back what it had taken since 2026-12-22 (`thread_undo`, `rt/process.c`). Before, its stack stayed.
  Measured in headless Chrome on a Mac with 1,500 threads, eight at a time, on the runtime before that change:

  | | refused | regions' addresses grew by | the tab's memory, start to end |
  |---|---|---|---|
  | asked again after 1 ms | 2,358 | 2,383 MiB | 125 to 1,181 MB |
  | 60 ms after each round | 0 | 0 | 139 to 268 MB |

  All 1,500 ended with the right code, and no round took longer than 63 ms: the stall of Node on Linux was not seen here.
  Without refusals 0.09 MB stays for a thread: some 24 KB of it is the app's (its thread object, TEB and TLS blocks), the
  rest is the browser's. What holds that is not known; a garbage collection did not free it. `tests/run.sh threadsend`
  starts 64 at once, then 40 while the starter holds a lock they take, and fails if one is refused: before the change
  5,411 and more requests for the first 64 were (each asked again until it was given).

**A proposal, not built:** use the worker of a thread that has ended for the next one. On a Mac, Node takes 34 ms from the
request for a thread to its first instruction (median of 600), nearly all of it the start of the worker. The page has a
pool of workers made ahead, but ends each with its thread. It may avoid the stall as well; that would have to be measured. The limit of 32 is the same work.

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
only the touched pages are resident. The fixture's 1 GiB case:
wasm32 1,396 ms, wasm64 276 ms. As in Node, the regions are touched a word every MiB; a dense 8 GiB run in Chrome
is still to do on a bigger machine.

## Reserve, commit, decommit (MEM2, 2026-12-06)

An engine reserves a big range and commits it in pieces as it needs them. `rt/kernel32.c` keeps, for each region
VirtualAlloc gave, a bit a page (4 KiB) for committed and one for decommitted since last zeroed:

- `VirtualAlloc(0, n, MEM_RESERVE)` takes the range (`rt_valloc`) and commits nothing. With `MEM_COMMIT` too, all
  of it is committed. Either way the pages cost no memory until they are written.
- `VirtualAlloc(a, n, MEM_COMMIT)` inside a region marks its pages committed and returns `a` rounded down to its
  page. A page decommitted before is zeroed then (Windows gives it back zero).
- `VirtualFree(a, n, MEM_DECOMMIT)` marks the pages reserved (size 0, with the region's start: all of them).
  `MEM_RELEASE` gives the whole region back.
- What Windows refuses is refused since 2026-12-25: a place reserved twice, a release with a size or by an address inside
  a region, a decommit where no region is ([spec](spec/platforms/windows.md#regions)). Until then a second reservation
  got the first one's memory, and a release with a size gave the region back while the program still used it.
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
so it refused 2 GiB or more. A 64-bit app's regions of 1 MiB or more (of 64 KiB since 2026-12-24) now come from `memory.grow` in wasm32 too, as in
wasm64 (`rt/core.c`, `RT_SPANS`). A region that malloc gave is no longer zeroed with `memset`: only pages that are
not zero are written. The wasm32 apps run as before: `tests/run.sh node chrome doom` pass. Doom's 7,123 frames equal
native's, and frame 1817 differs as it did before (journey.md §3).

## Small regions (2026-12-24)

`VirtualAlloc` places a region at a multiple of 64 KiB, and some allocators take all their memory in regions of just that
size (Unreal Engine's: 13,580 in the first minute of Gothic 1 Remake's world, and 8,000 more of up to 1 MiB). Until now
`malloc` gave those of less than 1 MiB. It writes a header before each block, so the next block of 64 KiB cannot start
where the last one ends: up to 64 KiB were lost between two of them. And what a large region left when it was released, only
other large ones took.

All regions of a 64-bit app that are 64 KiB or more (a Linux app's: 1 MiB or more), or at a multiple of that, are now kept
in units of 64 KiB: a bit for
each unit that is free, and a tree over the bits' words that knows the longest free run in each half, quarter, ... of the
memory. A region gets the lowest place that is long enough. Finding it, and giving one back, takes one way through the
tree (12 steps for 16 GiB) and no `malloc`.

A region that takes a released place is checked for bytes that are not zero in the pages it asks for, not in the rest of its
last unit: nobody is given that rest while the region lives, and once it is released the whole unit is checked before the
next one has it. Until 2026-12-25 whole units were checked. In Node on an M1, a region of 4 KiB taken, written once and
released: 0.4 to 0.6 us, 2.6 to 4.1 before (`memgrow speed`, of `fixtures/memgrow`).

Measured in Chrome on an M1 with 16 GB, two minutes after the start, in the same place of the game's world:

| | before | after |
|---|---|---|
| the app's regions | 2,414 MiB | 2,431 MiB |
| free between them, or after large ones | 958 MiB in ranges of 64 KiB and more, and what `malloc` lost | 87 MiB |
| the module's memory (383 MiB of the difference are Direct3D 11's: its default buffers have one copy now) | 6,200 MiB | 4,080 MiB |
| the page's process | 9.0 GB | 7.1 GB |

`tests/run.sh memgrow` takes 3,000 small regions, lets every second one go and takes 1,500 more: each is zero when it is
given, nothing lies on another, nine in ten lie beside each other, and nine in ten of the later ones are in places let go.

## Small blocks of a 64-bit app (2026-12-30)

`HeapAlloc`, `HeapFree` and `HeapReAlloc` took two locks of the whole process for each block: `malloc`'s, and that of the
table with the size each block was asked for. `HeapReAlloc` held the second while it copied. In Horizon's flight
([horizon.md](horizon.md#fewer-long-frames)) the threads waited for them for 1.7 of the 11.9 s they were busy.

- **Blocks up to 1 KiB** that are freed stay with the thread, for its next one of that size (`rt/kernel32.c`,
  `heap_take` and `heap_give`). A thread keeps at most 64 of a size. It gives the others 32 at a time to a store all
  threads take from, which holds up to 1 MiB of a size; the rest goes back to `malloc`. A thread that ends gives back all.
- **The table of sizes** is in 64 parts by address, each with its lock.
- `HeapReAlloc` leaves a block where it is when it has the room and stays at least half full.

They are `malloc`'s own blocks still, so `free` takes them anywhere in the runtime.

A 32-bit app's heap is as it was: its blocks stay where `malloc` lays them out, and its table is one part.

`fixtures/heaps` (`tests/run.sh heaps`): eight threads that free each other's blocks, 122 to 124 ms and 289 to 297 before
(M1, Node, three runs each).

## wasm64 images and the high heap (MEM3, 2026-12-06)

**A recipe asks for wasm64** with `[hints.pisco] width = "wasm64"` (`windows-x64` only; [spec/recipe.md](spec/recipe.md)).
`pisco build` then compiles the lifted code and the runtime for `wasm64-wasip1-threads` against the C library of
`tools/setup-toolchain.sh wasm64` (or `WASM64_SYSROOT`), and links a 64-bit memory of at most 16 GiB. The lift key
and the runtime objects' keys include the width, so wasm32 and wasm64 builds of the same app share no object. The
image's config says `guest.memory64: true` ([spec/image.md](spec/image.md#the-config)). Node, the page and `pisco run`
make a 64-bit memory for it, and refuse an image whose config and module disagree (`web/memory64.mjs`).
`tests/memory64/recipe` is the fixture as such an image.

**The high heap.** `PISCO_HIGH_HEAP=1 pisco build` (or `HIGH_HEAP=1` with `WIDTH=wasm64 tools/build-app.sh`) links the
runtime's data at 4 GiB (`--global-base`), so its heap comes after it. Everything `malloc`, `HeapAlloc` and
`VirtualAlloc` give, and the threads' stacks, are then past 4 GiB. The images stay at `0x10000000`, in the gap
between the runtime's stack and its data, as a 32-bit app's do (`rt/process.c`). The memory starts at 4 GiB + 64
MiB. Pages never touched cost nothing, so a run uses what it did before. Wine already places a 64-bit app's heap
and regions above 4 GiB. `memory64.exe --where` printed `HeapAlloc 0x115b3c1720` there. Under the high heap the
same call printed `0x100159010`.

What was cut to 32 bits and showed under the high heap, or would have:

- The addresses of the GPU ring, the mixer's ring and the two input blocks (`host_gpu_open`, `audio_open`,
  `win32_input_open`, `input_open`) were `u32`. They are `uptr` now: an i64 in wasm64, as for every other pointer
  ([spec/host.md](spec/host.md)).
- The GPU ring's records carried guest addresses (a resource's backing, fences, read-backs) as one 32-bit word.
  They have a high word now ([The GPU above 4 GiB](#the-gpu-above-4-gib-2026-12-06)).
- `GetFileInformationByHandle`'s file index kept the low half of an address. It now writes both halves.

Built this way, hello 7/7, threads 9/9, cxx 7/7 and dll 7/7 pass in Node (`WIDTH=wasm64 HIGH_HEAP=1
tests/regress.sh`). The fixture's `--where` prints what Wine prints, in Node and in Chrome. Its
`--lowmem` prints what Wine prints in Node.

**ezFoundation's start.** ezEngine's Dev build reserves all of the address space below 4 GiB when it starts
(Bruce Dawson's trick). It calls `VirtualAlloc(MEM_RESERVE)` from 256 MiB down to 1 MiB, then `HeapAlloc` from 64 KiB
down to 16 bytes. Each size repeats until a block at or above 4 GiB comes back. In wasm32 no block is ever there,
so it takes the whole memory and the app dies. `memory64.exe --lowmem` does the same:

| run | reserved | first block past 4 GiB: VirtualAlloc, HeapAlloc | resident |
|---|---|---|---|
| Wine | 0 MB: its first blocks are already past 4 GiB | `0xf8ae410000`, `0xf8ae3126b0` | |
| Node, wasm64 | 3,894 MB (15 reservations, 883 heap blocks) | `0x100120000`, `0x110120010` | 86 MiB |
| Node, wasm64, high heap | 0 MB | past 4 GiB from the first | 84 MiB |

The reservations come from `memory.grow` and are never written, so 3.9 GB reserved stays sparse.

**Doom is not built as wasm64.** `tools/build-app.sh` still refuses it, and so does `pisco build` (`width` is for
`windows-x64`). The Xbox's graphics memory (`rt/xbox-series/xmem.c`) gives addresses with a tag in bits 32 to 35. The
tag names one of four 4 GiB windows, and the runtime and the GPU back ends keep only the low half (`lo32` in
`web/gpu/memops.js`, `(u32)` in `rt/gdk/d3d12.c`). In wasm64 those bits are part of the address. Making it work
needs another tag scheme (above 16 GiB, masked in `GP()` for that base alone), the back ends reading 64-bit
addresses, and FFmpeg's decoders built for wasm64. That is not small. Doom as wasm32 is unchanged by this change
(`tests/run.sh doom`: 7,123 frames equal native's in Node and in Chrome, frame 1817 differs as before).

Measured (Node 24, `pisco run`, the median of 5 on this shared 4-core machine):

| image | module | of it, code | first line printed | to the end |
|---|---|---|---|---|
| hello64, wasm32 | 936 KB | 328 KB | 221 ms | 373 ms |
| hello64, wasm64 | 489 KB | 350 KB | 209 ms | 358 ms |
| the fixture (`--where 1`), wasm32 | 956 KB | 344 KB | 323 ms | 1,299 ms |
| the fixture (`--where 1`), wasm64 | 510 KB | 365 KB | 299 ms | 1,197 ms |

The times are for `pisco run`, from start to the app's first line and to its end. wasm64's code is 6 to 7 %
larger: its addresses are 64-bit constants and loads. Its modules are smaller because wasi-sdk's wasm32 C library
carries DWARF (`.debug_*`, 420 KB here) and the wasm64 library built here does not. The start and run times are the
same within this machine's spread. The 1 GiB region of the fixture is untouched memory either way.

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

`tests/run.sh vulkanw64` does the same for the Vulkan fixtures (`fixtures/vulkan`, `rt/windows-x64/vulkan*.c`): built
as wasm64 with the high heap, the six print the oracle's lines strict in Node and in Chrome, and the shots of
`vktriangle`, `vktextures`, `vkdepth` and `vkpush` are the oracle's pictures (no pixel more than 2 levels apart), as
in wasm32; every buffer's guest memory is above 4 GiB (the lowest at `0x1001db300`). vkQuake built the same way
plays in Chrome (`GPU=host`, an M1): its 40 shots of one a second differ from the wasm32 build's by at most 3 pixels
of 2 levels, as two runs of one build do, at the same frame rate (705.2 and 687.3 frames a second, wasm32 707.4 and
690.0, interleaved).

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
IMAGE_HIGH (to 1 MiB) ..  the runtime's data (--global-base), the environment and the command line
next 1 MiB boundary ..    its heap, which the guest's memory comes from (below)
```

`IMAGE_LOW` / `IMAGE_HIGH` come from the lifter (`app.env`). Guest allocations stay below 2 GiB, as a program
that is not large-address-aware expects. Addresses below `0x10000` are not a trap in wasm: a null pointer
read returns the runtime's stack bytes (a known limit, as for 64-bit apps).

**Below an image linked high** (2026-12-19). BioShock Remastered's exe is linked at `0x10900000`, and the runtime's
stack ends at 8 MiB, so 257 MiB of addresses lay between them and held nothing, out of the 4 GiB a module has. Such a
range is now `malloc`'s: when the memory the program starts with is full, `malloc` grows into it first, and into new
memory after that (`rt/process.c`, `sbrk`). `fixtures/win32api/high.c`, linked at the same address, takes 48 regions
of 8 MiB and 400,000 heap blocks in two threads and checks their bytes, that some lie below the image and that none
touches it (`tests/run.sh win32api`). An exe at `0x400000` starts where the runtime's stack ends: it has no such
range, and its blocks lie where they did.

**Where the heap starts** (2026-12-12, #294). The runtime's `malloc` is the app's heap: `HeapAlloc`, `VirtualAlloc`,
the COM objects, the threads' stacks. Its addresses are the ones the app sees, and an app can depend on them: Tag
keeps the paint it draws each frame in a `std::map` keyed by object address, and when two of those objects swap
places D3DX's texture cache makes a pair of calls more or fewer ([the
finding](research/formal-verification.md#triage-2026-12-09)). `malloc` began right after the runtime's data, the
environment and the command line, so 48 bytes of strings added to the runtime (#278), or a longer `SW_` variable,
moved every block and Tag's trace. `main` now takes one block, never freed, up to the next 1 MiB boundary after them:
Tag's data and environment end at 14.3 MiB, its blocks start at 15 MiB. They move again only when what comes before
them crosses that boundary (767,216 bytes more, for Tag), and then by 1 MiB, and that moves Tag's trace: the
runtime's own `HeapSize` table (`rt/kernel32.c`, `asked_slot`) is hashed on absolute addresses, grows at points that
depend on them, and takes its arrays from the same heap (the finding's second check). A 64-bit app's blocks still
move with the runtime's data: `fixtures/bench`'s `calls` took 23 and 24 ms by turns as 0, 1, 2 and 3 KiB were added
to it.

### A mapped file (2026-12-31)

`CreateFileMapping` of a file copies the file, at both widths: a view is a place in the copy. A file of **64 MiB or more** that is
mapped to be read, or to be written in copies of a view's own (`PAGE_READONLY`, `PAGE_WRITECOPY`), is not copied. The mapping holds
the file, and each `MapViewOfFile` reads its own part into memory of its own, which `UnmapViewOfFile` gives back; two views alike
that are only read are one. So a program that looks at a large archive a part at a time, as a 32-bit one must, has only those parts
in memory. While it is mapped the file is not deleted, emptied or cut by its name (as Windows refuses it), and a rename takes the
mapping along. A mapping with a name is copied, as it is kept for good, and so is a smaller file: the copy is a block of a 32-bit app's heap, whose place the later ones depend on.

What it costs: an app that maps and unmaps the whole of a large file again and again reads it each time (80 MiB in Node: 13 ms).
No app here is known to do that.

### What fills it: BioShock Remastered's first level (2026-12-19)

`SW_D3D11_STATS=1` says it for a 32-bit app, at the end and each 1,000 frames: it walks `malloc`'s chunks and tells
the app's blocks (the heap functions') from the runtime's and the free ones, with the sizes that hold the most.
Nothing is counted between two reports. The game in Node, strict, on the virtual clock, in the level (the report is
the same at each 1,000 frames from 14,000 on, to a few MiB):

| MiB | before | now |
|---|---|---|
| the module's memory | 2,370 | 2,113 |
| the runtime's stack | 8 | 8 |
| below the images | 257, nothing in it | 257, all `malloc`'s |
| the images (the exe and nine DLLs) | 35 | 35 |
| the runtime's data | 12 | 12 |
| above them, `malloc`'s | 2,057 | 1,800 |

`malloc`'s 2,057 MiB are:

| MiB | |
|---|---|
| 1,711 | **the game's own blocks**, 674,843. 1,345 of it is in 150 blocks above 1 MiB: 49 of 16 MiB, five of 31.6 |
| 220 | **the runtime's**: 120 the slabs of buffers' slots and the draws' tables, 39 the threads' stacks, 24 the table of the game's blocks (`HeapSize`), 16 the GPU ring, 21 everything else (objects, 5.6 of shaders' bytecode) |
| 126 | **free**, 116 of it one piece: the game's blocks were 1,869 MiB at most, while the level loaded |

Direct3D 11 keeps no copy of a texture in guest memory (they are on the GPU only, 166 MiB), no staging copy and no
initial data once it is sent: 0.0 MiB each.

What the game's large blocks are was read from a build that logged who asked for each block of 1 MiB or more. Most
are the pictures of its interface, which is made in Flash (the class is `FGameswfBitmap`), decoded to four bytes a
pixel. Each is there twice: the bitmap's own pixels, and the decoded image they were copied from. The game's code
frees that image's 16-byte header and not its pixels. Counted by size, at least 516 MiB of the level's 1,345 are such
second copies. That is the game's own code, so Windows should show the same; it was not measured there. Nothing of it
is the runtime's to drop.
