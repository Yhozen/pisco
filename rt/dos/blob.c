// SPDX-License-Identifier: GPL-2.0-or-later
// Code a DOS program loads from a file and far-calls through a selector of its own (HMI's sound drivers): lifted
// with the program at a home address each (crates/lifter/src/dos.rs BLOBS). A far call to a selector whose base is
// not 0 finds which driver that memory holds by its first bytes and runs the lifted one; while it runs, a near
// call to one of its offsets (its table of functions) is to its home.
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

// ---- code a 32-bit program makes as it runs ----
// Daggerfall scales a picture (an item of the inventory) by writing the code of one row, for each column the byte to
// read, its tests and its stores, into memory it allocated (0x1C094A of its code), and calling it for each row. The
// lifter cannot have seen that code: this runs it, an instruction at a time. Only the forms that routine writes are here.
// Any other ends the program with its bytes, as a call to no lifted function always did.
int dos_call_made(Cpu *c, u32 t) {
  const u32 ds = (u32)c->sb[3], esi = (u32)R[RSI], edi = (u32)R[RDI], ebx = (u32)R[RBX];
  u32 ip = t, eax = (u32)R[RAX]; int zf = 0, last = 0, n = 0; u8 seen = 0;   // last: what set the flags last (1 or, 2 cmp), on seen
  #define B(k) M8(ip + (k))
  // (each row begins so; one whose columns all have no width is a `ret` alone. Another program's fault is told as before)
  if (B(0) != 0xC3 && (B(0) != 0x8A || B(1) != 0x86)) return 0;
  for (;; n++) switch (B(0)) {
    case 0x8A:
      if (B(1) == 0x86) { eax = (eax & ~0xFFu) | M8(ds + esi + M32(ip + 2)); ip += 6; continue; }   // mov al,[esi+n]
      if (B(1) == 0xE0) { eax = (eax & ~0xFF00u) | (eax & 0xFF) << 8; ip += 2; continue; }            // mov ah,al
      goto unknown;
    case 0x0A: if (B(1) != 0xC0) goto unknown; seen = (u8)eax; last = 1; zf = !seen; ip += 2; continue;   // or al,al
    case 0x3C: if (B(1) != 0xFF) goto unknown; seen = (u8)eax; last = 2; zf = seen == 0xFF; ip += 2; continue;   // cmp al,0FFh
    case 0x74: if (!last) goto unknown; ip += 2 + (zf ? (u32)(s32)(s8)B(1) : 0); continue;                  // jz
    case 0xD7: eax = (eax & ~0xFFu) | M8(ds + ebx + (eax & 0xFF)); ip++; continue;                         // xlatb
    case 0x88: if (B(1) != 0x87) goto unknown; M8(ds + edi + M32(ip + 2)) = (u8)eax; ip += 6; continue;        // mov [edi+n],al
    case 0x66: if (B(1) != 0x89 || B(2) != 0x87) goto unknown; M16(ds + edi + M32(ip + 3)) = (u16)eax; ip += 7; continue;   // mov [edi+n],ax
    case 0xC3: {                                                                                         // ret
      Flags f; eflags_set(c, &f, c->eflags);
      if (last == 1) (void)logic8(&f, seen); else if (last == 2) (void)sub8(&f, seen, 0xFF, 0);
      c->eflags = eflags_get(c, &f); R[RAX] = eax; dos_budget -= n;
      dos_ret(c, POP32()); return 1;
    }
    default: unknown:
      rt_log("dos: code the program made at 0x%x runs into an instruction that is not known, at 0x%x: %02x %02x %02x %02x", t, ip, B(0), B(1), B(2), B(3)); return 0;
  }
  #undef B
}
