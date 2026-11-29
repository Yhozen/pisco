# Linux, the kernel as an app (2026-11-27)

The plan to run Linux itself: a real [Linux](https://kernel.org) kernel (6.18.65, GPL-2.0-only), built from its
source with our own configuration, lifted ahead of time like any other app, on a runtime that imitates a small
x86-64 machine (`rt/microvm-x64`, `base/microvm-x64`). The Linux x64 runtime ([fastfetch.md](fastfetch.md)) imitates the
kernel one system call at a time; here `fork`, signals, pipes and files are the kernel's own work. Why this route,
what was measured before taking it and how the machine is designed: [research/kernel-as-an-app.md](research/kernel-as-an-app.md).

**So far (K4) Linux runs, lifted, with its programs, as an image, and can be typed into.** The kernel and the initramfs's busybox, lifted into one
module, boot on the machine in Node and run `/init` to its end: pipes, a shell in a shell, awk, a 4 MiB file written
and hashed, a child killed, a signal handled, ten programs executed. They print the 15 lines they print on QEMU,
the same on every run, in 2.5 s from the start of Node to the exit port. `fork`, `exec`, signals, pipes and files
are the kernel's own work. `pisco build recipes/linux` makes it an image like any other app's, and with `/bin/sh`
as its first program its shell can be typed into, in a terminal or in the page. The machine was first checked on `fixtures/microvm-hello`, a kernel of about 300 lines
that does what Linux asks of it, and prints what QEMU prints.

## The files

| | |
|---|---|
| Source | `linux-6.18.65.tar.xz` from kernel.org, sha256 `c92606f9…801d` (in full in `tools/build-linux.sh`) |
| Configuration | the kernel's `tinyconfig` and `recipes/linux/kernel.config` on top: one CPU, no jump labels, no mitigations, no branch tracking, no modules, tracing or JITs, no ACPI, no PCI, only 64-bit programs; a 16550 console, an initramfs, `/proc`, `/sys`, a tmpfs |
| Built with | the machine's gcc, without jump tables (`KCFLAGS=-fno-jump-tables`), naming no user, host or time |
| `vmlinux` | what the lifter reads: 10.4 MB, 4,078 K of code, linked at `0xffffffff81000000`, its symbols kept |
| `bzImage` | the same kernel as a boot loader takes it: what QEMU boots |
| `initramfs.cpio` | `/init` (`recipes/linux/init`), busybox 1.36.1 (static, `tools/build-busybox.sh`) and a link for each of its 401 applets; uncompressed, written by the kernel's own `gen_init_cpio` |
| Command line | `recipes/linux/cmdline`: the serial console, no vDSO, no check of the PIT's interrupt |
| The oracle | QEMU 11.0.0, machine `q35` without its HPET, CPU `Westmere` without AES, emulated in software (`tools/oracle-qemu`) |

Nothing of the kernel or busybox is in the repository: `tools/build-linux.sh` fetches the sources and builds them
into `out/linux`. A lifted kernel will be GPL-2.0-only code linked with the runtime, which is GPL-2.0-or-later: the
module is then under GPL-2.0 ([LICENSING.md](../LICENSING.md)).

## The machine (K1)

`rt/microvm-x64` is one x86-64 CPU in long mode and what a kernel needs around it:

| | |
|---|---|
| `mmu.c` | RAM (256 MiB, `SW_MEMORY` in MiB) and the APIC's page, reached through the kernel's page tables (4 KiB, 2 MiB and 1 GiB pages, accessed and dirty bits, user and write rights); a software TLB for kernel code and one for user code |
| `cpu.c` | exceptions, interrupts and system calls as nested runs of lifted code, their return (`iretq`, `sysretq`), MSRs, control registers, the GDT, IDT and TSS |
| `apic.c` | the local APIC (xAPIC): its timer (one-shot, periodic, TSC-deadline), priorities and EOI; the virtual clock; CPUID (an Intel CPU, the TSC at 1 GHz) |
| `devices.c` | a 16550 at `0x3f8` (the console, both ways), the exit port at `0xf4` (as QEMU's `isa-debug-exit`), the CMOS clock, resets through `0x64` and `0xcf9` |
| `virtio.c` | virtio's MMIO transport, a page from `0xd0000000` and a pin from 5 for each device, announced on the kernel's command line; its block device: a disk (`SW_DISK=<file>` beside the kernel, or `SW_DISK=<n>M` of zeros), its writes kept in memory |
| `net.c` | virtio's network device (`SW_NET=1`): frames to the host as they are sent, and from a ring the host writes (K14) |
| `run.c` | the loader (the ELF at its physical addresses, CR3 on `early_top_pgt`, entered at `common_startup_64`), the loops that enter lifted code by address, a host stack for each of the kernel's tasks |

How it works:

- **Memory.** In a machine's image the lifter makes every load a read through the TLB and every store a write
  (`MW64(a, v)` for `M64(a) = v`), each with the instruction's address. A miss walks the page tables; a fault runs
  the kernel's handler and the access is tried again. Device memory is never cached.
- **A fault, an interrupt or a system call is a call.** The frame goes on the kernel's stack as the CPU puts it
  there, the handler runs in a loop of its own, and when its `iretq` returns where it was raised, the lifted
  function that raised it simply goes on, its registers and flags intact. When the handler returns elsewhere (a
  fix-up, a preempted program sent to another address), what was interrupted is abandoned and the code there is
  entered by its address.
- **Interrupts are taken at polls**: at each function's start and each jump back. Each poll moves the virtual clock
  by 4 ns; `hlt` moves it to the next timer. So a run is the same every time.
- **Each kernel task has a host stack of its own** (JSPI, on by default in Node 24 and Chrome). The stack switch in
  `__switch_to_asm` parks one and resumes or starts the other. A call that comes back on another stack than it was
  made on is a fatal error, so a stack switch the machine missed cannot go unnoticed.

## Build it and run it

The image, and a shell to type into:

```sh
tools/setup-toolchain.sh wasi musl linux-headers kernel   # (kernel says what to install; it installs nothing)
tools/build-linux.sh                                      # out/linux: the kernel, the initramfs, out/linux/root
target/release/pisco build recipes/linux                  # out/images/linux (the kernel and busybox lifted: minutes)
target/release/pisco run out/images/linux                 # Node: the boot, then /init's programs
target/release/pisco run out/images/linux --chrome        # the same in headless Chrome
SW_CMDLINE="$(cat recipes/linux/cmdline) rdinit=/bin/sh" target/release/pisco run out/images/linux
                                                          # a shell, in this terminal (Ctrl-] ends it)
node tools/serve.mjs 8000 web out/images/linux            # the page, in a browser of your own:
# http://127.0.0.1:8000/browser/index.html?image=/files/0/&SW_CMDLINE=console%3DttyS0%20rdinit%3D/bin/sh
```

In a terminal or in the page the machine's clock is the host's and it waits for keys when idle (`SW_CONSOLE=tty`,
which both set); fed from a pipe it keeps its virtual clock. The pieces one at a time:

```sh
tools/setup-toolchain.sh musl linux-headers kernel qemu   # the last two say what is missing; they install nothing
tools/build-linux.sh                                      # out/linux: vmlinux, bzImage, initramfs.cpio (minutes)
tools/oracle-qemu/oracle.sh run linux                     # QEMU: the boot log, then what /init's programs print
tools/oracle-qemu/oracle.sh programs linux                # only the programs' lines of that run
tools/census.sh out/linux/vmlinux                         # what the lifter does not lift yet (it knows a kernel)
PROGRAMS="out/linux/root/busybox out/linux/root/hello" SPLIT=16 \
  tools/build-app.sh out/linux/vmlinux out/linux/wasm   # Linux and its programs lifted into one module (minutes the first time)
(cd out/linux && SW_INITRD=initramfs.cpio SW_CMDLINE="$(cat ../../recipes/linux/cmdline)" node ../../web/run-node.mjs wasm/app.wasm vmlinux)
fixtures/microvm-hello/build.sh out/microvm-hello         # the machine's test kernel
tools/build-app.sh out/microvm-hello/hello out/microvm-hello/wasm      # lifted (base/microvm-x64, from OS=microvm)
node web/run-node.mjs out/microvm-hello/wasm/app.wasm out/microvm-hello/hello   # its serial port, in Node
node tools/run-chrome.mjs out/microvm-hello/wasm/app.wasm out/microvm-hello/hello   # the same in headless Chrome
target/release/lifter out/linux/vmlinux out/linux/census/app.c --split 16 --machine   # the same, by hand
```

`tests/run.sh kernel` checks the kernel: the lifter must read `vmlinux`; on QEMU the programs must print
`recipes/linux/traces/programs.txt`, also on a machine without HPET, PIT and 8259; and its image, run by `pisco run`
in Node, must boot twice the same to `/init` (`traces/boot.txt`), its programs must print what they print on QEMU,
and a shell typed into through the console (`recipes/linux/console-input.txt`) must answer as `traces/console.txt`
(`KERNEL_RECORD=1` records the traces again). It is skipped until `out/linux` is built, and says so when QEMU is missing. `tests/run.sh microvm` (a
default step, in CI) builds and runs the test kernel: it must print `fixtures/microvm-hello/expected.txt`, what QEMU
prints, and does under QEMU too when QEMU is there; `tests/run.sh chrome` runs it in the page.

## What it took (K0)

- **Three measurements before any design was trusted**: stacks that switch (JSPI), memory through a software TLB a
  fault can come back through, and this kernel on the hardware the machine will have. All three are in the research
  page, with their numbers.
- **The lifter reads a kernel** (`--machine`): an image above 4 GiB that stays at its link addresses (`OS=microvm`
  in `app.env`), whose code is what its sections say is code. A kernel's executable segment holds its read-only
  data too, and taking that for code made 52,729 instructions of strings.
- **Operands the 64-bit emitters took for general registers.** `mov cr3, rax` was lifted as a write to RBX, and
  `mov ax, ds` as a read of RBX. In a program a segment register now reads as its selector and takes a write
  without effect; control, debug, MMX and mask registers are counted as not lifted.
- **The census**: 10,853 functions, 583,233 instructions, 3,958 of them not lifted (0.68 %), all instructions of the
  system: `sti`, `cli`, `pushfq`, `wrmsr`, `rdmsr`, `in`, `out`, `swapgs`, `iretq` and about fifty rarer kinds.
- **What the kernel forces**: `CONFIG_HPET_TIMER` and `CONFIG_MICROCODE` cannot be turned off on x86-64, so the build
  checks every line of the recipe's configuration against the kernel's own and stops at a line it did not take.
- **An oracle that prints the same every time.** The shell's own "Terminated" for a killed child came or not with
  the machine's load; `/init` now hides it, and silences the kernel's console before its checks.

## What it took (K1)

- **The test kernel first** (`fixtures/microvm-hello`): built with gcc as Linux is, linked at `0xffffffff81000000`,
  with a 32-bit start for QEMU (a PVH note) that PISCO skips. Its 20 lines check paging and `invlpg`, a page fault
  returned from, one fixed up, `int3`, `ud2` as a warning, the timer while halted, two tasks switching stacks, and a
  ring-3 task that makes system calls and is preempted. QEMU printed them on the first run; in Node it took two
  fixes, and Chrome printed them as Node did.
- **The lifter's machine mode**: the system's instructions as calls of the machine (`cli`, `sti`, `hlt`, `pushfq`,
  `iretq`, `sysretq`, `syscall`, `swapgs`, MSRs, control and segment registers, the descriptor tables, `in` and
  `out`, `invlpg`); stores as writes; interrupt polls; decoding that goes on past an `int3`, `int n` or `ud2` (a
  handler comes back after it), but not into padding: a 2 MiB alignment of `int3`s once made a function of two million
  of them.
- **A stack switch the machine does not see is caught.** `__switch_to_asm`, written in assembly, has no symbol
  size, so the machine's hook covered only its first instruction: the plain `mov rsp` "returned" onto the other
  task's stack, and the boot task went on there with nothing noticed. Labels now reach to the next function, and a
  call in a machine's image checks that it comes back with the stack it was made with.
- **Shared code made safe for it**: `rt/cpu.h`'s helpers store through `MW` forms, and `f80_load` and `f80_store`
  take the CPU state, for every app; `rt_cpuid` and `rt_rdtsc` in `rt/core.c` are weak, so a machine has its own.
- **Linux's census with the machine mode**: 602,001 instructions, 56 not lifted (`xsave` and `fxsave` forms,
  `cmpxchg16b`, `lkgs`, a few AVX-512 and AMX ones, string I/O).

## What it took (K2)

The lifted kernel (11,612 functions, 636,773 instructions; a 42 MB module, compiled in under six minutes on four
cores) printed most of its boot on the first run. What it needed after that:

| Stop | What the kernel did | What changed |
|---|---|---|
| `error_entry` came back on another stack | it saves the registers above its own return address, on purpose | a call may come back on a moved stack through its own return address; only another address is a missed switch |
| the CPU went on at `int3_selftest_asm`+5 | the boot's `int3` self-test emulates a 5-byte call at the `int3` | a label after each `int3`, and 5 bytes on |
| an address `0x0123456789abcdef`-based | the dentry hash's address and shift and `USER_PTR_MAX` are runtime constants, patched into the code at boot | the lifter reads `runtime_ptr_*` and `runtime_shift_*`; those immediates are read from memory |

Done before the first run, from the kernel's source: the static-call trampolines (`__SCT__*`) decode the jump the
kernel has written into them; the exception table's fix-ups and the entry stubs at computed addresses
(`early_idt_handler_array`, `irq_entries_start`) are functions; CPUID reports SERIALIZE, so `sync_core()` needs
no `iretq` to itself; `fxsave`, `fxrstor` and `cmpxchg16b`; the boot protocol (the zero page with its memory map,
the command line, the initramfs at the top of RAM), an MP table with the IOAPIC, the IOAPIC, the 16550's
interrupt, a CMOS clock on the virtual clock's date, and the microcode revision MSR (high, so the TSC-deadline
timer is not turned off for an erratum). The alternatives were left as the file has them: the code before patching
is correct on any CPU, and the boot showed nothing that needed more.

`recipes/linux/traces/boot.txt` is the boot up to `/init`. It differs from QEMU's where the machines differ: the
CPU's name and features, the TSC at 1 GHz, the MSRs the machine leaves at 0 (it says which, on its standard error).

## What it took (K3)

- **The programs in the kernel's module**: `lifter --program <elf>` (`PROGRAMS` for `tools/build-app.sh`) lifts
  static programs with a machine's image, at their own addresses, which are where the kernel loads them. One
  module, 15,310 functions; the kernel finds a program's code by address when it returns to user mode.
- **A program's own `longjmp`**: no hook of setjmp and longjmp in a machine (the Linux runtime's are for programs
  without a kernel); an indirect jump to a return address abandons what was running and enters there.
- That was all: busybox's `fork`, `exec`, pipes, signals and page faults went through the kernel, on the nested
  runs and task stacks K1 built, and printed QEMU's lines on the first run.

Timed from the host, each line of the console stamped as it arrives (Node 24 on the 4-core test machine; QEMU
11.0 with its CPU emulated in software on the same machine, the same kernel and initramfs):

| | lifted, in Node | QEMU |
|---|---|---|
| from the start to `Run /init` | 0.83 s | 1.15 s |
| `awk`: 100,000 iterations | 0.86 s | 0.78 s |
| 4 MiB written to a file and hashed | 0.44 s | 0.71 s |
| ten programs executed (`/bin/true`) | 18 ms | 16 ms |

The same awk on the Linux runtime took 0.48 s, and twenty processes started there 2.1 s
([research/wamr-unkernel-tabc.md](research/wamr-unkernel-tabc.md)): memory through the MMU costs here, and a
process costs about a hundredth of what it costs there.

## What it took (K4)

- **The serial port's input**: a ring in the module's memory, written by the host (Node's standard input, raw in a
  terminal; the page's keys as a terminal sends them, Enter as CR, arrows as escape sequences, Ctrl-C as 0x03) and
  read by the 16550, with its receive interrupt. A byte is there only while the driver has that interrupt on: Linux's
  8250 reads the receiver while it probes, and took the first three bytes of a pipe.
- **Idle that waits**: with someone typing, `hlt` waits on the ring (`memory.atomic.wait32`) until a key or the next
  timer, on the host's clock.
- **A bug the shell found**: a signal's frame is written to the user's stack with `fxsave`, and its copy-on-write
  fault reported `rip 0`, so the kernel found no fix-up and oopsed. The helpers of `rt/cpu.h` that reach memory
  (`fxsave`, the x87's) saw the file's fallback `ip_` and `tlb_`, not the instruction's; they take them now.
- **The image**: `pisco build` knows a machine's base: `[hints.pisco] programs` are lifted with the kernel, `[run]
  initrd` and `cmdline` reach the runtime (`SW_INITRD`, `SW_CMDLINE`) through the image's config. Two builds with
  empty caches give the same manifest (`sha256:72e36c24…`); a build takes eight minutes on four cores.
- **`tools/run-chrome.mjs` types**: `TYPE=<text>` sends key presses to the page, which is how typing into the page
  was checked.

## What it took (K5)

- **A disk**: virtio's block device (virtio 1.2, MMIO transport, one queue of 256, reads, writes, flush, its id), in
  `rt/microvm-x64/virtio.c`; the kernel gains `CONFIG_VIRTIO_MMIO`, `VIRTIO_BLK` and ext2. With `SW_DISK` the runtime
  adds `virtio_mmio.device=4K@0xd0000000:5` to the command line. It worked on its first run: `/init` formats it with
  busybox's `mke2fs`, writes 1,000 lines, mounts it again and reads them back (`tests/run.sh kernel`). QEMU's machine
  here has no virtio-mmio bus, so that check has no oracle; without a disk `/init` prints what it prints on QEMU.

## What it took (K6): programs at the same addresses

Static programs are linked at the same addresses (busybox and `fixtures/linux-hello` both from `0x400000`), so a
module cannot tell them apart by address. Each is now lifted on its own (`lifter --user <name>`: its functions and
tables under its name), and the machine finds which one runs by its bytes: the lifter records the hash of each page
of a program's code, and when the CPU enters user code after a change of CR3 the machine hashes the page there and
takes the program whose page matches. Lifted code never fetches its own instructions, so a code page the kernel
has not mapped yet is read first, as a fetch would: the kernel's page fault handler maps it.

- `/init` runs busybox and linux-hello, interleaved; its 22 lines are QEMU's (`traces/programs.txt`).
- A machine's code is built with the x87 at its full precision (`-DGUEST_LINUX` too): musl's `printf` of a
  `double` works in `long double`, and printed `6.019999e+23` for `6.020000e+23` without it.
- `pisco build` records the flags each lift's objects were compiled with and compiles them again when they change:
  they are not in the lift's key, and cached objects of the old flags beside a runtime of the new ones hung the
  kernel at boot.
- bash is GPL-3.0-or-later and cannot be linked into one module with the GPL-2.0-only kernel
  ([LICENSING.md](../LICENSING.md)); that needs a module per program, next.

## What it took (K7): signals anywhere, and many processes

- **A signal on the way back from a fault**: a shell's copy-on-write fault came back with SIGCHLD pending, so the
  kernel went to the handler, and after `sigreturn` back to the faulting instruction, which no label marks. Now when
  the kernel sends a program elsewhere while code of its waits below (on a fault, an interrupt or a system call), the
  code there runs on top, and the waiting code goes on when the kernel comes back to it: the access is done again. A
  fix-up in the kernel still abandons what faulted.
- **Interrupts in loops are taken on the jump back**, at its target, which is a label: an interrupted loop the
  kernel resumes later (after a handler) goes on at its next iteration with its flags as they are.
- **Tasks that end**: `do_task_dead` marks the task; when it switches away, its C stack is freed, its slot used again
  and its wasm stack dropped by the host. A task that ended was found again by a new task whose kernel stack had its
  stack pointer, and went on as the process that had exited.
- Checked: `/init` catches a signal sent into a busy loop, as on QEMU; a shell runs 500 programs one after another
  (`tests/run.sh kernel`). 4,000 programs took 5.2 s, the host's memory 635 MB at the end against 595 MB after 2,000.

## What it took (K8): real programs

The initramfs has four programs now, all static, all at `0x400000`, each lifted on its own into the kernel's module:
busybox, `fixtures/linux-hello`, fastfetch 2.71.0 (MIT) and perl 5.44.0 with cowsay 3.8.4 (perl's licence is
GPL-1.0-or-later or Artistic, so it can be linked with the GPL-2.0 kernel). `/init` runs fastfetch and cowsay, and
their lines are QEMU's. `tools/build-linux.sh` builds them (`tools/build-fastfetch.sh`, `tools/build-cowsay.sh`) and
copies only the perl modules cowsay loads: perl itself names them.

fastfetch reads the kernel's own `/proc` and `/sys` now, not the Linux runtime's imitation of them:

```
Kernel: Linux 6.18.65
CPU: pisco microvm-x64 (lifted) @ 1.00 GHz
Memory: 17.16 MiB / 244.25 MiB (7%)
Disk (/): 3.57 MiB / 118.45 MiB (3%) - rootfs
```

## What it took (K9): a program in a module of its own

bash is GPL-3.0-or-later and cannot be linked into the GPL-2.0-only kernel's module, so it is a module of its own:

- **A wasm side module**: the lifted program compiled position-independent (`-fPIC`) and linked by `wasm-ld -shared`
  (the `dylink.0` convention). It imports the app's memory, its function table, its C stack pointer, the machine's
  functions (`mmu_read`, `rt_poll`, `rt_syscall_m`...) and compiler-rt's, and two of its data's addresses; it exports
  its `ProgramDef`.
- **Loaded by the host** (`web/side.mjs`, in Node and the page's worker), as a dynamic linker loads a library: its
  memory taken from the machine (`rt_side_alloc`), its functions added to the table, its relocations applied, then
  registered with the machine (`rt_program_register`); from there it is found by its code pages like any program.
- **`pisco build`**: `[hints.pisco] modules = ["/bash"]` makes it a layer of the image, named in the config's `side`; the
  app's module exports what the side modules import (`pisco` reads their import sections).
- `/init` runs bash as it runs on QEMU, in Node and in headless Chrome.

## What it took (K10, K11): programs lifted when they first run

A program no build lifted can run now, in Node, from wherever its file is: the initramfs, the disk, a pipe. When the
machine meets a program no module of its holds, it is at the program's entry point, and the program is in memory as
the kernel loaded it. Its stack's auxiliary vector says where its program headers are (`AT_PHDR`); its segments'
bytes, read from memory (its pages faulted in as reads would), are its file again, as the file has them when it
starts. The machine hands that image to the host (`program_image`). `web/lift.mjs` lifts it into a module of its
own (`tools/build-side.sh`: the lifter, wasi-sdk, `wasm-ld -shared`), caches it by the image's sha256 in
`out/lift-cache`, and loads it, and the machine goes on. (K10 found the file in the initramfs by its code page; K11
needs no file.)

An image from memory has no symbols, so the lifter now also takes a function's address from an immediate (`mov
$f, %eax`, as musl's start does for `libc_start_main_stage2`). A machine's app therefore exports whatever a lifted program may import
(`rt/microvm-x64/side-exports.txt`), not only what the programs of its build import.

`/init` runs `/bin/proc` (`fixtures/linux-proc`), which is in the initramfs but in no recipe list: it is lifted in
under 3 s the first time and taken from the cache after, and prints what it prints on QEMU; with a disk, `/init`
copies it there and runs it from the disk. The page cannot lift (it
has no lifter): there such a program stops the machine.

## What it took (K12): a distribution's program, dynamically linked

`/init` runs Alpine 3.24.4's busybox, as Alpine ships it: position-independent and dynamically linked against musl,
whose loader (`/lib/ld-musl-x86_64.so.1`) is also its C library. Both are lifted when they first run, each into a
module of its own, and print what they print on QEMU.

- **The loader runs first.** The kernel starts it, not the program: at the loader's first instruction the auxiliary
  vector's `AT_BASE` says where it is, and its ELF header there gives its program headers. The machine takes its
  image from there, and at the program's entry point (`AT_ENTRY`) the program's, its load bias found from its
  `PT_PHDR`.
- **Each image as it is loaded.** The machine moves the image's addresses by its bias and makes it an `ET_EXEC` (no
  dynamic headers, no sections), so the lifter reads it as a static program at those addresses. The loader relocates
  itself when it starts, after the image was taken, so the machine applies its relocations to the copy first
  (`R_X86_64_RELATIVE`, RELR, and `64`, `GLOB_DAT` and `JUMP_SLOT` to symbols it defines itself): code addresses in
  its data are then addresses, which is how the lifter finds functions. A program the loader has relocated already
  is taken as it is.
- **Functions found by name.** The loader calls some of its own functions through pointers it finds by name in its
  symbol table (musl's `__dls2b`, `__dls3`), so no instruction names them. The machine reads the image's dynamic
  symbols and gives the host the address of each function among them; the lifter takes them as function starts
  (`--entry`).
- **The same addresses each time**: `norandmaps` on the kernel's command line places the loader and the program
  where they were the last time, so the images, and the lift cache's keys, are the same from one run to the next.
- **The x87's maths** (`expm1`, `log2`... which the lifter emits for `f2xm1` or `fyl2x`) is exported by the app for
  such a module too (`rt/microvm-x64/side-exports.txt`): musl's maths has x87 code.

The loader (669 KB) lifts in about a minute and busybox (803 KB) in two, on four cores; from the cache, nothing.

**In the page too, lifted ahead.** `[hints.pisco] lifted = "<folder>"` in a recipe makes each `<sha256>-<tools>.wasm` there (the
lift cache, `PISCO_LIFT_CACHE` for `web/lift.mjs`) a layer of the image, named in its config's `lifted` by that
sha256. The page compiles them beside the title's module, and when the machine meets a program no module holds, the
worker hashes the image it took (`crypto.subtle`, the machine's stack waiting on it through JSPI) and loads the one of
that hash. So a run in Node lifts a dynamically linked program once, and the page runs it from the image: the Alpine
container of [research/tabc-poc.md](research/tabc-poc.md) runs Alpine's busybox and musl's loader that way.

## What it took (K13): libraries

`/init` runs `/bin/dyn` (`fixtures/linux-dyn`, linked against Alpine's musl), which has libraries of its own:
`libgreet.so`, which it is linked against (a constructor, a table of function pointers, a call through its PLT), and
`libplug.so`, which it opens itself (`dlopen`) and calls by name (`dlsym`). Each is lifted into a module of its own
when its code is first met, and they print what they print on QEMU.

A library's code is met in the middle of a run, not where a program starts: the loader calls its constructor, or the
program calls into it. There the stack holds no auxiliary vector, so the machine finds the image another way: the
nearest ELF header below the code, on a page that is there (the loader has read the library's headers and dynamic
tables), whose executable segments hold it. Its bias is where its first segment is. The loader has relocated it
already, so its image is taken as it is, and the address where it was met is a function start the lifter is told of
(a constructor no symbol names).

## What it took (K14): a network

`SW_NET=1` gives the machine virtio's network device, and in Node the guest reaches the network as QEMU's user
networking would let it: the guest is 10.0.2.15 behind a gateway at 10.0.2.2 and a name server at 10.0.2.3, and its
TCP connections are made with the host's sockets (TCP to the gateway reaches the host's own 127.0.0.1).

- **The kernel** gains IPv4, Unix and packet sockets and `CONFIG_VIRTIO_NET` (no IPv6, no other network device).
- **The device** (`rt/microvm-x64/net.c`): two queues, the MAC in its configuration, no offloads. `virtio.c` is now
  virtio's MMIO transport for several devices, a page and an IOAPIC pin each (the disk first when there is one), each
  announced on the command line.
- **The frames** go to the host as they are sent (`net_send`); the host writes those for the guest into a ring in the
  module's memory (`NetRing`, rt/microvm-x64/machine.h), which the machine empties into the driver's buffers when it
  polls. An idle machine waits on the ring's bell, which the host rings for a frame and for a key typed, and with a
  network the machine is on the host's clock: the other end of a connection is.
- **Not ours: unkernel's network stack** (MIT; `web/third_party/unkernel/`, its types stripped), which answers ARP,
  DHCP, DNS and pings and terminates TCP, on the main thread of Node's host (`web/net-node.mjs`). Unkernel's kernel has a
  device of its own (kwnet) where this machine has virtio's, but both speak Ethernet frames, and the stack needed no
  change.

Two things the network brought out, which were not the network's:

- **A system call restarted.** `ping` waits in a system call that its own `SIGALRM` interrupts; after the handler the
  kernel restarts the call by sending the program back to the `syscall` instruction itself, which was no address the
  machine could enter. In a machine's program each `syscall` is one now, as the instruction after it already was.
- **The lift cache's key** (`web/lift.mjs`) is the image's sha256 and the tools' (the lifter, `rt/cpu.h`): with the
  image's alone, a program lifted before that change would have been taken from the cache as it was.

`tests/run.sh net` types into a shell: `udhcpc` gets its lease, `nslookup localhost` an answer from the host's resolver,
and `wget` a page from a web server on the host's loopback. The page has no network yet: it needs a host that
terminates the frames there (unkernel's own does it through a Wisp server over a WebSocket).

## What it took (S0): the machine's state as one file

A running machine is snapshotted into one file, an [AgentFS](https://github.com/tursodatabase/agentfs) database
(SQLite), and goes on from it in another process: in Node, in the page, or one after the other. Why this design, and
what unkernel and AgentFS taught: [research/state-as-a-file.md](research/state-as-a-file.md).

- **All the machine is in the module's memory**: its RAM, its registers (`Cpu`, `Machine`), the APIC, the 16550, virtio's
  queues, the disk's bytes, the runtime's own heap. What is not is the host stack of each kernel task (JSPI). A snapshot
  is taken where those hold nothing the guest's stacks do not (`rt/microvm-x64/snapshot.c`): at a poll at a function's
  start, or at a halt, once no task waits in a fault's handler (each level says whether a fresh host stack could go
  back where it returns: `resumable`).
- **Going on** (`rt_restore`): the memory is put back into a new instance of the same module, its programs' modules
  loaded first as they were (bash: the same table slots, the same addresses). Every host stack is dropped. The CPU
  goes on where the snapshot was taken, and every other task starts afresh on a new host stack when it is switched to,
  as a task never run does, entering the code after `__switch_to_asm`'s stack switch, its registers and return
  addresses on its kernel stack. The clock goes on from the machine's time.
- **The lifter** makes the instruction after a `hlt` an entry of lifted code, as it already did for return addresses,
  the instructions after `syscall`s and loops' heads.
- **The file** (`web/state.mjs`): `/machine/snapshots/<id>.json` (where the CPU goes on, the memory's size, its 64 KiB
  chunks by sha256, the console's last screen, the host that took it, its parent), `/machine/chunks/<sha256>` (each
  chunk gzipped, chunks of zeros left out, one file per chunk however many snapshots hold it), `machine:head` in the
  key-value store, and a log of every snapshot and restore (`tool_calls`: `agentfs timeline <file>`). It is written
  through `agentfs-sdk`: Turso's engine in Node, Turso's wasm build in the page, the file in OPFS.
- **Hosts**: Node with `SW_STATE=<file>` goes on from the file's last snapshot, and Ctrl-] in a terminal takes one and
  ends the run. The page keeps `pisco-<image>.db` in OPFS, with a panel to take a snapshot, go back to any snapshot,
  push the file to the server or pull one from it (`tools/serve.mjs --states <dir>`, the folder Node's runs read), and
  download or open the file. With `SW_STATE_URL` (Node) or `&turso=<url>` (the page) the file is a replica of a
  database on a Turso sync server: checked against `tursodb --sync-server` on this machine (S2, below), not yet
  against Turso's cloud.

```sh
tools/setup-agentfs.sh                                   # out/npm: agentfs-sdk, Turso's engines, the page's bundle
SW_STATE=out/states/pisco-linux.db SW_CMDLINE="$(cat recipes/linux/cmdline) rdinit=/bin/sh" target/release/pisco run out/images/linux
                                                         # a shell; Ctrl-] keeps it in the file; the same again goes on from it
node tools/serve.mjs 8000 web out/images/linux --states out/states   # the page: its panel pushes and pulls that same file
# http://127.0.0.1:8000/browser/index.html?image=/files/0/&SW_CMDLINE=console%3DttyS0%20rdinit%3D/bin/sh&pull=1
```

`tests/run.sh snapshot` checks it: the test kernel snapshotted in ring 3 goes on to its end in another process, as an
unbroken run prints it, and a Linux shell's file in its tmpfs, its variable, its working folder and a counter in the
background all go on in a second process.

## Sync between devices (S2)

The state file can be a replica of one database on a Turso sync server, on each device that runs the machine: Node
with `SW_STATE_URL`, the page with `&turso=<url>`. A snapshot is pushed when it is taken, and a run pulls first. The
protocol, its conflicts and the measurements: [research/state-sync.md](research/state-sync.md).

- **The server**: `tursodb --sync-server <addr> <db>` (Turso's CLI, `tools/setup-turso.sh`), or Turso's cloud with
  `SW_STATE_TOKEN`.
- **Branches**: each snapshot's parent is the one its run went on from, so the snapshots are a tree, and two devices
  that go on from one snapshot make two branches, both kept. A run goes on from the newest, and lists the others
  (`SW_SNAPSHOT_AT=<id>` picks one); the page's panel marks them (⑂) with the devices whose head each is.
- **Every row is numbered by what it is** (a file's inode by its path's hash), because sync pushes rows as upserts
  and the last push wins: AgentFS's own numbering made one device's snapshot overwrite the other's. An app's saves
  (S1) are numbered the same way, so a file saved on two devices is the last push's, and Node pushes after each save.

`tests/run.sh sync` checks it: two replicas in Node, the test kernel snapshotted on one device and gone on from on
another, and the page's replica in headless Chrome.

## Continue anywhere: one file, opened where you are

What S0 makes possible, as a user meets it: a machine left in one place is opened in another and goes on.

- **The page.** Its panel (`web/browser/state.js`) says which file the page keeps (`pisco-<name>.db` in OPFS), how
  big it is, which app and image it belongs to, its snapshots, and what this run did: went on from a snapshot (which,
  by which host) or booted. The snapshots are a tree: each one's parent is the snapshot its run went on from, or that
  run's previous snapshot, and a run that booted starts a new root, so going back to an old snapshot and taking another
  makes a branch. "Continue from the last" and "Start over" are the two ways to load the page again; a click on a
  snapshot goes on from that one. A reload always goes on from the file's last snapshot: `&fresh`, `&at`, `&pull` and
  `&state_url` are used once and dropped from the address bar.
- **A file dropped on the page** (or "Open…") is read first from a copy in OPFS and described: its name, size, app,
  image, how many snapshots, the last one's time and host. A file of another image is refused, as is a file that is not
  a state file. "Continue from it" puts it in place of the page's own file, which is kept as `<file>.previous`.
- **Teleport** (`web/browser/teleport.js`): a click takes a snapshot, stops the machine, puts the file where another
  device fetches it and shows a link and its QR code, with the bytes and the seconds it took. The page that opens the
  link goes on from that snapshot and takes the machine's lease (web/state.mjs, `claimLease`); its toast says the
  bytes fetched and the seconds from the click to its first output, stage by stage. The first page then says "moved to
  <device>", with **Take back** (the holder snapshots and hands over; this page goes on from there) and **Fork here**
  (this page goes on from its own last snapshot on a branch of its own). Without `&turso` the file and a small lease
  record are the server's (`/state/room-<id>.db`, `/state/room-<id>.json`); with `&turso=<a sync server's URL>` they
  are the replica and its key-value store.
- **A link to a fixed snapshot**: `?image=<the image>&state_url=<a state file's URL>` fetches that file and goes on
  from it on any device, every time it is opened (a reload goes on from where the page got to). `tools/serve.mjs --home
  <that link>` sends `/` there, for a preview whose sign-in comes back to `/`.
- **Autosave**: a snapshot every `&autosave=<seconds>` (default 15) while the page is seen, and one when it is
  hidden, so a tab closed and opened again goes on. Only changed chunks are written: 26 to 45 of 380 for the demo
  image, 0.3 to 0.5 s.
- **The timeline** (`web/browser/timeline.js`): every snapshot along the bottom of the page, each branch a colour.
  Dragging shows the console as it was at each snapshot (the screen kept with it); letting go goes on from there.
  "Fork into a new tab" copies the file under another name (two tabs cannot hold one file in OPFS) and goes on from
  the snapshot under the handle there.
- **What the browser must have** is asked first (`web/browser/support.js`) and said plainly when it is missing: a
  secure context, cross-origin isolation, SharedArrayBuffer and, for a machine, JSPI. The machine's shared memory asks
  for its RAM (`SW_MEMORY`, 256 MiB by default) and 256 MiB more, 768 MiB at most, not 4 GiB: a phone may refuse a
  large maximum.
- **The terminal**: `pisco run <image> --state <file | a sync server's URL>` goes on from where the machine is (the
  lease's head, else the newest branch; `--at <id>`: another; `--fresh`: boot), and Ctrl-] keeps the machine in the
  file and ends the run. `pisco state <file>` prints the tree.

```sh
target/release/pisco run out/images/linux --state out/states/pisco-linux.db -- # Ctrl-] keeps it; the same again goes on
target/release/pisco state out/states/pisco-linux.db
  out/states/pisco-linux.db: 9.0 MiB, the state of linux (sha256:…), 2 snapshots
    ● 20261128T…-1f05c6  2026-11-28 20:31:02 UTC  Chromium on Linux x86_64  76.9 MiB of memory
  * └ 20261128T…-4d5067  2026-11-28 20:32:40 UTC  node v24.22.2 on linux  77.0 MiB of memory
node tools/serve.mjs 8000 web out/images/linux --states out/states
# http://127.0.0.1:8000/browser/index.html?image=/files/0/&state_url=/state/pisco-linux.db : that file, then on
```

`tests/run.sh continue` (`tests/continue.sh`) checks the round trip in headless Chrome and Node: the page boots Linux,
a shell writes a file in its tmpfs and sets a variable, the page snapshots it and pushes the file; Chrome started again
with the same profile goes on from OPFS; Node goes on from the pushed file, finds the file, the variable and the
working folder, writes a second file and snapshots; the page pulls that and finds both files.

What a real deployment would serve is three things, and only the third is new:

| What | Here | A deployment |
|---|---|---|
| the page | `tools/serve.mjs`, 127.0.0.1 | any static host with HTTPS and the cross-origin isolation headers (COOP, COEP) |
| the image | `/files/0/`, an OCI layout | the same layout on a static host or a CDN; a registry only if it answers the page's cross-origin requests (CORS) |
| the state | `/state/<file>`, a folder, no authentication | an object store: the page uploads to a signed URL and the link carries a signed, expiring URL to read it; or Turso's cloud (`&turso=`), where the link names the database and the token travels apart |

- **The link is a secret.** The file is the whole machine's memory: whatever was typed, a password too, is in it.
  Anyone with the link has the machine.
- **A phone needs HTTPS.** Shared memory needs cross-origin isolation, and that needs a secure context: a page at
  `http://<a LAN address>` has neither, so the QR code reaches a phone only through HTTPS (a deployment, or a tunnel).
  The browser also needs JSPI (Chrome 137 and later, on Android too); Safari has none yet.
- **The file must be of the same image**, checked by its digest: an image rebuilt with other code cannot go on from
  it. A share link therefore names the image by URL, and a deployment keeps old images as long as their states live.

## The demo image (S6): a slim Linux and a garden

`recipes/linux-demo` is the image the demo video shows: the same kernel, a busybox with 49 applets, and sprout
(`fixtures/linux-sprout`, our own), a garden that grows in the terminal. `/init` (`recipes/linux-demo/init`) starts
sprout at once; its `s` key drops to a busybox shell (`uptime`, `ps`, `dmesg | head` show the machine's boot), and
`sprout` there, or `exit`, goes back to the garden as it was (its state is kept in `/tmp/sprout.state`). Without
`/bin` (`rm -rf /bin`) `/init` waits for a line rather than spin.

```sh
tools/build-linux.sh                                       # out/linux: the kernel, and busybox's source
tools/build-linux-demo.sh                                  # out/linux-demo/root: busybox with few applets, sprout, the initramfs
target/release/pisco build recipes/linux-demo --out out/images/linux-demo   # 3 minutes when the kernel's lift is cached
target/release/pisco run out/images/linux-demo             # the garden in this terminal; s: a shell
node tools/serve.mjs 8000 web out/images/linux-demo --states out/states   # http://127.0.0.1:8000/browser/index.html?image=/files/0/
tests/run.sh demo                                          # 12 frames of a fresh garden, as fixtures/linux-sprout/expected.txt
```

**sprout.** A gardener (`@`) walks on the ground (left, right) and plants a seed (space); up rains on the plants
near it. Each plant grows a segment every 5 frames (2 when it rains), branches, puts out leaves and blooms; a seed
falls by itself twice a day; a sun and a moon cross the sky (a day is 240 frames, a minute); a bee wanders by day and
a firefly by night. The status line counts the frames, the days and the time since the machine booted
(`CLOCK_BOOTTIME`), so the frame that goes on after a snapshot is resumed elsewhere is the next one, and the machine's
age is the first host's. What grows depends on the keys (each plant draws from the garden's random numbers), so two
machines resumed from one snapshot and given different keys grow apart.

**Its output fits the console.** The 16550 is written a byte at a time by the kernel's 8250 driver, which moves
130 to 170 KB/s to Node's standard output and 25 to 80 KB/s into the page (`sprout --bench <n>`, timed by the guest on
the host's clock). sprout draws 4 frames a second and writes only the cells that changed: 70 bytes a frame, 280 bytes
a second. Every 20 frames it clears the screen and writes every cell that is not blank (about 1 KB), so the last 4 KB
of the console, which a host shows first when it goes on from a snapshot, always draw the whole screen.

**What the module is made of** (`out/images/linux-demo`; the full image's is 209 MB):

| | |
|---|---|
| the kernel's code | 69.7 MB: by its symbols, the network 21 % (14.7 MB), file systems and block devices 22 %, memory management 7 %, zstd, xz and crypto 4 %, perf 3 %, BPF 1 % |
| busybox | 4.5 MB with 49 applets (18.9 MB with all 401) |
| sprout, the runtime | 0.35 MB, 0.11 MB |
| the module | 76.7 MB; 12.7 MB gzipped, 9.5 MB in brotli (quality 9; 11 at a window of 2^24 took 6 minutes for 20 % less) |
| what a page downloads | the module 9.5 MB, the kernel's file 2.6 MB (13.0 MB raw), the initramfs 0.19 MB, all in brotli |

clang's `-Os` and `-Oz` make the lifted C no smaller (a busybox part: 1.381 MB at `-O2`, 1.375 at `-Os`, 1.432 at
`-Oz`). What is left to cut is the kernel: a configuration for the demo without the network, BPF, perf and the block
layer would take a third of it out, at the price of a kernel of its own (a build and a 12-minute lift).

**Memory.** `[run] memory = 48` (MiB; `run.memory` in the recipe, `SW_MEMORY` from the config): the kernel,
busybox and sprout leave 28 MiB free (32 MiB boots too, with 14 free; 24 does not hold the kernel). In headless
Chrome the page's renderer holds 303 MB of anonymous memory with sprout running; it held 589 MB at 256 MiB of RAM
and with the 32 workers the page used to start ahead of time for guest threads, which a machine's app never starts
(the page starts none for it now: 84 MB).

**Opening the page** (headless Chrome, 4 cores, loopback): the module's fetch and compile take 0.8 to 1.5 s
(`WebAssembly.compileStreaming` as it arrives; compiling from bytes takes 0.3 to 0.5 s, V8 compiles a function when
it first runs), its sha256 0.3 s, the kernel's first line comes about 2 s after the page starts and sprout's first
frame about 3 s after that. The page now fetches the image while the GPU starts (SwiftShader took up to 4.7 s), and
`tools/serve.mjs` serves blobs as immutable, compressed once. Chrome keeps the compiled code (23 MB in its code cache
after a run), but a second open in the same profile was no faster: with lazy compilation the code cache saves
little of the open.

**A snapshot** of the running garden is 297 chunks of 64 KiB (of 1,065 pages of the module's memory), 3.3 MiB
gzipped: a 4.1 MB file. Node took one at frame 80 (`SW_STATE=<file> SW_SNAPSHOT_ON="frame 0000080"`, a keyframe's
status line), and the page pulled it (`&pull=1`) and went on from frame 80 with the same plants, the same count of keys and the
same time since boot.

## Snapshots smaller and in the background

S3: a snapshot after the first copies only what changed, the machine waits for it a few milliseconds, and snapshots
are taken every few seconds without anyone asking (autosaves). Measured on this machine (4 cores, shared with other
builds, so the times are high and vary), Node 24 and headless Chrome.

- **The runtime marks the pages it writes** (`rt/microvm-x64/mmu.c`, `ram_dirty`): every write that is not a TLB
  hit is marked (every page it covers: a device writes a buffer of many pages with one `phys_write`), and a TLB entry lets a page be written only once it is marked, so a page read since the last snapshot
  misses once on its first write. After a snapshot the marks are cleared and the TLBs flushed; a restore does the
  same. `rt_snapshot_plan(chunk, all)` tells the host, for each chunk of the module's memory, whether it is as it was
  (RAM, no page written), zeros, or to be copied: a SIMD scan of what may have changed, and of the runtime's own memory
  always. The host keeps a snapshot as its base's chunks plus the ones it copied (`web/state.mjs`, `snapshotter`).
- **Chunks of 16 KiB** (`CHUNK`; `SW_SNAPSHOT_CHUNK=<KiB>` for another size). The manifest says its size; S0's
  manifests, which do not, are 64 KiB and are still read.
- **Autosaves**: `SW_AUTOSAVE=<seconds>` in Node, `&autosave=<seconds>` in the page (15 by default there, and one when
  the page is hidden). The newest `SW_AUTOSAVE_KEEP` (`&autosave_keep=`, 30 by default) stay; older ones go (never a
  snapshot someone took, never one a device's head or the lease is at), a child of one that goes gets its parent, and
  every chunk no snapshot holds is deleted.
- **Going back in the page without a reload** (`window.pisco.restoreAt(id)`, a message `{ restoreAt: id }` to the
  window, a click in the panel or the timeline): the machine's worker ends, a new one starts on a new memory with the
  module already compiled, and the snapshot's chunks come from memory when it was taken or gone to lately
  (`ChunkCache`, content-addressed, 512 MiB at most).
- **Writes in few statements.** Through Turso's wasm build each statement is a round trip to its worker: the chunks'
  rows are inserted 32 to 64 a statement, chunks are looked up and read 256 names a statement, and a first snapshot's
  chunks are written in transactions of 256 KiB, before the one that holds the manifest, so that no commit holds the
  page for seconds.

What a shell's snapshot is (256 MiB of RAM, `rdinit=/bin/sh`, a counter in the background): 249 MiB of RAM of which
218 MiB free, 11.6 MiB cached, all of it the initramfs's files in the rootfs (`Shmem`; nothing reclaimable). The
non-zero memory is 42 to 46 MiB: the kernel's image (7.1 MiB of text, 2 MiB of data), the rootfs, the kernel's own
structures, and the runtime's memory outside RAM (21 MiB, mostly zeros).

Chunk size, the same shell (the first snapshot, then a second run that goes on from it, runs `ls -R /` and writes a
file, and snapshots again):

| Chunk | Non-zero chunks | First, gzipped | Second: new | File after both | First: hashed and zipped, written |
|---|---|---|---|---|---|
| 64 KiB | 729 (45.6 MiB) | 8784 KiB | 126 chunks, 686 KiB | 11.6 MB | 1.8 s, 4.7 s |
| 16 KiB | 2772 (43.3 MiB) | 9188 KiB | 286 chunks, 500 KiB | 13.2 MB | 1.7 s, 3.3 s |
| 4 KiB | 10725 (41.9 MiB) | 9959 KiB | 741 chunks, 442 KiB | 19.0 MB | 4.7 s, 6.2 s |

16 KiB: a second snapshot writes 27 % less than with 64 KiB, the first 5 % more; 4 KiB saves little more and costs
four times the rows and a manifest four times as long.

Free memory as zeros, the same shell (16 KiB chunks):

| | Non-zero chunks | Distinct | Gzipped | Shell's uptime when it ran |
|---|---|---|---|---|
| as it was | 2772 | 1780 | 9188 KiB | 4.8 s |
| `init_on_free=1` | 1893 | 1749 | 9172 KiB | 5.5 s |
| `echo 3 > /proc/sys/vm/drop_caches` first | 2772 | 1780 | 9189 KiB | |

Free memory is zeros already but for the initramfs's copy, freed after it is unpacked, and its chunks are the same as
others kept anyway. `init_on_free=1` zeroes them (879 chunks fewer, 31 distinct ones) for 0.7 s more boot; dropping
the caches drops nothing, the rootfs being in memory. Neither is in the recipe (its traces are unchanged). What would
shrink a state file is leaving out what the image already has: a second snapshot of the shell writes 0.5 MiB after a
9 MiB first one, so a snapshot of the image's own boot, kept with the image, would leave a device's file under 1 MiB.

The machine's pause and the cost of each snapshot:

| | The machine waited | Copied | New | Kept in |
|---|---|---|---|---|
| S0 (all the memory scanned in JavaScript, 64 KiB) | 400 to 1400 ms | 729 | | 7.7 s |
| shell, the first (SIMD scan) | 17 to 68 ms | 891 to 1101 | 803 | 1.4 s |
| shell, an autosave a second after | 1.4 to 1.6 ms | 198 (78 of RAM) | 65 to 73 (86 to 94 KiB) | 0.1 s |
| demo image (48 MiB), Node, every 3 s | 1.3 to 1.8 ms | 158 (42 of RAM) | 40 to 48 (61 to 66 KiB) | 0.05 to 0.15 s |
| demo image, the page, every 5 s | 1.6 to 3.1 ms | 151 | 34 to 50 (51 to 60 KiB) | 0.1 to 0.4 s |
| demo image, the page, the first | 18 ms | 1093 | 794 (3.5 MiB) | 4.9 s |

Where a page's save goes is Turso's wasm build writing to OPFS: 3.5 MB of rows take 6.1 s with its page cache as it
is and 3.1 s with 64 MiB of it (the page sets that), and read back in 34 ms once cached. Hashing (WebCrypto) and
gzip (the streams' own reader and writer, eight at a time) are 0.5 s of the first snapshot. During the first, the
page's main thread stops for up to 1.3 s (3.4 s in one transaction). An autosave writes its manifest whole, 80 KB for
1093 chunks, more than its new chunks: a manifest that lists only what changed is the next saving.

Going on in the page (demo image, a 7 MB file):

| | From | To the machine running |
|---|---|---|
| another snapshot of this page (a timeline's scrub) | the click | 121 to 134 ms (no chunk read from the file; memory put back in 20 to 26 ms) |
| a file fetched from the server (`&pull=1`) | the page opened | 4.3 to 4.6 s to the first output (8.9 s before) |

The fetched file's stages: AgentFS loaded 1.6 s, the file fetched 0.2 to 0.4 s and opened 0.3 to 0.4 s, 793 chunks
read from OPFS 0.8 to 0.9 s and unzipped 0.1 s, the memory put back 0.1 to 0.2 s, the machine's first output 0.4 s
later. What made it faster: the state is opened and read while the module compiles (it waited for the module), the
machine's worker starts before the 32 workers of guest threads, the panel is drawn after, not before, the machine goes
on, the chunks are read 256 a statement (one each before), and memory a new instance has not touched is not zeroed
(only its chunks that are not zeros, by `rt_snapshot_plan`).

A tab closed between two autosaves loses what the machine did since the last one, up to `&autosave` seconds (15 by
default). The snapshot taken when the page is hidden copies in milliseconds, but its write takes 0.1 to 0.4 s, which
a closing tab may not give it.

`tests/run.sh snapshot` checks it: the first snapshot of the shell within 10 MiB gzipped; a shell autosaved every
second for 12 s, at least four autosaves, the last three each copying less than a third of what the first did, the
newest two kept and no chunk stored that no snapshot holds; the run killed between two autosaves, as a closed tab is,
and a second process goes on from the last one, its counter still counting.

## The clock after a snapshot

The machine's clock has two paces (`rt/microvm-x64/apic.c`). Where someone types (`SW_CONSOLE=tty`: a terminal, the
page) it is the host's, and an idle machine waits for its next timer. Fed from a pipe it is virtual: an idle machine
jumps to its next timer at once. Both were kept in the snapshot's memory, with the rest of the runtime's state:
`mc_paced`, set once at the start from the environment, and the console's end of input, set when the pipe that fed it
ended. A snapshot taken by a run fed from a pipe went on in a terminal or the page with the virtual clock: the guest's
uptime ran ahead of the host's by whatever the idle machine could jump. With a shell that sleeps a second at a time,
`/proc/uptime` moved 10159 to 11037 s in 10 s of the host's (three snapshots, one taken in `call_timer_fn`, one at the
halt in `default_idle`, one in busybox); with a program that draws its screen, less.

- **What the snapshot's place has to do with it**: nothing, but a virtual clock's snapshots are taken in timer code
  as often as not (of 11 autosaves of an idle shell, 3 in `hrtimer_interrupt`, `call_timer_fn` and
  `run_timer_softirq`), where a paced machine's are nearly all at the halt (21 of 23 in `default_idle`, 2 in
  `hrtimer_interrupt`). A paced machine went on at the host's pace from either place: 10 resumes, 1.001 to 1.013.
- **The pace is the host's** (`rt_restore`): the environment is read again from the host that goes on
  (`__wasilibc_initialize_environ`), `mc_paced` is decided from it as at the start (`machine_paced`), and the
  console's input is open until that host says it ended. The clock goes on from the machine's time, as before.
  Measured after it: five resumes of a virtual clock's autosaves (two in `run_timer_softirq`, one in
  `hrtimer_interrupt`, one in `default_idle`, one in busybox) ran 1.002 to 1.008 times as fast as the host; two of a
  paced run whose pipe had ended (10199 times before), 1.006 and 1.008.
- **Checked** by `tests/run.sh snapshot`: a machine fed from a pipe that ends autosaves every second; the autosave
  taken in timer code (or the last) goes on with `SW_CONSOLE=tty`, and the guest's uptime over 10 s is within 5 % of
  the host's.

## What it took (S5): the guest's files are AgentFS files

With `SW_9P=<folder>` (and a state file, `SW_STATE`), that folder of the machine's state file is the guest's too: the
machine has a virtio-9p device tagged `state`, and Linux mounts it with `mount -t 9p -o trans=virtio,version=9p2000.L
state /mnt`. What the guest writes there is AgentFS's own rows (`fs_inode`, `fs_dentry`, `fs_data` in 4 KiB chunks,
`fs_symlink`, as its `SPEC.md` and `agentfs-sdk` write them), so the host reads it with AgentFS's tools, and what the
host writes there the guest reads.

- **The kernel** gains `CONFIG_NET_9P`, `CONFIG_NET_9P_VIRTIO` and `CONFIG_9P_FS`, built in.
- **The device** (`rt/microvm-x64/p9.c`): one queue, the tag in its configuration. A request's chain is the
  T-message in the descriptors the device reads and room for the answer in those it writes; Linux's zero-copy reads
  and writes spread a message over more descriptors, and the device reads it as their concatenation.
- **The server** (`web/p9.mjs`, 9P2000.L) runs where the database is, on Node's main thread. The machine's worker
  hands it a whole message (`host_p9`) and waits on a shared word (`Atomics.wait`) until the answer is in memory. A
  JSPI import would have done too, but the wait is simpler, and a page's worker can wait the same way. Every message
  that writes is one transaction. A qid's path is the inode's number.
- **No request is in flight at a snapshot.** The device answers a request inside the guest's write to its notify
  register: `host_p9` returns with the answer before the instruction that rang the device ends. A snapshot is taken
  only at a poll or a halt (S0), so it never falls between a request and its answer, and the queue holds only
  requests already answered.
- **The fids are in the module's memory**: a table of 8192 (`P9Fid`: flags, uid, inode) that the device allocates and
  the server reads and writes. A snapshot holds them with the rest of memory. A run that goes on from it tells the
  host where the table is again (`host_p9_open`, from `rt_restore`), and the guest's open files go on: in
  `tests/run.sh p9` a descriptor opened before the snapshot reads its next line in the second process.
- **The files are not in a snapshot, and an older snapshot sees them as they are now.** A snapshot holds the guest's
  memory, its fids among it, but not the files: they are the user's, and going back to an older memory must not roll
  them back. A machine that goes on from any snapshot finds the share as the file has it then, as a machine whose
  share is on a network finds it after a pause. Linux's v9fs with its default `cache=none` keeps no file's data and
  asks for its attributes each time, so it reads what is there. A fid whose file was removed meanwhile answers
  `ESTALE`. Unkernel does the opposite for its disks (a restore refuses a disk written since): a disk is a block
  device the guest caches, a 9P share is not.

```sh
tools/setup-agentfs.sh cli                               # out/tools/agentfs: AgentFS's command, built from its source
SW_STATE=out/states/linux.db SW_9P=/files SW_CMDLINE="$(cat recipes/linux/cmdline) rdinit=/bin/sh" target/release/pisco run out/images/linux
# / # mount -t devtmpfs dev /dev; mount -t 9p -o trans=virtio,version=9p2000.L state /mnt; echo hi > /mnt/hello
out/tools/agentfs fs out/states/linux.db ls              # (after the run) files, files/hello
out/tools/agentfs fs out/states/linux.db cat /files/hello
```

Measured in Node on this machine (4 cores, shared): writing 16 MiB of zeros to the share takes 2.3 s (7.1 MB/s;
into the guest's tmpfs, 0.12 s), reading them back 0.59 s, and 200 small files are made in 0.39 s, about 2 ms each.
Each 128 KiB write is one message and one transaction of 32 chunk rows. The server was also checked against QEMU's
Linux (the same kernel, `trans=fd` over a second serial port to a TCP socket on the host): the same files, links,
renames, appends, truncation and `df`, in 1505 messages, read back by `agentfs fs <file> cat`.

`tests/run.sh p9` checks it: the guest writes a file, a folder, a symbolic link and a file of 588,895 bytes (larger
than a message), and `agentfs fs <file> cat` reads them out of the state file. A snapshot ends the run while a
descriptor is open on that file and a loop appends a line at a time to another; the host then writes a file into the
state file. In a second process the guest reads the host's file, reads the next line through the descriptor it had
open, and the loop goes on: its file holds 1 to n in order, so no write was lost or made twice across the snapshot.

Not done: the page (its worker answers every 9P message with an error: the server would run on its main thread,
where `web/browser/state.js` keeps the database), extended attributes (none), locks (always granted), and a file the
host writes while the machine runs (the CLI and the run would both have the file open; between runs it works).
Files the guest makes on two replicas of one file that have diverged do not collide: Turso's sync keeps the last
push of each row, so the server numbers a new file's inode and directory entry as `web/state.mjs` numbers its own
(S2), by the hash of the file's path (`freeRowId`; the shared folder and its parents too), not one after another as
AgentFS does. Two devices' new files at different paths are different rows, and both are kept. What is not merged is
one file changed on both: a file made at one path on both devices is the same rows, the last push's, and a file both
write is kept chunk by chunk (4 KiB rows), each the last push's, so it can hold some of each device's writes. A file
renamed on one device and made again at its old path on the other gets the next hash (`<path>#1`) there, and both
are kept.

## Limits

- In the page only programs lifted before it starts run: those of the build, and those an image carries already
  lifted (`[hints.pisco] lifted`, below); in Node any program or library is lifted when its code is first met, static or
  dynamically linked.
- A library's image is taken when its code is first met, with its data as it is then: a library whose data the
  program has written before calling it (no constructor) has another image, and another lift, when that data
  differs.
- Model-specific registers the machine does not know read as 0 where a CPU raises #GP, which some of the kernel's
  `rdmsr_safe` callers would want.
- A store that faults between its read and its write (an add to memory whose page must be copied) reads again after
  the fault; with one CPU and no other task in between, the same.
- On QEMU without the PIT the kernel has no timer interrupt (its emulated CPU has no TSC-deadline timer): `/init`
  ends all the same, but that boot says nothing of the timer the machine will have.
- One CPU. The network only in Node, IPv4 only, and of UDP only DHCP and DNS (unkernel's stack has no more). The
  disk's writes stay in memory: the file it was read from does not change.
- Only what was lifted before the kernel starts can run: here the kernel and busybox.
- Snapshots: none of a machine with a network (its peers' connections are the host's), none after a program was
  lifted while the machine ran (its module is not in the image). A snapshot holds the whole memory but its zeros and,
  after the first, what did not change.

## Progress

| # | Milestone | State |
|---|---|---|
| K0 | the kernel built from a pinned source with our configuration; the lifter reads it and counts what it does not lift; QEMU as the oracle, `/init`'s programs recorded; stacks, memory and hardware measured | done |
| K1 | the machine (`rt/microvm-x64`) on a test kernel of our own: paging, a fault fixed up, the timer, two tasks, a ring-3 task, the serial port, equal under QEMU and PISCO, in Node and Chrome | done |
| K2 | this kernel lifted: its boot log up to `Run /init as init process`, in Node, the same on every run | done |
| K3 | busybox lifted with the kernel: `/init`'s programs print `recipes/linux/traces/programs.txt`, what they print on QEMU | done |
| K4 | a console typed into, in Node and in the page; `pisco build recipes/linux`, two builds the same | done |
| K5 | a virtio disk: formatted, written and read again by `/init` | done |
| K6 | programs at the same addresses, found by the hash of their code pages: busybox and linux-hello | done |
| K7 | signals delivered anywhere (on the way back from a fault or an interrupt); tasks' stacks freed when they end | done |
| K8 | real programs on it: fastfetch, and cowsay on perl, as on QEMU | done |
| K9 | a program in a module of its own: bash (GPL-3.0) beside the kernel, as on QEMU | done |
| K10 | programs lifted when they first run (Node: from the initramfs, cached by sha256) | done |
| K11 | programs lifted from their image in memory: from the disk, a pipe, anywhere | done |
| K12 | a distribution's program, position-independent and dynamically linked: Alpine's busybox on musl's loader | done |
| K13 | libraries: one a program is linked against, one it opens (`dlopen`), each lifted when its code is first met | done |
| K14 | a network: virtio's network device, unkernel's network stack in Node; a lease, a name and a page fetched | done |
| S0 | the machine's state as one file: a running Linux snapshotted into an AgentFS database and gone on from it in another process, Node or the page | done (a proof of concept) |
| S1 | an app's saves in the same file: what a Windows or console app keeps, as AgentFS files under `/saves/<app>/` ([research/game-state.md](research/game-state.md)) | done |
| S2 | the file synced between devices through a Turso sync server: rows numbered by what they are, snapshots a tree of branches, a lease for the handoff, a plain `.db` exported and imported ([research/state-sync.md](research/state-sync.md)) | done (this machine's server; Turso's cloud not checked) |
| S3 | snapshots smaller and in the background: dirty pages marked by the runtime, chunks of 16 KiB, autosaves and their pruning, going back in the page without a reload | done |
| S4 | continue anywhere: the state panel, a dropped `.db`, Teleport (a link and its QR code), the timeline, autosave; `pisco run --state`, `pisco state` | done |
| S5 | the guest's files are AgentFS files: a folder of the state file over virtio-9p, open files kept across a snapshot | done (Node) |
| S6 | the demo image: the same kernel, a busybox of 49 applets and sprout, a garden, in 48 MiB of RAM; a 9.5 MB module in brotli | done |
