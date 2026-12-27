// SPDX-License-Identifier: GPL-2.0-or-later
// winmm for older desktop games: the multimedia timers, and the mmio functions, which read RIFF files (.wav) by chunks.
// The rest of winmm is rt/windows/winmm.c's.
#include "../rt.h"
#include "../vfs.h"

// ---- multimedia timers: timeSetEvent(delay in ms, resolution, callback or event, user, flags) ----
// Each runs on a thread of its own, as Windows' do (one for all of them there): the callback is called
// fn(id, 0, user, 0, 0) at each period of the clock. A callback that takes longer than a period is called again at
// once, and periods missed by more than a second are left out.
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg);   // process.c
enum { PERIODIC = 1, EVENT_SET = 0x10, EVENT_PULSE = 0x20, KILL_SYNCHRONOUS = 0x100, TIMERS = 16 };
typedef struct { u32 id, delay, fn, user, flags; int on; } MmTimer;
static MmTimer mm_timers[TIMERS]; static u32 mm_next = 1; static pthread_mutex_t mm_lock = PTHREAD_MUTEX_INITIALIZER;
static int timer_on(const MmTimer *t, u32 id) { pthread_mutex_lock(&mm_lock); int on = t->on && t->id == id; pthread_mutex_unlock(&mm_lock); return on; }
static void timer_thread(Cpu *c, void *arg) {
  MmTimer *t = arg; MmTimer k; pthread_mutex_lock(&mm_lock); k = *t; pthread_mutex_unlock(&mm_lock);
  u64 due = rt_uptime_us() + 1000ull * k.delay;
  for (;;) {
    while (timer_on(t, k.id)) {
      u64 now = rt_uptime_us(); if (now >= due) break;
      u64 us = due - now; if (us > 10000) us = 10000;   // (looks whether it was killed)
      if (rt_clock_virtual()) rt_clock_sleep(us); else { struct timespec ts = {0, (long)us * 1000}; nanosleep(&ts, 0); }
    }
    if (!timer_on(t, k.id)) return;
    if (k.flags & (EVENT_SET | EVENT_PULSE)) {
      Object *o = rt_handle_get(k.fn);
      if (o) { pthread_mutex_lock(&rt_wait_lock); o->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
    } else {
      u32 sp = (u32)R[RSP]; R[RSP] = (sp - 20) & ~3u;
      u32 a[5] = {k.id, 0, k.user, 0, 0}; for (u32 i = 0; i < 5; i++) M32(R[RSP] + 4 * i) = a[i];
      PUSH32(0); int turn = rt_turn_enter(); rt_call(c, k.fn); rt_turn_leave(turn); R[RSP] = sp;
    }
    if (!(k.flags & PERIODIC)) { pthread_mutex_lock(&mm_lock); if (t->id == k.id) t->on = 0; pthread_mutex_unlock(&mm_lock); return; }
    due += 1000ull * k.delay; u64 now = rt_uptime_us(); if (now > due + 1000000) due = now;
  }
}
IMP(winmm, timeSetEvent) {
  u32 delay = (u32)ARG(0); if (!delay) delay = 1;
  if (!ARG(2) || delay > 1000000) { RET(0); return; }
  if ((u32)ARG(4) & EVENT_PULSE) { static int told; if (!told++) rt_log("winmm: timeSetEvent that pulses its event sets it"); }
  pthread_mutex_lock(&mm_lock); MmTimer *t = 0;
  for (u32 i = 0; i < TIMERS && !t; i++) if (!mm_timers[i].on) t = &mm_timers[i];
  u32 id = 0; if (t) { id = mm_next++; *t = (MmTimer){id, delay, (u32)ARG(2), (u32)ARG(3), (u32)ARG(4), 1}; }
  pthread_mutex_unlock(&mm_lock);
  if (t && !rt_spawn_native(timer_thread, t)) { t->on = 0; id = 0; }
  if (rt_trace) rt_log("timeSetEvent(%u ms, callback 0x%x, flags 0x%x) = %u", delay, (u32)ARG(2), (u32)ARG(4), id);
  RET(id);
}
IMP(winmm, timeKillEvent) {
  u32 id = (u32)ARG(0), found = 0; pthread_mutex_lock(&mm_lock);
  for (u32 i = 0; i < TIMERS; i++) if (mm_timers[i].on && mm_timers[i].id == id) { mm_timers[i].on = 0; found = 1; }
  pthread_mutex_unlock(&mm_lock); RET(found ? 0 : 97);   // TIMERR_NOCANDO
}

// ---- mmio: a file, or a block of the app's memory, read by chunks ----
typedef struct { VFile *f; u8 *bytes; u32 size, pos; } Mmio;
enum { MMIOS = 64, NOT_FOUND = 265, SEEK_FAILED = 261, READ_FAILED = 260 };
static Mmio *mmios[MMIOS];
static Mmio *mmio_of(u64 h) { return h && h < MMIOS ? mmios[h] : 0; }
static u32 mmio_read(Mmio *m, void *to, u32 n) {
  if (m->f) { s64 got = vfs_read_at(m->f, m->pos, to, n); if (got < 0) got = 0; m->pos += (u32)got; return (u32)got; }
  u32 left = m->pos < m->size ? m->size - m->pos : 0; if (n > left) n = left;
  memcpy(to, m->bytes + m->pos, n); m->pos += n; return n;
}
// mmioOpenA(name, MMIOINFO *: 72 bytes, flags). A custom reader (pIOProc) and writing a file are not implemented;
// a sound in memory may be opened for both (Thief Gold does), and there is no mmioWrite
IMP(winmm, mmioOpenA) {
  const char *name = ARG(0) ? GSTR(ARG(0)) : 0; u64 info = ARG(1); u32 flags = (u32)ARG(2), h = 1;
  while (h < MMIOS && mmios[h]) h++;
  int memory = !name && info && M32(info + 4) == 0x204D454D;   // 'MEM '
  if ((flags & (memory ? 0x1001 : 0x1003)) || h == MMIOS || (info && M32(info + 8))) { rt_log("winmm: mmioOpen \"%s\" with flags 0x%x is not implemented", name ? name : "", flags); if (info) M32(info + 12) = 11; RET(0); return; }   // MMIO_WRITE, READWRITE, CREATE
  Mmio *m = calloc(1, sizeof *m); u32 e = 0;
  if (name) { m->f = vfs_open(name, 0x80000000u, 3, &e); if (m->f && vfs_is_dir(m->f)) { vfs_close(m->f); m->f = 0; } if (m->f) m->size = (u32)vfs_size(m->f); }
  else if (memory) { m->bytes = (u8 *)GP(M32(info + 24)); m->size = M32(info + 20); }
  if (!m->f && !m->bytes) { free(m); if (info) M32(info + 12) = 257; RET(0); return; }   // MMIOERR_FILENOTFOUND
  if (info) M32(info + 12) = 0;
  mmios[h] = m; RET(h);
}
IMP(winmm, mmioClose) { Mmio *m = mmio_of(ARG(0)); if (!m) { RET(5); return; } if (m->f) vfs_close(m->f); mmios[ARG(0)] = 0; free(m); RET(0); }   // MMSYSERR_INVALHANDLE
IMP(winmm, mmioRead) { Mmio *m = mmio_of(ARG(0)); if (!m) { RET(0xFFFFFFFFu); return; } RET(mmio_read(m, (void *)GP(ARG(1)), (u32)ARG(2))); }
IMP(winmm, mmioSeek) { // (handle, offset, from: 0 the start, 1 here, 2 the end): where it is then, or -1
  Mmio *m = mmio_of(ARG(0)); if (!m) { RET(0xFFFFFFFFu); return; }
  s64 at = (s32)ARG(1); if (ARG(2) == 1) at += m->pos; else if (ARG(2) == 2) at += m->size;
  if (at < 0) { RET(0xFFFFFFFFu); return; }
  m->pos = (u32)at; RET(m->pos);
}
IMP(winmm, mmioGetInfo) {
  Mmio *m = mmio_of(ARG(0)); u64 p = ARG(1); if (!m || !p) { RET(5); return; }
  memset((void *)GP(p), 0, 72); M32(p + 4) = m->f ? 0x20534F44 : 0x204D454D;   // 'DOS ', 'MEM '
  if (m->bytes) { u32 b = (u32)(uptr)m->bytes; M32(p + 20) = m->size; M32(p + 24) = b; M32(p + 28) = b + m->pos; M32(p + 32) = M32(p + 36) = b + m->size; }
  M32(p + 44) = m->pos; M32(p + 68) = (u32)ARG(0); RET(0);
}
// mmioDescend(handle, MMCKINFO *: id, size, form, where its data starts, flags; the chunk it is in or 0; flags): the next
// chunk, or the next one with the id (0x10), the RIFF (0x20) or LIST (0x40) form asked for. It ends at the first
// byte of the chunk's data, after the form of a RIFF or LIST
IMP(winmm, mmioDescend) {
  Mmio *m = mmio_of(ARG(0)); u64 ck = ARG(1), parent = ARG(2); u32 flags = (u32)ARG(3); if (!m || !ck) { RET(5); return; }
  const u32 riff = 0x46464952, list = 0x5453494C; u32 want = (flags & 0x20) ? riff : (flags & 0x40) ? list : M32(ck), form = M32(ck + 8), find = flags & 0x70;
  u32 end = parent ? M32(parent + 12) + M32(parent + 4) : 0xFFFFFFFFu, start = m->pos;
  for (;;) {
    u32 at = m->pos, h[3]; if (at >= end || mmio_read(m, h, 8) != 8) { m->pos = start; RET(NOT_FOUND); return; }
    int nested = h[0] == riff || h[0] == list; h[2] = 0; if (nested && mmio_read(m, &h[2], 4) != 4) { m->pos = start; RET(NOT_FOUND); return; }
    if (!find || (h[0] == want && (!(flags & 0x60) || h[2] == form))) { M32(ck) = h[0]; M32(ck + 4) = h[1]; M32(ck + 8) = h[2]; M32(ck + 12) = at + 8; M32(ck + 16) = 0; RET(0); return; }
    u64 next = (u64)at + 8 + h[1] + (h[1] & 1); if (next > 0xFFFFFFFFu) { m->pos = start; RET(NOT_FOUND); return; }
    m->pos = (u32)next;
  }
}
IMP(winmm, mmioAscend) { Mmio *m = mmio_of(ARG(0)); u64 ck = ARG(1); if (!m || !ck) { RET(5); return; } m->pos = M32(ck + 12) + M32(ck + 4) + (M32(ck + 4) & 1); RET(0); }
