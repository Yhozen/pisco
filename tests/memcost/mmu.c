// SPDX-License-Identifier: GPL-2.0-or-later
// mmu.c: what the host's own page tables charge for the two things a software page table and dirty marks would
// give the lifted code (docs/research/memory-costs.md). Native Linux, what a native host could do to a wasm
// linear memory it maps itself; nothing here is available to a browser page.
//   cc -O2 tests/memcost/mmu.c -o out/memcost/mmu && out/memcost/mmu
// 1. aliasing: two addresses of one region share pages (memfd mapped twice); loads through either cost the same.
// 2. dirty pages, three ways, on a 1 GiB region of which a "frame" writes K pages:
//    a. mprotect + SIGSEGV: the region is made read-only, the handler notes the page and makes it writable;
//    b. soft-dirty: /proc/self/clear_refs, then the pages' bits read from /proc/self/pagemap;
//    c. userfaultfd write-protect in async mode + PAGEMAP_SCAN (Linux 6.7): one ioctl returns the written
//       ranges and protects them again. No signal, no handler.
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/userfaultfd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#define SIZE (1ull << 30)
#define PAGE 4096ull
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static uint8_t *region; static uint8_t *seen; static uint64_t faults;
static void on_segv(int sig, siginfo_t *si, void *ctx) {
  uint64_t page = ((uint8_t *)si->si_addr - region) / PAGE;
  if ((uint8_t *)si->si_addr < region || page >= SIZE / PAGE) _exit(3);
  seen[page] = 1; faults++; if (mprotect(region + page * PAGE, PAGE, PROT_READ | PROT_WRITE)) _exit(4);
}
// a frame's writes: K pages spread over the region, one 8-byte store each
static void frame(uint64_t k, uint64_t salt) { uint64_t step = SIZE / PAGE / k; for (uint64_t i = 0; i < k; i++) *(uint64_t *)(region + (i * step + salt % step) * PAGE + 64) = i + salt; }
static double best(double *t, int n) { double b = t[0]; for (int i = 1; i < n; i++) if (t[i] < b) b = t[i]; return b; }

int main(void) {
  // ---- 1. aliasing ----
  int fd = memfd_create("guest", 0); ftruncate(fd, 64 << 20);
  uint8_t *base = mmap(0, 256 << 20, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);   // the "linear memory"
  uint8_t *a = mmap(base, 64 << 20, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
  uint8_t *b = mmap(base + (128 << 20), 64 << 20, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
  for (uint64_t i = 0; i < 64 << 20; i += 8) *(uint64_t *)(a + i) = i * 0x9E3779B97F4A7C15ull;
  double ta[5], tb[5]; uint64_t sa = 0, sb = 0;
  for (int r = 0; r < 5; r++) {
    double t = now(); uint64_t x = 1; for (int i = 0; i < 20000000; i++) { x = *(uint64_t *)(a + ((x * 2654435761u) & ((64 << 20) - 8) & ~7ull)) ^ i; } sa = x; ta[r] = now() - t;
    t = now(); x = 1; for (int i = 0; i < 20000000; i++) { x = *(uint64_t *)(b + ((x * 2654435761u) & ((64 << 20) - 8) & ~7ull)) ^ i; } sb = x; tb[r] = now() - t; }
  printf("aliasing: 20M dependent loads through the first mapping %.0f ms, through its alias %.0f ms (%s)\n", best(ta, 5), best(tb, 5), sa == sb ? "same bytes" : "DIFFERENT");
  munmap(base, 256 << 20); close(fd);

  // ---- 2. dirty pages ----
  region = mmap(0, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  seen = calloc(SIZE / PAGE, 1);
  for (uint64_t i = 0; i < SIZE; i += PAGE) region[i] = 1;   // every page present, as a title's committed memory is
  static const uint64_t KS[] = {100, 1000, 10000, 100000}; enum { NK = 4, FR = 8 };
  double plain[NK], t[FR];
  for (int ki = 0; ki < NK; ki++) { for (int f = 0; f < FR; f++) { double s = now(); frame(KS[ki], f); t[f] = now() - s; } plain[ki] = best(t, FR); }
  printf("dirty pages of a 1 GiB region, ms a frame (arming, the frame's writes, collecting), K pages written:\n%-34s", "");
  for (int ki = 0; ki < NK; ki++) printf("%10llu", (unsigned long long)KS[ki]); printf("\n%-34s", "no tracking");
  for (int ki = 0; ki < NK; ki++) printf("%10.3f", plain[ki]); printf("\n");

  // a. mprotect + SIGSEGV
  struct sigaction sa_ = {0}; sa_.sa_sigaction = on_segv; sa_.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &sa_, 0);
  printf("%-34s", "mprotect + SIGSEGV");
  for (int ki = 0; ki < NK; ki++) { uint64_t found = 0;
    // each page made writable on its own splits the mapping in two: the kernel's limit (vm.max_map_count, 65,530
    // by default) is reached at about 32,000 scattered pages a frame, and the next mprotect fails
    if (KS[ki] > 30000) { printf("%10s", "no (maps)"); continue; }
    for (int f = 0; f < FR; f++) { double s = now(); mprotect(region, SIZE, PROT_READ); frame(KS[ki], f);
      found = 0; for (uint64_t p = 0; p < SIZE / PAGE; p++) if (seen[p]) { found++; seen[p] = 0; } t[f] = now() - s; }
    printf("%10.3f", best(t, FR)); if (found != KS[ki]) printf("(%llu?)", (unsigned long long)found); }
  printf("\n"); mprotect(region, SIZE, PROT_READ | PROT_WRITE); signal(SIGSEGV, SIG_DFL);

  // b. soft-dirty
  int cr = open("/proc/self/clear_refs", O_WRONLY), pm = open("/proc/self/pagemap", O_RDONLY);
  uint64_t *bits = malloc(SIZE / PAGE * 8);
  printf("%-34s", "soft-dirty (clear_refs, pagemap)");
  for (int ki = 0; ki < NK; ki++) { uint64_t found = 0; int ok = cr >= 0 && pm >= 0;
    for (int f = 0; ok && f < FR; f++) { double s = now(); if (write(cr, "4", 1) != 1) ok = 0; frame(KS[ki], f);
      if (pread(pm, bits, SIZE / PAGE * 8, (uintptr_t)region / PAGE * 8) != (ssize_t)(SIZE / PAGE * 8)) ok = 0;
      found = 0; for (uint64_t p = 0; p < SIZE / PAGE; p++) found += bits[p] >> 55 & 1; t[f] = now() - s; }
    if (!ok) { printf("  not available here"); break; }
    printf("%10.3f", best(t, FR)); if (found != KS[ki]) printf("(%llu?)", (unsigned long long)found); }
  printf("\n");

  // c. userfaultfd write-protect (async) + PAGEMAP_SCAN
  printf("%-34s", "uffd-wp async + PAGEMAP_SCAN");
  int uf = syscall(SYS_userfaultfd, O_CLOEXEC | UFFD_USER_MODE_ONLY);
  struct uffdio_api api = {.api = UFFD_API, .features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED};
  struct uffdio_register reg = {.range = {(uintptr_t)region, SIZE}, .mode = UFFDIO_REGISTER_MODE_WP};
  struct page_region *vec = malloc(sizeof *vec * 200000);
  if (uf < 0 || ioctl(uf, UFFDIO_API, &api) || ioctl(uf, UFFDIO_REGISTER, &reg) || pm < 0) printf("  not available here\n");
  else {
    struct pm_scan_arg arg = {.size = sizeof arg, .flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC, .start = (uintptr_t)region, .end = (uintptr_t)region + SIZE,
      .vec = (uintptr_t)vec, .vec_len = 200000, .category_mask = PAGE_IS_WRITTEN, .return_mask = PAGE_IS_WRITTEN};
    ioctl(pm, PAGEMAP_SCAN, &arg);   // the first scan protects everything
    for (int ki = 0; ki < NK; ki++) { uint64_t found = 0; long n = 0;
      for (int f = 0; f < FR; f++) { double s = now(); frame(KS[ki], f); n = ioctl(pm, PAGEMAP_SCAN, &arg);
        found = 0; for (long i = 0; i < n; i++) found += (vec[i].end - vec[i].start) / PAGE; t[f] = now() - s; }
      if (n < 0) { printf("  PAGEMAP_SCAN failed"); break; }
      printf("%10.3f", best(t, FR)); if (found != KS[ki]) printf("(%llu?)", (unsigned long long)found); }
    printf("\n"); }
  return 0;
}
