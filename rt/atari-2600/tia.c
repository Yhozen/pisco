// SPDX-License-Identifier: GPL-2.0-or-later
// The TIA's picture. The TIA draws as the beam goes: 228 colour clocks a line (68 of horizontal blank, then 160
// pixels), three for each CPU cycle, so before any of its registers is read or written the picture is drawn up to the
// cycle the lifted code has counted (sync). Each pixel is the playfield (PF0-PF2, mirrored or repeated, its score and
// priority modes), two players (8 pixels, their copies and sizes from NUSIZ, reflected, delayed), two missiles and the
// ball, over the background, with the collisions between them latched. WSYNC moves the cycle count to the start of
// the next line; HMOVE moves the objects by their HM registers and blanks the first 8 pixels of the line.
//
// A frame is the lines between two VSYNCs. When VSYNC starts, the frame just drawn goes to the page (210 lines from
// the 36th after VSYNC ends: the lines ALE crops Stella's frame to, measured), each pixel 4 wide and 2 high, and the joystick
// and the console's switches are read from the keys: the arrows (or W A S D) and Space, F1 select, F2 reset.
#include <time.h>
#include "rt.h"
#include "gpu_ring.h"
#include "input.h"
#include "atari-2600/atari.h"
HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);

enum { LINES = 280, OUT_LINES = 210, YSTART = 36, SCALE_X = 4, SCALE_Y = 2 };
enum { P0, P1, M0, M1, BL };

static u8 nusiz[2], colup[2], colupf, colubk, ctrlpf, refp[2], pf[3], grp[2], grp_old[2], enam[2], enabl, enabl_old;
static u8 hm[5], vdelp[2], vdelbl, resmp[2], vsync, vblank;
static int pos[5];
static u16 cx;             // the collision latches, as CXM0P..CXPPMM's bits (bit 2k+1, 2k: register k's bits 7, 6)
static int fire;
static u64 clk;            // colour clocks drawn
static u32 line;           // the line of the frame being drawn
static int hmove_line = -1;
static u8 fb[LINES][160];  // the frame, as palette entries (the colour registers' bits 7-1)
static u64 frames;
static u32 texture;

// ---- one pixel ----
static int copies(u8 n, int d, int w) {   // d: distance from the object's position; w: its width in pixels at size 1
  static const u8 offs[8][3] = {{0, 255, 255}, {0, 16, 255}, {0, 32, 255}, {0, 16, 32}, {0, 64, 255}, {0, 255, 255}, {0, 32, 64}, {0, 255, 255}};
  for (int k = 0; k < 3 && offs[n][k] != 255; k++) { int e = d - offs[n][k]; if (e >= 0 && e < w) return e; }
  return -1;
}
static int player(int p, int x) {
  u8 g = vdelp[p] ? grp_old[p] : grp[p];
  if (!g) return 0;
  int d = (x - pos[p] + 160) % 160, n = nusiz[p] & 7, scale = n == 5 ? 2 : n == 7 ? 4 : 1;
  int e = copies(n == 5 || n == 7 ? 0 : (u8)n, d, 8 * scale);
  if (e < 0) return 0;
  int bit = e / scale;
  return refp[p] & 8 ? (g >> bit) & 1 : (g >> (7 - bit)) & 1;
}
static int missile(int m, int x) {
  if (!(enam[m] & 2) || (resmp[m] & 2)) return 0;
  int n = nusiz[m] & 7, d = (x - pos[M0 + m] + 160) % 160;
  return copies(n == 5 || n == 7 ? 0 : (u8)n, d, 1 << ((nusiz[m] >> 4) & 3)) >= 0;
}
static int ball(int x) {
  if (!((vdelbl ? enabl_old : enabl) & 2)) return 0;
  int d = (x - pos[BL] + 160) % 160;
  return d < (1 << ((ctrlpf >> 4) & 3));
}
static int playfield(int x) {
  int i = x < 80 ? x / 4 : (ctrlpf & 1) ? (159 - x) / 4 : (x - 80) / 4;
  if (i < 4) return (pf[0] >> (4 + i)) & 1;
  if (i < 12) return (pf[1] >> (11 - i)) & 1;
  return (pf[2] >> (i - 12)) & 1;
}
static u8 pixel(int x) {
  int p0 = player(0, x), p1 = player(1, x), m0 = missile(0, x), m1 = missile(1, x), bl = ball(x), f = playfield(x);
  // the collisions: CXM0P (M0-P1, M0-P0), CXM1P (M1-P0, M1-P1), CXP0FB (P0-PF, P0-BL), CXP1FB, CXM0FB, CXM1FB, CXBLPF, CXPPMM (P0-P1, M0-M1)
  u16 c = 0;
  if (m0 && p1) c |= 1 << 1;  if (m0 && p0) c |= 1 << 0;
  if (m1 && p0) c |= 1 << 3;  if (m1 && p1) c |= 1 << 2;
  if (p0 && f) c |= 1 << 5;   if (p0 && bl) c |= 1 << 4;
  if (p1 && f) c |= 1 << 7;   if (p1 && bl) c |= 1 << 6;
  if (m0 && f) c |= 1 << 9;   if (m0 && bl) c |= 1 << 8;
  if (m1 && f) c |= 1 << 11;  if (m1 && bl) c |= 1 << 10;
  if (bl && f) c |= 1 << 13;
  if (p0 && p1) c |= 1 << 15; if (m0 && m1) c |= 1 << 14;
  cx |= c;
  u8 pfc = (ctrlpf & 2) ? colup[x < 80 ? 0 : 1] : colupf;
  if (ctrlpf & 4) {   // the playfield and the ball in front of the players
    if (f || bl) return f ? pfc : colupf;
    if (p0 || m0) return colup[0];
    if (p1 || m1) return colup[1];
  } else {
    if (p0 || m0) return colup[0];
    if (p1 || m1) return colup[1];
    if (f) return pfc;
    if (bl) return colupf;
  }
  return colubk;
}

static void present(void);
// SW_TRACE=3: the RAM at the end of each VSYNC, where ALE's getRAM reads it (a frame's work straddles the VSYNC)
static void ram_log(void) {
  char hex[257]; for (int i = 0; i < 128; i++) snprintf(hex + 2 * i, 3, "%02x", a26_ram[i]);
  rt_log("ram %llu %s", frames, hex);
}
// the picture up to the colour clock of the current cycle
static void sync(void) {
  u64 to = a26.cyc * 3;
  while (clk < to) {
    u32 h = (u32)(clk % 228);
    if (h == 0 && clk) { line++; }
    if (h >= 68 && line < LINES) {
      int x = (int)h - 68;
      u8 c = (vblank & 2) || ((int)line == hmove_line && x < 8) ? 0 : pixel(x);
      fb[line][x] = c >> 1;
    }
    clk++;
  }
}

// where an object goes when RESPx/RESMx/RESBL is written: the pixel the beam is at, 5 later for a player and 4 for a
// missile or the ball (the TIA's delays); during the horizontal blank, the left edge (3, or 2)
static int reset_pos(int delay) {
  int h = (int)((a26.cyc * 3) % 228);
  return h < 68 ? delay - 2 : (h - 68 + delay) % 160;
}

u8 a26_tia_read(u16 a) {
  sync();
  switch (a & 0xF) {
  case 0x0: case 0x1: case 0x2: case 0x3: case 0x4: case 0x5: case 0x6: case 0x7: {
    unsigned k = a & 7; return (u8)(((cx >> (2 * k + 1)) & 1) << 7 | ((cx >> (2 * k)) & 1) << 6);
  }
  case 0xC: return fire ? 0x00 : 0x80;   // INPT4: player 0's button
  case 0xD: return 0x80;                 // INPT5
  default: return 0;                     // the paddles
  }
}

static void hmove(void) {
  for (int k = 0; k < 5; k++) { int m = (s8)hm[k] >> 4; pos[k] = ((pos[k] - m) % 160 + 160) % 160; }
  if ((a26.cyc * 3) % 228 < 68 + 8) hmove_line = (int)line + ((a26.cyc * 3) % 228 >= 68 ? 1 : 0);
  if ((a26.cyc * 3) % 228 < 68) hmove_line = (int)line;
}

void a26_tia_write(u16 a, u8 v) {
  sync();
  u8 r = a & 0x3F;
  switch (r) {
  case 0x00:   // VSYNC
    if ((v & 2) && !(vsync & 2)) present();
    if (!(v & 2) && (vsync & 2)) { if (rt_trace == 3) ram_log(); line = 0; hmove_line = -1; }
    vsync = v; break;
  case 0x01: vblank = v; break;
  case 0x02: { u64 c = a26.cyc % 76; if (c) a26.cyc += 76 - c; break; }   // WSYNC
  case 0x03: break;   // RSYNC
  case 0x04: case 0x05: nusiz[r - 4] = v; break;
  case 0x06: case 0x07: colup[r - 6] = v; break;
  case 0x08: colupf = v; break;
  case 0x09: colubk = v; break;
  case 0x0A: ctrlpf = v; break;
  case 0x0B: case 0x0C: refp[r - 0x0B] = v; break;
  case 0x0D: case 0x0E: case 0x0F: pf[r - 0x0D] = v; break;
  case 0x10: case 0x11: pos[r - 0x10] = reset_pos(5); break;
  case 0x12: case 0x13: pos[M0 + r - 0x12] = reset_pos(4); break;
  case 0x14: pos[BL] = reset_pos(4); break;
  case 0x15: case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A: a26_audio_write(r, v); break;
  case 0x1B: grp[0] = v; grp_old[1] = grp[1]; break;
  case 0x1C: grp[1] = v; grp_old[0] = grp[0]; enabl_old = enabl; break;
  case 0x1D: case 0x1E: enam[r - 0x1D] = v; break;
  case 0x1F: enabl = v; break;
  case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: hm[r - 0x20] = v; break;
  case 0x25: case 0x26: vdelp[r - 0x25] = v; break;
  case 0x27: vdelbl = v; break;
  case 0x28: case 0x29: {   // RESMPx: the missile kept at the middle of its player
    int m = r - 0x28;
    if ((resmp[m] & 2) && !(v & 2)) { int n = nusiz[m] & 7; pos[M0 + m] = (pos[m] + (n == 5 ? 6 : n == 7 ? 10 : 3)) % 160; }
    resmp[m] = v; break;
  }
  case 0x2A: hmove(); break;
  case 0x2B: memset(hm, 0, sizeof hm); break;
  case 0x2C: cx = 0; break;
  }
}

void a26_tia_input(int f) { fire = f; }

// ---- the frame to the page ----
static void read_input(void) {
  input_poll();
  const u8 *k = input_keys();
  u8 joy = 0xFF;
  if (k[0xCD] || k[0x20]) joy &= ~0x80;   // right (or D)
  if (k[0xCB] || k[0x1E]) joy &= ~0x40;   // left (or A)
  if (k[0xD0] || k[0x1F]) joy &= ~0x20;   // down (or S)
  if (k[0xC8] || k[0x11]) joy &= ~0x10;   // up (or W)
  u8 sw = 0x03;
  if (k[0x3C]) sw &= ~0x01;    // F2: reset
  if (k[0x3B]) sw &= ~0x02;    // F1: select
  a26_riot_input(joy, sw);
  a26_tia_input(k[0x39] != 0); // Space: fire
}
static void present(void) {
  frames++;
  const u32 y0 = YSTART;
  enum { W = 160 * SCALE_X, H = OUT_LINES * SCALE_Y };
  if (!texture) {
    texture = 0x7001;
    u32 w[14] = { texture, 2, 28, W, 0, H, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture
    rt_gpu_rec_words(GPU_R_RESOURCE, w, 14);
  }
  u32 pitch = W * 4;
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + H * pitch); u32 *w = (u32 *)p;
  w[0] = texture; w[1] = 0; w[2] = 0; w[3] = 0; w[4] = 0; w[5] = W; w[6] = H; w[7] = 1; w[8] = pitch;
  u32 *dst = (u32 *)(p + 36);
  for (u32 y = 0; y < OUT_LINES; y++) {
    u32 *row = dst + y * SCALE_Y * W;
    for (u32 x = 0; x < 160; x++) { u32 c = a26_palette[fb[y0 + y][x]]; for (u32 k = 0; k < SCALE_X; k++) row[x * SCALE_X + k] = c; }
    for (u32 k = 1; k < SCALE_Y; k++) memcpy(row + k * W, row, pitch);
  }
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, frames, 1);
  rt_clock_advance_frame();
  static int dump = -1; static u32 max_frames;
  if (dump < 0) { const char *d = getenv("SW_DUMP_RAW"), *m = getenv("SW_MAX_FRAMES"); dump = d && *d; max_frames = m && *m ? (u32)atoi(m) : 0; }
  if (dump) {
    static u8 *rgba; if (!rgba) rgba = malloc(160 * OUT_LINES * 4);
    for (u32 i = 0; i < 160 * OUT_LINES; i++) ((u32 *)rgba)[i] = a26_palette[fb[y0 + i / 160][i % 160]];
    host_frame_dump((u32)(uptr)rgba, 160, OUT_LINES, (u32)frames);
  }
  session_frame((u32)frames);
  read_input();
  if (max_frames && frames >= max_frames) { rt_log("atari-2600: %u frames presented (SW_MAX_FRAMES)", max_frames); rt_gpu_drain(); rt_exit_process(0); }
  // the page's 60 frames a second: the machine runs as fast as the host can, so wait for the frame's time
  if (!rt_clock_virtual()) {
    static u64 next_us; u64 now = rt_uptime_us();
    if (next_us < now || next_us - now > 100000) next_us = now;
    next_us += 16639;   // NTSC: 262 lines of 76 cycles at 3.579545 / 3 MHz
    if (next_us > now) { struct timespec t = {0, (long)(next_us - now) * 1000}; nanosleep(&t, 0); }
  }
}

// a session's `shot` step (rt/input.c): the checkpoint line, and the frame just presented marked for the host
void rt_session_shot(const char *name, u32 frame) {
  rt_log("checkpoint %s frame %u", name, frame);
  if (!rt_gpu_ring) return;
  char text[64]; int n = snprintf(text, sizeof text, "shot %s", name);
  u8 *p = rt_gpu_rec_begin(GPU_R_MARK, (u32)n); memcpy(p, text, (size_t)n); rt_gpu_rec_end();
}
