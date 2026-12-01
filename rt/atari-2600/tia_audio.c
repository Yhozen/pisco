// SPDX-License-Identifier: GPL-2.0-or-later
// The TIA's two sound voices, into the runtime's one sound output (rt/mixer.c). Each voice has a volume (AUDV, 4
// bits), a divider (AUDF, 5 bits) of the TIA's sound clock (the colour clock / 114: 31,400 times a second) and a
// waveform (AUDC, 4 bits): pure tones of the divider over 2, 6, 31 or 93, or the TIA's shift registers (4, 5 and 9
// bits) as noise and buzz, some of them clocked by others. The mixer asks for samples at 48 kHz; the voices are
// stepped at the TIA's rate in between, from the registers as the game last wrote them.
#include "rt.h"
#include "mixer.h"
#include "atari-2600/atari.h"

typedef struct { u8 audc, audf, audv; u8 div, poly4, out; u16 step, poly5, poly9; } Voice;
static Voice voice[2] = {{.poly4 = 0xF, .poly5 = 0x1F, .poly9 = 0x1FF}, {.poly4 = 0xF, .poly5 = 0x1F, .poly9 = 0x1FF}};
static double phase;

void a26_audio_write(u8 reg, u8 v) {
  Voice *s = &voice[(reg - 0x15) & 1];
  switch (reg) {
  case 0x15: case 0x16: s->audc = v & 0xF; break;
  case 0x17: case 0x18: s->audf = v & 0x1F; break;
  case 0x19: case 0x1A: s->audv = v & 0xF; break;
  }
}

static int shift4(Voice *s) { int b = ((s->poly4 >> 0) ^ (s->poly4 >> 1)) & 1; s->poly4 = (u8)((s->poly4 >> 1) | b << 3); return s->poly4 & 1; }
static int shift5(Voice *s) { int b = ((s->poly5 >> 0) ^ (s->poly5 >> 2)) & 1; s->poly5 = (u16)((s->poly5 >> 1) | b << 4); return s->poly5 & 1; }
static int shift9(Voice *s) { int b = ((s->poly9 >> 0) ^ (s->poly9 >> 4)) & 1; s->poly9 = (u16)((s->poly9 >> 1) | b << 8); return s->poly9 & 1; }

// one step of a voice's waveform, each time its divider runs out
static void wave(Voice *s) {
  if (++s->step == 465) s->step = 0;   // (465: what 3, 15, 31 and 93 all divide, so no pattern breaks where it wraps)
  switch (s->audc) {
  case 0x0: case 0xB: s->out = 1; break;                                  // a level
  case 0x1: s->out = (u8)shift4(s); break;                                // 4-bit noise
  case 0x2: if (s->step % 31 == 0 || s->step % 31 == 18) s->out = (u8)shift4(s); break;   // 4-bit noise, stepped twice every 31 ticks, 13 and 18 apart (Stella's div 31: the 5-bit register at 0x08 and 0x18)
  case 0x3: if (shift5(s)) s->out = (u8)shift4(s); break;                 // 5-bit clocking 4-bit
  case 0x4: case 0x5: s->out ^= 1; break;                                 // pure tone: divider / 2
  case 0x6: case 0xA: if (s->step % 31 == 0 || s->step % 31 == 18) s->out ^= 1; break;   // divider / 31
  case 0x7: case 0x9: s->out = (u8)shift5(s); break;                      // 5-bit buzz
  case 0x8: s->out = (u8)shift9(s); break;                                // 9-bit white noise
  case 0xC: case 0xD: if (s->step % 3 == 0) s->out ^= 1; break;           // pure tone: divider / 6
  case 0xE: if (s->step % 93 == 0 || s->step % 93 == 54) s->out ^= 1; break;   // divider / 93
  case 0xF: if (s->step % 3 == 0 && shift5(s)) s->out ^= 1; break;        // 5-bit, divided by 6
  }
}

static void source(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  const double ticks = 3579545.0 / 114.0 / MIXER_RATE;   // TIA sound clocks a sample
  for (u32 i = 0; i < frames; i++) {
    phase += ticks;
    while (phase >= 1) {
      phase -= 1;
      for (int k = 0; k < 2; k++) { Voice *s = &voice[k]; if (++s->div > s->audf) { s->div = 0; wave(s); } }
    }
    float v = (voice[0].out * voice[0].audv + voice[1].out * voice[1].audv) / 30.0f * 0.5f;
    out[2 * i] += v; out[2 * i + 1] += v;
  }
}

// the mixer's thread (mixer.c, with the host's clock): a runtime thread, which runs no guest code
typedef struct { Cpu cpu; void (*fn)(Cpu *, void *); void *arg; } Native;
static void *native_main(void *p) { Native *n = p; n->fn(&n->cpu, n->arg); return 0; }
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg) {
  Native *n = aligned_alloc(64, sizeof *n); memset(n, 0, sizeof *n); n->fn = fn; n->arg = arg;
  pthread_t pt; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 << 10);
  if (pthread_create(&pt, &a, native_main, n)) return 0;
  pthread_detach(pt);
  return 1;
}

void a26_audio_start(void) {
  mixer_add_source(source, 0);
  mixer_start();
}
