// SPDX-License-Identifier: GPL-2.0-or-later
// A Sound Blaster (DSP 2.01) at 220h, IRQ 5, DMA 1, as a game's setup names it, or the Sound Blaster 16 a recipe's
// run.blaster names (sb16.c), and the DMA controllers (8237; the second one's channels move 16-bit words):
// 8-bit unsigned mono, single-cycle and auto-initialized DMA, the time constant, the block size, the speaker, the
// IRQ a block's end raises (and the one command F2h forces, which drivers detect the card's IRQ with). What it plays
// goes to the mixer (rt/mixer.h) at 48 kHz: each sample of the card's rate is held until the next.
#include "dos.h"
#include "mixer.h"

// ---- the DMA controllers: channels 0-3 (8-bit), and 4-7 at C0h-DFh (16-bit: addresses and counts in words) ----
static struct { u16 base_addr, base_count, addr, count; u8 page, mode, masked; } ch[8];
static int flipflop, flipflop2;
static const u8 page_port[8] = {0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A};
static u8 regs[0x100];
u32 dos_dma_in(u16 port) {
  if (port < 8) {
    int n = port >> 1; u16 v = port & 1 ? ch[n].count : ch[n].addr;
    u8 b = flipflop ? v >> 8 : v & 0xFF; flipflop ^= 1; return b;
  }
  if (port >= 0xC0 && port < 0xD0) {
    int n = 4 + ((port - 0xC0) >> 2); u16 v = port & 2 ? ch[n].count : ch[n].addr;
    u8 b = flipflop2 ? v >> 8 : v & 0xFF; flipflop2 ^= 1; return b;
  }
  if (port == 0x08 || port == 0xD0) return 0;   // status
  return regs[port & 0xFF];
}
void dos_dma_out(u16 port, u8 v) {
  pthread_mutex_lock(&mixer_lock);
  regs[port & 0xFF] = v;
  if (port < 8) {
    int n = port >> 1;
    u16 *base = port & 1 ? &ch[n].base_count : &ch[n].base_addr, *cur = port & 1 ? &ch[n].count : &ch[n].addr;
    *base = flipflop ? (u16)((*base & 0xFF) | v << 8) : (u16)((*base & 0xFF00) | v); *cur = *base; flipflop ^= 1;
  } else if (port == 0x0A) ch[v & 3].masked = (v >> 2) & 1;
  else if (port == 0x0B) ch[v & 3].mode = v;
  else if (port == 0x0C) flipflop = 0;
  else if (port == 0x0D) { for (int i = 0; i < 4; i++) ch[i].masked = 1; flipflop = 0; }
  else if (port == 0x0F) for (int i = 0; i < 4; i++) ch[i].masked = (v >> i) & 1;
  else if (port >= 0xC0 && port < 0xD0) {
    int n = 4 + ((port - 0xC0) >> 2);
    u16 *base = port & 2 ? &ch[n].base_count : &ch[n].base_addr, *cur = port & 2 ? &ch[n].count : &ch[n].addr;
    *base = flipflop2 ? (u16)((*base & 0xFF) | v << 8) : (u16)((*base & 0xFF00) | v); *cur = *base; flipflop2 ^= 1;
  } else if (port == 0xD4) ch[4 + (v & 3)].masked = (v >> 2) & 1;
  else if (port == 0xD6) ch[4 + (v & 3)].mode = v;
  else if (port == 0xD8) flipflop2 = 0;
  else if (port == 0xDA) { for (int i = 4; i < 8; i++) ch[i].masked = 1; flipflop2 = 0; }
  else if (port == 0xDE) for (int i = 0; i < 4; i++) ch[4 + i].masked = (v >> i) & 1;
  else for (int i = 0; i < 8; i++) if (port == page_port[i]) ch[i].page = v;
  pthread_mutex_unlock(&mixer_lock);
}
// the next byte of channel n's transfer (and the transfer's end: the count wraps; auto-init starts it again)
static int dma_next(int n) {
  ch[n].addr += (ch[n].mode & 0x20) ? -1 : 1;
  if (ch[n].count-- == 0) {
    if (ch[n].mode & 0x10) { ch[n].addr = ch[n].base_addr; ch[n].count = ch[n].base_count; }
    else ch[n].masked = 1;
  }
  return 1;
}
static int dma_byte(int n, u8 *out) {
  if (ch[n].masked) return 0;
  *out = M8((u32)ch[n].page << 16 | ch[n].addr);
  return dma_next(n);
}
int dos_dma_byte(int n, u8 *out) { return dma_byte(n, out); }
int dos_dma_word(int n, u16 *out) {
  if (ch[n].masked) return 0;
  *out = M16((u32)(ch[n].page & 0xFE) << 16 | (u32)ch[n].addr << 1);
  return dma_next(n);
}

// ---- the DSP ----
#define SB_DMA 1
static u8 out_q[16]; static unsigned out_head, out_tail;
static u8 cmd, args[2]; static int nargs, need;
static int reset_hi, speaker, playing, autoinit, irq_pending;
static u32 rate = 11025, block = 0x7FF, left;
static float level, phase;
static u8 mixer_index, mixer_regs[256];
static void put(u8 v) { out_q[out_tail++ & 15] = v; }
static void start_output(void);
static void command(void) {
  switch (cmd) {
  case 0x10: level = (args[0] - 128) / 128.0f; break;             // direct output
  case 0x14: case 0x91: block = cmd == 0x14 ? (u32)(args[0] | args[1] << 8) : block; left = block + 1; playing = 1; autoinit = 0; start_output(); break;
  case 0x1C: case 0x90: left = block + 1; playing = 1; autoinit = 1; start_output(); break;
  case 0x20: put(0x80); break;                                     // direct input: silence
  case 0x40: rate = 1000000 / (256 - args[0]); break;              // the time constant
  case 0x41: case 0x42: rate = (u32)(args[0] << 8 | args[1]); break;
  case 0x48: block = (u32)(args[0] | args[1] << 8); break;
  case 0xD0: playing = 0; break;
  case 0xD1: speaker = 1; break;
  case 0xD3: speaker = 0; break;
  case 0xD4: if (left) playing = 1; break;
  case 0xD8: put(speaker ? 0xFF : 0); break;
  case 0xDA: autoinit = 0; break;
  case 0xE0: put((u8)~args[0]); break;
  case 0xE1: put(2); put(1); break;                                // version 2.01
  case 0xF2: irq_pending = 1; break;
  default: { static u8 told[256]; if (!told[cmd]) { told[cmd] = 1; rt_log("dos: Sound Blaster command 0x%02x (not modelled)", cmd); } }
  }
}
static int args_of(u8 c) {
  switch (c) { case 0x10: case 0x40: case 0xE0: return 1; case 0x14: case 0x41: case 0x42: case 0x48: return 2; default: return 0; }
}
u32 dos_sb_in(u16 port) {
  if (dos_sb16) return dos_sb16_in(port);
  switch (port & 0xF) {
  case 0x8: return dos_opl_in(0x388);                              // the FM chip at the card's own ports too
  case 0x5: return mixer_regs[mixer_index];
  case 0xA: return out_head != out_tail ? out_q[out_head++ & 15] : 0xFF;
  case 0xC: return 0x7F;                                           // ready for a command
  case 0xE: irq_pending = 0; return out_head != out_tail ? 0xFF : 0x7F;   // (reading it acknowledges the IRQ)
  }
  return 0xFF;
}
void dos_sb_out(u16 port, u8 v) {
  if (dos_sb16) { dos_sb16_out(port, v); return; }
  if ((port & 0xE) == 8) { dos_opl_out((u16)(0x388 | (port & 1)), v); return; }
  pthread_mutex_lock(&mixer_lock);
  switch (port & 0xF) {
  case 0x4: mixer_index = v; break;
  case 0x5: mixer_regs[mixer_index] = v; break;
  case 0x6:
    if (v & 1) reset_hi = 1;
    else if (reset_hi) { reset_hi = 0; out_head = out_tail = 0; put(0xAA); playing = 0; nargs = need = 0; speaker = 0; }
    break;
  case 0xC:
    if (need) { args[nargs++] = v; if (nargs == need) { need = 0; command(); } }
    else { cmd = v; nargs = 0; need = args_of(v); if (!need) command(); }
    break;
  }
  pthread_mutex_unlock(&mixer_lock);
}
int dos_sb_irq(void) { return dos_sb16 ? dos_sb16_irq() : __atomic_load_n(&irq_pending, __ATOMIC_SEQ_CST); }

// the mixer's source: the card's samples, each held for 48000/rate output frames
static void mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  float step = (float)rate / MIXER_RATE;
  static float held, last;   // the card's output capacitor: a level that stays (what a driver's test leaves) fades, at 16 Hz
  for (u32 i = 0; i < frames; i++) {
    if (playing) {
      phase += step;
      while (phase >= 1 && playing) {
        phase -= 1; u8 b;
        if (dma_byte(SB_DMA, &b)) level = (b - 128) / 128.0f;
        if (--left == 0) {
          __atomic_store_n(&irq_pending, 1, __ATOMIC_SEQ_CST);
          if (autoinit) left = block + 1; else playing = 0;
        }
      }
    }
    float in = speaker ? level * 0.8f : 0, v = held = in - last + held * 0.998f; last = in;
    out[2 * i] += v; out[2 * i + 1] += v;
  }
}
static void start_output(void) {
  static int started; if (started) return; started = 1;
  rt_log("dos: Sound Blaster output at %u Hz (DMA %u)", rate, SB_DMA);
  pthread_mutex_unlock(&mixer_lock); mixer_add_source(mix, 0); mixer_start(); pthread_mutex_lock(&mixer_lock);
}
// The card: the environment's BLASTER line, which SW_BLASTER (a recipe's run.blaster) gives: address, IRQ, DMA
// channels; T6 with an H is a Sound Blaster 16. Without it, the card this file started as, whose line said T6 already
static char line[64] = "A220 I5 D1 H5 T6";
const char *dos_blaster(void) { return line; }
u16 dos_sb_base = 0x220; int dos_sb_line = 5;
void dos_sb_init(void) {
  const char *e = getenv("SW_BLASTER"); if (!e || !*e) return;
  snprintf(line, sizeof line, "%s", e);
  int dma8 = 1, dma16 = -1, type = 0;
  for (const char *p = line; *p; p++) {
    if (p > line && p[-1] != ' ') continue;
    int k = *p | 32, v = (int)strtol(p + 1, 0, k == 'a' ? 16 : 10);
    if (k == 'a') dos_sb_base = (u16)v; else if (k == 'i') dos_sb_line = v; else if (k == 'd') dma8 = v; else if (k == 'h') dma16 = v; else if (k == 't') type = v;
  }
  if (type == 6) dos_sb16_init(dma8, dma16 < 0 ? dma8 : dma16);
}
// the mixer's thread (mixer.c, with the host's clock): a runtime thread; it runs no guest code here
typedef struct { Cpu cpu; void (*fn)(Cpu *, void *); void *arg; } Native;
static void *native_main(void *p) { Native *n = p; n->fn(&n->cpu, n->arg); return 0; }
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg) {
  Native *n = aligned_alloc(64, sizeof *n); memset(n, 0, sizeof *n); n->fn = fn; n->arg = arg;
  pthread_t pt; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 256 << 10);
  if (pthread_create(&pt, &a, native_main, n)) return 0;
  pthread_detach(pt);
  return 1;
}
