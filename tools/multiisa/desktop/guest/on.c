// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// The desktop's guest helper, one static setuid program under two names:
//   on ISA [CMD [ARGS...]]   run CMD (a login shell) in ISA's root: aarch64 is the image's root, the others are whole
//                            Alpine roots under /isa. The kernel, /home, /tmp, /run, /dev and /proc are the same for all.
//   conninfo N               the program behind the Wayland connection N, as one line of JSON for the page: its pid from the
//                            relay's log (wland-patches), its ISA from the ELF header of the file it runs.
#define _GNU_SOURCE
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RELAY_LOG "/run/user/1000/wlandr.log"
#define DIRECT_LOG "/run/user/1000/wlandr-direct.log"

static int die(const char *what) { fprintf(stderr, "on: %s: %s\n", what, strerror(errno)); return 126; }

static const char *machine(int m) {
	switch (m) {
	case EM_X86_64: return "x86_64";
	case EM_386: return "i386";
	case EM_AARCH64: return "aarch64";
	case EM_RISCV: return "riscv64";
	}
	return "unknown";
}

static void json(const char *s) {
	putchar('"');
	for (; *s; s++)
		if ((unsigned char)*s < 32) printf("\\u%04x", *s);
		else { if (*s == '"' || *s == '\\') putchar('\\'); putchar(*s); }
	putchar('"');
}

static int conninfo(const char *n, const char *log) {
	char line[512], want[64], path[64], exe[256] = "", comm[64] = "", engine[64] = "", start[32] = "";
	int pid = 0;
	// (it needs no more than its caller has: the page runs it as root)
	if (setresgid(getgid(), getgid(), getgid()) || setresuid(getuid(), getuid(), getuid())) return die("dropping root");
	FILE *f = fopen(log, "r");
	if (!f) return die(log);
	snprintf(want, sizeof want, "app conn %d attached pid ", atoi(n));
	while (fgets(line, sizeof line, f)) {
		char *p = strstr(line, want);
		if (p) pid = atoi(p + strlen(want));
	}
	fclose(f);
	if (!pid) { fprintf(stderr, "conninfo: no connection %s in the relay's log\n", n); return 1; }
	Elf64_Ehdr eh = {0};
	snprintf(path, sizeof path, "/proc/%d/exe", pid);
	int fd = open(path, O_RDONLY);
	if (fd < 0 || read(fd, &eh, 20) < 20) return die(path);
	close(fd);
	ssize_t k = readlink(path, exe, sizeof exe - 1);
	if (k > 0) exe[k] = 0;
	snprintf(path, sizeof path, "/proc/%d/comm", pid);
	if ((f = fopen(path, "r"))) { if (fgets(comm, sizeof comm, f)) comm[strcspn(comm, "\n")] = 0; fclose(f); }
	// A window that shows another program's picture (doomwin with a lifted Doom) says whose: MULTIISA_WINDOW=<isa>[ aot]
	snprintf(path, sizeof path, "/proc/%d/environ", pid);
	if ((f = fopen(path, "r"))) {
		static char v[4096];
		size_t len = 0;
		int c;
		while ((c = fgetc(f)) != EOF) {
			if (c) { if (len < sizeof v - 1) v[len++] = c; continue; }
			v[len] = 0; len = 0;
			if (!strncmp(v, "MULTIISA_WINDOW=", 16)) snprintf(engine, sizeof engine, "%s", v + 16);
			// The page's own number for the start this window comes of (web/main.ts).
			if (!strncmp(v, "MULTIISA_START=", 15)) snprintf(start, sizeof start, "%s", v + 15);
		}
		fclose(f);
	}
	printf("{\"pid\":%d,\"isa\":", pid);
	json(machine(eh.e_machine));
	printf(",\"comm\":"); json(comm);
	printf(",\"exe\":"); json(exe);
	printf(",\"window\":"); json(engine);
	printf(",\"start\":"); json(start);
	puts("}");
	return 0;
}

int main(int argc, char **argv) {
	const char *name = strrchr(argv[0], '/');
	name = name ? name + 1 : argv[0];
	if (!strcmp(name, "conninfo")) return argc >= 2 ? conninfo(argv[1], argc > 2 ? DIRECT_LOG : RELAY_LOG) : 2;
	if (argc < 2 || (strcmp(argv[1], "aarch64") && strcmp(argv[1], "x86_64") && strcmp(argv[1], "riscv64"))) {
		fputs("usage: on x86_64|aarch64|riscv64 [CMD [ARGS...]]\n", stderr);
		return 2;
	}
	char cwd[4096], root[32];
	if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "/");
	uid_t uid = getuid();
	gid_t gid = getgid();
	// From inside any of the roots: the image's root is init's.
	if (chdir("/proc/1/root") || chroot(".")) return die("the image's root");
	snprintf(root, sizeof root, "/isa/%s", argv[1]);
	if (strcmp(argv[1], "aarch64") && (chroot(root) || chdir("/"))) return die(root);
	if (setresgid(gid, gid, gid) || setresuid(uid, uid, uid)) return die("dropping root");
	if (chdir(cwd) && chdir(getenv("HOME") ? getenv("HOME") : "/") && chdir("/")) return die("chdir");
	setenv("MULTIISA", argv[1], 1);
	setenv("PATH", "/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin", 1);
	char *sh[] = {"-sh", 0};
	if (argc < 3) execv("/bin/sh", sh);
	else execvp(argv[2], argv + 2);
	return die(argc < 3 ? "/bin/sh" : argv[2]) + (errno == ENOENT);
}
