// SPDX-License-Identifier: GPL-2.0-or-later
// The start of a DOS program, as its extender would start it: the LE objects in memory at the addresses the lifter
// gave them, their fixups written (the file holds 0 there: the values are the lifter's, rt_dos_fixups), the first
// megabyte set up as DOS leaves it (the BIOS's data area, the program segment prefix with its command line, the
// environment), the selectors of a flat program, and the entry point called on the program's own stack with ES the
// PSP's selector, as DOS/4GW and CauseWay enter a Watcom program.
#include <unistd.h>
#include "dos.h"
#include "gpu_ring.h"

int rt_trace;
const char *dos_exe;
int dos_real;
extern const u32 rt_dos_fixups[]; extern const unsigned rt_dos_fixup_count; extern const u32 rt_dos_stack;
static Cpu cpu;

int dos_strict(void) { static int s = -1; if (s < 0) { const char *e = getenv("SW_STRICT"); s = e && *e == '1'; } return s; }

// An indirect call or jump: a default interrupt handler (an old vector the program chains to), an `int n; ret`
// stub (Watcom's int386 calls the one for n in a table of them), or lifted code
void rt_call(Cpu *c, u64 t) {
  if (dos_blob_home && t < dos_blob_size) t += dos_blob_home;   // a loaded driver's own offset (blob.c)
  u32 a = (u32)t;
  if (dos_real && a >= 0xF1000 && a < 0xF2000) a = STUB_BASE + (a - 0xF1000);   // (int 21h 35h's default handlers)
  if (dos_is_stub(a)) { dos_stub(c, a); return; }
  if (a < 0x100000000ull - 3 && M8(a) == 0xCD && M8(a + 2) == 0xC3 && a >= rt_modules[0].base && a < rt_modules[0].base + rt_modules[0].size) {
    Flags f; eflags_set(c, &f, c->eflags);
    rt_int(c, M8(a + 1), &f);
    c->eflags = eflags_get(c, &f);
    R[RSP] = (u32)(R[RSP] + 4);
    return;
  }
  rt_dispatch(c, t);
}
void dos_ret_int(Cpu *c, u32 stub) {
  Flags f; eflags_set(c, &f, c->eflags);
  rt_int(c, M8(stub + 1), &f);
  c->eflags = eflags_get(c, &f);
  R[RSP] = (u32)(R[RSP] + 4);
}
u64 rt_guest_call(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3) {
  u32 save = (u32)R[RSP];
  R[RAX] = (u32)a0; R[RDX] = (u32)a1; R[RBX] = (u32)a2; R[RCX] = (u32)a3;   // Watcom's register convention
  PUSH32(0);
  rt_call(c, fn);
  R[RSP] = save;
  return (u32)R[RAX];
}

__attribute__((noreturn)) void dos_exit(u32 code) {
  dos_vga_present();
  rt_gpu_drain();
  rt_exit_process(code);
  for (;;) {}
}

static void load(const ModuleDef *m) {
  extern char __global_base;
  u64 top = (m->base + m->size + 0xFFFF) & ~0xFFFFull;
  if (top > (u64)(uptr)&__global_base) rt_fatal("the program (to 0x%llx) does not fit below the runtime's data (0x%llx)", top, (u64)(uptr)&__global_base);
  for (unsigned i = 0; i < m->section_count; i++) {
    u64 va = m->sections[i].va, n = m->sections[i].len;
    if (n && host_read_file(m->name, (u32)strlen(m->name), m->sections[i].off, n, va) != n) rt_fatal("cannot read object %u of %s", i + 1, m->name);
  }
  for (unsigned i = 0; i < rt_dos_fixup_count; i++) {
    u32 at = rt_dos_fixups[3 * i], v = rt_dos_fixups[3 * i + 1], w = rt_dos_fixups[3 * i + 2];
    if (w == 4) M32(at) = v; else M16(at) = (u16)v;
  }
}

static void low_memory(int argc, char **argv) {
  memset((void *)GP(0), 0, 0x500);
  // the interrupt table: each real-mode vector points at an iret in the BIOS's segment
  for (int i = 0; i < 256; i++) M32(4 * i) = 0xF000FF53u;
  M8(0xFFF53) = 0xCF;
  M16(BDA(0x10)) = 0x0021;     // equipment: a math coprocessor (bit 1), 80x25 colour (bits 4-5: 2), a floppy
  M16(BDA(0x10)) = 0x0026;
  M16(BDA(0x13)) = 640;        // conventional memory in KiB
  M16(BDA(0x1A)) = M16(BDA(0x1C)) = 0x1E;   // the keyboard buffer: empty
  M16(BDA(0x80)) = 0x1E; M16(BDA(0x82)) = 0x3E;
  M8(BDA(0x49)) = 3; M16(BDA(0x4A)) = 80; M16(BDA(0x4C)) = 4096; M16(BDA(0x63)) = 0x3D4; M8(BDA(0x84)) = 24; M16(BDA(0x85)) = 16;
  memcpy((void *)GP(0xFFFF5), "08/30/96", 8); M8(0xFFFFE) = 0xFC;   // the BIOS's date, the machine: an AT
  // the PSP: int 20h, the top of memory, the environment's selector (as DOS/4GW leaves it), the command line
  u32 p = PSP_LINEAR;
  memset((void *)GP(p), 0, 256);
  M16(p) = 0x20CD; M16(p + 2) = 0x9FFF; M16(p + 0x2C) = SEL_ENV; M8(p + 0x50) = 0xCD; M8(p + 0x51) = 0x21; M8(p + 0x52) = 0xCB;
  M16(p + 0x32) = 20; M32(p + 0x34) = p + 0x18; memset((void *)GP(p + 0x18), 0xFF, 20);   // the job file table
  char line[128] = ""; size_t n = 0;
  for (int i = 1; i < argc && n < 120; i++) n += (size_t)snprintf(line + n, sizeof line - n, " %s", argv[i]);
  if (n > 126) n = 126;
  M8(p + 0x80) = (u8)n; memcpy((void *)GP(p + 0x81), line, n); M8(p + 0x81 + n) = 0x0D;
  // the environment, then a count of 1 and the program's full name
  static const char env[] = "COMSPEC=C:\\COMMAND.COM\0PATH=C:\\;C:\\DOS\0PROMPT=$P$G\0DOS4G=QUIET\0BLASTER=A220 I5 D1 H5 T6\0\0";
  u32 e = ENV_LINEAR;
  memcpy((void *)GP(e), env, sizeof env - 1); e += sizeof env - 1;
  M16(e) = 1; e += 2;
  char full[80]; const char *base = strrchr(dos_exe, '/'); base = base ? base + 1 : dos_exe;
  snprintf(full, sizeof full, "C:\\DAGGER\\%s", base);
  for (char *q = full; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
  strcpy((char *)GP(e), full);
}

// SW_SMC=1 (a debugging aid): the code objects as loaded, to find code the program writes over (irq.c dos_smc_check)
u8 *dos_smc_copy;
void dos_smc_init(void) {
  const char *e = getenv("SW_SMC"); if (!e || !*e || *e == '0') return;
  dos_smc_copy = malloc(0x160000); memcpy(dos_smc_copy, (void *)GP(0x110000), 0x160000);
}
// A real-mode program (rt_dos_real: its PSP's segment), as DOS starts an MZ program: its PSP before the image (int 20h,
// the top of memory, the environment's segment, the command line), DS and ES the PSP's, SS:SP and CS:IP the header's
static void real_start(Cpu *c, const ModuleDef *m, int argc, char **argv) {
  dos_real = 1;
  u32 psp = rt_dos_real, p = psp << 4, envseg = ENV_LINEAR >> 4;
  // the environment (at ENV_LINEAR, below the PSP), then a count of 1 and the program's full name
  u32 e = ENV_LINEAR;
  static const char env[] = "COMSPEC=C:\\COMMAND.COM\0PATH=C:\\\0PROMPT=$P$G\0BLASTER=A220 I7 D1 H5 T4\0ARENADATA=C:\0\0";
  memcpy((void *)GP(e), env, sizeof env - 1); e += sizeof env - 1;
  M16(e) = 1; e += 2;
  char full[80]; const char *base = strrchr(dos_exe, '/'); base = base ? base + 1 : dos_exe;
  snprintf(full, sizeof full, "C:\\%s", base);
  for (char *q = full; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
  strcpy((char *)GP(e), full);
  memset((void *)GP(p), 0, 256);
  M16(p) = 0x20CD; M16(p + 2) = 0x9FFF; M16(p + 0x2C) = (u16)envseg; M8(p + 0x50) = 0xCD; M8(p + 0x51) = 0x21; M8(p + 0x52) = 0xCB;
  M16(p + 0x16) = (u16)psp;   // the parent's PSP: itself (COMMAND.COM's)
  M16(p + 0x32) = 20; M32(p + 0x34) = (u32)psp << 16 | 0x18; memset((void *)GP(p + 0x18), 0xFF, 20);
  char line[128] = ""; size_t n = 0;
  for (int i = 1; i < argc && n < 120; i++) n += (size_t)snprintf(line + n, sizeof line - n, " %s", argv[i]);
  if (n > 126) n = 126;
  M8(p + 0x80) = (u8)n; memcpy((void *)GP(p + 0x81), line, n); M8(p + 0x81 + n) = 0x0D;
  for (int k = 0; k < 6; k++) rt_wseg(c, (unsigned)k, 0);
  memcpy((void *)GP(0xF000A), "EMMXXXX0", 8);   // (int 67h's segment is F000h: the expanded memory driver's name, ems.c)
  rt_wseg(c, 0, (u16)psp); rt_wseg(c, 3, (u16)psp);
  rt_wseg(c, 2, (u16)(rt_dos_stack >> 16)); R[RSP] = rt_dos_stack & 0xFFFF;
  rt_wseg(c, 1, (u16)(m->entry >> 4));   // (the lifter's CS for the entry: the paragraph its code segment starts at)
  c->fcw = 0x037F; c->mxcsr = 0x1F80; c->eflags = 0x202;
  if (rt_trace) rt_log("dos: %s (real mode), PSP %04x, entry 0x%llx, stack %04x:%04x, %u relocations", m->name, psp, m->entry, rt_dos_stack >> 16, rt_dos_stack & 0xFFFF, rt_dos_fixup_count);
  rt_call(c, m->entry);
  dos_exit(0);
}

int main(int argc, char **argv) {
  const char *e = getenv("SW_TRACE"); rt_trace = e ? atoi(e) : 0;
  const ModuleDef *m = &rt_modules[0];
  dos_exe = m->name;
  dos_real = rt_dos_real != 0;
  load(m);
  dos_smc_init();
  low_memory(argc, argv);
  Cpu *c = &cpu;
  dos_seg_init(c);
  dos_irq_init();
  dos_files_init();
  dos_sb_init();
  dos_vga_set_mode(3);
  if (rt_dos_real) real_start(c, m, argc, argv);
  R[RSP] = rt_dos_stack;
  c->fcw = 0x037F; c->mxcsr = 0x1F80; c->eflags = 0x202;
  if (rt_trace) rt_log("dos: %s, entry 0x%llx, stack 0x%x, %u fixups", m->name, m->entry, rt_dos_stack, rt_dos_fixup_count);
  PUSH32(0);   // (a return from the entry: the program ends without int 21h 4Ch)
  rt_call(c, m->entry);
  dos_exit(0);
}
