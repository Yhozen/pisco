# One Linux kernel, three CPU architectures, one browser tab

A demo in the spirit of ClairLabs' "boot Linux in milliseconds and run riscv64, aarch64 and x86_64
executables without rebooting" (x.com/clair_labs/status/2129419135046291501), built on pisco's plan for
Linux programs (docs/research/x86-paths.md): unkernel (Linux 7.3 compiled to WebAssembly) with kwemu as
the user CPU, and pisco's lifter as the ahead-of-time path for x86-64.

What the page does:

- **Instant start**: restores a booted guest from a snapshot (24.9 MiB, 256 MiB guest) to a shell that
  answers, and times every step (kernel fetch + compile, snapshot fetch, decode, restore, prompt).
  `?cold=1` boots the same kernel and initramfs from scratch instead, timed the same way.
- **Three ISAs in one running kernel, chosen per binary**: the kernel's ELF loader picks the kwemu front
  end from `e_machine` at `execve` (EM_X86_64, EM_AARCH64, EM_RISCV). No binfmt_misc, no qemu, no reboot,
  one shared page cache, file system, pipes and scheduler. Each front end has an interpreter and a JIT
  to wasm on unkernel's shared JIT core.
- **Doom on every ISA at once** (doomgeneric + Freedoom, built from source): `doom3` starts the x86-64,
  AArch64 and RISC-V 64 builds of the same C source in the guest, each drawing its 320x200 quarter of one
  `/dev/fb0` (kwfb lets one open file draw, so the shell opens it once and every copy inherits it), and a
  fourth: the x86-64 binary lifted ahead of time to wasm by pisco, run by kwwasi on the browser's wasm
  engine, streaming 8-bit frames through a FIFO to a native copy that draws them. The page paints the four
  quarters and shows each process's own frame rate (a frame counter it writes under its picture).
  "Doom timedemo race" runs the same 7117-tic demo flat out in all four at once.
- **Fork the running machine**: snapshot the guest while the four Dooms run and resume two copies of it,
  each in a kernel worker of its own, beside the original (the WAD mount comes along). All four Dooms go on
  in every copy: the three emulated ones are guest processes and simply resume; the pisco one ran in a
  host worker that belongs to the original, so the page kills its stub in each copy and starts it again
  into the same FIFO, where the copy's drawing relay waits for a new writer (`-kwloop`). Each copy shows
  its four frame rates (measured 00:31 -03: copy 1 68 / 70 / 72 / 49 fps, copy 2 67 / 69 / 68 / 73 for
  x86-64 / AArch64 / RISC-V / AOT; attract mode, paced by the game).
- **pisco's AOT build in the same shell**: the x86-64 CoreMark and Doom lifted by pisco to wasm are guest
  files; the guest's binfmt_misc hands them to kwwasi, which runs them on the host's wasm engine (a worker
  of the page), their ELF segments and files read from the guest's file system.
- **Cross-ISA pipes and files**: `seq 3 | isa-x86_64 filter | isa-aarch64 filter | isa-riscv64 filter`,
  a file written by a riscv64 program read by an x86-64 one, `file` (itself a riscv64 binary) naming
  every ISA and the wasm module, `uname -m` and `/proc/cpuinfo` as each ISA's task sees them.
- **A real program in every ISA**: Alpine's busybox-static 1.37.0-r32 for x86_64, aarch64 (the shell
  itself) and riscv64 as `bb-x86_64`, `bb-aarch64`, `bb-riscv64`.
- **The same benchmarks on every ISA** (CoreMark, Doom timedemo), beside the same binaries natively,
  under qemu-user, compiled straight to wasm (to tell wasm's cost from pisco's), and pisco's AOT build.
  Every engine ends the Doom timedemo on the same picture (a differential check).

## What was added

unkernel (patches in `unkernel-patches/`, against Yhozen/unkernel `main` 4cffbba, which has PR #2's x86
work; `git am` checked on a clean 4cffbba; they applied unchanged from the earlier 74c2ebd base):

1. `guest/base`: busybox-static re-pinned to 1.37.0-r32 (r31 left Alpine's CDN).
2. A riscv64 user front end: the RV64GC interpreter unkernel started with (removed in a1acf31)
   restored as `src/rv64` on today's ISA-neutral kwemu core (shared MMU, TLBs, parking, snapshots);
   kernel patch `wasm-run-riscv64-user-space-beside-arm64-and-x86-64.patch`: exec accepts EM_RISCV,
   the riscv64 syscall ABI (a7/a0..a5), open-flag translation (arm64 and riscv64 differ), rt_sigaction
   without sa_restorer, riscv64 signal frames and sigreturn trampoline, uname/cpuinfo/hwcap/auxv, hwprobe
   (ENOSYS) and flush_icache.
3. riscv64 decoded blocks: the old RV64 op executor restored as `src/rv64/exec.zig`, run from the
   shared block cache (keys `pc | 1<<62`, so they never meet A64 blocks of the same pc).
4. WASI programs lifted by pisco: `js/core/wasi-program.ts` gives pisco's `host` imports (read_file,
   stat, log, exit, clock; fork/exec/pipes ENOSYS) on top of kwwasi's file access.
5. A riscv64 JIT (`src/rv64/jit.zig`): the third hook set of `src/emu/jitcore.zig` beside A64 and x86.
   RV64IM integer ops, loads and stores (inline data-TLB check), every branch kind, self-loops, regions
   and chained exits; any other op (FP, MULH*, B/K, generic) is a call into the interpreter's op
   (`exec.jitOp`) through the kernel's function table. The old riscv64 self-check guests (fptest,
   isatest, atomics, jalrtest, zbtest, bktest, rvatest, aestest, zfatest; millions of checks) pass
   with 0 failures under it; unkernel's kwtest still passes.

pisco (this folder): guest programs (`guest/`), the initramfs (`mkinitrd.sh`), the Node snapshot and
timing script (`snapshot.mjs`), host reference measurements (`measure-host.sh`), the page (`web/`), a
headless Chrome runner (`web/run-chrome.mjs`), repeatable start-up timings (`web/timings.mjs`) and
`build.sh` that does all of it.

pisco Doom backend and tools (`guest/doom/`): `doomgeneric_kwfb.c` (slots of /dev/fb0, options as
arguments because pisco's runtime passes no environment, `-kwout`/`-kwrelay` frame stream, `-kwfps` with a
hash of the last picture), `w_file_kw.c` (`-kwmapwad`: the WAD read into memory at open, so the pisco copy
makes no file reads while it plays: each would be a round trip to kwwasi in a busy guest), `doom3`,
`build.sh` (pinned doomgeneric e257a09 and Freedoom 0.13.0 by sha256), `build-wasm.sh` (straight-to-wasm
comparison builds).

Not done: i386 (the kernel has no CONFIG_COMPAT: an ia32 syscall table, compat signal frames and ELF32
loading on the wasm arch; kwemu already decodes i386). pisco's AOT code runs as a separate wasm program
next to the guest's CPUs, not as blocks inside kwemu (the seam x86-paths.md designs).

## Build and run

```sh
tools/multiisa/build.sh /path/to/work            # unkernel guest aot initrd snapshot results site
node tools/multiisa/web/serve.mjs /path/to/work/site 8765
# open http://127.0.0.1:8765/
#   ?cold=1 cold boot, ?auto=demo|bench|doom|race|fork|film runs a script, ?jit=0 interpreters only, ?snap=gz
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/run-chrome.mjs \
  "http://127.0.0.1:8765/?auto=demo" out demo --video                     # screenshots, timings JSON, webm
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/timings.mjs \
  http://127.0.0.1:8765/ out/startup 7                                     # min/median/max of N fresh launches
```

The page needs a browser with JSPI and cross-origin isolation (serve.mjs sends COOP/COEP; Chrome 137+).
Steps can be run alone (`build.sh WORK site`).

## Measured (2026-12-06/07, America/Santiago; Intel Xeon, 8 vCPUs, shared box; Chrome 156 headless, Node 24.22.1)

Start-up, `web/timings.mjs`, 7 fresh headless Chrome launches per mode against the local server
(`cache-control: no-store`), 00:20 -03, min / median / max in ms:

| mode | restore (or boot) start → shell prompt | page load → shell prompt |
|---|---|---|
| snapshot restore (default, 24.9 MiB) | 59.9 / 62.3 / 81.2 | 317.0 / 332.1 / 419.1 |
| gzipped snapshot (5.6 MiB on the wire) | 58.8 / 68.6 / 81.0 | 358.6 / 381.9 / 391.7 |
| cold boot (`?cold=1`) | 195.2 / 198.5 / 218.8 | 436.0 / 444.2 / 470.1 |

Fork of the running machine with four Dooms in it, 5 runs: snapshot 52.7–77.0 ms (median 60.0), each copy
resumed in a new kernel worker in 185–272 ms.

Rebasing unkernel onto Yhozen/unkernel main (PR #2) — before = the same patches on 74c2ebd with its own JS
and kernel, after = on 4cffbba; Node CLI, interleaved runs:

| test | before | after |
|---|---|---|
| CoreMark x86_64 (it/s) | 1,791 / 1,801 / 1,856 | 1,691 / 1,755 / 1,783 |
| CoreMark aarch64 | 2,992 / 3,062 / 3,129 | 3,444 / 3,597 / 3,624 |
| CoreMark riscv64 | 3,151 / 3,158 / 3,166 | 2,817 / 3,039 / 3,150 |
| 200 x86_64 busybox `sh -c "echo hi \| wc -c"` (s) | 0.66 / 0.67 / 0.66 | 0.38 / 0.36 / 0.37 |
| Doom timedemo x86_64 (fps) | 177.8 / 167.5 | 217.0 / 216.6 |
| Doom timedemo aarch64 / riscv64 | 407.0 / 363.6 | 410.4 / 354.3 |
| in the tab, CoreMark x86_64 / aarch64 / riscv64 | 1,899 / 3,114 / 3,156 | 2,061–2,063 / 3,796–3,902 / 2,326–3,081 |

The x86 work in PR #2 speeds up program starts and large-code programs (+25 % Doom, 1.8x busybox
pipelines), not CoreMark's inner loop. The x86_64 JIT was not made 2x faster here.

CoreMark (CRCs validated; not reportable scores). Host rows by `measure-host.sh` (21:32), the
straight-to-wasm rows 23:52, in-tab rows `?auto=bench` 00:19 (JIT) and 00:15 (`?jit=0`):

| run | it/s | vs native |
|---|---|---|
| x86_64 native | 29,969 | 100 % |
| the same source compiled straight to wasm32 (wasi-sdk 34, Node WASI) | 37,951 | 127 % (see below) |
| x86_64 pisco AOT, **inside the guest** in the tab (kwwasi) | 14,800–15,353 | ~50 % |
| x86_64 pisco AOT in Node (pisco's runtime, no guest) | 15,300 | 51.1 % |
| aarch64 qemu-user 10.0.13 (native host) | 7,485 (7,921 at 100k iterations) | 25.0 % |
| riscv64 qemu-user (native host) | 6,412 (6,772 at 100k) | 21.4 % |
| aarch64 in the tab, kwemu A64 + JIT | 3,840 | 12.8 % |
| riscv64 in the tab, kwemu RV64 + JIT | 3,043 | 10.2 % |
| x86_64 in the tab, kwemu x86-64 + JIT | 1,948 | 6.5 % |
| aarch64 / riscv64 / x86_64, interpreter only (`?jit=0`) | 988 / 961 / 482 | 3.3 / 3.2 / 1.6 % |

Differential: every CoreMark run above (native, qemu-user aarch64 and riscv64, kwemu x86-64 / A64 /
RV64 with and without JIT, pisco AOT, straight-to-wasm) validates its CRCs; at the same 100,000
iterations native, qemu-user (both ISAs), direct wasm and pisco AOT all report crcfinal 0xd340.

pisco versus wasm itself: the straight-to-wasm build is not like for like with native (wasm32's 4-byte
pointers suit CoreMark's linked lists, and it is another clang), but it is the right yardstick for the
lifter: at the same 100,000 iterations in the same guest through kwwasi, direct wasm ran 36,088 /
36,617 / 39,730 it/s and pisco's lifted x86-64 14,432 / 14,793 / 15,378, so **pisco's CoreMark is about
2.5x slower than the source compiled to wasm** (the RFC's target was ≤ 1.25x). For Doom the gap is smaller:
**1.85x** (below).

Doom timedemo (Freedoom DEMO1, 7117 tics, no drawing; every engine ends on the same last picture, FNV-1a
3ac75f8d, 7156 frames):

| run | fps |
|---|---|
| x86_64 native | 2,568 / 2,622 |
| straight to wasm, in the guest (kwwasi) | 2,093 / 2,129 |
| x86_64 pisco AOT, in the guest (kwwasi) | 1,127 / 1,153 (beside two emulated timedemos: 1,159) |
| riscv64 / aarch64 qemu-user (host) | 614–776 / 681–700 |
| aarch64 / riscv64 / x86_64 kwemu JIT, in the guest (Node) | 451 / 357 / 257 |
| in the tab, all four at once (the emulated three share one guest CPU) | AOT 916, aarch64 122, riscv64 108, x86_64 96 |
| in the tab, attract mode, all four at once | ~50–79 fps each (paced by the game, not the CPU) |

## Licences

pisco code here: GPL-2.0-or-later. unkernel patches: the kernel patch is GPL-2.0-only (Linux); kwemu
changes and the riscv64 JIT GPL-2.0-or-later (the restored riscv64 code is unkernel's own,
GPL-2.0-or-later); the WASI shim (js/) follows unkernel's js licence (MIT). Guest software,
all open source and built from source or taken from Alpine packages: busybox (GPL-2.0, Alpine
busybox-static 1.37.0-r32 for aarch64 from unkernel's base, and for x86_64 and riscv64 from Alpine's
apks), CoreMark (Apache-2.0 with EEMBC's trademark terms: these runs are
labelled "not reportable"), file 5.46 (BSD-2-Clause), musl (MIT, linked by zig cc), doomgeneric
(GPL-2.0, github.com/ozkl/doomgeneric e257a09, Chocolate Doom based; the kwfb backend and w_file_kw.c here
are GPL-2.0-or-later), Freedoom 0.13.0 phase 1 (BSD-3-Clause; COPYING.txt ships in the guest at
/usr/share/doc/doomgeneric/). No id Software data. The page bundles
the unkernel SDK (MIT) and xterm.js (MIT). qemu-user (GPL-2.0, Debian) is only run on the host for the
reference rows, never shipped.
