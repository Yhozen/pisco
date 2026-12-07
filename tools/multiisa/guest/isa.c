/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 Gabriel Perez <gabriel@garox.org> */
/*
 * isa: says which CPU it was built for and what the kernel told it, built
 * once per ISA from this one file (tools/multiisa/guest/build.sh).
 *   isa            one line: the ISA it was compiled for, uname -m, pid
 *   isa filter     a filter for a pipe: prefixes each line it reads
 *   isa cpuinfo    the first lines of /proc/cpuinfo as this task sees it
 */
#include <stdio.h>
#include <string.h>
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
