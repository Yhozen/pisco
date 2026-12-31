// SPDX-License-Identifier: GPL-2.0-or-later
// A Sound Blaster 16 (DSP 4.05; Creative's "Sound Blaster Series Hardware Programming Guide"): 8- and 16-bit, mono and
// stereo, signed and unsigned output through DMA, single-cycle and auto-initialized, at a rate the program sets; the
// CT1745 mixer's volumes, and its registers that say the IRQ, the DMA channels and which transfer raised the IRQ.
// The transfer runs on the app's clock, from the poll (rt/dos/irq.c), one block at a time: after each the poll calls the
// program's handler, if the PIC lets the IRQ through, and goes on with the next block that is due, handled or not. A
// sound library fills the block after the one the DMA position is in, so blocks taken several at a time (the mixer's
// thread mixes ahead, in bursts) would leave some unfilled. What it reads waits in a queue for the mixer, which holds
// about 40 ms of it: a frame's present may hold the poll up as long.
#include <math.h>
#include "dos.h"
#include "mixer.h"

int dos_sb16;
static int dma8_ch, dma16_ch;

// ---- the queue: frames at the card's rate ----
#define QUEUE 16384
static float queue[QUEUE][2]; static u32 q_in, q_out;   // (both under mixer_lock)
static double phase; static float last[2], now_s[2]; static int primed;

// ---- the DSP ----
static u8 out_q[16]; static unsigned out_head, out_tail;
static u8 cmd, args[3]; static int nargs, need, reset_hi;
static u8 test_reg;
static u32 rate = 11025, block8 = 0x7FF;
static struct { int on, bits16, stereo, sign, autoinit; u32 block, left; } dma;   // block and left in samples (bytes or words)
static int irq8, irq16;
static double due_us;                 // the clock when the next frame of the transfer is due
static u8 mixer_index, mix_reg[256];
static void put(u8 v) { out_q[out_tail++ & 15] = v; }
static float gain(u8 reg) { return powf(10, -(31 - (mix_reg[reg] >> 3)) * 2 / 20.0f); }   // 5 bits, 2 dB a step
#define LEVEL 0.5f   // the card's output with every volume up: DOSBox's, measured with NAM; effects and music together stay below full scale
float dos_sb16_fm_gain(int right) { return dos_sb16 ? LEVEL * gain(0x30 + right) * gain(0x34 + right) : 1; }

static void mixer_reset(void) {
  memset(mix_reg, 0, sizeof mix_reg);
  for (int r = 0x30; r <= 0x35; r++) mix_reg[r] = 0xF8;
}
// The mixer's source: the queue at 48 kHz, a line between two frames. The queue's length steers the rate by at most
// half a percent, so that the card's clock and the mixer's do not drift apart
static void mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  u32 target = rate / 25;
  for (u32 i = 0; i < frames; i++) {
    u32 have = q_in - q_out;
    if (!primed) { if (have < target && (dma.on || !have)) continue; primed = 1; }
    if (have > 4 * target) q_out += have - target;   // (a stall made up for all at once)
    double step = (double)rate / MIXER_RATE, off = ((double)have - target) / target;
    step *= 1 + 0.005 * (off > 1 ? 1 : off < -1 ? -1 : off);
    phase += step;
    while (phase >= 1) {
      phase -= 1; last[0] = now_s[0]; last[1] = now_s[1];
      if (q_in == q_out) { primed = 0; phase = 0; last[0] = last[1] = now_s[0] = now_s[1] = 0; break; }
      now_s[0] = queue[q_out % QUEUE][0]; now_s[1] = queue[q_out % QUEUE][1]; q_out++;
    }
    for (int k = 0; k < 2; k++) out[2 * i + k] += (last[k] + (now_s[k] - last[k]) * (float)phase) * LEVEL * gain(0x30 + k) * gain(0x32 + k);
  }
}
static void begin(int bits16, int stereo, int sign, int autoinit, u32 block) {
  dma.bits16 = bits16; dma.stereo = stereo; dma.sign = sign; dma.autoinit = autoinit; dma.block = dma.left = block + 1;
  if (!dma.on) due_us = (double)rt_uptime_us();
  dma.on = 1;
  static int started; if (started) return; started = 1;
  rt_log("dos: Sound Blaster 16 output at %u Hz, %d bits, %s (IRQ %d, DMA %d)", rate, bits16 ? 16 : 8, stereo ? "stereo" : "mono", dos_sb_line, bits16 ? dma16_ch : dma8_ch);
  pthread_mutex_unlock(&mixer_lock); mixer_add_source(mix, 0); mixer_start(); pthread_mutex_lock(&mixer_lock);
}
static float sample(void) {   // the next one of the transfer; a masked channel gives silence
  if (dma.bits16) { u16 w; if (!dos_dma_word(dma16_ch, &w)) return 0; return dma.sign ? (s16)w / 32768.0f : ((int)w - 32768) / 32768.0f; }
  u8 b; if (!dos_dma_byte(dma8_ch, &b)) return 0; return dma.sign ? (s8)b / 128.0f : (b - 128) / 128.0f;
}
// What the transfer moves up to `now`, at most to the end of a block. 1: a block ended (its IRQ is raised)
int dos_sb16_run(u64 now) {
  if (!dma.on || due_us > (double)now) return 0;
  double per = 1e6 / rate; int ended = 0;
  if ((double)now - due_us > 200000) due_us = (double)now - 20000;   // far behind (a load): what was not played is not made up for
  pthread_mutex_lock(&mixer_lock);
  while (dma.on && !ended && due_us <= (double)now) {
    float l = sample(), r = l; u32 took = 1;
    if (dma.stereo && dma.left > 1) { r = sample(); took = 2; }
    if (q_in - q_out < QUEUE) { queue[q_in % QUEUE][0] = l; queue[q_in % QUEUE][1] = r; q_in++; }
    due_us += per;
    if ((dma.left -= took) == 0) {
      if (dma.bits16) irq16 = 1; else irq8 = 1;
      if (dma.autoinit) dma.left = dma.block; else dma.on = 0;
      ended = 1;
    }
  }
  pthread_mutex_unlock(&mixer_lock);
  return ended;
}
int dos_sb16_irq(void) { return irq8 || irq16; }

static void command(void) {
  u32 len = (u32)(args[0] | args[1] << 8);
  if (cmd >= 0xB0 && cmd <= 0xCF) {   // the DSP 4's own: the format, then the block in samples less one
    if (cmd & 8) { rt_log("dos: Sound Blaster 16 command 0x%02x: recording is not modelled", cmd); return; }
    begin(cmd < 0xC0, args[0] >> 5 & 1, args[0] >> 4 & 1, cmd >> 2 & 1, (u32)(args[1] | args[2] << 8)); return;
  }
  switch (cmd) {
  case 0x10: break;                                                // direct output: not played
  case 0x14: case 0x15: begin(0, 0, 0, 0, len); break;
  case 0x91: begin(0, 0, 0, 0, block8); break;
  case 0x1C: case 0x90: begin(0, 0, 0, 1, block8); break;
  case 0x20: put(0x80); break;
  case 0x40: rate = 1000000 / (256u - args[0]); break;
  case 0x41: rate = (u32)(args[0] << 8 | args[1]); if (rate < 4000) rate = 4000; if (rate > 48000) rate = 48000; break;
  case 0x42: break;                                                // the rate of recording
  case 0x48: block8 = len; break;
  case 0xD0: case 0xD5: dma.on = 0; break;
  case 0xD4: case 0xD6: if (dma.left && !dma.on) { due_us = (double)rt_uptime_us(); dma.on = 1; } break;
  case 0xD1: case 0xD3: break;                                     // the speaker: always on from DSP 4
  case 0xD8: put(0xFF); break;
  case 0xD9: case 0xDA: dma.autoinit = 0; break;
  case 0xE0: put((u8)~args[0]); break;
  case 0xE1: put(4); put(5); break;                                // version 4.05
  case 0xE4: test_reg = args[0]; break; case 0xE8: put(test_reg); break;
  case 0xF2: irq8 = 1; break; case 0xF3: irq16 = 1; break;
  default: { static u8 told[256]; if (!told[cmd]) { told[cmd] = 1; rt_log("dos: Sound Blaster 16 command 0x%02x (not modelled)", cmd); } }
  }
}
static int args_of(u8 c) {
  if (c >= 0xB0 && c <= 0xCF) return 3;
  switch (c) { case 0x10: case 0x40: case 0xE0: case 0xE4: return 1; case 0x14: case 0x15: case 0x41: case 0x42: case 0x48: return 2; default: return 0; }
}
static u8 mixer_in(void) {
  static const s8 irq_bit[16] = { [2] = 1, [5] = 2, [7] = 4, [10] = 8 };
  switch (mixer_index) {
  case 0x80: return (u8)irq_bit[dos_sb_line & 15];
  case 0x81: return (u8)(1 << dma8_ch | 1 << dma16_ch);
  case 0x82: return (u8)(irq8 | irq16 << 1);
  // (the Sound Blaster Pro's volumes, 4 bits a side in one register, are the same volumes)
  case 0x04: return (mix_reg[0x32] & 0xF0) | mix_reg[0x33] >> 4;
  case 0x22: return (mix_reg[0x30] & 0xF0) | mix_reg[0x31] >> 4;
  case 0x26: return (mix_reg[0x34] & 0xF0) | mix_reg[0x35] >> 4;
  }
  return mix_reg[mixer_index];
}
static void mixer_out(u8 v) {
  u8 l = (v & 0xF0) | 8, r = (u8)(v << 4) | 8;
  switch (mixer_index) {
  case 0x00: mixer_reset(); return;
  case 0x80: case 0x81: case 0x82: return;   // (the card's settings are run.blaster's)
  case 0x04: mix_reg[0x32] = l; mix_reg[0x33] = r; return;
  case 0x22: mix_reg[0x30] = l; mix_reg[0x31] = r; return;
  case 0x26: mix_reg[0x34] = l; mix_reg[0x35] = r; return;
  }
  mix_reg[mixer_index] = v;
}
u32 dos_sb16_in(u16 port) {
  switch (port & 0xF) {
  case 0x0: case 0x1: case 0x2: case 0x3: case 0x8: case 0x9: return dos_opl_in(0x388 | (port & 3));   // the FM chip, here too
  case 0x4: return mixer_index;
  case 0x5: return mixer_in();
  case 0xA: return out_head != out_tail ? out_q[out_head++ & 15] : 0xFF;
  case 0xC: return 0x7F;                                           // ready for a command
  case 0xE: irq8 = 0; return out_head != out_tail ? 0xFF : 0x7F;   // (reading it acknowledges the 8-bit IRQ)
  case 0xF: irq16 = 0; return 0xFF;                                // (and this one the 16-bit one)
  }
  return 0xFF;
}
void dos_sb16_out(u16 port, u8 v) {
  switch (port & 0xF) { case 0x0: case 0x1: case 0x2: case 0x3: case 0x8: case 0x9: dos_opl_out(0x388 | (port & 3), v); return; }
  pthread_mutex_lock(&mixer_lock);
  switch (port & 0xF) {
  case 0x4: mixer_index = v; break;
  case 0x5: mixer_out(v); break;
  case 0x6:
    if (v & 1) reset_hi = 1;
    else if (reset_hi) { reset_hi = 0; out_head = out_tail = 0; put(0xAA); memset(&dma, 0, sizeof dma); nargs = need = 0; irq8 = irq16 = 0; }
    break;
  case 0xC:
    if (need) { args[nargs++] = v; if (nargs == need) { need = 0; command(); } }
    else { cmd = v; nargs = 0; need = args_of(v); if (!need) command(); }
    break;
  }
  pthread_mutex_unlock(&mixer_lock);
}
void dos_sb16_init(int d8, int d16) { dos_sb16 = 1; dma8_ch = d8 & 3; dma16_ch = d16 & 7; mixer_reset(); }
