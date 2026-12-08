// SPDX-License-Identifier: GPL-2.0-or-later
// POKEY: four sound voices, its random numbers, and what a cartridge reads of the keyboard and the paddles. A voice
// divides a clock (64 kHz, or 15 kHz with AUDCTL bit 0; 1.79 MHz for voices 1 and 3 with bits 6 and 5; voices 1+2
// and 3+4 joined into 16 bits with bits 4 and 3) by AUDF+1 and toggles: a pure tone when AUDC's distortion is 0xA0
// or 0xE0, else the shift registers' noise; AUDC bit 4 is the volume alone. RANDOM is the 17-bit shift register,
// which moves every CPU cycle: worked out from the cycle count when it is read. The mixer asks for samples at 48 kHz.
#include "rt.h"
#include "mixer.h"
#include "atari-800xl/a8.h"

static u8 audf[4], audc[4], audctl;
static u32 phase[4], level[4];
static u8 poly17[131071 / 8 + 1];

static int bit17(u64 n) { n %= 131071; return (poly17[n >> 3] >> (n & 7)) & 1; }

u8 a8_pokey_read(u16 a) {
  switch (a & 15) {
  case 0x0A: { u8 r = 0; for (int k = 0; k < 8; k++) r = (u8)(r << 1 | bit17(a8.cyc + (u64)k)); return r; }   // RANDOM
  case 0x09: return 0xFF;   // KBCODE: no key
  case 0x0E: return 0xFF;   // IRQST: nothing pending
  case 0x0F: return 0xFF;   // SKSTAT
  case 0x08: return 0;      // ALLPOT
  default: return 228;      // the paddles, at their ends
  }
}
void a8_pokey_write(u16 a, u8 v) {
  switch (a & 15) {
  case 0x0: case 0x2: case 0x4: case 0x6: audf[(a & 15) >> 1] = v; break;
  case 0x1: case 0x3: case 0x5: case 0x7: audc[(a & 15) >> 1] = v; break;
  case 0x8: audctl = v; break;
  }
}

static void source(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  static u32 noise = 1;
  for (u32 i = 0; i < frames; i++) {
    float mix = 0;
    for (int k = 0; k < 4; k++) {
      u8 vol = audc[k] & 15; if (!vol) continue;
      if (audc[k] & 0x10) { mix += vol; continue; }   // the volume alone
      double clock = audctl & 1 ? 15700.0 : 63921.0; u32 div = audf[k] + 1u;
      if (k == 0 && (audctl & 0x40)) { clock = 1789773.0; div = audf[0] + 4u; }
      if (k == 2 && (audctl & 0x20)) { clock = 1789773.0; div = audf[2] + 4u; }
      if (k == 1 && (audctl & 0x10)) { div = (u32)(audf[0] | audf[1] << 8) + 1u; if (audctl & 0x40) { clock = 1789773.0; div += 6; } }
      if (k == 3 && (audctl & 0x08)) { div = (u32)(audf[2] | audf[3] << 8) + 1u; if (audctl & 0x20) { clock = 1789773.0; div += 6; } }
      if ((k == 0 && (audctl & 0x10)) || (k == 2 && (audctl & 0x08))) continue;   // the low half of a joined pair is silent
      u32 step = (u32)(clock / div / MIXER_RATE * 65536.0);
      phase[k] += step;
      while (phase[k] >= 65536) {
        phase[k] -= 65536;
        u8 dist = audc[k] & 0xE0;
        if (dist == 0xA0 || dist == 0xE0) level[k] ^= 1;
        else { noise = noise * 1103515245u + 12345u; level[k] = (noise >> 16) & 1; }
      }
      if (level[k]) mix += vol;
    }
    float v = mix / 60.0f;   // a voice at full volume a quarter of the output, as the 2600's
    out[2 * i] += v; out[2 * i + 1] += v;
  }
}

// the mixer's thread (mixer.c, with the host's clock): a runtime thread, which runs no guest code
typedef struct { Cpu cpu; void (*fn)(Cpu *, void *); void *arg; } Native;
static void *native_main(void *p) { Native *n = p; n->fn(&n->cpu, n->arg); return 0; }
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg) {
  Native *n = aligned_alloc(64, sizeof *n); memset(n, 0, sizeof *n); n->fn = fn; n->arg = arg;
  pthread_t pt; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 256 << 10);
  if (pthread_create(&pt, &at, native_main, n)) return 0;
  pthread_detach(pt);
  return 1;
}

void a8_pokey_start(void) {
  u32 r = 0x1FFFF;   // the 17-bit register (taps 17 and 12), one bit a step
  for (u32 n = 0; n < 131071; n++) { if (r & 1) poly17[n >> 3] |= (u8)(1 << (n & 7)); u32 b = ((r >> 0) ^ (r >> 5)) & 1; r = (r >> 1) | (b << 16); }
  mixer_add_source(source, 0);
  mixer_start();
}
