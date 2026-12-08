// The Linux user ABI of the generic system call table (asm-generic/unistd.h: aarch64, riscv64, ...) on top of
// WASI (wasi-libc), shared by base/linux-a64 and base/linux-rv64: the system calls by number, the ELF image's
// segments loaded into G and the initial stack. The per-ISA runtimes keep their registers, traps and how a
// program exits.
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef LINUX_GENERIC_H
#define LINUX_GENERIC_H
#include <stdint.h>
// the guest's memory: one array, addresses are offsets into it (u32)
extern uint8_t G[];
// a loadable segment as the lifter writes it (rv_seg / a_seg have this layout)
struct lg_seg { uint64_t va; const unsigned char *data; uint64_t filesz, memsz; };
// what the per-ISA runtime tells the shared one
struct lg_isa {
	const char *name;     // in messages and uname's nodename ("a2c", "rv2c")
	const char *machine;  // uname's machine ("aarch64", "riscv64")
	const char *trace;    // the environment variable that traces system calls (or 0)
	uint64_t mem;         // the size of G
};
// a system call; *exit_code >= 0 when the program asked to exit (exit, exit_group, kill of itself)
uint64_t lg_sys(const struct lg_isa *isa, uint64_t n, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, int *exit_code);
// load the segments, set up brk and mmap, build argc/argv/envp/auxv; returns the initial stack pointer
uint64_t lg_start(const struct lg_isa *isa, int argc, char **argv, const struct lg_seg *segs, int nsegs, uint64_t entry, uint64_t phdr, int phnum, int phent);
#endif
