// SPDX-License-Identifier: GPL-2.0-or-later
// DPMI 0.9 (int 31h), the DOS extender's interface, for a program that is already in protected mode: selectors
// (seg.c), DOS memory below 1 MiB, extended memory (the runtime's heap: a guest address is a linear address),
// interrupt vectors (irq.c) and calls of real-mode services (int 10h, 33h...: answered here, in C, from the same
// functions as the program's own `int`).
#include "dos.h"

#define AX ((u16)R[RAX])
static void set16(Cpu *c, int r, u32 v) { R[r] = (R[r] & ~0xFFFFull) | (u16)v; }
static void fail(Cpu *c, Flags *f, u16 err) { f->cf = 1; set16(c, RAX, err); }

// ---- DOS memory: a first-fit list of blocks in paragraphs ----
typedef struct { u16 seg, paras, sel; } Block;
static Block blocks[128]; static int nblocks;
static int dos_alloc(u32 paras, u16 *seg) {
  u32 at = DOS_HEAP_LO >> 4;
  for (;;) {
    int clash = 0;
    for (int i = 0; i < nblocks; i++) if (at < (u32)blocks[i].seg + blocks[i].paras && blocks[i].seg < at + paras) { at = (u32)blocks[i].seg + blocks[i].paras; clash = 1; }
    if (!clash) break;
  }
  if (at + paras > DOS_HEAP_HI >> 4 || nblocks == 128) return 0;
  *seg = (u16)at; blocks[nblocks].seg = (u16)at; blocks[nblocks].paras = (u16)paras; blocks[nblocks++].sel = 0;
  memset((void *)GP((u32)at << 4), 0, paras << 4);
  return 1;
}
static u32 dos_largest(void) {
  u32 best = 0;
  for (u32 at = DOS_HEAP_LO >> 4; at < DOS_HEAP_HI >> 4;) {
    u32 next = DOS_HEAP_HI >> 4; int inside = 0;
    for (int i = 0; i < nblocks; i++) { if (at >= blocks[i].seg && at < (u32)blocks[i].seg + blocks[i].paras) { at = (u32)blocks[i].seg + blocks[i].paras; inside = 1; break; } if (blocks[i].seg > at && blocks[i].seg < next) next = blocks[i].seg; }
    if (inside) continue;
    if (next - at > best) best = next - at;
    at = next;
  }
  return best;
}

// ---- extended memory: blocks from the heap, by handle ----
typedef struct { u32 addr, size; } Mem;
static Mem mems[4096]; static u32 nmems = 1;
static u32 heap_used;
#define HEAP_LIMIT (256u << 20)   // what a program may have: 256 MiB

static void real_int(Cpu *c, u8 n, RealRegs *r) {
  r->flags &= ~1;
  switch (n) {
  case 0x10: dos_int10(c, r, 0); return;
  case 0x16: dos_int16(c, r); return;
  case 0x1A: dos_int1a(c, r); return;
  case 0x33: dos_int33(c, r, 0); return;
  case 0x2F: dos_int2f(c, r); return;
  case 0x21: dos_int21_real(c, r); return;
  case 0x15: if ((r->eax >> 8 & 0xFF) == 0x88) { r->eax = (r->eax & ~0xFFFFu) | 0xFC00; return; } r->flags |= 1; return;   // extended memory (KiB): 63 MiB
  case 0x11: r->eax = (r->eax & ~0xFFFFu) | 0x0026; return;
  case 0x12: r->eax = (r->eax & ~0xFFFFu) | 640; return;
  }
  rt_log("dos: real-mode int 0x%x (ax 0x%x) through DPMI is not answered", n, r->eax & 0xFFFF);
  r->flags |= 1;
}

// ---- processor exceptions (0202h/0203h) ----
static FarPtr exc[32];
// A divide error (the lifter calls this where `div`/`idiv` would fault): the program's handler gets DPMI 0.9's
// 32-bit frame (return EIP:CS, error code, EIP, CS, EFLAGS, ESP, SS) and returns with retf; the run goes on after the
// instruction if that is where the handler sends it (Daggerfall's skips it with EAX and EDX 0)
void dos_divide_error(Cpu *c, u32 ip, u32 next) {
  if (!exc[0].off) rt_trap(ip);
  u32 sp = (u32)R[RSP];
  PUSH32(c->sel[2]); PUSH32(sp); PUSH32(c->eflags | 0x202); PUSH32(SEL_CODE); PUSH32(ip); PUSH32(0); PUSH32(SEL_CODE); PUSH32(0);
  rt_call(c, exc[0].off);   // (its retf pops the return address)
  u32 eip = M32(R[RSP] + 4), esp = M32(R[RSP] + 0x10);
  if (eip != next) rt_fatal("dos: the divide error handler resumes at 0x%x, not after the instruction at 0x%x", eip, ip);
  R[RSP] = esp;
}

void dos_int31(Cpu *c, Flags *f) {
  u16 ax = AX; f->cf = 0;
  if (rt_trace > 1) rt_log("int31 ax=%04x ebx=%x ecx=%x edx=%x", ax, (u32)R[RBX], (u32)R[RCX], (u32)R[RDX]);
  switch (ax) {
  case 0x0000: { u16 s = dos_sel_alloc((u16)R[RCX]); if (!s) { fail(c, f, 0x8011); return; } set16(c, RAX, s); return; }
  case 0x0001: dos_sel_free((u16)R[RBX]); return;
  case 0x0002: { u16 s = dos_sel_for_segment((u16)R[RBX]); if (!s) { fail(c, f, 0x8011); return; } set16(c, RAX, s); return; }
  case 0x0003: set16(c, RAX, 8); return;
  case 0x0006: { u32 b = dos_sel_base((u16)R[RBX]); set16(c, RCX, b >> 16); set16(c, RDX, b); return; }
  case 0x0007: { Desc *d = &dos_desc[((u16)R[RBX] >> 3) % DESCS]; d->base = (u32)(u16)R[RCX] << 16 | (u16)R[RDX]; d->used = d->used ? d->used : 1;
    for (int k = 0; k < 6; k++) if (c->sel[k] == (u16)R[RBX]) rt_wseg(c, (unsigned)k, c->sel[k]); return; }
  case 0x0008: { Desc *d = &dos_desc[((u16)R[RBX] >> 3) % DESCS]; d->limit = (u32)(u16)R[RCX] << 16 | (u16)R[RDX]; return; }
  case 0x0009: { Desc *d = &dos_desc[((u16)R[RBX] >> 3) % DESCS]; d->rights = (u16)R[RCX]; return; }
  case 0x000A: { u16 s = dos_sel_alloc(1); if (!s) { fail(c, f, 0x8011); return; } dos_desc[s >> 3] = dos_desc[((u16)R[RBX] >> 3) % DESCS]; dos_desc[s >> 3].used = 1; set16(c, RAX, s); return; }
  case 0x000B: { Desc *d = &dos_desc[((u16)R[RBX] >> 3) % DESCS]; u32 a = (u32)(c->sb[0] + (u32)R[RDI]); u32 lim = d->limit > 0xFFFFF ? d->limit >> 12 : d->limit;
    M16(a) = (u16)lim; M16(a + 2) = (u16)d->base; M8(a + 4) = (u8)(d->base >> 16); M8(a + 5) = (u8)d->rights; M8(a + 6) = (u8)((d->rights >> 8 & 0xF0) | (lim >> 16 & 0xF) | (d->limit > 0xFFFFF ? 0x80 : 0)); M8(a + 7) = (u8)(d->base >> 24); return; }
  case 0x000C: { Desc *d = &dos_desc[((u16)R[RBX] >> 3) % DESCS]; u32 a = (u32)(c->sb[0] + (u32)R[RDI]);
    u32 lim = M16(a) | (u32)(M8(a + 6) & 0xF) << 16; if (M8(a + 6) & 0x80) lim = lim << 12 | 0xFFF;
    d->base = M16(a + 2) | (u32)M8(a + 4) << 16 | (u32)M8(a + 7) << 24; d->limit = lim; d->rights = (u16)(M8(a + 5) | (M8(a + 6) & 0xF0) << 8); d->used = d->used ? d->used : 1;
    for (int k = 0; k < 6; k++) if (c->sel[k] == (u16)R[RBX]) rt_wseg(c, (unsigned)k, c->sel[k]); return; }
  case 0x0100: {
    u16 seg; u32 paras = (u16)R[RBX];
    if (!dos_alloc(paras, &seg)) { set16(c, RBX, dos_largest()); fail(c, f, 8); return; }
    u16 s = dos_sel_alloc(1); dos_desc[s >> 3].base = (u32)seg << 4; dos_desc[s >> 3].limit = paras * 16 - 1;
    blocks[nblocks - 1].sel = s;
    set16(c, RAX, seg); set16(c, RDX, s);
    DOS_LOG("dos: DOS memory %u paragraphs at %04x (selector %x)", paras, seg, s);
    return;
  }
  case 0x0101: for (int i = 0; i < nblocks; i++) if (blocks[i].sel == (u16)R[RDX]) { dos_sel_free(blocks[i].sel); blocks[i] = blocks[--nblocks]; return; } fail(c, f, 9); return;
  case 0x0102: for (int i = 0; i < nblocks; i++) if (blocks[i].sel == (u16)R[RDX]) { blocks[i].paras = (u16)R[RBX]; dos_desc[blocks[i].sel >> 3].limit = (u32)(u16)R[RBX] * 16 - 1; return; } fail(c, f, 9); return;
  case 0x0200: { u32 v = dos_real_vec[(u8)R[RBX]]; set16(c, RCX, v >> 16); set16(c, RDX, v); return; }
  case 0x0201: dos_real_vec[(u8)R[RBX]] = (u32)(u16)R[RCX] << 16 | (u16)R[RDX]; return;
  case 0x0202: { u8 n = (u8)R[RBX] & 31; set16(c, RCX, exc[n].off ? exc[n].sel : SEL_CODE); R[RDX] = exc[n].off ? exc[n].off : STUB_BASE + 0x8000 + 16u * n; return; }
  case 0x0203: { u8 n = (u8)R[RBX] & 31; exc[n].sel = (u16)R[RCX]; exc[n].off = dos_is_stub((u32)R[RDX]) ? 0 : (u32)R[RDX]; DOS_LOG("dos: exception 0x%x -> %x:%x", n, (u16)R[RCX], (u32)R[RDX]); return; }
  case 0x0204: { u8 n = (u8)R[RBX]; set16(c, RCX, dos_pm_vec[n].sel); R[RDX] = dos_pm_vec[n].off; return; }
  case 0x0205: { u8 n = (u8)R[RBX]; dos_pm_vec[n].sel = (u16)R[RCX]; dos_pm_vec[n].off = (u32)R[RDX]; DOS_LOG("dos: protected-mode vector 0x%x -> %x:%x", n, (u16)R[RCX], (u32)R[RDX]); return; }
  case 0x0300: case 0x0301: case 0x0302: {
    u32 a = (u32)(c->sb[0] + (u32)R[RDI]); RealRegs r; memcpy(&r, (void *)GP(a), sizeof r);
    if (ax == 0x0300) real_int(c, (u8)R[RBX], &r);
    else { rt_log("dos: a real-mode call of %04x:%04x is not answered", r.cs, r.ip); r.flags |= 1; }
    memcpy((void *)GP(a), &r, sizeof r);
    return;
  }
  case 0x0303: set16(c, RCX, 0xF000); set16(c, RDX, 0xFF53); return;   // a real-mode callback: never called (nothing runs in real mode)
  case 0x0304: return;
  case 0x0305: set16(c, RAX, 0); set16(c, RBX, 0xF000); set16(c, RCX, 0xFF53); set16(c, RSI, SEL_CODE); R[RDI] = STUB_BASE + 0xF000; return;
  case 0x0306: set16(c, RBX, 0xF000); set16(c, RCX, 0xFF53); set16(c, RSI, SEL_CODE); R[RDI] = STUB_BASE + 0xF000; return;
  case 0x0400: set16(c, RAX, 0x005A); set16(c, RBX, 0x0005); R[RCX] = (R[RCX] & ~0xFFull) | 5; set16(c, RDX, 0x0870); return;   // DPMI 0.90, 32-bit, a 586
  case 0x0500: {
    u32 a = (u32)(c->sb[0] + (u32)R[RDI]); u32 free_b = HEAP_LIMIT - heap_used;
    memset((void *)GP(a), 0xFF, 48); M32(a) = free_b; M32(a + 4) = free_b / 4096; M32(a + 8) = free_b / 4096; M32(a + 0xC) = (HEAP_LIMIT) / 4096;
    M32(a + 0x10) = free_b / 4096; M32(a + 0x14) = free_b / 4096; M32(a + 0x18) = HEAP_LIMIT / 4096; M32(a + 0x1C) = free_b / 4096; M32(a + 0x20) = 0;
    return;
  }
  case 0x0501: {
    u32 size = (u32)(u16)R[RBX] << 16 | (u16)R[RCX];
    if (heap_used + size > HEAP_LIMIT || nmems == 4096) { fail(c, f, 0x8013); return; }
    u64 p = rt_valloc(size ? size : 1, 4096); if (!p) { fail(c, f, 0x8013); return; }
    u32 h = nmems++; mems[h].addr = (u32)p; mems[h].size = size; heap_used += size;
    set16(c, RBX, (u32)p >> 16); set16(c, RCX, (u32)p); set16(c, RSI, h >> 16); set16(c, RDI, h);
    DOS_LOG("dos: %u bytes of memory at 0x%x (handle %u)", size, (u32)p, h);
    return;
  }
  case 0x0502: { u32 h = (u32)(u16)R[RSI] << 16 | (u16)R[RDI]; if (h && h < nmems && mems[h].addr) { rt_vfree(mems[h].addr); heap_used -= mems[h].size; mems[h].addr = 0; return; } fail(c, f, 0x8023); return; }
  case 0x0503: {
    u32 h = (u32)(u16)R[RSI] << 16 | (u16)R[RDI], size = (u32)(u16)R[RBX] << 16 | (u16)R[RCX];
    if (!h || h >= nmems || !mems[h].addr) { fail(c, f, 0x8023); return; }
    u64 p = rt_valloc(size ? size : 1, 4096); if (!p) { fail(c, f, 0x8013); return; }
    memcpy((void *)GP(p), (void *)GP(mems[h].addr), mems[h].size < size ? mems[h].size : size);
    rt_vfree(mems[h].addr); heap_used += size - mems[h].size; mems[h].addr = (u32)p; mems[h].size = size;
    set16(c, RBX, (u32)p >> 16); set16(c, RCX, (u32)p);
    return;
  }
  case 0x0600: case 0x0601: case 0x0602: case 0x0603: case 0x0702: case 0x0703: return;
  case 0x0604: set16(c, RBX, 0); set16(c, RCX, 4096); return;
  case 0x0800: set16(c, RBX, (u32)R[RBX]); return;   // a physical address is its linear address (BX:CX unchanged)
  case 0x0801: return;
  case 0x0900: R[RAX] = (R[RAX] & ~0xFFull) | (u8)dos_if; dos_if = 0; return;
  case 0x0901: R[RAX] = (R[RAX] & ~0xFFull) | (u8)dos_if; dos_if = 1; return;
  case 0x0902: R[RAX] = (R[RAX] & ~0xFFull) | (u8)dos_if; return;
  case 0x0A00: fail(c, f, 0x8001); return;
  case 0x0E00: set16(c, RAX, 0x4D); return;   // a coprocessor (80487), present and enabled
  case 0x0E01: return;
  }
  rt_log("dos: DPMI function 0x%04x is not answered", ax);
  if (dos_strict()) rt_fatal("dos: DPMI 0x%04x not answered (SW_STRICT)", ax);
  fail(c, f, 0x8001);
}
