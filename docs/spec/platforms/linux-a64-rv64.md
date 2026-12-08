# The Linux platforms on other CPUs: `linux-a64`, `linux-rv64`

Experimental. `base/linux-a64` runs statically linked AArch64 Linux programs and `base/linux-rv64` statically linked
RV64GC ones, at their system calls (the generic table of `asm-generic/unistd.h`, [rt/linux-generic](../../../rt/linux-generic/)).
The lifter knows the program's CPU from its ELF header and uses its AArch64 or RV64 front end; the runtime is the
base's own ([rt/linux-a64](../../../rt/linux-a64/), [rt/linux-rv64](../../../rt/linux-rv64/)), none of the x86 one.

## `[run]`

As [linux-x64](linux-x64.md#run): `exe` and `args`; no `display`.

## The drive

As [linux-x64](linux-x64.md#the-drive), with one program: the app's `exe`. An `execve` is not answered.

## What is particular

- The program's memory is one array in the module's data: 128 MiB unless the build says otherwise (`pisco`'s
  `tools/build-app.sh`: `A_MEM_MB`, `RV_MEM_MB`). Its stack is the top 4 MiB; a quarter of the rest below it is the
  `brk` heap and the other three quarters `mmap`'s, which `munmap` does not give back.
- Files, the clock and the random source are WASI preview 1's (wasi-libc), including `fd_renumber`. `pisco`'s Node
  and browser hosts do not give everything such a module imports, nor the memory it starts with: today it runs under
  a WASI host of its own, such as the multi-ISA demo's ([tools/multiisa/](../../../tools/multiisa/README.md)).
- Signals are not delivered: `rt_sigaction` keeps nothing and answers with an empty old action.
