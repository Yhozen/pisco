---
date: 2026-11-27
analysed:
  pisco: e59d56e9f1e6561e96729e6da9615a705bc7905b
  toolchain: wasi-sdk 34 (clang 23.1.0), rustc 1.99.1, Node 24.22.2, Linux 6.18, the 4-core x86-64 test VM
  playGreg6web: 14d1b86 (github.com/PlayGreg6Web/playGreg6web, read only; no licence file)
status: proof of concept (tests/memcost, tests/spinwait); nothing changed in the lifter or the runtime
stale: measured on e59d56e. The scripts are as they ran then: they call tools/build-title.sh and read title.c,
  title.env and title.wasm, which main has since renamed (build-app.sh, app.c, app.env, app.wasm), so they need
  those names changed to run again. docs/speed.md has what main did since about the same costs
---

# A page table, dirty marks, and a spin-wait that hangs

## The proposal

A second outside review ranked what PISCO should take from another recompiler (playGreg6web, an Xbox Series title
to wasm64 and to native code through LLVM IR). Its two top items were:

1. **A translation table** between guest addresses and backing storage, for sparse 64-bit address spaces, pages
   mapped at two addresses and guard pages.
2. **Dirty tracking of physical pages** by marking every store in the recompiled code, credited with cutting a
   per-frame buffer flush from 9.0 to 4.5 ms.

PISCO maps a guest address straight to an offset in linear memory (`GP()`, [memory.md](../memory.md)). This note
measures what the two would cost the lifted code, and what the host's own page tables charge for the same things.

## What was built

- `tests/memcost/run.sh` builds `fixtures/bench` with the real runtime, then the same lifted C with
  `cpu-patch.h` in place of `rt/cpu.h`'s `GP()` and `M*()`:
  - *table*: every access adds `rt_delta[address >> shift]`, a table of deltas (all zero, so nothing else changes);
  - *checked*: an access of 2 bytes or more also tests that it stays inside its page;
  - *dirty*: every store sets one byte of `rt_dirty` (`instrument.py` finds the stores in the C).
- `tests/memcost/mmu.c`, native: aliasing with a file mapped twice, and dirty pages three ways.
- `tests/memcost/diff.c`: how fast wasm compares a buffer with a copy, which is what
  `rt/windows-x86/d3d9_gpu.c` already does for large vertex buffers.
- `tests/spinwait/run.sh`: a lifted spin-wait, run in a worker while another thread sets the word.

## Results

`tests/memcost/run.sh`, time relative to today's build, best of 5. Every build's checksums equal native's. Each
loop is entered once, so V8 runs it in baseline code unless told otherwise
([register-summaries.md](register-summaries.md)); the columns below are `node --no-liftoff`, optimised code.

| build | calls | bytes | sort | float | memory |
|---|---:|---:|---:|---:|---:|
| today, ms | 24 | 106 | 350 | 49 | 182 |
| table, 64 KiB pages | 0.96 | 1.01 | 1.27 | 1.39 | 1.25 |
| table, 4 KiB pages | 0.96 | 1.01 | 1.28 | 1.37 | 1.30 |
| table, 4 KiB, checked | 1.13 | 1.02 | 1.69 | 1.57 | 1.32 |
| dirty marks, 4 KiB | 1.04 | 1.00 | 1.32 | 1.06 | 1.01 |
| dirty marks, read first | 1.00 | 1.00 | 1.22 | 1.08 | 1.01 |
| table, checked, and dirty marks | 1.08 | 1.02 | 1.72 | 1.61 | 1.33 |

In baseline code the table costs the same (1.18 to 1.68 on sort, 1.3 to 1.5 on float and memory) and the dirty
marks less (1.00 to 1.11). Sort varies by 15 % between runs.

`out/memcost/mmu` (native, in the test VM; bare metal is faster):

- **Aliasing**: 20M dependent loads through a mapping and through its alias take the same time.
- **Dirty pages** of a 1 GiB region, ms a frame, by how many pages the frame wrote:

| method | 100 | 1,000 | 10,000 | 100,000 |
|---|---:|---:|---:|---:|
| `mprotect` + SIGSEGV | 0.63 | 5.3 | 49 | fails: over the kernel's 65,530 mappings |
| soft-dirty (`clear_refs`, `pagemap`) | 5.7 | 6.3 | 12 | 64 |
| userfaultfd write-protect, async, + `PAGEMAP_SCAN` (Linux 6.7) | 0.34 | 0.93 | 6.7 | 61 |

`tests/memcost/diff.mjs`: wasm compares a buffer with its copy at 6.8 MB a millisecond, copies at 11.7 and hashes
at 6.0.

## What this says

1. **A page table in the lifted code costs 25 to 70 % on code that touches memory**, the same order as wasm64
   (0 to 45 %, `memory.md`). The check for an access that crosses a page costs as much again as the lookup.
   The other project's own figures agree: "+8..25% on typical code, 2-3x on tight streaming loops". It uses its
   table for one range only (24 GiB of GPU-visible addresses), in its browser build only, and its whole-address-
   space table is a prototype with no runtime behind it.
2. **PISCO already gets that range for nothing.** The console's GPU-visible region is tagged above bit 32 and
   wasm32 drops the tag (`rt/xbox-series/xmem.c`). What it cannot do is map one page at two addresses at once: a
   physical page is copied to where it is mapped.
3. **Dirty marks are cheap except in store-heavy loops**: 0 to 8 %, and 22 to 32 % on the heapsort. Part of
   that is `Cpu` again: each mark is one more store clang must assume can touch the registers.
4. **The 9.0 → 4.5 ms figure is not store marking.** In the other project it comes from the native build, which
   uses the operating system's write tracking (`GetWriteWatch`, 4 KiB pages), and from batching the query. Its
   browser build marks stores, per 64 KiB slot, in the GPU window only.
5. **The host's page tables do both jobs without touching the lifted code.** A native host that maps the linear
   memory itself gets aliasing free. It gets a frame's dirty pages for 0.3 ms plus 0.6 µs a written page, from
   one `PAGEMAP_SCAN`. `mprotect` with a signal handler is ten times slower and breaks past 32,000 pages a frame.
6. **Which to use depends on the frame**, per megabyte the frame's draws reference and per page it wrote:
   comparing with a copy costs 0.15 ms a MB and needs the copy. So 100 MB referenced is 15 ms by comparison,
   and 1,000 written pages are 1 ms by the kernel. Store marks cost nothing per page but tax the whole program.

## What this means for PISCO

- **Keep `GP()` as it is.** Do not put a table in the lifted code for the whole address space. If a title needs
  two addresses for one page, give that one range a table, as the other project did, and measure that title.
- **Dirty tracking belongs to the host first.** The browser has no write tracking, so there the order is: what
  the API says (lock ranges, already used), then comparison with a copy (already used), then store marks limited
  to the GPU-visible range. A native host should use the kernel's.
- **This is the same split PR 43 draws for the CPU.** Its KVM import runs guest code on the hardware; its libkrun
  section measures a VM at 0 to 38 % over the host and FEX ahead of the lift on an M1. A hypervisor also gives the two things
  above as hardware features: guest page tables for aliasing and sparse ranges, and the dirty log
  (`KVM_GET_DIRTY_LOG`) for written pages. So "translation and dirty tracking" is one more item in the column of
  what a native or virtualised host does better than a browser, next to bindless and files in
  [hosts.md](../hosts.md). It is not a reason to change the lifted code.

## A spin-wait hangs

Found by reading the other project's `LOOP_BARRIER`. A loop that waits for another thread to set a word,
`while (flag == 0) pause;`, is lifted to a C loop with a plain load. The lifter emits nothing for `pause`. clang
moves the load out of the loop and what is left is `if (flag == 0) for (;;);`.

`tests/spinwait/run.sh` shows it: both loops (with and without `pause`) never return after the word is set. No
title in the tree does this today: the thread fixture waits with `lock` instructions, which are atomic builtins.

Two fixes, and what each costs `fixtures/bench` in optimised code:

| build | calls | bytes | sort | float | memory |
|---|---:|---:|---:|---:|---:|
| a barrier at each loop head (`__atomic_signal_fence`, no instruction) | 1.00 | 1.03 | 1.29 | 1.04 | 1.00 |
| integer guest accesses made `volatile` (one line of `rt/cpu.h`) | 0.96 | 1.01 | 1.01 | 1.00 | 1.00 |

Both return. The barrier is what the other project uses, and it is free there because its registers are locals:
with PISCO's `locals.py` build the barrier's cost on sort disappears too (0.97). With registers in `Cpu` the
barrier makes clang reload them at every loop head. `volatile` on `u8a`…`u64a` costs nothing measurable; on float
and vector accesses it cost the float workload 3.8 times, so those stay as they are.

## The other project: what else is worth taking

Read at `14d1b86`, four days and 1,532 commits old, with no licence file: ideas only, no code.

| Its lesson | For PISCO |
|---|---|
| A loop barrier, or guest loads leave spin-waits | the bug above |
| Its register summaries shrink a full copy of the state around each call; measured gain 5.7 % on micro-benchmarks | PISCO's `restrict` already avoids the full copy; passing registers as arguments is where the 2 to 2.7 times is ([register-summaries.md](register-summaries.md)) |
| One table slot per function per thread exhausted V8's 4 GiB cage at 437,801 functions; fixed with one `br_table` dispatcher per shard | the lifted `fn_ptrs[]` is one table entry per function as well: check it before a title with 100,000 functions |
| V8 caps a module at 1,024 MiB; their 973 MB of code had to be split in two modules | the same limit applies to a large title's `title.wasm` |
| Remapping a page as unmap-then-map let lock-free readers see the unmapped state in 62 % of loads | `XMemMapPhysicalPages` copies a page out and in under a lock the lifted code does not take |
| A GPU trace is its WebGPU-level packet stream split at `Present`, uploads hashed; frames compared by a digest of the swapchain, Chrome against native Dawn | `rt/gpu_ring.c` already is such a stream: writing it to a file and replaying it is the cheap step |
| 22.6M instructions is a decode census; the 8–9 min build is native, 24 threads, `llc -O1` and four `opt` passes, no wasm time given | not a figure to compare `-O2` builds with |
| Instruction forms run natively through inline asm and lifted, results and defined flags compared | the same idea as `tests/avx.sh`, for every instruction form |

## Dawn or wgpu for a native host

[vercel-labs/vgpu issue 3](https://github.com/vercel-labs/vgpu/issues/3) weighed the two for a Node adapter and
chose Dawn through the `webgpu` npm package (`navigator.gpu` in Node, headless: render to textures and read
back). Its reasons: Dawn is what Chrome runs, and wgpu-native "does not yet implement the stable version" of
`webgpu.h`. It measured no performance.

For PISCO that package is a third option beside the two in `hosts.md`: `web/gpu/backend.js` could run in Node on
Dawn as it is, with no window. That would give the pixel checks a Chrome-identical back end without a browser,
and a replayed trace somewhere to run. A played title still needs a window, so it does not replace wasmtime with
wgpu or Dawn.

## Limits

- One small title, five loops. The costs are of the mechanisms, with tables that map nothing.
- `mmu.c` is native C, not a wasm host: that wasmtime lets a host own the linear memory's mapping is from its
  documentation (`MemoryCreator`), not tested here.
- The table variants do not cover the runtime's own accesses, which a real table would have to.
- Not tested from the second review: capture and replay, pipeline budgets, and running `backend.js` on Dawn.
