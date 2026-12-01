// SPDX-License-Identifier: GPL-2.0-or-later
// Code a DOS program loads from a file and far-calls through a selector of its own (HMI's sound drivers): lifted
// with the program at a home address each (crates/lifter/src/dos.rs BLOBS). A far call to a selector whose base is
// not 0 finds which driver that memory holds by its first bytes and runs the lifted one; while it runs, a near
// call to one of its offsets (its table of functions) is to its home.
// A real-mode program's (Arena's Miles drivers): a call or jump to code no lifted function is at, in a code
// segment that holds a driver, runs the driver's lifted code at the same offset of its home.
#include "dos.h"

extern const u32 rt_dos_blobs[]; extern const unsigned rt_dos_blob_count; extern const unsigned char rt_dos_blob_heads[][64];
u32 dos_blob_home, dos_blob_size, dos_blob_delta;

static int blob_at(u32 base) {
  static u32 cache_base[8]; static int cache_k[8]; static unsigned next;
  for (int i = 0; i < 8; i++) if (cache_base[i] == base && base) {
    int k = cache_k[i]; u32 n = rt_dos_blobs[2 * k + 1] < 64 ? rt_dos_blobs[2 * k + 1] : 64;
    if (!memcmp((const void *)GP(base), rt_dos_blob_heads[k], n)) return k;
  }
  for (unsigned k = 0; k < rt_dos_blob_count; k++) {
    u32 n = rt_dos_blobs[2 * k + 1] < 64 ? rt_dos_blobs[2 * k + 1] : 64;
    if (!memcmp((const void *)GP(base), rt_dos_blob_heads[k], n)) {
      cache_base[next & 7] = base; cache_k[next & 7] = (int)k; next++;
      return (int)k;
    }
  }
  return -1;
}

void dos_call_far(Cpu *c, u16 sel, u32 off) {
  u32 base = (sel >> 3) < DESCS ? dos_desc[sel >> 3].base : 0;
  u16 cs = c->sel[1]; u32 home = dos_blob_home, size = dos_blob_size, delta = dos_blob_delta;
  c->sel[1] = sel;
  if (!base) { dos_blob_home = dos_blob_size = 0; dos_blob_delta = 0; rt_call(c, off); }
  else {
    int k = blob_at(base);
    if (k < 0) rt_fatal("dos: a far call to %x:%x (memory at 0x%x), which holds no code the lifter knows", sel, off, base);
    static int said; if (!said++) rt_log("dos: a far call into code the program loaded: %x:%x, base 0x%x, lifted at 0x%x", sel, off, base, rt_dos_blobs[2 * k]);
    dos_blob_home = rt_dos_blobs[2 * k]; dos_blob_size = rt_dos_blobs[2 * k + 1];
    dos_blob_delta = base - dos_blob_home;   // (its patched fields, its own selector: read where it was loaded)
    static int dbg = -1; if (dbg < 0) dbg = getenv("SW_DOS_DRIVER_LOG") != 0;   // (debugging: each call into a driver, and what it returned)
    u32 *a = (u32 *)GP((u32)R[RSP]);
    u32 a2 = a[2], a3 = a[3], a4 = a[4];
    rt_dispatch(c, dos_blob_home + off);
    if (dbg && k == 100) { const u8 *b = off == 0x69a ? (const u8 *)GP(dos_sel_base((u16)a3) + a2) : (const u8 *)"\0\0"; static unsigned n; if (!((b[0] & 0xF0) == 0xB0 && b[1] == 7) && n++ < 5000) { rt_log("dos: driver %d %x(%x:%x, %x) %02x %02x %02x -> %x", k, off, a3 & 0xffff, a2, a4, b[0], off == 0x69a ? b[1] : 0, off == 0x69a ? b[2] : 0, (u32)R[0]); } }
  }
  dos_blob_home = home; dos_blob_size = size; dos_blob_delta = delta; c->sel[1] = cs;
}

int dos_real_blob(Cpu *c, u64 t) {
  if (!dos_real) return 0;
  u32 base = (u32)c->sb[1];
  if (!base || t < base || t - base > 0xFFFF) return 0;
  int k = blob_at(base);
  if (k < 0) return 0;
  u32 home = dos_blob_home, size = dos_blob_size, delta = dos_blob_delta;
  static u32 said; if (k < 32 && !(said & 1u << k)) { said |= 1u << k; rt_log("dos: a call into code the program loaded: %x:%x, lifted at 0x%x", base >> 4, (u32)(t - base), rt_dos_blobs[2 * k]); }
  dos_blob_home = rt_dos_blobs[2 * k]; dos_blob_size = rt_dos_blobs[2 * k + 1]; dos_blob_delta = base - dos_blob_home;
  rt_dispatch(c, dos_blob_home + (t - base));
  dos_blob_home = home; dos_blob_size = size; dos_blob_delta = delta;
  return 1;
}

// ---- code a real-mode program writes at run time ----
// A far call into memory no lifted function is at, in a real-mode program, whose bytes are code the program wrote
// there itself (Arena's 3D view: column drawers built in its data segment at DGROUP:929e, a run of `mov al,[si];
// or al,al; jz; fs: xlat; mov es:[di],al; inc di; add si,n` and a `retf`): run here, an instruction at a time, the
// 8086 instructions such code is made of, until the `retf` (or `ret`) that leaves it. Anything else stops the run
// with its bytes (to add it).
static u16 *r16(Cpu *c, int r) { return (u16 *)&R[r]; }
static u8 *r8(Cpu *c, int r) { return r < 4 ? (u8 *)&R[r] : (u8 *)&R[r - 4] + 1; }
static void zf_sf(Cpu *c, u32 v, int bits) {
  u32 m = bits == 8 ? 0xFF : 0xFFFF; v &= m;
  c->eflags = (c->eflags & ~0x8C5u) | (v ? 0 : 0x40) | (v & (m ^ (m >> 1)) ? 0x80 : 0) | (__builtin_parity(v & 0xFF) ? 0 : 4);
}
// a 16-bit ModR/M's memory operand, linear (seg: the override, else DS, or SS for BP)
static u32 ea16(Cpu *c, u32 *ip, u8 m, int seg) {
  int mod = m >> 6, rm = m & 7; u32 o = 0; int ss = 0;
  switch (rm) {
    case 0: o = *r16(c, RBX) + *r16(c, RSI); break; case 1: o = *r16(c, RBX) + *r16(c, RDI); break;
    case 2: o = *r16(c, RBP) + *r16(c, RSI); ss = 1; break; case 3: o = *r16(c, RBP) + *r16(c, RDI); ss = 1; break;
    case 4: o = *r16(c, RSI); break; case 5: o = *r16(c, RDI); break; case 6: o = *r16(c, RBP); ss = 1; break; case 7: o = *r16(c, RBX); break;
  }
  if (mod == 0 && rm == 6) { o = M16(*ip); *ip += 2; ss = 0; }
  else if (mod == 1) { o += (u32)(signed char)M8(*ip); *ip += 1; }
  else if (mod == 2) { o += M16(*ip); *ip += 2; }
  return (u32)c->sb[seg >= 0 ? seg : ss ? 2 : 3] + (u16)o;
}
int dos_run_written(Cpu *c, u64 t) {
  if (!dos_real || t >= 0x100000) return 0;
  u32 cs = (u32)c->sb[1], ip = (u32)t;   // (linear; CS is the caller's far call's: t - CS is the offset)
  if (ip < cs || ip - cs > 0xFFFF) cs = ip & ~0xFu;
  static int said; if (!said++) rt_log("dos: code the program wrote, run as it is: at 0x%llx (CS %x)", t, cs >> 4);
  for (long n = 0; n < 50000000; n++) {
    int seg = -1, rep = 0; u8 op;
    for (;;) { op = M8(ip++);
      if (op == 0x26) seg = 0; else if (op == 0x2E) seg = 1; else if (op == 0x36) seg = 2; else if (op == 0x3E) seg = 3;
      else if (op == 0x64) seg = 4; else if (op == 0x65) seg = 5; else if (op == 0xF3 || op == 0xF2) rep = op; else break; }
    u8 m; u32 a;
    switch (op) {
      case 0x88: m = M8(ip++); if (m >= 0xC0) *r8(c, m & 7) = *r8(c, m >> 3 & 7); else { a = ea16(c, &ip, m, seg); M8(a) = *r8(c, m >> 3 & 7); } break;
      case 0x89: m = M8(ip++); if (m >= 0xC0) *r16(c, m & 7) = *r16(c, m >> 3 & 7); else { a = ea16(c, &ip, m, seg); M16(a) = *r16(c, m >> 3 & 7); } break;
      case 0x8A: m = M8(ip++); *r8(c, m >> 3 & 7) = m >= 0xC0 ? *r8(c, m & 7) : M8(ea16(c, &ip, m, seg)); break;
      case 0x8B: m = M8(ip++); *r16(c, m >> 3 & 7) = m >= 0xC0 ? *r16(c, m & 7) : M16(ea16(c, &ip, m, seg)); break;
      case 0x08: case 0x0A: case 0x20: case 0x22: case 0x84: case 0x30: case 0x32: {   // or/and/test/xor r8 (register forms)
        m = M8(ip++); if (m < 0xC0) goto bad;
        u8 *d = op & 2 ? r8(c, m >> 3 & 7) : r8(c, m & 7), s = op & 2 ? *r8(c, m & 7) : *r8(c, m >> 3 & 7);
        u8 v = (op & 0xF8) == 0x08 ? *d | s : (op & 0xF8) == 0x30 ? *d ^ s : *d & s; if (op != 0x84) *d = v; zf_sf(c, v, 8); break; }
      case 0x03: case 0x2B: { m = M8(ip++); u16 s = m >= 0xC0 ? *r16(c, m & 7) : M16(ea16(c, &ip, m, seg)); u16 *d = r16(c, m >> 3 & 7);
        u32 v = op == 0x03 ? (u32)*d + s : (u32)*d - s; c->eflags = (c->eflags & ~1u) | (v >> 16 & 1); *d = (u16)v; zf_sf(c, v, 16); break; }
      case 0x40: case 0x41: case 0x42: case 0x43: case 0x44: case 0x45: case 0x46: case 0x47: { u16 *d = r16(c, op & 7); u32 cf = c->eflags & 1; (*d)++; zf_sf(c, *d, 16); c->eflags |= cf; break; }   // (CF kept)
      case 0x48: case 0x49: case 0x4A: case 0x4B: case 0x4C: case 0x4D: case 0x4E: case 0x4F: { u16 *d = r16(c, op & 7); u32 cf = c->eflags & 1; (*d)--; zf_sf(c, *d, 16); c->eflags |= cf; break; }
      case 0x81: case 0x83: { m = M8(ip++); if (m < 0xC0) goto bad; u16 *d = r16(c, m & 7); u16 s = op == 0x83 ? (u16)(short)(signed char)M8(ip++) : M16(ip); if (op == 0x81) ip += 2;
        int k = m >> 3 & 7; u32 v;
        if (k == 0) v = (u32)*d + s; else if (k == 5 || k == 7) v = (u32)*d - s; else if (k == 1) v = *d | s; else if (k == 4) v = *d & s; else if (k == 6) v = *d ^ s; else goto bad;
        c->eflags = (c->eflags & ~1u) | (k == 0 || k == 5 || k == 7 ? v >> 16 & 1 : 0); if (k != 7) *d = (u16)v; zf_sf(c, v, 16); break; }
      case 0xB0: case 0xB1: case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB7: *r8(c, op & 7) = M8(ip++); break;
      case 0xB8: case 0xB9: case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: case 0xBF: *r16(c, op & 7) = M16(ip); ip += 2; break;
      case 0xD7: *r8(c, 0) = M8((u32)c->sb[seg >= 0 ? seg : 3] + (u16)(*r16(c, RBX) + *r8(c, 0))); break;
      case 0xAA: case 0xAC: case 0xA4: case 0xAB: case 0xAD: case 0xA5: {   // stos, lods, movs (bytes or words; DF)
        u32 cnt = rep ? *r16(c, RCX) : 1; int w = op & 1, d = (c->eflags & 0x400 ? -1 : 1) << w; u32 src = (u32)c->sb[seg >= 0 ? seg : 3];
        for (; cnt; cnt--) {
          u32 sa = src + *r16(c, RSI), da = (u32)c->sb[0] + *r16(c, RDI);
          if (op == 0xAC) *r8(c, 0) = M8(sa); else if (op == 0xAD) *r16(c, RAX) = M16(sa);
          else if (op == 0xAA) M8(da) = *r8(c, 0); else if (op == 0xAB) M16(da) = *r16(c, RAX);
          else if (op == 0xA4) M8(da) = M8(sa); else M16(da) = M16(sa);
          if (op == 0xAC || op == 0xAD || op == 0xA4 || op == 0xA5) *r16(c, RSI) += d;
          if (op != 0xAC && op != 0xAD) *r16(c, RDI) += d;
        }
        if (rep) *r16(c, RCX) = 0; break; }
      case 0xFC: c->eflags &= ~0x400u; break;
      case 0xFD: c->eflags |= 0x400u; break;
      case 0x98: *r16(c, RAX) = (u16)(short)(signed char)*r8(c, 0); break;
      case 0x86: case 0x87: { m = M8(ip++); if (m < 0xC0) goto bad;
        if (op == 0x86) { u8 x = *r8(c, m & 7); *r8(c, m & 7) = *r8(c, m >> 3 & 7); *r8(c, m >> 3 & 7) = x; }
        else { u16 x = *r16(c, m & 7); *r16(c, m & 7) = *r16(c, m >> 3 & 7); *r16(c, m >> 3 & 7) = x; } break; }
      case 0x91: case 0x92: case 0x93: case 0x95: case 0x96: case 0x97: { u16 x = *r16(c, RAX); *r16(c, RAX) = *r16(c, op & 7); *r16(c, op & 7) = x; break; }
      case 0x04: case 0x0C: case 0x24: case 0x2C: case 0x34: case 0x3C: { u8 i = M8(ip++), a = *r8(c, 0); u32 v;   // add/or/and/sub/xor/cmp al, imm8
        switch (op) { case 0x04: v = (u32)a + i; break; case 0x0C: v = a | i; break; case 0x24: v = a & i; break; case 0x34: v = a ^ i; break; default: v = (u32)a - i; }
        c->eflags = (c->eflags & ~1u) | (op == 0x04 || op == 0x2C || op == 0x3C ? v >> 8 & 1 : 0); if (op != 0x3C) *r8(c, 0) = (u8)v; zf_sf(c, v, 8); break; }
      case 0x05: case 0x2D: case 0x3D: { u16 i = M16(ip); ip += 2; u32 v = op == 0x05 ? (u32)*r16(c, RAX) + i : (u32)*r16(c, RAX) - i;
        c->eflags = (c->eflags & ~1u) | (v >> 16 & 1); if (op != 0x3D) *r16(c, RAX) = (u16)v; zf_sf(c, v, 16); break; }
      case 0x80: { m = M8(ip++); if (m < 0xC0) goto bad; u8 *d = r8(c, m & 7), i = M8(ip++); int k = m >> 3 & 7; u32 v;
        if (k == 0) v = (u32)*d + i; else if (k == 5 || k == 7) v = (u32)*d - i; else if (k == 1) v = *d | i; else if (k == 4) v = *d & i; else if (k == 6) v = *d ^ i; else goto bad;
        c->eflags = (c->eflags & ~1u) | (k == 0 || k == 5 || k == 7 ? v >> 8 & 1 : 0); if (k != 7) *d = (u8)v; zf_sf(c, v, 8); break; }
      case 0xD0: case 0xD1: case 0xC0: case 0xC1: {   // shl/shr/sar of a register, by 1 or an imm8
        m = M8(ip++); if (m < 0xC0) goto bad; int n = op >= 0xD0 ? 1 : M8(ip++) & 31, k = m >> 3 & 7, w = op & 1; if (!n) break;
        u32 x = w ? *r16(c, m & 7) : *r8(c, m & 7), v, cf;
        if (k == 4 || k == 6) { v = x << n; cf = v >> (w ? 16 : 8) & 1; }
        else if (k == 5) { v = x >> n; cf = x >> (n - 1) & 1; }
        else if (k == 7) { int sx = w ? (short)x : (signed char)x; v = (u32)(sx >> n); cf = (u32)(sx >> (n - 1)) & 1; } else goto bad;
        if (w) *r16(c, m & 7) = (u16)v; else *r8(c, m & 7) = (u8)v; c->eflags = (c->eflags & ~1u) | cf; zf_sf(c, v, w ? 16 : 8); break; }
      case 0x90: break;
      case 0x74: case 0x75: case 0xEB: case 0xE2: case 0x72: case 0x73: case 0x76: case 0x77: case 0x78: case 0x79: case 0xE3: {
        signed char d = (signed char)M8(ip++); int go;
        u32 f = c->eflags; int zf = !!(f & 0x40), cf = f & 1, sf = !!(f & 0x80);
        switch (op) { case 0x74: go = zf; break; case 0x75: go = !zf; break; case 0xEB: go = 1; break; case 0x72: go = cf; break; case 0x73: go = !cf; break;
          case 0x76: go = cf || zf; break; case 0x77: go = !cf && !zf; break; case 0x78: go = sf; break; case 0x79: go = !sf; break;
          case 0xE3: go = !*r16(c, RCX); break; default: go = --*r16(c, RCX) != 0; }
        if (go) ip = cs + (u16)(ip - cs + d); break; }
      case 0xCB: { u16 o = RPOP16(); u16 g = RPOP16(); dos_rt = ((u32)g << 4) + o; dos_rt_cs = (u32)g << 4; return 1; }
      case 0xC3: { u16 o = RPOP16(); dos_rt = cs + o; dos_rt_cs = cs; return 1; }
      default: goto bad;
    }
    continue;
  bad:
    { rt_log("dos: code the program wrote: %02x %02x %02x %02x at 0x%x (from 0x%llx) is not run here", M8(ip - 1), M8(ip), M8(ip + 1), M8(ip + 2), ip - 1, t);
      rt_fatal("dos: an instruction of code the program wrote"); }
  }
  rt_fatal("dos: code the program wrote at 0x%llx ran 50 million instructions", t);
  return 1;
}
