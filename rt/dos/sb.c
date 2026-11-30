// SPDX-License-Identifier: GPL-2.0-or-later
// A Sound Blaster (DSP 2.01) at 220h, IRQ 5, DMA 1, as a game's setup names it, and the DMA controller (8237):
// 8-bit unsigned mono, single-cycle and auto-initialized DMA, the time constant, the block size, the speaker, the
// IRQ a block's end raises (and the one command F2h forces, which drivers detect the card's IRQ with). What it plays
// goes to the mixer (rt/mixer.h) at 48 kHz: each sample of the card's rate is held until the next.
#include "dos.h"
#include "mixer.h"

// ---- the DMA controller: channels 0-3 (8-bit) ----
static struct { u16 base_addr, base_count, addr, count; u8 page, mode, masked; } ch[4];
static int flipflop;
static const u8 page_port[4] = {0x87, 0x83, 0x81, 0x82};
static u8 regs[0x100];
u32 dos_dma_in(u16 port) {
  if (port < 8) {
    int n = port >> 1; u16 v = port & 1 ? ch[n].count : ch[n].addr;
    u8 b = flipflop ? v >> 8 : v & 0xFF; flipflop ^= 1; return b;
  }
  if (port == 0x08) return 0;   // status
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
  else for (int i = 0; i < 4; i++) if (port == page_port[i]) ch[i].page = v;
  pthread_mutex_unlock(&mixer_lock);
}
// the next byte of channel n's transfer (and the transfer's end: the count wraps; auto-init starts it again)
static int dma_byte(int n, u8 *out) {
  if (ch[n].masked) return 0;
  *out = M8((u32)ch[n].page << 16 | ch[n].addr);
  ch[n].addr += (ch[n].mode & 0x20) ? -1 : 1;
  if (ch[n].count-- == 0) {
    if (ch[n].mode & 0x10) { ch[n].addr = ch[n].base_addr; ch[n].count = ch[n].base_count; }
    else ch[n].masked = 1;
  }
  return 1;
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
  { static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_SB_LOG") != 0;   // (debugging: each command)
    if (dbg && n++ < 2000) rt_log("dos: SB command %02x %02x %02x (DMA1 page %x addr %x count %x mode %x masked %d)", cmd, args[0], args[1], ch[1].page, ch[1].addr, ch[1].count, ch[1].mode, ch[1].masked); }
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
  switch (port & 0xF) {
  case 0x5: return mixer_regs[mixer_index];
  case 0xA: return out_head != out_tail ? out_q[out_head++ & 15] : 0xFF;
  case 0xC: return 0x7F;                                           // ready for a command
  case 0xE: irq_pending = 0; return out_head != out_tail ? 0xFF : 0x7F;   // (reading it acknowledges the IRQ)
  }
  return 0xFF;
}
void dos_sb_out(u16 port, u8 v) {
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
int dos_sb_irq(void) { return __atomic_load_n(&irq_pending, __ATOMIC_SEQ_CST); }

// the mixer's source: the card's samples, each held for 48000/rate output frames
static void mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  float step = (float)rate / MIXER_RATE;
  for (u32 i = 0; i < frames; i++) {
    if (playing) {
      phase += step;
      while (phase >= 1 && playing) {
        phase -= 1; u8 b;
        if (dma_byte(SB_DMA, &b)) level = (b - 128) / 128.0f;
        if (--left == 0) {
          __atomic_store_n(&irq_pending, 1, __ATOMIC_SEQ_CST);
          { static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_SB_LOG") != 0; if (dbg && n++ < 200) rt_log("dos: SB block done (IRQ 5 raised)"); }
          if (autoinit) left = block + 1; else playing = 0;
        }
      }
    }
    float v = speaker ? level * 0.8f : 0;
    out[2 * i] += v; out[2 * i + 1] += v;
  }
}
static void start_output(void) {
  static int started; if (started) return; started = 1;
  rt_log("dos: Sound Blaster output at %u Hz (DMA %u)", rate, SB_DMA);
  pthread_mutex_unlock(&mixer_lock); mixer_add_source(mix, 0); mixer_start(); pthread_mutex_lock(&mixer_lock);
}
void dos_sb_init(void) {}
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
