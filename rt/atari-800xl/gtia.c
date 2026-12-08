// SPDX-License-Identifier: GPL-2.0-or-later
// GTIA: the colours, the four players and four missiles over ANTIC's playfield, their priorities and collisions, the
// joystick buttons and the console's keys. A player is 8 bits of graphics (GRAFPx, or from memory by ANTIC's DMA, a
// line or two lines a byte), 1, 2 or 4 colour clocks a bit (SIZEPx), at a colour clock (HPOSPx); a missile is 2 bits
// of GRAFM. PRIOR says what is in front: the players (0), the playfield (4), players 0-1 over the playfield over 2-3
// (2), or PF0-PF1 over the players over PF2-PF3 (8); bit 4 gives the missiles PF3's colour (a fifth player).
#include "rt.h"
#include "atari-800xl/a8.h"

u8 a8_antic_pmbase(void); u8 a8_antic_dmactl(void);
static u8 hposp[4], hposm[4], sizep[4], sizem, grafp[4], grafm, colpm[4], colpf[4], colbk, prior, vdelay, gractl;
static u8 mpf[4], ppf[4], mpl[4], ppl[4];   // the collision latches: missile-playfield, player-playfield, missile-player, player-player
static u8 trig = 1, consol = 7;

void a8_input(u8 stick, int trigger, u8 keys) { (void)stick; trig = trigger ? 0 : 1; consol = keys; }

u8 a8_gtia_read(u16 a) {
  a8_antic_sync();
  switch (a & 31) {
  case 0x00: case 0x01: case 0x02: case 0x03: return mpf[a & 3];
  case 0x04: case 0x05: case 0x06: case 0x07: return ppf[a & 3];
  case 0x08: case 0x09: case 0x0A: case 0x0B: return mpl[a & 3];
  case 0x0C: case 0x0D: case 0x0E: case 0x0F: return ppl[a & 3];
  case 0x10: return trig;          // TRIG0
  case 0x11: case 0x12: case 0x13: return 1;
  case 0x14: return 0x0F;          // PAL: an NTSC machine
  case 0x1F: return consol;        // CONSOL: START, SELECT, OPTION (0 when pressed)
  default: return 0x0F;
  }
}
void a8_gtia_write(u16 a, u8 v) {
  a8_antic_sync();
  u8 r = a & 31;
  if (r <= 0x03) hposp[r] = v; else if (r <= 0x07) hposm[r - 4] = v; else if (r <= 0x0B) sizep[r - 8] = v;
  else if (r == 0x0C) sizem = v; else if (r <= 0x10) grafp[r - 0x0D] = v; else if (r == 0x11) grafm = v;
  else if (r <= 0x15) colpm[r - 0x12] = v; else if (r <= 0x19) colpf[r - 0x16] = v; else if (r == 0x1A) colbk = v;
  else if (r == 0x1B) prior = v; else if (r == 0x1C) vdelay = v; else if (r == 0x1D) gractl = v;
  else if (r == 0x1E) { memset(mpf, 0, 4); memset(ppf, 0, 4); memset(mpl, 0, 4); memset(ppl, 0, 4); }   // HITCLR
}

static int width_of(u8 size) { return (size & 3) == 1 ? 2 : (size & 3) == 3 ? 4 : 1; }

void a8_gtia_line(u32 line, u8 *out) {
  // the players' and missiles' graphics for this line, from memory when ANTIC's DMA and GRACTL say so
  u8 dmactl = a8_antic_dmactl();
  if (dmactl & 0x18) {
    int single = dmactl & 0x10; u16 base = (u16)((a8_antic_pmbase() & (single ? 0xF8 : 0xFC)) << 8);
    if ((dmactl & 0x08) && (gractl & 2)) for (int n = 0; n < 4; n++) grafp[n] = RD((u16)(base + (single ? 0x400 + 0x100 * n + line : 0x200 + 0x80 * n + line / 2)));
    if ((dmactl & 0x04) && (gractl & 1)) grafm = RD((u16)(base + (single ? 0x300 + line : 0x180 + line / 2)));
  }
  for (int x = 0; x < 384; x++) {
    int cc = 32 + x / 2;
    u8 pf = a8_pf[x], pl = 0, ms = 0;   // pf: 0 background, 1-4 PF0-PF3, 5 hi-res; pl, ms: bits of the players, missiles here
    for (int n = 0; n < 4; n++) {
      int d = cc - hposp[n], w = width_of(sizep[n]);
      if (grafp[n] && d >= 0 && d < 8 * w && ((grafp[n] >> (7 - d / w)) & 1)) pl |= (u8)(1 << n);
      int dm = cc - hposm[n], wm = width_of((u8)(sizem >> (2 * n)));
      if (dm >= 0 && dm < 2 * wm && ((grafm >> (2 * n + 1 - dm / wm)) & 1)) ms |= (u8)(1 << n);
    }
    // the collisions (a hi-res pixel counts as PF2)
    u8 pfbit = pf == 0 ? 0 : pf == 5 ? 4 : (u8)(1 << (pf - 1));
    for (int n = 0; n < 4; n++) {
      if (pl & (1 << n)) { ppf[n] |= pfbit; ppl[n] |= (u8)(pl & ~(1 << n)); }
      if (ms & (1 << n)) { mpf[n] |= pfbit; mpl[n] |= pl; }
    }
    u8 c;
    u8 pfc = pf == 0 ? colbk : pf == 5 ? (u8)((colpf[2] & 0xF0) | (colpf[1] & 0x0F)) : colpf[pf - 1];
    int fifth = (prior & 0x10) && ms;
    u8 who = (u8)(pl | (fifth ? 0 : ms)), first = who & 1 ? 0 : who & 2 ? 1 : who & 4 ? 2 : 3;
    if (!who && !fifth) c = pfc;
    else {
      u8 plc = who ? colpm[first] : colpf[3];
      int pf_front = pf != 0 && ((prior & 4) || ((prior & 2) && first >= 2) || ((prior & 8) && (pf == 1 || pf == 2)));
      c = pf_front ? pfc : plc;
    }
    out[x] = c;
  }
}
