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

static u32 presents;
void rt_gpu_present(u32 resource, u64 token, u32 interval) { rt_gpu_present_at(resource, token, interval, 0); }
// D3D12's PresentX, DXGI's Present (rt/windows/dxgi_swapchain.c), Direct3D 9's Present. `period`: the present waits
// for the display, that many microseconds from one to the next (0: it does not); the back end is told, and the
// caller then waits: rt_gpu_refresh_wait, or by the clock. The present's number is returned (the first is 1; counted
// where its record is written, so that two threads that present each have their own).
u32 rt_gpu_present_at(u32 resource, u64 token, u32 interval, u32 period) {
  u32 w[5] = {resource, (u32)token, (u32)(token >> 32), interval, period};
  u8 *p = rt_gpu_rec_begin(GPU_R_PRESENT, sizeof w); memcpy(p, w, sizeof w); u32 number = ++presents; rt_gpu_rec_end();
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
  // 100 ms and 50 ms no case of 616, page up to 50 ms and GPU up to 300 ms, was more than 3 % slower than with three.)
  static u32 ahead = 3, streak; double t0 = 0;
  while ((s32)(number - (__atomic_load_n(&ring[GPU_H_PRESENTS], __ATOMIC_ACQUIRE) + ahead)) > 0) {
    u32 e = __atomic_load_n(&ring[GPU_H_EPOCH], __ATOMIC_ACQUIRE);
    if ((s32)(number - (__atomic_load_n(&ring[GPU_H_PRESENTS], __ATOMIC_ACQUIRE) + ahead)) <= 0) break;
    if (!t0) t0 = host_now_us();
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_EPOCH], (int)e, 100000000);
  }
  double waited = t0 ? host_now_us() - t0 : 0;
  streak = (ahead == 3 ? waited > 100000 : waited < 50000) ? streak + 1 : 0;
  if (streak == 4) { ahead = 4 - ahead; streak = 0; if (rt_trace) rt_log("present %u: %u in flight at most, the GPU %s", number, ahead, ahead == 1 ? "behind" : "keeping up"); }
  return number;
}
// A present that waits for the display, where the back end shows the frames on one and sees its refreshes (a page:
// web/gpu/refresh.js). A frame the page draws is on the display from the refresh after, wherever between two
// refreshes it came: a wait counted on the clock drifts through them, and now and then two frames come between the
// same two refreshes (the first is never seen) or none does. So the back end gives each such frame a refresh of its
// own and says which (GPU_H_PACED, GPU_H_PACED_AT), and the present returns at that refresh: the app then draws its
// next frame for the one after. This waits for the back end to come to the present just made (`number`,
// rt_gpu_present_at's), then for that refresh.
// Not when the app, or the page, is late: as many refreshes as a frame takes have passed since the app's last
// present returned, when the present is made, or by the time the page has come to it and shows it at the next
// refresh. The present returns at once, and an app slower than the display does not wait for a refresh more after
// every frame.
// Nor for longer than a quarter of a second: a page whose refreshes stop says so (GPU_H_REFRESH_US 0).
// 0, and nothing waited: the back end sees no refreshes (Node, a page that is not shown), or those of a display that
// is not a whole number of times as fast as the app asks (60 Hz, 120 Hz, 240 Hz for 60 frames a second; 2 % allowed,
// 59.94 Hz is 60. Not 50 Hz, where some frames are never seen, nor 75 or 144 Hz, where no number of refreshes is a
// frame): the caller waits by the clock.
// (the refreshes a frame takes where that is a whole number, else 0: web/gpu/refresh.js's whole(), and the same in
// whole microseconds, as both sides must decide the same)
static u32 refreshes_a_frame(u32 period, u32 refresh) {
  if (!refresh) return 0;
  u64 n = (2 * (u64)period + refresh) / (2 * (u64)refresh), d = n * refresh > period ? n * refresh - period : period - n * refresh;
  return d * 50 <= period ? (u32)n : 0;
}
static u32 refresh_waited, refresh_late;
void rt_gpu_refresh_waits(u32 *waited, u32 *late) { *waited = refresh_waited; *late = refresh_late; }
int rt_gpu_refresh_wait(u32 period, u32 number) {
  if (!ring || !period) return 0;
  u32 n = refreshes_a_frame(period, __atomic_load_n(&ring[GPU_H_REFRESH_US], __ATOMIC_ACQUIRE));
  if (!n) return 0;
  static u32 before;   // the count of refreshes when the last present returned
  u32 now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE);
  if ((s32)(now - (before + n)) >= 0) { before = now; refresh_late++; return 1; }
  double until = host_now_us() + 250000, left;
  for (u32 at; (left = until - host_now_us()) > 0 && __atomic_load_n(&ring[GPU_H_REFRESH_US], __ATOMIC_ACQUIRE);) {
    if ((s32)((at = __atomic_load_n(&ring[GPU_H_PACED], __ATOMIC_ACQUIRE)) - number) >= 0) break;
    __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_PACED], (int)at, (long long)(left * 1000));
  }
  // (The page came to it late, its refreshes on time, and shows it at the next one: a page that needs longer than a
  // refresh for a frame and lets its thread go meanwhile. Waiting for that refresh as well left the app two frames
  // in three refreshes. Not where the frame is for a later refresh, the page having held the frames before it: the
  // app would stay a frame ahead of the page, and every frame a refresh longer on its way)
  u32 at = __atomic_load_n(&ring[GPU_H_PACED_AT], __ATOMIC_ACQUIRE);
  now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE);
  if ((s32)(at - now) <= 1 && (s32)(now - (before + n)) >= 0) { before = now; refresh_late++; return 1; }
  int waited = 0;
  for (; (left = until - host_now_us()) > 0 && __atomic_load_n(&ring[GPU_H_REFRESH_US], __ATOMIC_ACQUIRE);) {
    if ((s32)((now = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE)) - at) >= 0) break;
    waited = 1; __builtin_wasm_memory_atomic_wait32((int *)&ring[GPU_H_REFRESHES], (int)now, (long long)(left * 1000));
  }
  if (waited) refresh_waited++; else refresh_late++;
  before = __atomic_load_n(&ring[GPU_H_REFRESHES], __ATOMIC_ACQUIRE);
  return 1;
}
// the word that says how far guest memory is written: a back end that keeps none has written it all when the tail moves.
// (*at: the position. The tail is read first: a back end that starts in between has read nothing up to it)
static u32 *settled_word(u32 *at) {
  *at = __atomic_load_n(&ring[GPU_H_TAIL], __ATOMIC_ACQUIRE);
  if (!__atomic_load_n(&ring[GPU_H_SETTLES], __ATOMIC_ACQUIRE)) return &ring[GPU_H_TAIL];
  *at = __atomic_load_n(&ring[GPU_H_SETTLED], __ATOMIC_ACQUIRE); return &ring[GPU_H_SETTLED];
}
u32 rt_gpu_settled(void) { u32 at = 0; if (ring) settled_word(&at); return at; }
// (positions wrap: what is not settled is ahead of the word by at most twice the ring's size, any other is behind it)
static int past(u32 at, u32 settled) { return at - settled - 1u >= 2u * GPU_RING_BYTES; }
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
