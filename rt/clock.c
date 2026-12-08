// SPDX-License-Identifier: GPL-2.0-or-later
// The app's clock (rt.h).
#include <time.h>
#include "rt.h"

// The app's clock (rt.h): the host's, or with SW_CLOCK=<microseconds a frame> a virtual one that starts at a
// fixed date (2005-01-01 12:00 UTC) and moves only when the app presents a frame or sleeps.
static u64 clock_step, clock_virtual; static int clock_mode; // 0 not asked yet, 1 the host's, 2 virtual
static void clock_init(void) { const char *e = getenv("SW_CLOCK"); clock_step = e ? strtoull(e, 0, 10) : 0; clock_mode = clock_step ? 2 : 1; }
int rt_clock_virtual(void) { if (!clock_mode) clock_init(); return clock_mode == 2; }
u64 rt_now_us(void) {
  if (rt_clock_virtual()) return 1104580800000000ull + __atomic_load_n(&clock_virtual, __ATOMIC_SEQ_CST);
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000;
}
__attribute__((weak)) void mixer_clock_moved(void);   // mixer.c, in the bases that have sound: under a virtual clock the sound is mixed up to the clock as it moves
// process.c, in the Windows bases: the threads on a virtual clock (docs/spec/sessions.md, Time). The thread that
// presents frames is the frame thread; after the first frame only it moves the clock by sleeping or reading it, and
// a thread that waits for the clock wakes when it moves far enough.
__attribute__((weak)) void rt_clock_threads_moved(void);   // the clock moved: the threads it reached wake
__attribute__((weak)) void rt_clock_threads_frame(void);   // this thread presented a frame
__attribute__((weak)) int rt_clock_threads_read(void);     // a read of the clock by a thread other than the frame thread: 1
static u32 clock_polls;   // reads of the clock since it last moved for another reason than being read
static void clock_moved(void) { if (mixer_clock_moved) mixer_clock_moved(); if (rt_clock_threads_moved) rt_clock_threads_moved(); }
void rt_clock_advance(u64 us) { if (rt_clock_virtual()) { __atomic_store_n(&clock_polls, 0, __ATOMIC_RELAXED); if (!us) return; __atomic_add_fetch(&clock_virtual, us, __ATOMIC_SEQ_CST); clock_moved(); } }
// to `us` since the clock started, unless it is there already (two threads may ask for the same time)
void rt_clock_advance_to(u64 us) {
  if (!rt_clock_virtual()) return;
  u64 now = __atomic_load_n(&clock_virtual, __ATOMIC_SEQ_CST);
  while (now < us && !__atomic_compare_exchange_n(&clock_virtual, &now, us, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {}
  __atomic_store_n(&clock_polls, 0, __ATOMIC_RELAXED);
  clock_moved();
}
// An app that waits for time by reading the clock in a loop (Tag's frame limiter: PeekMessage, QueryPerformanceCounter)
// would wait for ever on a virtual clock, which moves only when a frame is presented or the app sleeps: after
// CLOCK_POLLS reads since it last moved for another reason, every 64th read moves it on by a millisecond. An app
// that reads it less often between two frames is not affected: ezEngine's profiling reads it some hundreds of times
// a frame, a count that is not the same on every run. Only the frame thread's reads count (process.c).
#define CLOCK_POLLS 16384
void rt_clock_polled(void) {
  if (!rt_clock_virtual() || (rt_clock_threads_read && rt_clock_threads_read())) return;
  u32 n = __atomic_add_fetch(&clock_polls, 1, __ATOMIC_RELAXED);
  if (n >= CLOCK_POLLS && !(n & 63)) { __atomic_add_fetch(&clock_virtual, 1000, __ATOMIC_SEQ_CST); clock_moved(); }
}
u64 rt_clock_virtual_us(void) { return __atomic_load_n(&clock_virtual, __ATOMIC_SEQ_CST); }   // the virtual clock since it started
// A present that waits for the display's vertical blank (a recipe's [quirks] vsync = "forced"): the blanks are every
// 1/hz s of the host's clock from the first wait. A frame that comes later than its blank is shown at once and the
// grid starts again from it, so a slow app does not wait a whole period more after every frame (as DXGI's Present,
// rt/windows-x64/dxgi_swapchain.c). On a virtual clock a frame is its time already, and SW_PACE=off waits for nothing.
void rt_clock_vblank_wait(u32 hz) {
  static int off = -1; if (off < 0) { const char *e = getenv("SW_PACE"); off = e && !strcmp(e, "off"); }
  if (rt_clock_virtual() || off || !hz) return;
  static u64 next; u64 now = (u64)host_now_us(), period = 1000000ull / hz;
  if (!next) next = now;
  next += period;
  if (next > now) { struct timespec ts = {(time_t)((next - now) / 1000000), (long)((next - now) % 1000000) * 1000}; nanosleep(&ts, 0); }
  else next = now;
}
void rt_clock_advance_frame(void) { if (rt_clock_virtual() && rt_clock_threads_frame) rt_clock_threads_frame(); rt_clock_advance(clock_step); }
// What the system has been up for: it started a minute before the first time anyone asked
u64 rt_uptime_us(void) { static u64 boot; u64 now = rt_now_us(); if (!boot) boot = now - 60000000; return now - boot; }
