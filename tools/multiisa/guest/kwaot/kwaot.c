// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// /usr/lib/kw/kwaot ELF MODULE ARGV0 [ARG...]: what the guest kernel's kwaot
// binfmt (arch/wasm/kernel/kwaot.c in unkernel) runs when a program has an
// ahead-of-time translation in /var/cache/kwaot. Sets SW_EXE=ELF (pisco's
// runtime reads the program's segments from it; a2c and rv2c modules ignore
// it) and execs MODULE, which binfmt_misc hands to kwwasi, so the
// translation runs on the host's wasm engine as this process.
// KWAOT_TRACE=1 says which module runs, on stderr.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc < 4) {
		fputs("usage: kwaot ELF MODULE ARGV0 [ARG...]\n", stderr);
		return 2;
	}
	setenv("SW_EXE", argv[1], 1);
	const char *t = getenv("KWAOT_TRACE");
	if (t && *t && strcmp(t, "0"))
		fprintf(stderr, "kwaot: %s -> %s\n", argv[1], argv[2]);
	execv(argv[2], argv + 3);
	perror(argv[2]);
	return 127;
}
