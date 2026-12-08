// SPDX-License-Identifier: GPL-2.0-or-later
// The RIOT (MOS 6532) but for its RAM (which the bus reaches itself): port A, the joysticks (SWCHA: player 0 in the
// high nibble, right, left, down, up from bit 7; 0 when pushed), port B, the console's switches (SWCHB: bit 0 reset,
// bit 1 select, 0 when pressed; bit 3 colour; bits 6 and 7 the difficulties), and the interval timer. The timer is
// worked out from the cycle count when it is read: a value written to TIM1T, TIM8T, TIM64T or T1024T goes down by one
// every 1, 8, 64 or 1024 cycles; past 0 it sets its flag and goes on down from 0xFF once a cycle, until INTIM is read,
// which clears the flag and goes back to the interval.
#include "rt.h"
#include "atari-2600/atari.h"

static u8 swcha = 0xFF, swchb = 0x0B, swacnt, swbcnt;
static u8 timer_value, timer_flag;
static u32 timer_shift = 10;
static u64 timer_set;

void a26_riot_input(u8 a, u8 b) { swcha = a; swchb = (u8)((swchb & ~0x03) | (b & 0x03)); }

static u8 intim(void) {
  u64 e = a26.cyc - timer_set, ticks = e >> timer_shift;
  if (ticks <= timer_value) return (u8)(timer_value - ticks);
  timer_flag = 0x80;
  u64 past = e - ((u64)(timer_value + 1) << timer_shift);
  return (u8)(0xFF - past);
}
u8 a26_riot_read(u16 a) {
  if (!(a & 4)) switch (a & 3) {
    case 0: return (u8)((swcha & ~swacnt) | (0xFF & swacnt));
    case 1: return swacnt;
    case 2: return swchb;
    default: return swbcnt;
  }
  if (a & 1) { (void)intim(); u8 f = timer_flag; return f; }
  // INTIM: past 0, reading it clears the flag and puts the timer back to its interval, from the value it has reached
  u8 v = intim();
  if (timer_flag) { timer_value = v; timer_set = a26.cyc; timer_flag = 0; }
  return v;
}
void a26_riot_write(u16 a, u8 v) {
  if ((a & 0x14) == 0x14) {   // a timer: TIM1T, TIM8T, TIM64T, T1024T
    static const u32 shift[4] = {0, 3, 6, 10};
    timer_shift = shift[a & 3]; timer_value = v; timer_set = a26.cyc + 1; timer_flag = 0;
    return;
  }
  if (!(a & 4)) switch (a & 3) {
    case 1: swacnt = v; return;
    case 3: swbcnt = v; return;
    default: return;          // the joysticks and the switches are inputs
  }
}
