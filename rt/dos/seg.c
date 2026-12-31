// SPDX-License-Identifier: GPL-2.0-or-later
// Selectors: the local descriptor table of a flat DOS program. Its code and data selectors have base 0 and a limit
// of 4 GiB; the PSP's, the environment's and those DPMI makes (0000h, 0002h, 0100h) have bases of their own, which
// the lifted code adds where a segment register is used (crates/lifter's dos_seg: ES, FS, GS, and DS in the
// functions that load it). Only bases and limits are kept: no protection is checked.
#include "dos.h"

Desc dos_desc[DESCS];
static const u8 seg_slot[6] = { 0, 1, 2, 3, 4, 5 };

static void set(u16 sel, u32 base, u32 limit, u16 rights) { Desc *d = &dos_desc[sel >> 3]; d->base = base; d->limit = limit; d->rights = rights; d->used = 1; }
u32 dos_sel_base(u16 sel) { return dos_desc[(sel >> 3) % DESCS].base; }
u16 dos_sel_alloc(u32 count) {
  if (!count) return 0;
  for (u32 i = 16; i + count <= DESCS; i++) {
    u32 k = 0; while (k < count && !dos_desc[i + k].used) k++;
    if (k == count) { for (k = 0; k < count; k++) set((u16)((i + k) << 3 | 7), 0, 0, 0x40F3); return (u16)(i << 3 | 7); }
    i += k;
  }
  return 0;
}
void dos_sel_free(u16 sel) { if ((sel >> 3) >= 16) memset(&dos_desc[(sel >> 3) % DESCS], 0, sizeof(Desc)); }
u16 dos_sel_for_segment(u16 seg) {
  for (u32 i = 16; i < DESCS; i++) if (dos_desc[i].used == 2 && dos_desc[i].base == (u32)seg << 4) return (u16)(i << 3 | 7);
  u16 s = dos_sel_alloc(1); if (!s) return 0;
  set(s, (u32)seg << 4, 0xFFFF, 0x00F3); dos_desc[s >> 3].used = 2;
  return s;
}

void rt_wseg(Cpu *c, unsigned seg, u16 sel) {
  (void)seg_slot;
  if (seg > 5) return;
  c->sel[seg] = sel;
  if (dos_real) { c->sb[seg] = (u32)sel << 4; return; }
  u32 base = (sel >> 3) < DESCS ? dos_desc[sel >> 3].base : 0;
  c->sb[seg] = base;
  if (seg == 4) c->fs_base = base;
  if (seg == 5) c->gs_base = base;
  if (base && seg == 1) rt_log("dos: CS loaded with selector 0x%x, base 0x%x (not modelled: CS is flat)", sel, base);
}
// ESP is a linear address in lifted code: where a program loads SS and ESP (the lifter's dos.rs, stack_load), SS's base
// is added to an offset. What is beyond the selector's limit is no offset of that stack: it is an ESP the program saved
// while it was on it, linear already. A selector whose limit reaches past its own base has values that can be either:
// they are taken as offsets, and that is said
u32 dos_ss_esp(Cpu *c, u32 esp) {
  u32 base = c->sb[2], limit = dos_desc[(c->sel[2] >> 3) % DESCS].limit; static int said;
  if (!base || esp > limit) return esp;
  if (esp >= base && esp - base <= limit && !said++) rt_log("dos: ESP 0x%x loaded with SS 0x%x (base 0x%x, limit 0x%x): an offset or a saved linear address; taken as an offset", esp, c->sel[2], base, limit);
  return esp + base;
}
void dos_ss_alone(Cpu *c, u32 ip) { if (c->sb[2]) rt_log("dos: SS loaded with selector 0x%x, base 0x%x, and no ESP beside it (0x%x): its base is not modelled", c->sel[2], c->sb[2], ip); }
u16 rt_rseg(Cpu *c, unsigned seg) { return seg > 5 ? 0 : c->sel[seg]; }

void dos_seg_init(Cpu *c) {
  set(SEL_CODE, 0, 0xFFFFFFFF, 0xC0FB);
  set(SEL_DATA, 0, 0xFFFFFFFF, 0xC0F3);
  set(SEL_PSP, PSP_LINEAR, 0xFF, 0x00F3);
  set(SEL_ENV, ENV_LINEAR, 0x3FF, 0x00F3);
  set(SEL_ZERO, 0, 0xFFFFFFFF, 0xC0F3);
  rt_wseg(c, 0, SEL_PSP); rt_wseg(c, 1, SEL_CODE); rt_wseg(c, 2, SEL_DATA); rt_wseg(c, 3, SEL_DATA); rt_wseg(c, 4, 0); rt_wseg(c, 5, 0);
}
