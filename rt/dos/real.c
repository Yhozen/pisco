// SPDX-License-Identifier: GPL-2.0-or-later
// A 16-bit DOS program in real mode (crates/lifter/src/dos16.rs; the header real.h): its start, as DOS loads it (the
// PSP, the environment, the MZ file's image relocated, or unpacked when PKLITE packed it), the loop that enters lifted
// code by CS:IP, interrupts through the table at 0, and expanded memory (int 67h). The services behind the interrupts
// are the DOS runtime's (int21.c, bios.c, irq.c), which look at `dos_real` where a real-mode pointer differs.
// Memory is the first megabyte and the 64 KiB above it, as it is on the machine: a segment is its paragraph.
#include "dos.h"
#include "gpu_ring.h"
#include "real.h"

extern const D16Def rt_dos16 __attribute__((weak));
extern const D16Entry d16_entries[] __attribute__((weak)); extern const unsigned d16_entry_count __attribute__((weak));
extern const D16Unit d16_units[] __attribute__((weak)); extern const unsigned d16_unit_count __attribute__((weak));

#define PSP_SEG (D16_LOAD - 0x10)
#define ENV_SEG 0x60
#define TOP_SEG 0x9FC0        // the first paragraph past conventional memory (639 KiB: the BIOS keeps one)
#define BIOS_SEG 0xF000       // the runtime's handlers: vector n at F000:E000 + 4n, and where an interrupt it calls returns
#define BIOS_VEC(n) (0xE000 + 4 * (n))
#define BIOS_BACK 0xDFF0
#define EMS_SEG 0xC800        // the expanded memory driver: its name at C800:000A, as programs look for it
#define EMS_ENTRY 0x20

int dos_real;
u32 d16_ip, d16_depth;

// ---- which lifted code is at CS:IP ----
static int find(u64 at) {
  int lo = 0, hi = (int)d16_entry_count - 1;
  while (lo <= hi) { int m = (lo + hi) / 2; u64 a = d16_entries[m].at; if (a == at) return m; if (a < at) lo = m + 1; else hi = m - 1; }
  return -1;
}
// the driver the program loaded at a segment, by its first bytes (its table and its name): 1 and on, or 0
static u32 unit_at(u16 cs) {
  static struct { u16 cs, unit; } seen[16]; static unsigned next;
  const u8 *p = (const u8 *)GP((u32)cs << 4);
  for (int i = 0; i < 16; i++) if (seen[i].unit && seen[i].cs == cs) { const D16Unit *u = &d16_units[seen[i].unit - 1]; if (!memcmp(p, u->head, u->known)) return seen[i].unit; }
  for (u32 k = 0; k < d16_unit_count; k++) if (!memcmp(p, d16_units[k].head, d16_units[k].known)) {
    rt_log("dos: %s, loaded at %04x:0000, runs lifted", d16_units[k].name, cs);
    seen[next].cs = cs; seen[next].unit = (u16)(k + 1); next = (next + 1) & 15;
    return k + 1;
  }
  return 0;
}
static void bios(Cpu *c, u32 n);
static void ems(Cpu *c);
static void iret(Cpu *c) { d16_ip = POP16S(); u16 cs = POP16S(); D16_SEG(c, 1, cs); u32 fl = POP16S(); d16_set_flags(c, &c->jf, fl); }
// ---- code the program writes as it runs ----
// Arena scales a picture (a wall, a creature, an item) by writing the code of one row, the bytes to read, look up and
// store, into a buffer of its data (0:7A2B and 0:9546 of its code), and calling it for each row. The lifter cannot have
// seen that code, nor the runs of stores that fill a row or a column of the screen (written at 0:DE1F, cut to length with
// a `retf`): this runs it, an instruction at a time. Only the forms those two routines write are here; any other
// stops the program with its bytes. A `jz` may use the zero flag of any of them, so each keeps it as the CPU would.
static int made(Cpu *c) {
  const u8 *code = (const u8 *)GP(c->sb[1]); const u64 ds = c->sb[3], es = c->sb[0], fs = c->sb[4];
  u16 ip = (u16)d16_ip, ax = (u16)R[RAX], bx = (u16)R[RBX], si = (u16)R[RSI], di = (u16)R[RDI]; int zf = (int)c->jf.zf, n = 0; const int step = c->jf.df ? -1 : 1;
  #define AT(k) code[(u16)(ip + (k))]
  #define IMM16 ((u16)(AT(2) | AT(3) << 8))
  #define SET_AL(v) (ax = (u16)((ax & 0xFF00) | (u8)(v)))
  #define SET_BH(v) (bx = (u16)((bx & 0xFF) | (u8)(v) << 8))
  for (;; n++) {
    switch (AT(0)) {
    case 0xAC: SET_AL(M8(ds + si)); si = (u16)(si + step); ip++; continue;                               // lodsb
    case 0xAA: M8(es + di) = (u8)ax; di = (u16)(di + step); ip++; continue;                                // stosb
    case 0xAB: M16(es + di) = ax; di = (u16)(di + 2 * step); ip++; continue;                                 // stosw
    case 0x46: zf = !++si; ip++; continue;
    case 0x4E: zf = !--si; ip++; continue;
    case 0x47: zf = !++di; ip++; continue;
    case 0x24: SET_AL(ax & AT(1)); zf = !(u8)ax; ip += 2; continue;                                       // and al,n
    case 0x74: ip = (u16)(ip + 2 + (zf ? (s8)AT(1) : 0)); continue;                         // jz
    case 0x75: ip = (u16)(ip + 2 + (zf ? 0 : (s8)AT(1))); continue;                         // jnz
    case 0xE9: ip = (u16)(ip + 3 + (AT(1) | AT(2) << 8)); continue;                         // jmp
    case 0x08:
      if (AT(1) == 0xC0) zf = !(u8)ax; else if (AT(1) == 0xFF) zf = !(bx >> 8); else break;   // or al,al; or bh,bh
      ip += 2; continue;
    case 0x83:
      if (AT(1) == 0xC7) zf = !(di = (u16)(di + (s8)AT(2))); else if (AT(1) == 0xEF) zf = !(di = (u16)(di - (s8)AT(2))); else if (AT(1) == 0xC6) zf = !(si = (u16)(si + (s8)AT(2))); else break;
      ip += 3; continue;
    case 0x86: if (AT(1) != 0xC4) break; ax = (u16)(ax << 8 | ax >> 8); ip += 2; continue;   // xchg al,ah
    case 0xC1: if (AT(1) != 0xE8) break; ax = (u16)((u32)ax >> (AT(2) & 31)); if (AT(2) & 31) zf = !ax; ip += 3; continue;   // shr ax,n
    case 0x88:
      if (AT(1) == 0xC4) ax = (u16)((ax & 0xFF) | ax << 8); else if (AT(1) == 0xC7) SET_BH(ax); else break;   // mov ah,al; mov bh,al
      ip += 2; continue;
    case 0x8A:
      if (AT(1) == 0x04) { SET_AL(M8(ds + si)); ip += 2; continue; }
      if (AT(1) == 0x3C) { SET_BH(M8(ds + si)); ip += 2; continue; }
      if (AT(1) == 0x84) { SET_AL(M8(ds + (u16)(si + IMM16))); ip += 4; continue; }
      break;
    case 0x8B: if (AT(1) != 0x84) break; ax = M16(ds + (u16)(si + IMM16)); ip += 4; continue;
    case 0x64:
      if (AT(1) == 0xD7) { SET_AL(M8(fs + (u16)(bx + (u8)ax))); ip += 2; continue; }        // fs xlatb
      if (AT(1) == 0x8A && AT(2) == 0x07) { SET_AL(M8(fs + bx)); ip += 3; continue; }
      break;
    case 0x26:
      if (AT(1) == 0x88 && AT(2) == 0x05) { M8(es + di) = (u8)ax; ip += 3; continue; }
      if (AT(1) == 0x88 && AT(2) == 0x85) { M8(es + (u16)(di + (u16)(AT(3) | AT(4) << 8))) = (u8)ax; ip += 5; continue; }
      if (AT(1) == 0x8A && AT(2) == 0x1D) { bx = (u16)((bx & 0xFF00) | M8(es + di)); ip += 3; continue; }
      break;
    case 0x66:                                                                              // mov [di+n],eax; mov [di+n],ebx
      if (AT(1) == 0x89 && (AT(2) == 0x85 || AT(2) == 0x9D)) {
        M32(ds + (u16)(di + (u16)(AT(3) | AT(4) << 8))) = AT(2) == 0x85 ? ((u32)R[RAX] & 0xFFFF0000u) | ax : ((u32)R[RBX] & 0xFFFF0000u) | bx;
        ip += 5; continue;
      }
      break;
    case 0xCB: {                                                                            // retf
      R16_SET(RAX, ax); R16_SET(RBX, bx); R16_SET(RSI, si); R16_SET(RDI, di); c->jf.zf = (u8)zf; dos_budget -= n;
      d16_ip = POP16S(); u16 cs = POP16S(); D16_SEG(c, 1, cs);
      return 1;
    }
    }
    if (n) rt_log("dos: code the program wrote at %04x:%04x runs into an instruction that is not known, at %04x", c->sel[1], (u16)d16_ip, ip);
    d16_ip = ip; return 0;
  }
}
void d16_enter(Cpu *c) {
  static struct { u32 at; int entry; } fast[4096];   // (the program's own entries: those of a driver depend on where it is)
  u32 at = (u32)c->sel[1] << 16 | (u16)d16_ip, h = (at ^ at >> 13) & 4095;
  int k = fast[h].at == at ? fast[h].entry - 1 : -1;
  if (k < 0) {
    if (at == (u32)PSP_SEG << 16) dos_exit(0);   // (a far return to the PSP's first bytes, int 20h: how a program of DOS 1 ends)
    if (c->sel[1] == BIOS_SEG && d16_ip >= BIOS_VEC(0) && d16_ip < BIOS_VEC(256)) { bios(c, (d16_ip - BIOS_VEC(0)) / 4); return; }
    if (c->sel[1] == EMS_SEG && d16_ip == EMS_ENTRY) { ems(c); iret(c); return; }
    k = find(at);
    if (k >= 0) { fast[h].at = at; fast[h].entry = k + 1; }
    else { u32 u = unit_at(c->sel[1]); if (u) k = find((u64)u << 32 | (u16)d16_ip); }
  }
  if (k < 0 && made(c)) return;
  if (k < 0) {
    const u8 *b = (const u8 *)GP(c->sb[1] + d16_ip); u32 sp = (u32)c->sb[2] + (u16)R[RSP];
    rt_log("dos: ax %04x bx %04x cx %04x dx %04x si %04x di %04x bp %04x sp %04x ds %04x es %04x ss %04x; stack %04x %04x %04x %04x %04x %04x", (u16)R[RAX], (u16)R[RBX], (u16)R[RCX], (u16)R[RDX], (u16)R[RSI], (u16)R[RDI],
           (u16)R[RBP], (u16)R[RSP], c->sel[3], c->sel[0], c->sel[2], M16(sp), M16(sp + 2), M16(sp + 4), M16(sp + 6), M16(sp + 8), M16(sp + 10));
    rt_fatal("dos: no lifted code at %04x:%04x (in the program: %04x:%04x, [code] entries 0x%04x%04x): %02x %02x %02x %02x %02x %02x %02x %02x", c->sel[1], d16_ip, (u16)(c->sel[1] - D16_LOAD), d16_ip, (u16)(c->sel[1] - D16_LOAD), d16_ip,
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
  }
  const D16Entry *e = &d16_entries[k];
  c->resume = e->inside ? (u16)d16_ip : 0;
  e->fn(c);
}

// ---- interrupts ----
static int answered(u32 n) { return n == 0x10 || n == 0x16 || n == 0x1A || n == 0x20 || n == 0x21 || n == 0x2F || n == 0x33 || n == 0x11 || n == 0x12 || n == 0x15; }
// a vector of the runtime's, entered as a handler: what the BIOS or DOS does, and its iret, which gives back CF and ZF
static void service(Cpu *c, u32 n) {
  switch (n) {
  case 0x00: rt_fatal("dos: divide error at %04x:%04x", M16(c->sb[2] + (u16)(R[RSP] + 2)), M16(c->sb[2] + (u16)R[RSP]));
  case 0x11: R16_SET(RAX, M16(BDA(0x10))); return;
  case 0x12: R16_SET(RAX, M16(BDA(0x13))); return;
  case 0x15: c->jf.cf = 1; R16_SET(RAX, 0x8600 | (u8)R[RAX]); return;   // (no such function: an XT's answer)
  case 0x20: dos_exit(0);
  }
  if (answered(n)) rt_int(c, n, &c->jf); else dos_irq_default(c, n);
}
static void bios(Cpu *c, u32 n) {
  service(c, n);
  u32 sp = (u32)c->sb[2] + (u16)(R[RSP] + 4);
  if (answered(n)) M16(sp) = (u16)((M16(sp) & ~0x41u) | c->jf.cf | (u32)c->jf.zf << 6);
  iret(c);
}
void d16_int(Cpu *c, u32 n, u32 next) {
  u32 v = M32(4 * n);
  dos_budget -= 20;
  if (v == ((u32)BIOS_SEG << 16 | BIOS_VEC(n)) && answered(n)) { d16_ip = next; service(c, n); return; }   // (nobody between: no frame)
  PUSH16S(d16_flags(c, &c->jf)); PUSH16S(c->sel[1]); PUSH16S(next);
  dos_if = 0; D16_SEG(c, 1, v >> 16); d16_ip = (u16)v;
  D16_ENTER(c);
}
void d16_changed(Cpu *c, u32 ip) {
  const u8 *b = (const u8 *)GP(c->sb[1] + ip);
  rt_fatal("dos: the program has written over the instruction at %04x:%04x (in the program: %04x:%04x), and it is lifted as it was: now %02x %02x %02x %02x %02x %02x %02x %02x", c->sel[1], ip, (u16)(c->sel[1] - D16_LOAD), ip, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}
// an interrupt of the hardware's (irq.c): the handler runs to its iret, which returns to a place of the runtime's
void d16_vector(Cpu *c, u32 n) {
  u16 cs = c->sel[1]; u32 ip = d16_ip, depth = d16_depth, v = M32(4 * n); u16 sp = (u16)R[RSP]; u64 resume = c->resume;
  PUSH16S(d16_flags(c, &c->jf)); PUSH16S(BIOS_SEG); PUSH16S(BIOS_BACK);
  dos_if = 0; D16_SEG(c, 1, v >> 16); d16_ip = (u16)v; d16_depth = 0;
  while (c->sel[1] != BIOS_SEG || d16_ip != BIOS_BACK) d16_enter(c);
  if ((u16)R[RSP] != sp) { static int said; if (said++ < 5) rt_log("dos: the handler of interrupt 0x%x left SP at %04x, was %04x", n, (u16)R[RSP], sp); }
  D16_SEG(c, 1, cs); d16_ip = ip; d16_depth = depth; c->resume = resume;
}
void d16_poll(Cpu *c, u32 ip) { u32 was = d16_ip; d16_ip = ip; dos_poll(c); d16_ip = was; }

// ---- expanded memory: LIM EMS 4.0's first functions, 8 MiB, a page frame at E000 ----
// The frame is four windows of 16 KiB. A page mapped into one is copied there and copied back when another takes its
// place: nothing can alias memory here. A page in two windows at once is therefore two copies; it is said once.
#define FRAME_SEG 0xE000
#define EMS_PAGES 512
#define EMS_HANDLES 64
static u8 *ems_page[EMS_HANDLES][EMS_PAGES]; static u16 ems_count[EMS_HANDLES]; static u8 ems_used[EMS_HANDLES]; static u32 ems_taken;
typedef struct { u16 handle, page; } Window;   // page 0xFFFF: nothing mapped
static Window window[4] = {{0, 0xFFFF}, {0, 0xFFFF}, {0, 0xFFFF}, {0, 0xFFFF}}, saved[EMS_HANDLES][4];
static u8 *ems_at(Window w) { return w.page != 0xFFFF && w.handle < EMS_HANDLES && w.page < ems_count[w.handle] ? ems_page[w.handle][w.page] : 0; }
static void ems_map(u32 k, Window w) {
  void *frame = (void *)GP(((u32)FRAME_SEG << 4) + k * 0x4000);
  if (window[k].handle == w.handle && window[k].page == w.page) return;
  u8 *old = ems_at(window[k]); if (old) memcpy(old, frame, 0x4000);
  u8 *now = ems_at(w);
  for (u32 j = 0; now && j < 4; j++) if (j != k && window[j].handle == w.handle && window[j].page == w.page) {
    static int said; if (!said++) rt_log("dos: EMS page %u of handle %u is mapped twice: two copies here", w.page, w.handle);
    memcpy(now, (void *)GP(((u32)FRAME_SEG << 4) + j * 0x4000), 0x4000);
  }
  if (now) memcpy(frame, now, 0x4000);
  window[k] = now ? w : (Window){0, 0xFFFF};
}
static void ems_forget(u32 h) {
  for (u32 k = 0; k < 4; k++) if (window[k].handle == h) window[k].page = 0xFFFF;
  for (u32 i = 0; i < ems_count[h]; i++) { free(ems_page[h][i]); ems_page[h][i] = 0; }
  ems_taken -= ems_count[h]; ems_count[h] = 0;
}
static int ems_resize(u32 h, u32 n) {
  if (n > EMS_PAGES || ems_taken - ems_count[h] + n > EMS_PAGES) return 0;
  for (u32 i = ems_count[h]; i < n; i++) if (!(ems_page[h][i] = calloc(1, 0x4000))) { while (i-- > ems_count[h]) free(ems_page[h][i]); return 0; }
  for (u32 i = n; i < ems_count[h]; i++) {
    for (u32 k = 0; k < 4; k++) if (window[k].handle == h && window[k].page == i) window[k].page = 0xFFFF;
    free(ems_page[h][i]); ems_page[h][i] = 0;
  }
  ems_taken += n - ems_count[h]; ems_count[h] = (u16)n;
  return 1;
}
static void ems(Cpu *c) {
  u8 ah = (u8)(R[RAX] >> 8), al = (u8)R[RAX]; u16 bx = (u16)R[RBX], dx = (u16)R[RDX]; u8 st = 0;
  int known = dx < EMS_HANDLES && ems_used[dx];
  switch (ah) {
  case 0x40: break;
  case 0x41: R16_SET(RBX, FRAME_SEG); break;
  case 0x42: R16_SET(RBX, EMS_PAGES - ems_taken); R16_SET(RDX, EMS_PAGES); break;
  case 0x43: {
    u32 h = 1; while (h < EMS_HANDLES && ems_used[h]) h++;
    if (!bx) st = 0x89; else if (h == EMS_HANDLES) st = 0x85; else if (bx > EMS_PAGES) st = 0x87; else if (!ems_resize(h, bx)) st = 0x88;
    else { ems_used[h] = 1; R16_SET(RDX, h); DOS_LOG("dos: EMS handle %u: %u pages", h, bx); }
    break;
  }
  case 0x44: if (al > 3) st = 0x8B; else if (bx == 0xFFFF) ems_map(al, (Window){0, 0xFFFF}); else if (!known) st = 0x83; else if (bx >= ems_count[dx]) st = 0x8A; else ems_map(al, (Window){dx, bx}); break;
  case 0x45: if (!known) st = 0x83; else { ems_forget(dx); ems_used[dx] = 0; } break;
  case 0x46: R[RAX] = (R[RAX] & ~0xFFull) | 0x40; break;
  case 0x47: if (dx < EMS_HANDLES) memcpy(saved[dx], window, sizeof window); break;
  case 0x48: if (dx < EMS_HANDLES) for (u32 k = 0; k < 4; k++) ems_map(k, saved[dx][k]); break;
  case 0x4B: { u32 n = 1; for (u32 h = 1; h < EMS_HANDLES; h++) n += ems_used[h]; R16_SET(RBX, n); break; }
  case 0x4C: if (!known) st = 0x83; else R16_SET(RBX, ems_count[dx]); break;
  case 0x4E: {   // the page map: got into ES:DI, set from DS:SI, or its size (four windows of 4 bytes)
    u32 to = (u32)(c->sb[0] + (u16)R[RDI]), from = (u32)(c->sb[3] + (u16)R[RSI]); Window w[4];
    if (al > 3) { st = 0x8F; break; }
    if (al == 3) { R[RAX] = (R[RAX] & ~0xFFull) | sizeof window; break; }
    if (al) memcpy(w, (void *)GP(from), sizeof w);
    if (al != 1) memcpy((void *)GP(to), window, sizeof window);
    if (al) for (u32 k = 0; k < 4; k++) ems_map(k, w[k]);
    break;
  }
  case 0x51: if (!known) st = 0x83; else if (!ems_resize(dx, bx)) st = 0x88; else R16_SET(RBX, ems_count[dx]); break;
  default: rt_log("dos: EMS function 0x%02x is not answered", ah); if (dos_strict()) rt_fatal("dos: EMS function 0x%02x not answered (SW_STRICT)", ah); st = 0x84;
  }
  R[RAX] = (R[RAX] & ~0xFF00ull) | (u64)st << 8;
}

// ---- the program's file ----
// PKLITE 1.12 (large, extra compression), as dos16.rs pklite() unpacks it: codes from the stub's own tables
typedef struct { const u8 *p, *end; u16 bits; u8 left; } Pk;
static u32 pk_byte(Pk *k) { if (k->p >= k->end) rt_fatal("dos: %s: the packed program ends early", dos_exe); return *k->p++; }
static u32 pk_word(Pk *k) { u32 l = pk_byte(k); return l | pk_byte(k) << 8; }
static u32 pk_bit(Pk *k) { u32 b = k->bits & 1; k->bits >>= 1; if (!--k->left) { k->bits = (u16)pk_word(k); k->left = 16; } return b; }
static u32 pk_more(Pk *k, u32 n) { return n << 1 | pk_bit(k); }
static u32 pklite(const u8 *body, u32 size, u8 *out, u32 room) {
  const u8 *t = body + 0x252; Pk k = { body + 0x290, body + size, 0, 16 }; u32 n = 0;
  if (size < 0x300) rt_fatal("dos: %s is cut short", dos_exe);
  k.bits = (u16)pk_word(&k);
  for (;;) {
    if (n + 300 > room) rt_fatal("dos: %s unpacks to more than there is memory for", dos_exe);
    if (!pk_bit(&k)) { u32 b = pk_byte(&k); out[n++] = (u8)(b ^ k.left); continue; }
    u32 len = pk_bit(&k); len = pk_more(&k, len);
    if (len < 2) {
      len = pk_more(&k, len);
      if (len) { len = pk_more(&k, len); if (len >= 5) len = pk_more(&k, len); }
      if (len <= 12) len = t[len];
      else {
        len = pk_more(&k, len & 3); if (len >= 5) len = pk_more(&k, len);
        if (len <= 12) len = t[11 + len];
        else { len = pk_more(&k, len & 3); if (len >= 5) len = pk_more(&k, len); len = t[22 + len]; }
        if (len == 0x19) { u32 more = pk_byte(&k); if (more == 0xFF) break; if (more == 0xFE) continue; len += more; }
      }
    }
    u32 hi = 0;
    if (len != 2 && !pk_bit(&k)) {
      hi = pk_bit(&k); hi = pk_more(&k, hi); hi = pk_more(&k, hi);
      if (hi >= 2) hi = pk_more(&k, hi);
      if (hi >= 8) hi = pk_more(&k, hi);
      hi = hi < 0x17 ? t[38 + hi] : pk_more(&k, hi) & 0xDF;
    }
    u32 back = hi << 8 | pk_byte(&k);
    if (!back || back > n) rt_fatal("dos: %s: a packed program that refers to before its start", dos_exe);
    for (; len; len--, n++) out[n] = out[n - back];
  }
  for (u32 seg = 0, m; (m = pk_word(&k)) != 0xFFFF;) {
    if (!m) continue;
    for (; m; m--) { u32 at = (seg << 4) + pk_word(&k); if (at + 2 <= n) *(u16a *)(out + at) += D16_LOAD; }
    seg += 0xFFF;
  }
  return n;
}
static void load(void) {
  static u8 h[0x200]; u32 len = (u32)strlen(dos_exe);
  if (host_read_file(dos_exe, len, 0, sizeof h, (uptr)h) < 0x1C || h[0] != 'M' || h[1] != 'Z') rt_fatal("dos: cannot read %s", dos_exe);
  #define H(o) (*(u16a *)(h + (o)))
  u32 head = H(8) * 16u, end = H(4) * 512u - (H(2) ? 512u - H(2) : 0), size = end - head; u8 *to = (u8 *)GP(D16_LOAD << 4);
  u32 room = (TOP_SEG - D16_LOAD) << 4;
  if (end <= head) rt_fatal("dos: %s: its MZ header's sizes are not a program's", dos_exe);
  u8 *body = malloc(size); if (!body) rt_fatal("dos: no memory to read %s", dos_exe);
  size = (u32)host_read_file(dos_exe, len, head, size, (uptr)body);
  if (!memcmp(h + 0x1E, "PKLITE", 6)) size = pklite(body, size, to, room);
  else {
    if (size > room) rt_fatal("dos: %s is larger than conventional memory", dos_exe);
    memcpy(to, body, size);
    for (u32 i = 0; i < H(6); i++) {
      u16 r[2]; if (host_read_file(dos_exe, len, H(0x18) + 4 * i, 4, (uptr)r) != 4) rt_fatal("dos: cannot read %s", dos_exe);
      u32 at = ((u32)r[1] << 4) + r[0]; if (at + 2 <= size) *(u16a *)(to + at) += D16_LOAD;
    }
  }
  free(body);
  // the memory DOS gives it: its file's image and what its header asks for at most (nothing asked: all there is)
  u32 most = H(0xC) > H(0xA) ? H(0xC) : H(0xA);
  if (most) dos_mem_program((end - head + 15) / 16 + 0x10 + most);
  u32 sum = 0x811C9DC5u; for (u32 i = 0; i < size; i++) sum = (sum ^ to[i]) * 0x01000193u;
  if (size != rt_dos16.size || sum != rt_dos16.sum) rt_fatal("dos: %s is not the program this was lifted from", dos_exe);
}

int d16_present(void) { return &rt_dos16 != 0; }
void d16_start(Cpu *c, int argc, char **argv) {
  dos_real = 1;
  load();
  dos_files_init(); dos_sb_init();   // (the app's folder and the sound card: the environment says both)
  dos_low_memory(argc, argv);
  // the vectors: each at an address of the runtime's (unused ones at an iret, by which programs know there is no driver)
  for (u32 n = 0; n < 256; n++) {
    M32(4 * n) = (u32)BIOS_SEG << 16 | BIOS_VEC(n);
    M8((BIOS_SEG << 4) + BIOS_VEC(n)) = answered(n) ? 0xFB : 0xCF; M8((BIOS_SEG << 4) + BIOS_VEC(n) + 1) = 0xCF;
  }
  M32(4 * 0x67) = (u32)EMS_SEG << 16 | EMS_ENTRY; memcpy((void *)GP((EMS_SEG << 4) + 0xA), "EMMXXXX0", 8);
  M32(4 * 0x1D) = M32(4 * 0x1E) = M32(4 * 0x1F) = 0;   // (tables, not code)
  dos_irq_init(); dos_vga_set_mode(3);
  for (int s = 0; s < 6; s++) D16_SEG(c, s, s == 1 ? rt_dos16.cs : s == 2 ? rt_dos16.ss : s > 3 ? 0 : PSP_SEG);
  R[RSP] = rt_dos16.sp; d16_ip = rt_dos16.ip;
  c->fcw = 0x037F; c->mxcsr = 0x1F80; c->eflags = 0;
  if (rt_trace) rt_log("dos: %s, real mode: %u bytes at %04x:0000, starts at %04x:%04x, stack %04x:%04x, %u places to enter, %u drivers", dos_exe, rt_dos16.size, D16_LOAD, rt_dos16.cs, rt_dos16.ip, rt_dos16.ss, rt_dos16.sp, d16_entry_count, d16_unit_count);
  dos_smc_init();
  for (;;) { d16_depth = 0; if (--dos_budget < 0) d16_poll(c, d16_ip); d16_enter(c); }
}
