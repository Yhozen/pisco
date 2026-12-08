// The generic-table Linux system calls on WASI, shared by base/linux-a64 and base/linux-rv64 (generic.h).
// Moved from rt/linux-a64/sys.c (a2c's runtime), which had the fixes rt/linux-rv64/sys.c lacked: errno
// values translated from WASI's numbers to Linux's, dup3, and a closed fd 0-2 taken again by the next open.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "generic.h"
#include <errno.h>
#include <wasi/api.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;
typedef u16 u16_ua __attribute__((aligned(1))); typedef u64 u64_ua __attribute__((aligned(1)));
#define LD(t, a) (*(t##_ua *)(G + (u32)(a)))
#define STACK (4u << 20)
static u64 brk_start, brk_cur, brk_max, mmap_cur, mem_top;
static char *cstr(u64 a) { return (char *)G + (u32)a; }
// wasi-libc's errno values are WASI's, not Linux's: the guest's libc wants Linux numbers
static i64 lx(int e) {
	switch (e) {
	case EPERM: return 1; case ENOENT: return 2; case ESRCH: return 3; case EINTR: return 4; case EIO: return 5;
	case ENXIO: return 6; case E2BIG: return 7; case ENOEXEC: return 8; case EBADF: return 9; case ECHILD: return 10;
	case EAGAIN: return 11; case ENOMEM: return 12; case EACCES: return 13; case EFAULT: return 14; case EBUSY: return 16;
	case EEXIST: return 17; case EXDEV: return 18; case ENODEV: return 19; case ENOTDIR: return 20; case EISDIR: return 21;
	case EINVAL: return 22; case ENFILE: return 23; case EMFILE: return 24; case ENOTTY: return 25; case ETXTBSY: return 26;
	case EFBIG: return 27; case ENOSPC: return 28; case ESPIPE: return 29; case EROFS: return 30; case EMLINK: return 31;
	case EPIPE: return 32; case EDOM: return 33; case ERANGE: return 34; case EDEADLK: return 35; case ENAMETOOLONG: return 36;
	case ENOLCK: return 37; case ENOSYS: return 38; case ENOTEMPTY: return 39; case ELOOP: return 40; case EOVERFLOW: return 75;
	case ENOTSOCK: return 88; case ENOTSUP: return 95; case ECONNREFUSED: return 111;
	default: return 5;
	}
}
static i64 err(void) { return -lx(errno); }
static void put_stat(u64 a, struct stat *s) {
	u8 *p = G + (u32)a; memset(p, 0, 128);
	*(u64 *)(p + 0) = s->st_dev; *(u64 *)(p + 8) = s->st_ino; *(u32 *)(p + 16) = s->st_mode; *(u32 *)(p + 20) = s->st_nlink;
	*(i64 *)(p + 48) = s->st_size; *(i32 *)(p + 56) = 4096; *(i64 *)(p + 64) = (s->st_size + 511) / 512;
	*(i64 *)(p + 72) = s->st_atim.tv_sec; *(i64 *)(p + 80) = s->st_atim.tv_nsec;
	*(i64 *)(p + 88) = s->st_mtim.tv_sec; *(i64 *)(p + 96) = s->st_mtim.tv_nsec;
	*(i64 *)(p + 104) = s->st_ctim.tv_sec; *(i64 *)(p + 112) = s->st_ctim.tv_nsec;
}
// (O_DIRECTORY is the one flag here whose value differs: 040000 on aarch64, where 0200000 is O_DIRECT; 0200000 on
// riscv64 and the other generic-table ISAs)
static int oflags(const struct lg_isa *isa, u64 f) {
	int o = (f & 3) == 0 ? O_RDONLY : (f & 3) == 1 ? O_WRONLY : O_RDWR;
	if (f & 0100) o |= O_CREAT; if (f & 01000) o |= O_TRUNC; if (f & 02000) o |= O_APPEND; if (f & 0200) o |= O_EXCL;
	if (f & (strcmp(isa->machine, "aarch64") ? 0200000 : 040000)) o |= O_DIRECTORY;
	return o;
}
// pread without WASI's fd_pread (pisco's hosts have none): the offset moved and put back
static ssize_t pread_(int fd, void *b, size_t n, off_t at) {
	off_t was = lseek(fd, 0, SEEK_CUR);
	if (was < 0 || lseek(fd, at, SEEK_SET) < 0) return -1;
	ssize_t r = read(fd, b, n); int e = errno;
	lseek(fd, was, SEEK_SET); errno = e;
	return r;
}
// a clock id (linux/time.h) as one WASI has: 1 the realtime ones, 0 the others (monotonic); -1 an id Linux has not
static int clock_of(u64 id) {
	if ((i32)id < 0) return 0;   // a process's or a thread's CPU clock
	switch (id) { case 0: case 5: case 8: case 11: return 1; case 1: case 2: case 3: case 4: case 6: case 7: case 9: return 0; }
	return -1;
}
#define WCLOCK(k) ((k) ? CLOCK_REALTIME : CLOCK_MONOTONIC)
static u64 mmap_alloc(u64 len) {
	len = (len + 4095) & ~4095ull;
	if (mmap_cur + len > mem_top) return 0;
	u64 a = mmap_cur; mmap_cur += len; return a;
}
static int std_closed; // fds 0-2 the program closed (kept open underneath)
static u64 sys1(const struct lg_isa *isa, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, int *exit_code) {
	switch (n) {
	case 63: { ssize_t r = read((int)a0, G + (u32)a1, a2); return r < 0 ? err() : r; }
	case 64: { ssize_t r = write((int)a0, G + (u32)a1, a2); return r < 0 ? err() : r; }
	case 65: case 66: { // readv, writev
		i64 t = 0;
		for (u64 i = 0; i < a2; i++) {
			u64 b = LD(u64, a1 + 16 * i), l = LD(u64, a1 + 16 * i + 8);
			if (!l) continue;
			ssize_t r = n == 65 ? read((int)a0, G + (u32)b, l) : write((int)a0, G + (u32)b, l);
			if (r < 0) return t ? t : err();
			t += r; if ((u64)r < l) break;
		}
		return t;
	}
	case 67: { ssize_t r = pread_((int)a0, G + (u32)a1, a2, a3); return r < 0 ? err() : r; }
	case 56: { // openat; a program that closed fd 0-2 expects the next open to take the lowest one
		int fd = open(cstr(a1), oflags(isa, a2), (int)a3);
		if (fd < 0) return err();
		for (int k = 0; k < 3; k++)
			if (std_closed & (1 << k)) { if (__wasi_fd_renumber(fd, k)) break; std_closed &= ~(1 << k); return k; }
		return fd; }
	case 57: if ((int)a0 > 2) return close((int)a0) < 0 ? err() : 0; std_closed |= 1 << (int)a0; return 0;
	case 62: { off_t r = lseek((int)a0, (off_t)a1, (int)a2); return r < 0 ? err() : r; }
	case 80: { struct stat s; if (fstat((int)a0, &s) < 0) return err(); put_stat(a1, &s); return 0; }
	case 79: { struct stat s; int r = (a3 & 0x1000) && !*cstr(a1) ? fstat((int)a0, &s) : stat(cstr(a1), &s); if (r < 0) return err(); put_stat(a2, &s); return 0; }
	case 48: return access(cstr(a1), (int)a2) < 0 ? err() : 0;
	case 78: return -lx(ENOENT); // readlinkat
	case 17: { if (a1 < 2) return -lx(ERANGE); strcpy(cstr(a0), "/"); return 2; } // getcwd: the length, with its NUL
	case 29: // ioctl: TIOCGWINSZ on a terminal
		if (a1 == 0x5413 && isatty((int)a0)) { memset(G + (u32)a2, 0, 8); LD(u16, a2) = 24; LD(u16, a2 + 2) = 80; return 0; }
		return -lx(ENOTTY);
	case 25: // fcntl: WASI has no dup (F_DUPFD, F_DUPFD_CLOEXEC); the rest are taken and change nothing
		return a1 == 0 || a1 == 1030 ? -lx(EINVAL) : 0;
	case 24: { // dup3: WASI has no dup; fd_renumber moves the descriptor (what busybox's xmove_fd wants)
		if (a0 == a1) return -lx(EINVAL);
		return __wasi_fd_renumber((int)a0, (int)a1) ? -lx(EBADF) : (i64)a1; }
	case 93: case 94: *exit_code = (int)(a0 & 0xff); return a0 & 0xff;
	case 96: return 1; case 99: return 0; case 124: return 0;
	case 129: case 130: case 131: *exit_code = 128 + 6; return 0; // kill/tkill/tgkill (abort)
	case 132: if (a1) { memset(G + (u32)a1, 0, 24); LD(u64, a1 + 8) = 2; } return 0; // sigaltstack: none (SS_DISABLE)
	// rt_sigaction, rt_sigprocmask: nothing is delivered; the old action (SIG_DFL, with sa_restorer on aarch64) and the
	// old mask are empty
	case 134: if (a2) memset(G + (u32)a2, 0, 16 + (strcmp(isa->machine, "aarch64") ? 0 : 8) + (a3 ? a3 : 8)); return 0;
	case 135: if (a2) memset(G + (u32)a2, 0, a3 ? a3 : 8); return 0;
	case 172: case 173: case 178: return 1;
	case 174: case 175: case 176: case 177: return 0;
	case 160: { char *u = cstr(a0); memset(u, 0, 65 * 6); strcpy(u, "Linux"); strcpy(u + 65, isa->name); strcpy(u + 130, "6.0.0"); strcpy(u + 195, "#1"); strcpy(u + 260, isa->machine); return 0; }
	case 113: case 114: { // clock_gettime, clock_getres
		int k = clock_of(a0); if (k < 0) return -lx(EINVAL);
		struct timespec t; clock_gettime(WCLOCK(k), &t);
		if (n == 114) { t.tv_sec = 0; t.tv_nsec = 1; }
		if (a1) { LD(u64, a1) = t.tv_sec; LD(u64, a1 + 8) = t.tv_nsec; }
		return 0;
	}
	case 169: { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); if (a0) { LD(u64, a0) = t.tv_sec; LD(u64, a0 + 8) = t.tv_nsec / 1000; } return 0; }
	case 101: case 115: { // nanosleep, clock_nanosleep (TIMER_ABSTIME: until the clock says that time)
		u64 r = n == 101 ? a0 : a2; struct timespec t = { (time_t)LD(u64, r), (long)LD(u64, r + 8) };
		if (n == 115) {
			int k = clock_of(a0); if (k < 0) return -lx(EINVAL);
			if (a1 & 1) {
				struct timespec now; clock_gettime(WCLOCK(k), &now);
				i64 ns = (i64)(t.tv_sec - now.tv_sec) * 1000000000 + (t.tv_nsec - now.tv_nsec);
				if (ns <= 0) return 0;
				t.tv_sec = ns / 1000000000; t.tv_nsec = ns % 1000000000;
			}
		}
		nanosleep(&t, 0); return 0; }
	case 214: // brk
		if (a0 >= brk_start && a0 <= brk_max) { if (a0 > brk_cur) memset(G + (u32)brk_cur, 0, a0 - brk_cur); brk_cur = a0; }
		return brk_cur;
	case 222: { // mmap
		u64 len = (a1 + 4095) & ~4095ull, a;
		if (a3 & 0x10) a = a0; else if (!(a = mmap_alloc(len))) return -lx(ENOMEM);
		memset(G + (u32)a, 0, len);
		if (!(a3 & 0x20) && (int)a4 >= 0) { if (pread_((int)a4, G + (u32)a, a1, a5) < 0) return err(); }
		return a;
	}
	case 215: case 226: case 233: return 0; // munmap, mprotect, madvise
	case 216: return -lx(ENOMEM); // mremap: musl copies instead
	case 261: return -lx(ENOSYS);
	case 278: { for (u64 i = 0; i < a1; i++) G[(u32)(a0 + i)] = (u8)rand(); return a1; }
	case 291: return -lx(ENOSYS); // statx: musl falls back to fstatat
	case 34: return mkdir(cstr(a1), (int)a2) < 0 ? err() : 0;
	case 35: return ((a2 & 0x200) ? rmdir(cstr(a1)) : unlink(cstr(a1))) < 0 ? err() : 0;
	case 38: return rename(cstr(a1), cstr(a3)) < 0 ? err() : 0; // renameat (aarch64 has it; riscv64 has only renameat2)
	case 276: if (a4) return -lx(EINVAL); return rename(cstr(a1), cstr(a3)) < 0 ? err() : 0; // renameat2, no flags
	}
	if (isa->trace && getenv(isa->trace)) fprintf(stderr, "%s: syscall %llu not handled\n", isa->name, (unsigned long long)n);
	return -lx(ENOSYS);
}


static int trace_sys = -1;
u64 lg_sys(const struct lg_isa *isa, u64 n, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4, u64 a5, int *exit_code) {
	*exit_code = -1;
	if (trace_sys < 0) trace_sys = isa->trace && getenv(isa->trace) != 0;
	u64 r = sys1(isa, n, a0, a1, a2, a3, a4, a5, exit_code);
	if (trace_sys) fprintf(stderr, "%s: syscall %llu (%#llx, %#llx, %#llx) = %lld\n", isa->name, (unsigned long long)n, (unsigned long long)a0,
		(unsigned long long)a1, (unsigned long long)a2, (long long)r);
	return r;
}

u64 lg_start(const struct lg_isa *isa, int argc, char **argv, const struct lg_seg *segs, int nsegs, u64 entry, u64 phdr, int phnum, int phent) {
	u64 top = 0;
	mem_top = isa->mem - STACK;
	for (int i = 0; i < nsegs; i++) {
		const struct lg_seg *s = &segs[i];
		if (s->va + s->memsz > mem_top) { fprintf(stderr, "%s: segment above the memory (%#llx)\n", isa->name, (unsigned long long)s->va); exit(127); }
		memcpy(G + s->va, s->data, s->filesz);
		if (s->va + s->memsz > top) top = s->va + s->memsz;
	}
	brk_start = brk_cur = (top + 4095) & ~4095ull;
	brk_max = brk_start + (mem_top - brk_start) / 4;
	mmap_cur = brk_max;
	// the initial stack: argc, argv, envp (empty), auxv; strings and AT_RANDOM above them
	u64 sp = isa->mem - 4096;
	u64 strs[64]; int n = argc < 64 ? argc : 64;
	for (int i = n - 1; i >= 0; i--) { size_t l = strlen(argv[i]) + 1; sp -= l; memcpy(G + sp, argv[i], l); strs[i] = sp; }
	sp -= 16; u64 rnd = sp; for (int i = 0; i < 16; i++) G[sp + i] = (u8)(i * 37 + 11);
	sp &= ~15ull;
	u64 aux[][2] = { { 3, phdr }, { 4, (u64)phent }, { 5, (u64)phnum }, { 6, 4096 }, { 9, entry }, { 25, rnd },
		{ 11, 0 }, { 12, 0 }, { 13, 0 }, { 14, 0 }, { 23, 0 }, { 0, 0 } };
	int words = 1 + n + 1 + 1 + 2 * (int)(sizeof aux / sizeof aux[0]);
	sp -= 8 * words; sp &= ~15ull;
	u64 p = sp;
	LD(u64, p) = n; p += 8;
	for (int i = 0; i < n; i++) { LD(u64, p) = strs[i]; p += 8; }
	LD(u64, p) = 0; p += 8; LD(u64, p) = 0; p += 8;
	for (size_t i = 0; i < sizeof aux / sizeof aux[0]; i++) { LD(u64, p) = aux[i][0]; LD(u64, p + 8) = aux[i][1]; p += 16; }
	return sp;
}
