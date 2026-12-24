---
date: 2026-11-29
sources:
  ours: this branch (conductor/linux-gui): docs/research/linux-gui.md, docs/research/tabc-pisco.md (at commit 7f4474159e06; folded since)
  unkernel: https://github.com/pithings/unkernel at df6d726 (248 commits, 25 open issues, 21 open PRs read)
  unkernel-x64: https://github.com/JeremySu0818/unkernel branch x64-main at a95bde5 (issue 92 upstream)
status: research and a decision; first measurements on the fork in section 8; the upstream base in section 11
---

# x86-64 in the tab: an emulator underneath, the lifter as an optional cache on top

The GTK runs of the desktop in a tab ([folded](../folded.md#linux-gui), [folded](../folded.md#linux-gui-first-tier-fast)) raised four questions. Why is the lifted path rough (a big program's
first run takes minutes to hours, and each new program needed lifter or runtime work, while arm64 on kwemu just
worked)? Was the lifted kernel (microvm-x64) the answer? What is special about aarch64? How would a random AppImage
run? This page answers them and records the direction taken. The lifted kernel and tabc with PISCO were removed on
2026-12-21 ([folded](../folded.md#microvm-removed)); paths of theirs named here are paths at commit `7f4474159e06`.

## Short answer

- **One cause.** PISCO is an ahead-of-time compiler doing a CPU's job. A CPU runs whatever bytes it meets; a
  compiler must find and translate everything first. The slow first run, the crashes on code the lifter missed and
  the fixes per program all come from that.
- **aarch64 is not special and is not run natively.** kwemu is an aarch64 emulator (an interpreter and a JIT) in a
  kernel that speaks arm64's system-call ABI. x86-64 can run the same way: kwemu's core is ISA-neutral, unkernel's
  maintainers have scoped an x86-64 front end, and a fork has built one.
- **microvm-x64 was not the answer.** Lifting a kernel does not make a CPU: programs on it are still x86-64 bytes
  that need an executor, and there the executor is a lookup of lifted functions.
- **Direction.** An x86-64 front end in kwemu and a kernel with the x86-64 ABI underneath (the fork, pinned);
  unkernel's own SDK and page around it, not tabc; our lifter kept only where it measurably pays, as optimized
  modules for hot functions that are never required to run; a hosted cache of such modules for free packages.
- **AppImages.** aarch64 ones run today. x86-64 ones run today through box64 on a glibc guest, slowly at start;
  on the x86-64 front end they are ordinary programs.

## 1. Why the lifted path is rough

Measured on this branch (4 cores, 8 GB):

- **A lift takes minutes to hours.** busybox 55 s; libcrypto 7.5 min; harfbuzz 6.5 min; libglycin 15 min; libgtk-3
  37 min; libstdc++ is 121 MB of C.
- **The fallback is double emulation.** On qemu-user under kwemu, `update-mime-database` took 10 min and
  gtk3-widget-factory used 3 min 46 s of CPU without showing a window.
- **Code the lifter did not find** is SIGILL, or a whole lift again (15 min) and a shallow lift (1 to 30 s) while
  the task sleeps: gtk3-demo's first start took between 27 s and 4 min.
- **Size.** A module is up to 30 times the x86-64 code (libglycin: 2 MB, a 77 MB module); Chrome's tab died four
  times (V8 out of memory).
- **Work per program.** GTK 3 needed about twelve fixes across lifter, runtime, page and supervisor.
- **Once lifted** it is faster than arm64 on kwemu on loops (FNV 1.8 times, memory 2.6, float 4.8) and level or
  slower on call-heavy code and on GTK's start (5 to 7 s against 4 to 5).

Three independent causes:

| Cause | In PISCO | On kwemu |
| --- | --- | --- |
| A compiler in the run path | x86 to C to clang -O2: about 2 KB of code per second | a block decoded when first run |
| Translation complete before running | static discovery misses indirect targets | only what executes is translated |
| A foreign system-call ABI | `translate()` converts to arm64's by hand | programs call the kernel's own ABI |

The third has a long tail. Reading `translate()` found gaps no program had met yet: `time()` answers ENOSYS;
`getdents`, `fanotify`, `setns` and `process_vm_readv` are missing; `openat2`'s flags are not converted; a signal
handler gets arm64's `ucontext`; there is no vDSO, `AT_HWCAP` or `AT_PLATFORM`; glibc's IFUNC symbols are not
entries; and a program that generates code at run time (V8, Java, LuaJIT) gets SIGILL.

## 2. What is and is not special about aarch64

"arm64 runs without translation" meant: no ahead-of-time translation and no system-call translation. Its
instructions are still emulated.

- **kwemu** is an aarch64 CPU written in Zig, linked into the kernel. A block is decoded once into compact ops,
  run by an interpreter (250 to 300 million guest instructions a second), and compiled to a wasm module once it has
  run 2^17 instructions (1.6 to 2.3 times faster on real work). Stores into code pages are tracked, so programs that
  generate code work.
- **Why aarch64** (unkernel's README): "aarch64 is a first-class port of every distribution, so their full, current
  package archives are available." It is also the easier ISA: fixed 4-byte instructions, flags only when asked, an
  instruction that announces new code. The front end is about 18,000 lines.
- **The core is ISA-neutral.** unkernel began with a riscv64 guest and switched on 2026-11-19; the block cache, JIT
  core, MMU and code tracking sit behind hooks each ISA fills.
- **What x86-64 adds** (unkernel's `.agents/x64.md`): instructions of variable length that straddle pages, flags
  written by almost every instruction, no announcement of new code (stores must be tracked), x87, and TSO ordering
  on SMP when the host is an ARM machine.

Where each design sits (unkernel's own table, with ours added):

| System | Kernel | User code | Per program | Syscall ABI |
| --- | --- | --- | --- | --- |
| Whole-machine emulators (v86, QEMU) | emulated | emulated | nothing | native |
| microvm-x64 (ours) | x86-64 Linux, lifted | lifted | a lift | native x86-64 |
| tabc with PISCO (ours) | native wasm | lifted; qemu-user meanwhile | a lift | translated by hand |
| unkernel, aarch64 | native wasm | emulated by kwemu | nothing | native arm64 |
| unkernel with box64 | native wasm | x86 to arm64 (box64), then kwemu | nothing | box64's layer |
| **Target** | native wasm | emulated by an x86-64 front end | nothing | native x86-64 |

## 3. Why microvm-x64 was not the answer

Lifting translates one binary before it runs. A lifted kernel is the kernel's own logic as wasm, not something
that executes other code: when it returns to user mode, the bytes there still need an executor. On microvm-x64
that is a lookup of lifted functions, which is why its milestones K10 to K13 ([folded](../folded.md#linux-on-the-machine)) read "a program no build
lifted is lifted when it first runs".

"Lift the base and everything on top runs" is true of an emulator. unkernel's split is the right one: the
kernel's source exists, so it is compiled to wasm; user programs arrive at run time, so they are emulated.
microvm-x64 has both halves the hard way. It keeps two uses: an unmodified x86-64 kernel with its exact ABI, and
the machine mode that gave PISCO its run loop.

## 4. What upstream and the fork have (read on 2026-11-29)

- **box64, upstream since 2026-11-25** (`.agents/x64.md`): x86 binaries start through binfmt_misc in the Debian
  image. Their measurements, as multiples of native aarch64 in the same guest: CoreMark 2.3 (qemu-user 5.8);
  `python3 -c pass` 6.7 (60); `node -e 0` 25 (58); dash spawning 40 `true` 40 (475). It needs glibc (Alpine stays
  on qemu-user), some wrapped libraries miss symbols, and TLSDESC is not supported.
- **A native front end, designed upstream and "Not built"**: a second kwemu front end and an x86-64 user ABI per
  task in `arch/wasm`.
- **The fork** (issue 92, opened today; a prebuilt kernel in its release `v0.2.0-261127-3b71fa5-x64.2`): x86-64-v3
  and i386 on the shared core, an x86-to-wasm JIT, the x86-64 and IA32 Linux ABIs in the kernel as a separate
  build (one kernel runs x86 user space only), SMP. Its author's numbers on the Node SDK: cold boot to bash 368 ms,
  `pacman -Q` 229 ms, 4 MiB of SHA-256 85 ms. Nothing of it has been run here yet. A first read found a broad
  interpreter and ABI, a prototype JIT (arithmetic on memory operands, floating-point SSE, x87 and string
  operations go to the interpreter), coarse invalidation on SMP, and few end-to-end tests. It is unreviewed and
  has no SPDX headers: pinned as third-party, never copied in.
- **The platform**: upstream now has GL (virgl on WebGL2), Vulkan on WebGPU, sound, snapshots and resume, SMP, a
  Wayland desktop and a data disk. The build this branch pins uses none of them.
- **For AppImages**: FUSE is in the kernel but listing a directory fails (issue 93); squashfs is off; upstream's
  page runs an aarch64 AppImage by extracting it once.

## 5. The direction

**Underneath: the fork's x86-64 front end and kernel, pinned.** Any program starts at once, generated code
included, and the translation layer is gone: the kernel loads x86-64 ELF files and answers x86-64 system calls. If
upstream lands its own front end (a per-task ABI), we move to it; if the fork does not hold up, the same design is
written on the ISA-neutral core.

**Around it: unkernel's SDK and page, not tabc.** tabc was the vehicle for the comparison of
tabc-pisco ([folded](../folded.md#tabc-pisco)); its supervisor, OCI layers over 9p and RAM-backed root are not needed with
unkernel's images, data disk and desktop.

**On top, where measured: the lifter as an accelerator.**

- It lifts only functions a profile shows hot (unkernel samples guest PCs; the JIT knows hot blocks): the entries
  were executed, so discovery cannot be wrong.
- Lifted code is entered at a function's start and leaves anywhere with exact state (a system call, an unknown
  target, an instruction it lacks, a fault): the emulator goes on. It never resumes mid-function, so the resume
  tables that inflate modules go.
- Modules are small, position-independent and keyed by the ELF file's hash.
- The seam is one hook where the front end decodes a block: a block at a registered function is one op that calls
  it. Our `Cpu` becomes a view of kwemu's registers, and lifted memory accesses check kwemu's TLB, so code tracking
  and TLB shootdowns hold.
- Its case is made on compute (1.8 to 4.8 times kwemu's JIT on loops) and not on a desktop's start, where lifted
  GTK was no faster than arm64. So it is gated on a profile, and widening the front end's JIT competes with it.

**A hosted cache for free packages.** A lifted module is a derived form of the program and inlines our GPL
`rt/cpu.h`: the cache is per user by default, and shared only for packages whose licences allow it, after a
licence review.

Each blocker and what removes it:

| Blocker | Removed by |
| --- | --- |
| The first run waits for a lift | the emulator runs it at once |
| The fallback is double emulation | the native front end |
| A missed function is SIGILL or a lift again | unknown code is emulated |
| Each program finds system-call bugs | the kernel speaks x86-64's ABI; `translate()` is deleted |
| Instruction bugs found by apps | lockstep and differential tests, our fixtures, FEX's 2,291 tests |
| Code generated at run time cannot run | the emulator tracks code pages |
| 30 times the size, V8 out of memory | only hot functions lifted, in small modules |
| One CPU, 2 GiB, no GPU, a root in RAM | SMP, the memory64 kernel, virgl and Vulkan, the data disk |

## 6. A random AppImage

A type-2 AppImage is an ELF runtime (x86-64, rarely aarch64) with a squashfs image appended; the runtime mounts it
with FUSE and runs `AppRun`. It carries its own GTK or Qt and expects the host's glibc, libstdc++, GL, X11,
fontconfig, freetype, zlib and ALSA: it needs a glibc guest (Debian) with a small desktop base.

- **The runner**: the image is extracted once onto the data disk, at a path named by the AppImage's sha256 (stable,
  so cached modules stay valid), and `AppRun` is started with `APPDIR`, `APPIMAGE`, `ARGV0` and `OWD`; the
  AppImage's own runtime is never run. With a host process beside the page, the host extracts and exports it
  read-only instead.
- **aarch64**: runs on kwemu today.
- **x86-64 today**: box64 on a Debian arm64 guest (2 times native on compute, 7 to 40 at start and on spawning).
- **x86-64 on the front end**: an ordinary program.

By kind:

| Kind | Handling |
| --- | --- |
| C and C++ programs (GTK, Qt, SDL) | `AppRun`; software rendering first, GL with the GPU path |
| An optional JIT inside (PCRE2, LuaJIT, QML) | left on: the emulator runs generated code |
| Electron, Chromium | GPU, SMP, more than 2 GiB; its sandbox or `--no-sandbox`; slow; the stretch goal |
| Java, .NET | the emulator only; they need exact signal contexts, which the x86-64 ABI gives |

## 7. Plan

- **Phase 0, measure (days).** The fork's kernel on unkernel's SDK with Debian and Alpine amd64: our instruction
  fixtures, `tools/x64/bench.c`, the X and GTK desktop of linux-gui.md, process spawning, system-call tests;
  the same binaries run natively as the oracle; box64 on Debian arm64 as baseline; three AppImages; a PC-sample
  profile. Go on only if it passes the fixtures, draws gtk3-demo within 10 s on a fresh page, stays within 2 times
  arm64 on kwemu on the benchmark and beats box64 by 3 on spawning.
- **Phase 1, the x86-64 base.** A pinned build, the corpus as a `tests/run.sh` step, what it finds reported and
  fixed in the front end. Done when the corpus is green three runs in a row with no fix per program on our side.
- **Phase 2, the AppImage runner.**
- **Phase 3, the platform.** GPU, data disk, snapshots (one per app: a second launch is a resume), SMP (off for
  x86-64 guests on ARM hosts until TSO is handled).
- **Phase 4, the lifter as accelerator**, only if at least 30 % of samples fall in at most 200 functions that run
  at least 1.5 times faster lifted; stopped if desktop measures gain less than 1.3 times.
- **Phase 5, the cache**, per user, then hosted for free packages after the licence review.

What stops: extending `translate()`, whole lifts again on a miss, the qemu-user tier, tabc, and Xorg on the
framebuffer where upstream's desktop is ahead. `tools/tabc-pisco` was kept as the reference for lifted speed until 2026-12-21; its
numbers are [folded](../folded.md#tabc-pisco).

## 8. First measurements on the fork (2026-11-29)

`tools/x64/setup.sh` fetches the fork's x86-64 kernel (its release `v0.2.0-261127-3b71fa5-x64.2`, checked by
sha256) and unkernel's SDK from npm at the same base commit, and builds our test programs static with musl;
`tools/x64/run.mjs` runs one command in a guest; `tests/run.sh x64` (not a default step) runs every program and
compares it with the same program run on this machine, natively. Node 24, one CPU, 2 GiB, the kernel's own base
system (busybox).

**What works.** The kernel boots on upstream's SDK unchanged (`uname -m`: x86_64, about 100 to 190 ms) and runs
x86-64 ELF files with no loader, lift or translation layer of ours. `fixtures/linux-hello` and `fixtures/linux-proc`
(fork, pipes, exec, signals, a longjmp across a fork) print what they print natively; so do four of the five parts
of `tools/x64/bench.c`, and 118 of the 120 AVX checks of `fixtures/avx`.

**Two bugs, each reduced to a small program in `tools/x64/repro`:**

- **Scalar SSE and AVX arithmetic with a memory operand reads 16 bytes**, not the 4 or 8 of its operand. When the
  operand is the last bytes of a mapping (a buffer from `malloc` that ends on a page boundary) the program gets
  SIGSEGV. `ssemem.c`: `addss`, `subss`, `mulss`, `divss`, `minss`, `maxss`, `sqrtss`, `addsd`, `mulsd`, `divsd`,
  `sqrtsd`, `cvtss2sd`, `cvtsd2ss`, `vaddss` and `vfmadd231ss` fault; loads (`movss`, `movsd`, `movd`, `movq`),
  compares, conversions to integers, `pinsrd` and `vbroadcastss` read correctly. It is what killed `bench.c`'s
  float part (`float.c`: the sum after the transform, at the buffer's last vector), with the JIT on and off.
- **`vdpps` and `vtestps` are missing** (SIGILL) although the CPU it describes has AVX2: a program built for it
  takes those paths. `tools/x64/avx-each.sh` runs `fixtures/avx`'s checks one at a time to find them.

(The first run read "SIGILL at `vinsertf128`" and "a crash in the 64 MB loop": the output before each crash was
still in the program's buffer. One check per line, flushed, puts the faults where they are.)

**Speed** against upstream's aarch64 kernel from the same SDK, and native:

| Work | The fork, x86-64 | Upstream, aarch64 | Native |
| --- | --- | --- | --- |
| `bench.c` fib(32) | 96 to 130 ms | 53 ms (its arm64 build) | 8 ms |
| `bench.c` FNV over 64 MB | 966 ms | 423 ms | 140 ms |
| `bench.c` heapsort of 2M | 1572 ms | 1146 ms | 407 ms |
| `bench.c` 20M random loads | 2186 ms | 838 ms | 178 ms |
| `md5sum` of 4 MiB (busybox) | 355 ms | 127 ms | |
| `sha1sum`, `sha256sum` of 4 MiB | 2109 ms, 4070 ms | 230 ms, 205 ms | |
| `head -c 4M /dev/zero` into a file | about 2200 ms | under 100 ms | |
| 40 `true` from a shell loop, above an empty command | about 110 ms | about 50 ms | |

(The aarch64 numbers for `bench.c` are those of tabc-pisco ([folded](../folded.md#tabc-pisco)); lifted there, fib is 72 ms and
FNV 236 ms.) Plain integer code runs at 1.4 to 2.8 times aarch64's time. The fork advertises SHA-NI, busybox uses it,
and it runs at about 1 MB/s; `head`'s copy loop is about 20 times slower. The issue's 85 ms for 4 MiB of SHA-256 was
not what this run saw.

For the conditions of Phase 0: it does not pass the fixtures, and it is not within 2 times of aarch64 everywhere.
A report of both bugs for unkernel's issue 92 was drafted and never posted; the fork's head fixed the bugs (section 9).
Record: [folded](../folded.md#x64-fork-report).

## 9. Our fork: floating point (2026-11-29)

The fork's head (`e284152`, a day after the release above) fixes both bugs; with it every program of
`tests/run.sh x64` prints what it prints natively. What is left is speed, and the largest gap was floating point.
Scalar SSE arithmetic (`addss`, `mulsd` and the rest) left the decoded tier for the reference executor, one
instruction at a time, with IEEE arithmetic done in software; the JIT could not compile it. `bench.c`'s float
part took 55.6 s, where aarch64 on kwemu takes 626 ms.

**Our fork** is that commit with the patches in `tools/x64/patches`; we keep them here because we cannot host a
fork on GitHub yet. `tools/x64/build-kernel.sh` applies them and builds the kernel with the fork's own
`kernel/build.sh`; the build is reproducible (two builds, the same sha256). `KERNEL=<the bundle> tests/run.sh x64`
tests it. The first patch:

- `movss` and `movsd` (loads, stores, moves between registers) become ops of the decoded tier, and so do `addss`,
  `subss`, `mulss`, `divss` and their `sd` forms (register operands, VEX encodings too; memory operands, legacy
  encodings).
- The JIT computes them with wasm's own float arithmetic whenever that gives the x86 result. That needs:
  - MXCSR at its default (round to nearest, every exception masked, no DAZ or FTZ), with the inexact flag already
    set, so there is no flag to raise;
  - no denormal input;
  - a normal result, or an exact zero.

  Otherwise the JIT hands the instruction back to the interpreter, which runs the software version. These are the
  guards kwemu's aarch64 JIT uses. With an exception unmasked, the interpreter sends the instruction to the
  reference executor, which raises `#XM` exactly.
- `tools/x64/repro/fpscalar.c` checks the results and MXCSR flags against the CPU. It runs every pair of 16 edge
  values (zeros, denormals, infinities, quiet and signalling NaNs, the largest and smallest normals) through every
  form, under seven MXCSR settings. It is in the fork's own suite too (`zig build test -Dkwemu-arch=x64`), which
  passes with it in all seven of its modes (native, wasm, the JIT with and without SIMD, lockstep against the
  reference) and with its 42 unit tests.

| Work | The fork's head | With the patch | Upstream, aarch64 | Native |
| --- | --- | --- | --- | --- |
| `bench.c` float, 4x4 transform of 8x1M | 55.6 s | 1.8 s | 626 ms | 37 ms |
| `float.c`, 65,536 vectors, 8 passes | 4.06 s | 0.66 s | | 4 ms |

The integer parts did not change (heapsort, random loads: within the run-to-run spread on this machine, which
was 30 % this evening). Still slow, and next for the fork: SHA-NI (`sha256sum` of 4 MiB in 5.3 s), the copy loop
of `head` (3 s for 4 MiB), packed float (`addps`, `mulpd`), compares and conversions (`ucomisd`, `cvtsi2sd`,
`cvttsd2si`). Then the desktop on an amd64 image (the fork builds Debian for arm64 only).

## 10. The desktop on amd64, box64, and go or no-go (2026-11-30)

**An amd64 desktop in the tab.** Our fork's patches now include a Debian amd64 image: the fork's own Debian recipe
with amd64 inputs (debuerreotype's 20261123 build, Debian 13.8, its package lists and Contents at that snapshot,
wland's relay and xwayland-satellite for x86_64), and box64's binfmt registered on aarch64 only. Its build boots
the image on our x86-64 kernel to run apt in it, which installs 73 packages; with `KW_DEBIAN_EXTRA` it also takes
X.Org on the framebuffer, xterm, twm and GTK 3's demos (202 more, 411 MB). The fork's own page, with
`KW_KERNEL` and `KW_DISTROS` pointing at them, boots it in Chrome. There, `Xorg :0` draws on the page's display,
and twm, xterm and gtk3-demo run on it, all Debian's amd64 builds, nothing lifted or translated:

![gtk3-demo, xterm and twm on X.Org, on Debian amd64 on our fork's x86-64 kernel, in the fork's page in Chrome](../img/x64-fork-desktop-gtk3.png)

A click selects a demo (the list answers, the page's pointer goes through evdev):
[x64-fork-desktop-gtk3-click.png](../img/x64-fork-desktop-gtk3-click.png). Under Xvfb in Node the same demo:
[x64-fork-xvfb-gtk3.png](../img/x64-fork-xvfb-gtk3.png).

**Where its time went, and three more patches.** gtk3-demo took 21.6 s to its window, against 4.1 s for upstream's
arm64 Debian on kwemu (Xvfb, Node, one CPU, the same script). Counting what the reference executor ran (a stats
kernel; our patch counts `generic` instructions by encoding) found 1.1 billion of 33.6 billion instructions there
in an apt-and-GTK session, each about 700 ns against about 15 ns for an op of the decoded tier:

- rotates by a constant (364 million), comparisons and arithmetic with a memory operand (`cmp [mem], reg`,
  `add reg, [mem]`: 152 million), byte comparisons and tests (`cmp byte [mem], imm8`, `test al, al`: 250 million),
  `mov r8, [mem]`, `mov [mem], imm32`, `cmovcc reg, [mem]`. Patch 2 makes them ops of the decoded tier and the JIT.
  The byte forms use two new lazy flag kinds whose operands are kept shifted left by 24, so the 32-bit rules give
  their flags and conditions; only PF and AF read the top byte.
- `tools/x64/repro/intmem.c` checks every new form against the CPU on edge values: results, the six flags, and
  all 16 conditions read after them. It found one thing the fork had wrong: a rotate by more than 1 leaves OF as
  it was on Intel CPUs, where the reference executor cleared it. It is in the fork's suite, which passes in all
  seven of its modes.

| gtk3-demo, Xvfb, one CPU | Our fork, patch 1 | Patches 1 to 4 | Upstream arm64 on kwemu |
| --- | --- | --- | --- |
| First start to its window | 21.6 s | 14.8 s | 4.1 s |
| Second start | 15.9 s | 11.3 s | 3.1 s |
| gtk3-widget-factory | 65 s | 40 s | 13 s |
| xterm | | 2.1 s | |
| apt-get install of X and GTK 3 (202 packages) | 436 s | 296 s | 97 s |

(Patch 1's column and arm64 install the packages in the session; patches 1 to 4 run on the image built with them.
Runs on this machine vary by up to 30 %. Patch 3 is the image, patch 4 the build settings it needs.)

**Tried and left out.** A cache of the decoded instructions of `generic` ops (by their bytes, in the CPU's state)
and a four times larger op arena for x86-64 (GTK's start reset the 448K-op nursery 484 times and decoded 10.9
million blocks; 98 and 8.6 million with it) gained 8 % between them. Both made the kernel exit in about one run of
`avx-each` in seven (2 to 6 in 20 runs, against none in 60 without). Even the cache's field left unused in the
CPU's state, with every instruction decoded as before, did it, so the cause is something sensitive to that state's
size that we have not found; both wait until it is.

**What is left: the interpreter.** A CPU profile of the page's work in Node (`node --cpu-prof`, the kernel's wasm
function names) over the GTK starts: about half in the decoded tier's interpreter (`kw_run`), a quarter to a third in
the reference executor for the `generic` ops that remain (about 40 million, each decoded again every time: `add [mem],
imm8`, `bzhi`, `and r8, [mem]`, `mul`, `bsf`, 8- and 16-bit shifts, `movbe`, `sete [mem]`), 2 to 8 % in compiled code, 2
to 3 % revalidating blocks. A start is mostly code that runs once, which stays in the interpreter: compiling earlier (a
threshold of 8K instructions instead of 128K) made it slower (19 s). The interpreter runs about 80 million instructions
a second on this work; kwemu's for aarch64 is documented at 250 to 300 million.

**The box64 baseline.** Upstream's arm64 Debian on its aarch64 kernel runs an x86-64 binary through box64 (0.3.4,
installed by `kw-binfmt` on first use, about 100 s):

| | Our fork (x86-64 kernel) | box64 on arm64 Debian | Native |
| --- | --- | --- | --- |
| `fixtures/linux-hello` | as natively | segfault after its first line | |
| `fixtures/linux-proc` (fork, exec, signals) | as natively | as natively | |
| `fpscalar.c` (float edge cases and MXCSR) | as natively | differs | |
| fib(32) | 105 ms | 224 ms | 8 ms |
| FNV over 64 MB | 1,129 ms | 771 ms | 140 ms |
| heapsort of 2M | 2,167 ms | 2,199 ms | 407 ms |
| 4x4 float transform | 1,804 ms | 1,568 ms | 37 ms |
| 20M random loads | 2,649 ms | 4,054 ms | 178 ms |
| 40 starts of a static program | 1.26 s | 13.3 s (and they crash) | |

**Go or no-go.** Against section 7's conditions for Phase 0:

| Condition | Result |
| --- | --- |
| Passes the fixtures | yes: `tests/run.sh x64` (12 programs) and the fork's suite |
| gtk3-demo within 10 s on a fresh page | not yet: 14.8 s, 11.3 s on a second start |
| Within 2 times aarch64 on the benchmark | not everywhere: 2 to 3.2 times (random loads, float) |
| Spawning 3 times faster than box64 | yes: about 10 times |

**Go**, on our fork as the base. It runs Debian's amd64 packages unchanged, apt and dpkg included, and draws the
desktop in the page; there is no translation layer, and box64, the alternative, is wrong or crashes on our test
programs and is 10 times slower to start programs. The gap is speed on code that runs once, and it is ours to
close in the emulator: the interpreter first (flags computed only when read, as the JIT already does; fewer
checks per memory access; a cheaper block dispatch), then the remaining `generic` ops. The lifter-as-accelerator
of section 5 does not address it: start-up is code that runs once.

## 11. Upstream's own x86-64, a launcher folder, and the interpreter again (2026-12-05)

**The base moved.** unkernel's branch `x86-exp` (pull request 100 there) takes the fork's front end into upstream's tree
in another shape: x86-64 programs are tasks of the same kernel as arm64 ones. `exec` picks the CPU from the ELF header,
an x86-64 task gets the x86-64 system-call table, signal frames and vDSO, and both kinds share one block cache and one
JIT. It carries the fork author's later speed work and chained JIT modules. That is section 5's direction without a
second kernel or a second image: Debian's arm64 image stays, and amd64 packages come from Debian's multiarch (`apt-get
install galculator:amd64`), with the image's box64 entry in binfmt_misc switched off so that `exec` reaches the kernel's
loader. The branch merges without conflicts into `poc2` of Yhozen/unkernel (the page with machines kept in the cloud,
forks and a Plasma-like desktop); that merge, branch `demo/poc2-x86` there, is the base now. Section 9's fork (commit
`e284152` and `tools/x64/patches`) is not developed further; `tools/x64` and `tests/run.sh x64` still build and test it,
and move to the new base when its branch is merged.

**A launcher folder.** The page's launcher has an "x86-64" folder: Galculator and GTK 3's demo from Debian's amd64
builds, and Sublime Text from its vendor's x64 archive (build 4200, fetched and checked against a SHA-256, run as it
is). A helper script installs the amd64 packages on first use and starts the program; its window is a window of the
page's desktop. In headless Chrome here (2 guest CPUs, software GL) the calculator's window comes 10.8 s after the click
(12.3 s before the changes below) and Sublime Text's after 18 to 19 s; typing into it works.

**Where a start goes now.** One start of the calculator is 344 million x86 instructions: 43 % in compiled code, 57 % in
the decoded tier's interpreter. Per instruction the interpreter is near aarch64's (in Node: 2.4 ns for a nop, 4.3 ns for
a register move; aarch64's move 2.6 ns). The loss is per block. An x86 block is decoded 14 instructions long on average
and left after 3.6 (a taken conditional branch is a side exit), so a start enters blocks 55 million times, and each
entry cost 28 ns in a loop and about 85 ns on a real start, where the block's entry and its ops are not in the host's
cache. A profile of `gtk3-demo --autoquit` (8 s of x86 user time in Node): the interpreter 3.3 s, the run loop between
blocks 1.35 s, compiled code 1.2 s, block decodes 1.1 s (2 million of them: the op nursery resets 114 times), `generic`
ops 1.0 s (7 million).

**What changed** (two commits on the base, checked by its suite: x86-64 and i386 test programs against this machine's
CPU in six modes. 168 comparisons pass; the 9 that fail are this machine's: its CPU has no SHA-NI and reports another
CPUID level, and two step-by-step comparisons pass the suite's 120 s limit and pass when run alone): the interpreter
goes on with the next block itself when the block cache has it and nothing else is due (16 ns for a block entered that
way); memory operands of a long-mode task skip the segment bookkeeping; flags are computed by a width known at compile
time; `cdqe` is decoded (it was 16 % of the generic ops); and `pcmpeqb` and `pmovmskb` with a memory operand (glibc's
`strlen` and `memchr`, half a million a start) work on 64 bits at a time instead of byte by byte.

| Seconds | Before | After |
| --- | --- | --- |
| `gtk3-demo --autoquit` (amd64) in Node, one CPU: user time, median of 12 starts | 8.5 | 7.4 |
| the same, the arm64 build of the program (3 starts) | | 3.9 to 4.7 |
| The page, 2 CPUs: from the click to the amd64 calculator's window, median of 6 | 12.3 | 10.8 |
| the same, the first start after a boot (2 each) | 14.6 | 12.5 |

**Measured and not kept.** Compiling sooner (a threshold of 4,096 instructions instead of 131,072): 17 s, twice as slow;
with the changes above, a start without the JIT at all is 0.6 s slower than with it. Shorter blocks: 16 instructions the
same, 8 slower. A block cache of 4 times the sets with an op arena of 3.4 times the ops: 3 % for 31 MiB more per CPU.

**What is left.** The same three places, in this order: the dispatch (one indirect jump for every op, which the host
predicts badly on code that runs once), the block decodes, the generic ops. They are worth perhaps another 15 %, which
does not reach aarch64: a profile of the arm64 build's start has 2.7 to 3 s in its interpreter and run loop against
x86's 4.6 s before these changes, and its blocks follow direct jumps and calls where x86's end. The larger step is the
one section 5 kept for later: translations kept across starts, keyed by the file they came from, so that a program's
second start runs compiled code from its first instruction.

**A second pass (2026-12-06).** Upstream's `main` was merged into the base (it boots with address randomisation off,
so a program's libraries map at the same addresses on every start, and the decoded blocks and compiled code of one start
are found again by the next), and four changes were made on top:

- Instructions that were `generic` have ops of their own: bit scans and tests between registers are compiled inline,
  and multiply, divide, `cmpxchg`, `xchg`, pushes and vector compares from memory run from operands resolved once. Two
  starts of `gtk3-demo` ran 9.13 million generic x86 instructions before and 1.43 million after.
- A taken conditional jump to an instruction of its own block goes on there (28 % of the 8 million taken side exits of
  a start), and a per-op store and load in the interpreter's loop is gone.
- Checking that a block's bytes are still what is mapped compares eight bytes at a time (450,000 checks a start).
- The block table holds 64,000 blocks and the op arena 733,000 ops (16 MiB of guest RAM per CPU, 9 before): one start
  runs about 75,000 distinct x86 blocks, and three in four decodes used to replace another block.

The base's suites pass on the result (212 x86 comparisons against this machine's CPU, the arm64 guests, and the x86 and
arm64 unit tests; three unit tests had expectations tied to the old op kinds, region rule and table size, and were
updated). The same machine was faster this day than on the day of the table above, so "before" was measured again, the
kernels taking turns:

| Seconds, medians | Before | Randomisation off | `main` merged | All of it |
| --- | --- | --- | --- | --- |
| `gtk3-demo --autoquit` (amd64) in Node, one CPU: first start of a boot (4 boots) | 6.28 | 6.31 | 6.16 | 5.01 |
| the same, the later starts (16) | 5.91 | 5.11 | 5.05 | 4.27 |
| The page, 2 CPUs: click to the amd64 calculator's window, first click of a boot | 8.0 | | | 6.7 to 8.0 |
| the same, the later clicks (10 before, 15 after) | 7.2 | | | 5.2 |

Sublime Text's window is there within 10 s of the click. Later starts are now at the arm64 build's time (3.9 to 4.7 s
on the earlier day). Measured and not kept: keeping the compile countdown of blocks pushed out of the table (more code
compiled, 33.7 % to 40 % of block passes, and no time gained), and a 28 MiB CPU state with twice the blocks again
(4.05 s against 4.13 s on later starts). What is left of the list above: compiled code still calls out for the
instructions that got ops of their own, a chain of interpreted blocks ends at every compiled one, and the first start
after a boot gains least.

## Limits of this page

- Section 8 is our test programs and busybox on one machine; the fork's other numbers are its author's.
- Section 11's times are from one shared machine whose speed varies by 10 % between runs: the kernels compared took
  turns, and the table has medians. The page's times are headless Chrome with software GL.
- The README's "Nothing is interpreted or translated while the app runs" stays true of app images; this work is
  research beside them.
- An x86 front end has a debt in the kernel: the kernel's own writes into user memory pass the code tracking, and
  x86 announces no new code.
