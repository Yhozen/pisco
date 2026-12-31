// SPDX-License-Identifier: GPL-2.0-or-later
// The app's clock (rt.h).
#include <time.h>
#include <pthread.h>
#include "rt.h"

// The app's clock (rt.h): the host's, or with SW_CLOCK=<microseconds a frame> a virtual one that starts at a
// fixed date (2005-01-01 12:00 UTC) and moves only when the app presents a frame or sleeps.
static u64 clock_step, clock_virtual; static int clock_mode; // 0 not asked yet, 1 the host's, 2 virtual
static void clock_init(void) { const char *e = getenv("SW_CLOCK"); clock_step = e ? strtoull(e, 0, 10) : 0; clock_mode = clock_step ? 2 : 1; }
int rt_clock_virtual(void) { if (!clock_mode) clock_init(); return clock_mode == 2; }

// A recipe's [quirks] longest_frame = <ms> (docs/spec/recipe.md): the host's clock, but between two presented frames
// no more than that much of it passes for the app. From a frame on the clock runs as the host's for <ms>, then
// stands until the next frame: what a frame took beyond that is time that did not pass (`held_lost`), for every
// clock the app reads and for the sound, which is mixed up to this clock. For a game that counts no more than so
// much of its own time for a frame while something else of it follows the real clock: a long frame (a pipeline
// made, a page that is not shown, a slow host) then sets the two apart.
// What still passes: what the frame thread (the one that presented last) sleeps or waits out by its own time-out
// (`held_credit`: an app that waits two seconds between two frames gets them), and the time between that thread's
// reads of the standing clock once it has read it CLOCK_POLLS times in the frame (it waits for time by reading it;
// a millisecond a read at most, so that a stall between two reads is not counted). Before the first frame, and
// after the frame thread ended until another presents, the clock is the host's less what was lost.
// Sleeps and time-outs themselves are the host's: a thread that sleeps 10 ms while the clock stands wakes after
// 10 ms and finds that no time passed. Nothing of this on a virtual clock, where a frame is its time already.
__attribute__((weak)) extern const int rt_longest_frame;   // recipe.gen.c: milliseconds, 0 without the quirk
#define CLOCK_POLLS 16384
static pthread_mutex_t held_lock = PTHREAD_MUTEX_INITIALIZER;
static u64 held_frame, held_lost, held_credit, held_last; static s64 held_real;   // (held_frame: the host's clock at the last frame, 0 when no frame thread)
static pthread_t held_thread; static u32 held_polls; static u64 held_polled;   // the frame thread's reads of the standing clock in this frame, and the last one's time
static u64 mono_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000; }
int rt_clock_held(void) { return &rt_longest_frame && rt_longest_frame > 0 && !rt_clock_virtual(); }
// what the running frame took beyond what may pass (with held_lock)
static u64 held_over(u64 now) {
  if (!held_frame) return 0;
  u64 may = 1000ull * (u64)rt_longest_frame + held_credit, took = now - held_frame;
  return took > may ? took - may : 0;
}
// the held clock: the host's monotonic clock less the time that did not pass. It never goes back
static u64 held_us(void) {
  pthread_mutex_lock(&held_lock);
  u64 now = mono_us(), over = held_over(now);
  if (over && pthread_equal(pthread_self(), held_thread)) {
    if (++held_polls > CLOCK_POLLS) { u64 since = now - held_polled; held_credit += since > 1000 ? 1000 : since; over = held_over(now); }
    held_polled = now;
  }
  u64 t = now - held_lost - over;
  if (t < held_last) t = held_last;
  held_last = t;
  pthread_mutex_unlock(&held_lock);
  return t;
}
// a frame was presented by this thread: what it took beyond what may pass is lost, and the next begins
static void held_frame_shown(void) {
  pthread_mutex_lock(&held_lock);
  u64 now = mono_us();
  held_lost += held_over(now); held_frame = now; held_credit = 0; held_polls = 0; held_thread = pthread_self();
  pthread_mutex_unlock(&held_lock);
}
// this thread slept, or waited to its time-out, for `us` by its own asking
void rt_clock_slept(u64 us) {
  if (!rt_clock_held()) return;
  pthread_mutex_lock(&held_lock);
  if (held_frame && pthread_equal(pthread_self(), held_thread)) held_credit += us;
  pthread_mutex_unlock(&held_lock);
}
// this thread ends: without a frame thread the clock is the host's again, less what was lost
void rt_clock_thread_ends(void) {
  if (!rt_clock_held()) return;
  pthread_mutex_lock(&held_lock);
  if (held_frame && pthread_equal(pthread_self(), held_thread)) { held_lost += held_over(mono_us()); held_frame = 0; }
  pthread_mutex_unlock(&held_lock);
}
// The clock the sound is mixed by (mixer.c): the host's monotonic clock, held as the app's is
u64 rt_clock_mono_us(void) { return rt_clock_held() ? held_us() : mono_us(); }
// the microseconds that did not pass for the app so far
u64 rt_clock_held_lost_us(void) { if (!rt_clock_held()) return 0; pthread_mutex_lock(&held_lock); u64 l = held_lost + held_over(mono_us()); pthread_mutex_unlock(&held_lock); return l; }

// The host's clock, read cheaply (rt.h). Each read of host_now_us goes to the host's JavaScript, some 70 to 90 ns; an
// engine reads it millions of times a second (Gothic 1 Remake's render thread: QueryPerformanceCounter, a fifth of its
// time; its task threads: rdtsc in their wait loops). So after a thread's TICKER_READS reads within TICKER_SPAN µs the
// host is asked, once, for a ticker (web/clock-ticker.mjs): a thread of its own that writes its clock to `tick` every
// 100 µs or so, from then on read for a nanosecond. The word only goes forward (the ticker and the readers below raise
// it, never lower it), so a read is never less than one made before on any thread, as Windows' clocks are; it is at
// most a tick behind the host's. A thread that finds the word unchanged after TICK_STALE reads looks at the host's
// clock itself and moves the word on: a wait shorter than a tick (Unreal's 53 cycles of rdtsc, 40 times over) ends as
// it does on the host's clock and not at the next tick, and a ticker held up by busy threads, or stopped, holds
// nobody. A ticker that cannot tick that often (Windows' timers wake a thread every 15.6 ms: two reads around 3 ms of
// work were the same) never writes the word, and one whose word nobody reads rests: the word is 0 again, reads go to the
// host, and a thread that reads that often wakes it. The fence: a guest's load of what another thread read is a plain one, which ARM may do after the word's.
#define TICKER_READS 4096
#define TICKER_SPAN 20000
#define TICK_STALE 64
// the host's clock in µs, written by its ticker (0 while there is none), and what the two tell each other (web/clock-ticker.mjs)
static struct { u64 word; s32 state, read; } ticker __attribute__((aligned(8)));   // state: 0 not asked for, 1 asked for, 2 at rest; read: a thread has seen a new word
#define tick ticker.word
static __thread double burst_at; static __thread u32 burst_reads, same_reads; static __thread u64 same_word;
static u64 tick_raise(u64 to) {   // the word to at least `to`; what it is now
  u64 w = __atomic_load_n(&tick, __ATOMIC_RELAXED);
  while (w && w < to && !__atomic_compare_exchange_n(&tick, &w, to, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
  return w < to ? to : w;
}
static __thread double host_last;   // what this thread read last: a read before the ticker's first word may be after it
double rt_host_us(void) {
  u64 w = __atomic_load_n(&tick, __ATOMIC_RELAXED);
  if (w) { __atomic_thread_fence(__ATOMIC_SEQ_CST); w = __atomic_load_n(&tick, __ATOMIC_RELAXED); }   // (no ticker, no fence: some 20 ns on x86)
  if (w) {
    if (w == same_word && ++same_reads >= TICK_STALE) {
      same_reads = 0; double now = host_now_us();
      if (now > (double)w) w = tick_raise((u64)now);
    } else if (w != same_word) { same_word = w; same_reads = 0; __atomic_store_n(&ticker.read, 1, __ATOMIC_RELAXED); }
    double v = (double)w; if (v < host_last) v = host_last;
    return host_last = v;
  }
  double now = host_now_us();
  if (++burst_reads >= TICKER_READS) {
    if (now - burst_at < TICKER_SPAN && __atomic_load_n(&ticker.state, __ATOMIC_RELAXED) != 1) {
      s32 was = __atomic_exchange_n(&ticker.state, 1, __ATOMIC_SEQ_CST);
      if (was == 0) host_clock_ticker((uptr)&ticker); else if (was == 2) __builtin_wasm_memory_atomic_notify(&ticker.state, 1);
    }
    burst_reads = 0; burst_at = now;
  }
  return host_last = now;
}

// a fork's child: a copy of the parent's memory, the word with it, and no ticker writes into it. It reads the host
// until it reads that often itself (rt/linux-x64/process.c)
void rt_clock_forked(void) { __atomic_store_n(&tick, 0, __ATOMIC_RELAXED); ticker.state = ticker.read = 0; burst_reads = 0; }

u64 rt_now_us(void) {
  if (rt_clock_virtual()) return 1104580800000000ull + __atomic_load_n(&clock_virtual, __ATOMIC_SEQ_CST);
  struct timespec t; clock_gettime(CLOCK_REALTIME, &t); u64 real = (u64)t.tv_sec * 1000000 + (u64)t.tv_nsec / 1000;
  if (!rt_clock_held()) return real;
  // the date is the host's when the clock is first read, and moves with the held clock from there
  u64 held = held_us();
  pthread_mutex_lock(&held_lock); if (!held_real) held_real = (s64)real - (s64)held; s64 at = held_real; pthread_mutex_unlock(&held_lock);
  return (u64)(at + (s64)held);
}
__attribute__((weak)) void mixer_clock_moved(void);   // mixer.c, in the bases that have sound: under a virtual clock the sound is mixed up to the clock as it moves
// process.c, in the Windows bases: the threads on a virtual clock (docs/spec/sessions.md, Time). The thread that
// presents frames is the frame thread; after the first frame only it moves the clock by sleeping or reading it, and
// a thread that waits for the clock wakes when it moves far enough.
__attribute__((weak)) void rt_clock_threads_moved(void);   // the clock moved: the threads it reached wake
__attribute__((weak)) void rt_clock_threads_frame(void);   // this thread presented a frame
__attribute__((weak)) int rt_clock_threads_read(void);     // a read of the clock by a thread other than the frame thread: 1
static u32 clock_polls;   // reads of the clock since it last moved for another reason than being read
__attribute__((weak)) void rt_registry_clock_moved(void);  // rt/windows/registry.c: what the app changed there is kept a second later
static void clock_moved(void) { if (mixer_clock_moved) mixer_clock_moved(); if (rt_clock_threads_moved) rt_clock_threads_moved(); if (rt_registry_clock_moved) rt_registry_clock_moved(); }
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
void rt_clock_polled(void) {
  if (!rt_clock_virtual() || (rt_clock_threads_read && rt_clock_threads_read())) return;
  u32 n = __atomic_add_fetch(&clock_polls, 1, __ATOMIC_RELAXED);
  if (n >= CLOCK_POLLS && !(n & 63)) { __atomic_add_fetch(&clock_virtual, 1000, __ATOMIC_SEQ_CST); clock_moved(); }
}
u64 rt_clock_virtual_us(void) { return __atomic_load_n(&clock_virtual, __ATOMIC_SEQ_CST); }   // the virtual clock since it started
// The display the app is shown on, when the host has one and says so (SW_DISPLAY: the native host's window sets it);
// what it does not say is left as it was
int rt_host_display(s32 *w, s32 *h, u32 *hz) {
  const char *e = getenv("SW_DISPLAY"); int a, b, c = 0;
  if (!e || sscanf(e, "%dx%d@%d", &a, &b, &c) < 2 || a < 1 || b < 1) return 0;
  *w = a; *h = b; if (c > 0) *hz = (u32)c;
  return 1;
}
// A present that waits for the display's vertical blank (Direct3D 9's presentation interval, a recipe's [quirks]
// vsync = "forced", DXGI's WaitForVBlank): the blanks are every 1/hz s of the host's clock from the first wait, and a
// present of `blanks` of them comes that many after the one before. A frame that comes later than its blank is shown
// at once and the grid starts again from it, so a slow app does not wait a whole period more after every frame (as
// DXGI's Present, rt/windows/dxgi_swapchain.c), and an app that holds itself to fewer frames than the display's
// (San Andreas, to 25 a second) never waits here. On a virtual clock a frame is its time already, and SW_PACE=off
// waits for nothing.
void rt_clock_vblank_wait(u32 hz, u32 blanks) {
  static int off = -1; if (off < 0) { const char *e = getenv("SW_PACE"); off = e && !strcmp(e, "off"); }
  if (rt_clock_virtual() || off || !hz || !blanks) return;
  static u64 next; u64 now = (u64)host_now_us(), period = 1000000ull * blanks / hz;
  if (!next) next = now;
  next += period;
  if (next > now) { struct timespec ts = {(time_t)((next - now) / 1000000), (long)((next - now) % 1000000) * 1000}; nanosleep(&ts, 0); }
  else next = now;
}
void rt_clock_advance_frame(void) {
  if (rt_clock_held()) { held_frame_shown(); return; }
  if (rt_clock_virtual() && rt_clock_threads_frame) rt_clock_threads_frame();
  rt_clock_advance(clock_step);
}
// What the system has been up for: it started a minute before the first time anyone asked. On the host's clock it is the
// one that only goes forward, to the microsecond: the date, which it was read from before, moves by whole milliseconds
// in a page and in Node, and a game that measures its frames by QueryPerformanceCounter saw them a millisecond off
u64 rt_uptime_us(void) { static u64 boot; u64 now = rt_clock_virtual() || rt_clock_held() ? rt_now_us() : (u64)rt_host_us(); if (!boot) boot = now - 60000000; return now - boot; }
// The date the system started at: the date less the time it has been up, taken once. The two are different clocks on
// the host's (the date moves in whole milliseconds and can be set), so their difference moves: a file's time, which is
// this date, was a second more or less from one call to the next
u64 rt_boot_us(void) { static u64 boot; if (!boot) boot = rt_now_us() - rt_uptime_us(); return boot; }
