# One Linux kernel, three CPU architectures, one browser tab

A demo in the spirit of ClairLabs' "boot Linux in milliseconds and run riscv64, aarch64 and x86_64
executables without rebooting" (x.com/clair_labs/status/2129419135046291501), built on pisco's plan for
Linux programs (docs/research/x86-paths.md): unkernel (Linux 7.3 compiled to WebAssembly) with kwemu as
the user CPU, and pisco's lifter as the ahead-of-time path for x86-64.

What the page does:

- **Instant start**: restores a booted guest from a snapshot (22 MiB, 256 MiB guest) to a shell that
  answers, and times every step (kernel fetch + compile, snapshot fetch, decode, restore, prompt).
  `?cold=1` boots the same kernel and initramfs from scratch instead, timed the same way.
- **Three ISAs in one running kernel, chosen per binary**: the kernel's ELF loader picks the kwemu front
  end from `e_machine` at `execve` (EM_X86_64, EM_AARCH64, EM_RISCV). No binfmt_misc, no qemu, no reboot,
  one shared page cache, file system, pipes and scheduler. Each front end has an interpreter and a JIT
  to wasm on unkernel's shared JIT core.
- **pisco's AOT build in the same shell**: the x86-64 CoreMark lifted ahead of time by pisco to wasm is
  a guest file (`/opt/multiisa/x86_64/coremark.aot.wasm`); the guest's binfmt_misc hands it to kwwasi,
  which runs it on the host's wasm engine (a worker of the page), its ELF segments and files read from
  the guest's file system.
- **Cross-ISA pipes and files**: `seq 3 | isa-x86_64 filter | isa-aarch64 filter | isa-riscv64 filter`,
  a file written by a riscv64 program read by an x86-64 one, `file` (itself a riscv64 binary) naming
  every ISA and the wasm module, `uname -m` and `/proc/cpuinfo` as each ISA's task sees them.
- **A real program in every ISA**: Alpine's busybox-static 1.37.0-r32 for x86_64, aarch64 (the shell
  itself) and riscv64 as `bb-x86_64`, `bb-aarch64`, `bb-riscv64`; `bb-$a seq 50000 | bb-$a sha256sum`
  gives the same hash on each, and `bb-x86_64 seq 50000 | bb-riscv64 sha256sum` crosses ISAs.
  (`guest/fetch-busybox.sh` takes the static-pie binaries from the sha256-pinned apks.)
- **The same benchmark on every ISA** (CoreMark, built from source per ISA) in the tab, beside the same
  binaries natively, under qemu-user, and pisco's AOT build in Node and in Chrome. `?jit=0` runs the
  guest with kwemu's interpreters only.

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

Not done: i386 (the kernel has no CONFIG_COMPAT: an ia32 syscall table, compat signal frames and ELF32
loading on the wasm arch; kwemu already decodes i386). pisco's AOT code runs as a separate wasm program
next to the guest's CPUs, not as blocks inside kwemu (the seam x86-paths.md designs).

## Build and run

```sh
tools/multiisa/build.sh /path/to/work            # unkernel guest aot initrd snapshot results site
node tools/multiisa/web/serve.mjs /path/to/work/site 8765
# open http://127.0.0.1:8765/
#   ?cold=1 cold boot, ?auto=demo or ?auto=bench runs a script, ?jit=0 interpreters only, ?snap=gz
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/run-chrome.mjs \
  "http://127.0.0.1:8765/?auto=demo" out demo --video                     # screenshots, timings JSON, webm
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/timings.mjs \
  http://127.0.0.1:8765/ out/startup 7                                     # min/median/max of N fresh launches
```

The page needs a browser with JSPI and cross-origin isolation (serve.mjs sends COOP/COEP; Chrome 137+).
Steps can be run alone (`build.sh WORK site`).

## Measured (2026-12-06, America/Santiago; Intel Xeon, 8 vCPUs, shared box; Chrome 156 headless, Node 24.22.1)

Start-up, `web/timings.mjs`, 7 fresh headless Chrome launches per mode against the local server
(`cache-control: no-store`), 21:43 -03, min / median / max in ms:

| mode | restore (or boot) start → shell prompt | page load → shell prompt |
|---|---|---|
| snapshot restore (default, 22 MiB) | 50.0 / 54.4 / 59.7 | 267.8 / 285.3 / 297.9 |
| gzipped snapshot (5.0 MiB on the wire) | 53.4 / 56.1 / 57.6 | 300.1 / 311.2 / 335.8 |
| cold boot (`?cold=1`) | 192.4 / 206.5 / 247.1 | 399.6 / 407.5 / 458.8 |

Node (`snapshot.mjs`, same kernel and initramfs, 21:40): cold boot → prompt 156 ms; restore → first
command answered 77–85 ms (3 runs, including snapshot decode).

CoreMark (auto iterations, each ≥ 10 s, CRCs validated; not reportable scores; single runs). Host rows
by `measure-host.sh` at 21:32 -03, in-tab rows by `run-chrome.mjs ?auto=bench` at 21:42 (JIT) and
21:35 (`?jit=0`, before busybox was added to the initramfs):

| run | it/s | vs native |
|---|---|---|
| x86_64 native | 29,969 | 100 % |
| x86_64 pisco AOT, **inside the guest** in the tab (kwwasi) | 15,322 | 51.1 % |
| x86_64 pisco AOT in Node (pisco's runtime, no guest) | 15,300 | 51.1 % |
| x86_64 pisco AOT in headless Chrome (pisco's page, no guest) | 14,947 | 49.9 % |
| aarch64 qemu-user 10.0.13 (native host) | 7,485 | 25.0 % |
| riscv64 qemu-user (native host) | 6,412 | 21.4 % |
| riscv64 in the tab, kwemu RV64 + JIT | 3,156 | 10.5 % |
| aarch64 in the tab, kwemu A64 + JIT | 3,114 | 10.4 % |
| x86_64 in the tab, kwemu x86-64 + JIT | 1,899 | 6.3 % |
| riscv64 in the tab, interpreter only (`?jit=0`) | 961 | 3.2 % |
| aarch64 in the tab, interpreter only | 919 | 3.1 % |
| x86_64 in the tab, interpreter only | 412 | 1.4 % |

So for x86-64 in the same guest, pisco's AOT build runs ~8x the emulated JIT and ~37x the
interpreter, at half native speed, with no measurable cost from running inside the guest. The riscv64
JIT took riscv64 from 961 to 3,156 it/s.

## Licences

pisco code here: GPL-2.0-or-later. unkernel patches: the kernel patch is GPL-2.0-only (Linux); kwemu
changes and the riscv64 JIT GPL-2.0-or-later (the restored riscv64 code is unkernel's own,
GPL-2.0-or-later); the WASI shim (js/) follows unkernel's js licence (MIT). Guest software,
all open source and built from source or taken from Alpine packages: busybox (GPL-2.0, Alpine
busybox-static 1.37.0-r32 for aarch64 from unkernel's base, and for x86_64 and riscv64 from Alpine's
apks), CoreMark (Apache-2.0 with EEMBC's trademark terms: these runs are
labelled "not reportable"), file 5.46 (BSD-2-Clause), musl (MIT, linked by zig cc). The page bundles
the unkernel SDK (MIT) and xterm.js (MIT). qemu-user (GPL-2.0, Debian) is only run on the host for the
reference rows, never shipped.
