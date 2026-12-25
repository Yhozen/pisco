// SPDX-License-Identifier: GPL-2.0-or-later
// The host's input block: the first gamepad (the browser's, or the page's touch controls) and the keys held, which the
// host writes into shared memory. GameInput (rt/gdk/gameinput.c) and XInput (rt/windows-x64/xinput.c,
// rt/windows-x86/xinput.c) read the same one.
#include <sched.h>
#include "pad.h"

HOST("input_open") void host_input_open(uptr block);   // the host writes the first gamepad and the keys held into this block of 32 words: 0 a sequence, odd while the host writes, 1 the number of keys, 2..17 the keys (virtual key | scan code << 8), 18 gamepad connected, 19 its buttons (GameInputGamepadButtons), 20..25 floats (left trigger, right trigger, left x, left y, right x, right y)
static u32 *input_block;
int rt_pad_opened(void) { return __atomic_load_n(&input_block, __ATOMIC_ACQUIRE) != 0; }
u32 *rt_pad_block(void) {
  static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lock);
  if (!input_block) { u32 *b = aligned_alloc(64, 128); memset(b, 0, 128); host_input_open((uptr)b); __atomic_store_n(&input_block, b, __ATOMIC_RELEASE); }
  pthread_mutex_unlock(&lock);
  return input_block;
}
// The gamepad's words, whole: a copy the host did not write into while it was taken
void rt_pad_snapshot(u32 snap[32]) {
  if (!rt_pad_opened()) rt_pad_block();
  for (int tries = 0; tries < 8; tries++) {
    u32 s0 = __atomic_load_n(&input_block[0], __ATOMIC_ACQUIRE);
    memcpy(snap, input_block, 32 * 4);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (!(s0 & 1) && __atomic_load_n(&input_block[0], __ATOMIC_ACQUIRE) == s0) return;
    sched_yield();
  }   // a host that keeps writing: the last copy
}
