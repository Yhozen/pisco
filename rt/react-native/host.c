// SPDX-License-Identifier: GPL-2.0-or-later
// What a React Native app asks of the host, below Hermes (docs/react-native.md): its files, the clock, the screen,
// the frame to present and the touches. The frame is a texture on the GPU ring, as the Android runtime's
// (rt/android-x64/host.c), and the touches come through the same input ring the hosts already fill for it
// (web/browser/main.js, web/run-node.mjs: a pointer on the page's canvas, SW_INPUT's `tap X Y` in Node), in the
// frame's pixels.
#include "rt.h"
#include "gpu_ring.h"
#include "react-native/rn.h"
#include <errno.h>
#include <unistd.h>

HOST("stat") s64 host_stat(const char *name, u32 len);
HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);
HOST("android_input_open") void host_android_input_open(u32 ring);

extern u32 *rn_pixels, rn_width, rn_height;
void rn_frame_size(u32 w, u32 h, float scale);

void rn_log(int level, const char *text, uint32_t len) {
  static const char *const names[] = { "trace", "info", "warn", "error", "fatal" };
  rt_log("react-native %s: %.*s", names[level < 0 ? 0 : level > 4 ? 4 : level], (int)len, text);
}
void rn_fatal(const char *what) { rt_fatal("react-native: %s", what); }
double rn_now_ms(void) { rt_clock_polled(); return (double)rt_uptime_us() / 1000.0; }
int64_t rn_file_size(const char *path) { s64 n = host_stat(path, (u32)strlen(path)); return n < 0 ? -1 : n; }
int rn_file_read(const char *path, void *dst, uint64_t len) {
  return host_read_file(path, (u32)strlen(path), 0, len, (u64)(uptr)dst) == len;
}

// Hermes's support library can read files with pread (llvh's MemoryBuffer), which a bundle run from memory never
// does; answered here so that the module does not import WASI's fd_pread, which no host gives
ssize_t pread(int fd, void *buf, size_t n, off_t at) { (void)fd; (void)buf; (void)n; (void)at; errno = ENOSYS; return -1; }

// the window: SW_SCREEN=<width>x<height>@<dpi> in pixels, as for the Android runtime; a phone by default
static float scr_w = 720, scr_h = 1280, scr_scale = 2;
static void screen_init(void) {
  static int done; if (done) return; done = 1;
  const char *e = getenv("SW_SCREEN"); unsigned w, h, d;
  if (e && sscanf(e, "%ux%u@%u", &w, &h, &d) == 3 && w >= 160 && h >= 120 && w <= 4096 && h <= 4096 && d >= 80) {
    scr_w = (float)w; scr_h = (float)h; scr_scale = (float)d / 160.f;
  }
  rn_frame_size((u32)scr_w, (u32)scr_h, scr_scale);
}
void rn_screen(float *width, float *height, float *scale) {
  screen_init(); *width = scr_w / scr_scale; *height = scr_h / scr_scale; *scale = scr_scale;
}

// ---- presenting ----
static u32 texture; static u64 frames;
void rn_frame_end(void) {
  u32 w = rn_width, h = rn_height, pitch = w * 4;
  if (!texture) {
    texture = 0x7201;
    u32 r[14] = { texture, 2, 28, w, 0, h, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture (DXGI_FORMAT_R8G8B8A8_UNORM)
    rt_gpu_rec_words(GPU_R_RESOURCE, r, 14);
  }
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + h * pitch); u32 *q = (u32 *)p;
  q[0] = texture; q[1] = 0; q[2] = 0; q[3] = 0; q[4] = 0; q[5] = w; q[6] = h; q[7] = 1; q[8] = pitch;
  memcpy(p + 36, rn_pixels, (size_t)h * pitch);
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, ++frames, 0);
  rt_clock_advance_frame();
  host_frame_dump((u32)(uptr)rn_pixels, w, h, (u32)frames);
  static s64 exit_after = -1; if (exit_after < 0) { const char *e = getenv("SW_EXIT_FRAMES"); exit_after = e ? atoll(e) : 0; }
  if (exit_after && frames >= (u64)exit_after) {
    rt_log("react-native: exit after %llu frames (SW_EXIT_FRAMES)", (unsigned long long)frames);
    rt_gpu_drain(); rt_exit_process(0);
  }
}

// ---- touches: the hosts' input ring (pisco_host.h's events, 96 bytes apart) ----
typedef struct { s32 type, action; float x, y; s32 keycode, meta; char text[64]; } Event;
typedef struct { Event e; char pad[96 - sizeof(Event)]; } Slot;
typedef struct { volatile s32 written, read, cap, pad; Slot ev[256]; } Ring;
static Ring *ring;
static void ring_open(void) {
  if (ring) return;
  ring = calloc(1, sizeof *ring); ring->cap = 256; host_android_input_open((u32)(uptr)ring);
}
int rn_poll(float *x, float *y) {
  ring_open(); screen_init();
  for (;;) {
    s32 r = ring->read; if (__atomic_load_n(&ring->written, __ATOMIC_ACQUIRE) == r) return 0;
    Event e = ring->ev[(u32)r % 256].e;
    __atomic_store_n(&ring->read, r + 1, __ATOMIC_RELEASE);
    if (e.type != 1) continue;   // keys and text: no text field yet
    *x = e.x / scr_scale; *y = e.y / scr_scale;
    return e.action == 0 ? 1 : e.action == 1 ? 3 : 2;
  }
}
void rn_wait(double ms) {
  ring_open();
  s32 seen = __atomic_load_n(&ring->written, __ATOMIC_ACQUIRE);
  if (seen != ring->read) return;
  // a virtual clock moves by what was asked; with nothing due it waits for input as any clock does (up to 5 s)
  if (rt_clock_virtual() && ms >= 0) { rt_clock_advance((u64)(ms * 1000.0)); return; }
  s64 ns = ms < 0 ? 5000000000LL : (s64)(ms * 1e6);
  if (ns > 0) __builtin_wasm_memory_atomic_wait32((int *)&ring->written, seen, ns);
}
