// SPDX-License-Identifier: GPL-2.0-or-later
// The cartridge: its bytes, read once from the app's folder (the image the lifter lifted, rt_modules[0]), and its
// bank switching. Four 1 KB windows at 0x1000-0x1FFF each show a 1 KB unit of the cartridge (a26.map):
//   2 KB  the two units, twice
//   4 KB  the four units, in order
//   F8    Atari's 8 KB: two 4 KB banks; an access to 0x1FF8 shows the first, 0x1FF9 the second (the second at power-on)
//   E0    Parker Brothers' 8 KB: an access to 0x1FE0-0x1FE7 shows unit 0-7 in window 0, 0x1FE8-0x1FEF in window 1,
//         0x1FF0-0x1FF7 in window 2; window 3 always shows unit 7. At power-on windows 0-2 show units 4, 5 and 6, as
//         Stella starts them.
#include "rt.h"
#include "atari-2600/atari.h"

static u8 rom[8192];

static void map_f8(unsigned bank) { for (unsigned s = 0; s < 4; s++) a26.map[s] = (u8)(bank * 4 + s); }

void a26_cart_load(void) {
  const ModuleDef *m = &rt_modules[0];
  u32 size = (u32)m->size;
  if (size != a26_units * 1024 || size > sizeof rom) rt_fatal("atari-2600: the cartridge is %u bytes, the lifted code is for %u units", size, a26_units);
  if (host_read_file(m->name, (u32)strlen(m->name), 0, size, (u64)(uptr)rom) != size) rt_fatal("atari-2600: cannot read %s", m->name);
  switch (a26_scheme) {
  case A26_2K: a26.map[0] = a26.map[2] = 0; a26.map[1] = a26.map[3] = 1; break;
  case A26_4K: map_f8(0); break;
  case A26_F8: map_f8(1); break;
  case A26_E0: a26.map[0] = 4; a26.map[1] = 5; a26.map[2] = 6; a26.map[3] = 7; break;
  }
}

static void hotspot(u16 a) {
  a &= 0x1FFF;
  if (a26_scheme == A26_E0) { if (a >= 0x1FE0 && a <= 0x1FF7) a26.map[(a - 0x1FE0) >> 3] = (u8)(a & 7); }
  else if (a26_scheme == A26_F8) { if (a == 0x1FF8 || a == 0x1FF9) map_f8(a - 0x1FF8); }
}
u8 a26_cart_peek(u16 a) { return rom[a26.map[(a >> 10) & 3] * 1024 + (a & 0x3FF)]; }
u8 a26_cart_read(u16 a) {
  u8 v = rom[a26.map[(a >> 10) & 3] * 1024 + (a & 0x3FF)];
  hotspot(a);
  return v;
}
void a26_cart_write(u16 a, u8 v) { (void)v; hotspot(a); }
