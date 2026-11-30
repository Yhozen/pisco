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
