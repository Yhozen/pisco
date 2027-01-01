# One Linux kernel, four instruction sets, one browser tab

A demo in the spirit of ClairLabs' "boot Linux in milliseconds and run riscv64, aarch64 and x86_64
executables without rebooting" (x.com/clair_labs/status/2129419135046291501), built on pisco's plan for
Linux programs (docs/research/x86-paths.md): unkernel (Linux 7.3 compiled to WebAssembly) with kwemu as
the user CPU, and pisco's lifter as the ahead-of-time path for all three: x86-64, and (since Dec 7) riscv64
and aarch64 through its new RV64 and AArch64 front ends, which began as two small translators written in this
folder for the demo, rv2c and a2c (see below).

> RV64 is a front end of pisco's lifter: `crates/lifter/src/rv64.rs` is rv2c (`tools/multiisa/rv2c/rv2c.py`,
> the demo translator it came from) ported to Rust; the lifter takes it for any riscv64 ELF and
> `tools/build-app.sh` builds it with `base/linux-rv64` (`rt/linux-rv64`). Its C is byte-identical to
> rv2c.py's on every riscv64 binary here, and the x86 lifts are unchanged. It is a front end in the shape of
> the lifter's 6502 one (its own translation and runtime), **not** yet on a shared back end, CPU struct or
> Linux layer with x86-64 (`FRONTENDS.md`: step 2 and most of step 3 not done; the RV64 and AArch64
> runtimes do share one generic-table Linux layer, `rt/linux-generic`, since 16:1x Dec 7). The same holds for AArch64 since 13:2x:
> `crates/lifter/src/a64.rs` is a2c (`tools/multiisa/a2c/a2c.py`) ported to Rust on Capstone's C library
> (`capstone-sys`), built with `base/linux-a64` (`rt/linux-a64`), its C byte-identical to a2c.py's. rv2c.py
> and a2c.py stay in the tree as the references the Rust output is diffed against; the demo's AOT builds
> all come from the lifter.

**With windows**: [desktop/](desktop/README.md) is a desktop on the same kernel, where graphical programs of the three
64-bit instruction sets are windows of the page.

What the page does:

- **Instant start**: restores a booted guest from a snapshot (20.6 MiB, 256 MiB guest; the machine is built
  while it downloads, What was added 10) to a shell that
  answers, and times every step (kernel fetch + compile, snapshot fetch, decode, restore, prompt).
  `?cold=1` boots the same kernel and initramfs from scratch instead, timed the same way.
- **Three ISAs in one running kernel, chosen per binary**: the kernel's ELF loader picks the kwemu front
  end from `e_machine` at `execve` (EM_X86_64, EM_AARCH64, EM_RISCV). No binfmt_misc, no qemu, no reboot,
  one shared page cache, file system, pipes and scheduler. Each front end has an interpreter and a JIT
  to wasm on unkernel's shared JIT core.
- **i386 too** (unkernel patch 11): static ELF32 i386 programs (`isa-i386`, `coremark-i386`, built
  for i686 with zig cc) run on kwemu's x86 front end in 32-bit mode, through a small loader and
  int 0x80 table in the kernel instead of CONFIG_COMPAT (see *What was added*, 9).
- **Doom six ways at once** (doomgeneric + Freedoom, built from source): `doom3` starts the x86-64,
  AArch64 and RISC-V 64 builds of the same C source in the guest (kwemu, JIT), each drawing its 320x200
  sixth of one 1920x208 `/dev/fb0` (kwfb lets one open file draw, so the shell opens it once and every copy
  inherits it), plus the same three binaries translated ahead of time to wasm: x86-64 and riscv64 lifted
  by pisco (aarch64 through its AArch64 front end). Those three run in kwwasi on the browser's wasm engine and stream 8-bit
  frames through a FIFO each to a native copy that draws them. The page paints the six slots and shows
  each process's own frame rate (a frame counter it writes under its picture). "Doom timedemo race" runs
  the same 7117-tic demo flat out in all six at once.
- **Fork the running machine**: snapshot the guest while the six Dooms run and resume two copies of it,
  each in a kernel worker of its own, beside the original (the WAD mount comes along). All six Dooms go on
  in every copy: the three emulated ones are guest processes and simply resume; the three AOT ones ran in
  host workers that belong to the original, so the page kills their stubs in each copy and starts them
  again into the same FIFOs, where the copy's drawing relays wait for a new writer (`-kwloop`). Each copy
  shows its six frame rates (fork run 05:01 -03: copy 1 JIT 52 / 64 / 63, AOT 37 / 39 / 92 fps; copy 2
  JIT 51 / 66 / 65, AOT 40 / 43 / 44, for x86-64 / AArch64 / RISC-V; attract mode, paced by the game; a
  restarted AOT copy's first second can read high, like the 92 here or 95 in the 03:54 film, while it
  catches up).
- **AOT builds in the same shell**: the x86-64, riscv64 and aarch64 CoreMark and Doom lifted by pisco are
  guest files (`coremark-x86_64-aot`,
  `coremark-aarch64-aot`, `coremark-riscv64-aot`, `doom-*-aot`); the
  guest's binfmt_misc hands them to kwwasi, which runs them on the host's wasm engine (a worker of the
  page), their files read from the guest's file system.
- **Transparent AOT at `execve`**: the guest kernel's kwaot binfmt (unkernel patch 8) runs an x86-64,
  AArch64 or RISC-V 64 ELF whose translation is in `/var/cache/kwaot<real path>@<size>.wasm` through a
  30 KB helper (`guest/kwaot/kwaot.c`: sets `SW_EXE` for pisco's runtime, then execs the module, which
  binfmt_misc hands to kwwasi). So the plain names, `coremark-aarch64` or `doom-riscv64`, run their wasm
  translation (pisco's output) when the cache has one and kwemu's JIT otherwise; a name
  ending in `-jit` (`coremark-aarch64-jit`) or `kwaot.enable=0` (`/sys/module/kwaot/parameters/enable`)
  keeps kwemu. The size in the key keeps a stale translation from running for a replaced binary. The
  page's demo and the film run the same `coremark-<isa>` with kwaot on and off.
- **Cross-ISA pipes and files**: `seq 3 | isa-x86_64 filter | isa-i386 filter | isa-aarch64 filter | isa-riscv64 filter`,
  a file written by a riscv64 program read by an x86-64 one, `file` (itself a riscv64 binary) naming
  every ISA and the wasm module, `uname -m` and `/proc/cpuinfo` as each ISA's task sees them.
- **A real program in every ISA**: Alpine's busybox-static 1.37.0-r35 for x86_64, aarch64 (the shell
  itself) and riscv64 as `bb-x86_64`, `bb-aarch64`, `bb-riscv64`.
- **The same benchmarks on every ISA** (CoreMark, Doom timedemo), beside the same binaries natively,
  under qemu-user, compiled straight to wasm (to tell wasm's cost from pisco's), and pisco's AOT build.
  Every engine ends the Doom timedemo on the same picture (a differential check).

## What was added

unkernel (patches in `unkernel-patches/`, against Yhozen/unkernel `main` 4cffbba, which has PR #2's x86
work; `git am` checked on a clean 4cffbba; they applied unchanged from the earlier 74c2ebd base):

1. `guest/base`: busybox-static re-pinned to 1.37.0-r32 (r31 left Alpine's CDN), and with patch `0018` to r35 (r32 left too).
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
6. (`0006`) the riscv64 JIT calls the interpreter's op for what it does not compile; (`0007`)
   `decodeSnapshot(bytes, {forRestore: true})` leaves the memory image in place for a restore.
7. Kernel patch `wasm-run-cached-ahead-of-time-translations-of-ELF-pr.patch` (`0008`):
   `arch/wasm/kernel/kwaot.c`, a binfmt inserted ahead of the ELF loader (see *Transparent AOT* above). It
   only rewrites argv and switches the interpreter, like binfmt_script; the translation itself runs as
   before through binfmt_misc and kwwasi. Cost per exec of a program without a translation (one
   `kern_path` lookup): 100 execs of `isa-x86_64` took 0.05–0.10 s with it on, 0.05–0.06 s off (busybox
   `time`, 10 ms resolution: within noise).
8. (`0009`) snapshots leave kwemu's decoded ops out (`kw_dead_on_reset()`; a restore drops them first):
   the demo's snapshot 22.4 → 20.4 MiB. (`0010`) the `lower` step drops wasm-ld's 16.3 MiB `.bss`
   zero fill from the start function (`kernel/tools/zero-fill.mjs`; the memory is always new). Node:
   restore → first command answered 36.0 → 29.3 ms (median of 9); headless Chrome: no measurable change
   (52–59 ms either way; there the first restore is ~17 ms of memory copy, ~16 ms of Enter → prompt with
   the kernel's code compiled lazily as it runs, and the rest instantiate and resume).
9. (`0011`) static i386 programs, without CONFIG_COMPAT (`arch/wasm/kernel/x86_32.c`, `x86_32_table.h`).
   kwemu already ran 32-bit x86 code (compat-mode decoding, 32-bit addresses, GDT TLS descriptors); the
   kernel lacked an i386 ABI. Added: a binfmt for ET_EXEC EM_386 ELF32 without PT_INTERP (segments, brk,
   a 32-bit argv/envp/auxv stack; the task gets TIF_X86 + TIF_X86_32, so TASK_SIZE is 0xffffe000 and mmap
   stays below 4 GiB, and starts with CS = 0x23), and int 0x80 through a table of the 85 syscalls whose
   arguments mean the same with each 32-bit register zero-extended (the x86-64 table's entries), plus
   wrappers for 32-bit iovecs, mmap2, lseek/_llseek, terminal ioctls, fcntl without record locks, uname
   (`i686`), wait4's rusage, struct sigaction and set_thread_area (musl's TLS). Limits: static programs
   only (no ld.so), any other syscall is -ENOSYS (execve, sockets, ...), and there are no ia32 signal
   frames, so a signal with a handler kills an i386 task with SIGSEGV (default actions work). Checked with
   the demo's `isa` (uname, cpuinfo, pipes with the three other ISAs), CoreMark (same CRCs as the x86-64
   build) and a test of malloc/mmap/files/stat/fseek/fork/wait/TLS/environment.
10. (`0012`) the first restore while the snapshot downloads (`js/core/snapshot.ts` decodeSnapshotStream,
   streamSnapshotMemory; `kernel.ts` boot()). The snapshot's header comes first; the page calls
   createKernel as soon as it is in (and the kernel module compiled), so the machine is allocated and
   instantiated during the download, and each 64 KiB memory chunk is copied into its memory as it arrives.
   When the last byte is in, only the start is left. The page does this by default (`?stream=0`: download,
   then restore, as before; `?snap=gz` also takes the old path).
11. (`0013`) that download reads straight into the snapshot's buffer (a BYOB reader on the fetch body),
   with no copy of each piece the stream hands over (`?byob=0`: the copying reader).
12. (`0014`) i386 code runs faster: kwemu's JIT checks every compat-mode memory access against its segment
   (limit, present, type, expand-down; ~30 wasm ops). For an ordinary present, writable, expand-up data
   segment (the flat DS/SS/ES an i386 program uses) both reads and writes are allowed, so it now tests the
   attribute once and checks only the limit; any other segment takes the full check as before. Measured
   in the paragraph on i386 below.
13. (`0015`) INC/DEC m and IMUL r, m become JIT ops (`inc_dec_m`, `imul_m`, both modes): kwemu decoded
   neither memory form, so each one left compiled code for the reference executor (i386 CoreMark runs
   17M of them per 3,000 iterations). The same patch fixes the reference executor: it faulted INC/DEC m on
   an unmapped page as a read; the CPU (checked on this machine) and the JIT report a write.
14. (`0016`) in i386 code, MOV AL/AX/EAX <-> [disp32] (A0-A3) and PUSH imm/m32 become JIT ops too
   (`load_u`/`store_r` of an absolute address, and a new `push_v`): the i386 Doom build runs 237M of the
   moffs forms and 54M pushes in its timedemo.
15. (`0017`) x86-64 instructions that cross a page are compiled: kwemu made each one a block of its own,
   single-stepped by the reference executor outside compiled code, which ended the JIT region every time
   (CoreMark's shipped layout has three in hot loops: 3.02M single steps, 3.86M block entries per 2,000
   iterations). In long mode the instruction is now decoded whole and compiled like any other; before it
   runs, its bytes on both pages, through the current executable mappings, are checked against the ones it
   was decoded from (a mismatch hands it back and it is decoded again). Compat mode keeps the old path.
   CoreMark x86-64 in the tab 1,678 → 2,476 it/s (i386 946 → 1,300 in the same runs, 16:43 vs 19:57); Doom x86-64 on kwemu 254 fps, 7156 frames, 3ac75f8d.

pisco (this folder): guest programs (`guest/`), the initramfs (`mkinitrd.sh`), the Node snapshot and
timing script (`snapshot.mjs`), host reference measurements (`measure-host.sh`), the page (`web/`), a
headless Chrome runner (`web/run-chrome.mjs`), repeatable start-up timings (`web/timings.mjs`) and
`build.sh` that does all of it.

**pisco main (since 19:20 Dec 7 the demo is built from it).** This folder lives on
`gabriel/multi-isa-demo-on-main`: the demo branch merged with pisco's origin/main f97c12f (163 commits past
our base a0e4b1a; conflicts in `tools/build-app.sh` and `crates/lifter/src/main.rs`, merge 3c6dbf9). Main's
lifter work (lazy flags, registers in wasm locals via `rt_gm_base`, `rt_mem0`, inlined flag helpers,
cmp;jcc as one compare, AGAIN loop re-entry, the call-through-pointer cache) helps the x86-64 front end.
Same guest, kwwasi, interleaved rounds (`perf/aotab.sh` on the box), crcfinal 0xd340 and Doom 7156
frames / 3ac75f8d in every run:

| x86-64 pisco AOT | our branch (834520d) | on main | straight to wasm | ratio ours → main |
|---|---|---|---|---|
| CoreMark 100k, it/s | 18,447 / 16,984 / 17,419 / 17,044 | 20,263 / 17,331 / 18,553 / 18,149 | 39,339 / 35,186 / 34,176 / 35,740 | 0.47–0.51x → 0.49–0.54x |
| Doom timedemo, fps | 1,258 / 1,137 / 1,164 / 1,112 | 1,501 / 1,318 / 1,474 / 1,369 | 1,961 / 1,873 / 1,946 / 1,887 | 0.59–0.64x → 0.70–0.77x |

Our `LIFTER_LOCAL_REGS` does not compose with main's AGAIN loops (a body re-entered through the AGAIN switch
read its local registers unset); it now skips such functions, and the demo's CoreMark is built without it
(on main it is slower than main's own register handling: 18,242 vs 19,482 it/s in Node). The RV64 front
end's output is byte-identical on main; AArch64's differs a little through the runtime and runs at the same
speed (CoreMark 18,359 vs 19,142, Doom 1,304 vs 1,277 fps). Main's techniques were already there in those
two front ends' own form: registers are C locals, NZCV four locals, guest memory one array of its own
(`G + (u32)a`, what `rt_gm_base`/`rt_mem0` give the x86 code); the AGAIN valve has an opt-in counterpart
(`RV2C_BUDGET=1`; tried, it was slower here, 10.0k vs 15.2–16.2k it/s, and broke Doom, so it stays off).
The x86-64 Doom is lifted with `LIFTER_AGAIN=0` (df8f87f): in the guest, interleaved, 1,557 vs 1,501 fps
median, ahead in 7 of 7 rounds in both orders; CoreMark showed no difference and keeps AGAIN. The page's
six Dooms in the guest after that (20:46 Dec 7): AOT x86-64 1,587 / AArch64 1,203 / RV64 1,264 fps, kwemu
JIT 240 / 406 / 375 fps, all 7156 frames / 3ac75f8d. The rows below were measured on our branch before the
merge.

pisco's lifter and runtime (each change on its own commit, measured):

- **`LIFTER_LOCAL_REGS`** (lifter, f1ac32c + c2a57c9), opt-in. Lifted functions keep the guest registers in
  `c->r[16]`; with wasm32-wasip1-threads `c` points into *shared* memory, so clang may not promote or sink
  stores to it out of a loop, and every lifted loop wrote its registers back on each iteration (seen as
  `i64.store`s inside core_list_find's loop). With the flag, a Linux app's plain functions (no landing
  pads, no soft entries) keep them in a local `u64 rl[16]`, copied from/to `c->r` around each statement
  that hands `c` to a call and before each return. `=1` does it for functions with a loop, `=all` for every
  plain function (the same speed on CoreMark); unset, the output is byte-identical to before. The guest's
  x86-64 CoreMark is the `=all` build; Doom keeps the default (no gain, see Measured).
- **Indirect-call cache** (runtime `rt/core.c`, 60e1889, always on): `rt_call` → `rt_dispatch` did a binary
  search of the function table per indirect call (7 % of the lifted Doom timedemo's samples); a 4096-slot
  direct-mapped cache of table indices, checked on use, sits in front of it. Doom +8 %.

The RV64 front end (`crates/lifter/src/rv64.rs`, `rt/linux-rv64/`, `bases/linux-rv64/`; written first as
rv2c, `rv2c/`: `rv2c.py`, `rv2c-rt.{h,c}`, `build.sh`, kept as the reference the Rust output is diffed
against): static RV64GC Linux ELF → C → wasm (wasi-sdk clang -O2; `build-app.sh` with `RV_MEM_MB` for the
program's memory). Whole functions are grouped into C functions of ~600 instructions with the registers as
locals; direct branches are gotos, indirect jumps go through a dense pc table, calls are nested runs
(`rv_call` until pc == return address with the same sp, so return addresses are not dispatch entries and
loops stay reducible), registers are synced around calls by the psABI (tp/gp reloaded: musl sets tp
inside a function), auipc+jalr pairs become direct gotos, small leaves are inlined per call site, and
jump tables inside a function use that function's own switch. Small chunks matter because V8 has no OSR
for wasm (a 2,500-instruction chunk never left Liftoff). It wants an unstripped ELF (FUNC symbols; a
heuristic covers stripped ones) and a small syscall layer on wasi-libc (`rt/linux-generic/`, shared with the
AArch64 runtime since 16:1x Dec 7; the RV64 runtime's own copy before it returned wasi-libc's errno numbers
to the guest, so busybox said "No error information" for a missing file). It is checked by
CoreMark's CRCs and Doom's last-picture hash, both equal to native; it is a demo, not a general tool
(static musl binaries, no threads, signals or fork in the translated program).

The AArch64 front end (`crates/lifter/src/a64.rs`, `rt/linux-a64/`, `bases/linux-a64/`; since 13:2x Dec 7)
is a2c ported to Rust, decoding with Capstone 5.0.6 through `capstone-sys` (built into the lifter); what
follows describes a2c, whose C it writes byte for byte (`LIFTER_A2C_NAMES=1` writes a2c's file names).
a2c (`a2c/`: `a2c.py`, `a2c-rt.{h,c}`, `build.sh`, `difftest.py`; written 2026-12-07 03:04–03:42):
static AArch64 Linux ELF → C → wasm32-wasi, decoded with Capstone 5 (python3-capstone). It needs no
symbols (the guest's CoreMark and Doom are stripped builds): every branch target is a label, and a C
function starts at each call target, code address found in data, and the entry point (Doom: 746
functions in 26 files; one function for the whole program took clang over 10 minutes and was dropped).
Branches inside a function are gotos; `bl` calls the target's function; a branch out of a function, or an
indirect jump (`br`) to an address it does not hold, returns the address to a loop that finds the function
by binary search, and its `switch` over the addresses an indirect jump can reach (adr/adrp+add constants,
code addresses in data, decoded jump tables, return addresses). Registers, NZCV and v0–v31 are globals;
scalar double/single FP and the NEON ops these two programs use (lane by lane in C); the syscall layer is
rv2c's (aarch64 and riscv64 share the generic syscall numbers). `difftest.py` checks it instruction by
instruction: every distinct instruction shape of an ELF (up to N examples, two random states each) is run in
Unicorn 2.1.4 (QEMU's AArch64 core, in a venv, not shipped) and in a2c's C compiled for the host, comparing
x0–x30, sp, NZCV, v0–v31, memory and branch direction. It found three bugs (element-to-element `mov`,
vector `mvn` and `neg`), fixed; Doom: 657 shapes, 5,505 runs agree; CoreMark: 413 shapes, 1,446 agree.
Results: CoreMark CRCs as native (crcfinal 0xd340 at 100k), Doom's timedemo ends on 3ac75f8d after 7156
frames like every other engine. Same limits as rv2c (static musl, one thread, no signals or fork).
Speed (04:18–04:57): a 1024-entry direct-mapped cache in front of the binary search that finds the function
for an address (indirect calls, branches into another function), and adrp+add code addresses that are not
jump-table anchors (function pointers such as Doom's `colfunc = R_DrawColumn`) as functions of their own:
Doom timedemo in Node 1,122–1,148 → 1,271–1,277 fps (the cache is most of it); in the guest beside pisco's
x86-64 build, alone and interleaved, a2c 1,209 / 1,209 vs pisco 1,209 / 1,284 (before: a2c 1,038 / 1,065
vs pisco 1,227 / 1,245). Tried and dropped: registers and flags as C locals in each function (stored at
every return, reloaded around calls): Doom fell to 845–950 fps, code grew 2.8 → 4.5 MB; NZCV liveness with
block-local flags: Doom +2 %, CoreMark −4 %.
Generality check (04:00–04:17, not in the guest): the guest's own Alpine busybox 1.37.0 (static-pie,
stripped) translates whole: 225,774 instructions, 2,905 functions, 59 jump tables all resolved, 9.3 MB of
wasm; 25 applet commands (sha1/sha256/sha512/sha3, md5, awk, sort, factor, bc, dc, base64, crc32, uniq, od,
sed, cut, …) over `seq 1 20000` print byte-for-byte what the native x86-64 busybox prints. Its difftest
(3,135 shapes) first flagged by-element vector multiplies and scvtf/ucvtf from FP registers, fixed, then
no mismatches; ~110 rare SIMD/atomic shapes are unsupported and trap if ever reached.

pisco Doom backend and tools (`guest/doom/`): `doomgeneric_kwfb.c` (slots of /dev/fb0, options as
arguments because pisco's runtime passes no environment, `-kwout`/`-kwrelay` frame stream, `-kwfps` with a
hash of the last picture), `w_file_kw.c` (`-kwmapwad`: the WAD read into memory at open, so the pisco copy
makes no file reads while it plays: each would be a round trip to kwwasi in a busy guest), `doom3`,
`build.sh` (pinned doomgeneric e257a09 and Freedoom 0.13.0 by sha256), `build-wasm.sh` (straight-to-wasm
comparison builds).

Not done: dynamic i386 programs, i386 signal handlers, an i386 AOT path (see 9 above; the lifter decodes
x86-64 only). The RV64 and AArch64 front ends are part of pisco's lifter and share one generic-table Linux
layer (`rt/linux-generic`), but not a back end, CPU struct or Linux layer with x86-64 (`FRONTENDS.md`). pisco's AOT code runs as a separate wasm program
next to the guest's CPUs, not as blocks inside kwemu (the seam x86-paths.md designs).

## Build and run

```sh
tools/multiisa/build.sh /path/to/work            # unkernel guest aot initrd snapshot results site
node tools/multiisa/web/serve.mjs /path/to/work/site 8765
# open http://127.0.0.1:8765/
#   ?cold=1 cold boot, ?auto=demo|bench|doom|race|fork|film runs a script, ?jit=0 interpreters only, ?again=N N more (warm) restores, ?snap=gz
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/run-chrome.mjs \
  "http://127.0.0.1:8765/?auto=demo" out demo --video                     # screenshots, timings JSON, webm
# the film (media/demo.mp4, 50 s, recorded 20:39 Dec 7 from this branch (pisco main) with patches 1-17 and the pisco-main row in the side table, box load average ~1.4: streamed restore 30.0 ms, page load 427 ms, warm 21-41 ms, fork snapshot 78 ms, copies 207/225 ms, four-ISA pipe and sum loop, transparent AOT, six Dooms with all three AOT ones lifted by pisco, fork): ?auto=film&again=3, then
#   ffmpeg -i out/film.webm -c:v libx264 -preset slow -crf 23 -pix_fmt yuv420p -movflags +faststart demo.mp4
NODE_MODULES=/path/to/work/node_modules node tools/multiisa/web/timings.mjs \
  http://127.0.0.1:8765/ out/startup 7                                     # min/median/max of N fresh launches
```

The page needs a browser with JSPI and cross-origin isolation (serve.mjs sends COOP/COEP; Chrome 137+).
Steps can be run alone (`build.sh WORK site`).

## Measured (2026-12-06/07, America/Santiago; Intel Xeon, 8 vCPUs, shared box; Chrome 156 headless, Node 24.22.1)

Note: at ~02:07 -03 the box was restarted on a host that runs native CoreMark ~7 % slower (28,827 vs
31,027 it/s at 200k iterations); rows measured after that say so. Ratios are from interleaved runs.

i386 (patch 11), Dec 7 12:1x–12:2x: CoreMark built for i686 in the guest under Node (harness), 30,000
iterations: 456 it/s, crclist 0xe714, crcmatrix 0x1fd7, crcstate 0x8e3a, crcfinal 0x5275 (the x86-64
build on kwemu, same run: 1,405 it/s, crcfinal 0x5275); 1,000 iterations: 485 it/s (Node), 452 (headless
Chrome demo). `isa sum` (sum 1..200000, now a 64-bit sum on every ISA): i386 12.3 / 0.78 ms, x86_64
5.5 / 0.28 ms (first run / JIT cache). The i386 path is about a third of the x86-64 one on CoreMark. An i386 Doom
(doomgeneric for i686, not in the initramfs) ends its timedemo on the same picture, 7156 frames, fnv1a
3ac75f8d, at 50.8 fps.

i386 segment checks (patch 14), Dec 7 13:45–14:15: with the limit-only path for flat data segments,
CoreMark i386 3,000 iterations, five interleaved pairs (Node harness): 403 / 487 / 530 / 519 / 534 →
614 / 611 / 593 / 596 / 626 it/s (median 519 → 611, +18 %), crclist 0xe714 every run; `isa-i386 sum` same
result. The i386 Doom timedemo, two interleaved pairs: 53.8 / 55.3 → 65.3 / 60.8 fps, 7156 frames, fnv1a
3ac75f8d each. kwemu's x86 unit tests with the JIT (two of the variants, 108 each, including the
segment-protection audit) pass. Upper bound seen with no segment checks at all (an experiment, not kept,
since it is wrong): ~+36 %. x86-64 code never runs this check (compat mode only).

i386 instructions kwemu did not compile (patches 15, 16), Dec 7 14:16–15:16: a stats kernel (`kernel/build.sh
stats`) counts the generic ops, the instructions that leave compiled code for the reference executor. i386
CoreMark had 18.7M per 3,000 iterations (INC m32 11.0M, IMUL r32,m32 5.9M, DEC m32 0.8M, PUSH m32 0.9M), the
x86-64 build 11.6k; the i386 Doom timedemo 367M (MOV moffs 237M, PUSH m/imm 54M, IMUL m 22M, SHRD 22M, ...).
With INC/DEC m and IMUL r,m compiled (patch 15), CoreMark i386 3,000 iterations, five interleaved pairs:
647 / 671 / 602 / 605 / 565 → 844 / 1,022 / 1,093 / 1,029 / 1,020 it/s (median 605 → 1,022, +69 %), crcfinal =
native every run; x86-64 unchanged. With the moffs and PUSH forms too (patch 16): CoreMark 1,050 → 1,103
(median), the i386 Doom timedemo 68.9 / 66.9 → 88.0 / 84.0 fps (+27 %), 7156 frames, fnv1a 3ac75f8d. Checked
by a differential test (`opstest`, 8,000 cases of each form with flags, guest hash = native hash on i386 and
x86-64), kwemu's unit tests (all eight wasm64+jit variants and native, 109 tests, including a new one for
these forms in both modes) and its end-to-end test against this machine's CPU (212 ok). After patches
14-16 the demo's `bench 1000` gives i386 922 it/s (x86-64 JIT 1,295; before patch 14 ~500).
What is left of the gap, measured on the same stats kernel with Doom: x86-64 25.6G guest instructions at
205 fps, i386 35.1G at 82 fps, so 1.37x the instructions and ~1.85x the time per instruction, with 75.6M
generic ops left (IMUL m 22M, SHRD r,r,imm 22M, DIV r 13M, ...). Compiling SHLD/SHRD r,r,imm and MUL/IMUL r/m32
into EDX:EAX as JIT ops as well (tried, opstest = native) moved the Doom timedemo by ~1 % (median 84.8 →
85.8 fps over three interleaved pairs), within the noise, so they were not kept; neither was compat MUL/DIV
through the helper path (84.6 / 84.7 vs 86.4 / 83.6). The rest is spread over every compat access (the
segment limit test, 32-bit address wrap), not one instruction.

RV64 front end in the lifter, Dec 7 12:38–12:55: `rv64.rs`'s C is `diff -r`-identical to rv2c.py's for
coremark.sym (15 files), doom.sym (117), the stripped coremark, doom and isa, and the stripped busybox
(366,253 instructions, 525 chunks), also with `RV2C_BUDGET=1`; the lifter takes 0.03 / 0.24 / 1.16 s where
the Python took 0.13 / 0.80 / 3.38 s (coremark / doom / busybox). x86-64 lifts unchanged (CoreMark
`LIFTER_LOCAL_REGS=all` and Doom, 18 files, cmp-identical). Built by `build-app.sh` (base/linux-rv64) and run
in the guest under Node, interleaved with rv2c's own module: CoreMark 100k 14,085 / 13,749 / 13,346 / 14,298
vs 13,405–14,015 it/s, crcfinal 0xd340 every run (30k: 0x5275); Doom timedemo median 1,093 vs 1,065 fps
(7 runs each, 757–1,107 vs 893–1,107 on a shared box), 7156 frames, fnv1a 3ac75f8d. The guest's
`coremark-riscv64-aot`, `doom-riscv64-aot` and the transparent-AOT riscv64 entries are now these modules
(bench 1000 it in the guest: riscv64-aot 13,699 it/s, crc ok; Chrome demo 11,236).

Both Rust front ends against Unicorn, Dec 7 14:55–15:16: `lifter --a64-one` / `--rv64-one` write a front
end's C for single instructions, `A2C_RUST=<lifter> a2c/difftest.py` runs a2c's Unicorn difftest on the
port's C and `rv2c/difftest.py ELF <lifter> N` is the same for RV64 (x1-x31, f0-f31, the next pc, memory).
AArch64: CoreMark 413 shapes / 2,407 of 2,410 runs agree, Doom 657 / 4,076 of 4,078, Alpine busybox 3,135
shapes / 4,549 runs agree, none differ (the rest fault in Unicorn, or are the ~110 rare SIMD/atomic shapes
left as traps). RV64: CoreMark, isa, Doom and busybox (846 / 770 / 1,040 / 1,370 runs) agree except one NaN
sign (`fmul.d` of inf × 0 gives the host's default NaN 0xfff8…, RISC-V's canonical one is 0x7ff8…; rv2c.py
writes the same C); not compared: fflags (not kept) and the upper half of single-precision results (Unicorn
2.1's core does not NaN-box them; the C does). One operator flipped in the C is caught.
Since Dec 8 (`tools/proofs/rv64`) a NaN result is RISC-V's canonical NaN, so that sign no longer
differs.

AArch64 front end in the lifter, Dec 7 13:10–13:35: `a64.rs`'s C is `diff -r`-identical to a2c.py's for the
guest's CoreMark, isa, Doom (stripped and doom.sym) and Alpine's busybox-static (225,774 instructions, 3,163
functions, 31 files); 0.06 / 0.36 / 1.11 s where the Python took 0.50 / 3.66 / 24.2 s (CoreMark / Doom /
busybox). For a2c.py's error paths, 26 copies of isa and CoreMark with half their code words replaced by
random ones (hundreds of "not translated" traps each): identical for all 25 that a2c.py got through (it
crashed on one in its jump-table scan, where the port goes on). x86-64 lifts unchanged (the same 18 files).
In the guest, interleaved with a2c's module: first 9.1–10.4k vs 14.5–15.7k it/s, because `build-app.sh`
compiles lifted code `-ffreestanding` and a2c's fixed-size `memcpy`s became calls (an a2c build with only
`-ffreestanding` added: 9.8–10.4k); `rt/linux-a64/a64.h` now maps them to `__builtin_memcpy`. Then CoreMark
30k 15,001 / 15,765 / 15,091 vs 14,866 / 15,682 / 15,175 it/s (0x5275), 100k 14,865 / 14,760 / 14,678 / 14,691
vs 14,646 / 13,682 / 13,364 / 15,713 (0xd340); Doom timedemo ×7 median 1,025 vs 1,013 fps (819–1,074 vs
981–1,038), 7156 frames, fnv1a 3ac75f8d; busybox (md5sum/sha256sum of `seq`, awk, sed|tr, a shell loop, sort)
prints the same as a2c's module and as the host's tools. The guest's `coremark-aarch64-aot`,
`doom-aarch64-aot` and the transparent-AOT aarch64 entries are now these modules (bench 1000 it:
aarch64-aot 15,625 it/s; `coremark-aarch64` via kwaot 15,593 it/s 0x5275; Doom 1,117 fps 3ac75f8d;
Chrome demo 13,699 it/s).

First restore during the download (patch 12), Dec 7 13:00–13:02, headless Chrome, 18 fresh launches per
variant, interleaved (harness: two batches of 9, the second in reverse order): from the end of the snapshot's
download to the shell prompt 56.9 / 58.0 ms (old path: decode + createKernel + Enter → prompt) → 33.3 /
36.9 ms (streamed: 15.6 / 16.5 ms of createKernel left, the rest is Enter → prompt); page load → prompt
396.4 / 392.7 → 384.0 / 389.5 ms (medians). So the restore after the bytes are in is ~23 ms shorter, but the
page as a whole only gains ~5–12 ms, within its run-to-run spread (339–463 ms): Chrome's fetch of the 20.6 MiB
is the long pole (130–160 ms on localhost, where curl takes 25 ms), and streaming makes it 10–20 ms slower
(the chunk copies share the main thread). Still under 30 ms it is not; warm restores in the same tab stay
23–37 ms.

The download read straight into the snapshot's buffer (patch 13, a BYOB reader on the fetch body instead of
copying each chunk the stream hands over), Dec 7 13:37–13:41, Chrome, four interleaved batches (9, 9, 10, 10
launches; order alternated): snapshot download 150 / 150 / 135 / 141 ms vs 182 / 157 / 170 / 154 (medians,
previous streaming), page load → prompt 385 / 396 / 377 / 356 vs 411 / 404 / 392 / 385 ms: lower in all four
batches, by 8–29 ms. The part after the download grows ~2–3 ms (37.7 vs 34–38: chunks go into the machine
only between reads, as the buffer belongs to the stream while a read is pending). The old non-streaming
path in the same runs: page load 418 / 407 ms. Default; `?byob=0` keeps the copying reader.

Transparent AOT (kwaot), Dec 7 11:1x–11:2x: the same command name with `kwaot.enable` 1 and 0. In the
guest under Node (harness: restore, `sh -c`), CoreMark 2,000 iterations / 30,000 iterations, and the Doom
timedemo by its plain name:

| | x86_64 | aarch64 | riscv64 |
|---|---|---|---|
| `coremark-<isa>`, kwaot on (pisco / a2c / rv2c wasm), 2k it | 11,560 it/s | 11,363 | 9,756 |
| `coremark-<isa>`, kwaot off (kwemu JIT), 2k it | 1,316 | 2,190 | 2,433 |
| `coremark-<isa>`, kwaot on, 30k it (crcfinal 0x5275 in each) | 15,228 | 16,199 | 13,692 |
| `doom-<isa> -timedemo demo1`, kwaot on (7156 frames, fnv1a 3ac75f8d in each) | 916 fps | 973 | 1,000 |
| in Chrome, the page's demo step (2k it): on / off | 13,513 / 1,133 | 15,037 / 1,857 | 12,658 / 2,042 |

The translated run through kwaot costs the same as the explicit `-aot` name (100 runs of a 1-iteration
CoreMark: 0.29 s vs 0.31–0.46 s).

Start-up, `web/timings.mjs`, 7 fresh headless Chrome launches per mode against the local server
(`cache-control: no-store`), with the five-slot initramfs, min / median / max in ms:

| mode | restore (or boot) start → shell prompt | page load → shell prompt |
|---|---|---|
| snapshot restore (default, 28.9 MiB), 01:2x | 56.6 / 60.8 / 74.2 | 293.2 / 310.4 / 370.7 |
| gzipped snapshot (6.8 MiB on the wire), 01:2x | 60.4 / 68.6 / 81.4 | 362.8 / 365.9 / 384.8 |
| cold boot (`?cold=1`), 01:2x | 193.7 / 199.7 / 212.9 | 435.5 / 464.8 / 484.3 |
| snapshot restore (29.0 MiB), 02:20, slower host | 66.7 / 76.5 / 83.3 | 342.2 / 371.6 / 405.6 |
| gzipped snapshot, 02:20, slower host | 69.4 / 70.8 / 100.5 | 376.1 / 400.4 / 468.7 |
| cold boot, 02:20, slower host | 195.7 / 221.4 / 246.0 | 460.1 / 506.7 / 536.1 |
| **snapshot restore, 02:31, slower host, after the two fixes below** | **48.3 / 48.9 / 74.5** | **307.7 / 315.7 / 459.2** |
| gzipped snapshot, 02:31, after the fixes | 55.6 / 60.6 / 61.5 | 381.7 / 388.4 / 429.4 |
| cold boot, 02:31 | 198.8 / 221.2 / 258.0 | 465.4 / 482.7 / 542.2 |
| **snapshot restore, 02:40, Doom's programs out of the snapshot (22.6 MiB)** | **40.4 / 45.4 / 63.7** | **275.3 / 323.9 / 339.9** |
| gzipped snapshot, 02:40 (4.6 MiB on the wire) | 41.8 / 45.1 / 48.8 | 332.8 / 340.6 / 414.2 |
| cold boot, 02:40 (initramfs 5.7 MiB) | 204.1 / 206.7 / 209.3 | 423.1 / 447.2 / 474.7 |
| snapshot restore, 02:48 (box busier: load average 1.6) | 50.5 / 55.9 / 69.8 | 322.4 / 346.3 / 410.5 |
| **warm restore, 02:48: 5 more restores in each of those 7 tabs (35)** | **22.5 / 30.0 / 43.8** | – |
| cold boot, 02:48 | 216.3 / 238.7 / 254.8 | 465.5 / 494.9 / 559.9 |
| snapshot restore, 03:55, six-slot build (22.9 MiB; load average 2.7) | 50.6 / 57.7 / 65.1 | 314.6 / 338.2 / 386.3 |
| **warm restore, 03:55: 5 more in each of the 7 tabs (35)** | **24.1 / 29.4 / 41.9** (min / median of the 7 per-tab medians / max) | – |
| gzipped snapshot, 03:55 (4.7 MiB on the wire) | 61.9 / 64.5 / 67.6 | 390.7 / 408.9 / 432.4 |
| cold boot, 03:55 (initramfs 6.2 MiB) | 207.2 / 223.5 / 294.4 | 460.7 / 489.9 / 586.9 |
| snapshot restore, 05:02 (23.0 MiB; load average 3.3, another host process busy) | 46.2 / 54.5 / 66.7 | 308.4 / 330.6 / 348.9 |
| **warm restore, 05:02: 5 more in each of the 7 tabs (35 runs)** | **24.1 / 28.4 / 38.9** (min / median of all 35 / max) | – |
| gzipped snapshot, 05:02 (4.8 MiB on the wire) | 54.8 / 61.4 / 69.7 | 376.7 / 436.8 / 454.8 |
| cold boot, 05:02 | 217.1 / 232.6 / 273.6 | 469.7 / 516.0 / 597.6 |

Two restore fixes (same host, median restore start → prompt 76.5 → 62.0 → 48.9 ms): unkernel patch 0007,
`decodeSnapshot(bytes, { forRestore: true })`, copies each 64 KiB chunk once, from the encoded snapshot
straight into the new machine's memory, instead of into a full-size buffer first (decode 13 → 0.6 ms); and
`snapshot.mjs` answers the shell's cursor-position query (ESC [ 6 n) like a terminal: busybox's line
editor waits up to 20 ms for that answer when the next line is entered, and the snapshot used to carry the
question unanswered into every restore. What a restore spends now (timings JSON, `createKernel stage:`):
~5 ms setup, ~25 ms instantiation (including the kernel's own data-segment init, which this non-shared-
memory kernel always runs) and the copy of 29 MiB, ~5 ms to resolve, then 12–17 ms from Enter to the
prompt in Chrome (1.6–2.6 ms in Node; not found why).

Since 02:40 Doom's five programs (6.5 MiB: three native builds, the pisco and rv2c wasm) are not in the
initramfs (12.2 → 5.7 MiB) or the snapshot (29.0 → 22.6 MiB): `mkinitrd.sh` with `DOOM_FILES=dir` leaves
links to `/wad/doom-*` and the page fetches the programs with Freedoom when Doom first starts, and mounts
them read-only at `/wad` (a MemoryFs with mode 755; ~150 ms for 34 MiB on localhost; forks get the same
mount). Restore → prompt went 48.9 → 45.4 ms median; page load → prompt did not move beyond the noise.
Since 03:44 the a2c Doom (2.9 MB) is a sixth program there too; the a2c CoreMark (0.5 MB) is in the
initramfs (6.5 MiB), so the snapshot is 22.9 MiB.

A warm restore (`?again=N`, done by `timings.mjs`) is a new machine restored from the same snapshot in a
tab that already restored one: the kernel module is compiled and V8 has compiled the kernel functions the
first restore used (V8 compiles wasm functions lazily, on first call: with `--no-wasm-lazy-compilation` the
first restore's Enter → prompt fell from ~14 to ~6 ms, but compiling everything up front costs ~70 ms more).
Each one is stopped once its prompt shows.

(media/timings-final.md is the 05:02 run; media/prev-0458/ has the 03:55 one, prev-0350/ the 02:48 one, prev-0240/, prev-0231/ and prev-0120/ earlier ones.)

Fork of the running machine with six Dooms in it: snapshot 58–69 ms, each copy resumed in a new kernel
worker in 181–221 ms (film run 03:54: 58.4 ms, 208 / 221 ms; fork run 03:57: 69.1 ms, 220 / 181 ms; on the
busier box at 04:59–05:01: film 83.7 ms, 223 / 234 ms; fork run 94.5 ms, 253 / 240 ms; film 05:13: 56.2 ms,
177 / 225 ms). With
five Dooms: snapshot 55–77 ms, resumes 196–334 ms (02:39–02:59).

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
straight-to-wasm rows 23:52, in-tab rows `?auto=bench` (JIT and AOT: 01:40, 02:16, 03:02, 03:53, 05:01 and 05:12 on the slower host,
media/bench-timings.json is 05:12) and 00:15 (`?jit=0`):

| run | it/s | vs native |
|---|---|---|
| x86_64 native | 29,969 | 100 % |
| the same source compiled straight to wasm32 (wasi-sdk 34, Node WASI) | 37,951 | 127 % (see below) |
| x86_64 pisco AOT `LIFTER_LOCAL_REGS=all`, in the tab (kwwasi) | 19,074 (02:16: 17,752; 03:02: 17,369; 03:53: 17,953; 05:01: 16,680; 05:12: 18,175) | 63.6 % |
| x86_64 pisco AOT `LIFTER_LOCAL_REGS=all`, Node (pisco's runtime, no guest) | 19,246–19,294 | 64.2–64.4 % |
| riscv64 rv2c AOT, in the tab (kwwasi) | 16,624 (02:16: 15,590; 03:02: 15,399; 03:53: 16,177; 05:01: 15,254; 05:12: 15,093) | 55.5 % |
| riscv64 rv2c AOT, Node WASI | 16,129–16,750 | ~55 % |
| aarch64 a2c AOT, in the tab (kwwasi), 03:53 / 05:01 / 05:12 (a2c a2523c8 from 05:01) | 17,482 / 19,027 / 17,855 | 58.3 / 63.5 / 59.6 % |
| aarch64 a2c AOT, Node WASI, 03:46 (rv2c interleaved: 16,116–16,745) | 17,809–18,563 | ~61 % |
| x86_64 pisco AOT, default lifter, in the tab / Node | 15,612 / 15,300 | 52 / 51 % |
| aarch64 qemu-user 10.0.13 (native host) | 7,485 (7,921 at 100k iterations) | 25.0 % |
| riscv64 qemu-user (native host) | 6,412 (6,772 at 100k) | 21.4 % |
| aarch64 in the tab, kwemu A64 + JIT | 3,992 (02:16: 3,589; 03:02: 3,820; 03:53: 3,798; 05:01: 3,700; 05:12: 3,820) | 13.3 % |
| riscv64 in the tab, kwemu RV64 + JIT | 3,433 (02:16: 3,231; 03:02: 2,983; 03:53: 2,857; 05:01: 3,077; 05:12: 3,101) | 11.5 % |
| x86_64 in the tab, kwemu x86-64 + JIT | 2,102 (02:16: 1,832; 03:02: 1,955; 03:53: 2,029; 05:01: 1,932; 05:12: 2,029) | 7.0 % |
| aarch64 / riscv64 / x86_64, interpreter only (`?jit=0`) | 988 / 961 / 482 | 3.3 / 3.2 / 1.6 % |

Per ISA, engine against engine (same CoreMark source and flags, in the tab, 01:40 / 00:15):

| ISA | interpreter | kwemu JIT | AOT to wasm | AOT vs JIT |
|---|---|---|---|---|
| x86-64 | 482 | 2,102 | 19,074 (pisco) | 9.1x |
| riscv64 | 961 | 3,433 | 16,624 (rv2c) | 4.8x |
| aarch64 | 988 | 3,992 | 19,027 (a2c, 05:01; kwemu JIT in that run 3,700) | 5.1x |

Differential: every CoreMark run above (native, qemu-user aarch64 and riscv64, kwemu x86-64 / A64 /
RV64 with and without JIT, pisco AOT, straight-to-wasm) validates its CRCs; at the same 100,000
iterations native, qemu-user (both ISAs), direct wasm, pisco AOT (every lifter mode), rv2c and a2c all report
crcfinal 0xd340.

pisco versus wasm itself: the straight-to-wasm build is not like for like with native (wasm32's 4-byte
pointers suit CoreMark's linked lists, and it is another clang), but it is the right yardstick for the
lifter. Same guest, kwwasi, Node CLI `--wasi`, interleaved runs:

| | pisco AOT | straight to wasm | ratio |
|---|---|---|---|
| CoreMark 100k, before (default lifter, 23:52) | 14,432 / 14,793 / 15,378 | 36,088 / 36,617 / 39,730 | 0.40x |
| CoreMark 100k, after (`LIFTER_LOCAL_REGS=all`, 01:43) | 19,011 / 19,183 / 19,198 | 39,904 / 40,209 / 40,486 | 0.48x |
| CoreMark 100k, after (+ cache, 02:13, slower host) | 16,863 / 17,400 / 17,443 | 37,495 / 37,879 / 38,536 | 0.45x |
| Doom timedemo, before (23:5x) | 1,127 / 1,153 | 2,093 / 2,129 | 0.54x |
| Doom timedemo, after (indirect-call cache, 02:14, slower host) | 1,153 / 1,198 | 1,946 / 1,832 | 0.62x |

The RFC's target (≤ 1.25x slower than wasm) is still not met. Where the CoreMark gap was looked for:
flags (eager inline helpers; LLVM deletes the dead ones, cmp+jcc fold into compares: not it), memory
through `GP()` (the identity for Linux apps: plain wasm loads: not it), indirect dispatch (rare in
CoreMark: not it), register spills (**it**: the store-every-iteration above, fixed by
`LIFTER_LOCAL_REGS`). What remains: x86-64's calling convention through the guest stack in memory
(pushes/pops of callee-saved registers, return addresses), the 16-register copies at each call, and
8-byte pointers in CoreMark's lists against wasm32's 4-byte ones. Doom did not gain from local registers
(Node, 3 runs each: default 1,107–1,159 fps, `=all` 1,107–1,132, `=1` 1,127–1,148): a CPU profile of the
lifted Doom timedemo has 33.5 % in doomgeneric's own `cmap_to_fb` (8-bit to 32-bit palette conversion,
done every frame even when nothing is drawn), 16.6 % asleep in `poll_oneoff`, 10 % in R_DrawColumn and
7 % in `rt_dispatch`, which the indirect-call cache removed (Node: 1,083–1,102 → 1,175–1,198 fps).

Where the remaining CoreMark gap is, function by function (Node CPU profiles, 02:51, self time per
iteration; perf/pisco-regs/profile-vs-direct-0252.txt): pisco 52.3 µs, straight-to-wasm 25.7 µs.

| function (direct wasm inlines the ones in brackets) | pisco µs/it | direct µs/it |
|---|---|---|
| core_bench_list (+ calc_func, crcu16, crcu32) | 14.8 + 3.2 + 5.0 + 0.7 = 23.6 | 13.9 |
| matrix_test | 9.7 | 5.4 |
| core_state_transition + core_bench_state | 11.2 + 6.7 = 17.9 | 4.2 + 2.0 = 6.2 |

The state machine is the largest share (11.7 of the 26.6 µs). Its `switch` became an x86-64 jump table,
`jmp [rax*8+T]`, which the lifter emits as a C `switch` on the target address: clang makes that a compare
chain over eight sparse addresses where the direct build has one `br_table`. Tried (02:53, not kept): a
first `switch` on the table index, each case checking the loaded target, so clang can use a `br_table`;
CoreMark 100k ×3 in Node went 17,816 / 17,541 / 18,285 → 17,376 / 17,400 / 17,575 it/s (no gain; the
lifter change was dropped, nothing committed). The rest is calls (the x86-64 calling convention through
the guest stack in memory, each call storing and reloading the registers it shares with its callee) and
64-bit pointer arithmetic, which would take a different code generator (registers passed as arguments,
callee-saved registers kept in locals across calls), not a small safe change.

Doom timedemo (Freedoom DEMO1, 7117 tics, no drawing; every engine ends on the same last picture, FNV-1a
3ac75f8d, 7156 frames):

| run | fps |
|---|---|
| x86_64 native | 2,568 / 2,622 |
| straight to wasm, in the guest (kwwasi) | 2,093 / 2,129 (02:14, slower host: 1,946 / 1,832) |
| x86_64 pisco AOT, in the guest (kwwasi) | 1,153 / 1,198 (02:14, slower host, with the cache; before: 1,127 / 1,153) |
| riscv64 rv2c AOT, in the guest (kwwasi) | 1,175 / 1,221 (05:10, rv2c 85ab5ea; before: 1,092 at 01:1x, 962 / 1,004 at 02:14, 1,034 / 1,055 at 04:55) |
| riscv64 rv2c AOT, Node WASI (host), 05:07 | 1,227 / 1,245 / 1,227 (same session before 85ab5ea: 1,074 / 1,074 / 1,127) |
| aarch64 a2c AOT, Node WASI (host), 04:53 (a2c a2523c8) | 1,271 / 1,277 / 1,271 (03:47, before the dispatch cache: 1,127 / 1,122) |
| **alone in the guest (Node, interleaved), 05:10** | **x86-64 pisco 1,192 / 1,245, aarch64 a2c 1,175 / 1,198, riscv64 rv2c 1,175 / 1,221** (04:55, before the rv2c change: 1,209 / 1,284, 1,209 / 1,209, 1,034 / 1,055) |
| riscv64 / aarch64 qemu-user (host) | 614–788 / 681–700 |
| aarch64 / riscv64 / x86_64 kwemu JIT, in the guest (Node) | 451 / 357 / 257 |
| **in the tab, all six at once, 05:11 (wasm copies started together; a2c and rv2c builds of 04:53 / 05:07)** | **riscv64 AOT 1,004, x86-64 AOT 981, aarch64 AOT 965, aarch64 114, riscv64 109, x86_64 94** |
| the same, 04:5x (before the rv2c change) | x86-64 AOT 977 / 992, aarch64 AOT 977 / 992, riscv64 AOT 868 / 890, aarch64 115 / 114, riscv64 109 / 108, x86_64 93 / 93; 05:00 (busier box): 883 / 909 / 798 |
| the same, 03:50 (wasm copies started 2 s apart, x86-64 first) | x86-64 AOT 1,042, aarch64 AOT 871, riscv64 AOT 836, aarch64 114, riscv64 109, x86_64 93 |
| in the tab, all five at once (the emulated three share one guest CPU), 02:17 slower host | x86-64 AOT 940, riscv64 AOT 776, aarch64 110, riscv64 106, x86_64 91 |
| the same, 01:2x (before the cache) | x86-64 AOT 926, riscv64 AOT 890, aarch64 117, riscv64 111, x86_64 96 |
| in the tab, attract mode, all six at once | ~40–79 fps each (paced by the game, not the CPU) |

rv2c's riscv64 Doom, inside the guest in a tab's worker, runs about 1.4x as fast as qemu-user's riscv64
(native TCG) on the host (1,092 vs 788 at best).

The race used to depend on start order: `doom3` started the wasm copies 2 s apart, so the first one ran
its timedemo nearly alone and the last one beside the emulated copies (04:2x: 919 / 805 / 729 fps for
x86-64 / A64 / RV64 started in that order, 916 / 862 / 899 with the order reversed). Since 87b7f07 the three
start together with one 3 s head start. What was left of the A64 gap was a2c's own dispatch (above); rv2c's
was a leftover compiler flag (`-mllvm -join-liveintervals=false`, from when each translator emitted one huge
function): without it rv2c's Doom went 1,074–1,127 → 1,227–1,245 fps in Node (CoreMark unchanged). Now the
three AOT Dooms are within ~4 % of each other in the race.

## Compared with the ClairLabs video

What the reference video (45 s, posted 2026-12-06) shows: "Silica arch/wasm Linux v7.3.7" in a browser tab
(xterm.js), "wusr.wasm · rv64 + a64 + x64 Sv48", a status bar with "Boot: 28.7 ms" and "Tier 1 JIT
(hot=32)", a riscv64 init, `file` naming x86-64, AArch64 and RISC-V ELFs, and each one printing `uname` and
a sum over 1..200000: riscv64 1.0 ms, aarch64 27.1 ms, x86_64 615.7 ms.

| | ClairLabs video | this demo |
|---|---|---|
| start | "Boot: 28.7 ms" (what it spans is not shown) | snapshot restore → shell prompt 40–64 ms (median 45.4; 50–70 on a busier box; 03:55 with the 22.9 MiB six-slot snapshot, load average 2.7: median 57.7; 05:02, load 3.3: 54.5), a further restore in the same tab 22.5–43.8 ms (median 30.0, 35 runs; 03:55: 24.1–41.9, median 29.4; 05:02: 24.1–38.9, median 28.4), page load → prompt 275–340 ms, cold boot → prompt 204–255 ms (all measured) |
| ISAs in one kernel | riscv64, aarch64, x86_64 | x86_64, aarch64, riscv64, each with interpreter + JIT, and each also translated ahead of time to wasm by pisco's lifter (its x86, RV64 and AArch64 front ends); plus static i386 programs (x86 front end in 32-bit mode, JIT) |
| sum(1..200000) loop | riscv64 1.0 ms, aarch64 27.1 ms, x86_64 615.7 ms (their program and compiler flags are not shown) | `isa sum` (guest/isa.c: a plain loop, -O2, kept from being folded), Chrome, 02:43: riscv64 1.01 ms, aarch64 10.7 ms, x86_64 9.5 ms on the first run (JIT compile included); 0.12 / 0.11 / 0.31 ms on the second (JIT cache). Node, interpreter only (jit: false): 1.7 / 2.2 / 5.7–6.3 ms. Native x86_64 on this host: 0.05 ms |
| speed across ISAs | x86_64 ~600x slower than riscv64 on a small loop | CoreMark JIT 1.8–4.0k it/s on all three; AOT 15.6–19k it/s on all three (52–64 % of native) |
| programs | small test programs | busybox, file, CoreMark, Doom on six engines at once (three ISAs × JIT and AOT), cross-ISA pipes and files; the race of the six timedemos, 05:11: AOT riscv64 1,004, x86-64 981, aarch64 965 fps, JIT 114 / 109 / 94 |
| more | – | the kernel picks AOT or JIT at `execve` (kwaot: `coremark-aarch64` runs pisco's wasm when cached, kwemu otherwise); fork of the running machine into two more kernels (snapshot 55–77 ms) with all six Dooms going on; differential checks (CRCs, Doom's last-picture hash) against native and qemu-user, and a2c and both Rust front ends checked instruction by instruction against Unicorn |

Where the video is ahead: its boot number is lower than our first restore (our warm restore, median 30.0
ms and best 22.5, is in the same range as its 28.7) and much lower than our cold boot
(a restore here spends ~25 ms instantiating the kernel and copying its 22.9 MiB, then ~10 ms from Enter to
the prompt in Chrome), and it is one wasm kernel image with its CPUs inside, while here the AOT
programs run as separate wasm modules beside the guest (the guest kernel now picks them at `execve`, but
they still execute in host workers, their system calls proxied by kwwasi in the guest).

## Licences

pisco code here, rv2c and a2c included: GPL-2.0-or-later. unkernel patches: the kernel patch is GPL-2.0-only (Linux); kwemu
changes and the riscv64 JIT GPL-2.0-or-later (the restored riscv64 code is unkernel's own,
GPL-2.0-or-later); the WASI shim (js/) follows unkernel's js licence (MIT). Guest software,
all open source and built from source or taken from Alpine packages: busybox (GPL-2.0, Alpine
busybox-static 1.37.0-r35 for aarch64 from unkernel's base, and for x86_64 and riscv64 from Alpine's
apks), CoreMark (Apache-2.0 with EEMBC's trademark terms: these runs are
labelled "not reportable"), file 5.46 (BSD-2-Clause), musl (MIT, linked by zig cc), doomgeneric
(GPL-2.0, github.com/ozkl/doomgeneric e257a09, Chocolate Doom based; the kwfb backend and w_file_kw.c here
are GPL-2.0-or-later), Freedoom 0.13.0 phase 1 (BSD-3-Clause; COPYING.txt ships in the guest at
/usr/share/doc/doomgeneric/). No id Software data. The page bundles
the unkernel SDK (MIT) and xterm.js (MIT). qemu-user (GPL-2.0, Debian) is only run on the host for the
reference rows, never shipped. The lifter's AArch64 front end links Capstone 5.0.6 (BSD-3-Clause) through
the `capstone-sys` crate (MIT), in the lifter only (a build tool; nothing of it is in the wasm modules);
a2c.py decodes with Capstone's Python binding (BSD-3-Clause, a build-time module, not shipped); a2c/difftest.py and rv2c/difftest.py use Unicorn (GPL-2.0, in a local venv, not shipped).
