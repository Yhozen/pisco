// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32's registered waits and timer queues for 32-bit desktop apps: a function called when an object is signalled, or
// when a time comes, on a thread that is not the app's. Microsoft's concurrency runtime, linked into programs of Visual C++
// 2012 and 2013, watches its threads' ends with them on Windows XP and Vista.
// Each has a thread of the runtime's, that waits as any thread of the app does (rt_wait: on a virtual clock too).
#include "../rt.h"
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg);   // process.c

enum { MAGIC = 0x57414954, ONCE = 8, TIMEOUT = 0x102, IO_PENDING = 997 };
#define FOREVER 0xFFFFFFFFu
// `stop` ends it, `change` gives a timer its new times, `ended` says its thread makes no more calls: events, and `object` a
// handle of its own to the object. Kept by its thread and by whoever may still name it (its handle, until it is
// unregistered; a caller that waits for its end): the last of them gives back the record and its handles
typedef struct { u32 left; Object *event; } Done;   // an event (held) to set when `left` watches have ended (their callers were told it is pending)
typedef struct Watch { u32 magic; int timer, once, running, stopping, refs; u32 fn, context, ms, period, changes, queue; u64 object, stop, change, ended; Done *done; struct Watch *next; } Watch;
static pthread_mutex_t watch_lock = PTHREAD_MUTEX_INITIALIZER;
static Watch *timers;   // those of the timer queues that are not deleted yet
static Watch *watch(u64 h, int timer) { Watch *w = (Watch *)GP(h); return h && !(h & 3) && h != FOREVER && w->magic == MAGIC && w->timer == timer ? w : 0; }
static u64 event_new(int manual) { Object *o = rt_object_new(OBJ_EVENT); o->manual = manual; return rt_handle_new(o); }
static void signal_object(Object *o) { pthread_mutex_lock(&rt_wait_lock); o->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
static void event_set(u64 h) { Object *o = rt_handle_get(h); if (o) signal_object(o); }
static void watch_drop(Watch *w) {
  pthread_mutex_lock(&watch_lock); int left = --w->refs; pthread_mutex_unlock(&watch_lock); if (left) return;
  if (w->object) rt_handle_close(w->object);
  rt_handle_close(w->stop); rt_handle_close(w->change); rt_handle_close(w->ended); free(w);
}

static void watch_main(Cpu *c, void *arg) {
  Watch *w = arg; int done = 0;
  while (!done) {
    u64 on[2] = {w->stop, w->timer ? w->change : w->object};
    pthread_mutex_lock(&watch_lock); u32 ms = w->ms, changes = w->changes; pthread_mutex_unlock(&watch_lock);
    u32 r = rt_wait(c, 2, on, 0, ms);
    pthread_mutex_lock(&watch_lock);
    if (r == 0 || w->stopping || (r != 1 && r != TIMEOUT)) { pthread_mutex_unlock(&watch_lock); break; }
    if (w->timer && r == 1) { pthread_mutex_unlock(&watch_lock); continue; }   // new times
    if (w->timer && changes == w->changes) w->ms = w->period ? w->period : FOREVER;   // (changed as it went off: the new times stand)
    w->running = 1; pthread_mutex_unlock(&watch_lock);
    rt_guest_call(c, w->fn, w->context, w->timer || r == TIMEOUT, 0, 0);   // (context, whether a time came rather than a signal)
    pthread_mutex_lock(&watch_lock); w->running = 0; done = w->stopping; pthread_mutex_unlock(&watch_lock);
    if (w->once && !done) { u64 stop = w->stop; rt_wait(c, 1, &stop, 0, FOREVER); done = 1; }   // it stays until it is unregistered
  }
  pthread_mutex_lock(&watch_lock); Done *d = w->done; int last = d && !--d->left; pthread_mutex_unlock(&watch_lock);
  if (last) { signal_object(d->event); rt_object_release(d->event); free(d); }
  event_set(w->ended); watch_drop(w);
}
// a watch and its thread; the handle is there before the function can be called with it
static u32 watch_new(Watch from, u32 out) {
  Watch *w = malloc(sizeof *w); *w = from; w->magic = MAGIC; w->refs = 2; w->stop = event_new(1); w->change = event_new(0); w->ended = event_new(1);
  M32(out) = (u32)(uptr)w;
  if (w->timer) { pthread_mutex_lock(&watch_lock); w->next = timers; timers = w; pthread_mutex_unlock(&watch_lock); }
  if (rt_spawn_native(watch_main, w)) return 1;
  if (w->timer) { pthread_mutex_lock(&watch_lock); for (Watch **p = &timers; *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; } pthread_mutex_unlock(&watch_lock); }
  w->magic = 0; M32(out) = 0; w->refs = 1; watch_drop(w); return 0;
}
// Ends `n` watches the caller has taken over, their `stopping` set (completion: 0 returns at once, INVALID_HANDLE_VALUE
// waits for the calls under way, an event is set when there are none): FALSE with ERROR_IO_PENDING when a call is under way
// and is not waited for. A function may so end its own watch, but for INVALID_HANDLE_VALUE, which on Windows too waits for ever
static void watches_end(Cpu *c, Watch **w, u32 n, u32 completion) {
  Object *event = completion && completion != FOREVER ? rt_handle_hold(completion) : 0; u32 running = 0;
  Done *d = event ? calloc(1, sizeof *d) : 0; if (d) d->event = event;
  pthread_mutex_lock(&watch_lock);
  for (u32 i = 0; i < n; i++) if (w[i]->running) { running++; if (d) { w[i]->done = d; d->left++; } }
  pthread_mutex_unlock(&watch_lock);
  if (d && !running) { free(d); signal_object(event); rt_object_release(event); }
  for (u32 i = 0; i < n; i++) event_set(w[i]->stop);
  for (u32 i = 0; i < n; i++) { if (completion == FOREVER) { u64 e = w[i]->ended; rt_wait(c, 1, &e, 0, FOREVER); } watch_drop(w[i]); }
  if (running && completion != FOREVER) { SET_LAST_ERROR(IO_PENDING); RET(0); return; }
  RET(1);
}
static void take(Watch *w) {   // (watch_lock held) nobody can name it any more
  w->stopping = 1; w->magic = 0;
  for (Watch **p = &timers; w->timer && *p; p = &(*p)->next) if (*p == w) { *p = w->next; break; }
}
static void watch_end(Cpu *c, u64 h, int timer, u32 completion) {
  pthread_mutex_lock(&watch_lock); Watch *w = watch(h, timer); if (w) take(w); pthread_mutex_unlock(&watch_lock);
  if (!w) { SET_LAST_ERROR(6); RET(0); return; }
  watches_end(c, &w, 1, completion);
}

// (&wait, object, function, context, ms, flags)
IMP(kernel32, RegisterWaitForSingleObject) {
  Object *o = rt_handle_get(ARG(1)); if (!o || !ARG(0) || !ARG(2)) { SET_LAST_ERROR(o ? 87 : 6); RET(0); return; }
  Watch w = {0}; w.fn = (u32)ARG(2); w.context = (u32)ARG(3); w.ms = (u32)ARG(4); w.once = ((u32)ARG(5) & ONCE) != 0; w.object = rt_handle_new(o);
  if (!watch_new(w, (u32)ARG(0))) { SET_LAST_ERROR(8); RET(0); return; }
  RET(1);
}
IMP(kernel32, UnregisterWait) { watch_end(c, ARG(0), 0, 0); }
IMP(kernel32, UnregisterWaitEx) { watch_end(c, ARG(0), 0, (u32)ARG(1)); }

// ---- timer queues: a queue is a name its timers have, and each timer is on its own ----
enum { QUEUE = 0x51554555 };
IMP(kernel32, CreateTimerQueue) { u32 *q = malloc(8); q[0] = QUEUE; RET((uptr)q); }
static void queue_end(Cpu *c, u64 h, u32 completion) {
  u32 *q = (u32 *)GP(h); if (!h || (h & 3) || h == FOREVER || q[0] != QUEUE) { SET_LAST_ERROR(6); RET(0); return; }
  pthread_mutex_lock(&watch_lock);
  u32 n = 0; for (Watch *w = timers; w; w = w->next) n += w->queue == (u32)h;
  Watch **all = malloc((n + 1) * sizeof *all); n = 0;
  for (Watch *w = timers, *next; w; w = next) { next = w->next; if (w->queue == (u32)h) { take(w); all[n++] = w; } }
  pthread_mutex_unlock(&watch_lock);
  q[0] = 0; free(q); watches_end(c, all, n, completion); free(all);
}
IMP(kernel32, DeleteTimerQueue) { queue_end(c, ARG(0), 0); }
IMP(kernel32, DeleteTimerQueueEx) { queue_end(c, ARG(0), (u32)ARG(1)); }   // (queue, completion)
// (&timer, queue or 0, function, parameter, due ms, period ms, flags)
IMP(kernel32, CreateTimerQueueTimer) {
  if (!ARG(0) || !ARG(2)) { SET_LAST_ERROR(87); RET(0); return; }
  Watch w = {0}; w.timer = 1; w.fn = (u32)ARG(2); w.context = (u32)ARG(3); w.queue = (u32)ARG(1); w.ms = (u32)ARG(4); w.period = (u32)ARG(5);
  if (!watch_new(w, (u32)ARG(0))) { SET_LAST_ERROR(8); RET(0); return; }
  RET(1);
}
IMP(kernel32, ChangeTimerQueueTimer) {   // (queue, timer, due ms, period ms)
  pthread_mutex_lock(&watch_lock);
  Watch *w = watch(ARG(1), 1); if (w) { w->ms = (u32)ARG(2); w->period = (u32)ARG(3); w->changes++; w->refs++; }
  pthread_mutex_unlock(&watch_lock); if (!w) { SET_LAST_ERROR(6); RET(0); return; }
  event_set(w->change); watch_drop(w); RET(1);
}
IMP(kernel32, DeleteTimerQueueTimer) { watch_end(c, ARG(1), 1, (u32)ARG(2)); }   // (queue, timer, completion)

// (highest node): one node, number 0
IMP(kernel32, GetNumaHighestNodeNumber) { if (!ARG(0)) { SET_LAST_ERROR(87); RET(0); return; } M32(ARG(0)) = 0; RET(1); }

// (object to signal, object to wait for, ms, alertable): an event is set, a mutex released, a semaphore raised by one
void imp_kernel32_ReleaseMutex(Cpu *c);
IMP(kernel32, SignalObjectAndWait) {
  u64 on = ARG(1); u32 ms = (u32)ARG(2); int ok = 0;
  pthread_mutex_lock(&rt_wait_lock); Object *o = rt_handle_get(ARG(0)); int type = o ? o->type : OBJ_NONE;
  if (type == OBJ_EVENT) { o->signaled = 1; rt_signal(); ok = 1; }
  if (type == OBJ_SEMAPHORE && o->count < o->max) { o->count++; rt_signal(); ok = 1; }
  pthread_mutex_unlock(&rt_wait_lock);
  if (type == OBJ_MUTEX) { imp_kernel32_ReleaseMutex(c); ok = (u32)R[RAX] != 0; }
  if (!ok) { SET_LAST_ERROR(type == OBJ_SEMAPHORE ? 298 : type == OBJ_MUTEX ? 288 : 6); RET(0xFFFFFFFFu); return; }
  RET(rt_wait(c, 1, &on, 0, ms));
}
// (module, exit code): no module is unloaded under a thread here
IMP(kernel32, FreeLibraryAndExitThread) { rt_thread_exit(c, (u32)ARG(1)); }
