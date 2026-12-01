// SPDX-License-Identifier: GPL-2.0-or-later
// Expanded memory (LIM EMS 4.0, int 67h) for a real-mode program (Arena keeps its world in it): a 64 KiB page frame
// at E000h of four 16 KiB windows, and logical pages from the heap. Mapping a page copies the window's current page
// out and the new one in, so the program sees ordinary memory in the frame. The driver's name, "EMMXXXX0", is where
// a program looks for it: at offset 0Ah of int 67h's segment (start.c puts it in the BIOS's segment, F000h).
#include "dos.h"

#define FRAME 0xE0000u
#define PAGE 0x4000u
#define TOTAL 512          // 8 MiB
#define HANDLES 64
static u8 *pages[TOTAL];   // logical pages, by a global number
static struct { int used; u16 n; u16 first[TOTAL]; char name[8]; } handles[HANDLES];
static int owner[TOTAL];   // the handle a global page belongs to (0: free; handles are numbered from 1)
static int mapped[4] = { -1, -1, -1, -1 };   // the global page each window shows
static u16 frees = TOTAL;

static void unmap(int w) { if (mapped[w] >= 0) memcpy(pages[mapped[w]], (void *)GP(FRAME + PAGE * w), PAGE); mapped[w] = -1; }
static void map(int w, int g) {
  // (a page map from memory that isn't one of ours, or of a page since released: the window unmapped)
  if (g >= TOTAL || g < -1 || (g >= 0 && !owner[g])) { static int said; if (!said++) DOS_LOG("dos: EMS map of window %d to page %d, which no handle has: unmapped", w, g); g = -1; }
  if (mapped[w] == g) return;
  unmap(w);
  if (g >= 0) { if (!pages[g]) pages[g] = calloc(1, PAGE); for (int k = 0; k < 4; k++) if (k != w && mapped[k] == g) unmap(k); memcpy((void *)GP(FRAME + PAGE * w), pages[g], PAGE); }
  mapped[w] = g;
}
static void set_ah(Cpu *c, u8 v) { R[RAX] = (R[RAX] & ~0xFF00ull) | (u64)v << 8; }
static void set16(Cpu *c, int r, u32 v) { R[r] = (R[r] & ~0xFFFFull) | (u16)v; }
// a handle's logical page -> the global page, or -1
static int global(u16 h, u16 l) { return h && h < HANDLES && handles[h].used && l < handles[h].n ? handles[h].first[l] : -1; }
static u8 saved[HANDLES][4][2]; static int saved_g[HANDLES][4];

void dos_int67(Cpu *c) {
  u8 ah = (u8)(R[RAX] >> 8), al = (u8)R[RAX]; u16 bx = (u16)R[RBX], dx = (u16)R[RDX];
  (void)saved;
  set_ah(c, 0);
  switch (ah) {
  case 0x40: return;                                   // status: working
  case 0x41: set16(c, RBX, FRAME >> 4); return;        // the page frame's segment
  case 0x42: set16(c, RBX, frees); set16(c, RDX, TOTAL); return;
  case 0x43: case 0x5A: {                              // allocate BX pages
    int h = 1; while (h < HANDLES && handles[h].used) h++;
    if (h == HANDLES) { set_ah(c, 0x85); return; }
    if (bx > frees) { set_ah(c, 0x87); return; }
    handles[h].used = 1; handles[h].n = 0;
    for (int g = 0; g < TOTAL && handles[h].n < bx; g++) if (!owner[g]) { owner[g] = h; handles[h].first[handles[h].n++] = (u16)g; frees--; }
    set16(c, RDX, (u32)h); DOS_LOG("dos: EMS handle %d, %u pages", h, bx); return;
  }
  case 0x44: {                                         // map: window AL, logical page BX (FFFFh: unmap) of handle DX
    if (al > 3) { set_ah(c, 0x8B); return; }
    if (bx == 0xFFFF) { unmap(al); return; }
    int g = global(dx, bx); if (g < 0) { set_ah(c, dx && dx < HANDLES && handles[dx].used ? 0x8A : 0x83); return; }
    map(al, g); return;
  }
  case 0x45: {                                         // release handle DX
    if (!dx || dx >= HANDLES || !handles[dx].used) { set_ah(c, 0x83); return; }
    for (int k = 0; k < handles[dx].n; k++) { int g = handles[dx].first[k]; for (int w = 0; w < 4; w++) if (mapped[w] == g) mapped[w] = -1; owner[g] = 0; free(pages[g]); pages[g] = 0; frees++; }
    handles[dx].used = 0; handles[dx].n = 0; return;
  }
  case 0x46: R[RAX] = (R[RAX] & ~0xFFull) | 0x40; return;   // version 4.0
  case 0x47: if (dx < HANDLES) for (int w = 0; w < 4; w++) saved_g[dx][w] = mapped[w]; return;   // save the page map
  case 0x48: if (dx < HANDLES) for (int w = 0; w < 4; w++) map(w, saved_g[dx][w]); return;      // restore it
  case 0x4B: { int n = 0; for (int h = 1; h < HANDLES; h++) n += handles[h].used; set16(c, RBX, (u32)n + 1); return; }
  case 0x4C: if (!dx || dx >= HANDLES || !handles[dx].used) { set_ah(c, 0x83); return; } set16(c, RBX, handles[dx].n); return;
  case 0x4E:                                           // the whole page map to (00h) or from (01h) memory, its size (03h)
    if (al == 3) { R[RAX] = (R[RAX] & ~0xFFull) | 16; return; }
    if (al == 0 || al == 2) { u32 a = c->sb[0] + (u16)R[RDI]; for (int w = 0; w < 4; w++) M32(a + 4 * w) = (u32)mapped[w];
      if (getenv("SW_EMS_LOG")) { static int n; if (n++ < 80) DOS_LOG("dos: EMS 4E%02x to %05x: %d %d %d %d", al, a, mapped[0], mapped[1], mapped[2], mapped[3]); } }
    if (al == 1 || al == 2) { u32 a = c->sb[3] + (u16)R[RSI];
      // SW_EMS_LOG: each page map the program hands back, and where it is
      static int lg = -1; if (lg < 0) lg = getenv("SW_EMS_LOG") != 0;
      if (lg) { static int n; int bad = 0; for (int w = 0; w < 4; w++) { int g = (int)M32(a + 4 * w); bad |= g >= TOTAL || g < -1; }
        if (bad || n++ < 40) DOS_LOG("dos: EMS 4E%02x from %04x:%04x (%05x): %d %d %d %d%s", al, (u16)(c->sb[3] >> 4), (u16)R[RSI], a,
          (int)M32(a), (int)M32(a + 4), (int)M32(a + 8), (int)M32(a + 12), bad ? " BAD" : ""); }
      for (int w = 0; w < 4; w++) map(w, (int)M32(a + 4 * w)); }
    return;
  case 0x50: {                                         // map several: CX pairs (logical, window or segment) at DS:SI
    u32 a = c->sb[3] + (u16)R[RSI];
    for (u16 k = 0; k < (u16)R[RCX]; k++) {
      u16 l = M16(a + 4 * k), w = M16(a + 4 * k + 2);
      if (al == 1) w = (u16)((w - (FRAME >> 4)) / (PAGE >> 4));
      if (w > 3) { set_ah(c, 0x8B); return; }
      if (l == 0xFFFF) unmap(w); else { int g = global(dx, l); if (g < 0) { set_ah(c, 0x8A); return; } map(w, g); }
    }
    return;
  }
  case 0x51: {                                         // resize handle DX to BX pages
    if (!dx || dx >= HANDLES || !handles[dx].used) { set_ah(c, 0x83); return; }
    while (handles[dx].n > bx) { int g = handles[dx].first[--handles[dx].n]; for (int w = 0; w < 4; w++) if (mapped[w] == g) mapped[w] = -1; owner[g] = 0; free(pages[g]); pages[g] = 0; frees++; }
    for (int g = 0; g < TOTAL && handles[dx].n < bx; g++) if (!owner[g]) { owner[g] = dx; handles[dx].first[handles[dx].n++] = (u16)g; frees--; }
    if (handles[dx].n < bx) set_ah(c, 0x87);
    return;
  }
  case 0x58: if (al == 1) { set16(c, RCX, 4); return; }   // the frame's windows: 4, at E000h, E400h, E800h, EC00h
    if (al == 0) { u32 a = c->sb[0] + (u16)R[RDI]; for (int w = 0; w < 4; w++) { M16(a + 4 * w) = (u16)((FRAME >> 4) + w * 0x400); M16(a + 4 * w + 2) = (u16)w; } set16(c, RCX, 4); return; }
    break;
  }
  rt_log("dos: EMS function 0x%02x%02x is not answered", ah, al);
  set_ah(c, 0x84);
}
