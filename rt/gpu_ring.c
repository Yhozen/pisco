// SPDX-License-Identifier: GPL-2.0-or-later
// The GPU ring's writer (gpu_ring.h). The ring lives in shared memory: header words, then GPU_RING_BYTES of
// records (rt/d3d12_cmd.h has the layout). Front ends append at `head`; the back end consumes at `tail`.
#include "gpu_ring.h"

u32 *rt_gpu_ring;  // header words, then the records
static u8 *ring_data;
static pthread_mutex_t ring_lock = PTHREAD_MUTEX_INITIALIZER;
#define ring rt_gpu_ring
void rt_gpu_open(void) {
  if (__atomic_load_n(&ring, __ATOMIC_ACQUIRE)) return;
  pthread_mutex_lock(&ring_lock);   // (two threads may each bring their first record at once: one ring)
  if (!ring) {
    u32 *r = aligned_alloc(64, GPU_H_WORDS * 4 + GPU_RING_BYTES + GPU_RING_TAIL);
    if (!r) rt_fatal("gpu: no memory for the ring (%u bytes)", GPU_H_WORDS * 4 + GPU_RING_BYTES + GPU_RING_TAIL);
    memset(r, 0, GPU_H_WORDS * 4);
    r[GPU_H_SIZE] = GPU_RING_BYTES;
    ring_data = (u8 *)(r + GPU_H_WORDS);
    __atomic_store_n(&ring, r, __ATOMIC_RELEASE);
    host_gpu_open((uptr)r);
  }
  pthread_mutex_unlock(&ring_lock);
}
static u32 rec_pos;
// room for a record of `payload` bytes; the caller fills it and calls rt_gpu_rec_end. Holds ring_lock.
u8 *rt_gpu_rec_begin(u32 op, u32 payload) {
  rt_gpu_open();
  u32 bytes = (8 + payload + 3) & ~3u;
  if (bytes > GPU_RING_BYTES / 2) rt_fatal("gpu: a record of %u bytes does not fit the ring", bytes);
  pthread_mutex_lock(&ring_lock);
  u32 head = ring[GPU_H_HEAD], pos = head % GPU_RING_BYTES, need = bytes;
  if (pos + bytes > GPU_RING_BYTES) need += GPU_RING_BYTES - pos;
  for (;;) {
    u32 tail = __atomic_load_n(&ring[GPU_H_TAIL], __ATOMIC_ACQUIRE);
    if (GPU_RING_BYTES - (head - tail) >= need) break;
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);   // records published quietly: the back end may be asleep
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_TAIL], (int)tail, 50000000);
  }
  if (pos + bytes > GPU_RING_BYTES) {
    u32 skip = GPU_RING_BYTES - pos;
    ((u32 *)(ring_data + pos))[0] = GPU_R_WRAP; ((u32 *)(ring_data + pos))[1] = skip;
    head += skip; __atomic_store_n(&ring[GPU_H_HEAD], head, __ATOMIC_RELEASE);
    pos = 0;
  }
  u32 *h = (u32 *)(ring_data + pos); h[0] = op; h[1] = bytes;
  memset(h + 2, 0, bytes - 8);
  rec_pos = bytes;
  return (u8 *)(h + 2);
}
void rt_gpu_rec_end_quiet(void) {
  __atomic_store_n(&ring[GPU_H_HEAD], ring[GPU_H_HEAD] + rec_pos, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&ring_lock);
}
void rt_gpu_kick(void) { if (ring) __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4); }
void rt_gpu_rec_end(void) {
  __atomic_store_n(&ring[GPU_H_HEAD], ring[GPU_H_HEAD] + rec_pos, __ATOMIC_RELEASE);
  __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
  pthread_mutex_unlock(&ring_lock);
}
void rt_gpu_rec_words(u32 op, const u32 *w, u32 n) { u8 *p = rt_gpu_rec_begin(op, 4 * n); memcpy(p, w, 4 * n); rt_gpu_rec_end(); }

// Waits until the display has shown n frames more than when this last returned to the caller (*seen: its own, 0 at
// first); at once when it has already. 0: the host does not count them, or has stopped (a page that is not seen): the
// caller goes by its clock. Threads may share a *seen: what each waits for is fixed when it comes, so one that wakes first
// does not put the others off
static int refresh_wait(u32 *seen, u32 n) {
  static u32 stopped; if (!ring) return 0;
  u32 now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE);
  if (!now || now == stopped) return 0;
  stopped = 0; u32 last = __atomic_load_n(seen, __ATOMIC_RELAXED);   // (once: a present on the clock may set it to 0 meanwhile)
  if (!last) *seen = last = now;
  u32 goal = last + n;
  double until = host_now_us() + 16667.0 * n + 50000;
  while ((s32)(now - goal) < 0) {
    double left = until - host_now_us();
    if (left <= 0) { *seen = stopped = now; return 0; }
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_REFRESHES], (int)now, (s64)(left * 1000));
    now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE);
  }
  *seen = now; return 1;
}
int rt_gpu_refresh(u32 n) { static u32 seen; return refresh_wait(&seen, n); }
// The same for older games (rt_clock_vblank_wait), many of which move a step a frame: only while the count grows by 57 to
// 61 a second, measured over 2 s or more, so that such a game keeps its speed. Where a page gets 30 or 50 frames a second,
// or its display's rate gives an uneven count (75 Hz: 56; 100: 50 to 58; 144 and 240: 62), 0. The first 2 s are taken to be right
int rt_gpu_refresh_paced(u32 *seen, u32 n) {
  static u32 from, even = 1, busy; static double at; if (!ring) return 0;
  u32 now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE); if (!now) return 0;
  double t = host_now_us();
  if ((!from || t - at >= 2e6) && !__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) {   // (one thread at a time)
    if (!from || t - at >= 2e6) {   // (still: another may have done it just now)
      if (from) { double hz = (now - from) * 1e6 / (t - at); even = hz >= 57 && hz <= 61; }
      from = now; at = t;
    }
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
  }
  return even && refresh_wait(seen, n);
}

static u32 presents;
void rt_gpu_present(u32 resource, u64 token, u32 interval) { // D3D12's PresentX, DXGI's Present (rt/windows/dxgi_swapchain.c), Direct3D 9's Present
  u32 w[4] = {resource, (u32)token, (u32)(token >> 32), interval}; rt_gpu_rec_words(GPU_R_PRESENT, w, 4);
  presents++;
  // three frames in flight at most (DXGI's default maximum frame latency): wait until the GPU has run the frame three
  // before this one. vkQuake: 2 frames, 653 frames a second; 3, with web/gpu/backend.js's EARLY 24, 746 (1 measured as
  // 2, and 3 with EARLY 8 slower: most of its fences then waited for the GPU)
  // One, while the GPU is what the app waits for, and far behind: more than 100 ms in each of the last 4 presents.
  // The GPU then has its next frame either way, and what the player does shows two frames sooner (a third of a
  // second each where a software renderer draws San Andreas). Three again after 4 presents that waited less than
  // 50 ms. (It was 20 ms and 10 ms. The wait is for the page's work on the frame as well as the GPU's, and where the
  // app and the page together take longer than the GPU, one in flight leaves the GPU idle between frames: in a model
  // of the three, app 24 ms, page 15 ms, GPU 25 ms, a spell of slow frames left the app at 38.7 ms a frame where
  // three in flight gave 25.0, with no way back, since at one in flight the wait holds the page's time too. With
  // 100 ms and 50 ms no case of 616, page up to 50 ms and GPU up to 300 ms, was more than 3 % slower than with three.
  // A second model, a reviewer's, where the page begins a frame's work at its present: none of the 616 with times that
  // vary by 5 % or 15 %; with exact times the 9 whose page takes just 50 ms, the wait then being 50 ms and not less.
  // There is still no way back where the page itself needs more than 50 ms a frame, the wait at one in flight holding
  // all of it: of 441 such cases, page 55 to 150 ms, 49 were more than 3 % slower than with three, the worst 137.6 ms
  // a frame against 100.0 (app 75 ms, page 100, GPU 100). A frame takes 60 ms and more there with three as well.
  // Neither model is kept in the repository, and no app was measured with these numbers.)
  static u32 ahead = 3, streak; double t0 = 0;
  while (__atomic_load_n(&ring[GPU_H_PRESENTS], __ATOMIC_ACQUIRE) + ahead < presents) {
    u32 e = __atomic_load_n(&ring[GPU_H_EPOCH], __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&ring[GPU_H_PRESENTS], __ATOMIC_ACQUIRE) + ahead >= presents) break;
    if (!t0) t0 = host_now_us();
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_EPOCH], (int)e, 100000000);
  }
  double waited = t0 ? host_now_us() - t0 : 0;
  streak = (ahead == 3 ? waited > 100000 : waited < 50000) ? streak + 1 : 0;
  if (streak == 4) { ahead = 4 - ahead; streak = 0; if (rt_trace) rt_log("present %u: %u in flight at most, the GPU %s", presents, ahead, ahead == 1 ? "behind" : "keeping up"); }
}
// the word that says how far guest memory is written: a back end that keeps none has written it all when the tail moves.
// (*at: the position. The tail is read first: a back end that starts in between has read nothing up to it)
static u32 *settled_word(u32 *at) {
  *at = __atomic_load_n(&ring[GPU_H_TAIL], __ATOMIC_ACQUIRE);
  if (!__atomic_load_n(&ring[GPU_H_SETTLES], __ATOMIC_ACQUIRE)) return &ring[GPU_H_TAIL];
  *at = __atomic_load_n(&ring[GPU_H_SETTLED], __ATOMIC_ACQUIRE); return &ring[GPU_H_SETTLED];
}
int rt_gpu_lost(void) { return ring && __atomic_load_n(&ring[GPU_H_LOST], __ATOMIC_ACQUIRE); }
u32 rt_gpu_settled(void) { u32 at = 0; if (ring) settled_word(&at); return at; }
// (positions wrap: what is not settled is ahead of the word by at most twice the ring's size, any other is behind it)
static int past(u32 at, u32 settled) { return at - settled - 1u >= 2u * GPU_RING_BYTES; }
u32 rt_gpu_head(void) { return ring ? __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE) : 0; }
int rt_gpu_settled_past(u32 at) { return past(at, rt_gpu_settled()); }
void rt_gpu_wait_settled(u32 at) {
  if (!ring) return;
  for (;;) {
    u32 now, *word = settled_word(&now);
    if (past(at, now)) return;
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
    __builtin_wasm_memory_atomic_wait32((int *)word, (int)now, 50000000);
  }
}
// A thread that asks 32 times within 100 us does nothing else: it sleeps until the back end has written more, 1 ms at
// most (the back end stores the word without waking anyone while it has more to read: web/gpu/ring.js, run). Then the
// count begins again: work of more than about 3 us between two asks is not slowed, and a lock that the program holds around
// each ask is free 32 times between two sleeps (docs/ezengine.md, "Queries, without waiting", has both measured).
int rt_gpu_asked_again(GpuAsks *a, u32 at) {
  if (!ring) return 0;
  if (!a->n++) { a->since = host_now_us(); return 0; }
  if (a->n < 32) return 0;
  double now = host_now_us(); a->n = 0;
  if (now - a->since > 100) return 0;
  u32 told, *word = settled_word(&told);
  if (!past(at, told)) {
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
    __builtin_wasm_memory_atomic_wait32((int *)word, (int)told, 1000000);
  }
  return 1;
}
void rt_gpu_wait_read(u32 at) {
  if (!ring) return;
  for (;;) {
    u32 now = __atomic_load_n(&ring[GPU_H_TAIL], __ATOMIC_ACQUIRE);
    if (at - now - 1u >= GPU_RING_BYTES) return;
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_TAIL], (int)now, 50000000);
  }
}
void rt_gpu_drain(void) {
  if (!ring) return;
  for (;;) {
    u32 at, *word = settled_word(&at);
    if (at == __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE)) return;
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
    __builtin_wasm_memory_atomic_wait32((int *)word, (int)at, 50000000);
  }
}
// (what the device can do is said once any record was read: d3d12_cmd.h; the end of no structure is one that does nothing)
int rt_gpu_can(u32 feature) { return (rt_gpu_features() & feature) != 0; }
u32 rt_gpu_features(void) {
  static u32 has, asked; if (__atomic_load_n(&asked, __ATOMIC_ACQUIRE)) return has;
  rt_gpu_open(); u32 none[2] = {0, 0}; rt_gpu_rec_words(GPU_R_RAYS_END, none, 2); rt_gpu_drain();
  has = __atomic_load_n(&rt_gpu_ring[GPU_H_FEATURES], __ATOMIC_ACQUIRE); __atomic_store_n(&asked, 1, __ATOMIC_RELEASE);
  return has;
}
void rt_gpu_finish(void) {
  static int gave_up; if (!ring || gave_up) return;   // (an app of two Direct3Ds asks twice)
  const u32 end = __atomic_load_n(&ring[GPU_H_HEAD], __ATOMIC_ACQUIRE); u32 last = ~end; double since = 0;
  for (;;) {
    u32 at, *word = settled_word(&at); double now = host_now_us();
    if (past(end, at)) return;
    if (at != last) { last = at; since = now; }
    else {   // (a back end that has begun may take long over one record: the pipelines of a software renderer)
      int begun = at || __atomic_load_n(&ring[GPU_H_SETTLES], __ATOMIC_ACQUIRE); double most = begun ? 60e6 : 10e6;
      if (now - since > most) { gave_up = 1; rt_log(begun ? "gpu: the back end has got no further for 60 s: the process ends without it" : "gpu: nothing has read the ring for 10 s: the process ends without it"); return; }
    }
    __builtin_wasm_memory_atomic_notify((int *)&ring[GPU_H_HEAD], 4);
    __builtin_wasm_memory_atomic_wait32((int *)word, (int)at, 50000000);
  }
}
