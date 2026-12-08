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

/* 6 video_open(mime, len, width | height << 16), 7 video_queue(id, data, len, pts), 8 video_frame(id, pts, rgba),
   9 video_flush(id), 10 video_close(id) */
int32_t pisco_host_video_open(const char* mime, int32_t width, int32_t height) {
  return (int32_t)call(6, (uint64_t)(uintptr_t)mime, strlen(mime), (uint64_t)(uint32_t)width | (uint64_t)(uint32_t)height << 16, 0);
}
void pisco_host_video_queue(int32_t id, const void* data, int32_t len, int64_t pts_us) {
  call(7, (uint64_t)id, (uint64_t)(uintptr_t)data, (uint64_t)len, (uint64_t)pts_us);
}
int32_t pisco_host_video_frame(int32_t id, int64_t pts_us, void* rgba) {
  return (int32_t)call(8, (uint64_t)id, (uint64_t)pts_us, (uint64_t)(uintptr_t)rgba, 0);
}
void pisco_host_video_flush(int32_t id) { call(9, (uint64_t)id, 0, 0, 0); }
void pisco_host_video_close(int32_t id) { call(10, (uint64_t)id, 0, 0, 0); }

/* 11 adec_open(rate | channels << 32, csd, csd_len), 12 adec_queue(id, data, len, pts), 13 adec_pcm(id, dst, cap),
   14 adec_flush(id), 15 adec_close(id), 16 sound(pcm, bytes, rate | channels << 32 | encoding << 40) */
int32_t pisco_host_adec_open(int32_t rate, int32_t channels, const void* csd, int32_t csd_len) {
  return (int32_t)call(11, (uint64_t)(uint32_t)rate | (uint64_t)(uint32_t)channels << 32, (uint64_t)(uintptr_t)csd, (uint64_t)csd_len, 0);
}
void pisco_host_adec_queue(int32_t id, const void* data, int32_t len, int64_t pts_us) {
  call(12, (uint64_t)id, (uint64_t)(uintptr_t)data, (uint64_t)len, (uint64_t)pts_us);
}
int32_t pisco_host_adec_pcm(int32_t id, void* dst, int32_t cap) {
  return (int32_t)call(13, (uint64_t)id, (uint64_t)(uintptr_t)dst, (uint64_t)cap, 0);
}
void pisco_host_adec_flush(int32_t id) { call(14, (uint64_t)id, 0, 0, 0); }
void pisco_host_adec_close(int32_t id) { call(15, (uint64_t)id, 0, 0, 0); }
int32_t pisco_host_video_codecs(void) { return (int32_t)call(17, 0, 0, 0, 0); }
void pisco_host_sound(const void* pcm, int32_t bytes, int32_t rate, int32_t channels, int32_t encoding) {
  call(16, (uint64_t)(uintptr_t)pcm, (uint64_t)bytes, (uint64_t)(uint32_t)rate | (uint64_t)(uint32_t)channels << 32 | (uint64_t)(uint32_t)encoding << 40, 0);
}
