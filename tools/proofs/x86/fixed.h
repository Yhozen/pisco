// SPDX-License-Identifier: GPL-2.0-or-later
// tools/proofs/x86/fixed.h: memory at the fixed addresses the 32-bit cases are made for (native32.c, seq32.c; Linux).
//
// Linux puts a program's heap at a random place above its data, a newer kernel anywhere in the next 1 GiB: now and then
// that is where the code goes (seq32 once found the heap at 0x200d9000, and the code is at 0x20001000). So the program
// starts itself again once with its addresses not random (ADDR_NO_RANDOMIZE), and the heap is right after the data.
#ifndef PISCO_PROOFS_FIXED_H
#define PISCO_PROOFS_FIXED_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/personality.h>
#include <unistd.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000   // (Linux 4.17; an older C library does not name it)
#endif

// first in main. Where the system refuses (a container may), the program goes on with random addresses
static void fixed_addresses(char **argv) {
  int p = personality(0xffffffff);
  if (p == -1 || (p & ADDR_NO_RANDOMIZE) || personality((unsigned long)p | ADDR_NO_RANDOMIZE) == -1) return;
  if (!((p = personality(0xffffffff)) != -1 && (p & ADDR_NO_RANDOMIZE))) return;   // (else it would start for ever)
  execv("/proc/self/exe", argv);
}

// `size` bytes at `at`, or 0: then this process's mappings are printed, and last the ones in the way
static uint8_t *fixed_map(const char *program, const char *what, uint32_t at, size_t size, int prot) {
  void *got = mmap((void *)(uintptr_t)at, size, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (got == (void *)(uintptr_t)at) return got;
  if (got == MAP_FAILED) perror("mmap"); else munmap(got, size);   // (a kernel without the flag puts it elsewhere)
  char line[512]; FILE *maps = fopen("/proc/self/maps", "r");
  int p = personality(0xffffffff);
  fprintf(stderr, "%s: cannot map %s, %zu bytes at 0x%x; this process's addresses are %s, its mappings:\n", program, what, size, at, p != -1 && (p & ADDR_NO_RANDOMIZE) ? "not random" : "random");
  for (int pass = 0; maps && pass < 2; pass++) {
    for (rewind(maps); fgets(line, sizeof line, maps);) {
      unsigned long long a, b;
      if (!pass) fprintf(stderr, "  %s", line);
      else if (sscanf(line, "%llx-%llx", &a, &b) == 2 && a < (unsigned long long)at + size && b > at) fprintf(stderr, "%s: in the way of %s: %s", program, what, line);
    }
  }
  if (maps) fclose(maps);
  return 0;
}
#endif
