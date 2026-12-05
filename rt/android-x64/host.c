// SPDX-License-Identifier: GPL-2.0-or-later
// The Android runtime's host (docs/android.md): what the one Android process on the machine asks of the page or
// Node, through one port. The process (android/launcher/host_machine.c, libpisco_host.so) writes a call's number to
// port 0xE6 with its arguments in RDI, RSI, RDX, R10 and R8, as for a system call, and finds the result in RAX. No
// kernel driver is involved: the machine's port I/O reaches the runtime from any ring, and the arguments' addresses
// are the process's own, read and written through its page tables (machine_user_read).
//
//   1 init                          -> the interface's version (1)
//   2 screen                        -> width | height << 16 | dpi << 32 (SW_SCREEN=<w>x<h>@<dpi>, default 960x540@160)
//   3 present(rgba, w, h, stride)   a frame: rows of RGBA (premultiplied); to the GPU ring as a texture the page shows,
//                                   and to the host's frame_dump (Node: SW_SHOT=<file.png> keeps the last one)
//   4 poll(event)                   -> 1 and the next input event written at `event` (struct pisco_event), or 0
//   5 log(priority, tag, text)      a log line on the host's console
#include "rt.h"
#include "gpu_ring.h"
#include "../microvm-x64/machine.h"

HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);
HOST("android_input_open") void host_android_input_open(u32 ring);   // the host writes input events there

// the events the host writes (web/run-node.mjs, web/browser/main.js): a ring of 256 slots after a header of
// four i32 (written, read, capacity, 0); a slot is pisco_host.h's struct pisco_event, 96 bytes
// (88 bytes of event in a 96-byte slot: the hosts write the slots 96 bytes apart)
typedef struct { s32 type, action; float x, y; s32 keycode, meta; char text[64]; } Event;
typedef struct { Event e; char pad[96 - sizeof(Event)]; } Slot;
_Static_assert(sizeof(Slot) == 96, "an input slot is 96 bytes");
typedef struct { volatile s32 written, read, cap, pad; Slot ev[256]; } Ring;
static Ring *ring;

static u32 screen_w = 960, screen_h = 540, screen_dpi = 160;
static void screen_init(void) {
  static int done; if (done) return; done = 1;
  const char *e = getenv("SW_SCREEN"); unsigned w, h, d;
  if (e && sscanf(e, "%ux%u@%u", &w, &h, &d) == 3 && w >= 160 && h >= 120 && w <= 4096 && h <= 4096) { screen_w = w; screen_h = h; screen_dpi = d; }
}

static u32 texture, tex_w, tex_h; static u64 frames; static u8 *pixels;
static void present(Cpu *c, u64 va, u32 w, u32 h, u32 stride) {
  if (!w || !h || w > 4096 || h > 4096 || stride < w * 4) return;
  if (!texture || w != tex_w || h != tex_h) {
    texture = texture ? texture + 1 : 0x7101; tex_w = w; tex_h = h;
    u32 r[14] = { texture, 2, 28, tex_w, 0, tex_h, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture (DXGI_FORMAT_R8G8B8A8_UNORM)
    rt_gpu_rec_words(GPU_R_RESOURCE, r, 14);
    free(pixels); pixels = malloc((size_t)w * h * 4);
  }
  u32 pitch = w * 4;
  for (u32 y = 0; y < h; y++) if (!machine_user_read(c, va + (u64)y * stride, pixels + (size_t)y * pitch, pitch)) return;
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + h * pitch); u32 *q = (u32 *)p;
  q[0] = texture; q[1] = 0; q[2] = 0; q[3] = 0; q[4] = 0; q[5] = w; q[6] = h; q[7] = 1; q[8] = pitch;
  memcpy(p + 36, pixels, (size_t)h * pitch);
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, ++frames, 0);
  host_frame_dump((u32)(uptr)pixels, w, h, (u32)frames);
}

static int poll_event(Cpu *c, u64 va) {
  if (!ring) { ring = calloc(1, sizeof *ring); ring->cap = 256; host_android_input_open((u32)(uptr)ring); }
  s32 r = ring->read; if (__atomic_load_n(&ring->written, __ATOMIC_ACQUIRE) == r) return 0;
  Event e = ring->ev[(u32)r % 256].e; e.text[63] = 0;
  __atomic_store_n(&ring->read, r + 1, __ATOMIC_RELEASE);
  return machine_user_write(c, va, &e, sizeof e) ? 1 : 0;
}

int machine_port_out(Cpu *c, u16 port, u32 v) {
  if (port != 0xE6) return 0;
  u64 a = R[RDI], b = R[RSI], d = R[RDX];
  screen_init();
  switch (v) {
  case 1: R[RAX] = 1; break;
  case 2: R[RAX] = screen_w | (u64)screen_h << 16 | (u64)screen_dpi << 32; break;
  case 3: present(c, a, (u32)b, (u32)d, (u32)R[10]); R[RAX] = 0; break;
  case 4: R[RAX] = (u64)poll_event(c, a); break;
  case 5: { char tag[64] = "", text[1024] = ""; machine_user_read(c, b, tag, sizeof tag - 1); machine_user_read(c, d, text, sizeof text - 1);
            tag[63] = 0; text[1023] = 0; rt_log("%c/%s: %s", "??VDIWEF"[a < 8 ? a : 0], tag, text); R[RAX] = 0; break; }
  default: R[RAX] = (u64)-1;
  }
  return 1;
}
