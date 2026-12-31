# Hosts: the browser, and what to do if it becomes the limit (2026-11-25)

A host runs an app's module: today the browser page (`web/browser/`, WebGPU) and Node (`web/run-node.mjs`, a null
GPU). This page records how the browser was found slow once, what in it is a real limit and what was ours, and the
alternatives that were weighed. **Short answer: stay in the browser; if an app hits one of the real limits below,
add a native Rust host (wasmtime + wgpu) next to it, not instead of it.**

## The case that raised the question: Tag in Chrome

Tag: The Power of Paint was slow in Chrome on an M1 (menu "horrible", the frame rate dropping when painting). A
2-minute Chrome Performance trace showed:

- **The app's thread spent 56 s of 121 s blocked in synchronous requests to `tools/serve.mjs`**, about 21,000 of
  them, 85–90 % of its CPU profile, in the menu and in the level alike. The GPU and the page's main thread were
  mostly idle.
- **They were file checks, not reads.** Tag reopens its textures dozens of times a second (14,717 requests were for
  `particle_bubble.png`, from the moment the gun fires). Each `CreateFileA` asks the host for the file's kind and
  size up to five times (`vfs_open`, `vfs_is_dir`, `GetFileSize`, `CreateFileMapping`). `worker.js` cached a file's
  bytes but not these answers, so each one was an HTTP round trip of about 2 ms.
- **Fixed in the worker**: answers to `stat` and `list` are kept, as the bytes are (the server's files never change
  while an app runs; its writes stay in `rt/vfs.c`'s overlay). The same `level2-paint` session for 300 s in headless
  Chrome (WebGPU on SwiftShader, virtual clock): 875 frames before, 1,321 after.
- **A second cost**: in a few 2-second stretches the page's main thread was 90 % in `GPUQueue.writeBuffer` (tasks up
  to 190 ms) and the app waited for ring space. Tag locks a 384 KiB vertex buffer whole, with `NOOVERWRITE`, a
  dozen times a frame to append a few vertices; a whole lock says nothing of which bytes changed, so all of it was
  sent each time (Node's null back end: 50 GB over the 7,988-frame session).
- **Fixed in the Direct3D 9 layer** (`d3d9_gpu.c`, `buffer()`): a buffer of 16 KiB or more locked whole without
  `DISCARD` keeps a copy of what the GPU holds, and only the bytes that differ are sent. The same session in Node:
  1.1 GB instead of 50 GB, 68 s instead of 97 s, the same draws and passes, every record consistent.

Node never showed the first problem: there a file check is a local call of microseconds.

## The second case: Desire in Chrome

Desire (Direct3D 12, [desire.md](desire.md)) on an M1 ran at 18–21 frames a second. A 45 s trace: the page's main
thread busy 37.6 s, 25.3 s of it in `queue.writeBuffer`. A root CBV has no size, so each of about 700 draws a frame
uploaded 64 KiB from its offset in the app's 192 KiB constant ring: 48 MB in 736 calls a frame. **Fixed in
`web/gpu/backend.js`**: a buffer's ranges are merged before upload (0.13 MB, one call), each pipeline's bind group
layouts are kept, and within a segment a bind group of the same objects is made once.

After (11.7 s trace, walking the maze): about 38 frames a second, frame times 17 / 20 / 39 ms at p10 / p50 / p90.
The app's thread is 61 % asleep in Present's 60 Hz pacing, 29 % waiting on its fence for the page, under 10 % in
the game. The page's main thread is 43 % idle; inclusive, `draw` 25 %, `bindGroups` 15 %, `execute` 15 %,
`createBindGroup` 5 %, `writeBuffer` under 1 %. The GPU process was busy 2.5 s of 11.7. If a Direct3D 12 app needs
more, the next steps are ours again: bind groups cached across segments (or keyed by the descriptor heap's
contents), and pipelining, so the page runs frame N while the app records frame N+1 (the fence wait).

The first of those is done: bind groups are kept across segments and frames (those not asked for in 64 presents are
dropped; until 2026-12-13 two generations, a present starting the next), the root constants have buffers for the
run (1024 sets of values each, as many as a segment needs) instead of one a segment, and draws that changed no
constants share their slot. A draw whose constants changed and nothing
else takes its group from a map by the constants' slot (no key made). A program of 4,000 draws a frame, each with its
own push constants, went from 125.3-126.9 frames a second to 147.3-150.9 with that and the constants' binding worked
out without the rest of a binding's checks. The values themselves are blocks of 64 words in one array kept for the run, not a
typed array of 256 bytes a record, which V8 keeps outside its heap: in a profile with line ticks, that one line
(`L_CONSTANTS`) was a quarter of the page's samples. 187.2-189.3 frames a second then. With what follows, 397.5-402.8
against 274.4-281.9: a block is its own slot, so the segment uploads the block array as it is; the most frequent
records (root constants, draws, scissors, viewports) are read from the list's words with no view made of each; a
shader's sampled textures and texel buffers are listed once; a vertex buffer's place is found once while no resource
changes; a range asked for again is not listed again; and `draw` has no closure (its waiting part is a function of its
own). The upload of the constants, 256 bytes a draw (the adapter's least offset alignment here), is the largest cost
left: 13 % of the page's samples.

Draws that change their descriptor set each time, 4,000 a frame taking turns among 16 sets, each with a dynamic
uniform offset (`fixtures/vulkan/vksets.c`; the runtime copies a set with dynamic offsets at each bind, so the last
binding's memo never matched): 130.9-132.0 frames a second. Bind groups found by a tree of maps keyed by
their objects, instead of a key string made and hashed each draw: 138.8-142.8. A binding found again by a hash of its
descriptor's words (then compared word by word), not only when it is the last one's: 160.1-161.0, every binding found
again. vkQuake 839.5-880.6 against 836.3-846.7. Then each draw's 32 bytes of the uniform buffer were sent on their own,
4,000 `writeBuffer`s a frame of bytes that never changed: ranges of a compared buffer less than a page apart merged,
so the merged range is compared instead, 228.2-228.5 against 146.6-149.5. Then the getter of the memory's buffer, read
by each memo's check (8 % of the page's samples), read once an execute, and the hash a small integer looked for first
in an array by its low bits: 264.1-271.8, from 223.8-230.8.

A memo for the whole draw, keyed by every binding's words at once, halved that benchmark (126.7-127.1 against
254.9-263.4): its 4,000 offsets and 16 sets make 64,000 pairs over the frames, more than the memo keeps, so it never
matched, while each binding alone repeats.
vkQuake on an M1 (GPU=host, with its device-local memory not read back: [vkquake.md](vkquake.md)): 400 groups asked a frame,
8 made, where 170 were made before; `bindGroups` 0.65 ms a frame instead of 1.2–1.4, and 213–222 frames a second
instead of 174–198 (a busy machine, runs interleaved).

## The third case: a level's buffers (Direct3D 11)

A Direct3D 11 game draws a level from large buffers made once. The back end sent a buffer's bytes in each segment
that read them, a vertex buffer's from its offset to its end: a program of our own that draws 3,072 times a frame
from a pool of 5.5 MiB sent 21 MiB a frame in 6,155 `writeBuffer`s, 2.2 s of the page's 12 on an M1's GPU. **Fixed in
`rt/windows/d3d11.c` and `web/gpu/sent.js`**: the front end reports each write of the CPU's, and the back end keeps
what it sent until then (1.4 MiB a frame in 14 writes; the page's thread 11.9 ms a frame for 15.5, 58 frames a
second for 49: [ezengine.md](ezengine.md#what-a-frame-sends-of-direct3d-11s-buffers)). What was left there was ours
again: a bind group made for each draw, as its constant buffers move from slot to slot (4.6 ms of the 11.9). The draw
gives the slot now, and the group stays ([rendering.md](rendering.md#constants)).
A game's frame can be captured and drawn again by each back end, to measure it without the game
([rendering.md](rendering.md#a-frame-captured-and-drawn-again)).

The memory row below was ours too, for a while: BioShock Remastered, a 32-bit game, makes 50,176 constant buffers, and
each had up to 1 MiB of its own in the 4 GiB and 64 KiB more on the GPU, so the module was full after 3,685 of them.
Constant buffers now share slabs of slots, each the buffer's size, taken when it is first written or bound
([ezengine.md](ezengine.md#what-direct3d-11s-constant-buffers-cost)). Its 1,363 dynamic vertex and index buffers,
81 MiB, had 1,245 MiB of rings and as much on the GPU; they take slots from the slabs too, and the module's memory at
the level is 2,370 MiB where it was 3,677 ([ezengine.md](ezengine.md#what-direct3d-11s-dynamic-buffers-cost)).

## A thread that never ends its wait

A run whose picture stops while one thread is busy may be a loop compiled to read memory once
([how-it-works.md](how-it-works.md), "What the lifted C tells the compiler about guest memory"). V8's tick profile names the
function, with a line per thread (an isolate each):

```sh
cd /tmp/prof && SW_CLOCK=16667 timeout -s INT 60 node --prof <pisco>/web/run-node.mjs <pisco>/out/<app>/app.wasm <exe>
for f in isolate-*-v8.log; do node --prof-process $f > ${f%.log}.txt; done   # up to 30 MB a log, a minute each
grep -m1 'JS: .*f_' *.txt                      # the lifted function with the most ticks of each thread
LIFTER_DEBUG=1 target/release/lifter <exe> /tmp/x/app.c 2>&1 | grep 'only reads memory'   # such loops, by address and length
~/tools/wasi-sdk-*/bin/llvm-objdump -d out/<app>/app.wasm | less   # that function: `loop`, `br 0`, `end`, with no load in it
```

The sign is one lifted function at the top of a thread's list with all the thread's time from some moment on, and the
rest of the lifted code next to nothing. In Rise of the Tomb Raider one thread had 37,339 ticks: 29,959 in one
function, whose loop is three instructions, one tick in each other lifted function, and the rest waits. A loop the
lifter's list gives as "left as it is" is the first suspect (it is longer than `POLL_MAX`, in `crates/lifter`); the next
is a loop that also writes memory, which the list does not hold.

## What in the browser is a real limit

| Limit | What it costs | Who it hits |
|---|---|---|
| WebGPU's feature set | no bindless heaps, mesh shaders or 64-bit integers, as journey O3 lists | the Xbox Series runtime (Minecraft used eight heaps of 73,727 descriptors in XCL) |
| Memory | wasm32: 4 GiB; wasm64: 16 GiB through the JS API, 0–45 % slower here (`memory.md`), incomplete in Safari | apps that reserve or commit more than ~3.7 GiB |
| No fast blocking I/O | a blocked worker has only synchronous XHR (or OPFS sync handles) | apps that touch many files; fixed for checks by caching |
| A process boundary per GPU call | every WebGPU call and upload crosses to the GPU process | apps that upload a lot per frame |
| Threads | a pool of workers made ahead of time (roadblock R3), each ended with its guest thread; `Atomics.wait` only off the main thread | apps with many threads |
| The page | Escape and Ctrl+W belong to the browser, sound needs a click, code warms up while it plays | every app, mildly |

What the browser gives: a URL and nothing to install, a sandbox, and the host every Wine comparison is checked in.

## Measured: lifted code is not the limit

- Tag's `level2-paint` session in Node (V8, the null GPU back end checking every record): 7,988 frames in 97 s,
  about 82 frames a second on the 4-core test VM, loading included.
- The same benchmark app (`fixtures/bench`) on V8 and on wasmtime 51 (a throwaway Rust host, the bench's
  checksums equal), ms:

| workload | native | Node (V8) | wasmtime 51 |
|---|---|---|---|
| calls (fib 32) | 5 | 25 | 25 |
| bytes (FNV, 64 MB) | 119 | 147 | 117 |
| sort (heapsort, 2M u32) | 496 | 990 | 700 |
| float (4x4 transform) | 57 | 77 | 78 |
| memory (20M random loads) | 145 | 166 | 159 |

- Tag's module (29 MB) on wasmtime: refused as built (clang emits the legacy exception instructions, `try`, which
  wasmtime will not implement); after `wasm-opt --translate-to-exnref` (binaryen 133) it compiled ahead of time in
  18.5 s to 55 MB of machine code. Not run: that needs the GPU, audio and input parts of a host.

### WAMR AOT on the same benchmark (2026-11-26)

On x86-64 Linux, WAMR 2.4.6's released `wamrc` rejected the lifted `fixtures/bench` module with
`WASM module load failed: invalid section id`. Node 24 ran those bytes and matched all five native checksums.
The `pisco build recipes/hello64` image gave the same WAMR error and passed all seven checks in Node.
Both apps use wasm32 shared memory. The failure comes before execution, so WAMR has no timing to add to the table.

The section that triggers the error is the Wasm exception tag section. A small control module importing the same
shared memory and doing an atomic load compiled with `wamrc`. Adding just an exception tag reproduced the error.
PISCO's runtime uses `setjmp` and `longjmp` for thread exit, and WASI SDK 34 emits legacy Wasm exceptions for them.
Binaryen 133 translated the benchmark's handlers to standard Wasm exceptions, which Wasmtime 51 then compiled.
WAMR rejected the translated module at the tag section too. WAMR 2.4.6 lists legacy exceptions as interpreter-only
and standard exceptions as unimplemented. [WAMR 2.4.6 proposal status](https://github.com/wasm-micro-runtime/wasm-micro-runtime/blob/WAMR-2.4.6/doc/stability_wasm_proposals.md)

These commands use the fixture executables from `tests/run.sh build` and `wamrc`, `wasm-opt` and `wasmtime` on the path.

```sh
tests/run.sh bench
wamrc --enable-multi-thread -o out/bench/app.aot out/bench/app.wasm  # 2.4.6 rejects the tag section
wasm-opt out/bench/app.wasm --translate-to-exnref -o out/bench/exnref.wasm
wasmtime compile -W threads=y,exceptions=y -o out/bench/exnref.cwasm out/bench/exnref.wasm
wamrc --enable-multi-thread -o out/bench/exnref.aot out/bench/exnref.wasm  # same rejection
```

## The alternatives

| | Runs the module in | Files | GPU beyond WebGPU | Same on macOS, Windows, Linux | Work |
|---|---|---|---|---|---|
| 1. The browser, fixed | Chrome | cached, or OPFS | no | yes, in Chrome | small |
| 2. Electron | bundled Chromium | Node's file system | no | yes | small to medium |
| 3. Tauri, the app in its webview | the system's webview | partly | no | **no** | medium, with platform gaps |
| 4. A native Rust host: wasmtime + wgpu | Cranelift, ahead of time | direct | yes | yes | large |
| 5. No wasm: the lifted C compiled natively | machine code | direct | yes | one build per platform | largest |

1. **The browser, fixed.** What was done for Tag: cached file checks, smaller uploads. Keeps everything; does
   nothing for the GPU and memory limits.
2. **Electron.** The same page and engine, packaged with Chromium; files through Node instead of HTTP. About 100 MB
   an app and the same WebGPU limits. Journey O8 already expects to ship Chromium on macOS if an app needs wasm64.
3. **Tauri with the app in its webview.** The webview is the system's, a different engine on each platform:
   - macOS (WKWebView): WebGPU only from macOS 26; one project reports `SharedArrayBuffer` (our threads) unavailable
     on Tauri's custom protocol, worked around with a loopback HTTP server; a plugin exists only to lift a 60 fps cap.
   - Linux (WebKitGTK): no WebGPU found, so nothing would be drawn.
   - Windows (WebView2): Chromium, so it should work; WebGPU needed a flag as of the last report found (2023).
   - Tauri's calls into Rust are asynchronous, and our app's thread blocks: the Rust side would not answer file
     checks by itself.
   Tauri does fit as the window around option 4: a library, settings, building a title from its installer.
   (2026-12-08: the launcher, PISCO Play, takes option 2 as its window instead, Electron, because the browser host is
   the one that runs today; option 4 would plug in under it, per game: [launcher/README.md](../launcher/README.md).)
4. **A native Rust host: wasmtime + wgpu** — the proposed fix if the browser becomes the limit. (2026-12-29: its
   drawing half runs, wgpu under Node with `backend.js` as it is, for ray tracing, with a window, input and sound:
   [native-host.md](native-host.md).) A third host,
   inside `pisco run`, next to the browser and Node:
   - direct files, Metal / Vulkan / D3D12 through wgpu, real threads, the module compiled ahead of time at build;
   - wgpu's native-only features cover two of O3's gaps: arrays of textures (bindless) and 64-bit integers (mesh
     shaders unconfirmed);
   - reuses the WGSL the runtime and the translators already write, and a small contract, written down in [spec/host.md](spec/host.md) (version 0): 32 `host` functions, 14 WASI ones, and the GPU, audio and input rings;
   - costs: porting `web/gpu/backend.js`, `explicit.js` and the worker (about 1,500 lines of JS) to Rust; building
     with the standard exception instructions (or converting with binaryen); a third host to keep equal with Node
     and Chrome in `tests/run.sh`; no URL. Risk: wasmtime's threads are tier 2, with known gaps for shared memory.
5. **No wasm.** Compile the lifted C to machine code (as N64 and Xbox 360 recompilation projects do). Probably the
   fastest (how much of the gap to native is wasm's and how much the lifting's was not measured), but no sandbox, no
   single artifact, and every user's machine needs a native toolchain since apps are built from the user's copy.
   Option 4 already gets machine code from the module without that.

Also looked at: Deno, whose WebGPU can draw into a native window and would keep `backend.js` as it is; its windows
are still marked unstable.

## When to start option 4

When an app needs one of: a WebGPU feature it lacks (bindless, mesh shaders, 64-bit integers), more than wasm32's
memory, or a speed the browser cannot reach after profiling shows the time is in the browser (the GPU process, the
upload path), not in our code. Profile first: the Tag case looked like a browser limit and was ours.

A probe ran x86-64 code from a Wasm module through a Wasmtime import backed by KVM, and libkrun was weighed and
measured on an M1 (pull request #43): [folded](folded.md#hosts-kvm-probe).

## Sources

- Tauri and WebGPU: [tauri#6381](https://github.com/tauri-apps/tauri/issues/6381);
  `SharedArrayBuffer` in WKWebView under Tauri: [pdfcraft#201](https://github.com/PDFCraftTool/pdfcraft/issues/201),
  [pdfcraft#202](https://github.com/PDFCraftTool/pdfcraft/pull/202);
  [tauri-plugin-macos-fps](https://github.com/userFRM/tauri-plugin-macos-fps)
- WebKitGTK and WebGPU: [WebKit bug 257694](https://bugs.webkit.org/show_bug.cgi?id=257694),
  [webkit-gtk list, 2023](https://lists.webkit.org/pipermail/webkit-gtk/2023-October/003947.html)
- Safari and memory64: [WebKit bug 311449](https://bugs.webkit.org/show_bug.cgi?id=311449)
- Wasmtime: [proposal status](https://docs.wasmtime.dev/stability-wasm-proposals.html),
  [no legacy exceptions](https://bytecodealliance.github.io/zulip-archive/stream/217126-wasmtime/topic/Exception.20Standard.html)
- wgpu native-only features: [FeaturesWGPU](https://docs.rs/wgpu-types/29.0.4/wgpu_types/struct.FeaturesWGPU.html)
- Deno: [WebGPU on the desktop](https://docs.deno.com/runtime/desktop/webgpu/)
