// SPDX-License-Identifier: GPL-2.0-or-later
// The data memory emu.c and wasm.c start every run from: MEM bytes at address 0, the same pseudo-random ones in both
#define MEM 0x50000
static void mem_fill(unsigned char *m) {
  unsigned long long s = 7;
  for (unsigned long long i = 0; i < MEM; i++) { s = s * 6364136223846793005ull + 1442695040888963407ull; m[i] = (unsigned char)(s >> 56); }
}
