// SPDX-License-Identifier: GPL-2.0-or-later
// fnv [MiB]: tools/tabc-poc/bench.c's FNV-1a over a buffer filled with i*131, alone; prints the hash and the time.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
__attribute__((noinline)) static uint64_t fnv(const uint8_t *d, size_t n) {
  uint64_t h = 0xcbf29ce484222325ull; for (size_t i = 0; i < n; i++) { h ^= d[i]; h *= 0x100000001b3ull; } return h;
}
int main(int argc, char **argv) {
  size_t n = (size_t)(argc > 1 ? atoi(argv[1]) : 64) << 20;
  uint8_t *b = malloc(n); if (!b) return 98;
  struct timespec t0, t1, t2; clock_gettime(CLOCK_MONOTONIC, &t0);
  for (size_t i = 0; i < n; i++) b[i] = (uint8_t)(i * 131);
  clock_gettime(CLOCK_MONOTONIC, &t1); uint64_t h = fnv(b, n); clock_gettime(CLOCK_MONOTONIC, &t2);
  printf("%zu MiB fill %ld ms fnv %ld ms hash %016llx\n", n >> 20, (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000),
         (long)((t2.tv_sec - t1.tv_sec) * 1000 + (t2.tv_nsec - t1.tv_nsec) / 1000000), (unsigned long long)h);
  return 0;
}
