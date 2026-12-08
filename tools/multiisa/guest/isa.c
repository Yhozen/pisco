/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 Gabriel Perez <gabriel@garox.org> */
/*
 * isa: says which CPU it was built for and what the kernel told it, built
 * once per ISA from this one file (tools/multiisa/guest/build.sh).
 *   isa            one line: the ISA it was compiled for, uname -m, pid
 *   isa filter     a filter for a pipe: prefixes each line it reads
 *   isa cpuinfo    the first lines of /proc/cpuinfo as this task sees it
 *   isa sum [n]    sum(1..n) (default 200000) in a loop, timed with
 *                  CLOCK_MONOTONIC: the loop of ClairLabs' video, to compare
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/utsname.h>
#include <unistd.h>

#if defined(__x86_64__)
#define BUILT "x86_64"
#elif defined(__i386__)
#define BUILT "i386"
#elif defined(__aarch64__)
#define BUILT "aarch64"
#elif defined(__riscv) && __riscv_xlen == 64
#define BUILT "riscv64"
#else
#define BUILT "unknown"
#endif

int main(int argc, char **argv)
{
	struct utsname u;
	char line[4096];

	uname(&u);
	if (argc > 1 && !strcmp(argv[1], "filter")) {
		while (fgets(line, sizeof line, stdin))
			printf("[%s pid %d] %s", BUILT, (int)getpid(), line);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "sum")) {
		long n = argc > 2 ? atol(argv[2]) : 200000;
		long long s = 0;	/* (64-bit on i386 too) */
		struct timespec a, b;

		clock_gettime(CLOCK_MONOTONIC, &a);
		for (long i = 1; i <= n; i++) {
			s += i;
			/* a real loop: no closed form, no vectorising; s stays in a register */
			__asm__ volatile("" : "+r"(s));
		}
		clock_gettime(CLOCK_MONOTONIC, &b);
		printf("%-7s (uname -m %s) sum(1..%ld) = %lld in %.3f ms\n", BUILT, u.machine, n, s,
		       (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "cpuinfo")) {
		FILE *f = fopen("/proc/cpuinfo", "r");
		int n = 0;

		if (!f)
			return 1;
		while (n < 4 && fgets(line, sizeof line, f)) {
			if (line[0] == '\n')
				break;
			if (strlen(line) > 72)
				strcpy(line + 68, "...\n");
			printf("[%s] %s", BUILT, line);
			n++;
		}
		fclose(f);
		return 0;
	}
	printf("compiled for %-8s  uname -m: %-8s  pid %d  sizeof(long)=%zu\n",
	       BUILT, u.machine, (int)getpid(), sizeof(long));
	return 0;
}
