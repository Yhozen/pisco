// SPDX-License-Identifier: GPL-2.0-or-later
// ANTIC: the display list, read a line of the picture at a time. A frame is 262 lines of 114 CPU cycles; lines 8 to
// 247 are shown. Each display list instruction is blank lines, a jump (JVB: and wait for the next frame), or a mode
// line of text (modes 2-7: a font at CHBASE) or graphics (8-F) from the memory the LMS points at, in a narrow,
// normal or wide playfield. As each line ends, its playfield goes to GTIA (gtia.c) and the line to the frame. A DLI
// (an instruction's bit 7) is raised at the start of a mode line's last line, the VBI at line 248, each as an NMI
// when NMIEN lets it. WSYNC holds the CPU until the next line starts. DMA's stolen cycles are not counted yet.
#include "rt.h"
#include "atari-800xl/a8.h"

enum { CYCLES = 114, LINES = 262, FIRST = 8, VBLANK = 248 };
static u8 dmactl, chactl, chbase, pmbase, nmien, nmist, hscrol, vscrol;
static u16 dlist, dl, msp;           // the display list's register, ANTIC's pointer into it, the memory scan pointer
static u8 mode, ins, left, row, wait_vbl;
static u64 line_start;               // the cycle the current line started
static u32 line;
int a8_nmi;
u8 a8_pf[384];
u8 a8_frame_pixels[240][384];

u8 a8_antic_pmbase(void) { return pmbase; }
u8 a8_antic_dmactl(void) { return dmactl; }
u32 a8_antic_line(void) { return line; }

void a8_antic_reset(void) { line = 0; line_start = 0; a8_event = CYCLES; }

static const u8 lines_of[16] = {1, 1, 8, 10, 8, 16, 8, 16, 8, 4, 4, 2, 1, 2, 1, 1};
static const u8 bytes_of[16] = {0, 0, 40, 40, 40, 40, 20, 20, 10, 10, 20, 20, 20, 40, 40, 40};   // in a normal playfield

static u8 fetch(void) { u8 v = RD(dl); dl = (u16)((dl & 0xFC00) | ((dl + 1) & 0x3FF)); return v; }   // (the display list does not cross 1 KB)

// the playfield of one line of the current mode line into a8_pf (0 background, 1-4 PF0-PF3, 5 hi-res: PF2's hue, PF1's luminance)
static void playfield(void) {
  memset(a8_pf, 0, sizeof a8_pf);
  int width = dmactl & 3; if (!width || mode < 2) return;
  int cc0 = width == 1 ? 64 : width == 2 ? 48 : 32, ccw = width == 1 ? 128 : width == 2 ? 160 : 192;
  int bytes = bytes_of[mode] * ccw / 160;
  u8 *o = a8_pf + (cc0 - 32) * 2;   // hi-res pixels from colour clock 32
  for (int b = 0; b < bytes; b++) {
    u8 d = RD((u16)(msp + b));
    switch (mode) {
    case 2: case 3: {   // 40 columns, a hi-res pixel a bit
      u8 r = mode == 3 && row >= 8 ? 0 : RD((u16)(((chbase & 0xFC) << 8) + (d & 0x7F) * 8 + (row & 7)));
      if ((d & 0x80) && (chactl & 2)) r ^= 0xFF;
      for (int k = 0; k < 8; k++) o[b * 8 + k] = (r >> (7 - k)) & 1 ? 5 : 3;
      break;
    }
    case 4: case 5: {   // 40 columns, four colours: a colour clock a pixel pair
      u8 r = RD((u16)(((chbase & 0xFC) << 8) + (d & 0x7F) * 8 + (mode == 5 ? row / 2 : row) % 8));
      for (int k = 0; k < 4; k++) { int c = (r >> (6 - 2 * k)) & 3; u8 v = c == 0 ? 0 : c == 3 && (d & 0x80) ? 4 : (u8)c; o[b * 8 + 2 * k] = o[b * 8 + 2 * k + 1] = v; }
      break;
    }
    case 6: case 7: {   // 20 columns, the character's top bits its colour
      u8 r = RD((u16)(((chbase & 0xFE) << 8) + (d & 0x3F) * 8 + (mode == 7 ? row / 2 : row) % 8));
      for (int k = 0; k < 8; k++) { u8 v = (r >> (7 - k)) & 1 ? (u8)((d >> 6) + 1) : 0; o[b * 16 + 2 * k] = o[b * 16 + 2 * k + 1] = v; }
      break;
    }
    case 8: case 0xA: case 0xD: case 0xE: {   // two bits a pixel: 4, 2 or 1 colour clocks wide
      int w = mode == 8 ? 8 : mode == 0xA ? 4 : 2;
      for (int k = 0; k < 4; k++) { u8 v = (u8)((d >> (6 - 2 * k)) & 3); for (int j = 0; j < w; j++) o[(b * 4 + k) * w + j] = v; }
      break;
    }
    case 9: case 0xB: case 0xC: {   // a bit a pixel, 2 or 1 colour clocks wide
      int w = mode == 9 ? 4 : 2;
      for (int k = 0; k < 8; k++) { u8 v = (d >> (7 - k)) & 1; for (int j = 0; j < w; j++) o[(b * 8 + k) * w + j] = v; }
      break;
    }
    case 0xF: for (int k = 0; k < 8; k++) o[b * 8 + k] = (d >> (7 - k)) & 1 ? 5 : 3; break;
    }
  }
}

// the start of a line: the display list read when a mode line ends; the DLI and the VBI raised
static void begin_line(void) {
  if (line == FIRST) { dl = dlist; wait_vbl = 0; left = 0; }
  if (line == VBLANK) { nmist = (u8)((nmist & 0x1F) | 0x40); if (nmien & 0x40) a8_nmi |= 2; a8_frame(); }
  if (line < FIRST || line >= VBLANK) { mode = 0; return; }
  if (left == 0) {
    if (mode >= 2) msp = (u16)(msp + bytes_of[mode] * ((dmactl & 3) == 1 ? 128 : (dmactl & 3) == 3 ? 192 : 160) / 160);
    if (wait_vbl || !(dmactl & 0x20)) { mode = 0; ins = 0; left = 1; }
    else {
      ins = fetch(); mode = ins & 15; row = 0;
      if (mode == 0) left = (u8)(((ins >> 4) & 7) + 1);
      else if (mode == 1) { u16 t = (u16)(fetch() | fetch() << 8); dl = t; if (ins & 0x40) { dlist = t; wait_vbl = 1; } left = 1; mode = 0; }
      else { if (ins & 0x40) msp = (u16)(fetch() | fetch() << 8); left = lines_of[mode]; }
    }
  } else row++;
  if ((ins & 0x80) && left == 1) { nmist = (u8)((nmist & 0x1F) | 0x80); if (nmien & 0x80) a8_nmi |= 1; }
}
static void end_line(void) {
  if (line >= FIRST && line < VBLANK) {
    playfield();
    a8_gtia_line(line, a8_frame_pixels[line - FIRST]);
    if (left) left--;
  }
}
// the lines up to the current cycle
void a8_antic_sync(void) {
  while (a8.cyc >= line_start + CYCLES) {
    end_line();
    line_start += CYCLES; line = (line + 1) % LINES;
    begin_line();
  }
  a8_event = line_start + CYCLES;
}

u8 a8_antic_read(u16 a) {
  a8_antic_sync();
  switch (a & 15) {
  case 0x0B: return (u8)(line >> 1);   // VCOUNT
  case 0x0F: return (u8)(nmist | 0x1F);   // NMIST
  default: return 0xFF;
  }
}
void a8_antic_write(u16 a, u8 v) {
  a8_antic_sync();
  switch (a & 15) {
  case 0x0: dmactl = v; break;
  case 0x1: chactl = v; break;
  case 0x2: dlist = (u16)((dlist & 0xFF00) | v); break;
  case 0x3: dlist = (u16)((dlist & 0x00FF) | v << 8); break;
  case 0x4: hscrol = v; break;
  case 0x5: vscrol = v; break;
  case 0x7: pmbase = v; break;
  case 0x9: chbase = v; break;
  case 0xA: a8.cyc = line_start + CYCLES; break;   // WSYNC: the next line's start
  case 0xE: nmien = v; break;
  case 0xF: nmist = 0; break;   // NMIRES
  }
}
