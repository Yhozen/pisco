// SPDX-License-Identifier: GPL-2.0-or-later
// An OPL3 (YMF262) at 388h-38Bh, the FM chip of a Sound Blaster, which HMI's MIDI driver plays music on: Nuke.YKT's
// Nuked OPL3 (third_party/, LGPL-2.1-or-later, unchanged) makes the sound, mixed at 48 kHz (rt/mixer.h). Its two
// timers are modelled here, for the status a driver's detection reads: a timer started is expired once its time
// has passed on the clock, or after a few reads of the status (a detection loop that counts its reads).
#include "dos.h"
#include "mixer.h"
#include "third_party/opl3.c"

static opl3_chip chip;
static int started;
static u16 index_reg;
static u8 t1, t2, timer_ctl, status;
static u64 t1_start, t2_start; static unsigned reads_since, notes;

static void mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  for (u32 i = 0; i < frames; i++) {
    int16_t s[2]; OPL3_GenerateResampled(&chip, s);
    out[2 * i] += s[0] / 32768.0f; out[2 * i + 1] += s[1] / 32768.0f;
  }
}
static void start(void) {
  if (started) return; started = 1;
  OPL3_Reset(&chip, MIXER_RATE);
  mixer_add_source(mix, 0); mixer_start();
  rt_log("dos: an OPL3 at 388h (Nuked OPL3), mixed at %u Hz", MIXER_RATE);
}
u32 dos_opl_in(u16 port) {
  if ((port & 3) != 0) return 0xFF;
  u64 now = rt_uptime_us(); reads_since++;
  if ((timer_ctl & 1) && !(timer_ctl & 0x40) && (now - t1_start >= (u64)(256 - t1) * 80 || reads_since > 16)) status |= 0x40;
  if ((timer_ctl & 2) && !(timer_ctl & 0x20) && (now - t2_start >= (u64)(256 - t2) * 320 || reads_since > 16)) status |= 0x20;
  return (status & 0x60) ? (status | 0x80) : status;
}
void dos_opl_out(u16 port, u8 v) {
  if (!(port & 1)) { index_reg = (u16)(v | ((port & 2) ? 0x100 : 0)); return; }
  if (index_reg == 0x02) { t1 = v; return; }
  if (index_reg == 0x03) { t2 = v; return; }
  if (index_reg == 0x04) {
    if (v & 0x80) { status = 0; return; }   // the IRQ's reset: both flags off
    u64 now = rt_uptime_us(); reads_since = 0;
    if ((v & 1) && !(timer_ctl & 1)) t1_start = now;
    if ((v & 2) && !(timer_ctl & 2)) t2_start = now;
    timer_ctl = v; return;
  }
  start();
  { static unsigned w; if (!(w++ & 1023)) rt_log("dos: OPL3 writes %u (%03x = %02x)", w, index_reg, v); }
  { static int dbg = -1; static unsigned n; if (dbg < 0) dbg = getenv("SW_OPL_LOG") != 0;   // (debugging: the writes from the first note on)
    if (dbg && (notes || ((index_reg & 0xF0) == 0xB0 && (v & 0x20))) && n++ < 4000) rt_log("dos: OPL3 %03x = %02x", index_reg, v); }
  if ((index_reg & 0xF0) == 0xB0 && (v & 0x20) && !(notes++ % 1000))   // a note on: the first, then every 1000th, in the log
    rt_log("dos: OPL3 note on %u (register %03x = %02x)", notes, index_reg, v);
  pthread_mutex_lock(&mixer_lock);
  OPL3_WriteReg(&chip, index_reg, v);
  pthread_mutex_unlock(&mixer_lock);
}
