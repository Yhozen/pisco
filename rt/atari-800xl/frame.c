// SPDX-License-Identifier: GPL-2.0-or-later
// The PIA (the joysticks on port A: right, left, down, up in bits 3 to 0, 0 when pushed; port B, the XL's memory
// switches, read as all on), the frame to the page at each vertical blank (240 lines of 384 hi-res pixels, shown
// twice as large), the keys read then (the arrows or W A S D, and Space, the joystick; F2 START, F3 SELECT, F4 OPTION), and the
// 800XL's colours.
#include <math.h>
#include <time.h>
#include "rt.h"
#include "gpu_ring.h"
#include "input.h"
#include "atari-800xl/a8.h"
HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);

extern u8 a8_frame_pixels[240][384];
static u8 porta = 0xFF, pactl, pbctl;
static u64 frames;
static u32 texture, palette[256];

u8 a8_pia_read(u16 a) {
  switch (a & 3) { case 0: return porta; case 1: return 0xFF; case 2: return pactl; default: return pbctl; }
}
void a8_pia_write(u16 a, u8 v) { if ((a & 3) == 2) pactl = v; else if ((a & 3) == 3) pbctl = v; }

// atari800's NTSC generator (src/colours_ntsc.c, GPL-2.0-or-later): a hue every 26.8 degrees from the colorburst's,
// CGIA's luma steps, YIQ to RGB through the TV's gamma to sRGB. Its parameters are fitted to what Montezuma's room
// shows in the screenshots people know (atarimania.com's): hue +0.125, saturation 1.4, contrast 1.5, brightness -0.1,
// gamma 2.0, black 16 and white 235 of 255
static void colours(void) {
  static const double luma[16] = {0.6941, 0.7091, 0.7241, 0.7401, 0.7560, 0.7741, 0.7931, 0.8121, 0.8260, 0.8470, 0.8700, 0.8930, 0.9160, 0.9420, 0.9690, 1.0000};
  const double hue = 0.125, sat = 1.4, contrast = 1.5, brightness = -0.1, gamma = 2.0, black = 16 / 255.0, white = 235 / 255.0;
  for (int c = 0; c < 256; c++) {
    int cr = c >> 4, lm = c & 15;
    double a = 303 * M_PI / 180 + hue * M_PI + (cr - 1) * 26.8 * M_PI / 180, s = cr ? (sat + 1) * 0.175 : 0;
    double i = cos(a) * s, q = sin(a) * s;
    double y = (luma[lm] - luma[0]) / (luma[15] - luma[0]) * (contrast * 0.5 + 1) + brightness * 0.5;
    y = y * (white - black) + black;
    double rgb[3] = {y + 0.9563 * i + 0.6210 * q, y - 0.2721 * i - 0.6474 * q, y - 1.1070 * i + 1.7046 * q};
    u32 out = 0xFF000000u;
    for (int k = 0; k < 3; k++) {
      double v = rgb[k] >= 0 ? pow(rgb[k], gamma) : rgb[k] / 12.92;            // the TV's gamma: linear light
      v = v <= 0.0031308 ? v * 12.92 : 1.055 * pow(v, 1 / 2.4) - 0.055;        // to sRGB
      int b = (int)(v * 255); out |= (u32)(b < 0 ? 0 : b > 255 ? 255 : b) << (8 * k);
    }
    palette[c] = out;
  }
}

static void read_input(void) {
  input_poll();
  const u8 *k = input_keys();
  u8 stick = 0x0F;
  if (k[0xC8] || k[0x11]) stick &= ~1; if (k[0xD0] || k[0x1F]) stick &= ~2; if (k[0xCB] || k[0x1E]) stick &= ~4; if (k[0xCD] || k[0x20]) stick &= ~8;   // the arrows, or W S A D
  porta = (u8)(0xF0 | stick);
  u8 consol = 7; if (k[0x3C]) consol &= ~1; if (k[0x3D]) consol &= ~2; if (k[0x3E]) consol &= ~4;
  a8_input(stick, k[0x39] != 0, consol);
}

// SW_TRACE=3: the RAM below the cartridge ($0000-$7FFF) at each vertical blank, as `ram <frame> <hex>` (tools/oracle-atari800)
extern int rt_trace;
static void ram_log(void) {
  static char *line; if (!line) line = malloc(32 + 2 * 0x8000);
  static const char hex[] = "0123456789abcdef";
  int n = snprintf(line, 32, "ram %llu ", (unsigned long long)frames);
  for (u32 i = 0; i < 0x8000; i++) { line[n++] = hex[a8_ram[i] >> 4]; line[n++] = hex[a8_ram[i] & 15]; }
  line[n] = 0; rt_log("%s", line);
}

void a8_frame(void) {
  if (!palette[0]) colours();
  frames++;
  if (rt_trace == 3) ram_log();
  enum { W = 768, H = 480 };
  if (!texture) {
    texture = 0x7001;
    u32 w[14] = { texture, 2, 28, W, 0, H, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture
    rt_gpu_rec_words(GPU_R_RESOURCE, w, 14);
  }
  u32 pitch = W * 4;
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + H * pitch); u32 *w = (u32 *)p;
  w[0] = texture; w[1] = 0; w[2] = 0; w[3] = 0; w[4] = 0; w[5] = W; w[6] = H; w[7] = 1; w[8] = pitch;
  u32 *dst = (u32 *)(p + 36);
  for (u32 y = 0; y < 240; y++) {
    u32 *row = dst + y * 2 * W;
    for (u32 x = 0; x < 384; x++) { u32 c = palette[a8_frame_pixels[y][x]]; row[2 * x] = row[2 * x + 1] = c; }
    memcpy(row + W, row, pitch);
  }
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, frames, 1);
  rt_clock_advance_frame();
  static int dump = -1; static u32 max_frames;
  if (dump < 0) { const char *d = getenv("SW_DUMP_RAW"), *m = getenv("SW_MAX_FRAMES"); dump = d && *d; max_frames = m && *m ? (u32)atoi(m) : 0; }
  if (dump) {
    static u32 *rgba; if (!rgba) rgba = malloc(384 * 240 * 4);
    for (u32 i = 0; i < 384 * 240; i++) rgba[i] = palette[a8_frame_pixels[i / 384][i % 384]];
    host_frame_dump((u32)(uptr)rgba, 384, 240, (u32)frames);
  }
  session_frame((u32)frames);
  read_input();
  if (max_frames && frames >= max_frames) { rt_log("atari-800xl: %u frames presented (SW_MAX_FRAMES)", max_frames); rt_gpu_drain(); rt_exit_process(0); }
  if (!rt_clock_virtual()) {   // the page's 60 frames a second
    static u64 next_us; u64 now = rt_uptime_us();
    if (next_us < now || next_us - now > 100000) next_us = now;
    next_us += 16684;   // 262 lines of 114 cycles at 1.79 MHz
    if (next_us > now) { struct timespec t = {0, (long)(next_us - now) * 1000}; nanosleep(&t, 0); }
  }
}

void rt_session_shot(const char *name, u32 frame) {
  rt_log("checkpoint %s frame %u", name, frame);
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
