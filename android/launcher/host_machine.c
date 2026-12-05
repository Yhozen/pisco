/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * host_machine.c: pisco_host.h on PISCO's machine (rt/android-x64/host.c). Each call is a write of its number to port
 * 0xE6, its arguments in the registers a system call takes them in; the runtime answers in RAX. The machine lets a
 * process reach its ports without ioperm (its port I/O is the runtime's, whatever the ring).
 */
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <android/log.h>
#include "pisco_host.h"

static inline uint64_t call(uint32_t nr, uint64_t a, uint64_t b, uint64_t d, uint64_t e) {
  register uint64_t r10 __asm__("r10") = e;
  uint64_t ret;
  __asm__ volatile("outl %%eax, $0xe6" : "=a"(ret) : "a"(nr), "D"(a), "S"(b), "d"(d), "r"(r10) : "memory");
  return ret;
}

int pisco_host_init(void) { return (int)call(1, 0, 0, 0, 0) == PISCO_HOST_ABI ? PISCO_HOST_ABI : -1; }

void pisco_host_screen(int32_t* width, int32_t* height, int32_t* dpi) {
  uint64_t v = call(2, 0, 0, 0, 0);
  *width = (int32_t)(v & 0xFFFF); *height = (int32_t)((v >> 16) & 0xFFFF); *dpi = (int32_t)(v >> 32);
}

void pisco_host_present(const void* rgba, int32_t width, int32_t height, int32_t stride) {
  call(3, (uint64_t)(uintptr_t)rgba, (uint64_t)width, (uint64_t)height, (uint64_t)stride);
}

int pisco_host_poll(struct pisco_event* ev) {
  memset(ev, 0, sizeof *ev);   /* (its pages there: the runtime writes into them) */
  return (int)call(4, (uint64_t)(uintptr_t)ev, 0, 0, 0);
}

int pisco_host_event_fd(void) { return -1; }

void pisco_host_log(int32_t priority, const char* tag, const char* msg) { __android_log_write(priority, tag, msg); }

int64_t pisco_host_time_ns(void) {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
