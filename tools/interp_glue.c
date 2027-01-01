// SPDX-License-Identifier: GPL-2.0-or-later
// Spike (INTERP=<a tiny386 checkout>, BSD-3-Clause, not in this repository): an x86 interpreter over the guest's own
// memory, for code no translation into functions can follow (obfuscated flow)
#include "i386.c"
static CPUI386 *cp; unsigned long long interp_count;
void interp_load(const u32 *r, u32 fs, u32 ip) {
  if (!cp) { static CPU_CB *cb; static char *volatile zero; cp = cpui386_new(6, zero, 0xFFFF0000ll, &cb); cpui386_enable_fpu(cp); cpui386_reset_pm(cp, ip); }
  CPUI386 *cpu = cp; for (int i = 0; i < 8; i++) REGi(i) = r[i];
  cpu->seg[SEG_FS] = cpu->seg[SEG_SS]; cpu->seg[SEG_FS].base = fs; cpu->next_ip = ip;
}
// runs while ip is in [lo, hi) and has not returned; 0, or -1 for an exception
int interp_run(u32 *r, u32 *ip, u32 lo, u32 hi, u32 ret, u32 sp0) {
  CPUI386 *cpu = cp; int bad = 0; u32 at = cpu->next_ip;
  for (;;) {
    if ((at == ret && (u32)REGi(4) > sp0) || at - lo >= hi - lo) break;
    if (!cpui386_exec(cpu, 1)) { bad = -1; at = cpu->ip; break; }
    at = cpu->next_ip; interp_count++;
  }
  for (int i = 0; i < 8; i++) r[i] = REGi(i);
  *ip = at; return bad;
}
int interp_exception(void) { return cp->excno; }
