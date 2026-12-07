# One Linux kernel, three CPU architectures, one browser tab

A demo in the spirit of ClairLabs' "boot Linux in milliseconds and run riscv64, aarch64 and x86_64
executables without rebooting" (x.com/clair_labs/status/2129419135046291501), built on pisco's plan for
Linux programs (docs/research/x86-paths.md): unkernel (Linux 7.3 compiled to WebAssembly) with kwemu as
the user CPU, and pisco's lifter as the ahead-of-time path for x86-64.

What the page does:

- **Instant start**: restores a booted guest from a snapshot (19.4 MiB, 256 MiB guest) to a shell that
  answers, and times every step (kernel fetch + compile, snapshot fetch, decode, restore, prompt).
  `?cold=1` boots the same kernel and initramfs from scratch instead, timed the same way.
- **Three ISAs in one running kernel, chosen per binary**: the kernel's ELF loader picks the kwemu front
  end from `e_machine` at `execve` (EM_X86_64, EM_AARCH64, EM_RISCV). No binfmt_misc, no qemu, no reboot,
  one shared page cache, file system, pipes and scheduler.
- **Cross-ISA pipes and files**: `seq 3 | isa-x86_64 filter | isa-aarch64 filter | isa-riscv64 filter`,
  a file written by a riscv64 program read by an x86-64 one, `file` (itself a riscv64 binary) naming
  every ISA, `uname -m` and `/proc/cpuinfo` as each ISA's task sees them.
- **The same benchmark on every ISA** (CoreMark, built from source per ISA) in the tab, next to the same
  binaries natively, under qemu-user, and the x86-64 one lifted ahead of time by pisco (wasm) in Node
  and in Chrome.

## What was added

unkernel (patches in `unkernel-patches/`, against pithings/unkernel `x86-exp` 74c2ebd):

1. `guest/base`: busybox-static re-pinned to 1.37.0-r32 (r31 left Alpine's CDN).
2. A riscv64 user front end: the RV64GC interpreter unkernel started with (removed in a1acf31)
   restored as `src/rv64` on today's ISA-neutral kwemu core (shared MMU, TLBs, parking, snapshots);
   kernel patch `wasm-run-riscv64-user-space-beside-arm64-and-x86-64.patch`: exec accepts EM_RISCV,
   the riscv64 syscall ABI (a7/a0..a5), open-flag translation (arm64 and riscv64 differ), rt_sigaction
   without sa_restorer, riscv64 signal frames and sigreturn trampoline, uname/cpuinfo/hwcap/auxv, hwprobe
   (ENOSYS) and flush_icache.
3. riscv64 decoded blocks: the old RV64 op executor restored as `src/rv64/exec.zig`, run from the
   shared block cache (keys `pc | 1<<62`, so they never meet A64 blocks of the same pc). No JIT.
   In-guest CoreMark 340 → ~950 it/s. unkernel's kwtest suite still passes (0 failures).

pisco (this folder): guest programs (`guest/`), the initramfs (`mkinitrd.sh`), the Node snapshot and
timing script (`snapshot.mjs`), host reference measurements (`measure-host.sh`), the page (`web/`), a
headless Chrome runner (`web/run-chrome.mjs`) and `build.sh` that does all of it.

Not done: i386 (the kernel has no CONFIG_COMPAT; kwemu decodes i386 but the kernel refuses EM_386), a
riscv64 JIT tier, and running pisco's lifted code *inside* the guest (the AOT seam into kwemu is only
designed in x86-paths.md); the AOT numbers come from pisco's own runtime, outside the guest.

## Build and run

```sh
tools/multiisa/build.sh /path/to/work            # unkernel guest initrd snapshot aot results site
node tools/multiisa/web/serve.mjs /path/to/work/site 8765
# open http://127.0.0.1:8765/   (?cold=1 cold boot, ?auto=demo or ?auto=bench runs a script, ?snap=gz)
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/run-chrome.mjs \
  "http://127.0.0.1:8765/?auto=demo" out demo --video                     # screenshots, timings JSON, webm
```

The page needs a browser with JSPI (Chrome 137+). Steps can be run alone (`build.sh WORK site`).

## Measured (2026-12-06, America/Santiago; Intel Xeon, 8 vCPUs, shared box; Chrome 156 headless, Node 24.22.1)

Startup (each a fresh headless Chrome against the local server, `cache-control: no-store`, 3 runs):

| | restore start → shell prompt | page load → shell prompt |
|---|---|---|
| snapshot restore (default) | 47–56 ms | 261–286 ms |
| snapshot restore, gzipped snapshot (3.5 MiB on the wire) | 51–56 ms | 299–305 ms |
| cold boot (`?cold=1`) | boot start → prompt 182–206 ms | 370–385 ms |

Node (snapshot.mjs, same kernel): cold boot → prompt 165–194 ms; restore → first command answered 72–132 ms.

CoreMark (auto iterations, each ≥ 10 s, CRCs validated; not reportable scores; single runs):

| run | it/s | vs native |
|---|---|---|
| x86_64 native | 28,009 | 100 % |
| x86_64 pisco AOT (wasm) in headless Chrome | 13,792 | 49.2 % |
| x86_64 pisco AOT (wasm) in Node | 13,585 | 48.5 % |
| aarch64 qemu-user 10.0.13 (native host) | 6,946 | 24.8 % |
| riscv64 qemu-user (native host) | 6,084 | 21.7 % |
| aarch64 in the tab (kwemu A64 + JIT, Linux in wasm) | 2,782 | 9.9 % |
| x86_64 in the tab (kwemu x86-64 + JIT) | 1,782 | 6.4 % |
| riscv64 in the tab (kwemu RV64 blocks, no JIT) | 946 | 3.4 % |

So for x86-64, pisco's AOT path is ~7.7x the in-guest emulated JIT, at half native speed.

## Licences

pisco code here: GPL-2.0-or-later. unkernel patches: the kernel patch is GPL-2.0-only (Linux); kwemu
changes GPL-2.0-or-later (the restored riscv64 code is unkernel's own, GPL-2.0-or-later). Guest software,
all open source and built from source or taken from Alpine packages: busybox (GPL-2.0, Alpine
busybox-static, unkernel's base), CoreMark (Apache-2.0 with EEMBC's trademark terms: these runs are
labelled "not reportable"), file 5.46 (BSD-2-Clause), musl (MIT, linked by zig cc). The page bundles
the unkernel SDK (MIT) and xterm.js (MIT). qemu-user (GPL-2.0, Debian) is only run on the host for the
reference rows, never shipped.
