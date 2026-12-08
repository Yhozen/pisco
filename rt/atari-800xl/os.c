// SPDX-License-Identifier: GPL-2.0-or-later
// What the 800XL's OS does for a cartridge, done here: there is no OS ROM. Its reset (memory cleared, its variables and
// vectors set, the cartridge's init called, then its start), its NMI handler (a DLI goes to VDSLST; the VBI saves the
// registers and goes to VVBLKI), the vertical blank's work at SYSVBV (the clock, the shadow registers copied into
// ANTIC and GTIA, the joystick and its button read, then VVBLKD) and its end at XITVBV, and SETVBV. A program reaches
// them at the OS's addresses (its jump table at 0xE45C-0xE462), which the dispatcher hands here.
#include "rt.h"
#include "atari-800xl/a8.h"

enum { SETVBV = 0xE45C, SYSVBV = 0xE45F, XITVBV = 0xE462, INIT_DONE = 0xE4C0, DLI_RTI = 0xE7B3 };
enum { RTCLOK = 0x12, CRITIC = 0x42, ATRACT = 0x4D, DRKMSK = 0x4E, COLRSH = 0x4F, RAMTOP = 0x6A, VDSLST = 0x200, VVBLKI = 0x222, VVBLKD = 0x224,
       SDMCTL = 0x22F, SDLSTL = 0x230, GPRIOR = 0x26F, STICK0 = 0x278, STRIG0 = 0x284, PCOLR0 = 0x2C0, COLOR0 = 0x2C4, RAMSIZ = 0x2E4,
       CHACT = 0x2F3, CHBAS = 0x2F4, CH = 0x2FC };
static u16 w16(u16 a) { return (u16)(a8_ram[a] | a8_ram[a + 1] << 8); }
static void set16(u16 a, u16 v) { a8_ram[a] = (u8)v; a8_ram[a + 1] = (u8)(v >> 8); }

void a8_os_reset(void) {
  memset(a8_ram, 0, sizeof a8_ram);
  a8.s = 0xFF; a8.i = 0;   // (the OS enables IRQs, CLI, before it starts the cartridge: AltirraOS $F145)
  set16(VDSLST, DLI_RTI); set16(VVBLKI, SYSVBV); set16(VVBLKD, XITVBV);
  a8_ram[RAMTOP] = 0x80; a8_ram[RAMSIZ] = 0x80; a8_ram[DRKMSK] = 0xFE; a8_ram[SDMCTL] = 0x22; a8_ram[CHBAS] = 0xE0; a8_ram[CHACT] = 2; a8_ram[CH] = 0xFF;
  a8_ram[STICK0] = a8_ram[STICK0 + 1] = 0x0F; a8_ram[STRIG0] = a8_ram[STRIG0 + 1] = 1;
  a8_write(0xD40E, 0x40);   // NMIEN: the VBI
  a8_write(0xD01F, 8);      // CONSOL: the speaker
  // the cartridge's init, as a JSR whose return comes back here, then its start
  u16 r = INIT_DONE - 1; PUSH((u8)(r >> 8)); PUSH((u8)r);
  a8.pc = (u16)(a8_cart_bytes[0x3FFE] | a8_cart_bytes[0x3FFF] << 8);
}

static void rti(void) { P_SET(PULL()); u16 l = PULL(), h = PULL(); a8.pc = (u16)(h << 8 | l); }

// an NMI: the return address and the flags pushed, then the OS's handler's work
void a8_os_nmi(void) {
  int dli = a8_nmi & 1; a8_nmi &= dli ? ~1 : ~2;
  PUSH((u8)(a8.pc >> 8)); PUSH((u8)a8.pc); PUSH(P_GET(0)); a8.i = 1; a8.cyc += 7;
  if (dli) { a8.pc = w16(VDSLST); return; }
  PUSH(a8.a); PUSH(a8.x); PUSH(a8.y);   // the OS's VBI saves A, X, Y (XITVBV pulls them)
  a8.pc = w16(VVBLKI);
}

int a8_os_call(void) {
  switch (a8.pc) {
  case INIT_DONE: a8.pc = (u16)(a8_cart_bytes[0x3FFA] | a8_cart_bytes[0x3FFB] << 8); return 1;   // the cartridge's start
  case DLI_RTI: rti(); return 1;
  case SETVBV: {   // A: 6 the immediate VBI, 7 the deferred one; Y, X: the routine
    if (a8.a == 6) set16(VVBLKI, (u16)(a8.y | a8.x << 8)); else if (a8.a == 7) set16(VVBLKD, (u16)(a8.y | a8.x << 8));
    u16 l = PULL(), h = PULL(); a8.pc = (u16)((h << 8 | l) + 1); return 1;
  }
  case SYSVBV: {   // the vertical blank's work
    if (!++a8_ram[RTCLOK + 2] && !++a8_ram[RTCLOK + 1]) a8_ram[RTCLOK]++;
    // the second stage (the shadow copies, the joystick, VVBLKD) is skipped when CRITIC is set or the interrupted code
    // had I set (the flags a8_os_nmi pushed, above A, X and Y): A, X and Y back and RTI, as the OS does (AltirraOS $E75D)
    if (a8_ram[CRITIC] || (a8_ram[0x100 | (u8)(a8.s + 4)] & 0x04)) { a8.cyc += 400; a8.y = PULL(); a8.x = PULL(); a8.a = PULL(); rti(); return 1; }
    {
      a8_write(0xD402, a8_ram[SDLSTL]); a8_write(0xD403, a8_ram[SDLSTL + 1]);
      a8_write(0xD400, a8_ram[SDMCTL]); a8_write(0xD409, a8_ram[CHBAS]); a8_write(0xD401, a8_ram[CHACT]);
      a8_write(0xD01B, a8_ram[GPRIOR]);
      for (int k = 0; k < 4; k++) a8_write((u16)(0xD012 + k), (u8)((a8_ram[PCOLR0 + k] ^ a8_ram[COLRSH]) & a8_ram[DRKMSK]));
      for (int k = 0; k < 5; k++) a8_write((u16)(0xD016 + k), (u8)((a8_ram[COLOR0 + k] ^ a8_ram[COLRSH]) & a8_ram[DRKMSK]));
      u8 porta = a8_read(0xD300); a8_ram[STICK0] = porta & 15; a8_ram[STICK0 + 1] = porta >> 4;
      a8_ram[STRIG0] = a8_read(0xD010); a8_ram[STRIG0 + 1] = a8_read(0xD011);
    }
    a8.cyc += 400;   // about what the OS's own VBI takes
    a8.pc = w16(VVBLKD); return 1;
  }
  case XITVBV: a8.y = PULL(); a8.x = PULL(); a8.a = PULL(); rti(); return 1;
  }
  return 0;
}
