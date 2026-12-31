// SPDX-License-Identifier: GPL-2.0-or-later
// winmm for Windows desktop apps: the multimedia timer's clock, which is the app's clock (rt.h), and one wave
// output device, the runtime's sound output (mixer.c). The machine has no joystick, no MIDI devices, no mixer, no CD
// audio and no recording device: each says so as Windows does for a device that is not there.
#include "../rt.h"
#include "../mixer.h"

IMP(winmm, timeGetTime) { if (rt_clock_virtual()) rt_clock_polled(); RET((u32)(rt_uptime_us() / 1000)); }   // milliseconds since the system started (an app that waits by reading it moves a virtual clock on)
IMP(winmm, timeBeginPeriod) { RET(0); }   // TIMERR_NOERROR: the clock is as fine as it gets
IMP(winmm, timeEndPeriod) { RET(0); }
// (TIMECAPS *, its size): the periods timeBeginPeriod takes, 1 ms to 1,000,000 ms as Windows 10 says; TIMERR_NOCANDO
// (97) for no structure or one too small
IMP(winmm, timeGetDevCaps) { if (!ARG(0) || (u32)ARG(1) < 8) { RET(97); return; } M32(ARG(0)) = 1; M32(ARG(0) + 4) = 1000000; RET(0); }
enum { MMSYSERR_NOERROR = 0, MMSYSERR_BADDEVICEID = 2, MMSYSERR_INVALHANDLE = 5, MMSYSERR_NODRIVER = 6, JOYERR_UNPLUGGED = 167 };
IMP(winmm, joyGetNumDevs) { RET(0); }
IMP(winmm, joyGetDevCapsA) { RET(MMSYSERR_NODRIVER); }
IMP(winmm, joyGetPosEx) { RET(JOYERR_UNPLUGGED); }
IMP(winmm, midiInGetNumDevs) { RET(0); }
IMP(winmm, midiInGetDevCapsA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiInOpen) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiInStart) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiInClose) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutOpen) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutClose) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutReset) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutShortMsg) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutLongMsg) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutPrepareHeader) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutUnprepareHeader) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, midiOutSetVolume) { RET(MMSYSERR_BADDEVICEID); }
// (a MIDI stream: events with their times, played by the device)
IMP(winmm, midiStreamOpen) { if (ARG(0)) MP(ARG(0)) = 0; RET(MMSYSERR_BADDEVICEID); }   // (&stream, &device, 1, callback, its value, flags)
IMP(winmm, midiStreamClose) { RET(MMSYSERR_INVALHANDLE); }   // no stream was ever given out
IMP(winmm, midiStreamOut) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, midiStreamPause) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, midiStreamPosition) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, midiStreamProperty) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, midiStreamRestart) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, midiStreamStop) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, auxGetNumDevs) { RET(0); }
IMP(winmm, auxGetDevCapsA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, auxGetVolume) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, auxSetVolume) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetNumDevs) { RET(0); }
IMP(winmm, mixerOpen) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerClose) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetLineInfoA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetLineControlsA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetControlDetailsA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetDevCapsW) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetLineInfoW) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetLineControlsW) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerGetControlDetailsW) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mixerSetControlDetails) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, mciSendCommandA) { RET(275); }   // MCIERR_DEVICE_NOT_INSTALLED
IMP(winmm, waveInGetNumDevs) { RET(0); }
IMP(winmm, waveInGetDevCapsA) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, waveInGetDevCapsW) { RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, waveInOpen) { if (ARG(0)) MP(ARG(0)) = 0; RET(MMSYSERR_BADDEVICEID); }
IMP(winmm, waveInClose) { RET(MMSYSERR_INVALHANDLE); }   // no handle was ever given out
IMP(winmm, waveInMessage) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInStart) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInStop) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInReset) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInAddBuffer) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInPrepareHeader) { RET(MMSYSERR_INVALHANDLE); }
IMP(winmm, waveInUnprepareHeader) { RET(MMSYSERR_INVALHANDLE); }

// ---- wave output ----
// One device (0, which WAVE_MAPPER names too), as many streams open on it as the app wants. A stream plays the
// headers waveOutWrite queued, in order, as the mixer takes frames: PCM of 8, 16, 24 or 32 bits or 32-bit float
// (WAVEFORMATEX or WAVEFORMATEXTENSIBLE), 1 to 8 channels, any rate from 1 kHz to 384 kHz, resampled linearly to the
// mixer's 48 kHz across the headers' boundaries. A header is done (WHDR_DONE, and WOM_DONE to the stream's callback)
// when its last frame has been taken. Callbacks as Windows makes them: CALLBACK_EVENT sets the event (on open, on each
// header done, on close); CALLBACK_WINDOW and CALLBACK_THREAD post MM_WOM_OPEN, MM_WOM_DONE and MM_WOM_CLOSE (to the
// window, or to the queue with no window); CALLBACK_FUNCTION calls the function with WOM_OPEN and WOM_CLOSE from
// waveOutOpen and waveOutClose, and with WOM_DONE from a thread of the device's, as winmm's driver thread does.
// A loop (from a header with WHDR_BEGINLOOP to one with WHDR_ENDLOOP, the same one or later) plays the first one's
// dwLoops times (FMOD Ex plays one header looped for ever and reads where it is with waveOutGetPosition); its headers
// are done when it ends; waveOutBreakLoop ends it after the round it is in. Under a virtual clock a stream plays as
// the clock moves (mixer.h).
enum { MMSYSERR_NOMEM = 7, MMSYSERR_NOTSUPPORTED = 8, MMSYSERR_INVALFLAG = 10, MMSYSERR_INVALPARAM = 11,
       WAVERR_BADFORMAT = 32, WAVERR_STILLPLAYING = 33, WAVERR_UNPREPARED = 34 };
enum { WHDR_DONE = 1, WHDR_PREPARED = 2, WHDR_BEGINLOOP = 4, WHDR_ENDLOOP = 8, WHDR_INQUEUE = 0x10 };
enum { WOM_OPEN = 0x3BB, WOM_CLOSE = 0x3BC, WOM_DONE = 0x3BD };
enum { CALLBACK_TYPEMASK = 0x70000, CALLBACK_WINDOW = 0x10000, CALLBACK_THREAD = 0x20000, CALLBACK_FUNCTION = 0x30000, CALLBACK_EVENT = 0x50000, WAVE_FORMAT_QUERY = 1 };
enum { TIME_MS = 1, TIME_SAMPLES = 2, TIME_BYTES = 4 };
// WAVEHDR: lpData, dwBufferLength, dwBytesRecorded, dwUser, dwFlags, dwLoops, lpNext, reserved
#define H_DATA 0
#define H_LENGTH PTR_SIZE
#define H_FLAGS (2 * PTR_SIZE + 8)
#define H_LOOPS (2 * PTR_SIZE + 12)
#define WAVEHDR_SIZE (4 * PTR_SIZE + 16)
#define QUEUE_MAX 256
#define WMAGIC 0x574F5554u
void rt_window_post(u64 hwnd, u32 msg, u64 wp, u64 lp);   // user32: a message to a window, and one to a thread
void rt_thread_post(u32 thread, u32 msg, u64 wp, u64 lp);
u64 rt_spawn_native(void (*fn)(Cpu *, void *), void *arg);   // process.c

typedef struct Wave {
  u32 magic;
  u32 channels, bits, rate, block; int is_float;
  u32 kind; u64 callback, instance;           // CALLBACK_* and what it names (a function, an event, a window, a thread)
  u64 queue[QUEUE_MAX]; u32 queued, cur, at;  // headers written and not done, in order; the one playing; bytes of it taken
  int in_loop; u32 loop_from, loops;          // a loop playing: its first header (in the queue), the rounds left
  float prev[8], next[8]; int have; double t; // the resampler: the frames either side of where it is, and where
  u64 taken;                                  // frames taken since the stream opened or was reset
  int paused; float left, right;              // waveOutPause; waveOutSetVolume
  u64 done[QUEUE_MAX]; u32 done_count;        // CALLBACK_FUNCTION: the headers its thread still has to report
  Object *wake, *gone; u64 wake_h, gone_h; int closing;
  struct Wave *next_stream;
} Wave;
static Wave *waves;   // the open streams, the mixer's to walk (mixer_lock)

static void set_event(Object *o) { if (!o) return; pthread_mutex_lock(&rt_wait_lock); o->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
// a guest function of five arguments (a wave callback: handle, message, instance, parameter 1, parameter 2)
static void call5(Cpu *c, u64 fn, u64 a0, u64 a1, u64 a2, u64 a3, u64 a4) {
  u64 sp = R[RSP];
#if GUEST_BITS == 32
  R[RSP] = (sp - 4) & ~3ull; M32(R[RSP]) = (u32)a4;   // the fifth above the four rt_guest_call puts
#else
  R[RSP] = (sp - 16) & ~15ull; M64(R[RSP]) = a4;      // above the four registers' shadow space
#endif
  rt_guest_call(c, fn, a0, a1, a2, a3);
  R[RSP] = sp;
}
// WOM_OPEN, WOM_CLOSE (on the caller's thread) and WOM_DONE (from the mixer, mixer_lock held) to the stream's callback
static void notify(Cpu *c, Wave *w, u32 msg, u64 header) {
  switch (w->kind) {
    case CALLBACK_EVENT: set_event(rt_handle_get(w->callback)); break;
    case CALLBACK_WINDOW: rt_window_post(w->callback, msg, (uptr)w, header); break;
    case CALLBACK_THREAD: rt_thread_post((u32)w->callback, msg, (uptr)w, header); break;
    case CALLBACK_FUNCTION:
      if (msg != WOM_DONE) { call5(c, w->callback, (uptr)w, msg, w->instance, header, 0); break; }
      if (w->done_count < QUEUE_MAX) w->done[w->done_count++] = header;
      set_event(w->wake);
      break;
  }
}
// the stream's thread for CALLBACK_FUNCTION: WOM_DONE for each header done, in order, until the stream closes
static void callback_thread(Cpu *c, void *arg) {
  Wave *w = arg;
  for (;;) {
    rt_wait(c, 1, &w->wake_h, 0, 0xFFFFFFFF);
    for (;;) {
      pthread_mutex_lock(&mixer_lock);
      if (!w->done_count) { int end = w->closing; pthread_mutex_unlock(&mixer_lock); if (end) { set_event(w->gone); return; } break; }
      u64 h = w->done[0]; memmove(w->done, w->done + 1, --w->done_count * sizeof w->done[0]);
      pthread_mutex_unlock(&mixer_lock);
      call5(c, w->callback, (uptr)w, WOM_DONE, w->instance, h, 0);
    }
  }
}
static Wave *wave_of(u64 h) { for (Wave *w = waves; w; w = w->next_stream) if ((uptr)w == h && w->magic == WMAGIC) return w; return 0; }

// ---- the mixer's side ----
static float wave_sample(const Wave *w, u64 p, u32 ch) {
  p += ch * (w->bits / 8);
  if (w->is_float) return MF32(p);
  switch (w->bits) {
    case 8: return ((float)M8(p) - 128.0f) / 128.0f;
    case 16: return (float)(s16)M16(p) / 32768.0f;
    case 24: return (float)(s32)((u32)M8(p) << 8 | (u32)M8(p + 1) << 16 | (u32)M8(p + 2) << 24) / 2147483648.0f;
    default: return (float)(s32)M32(p) / 2147483648.0f;
  }
}
// the first header in the queue is done: off the queue, its flags say so, its callback is told
static void header_done(Wave *w) {
  u64 h = w->queue[0];
  M32(h + H_FLAGS) = (M32(h + H_FLAGS) & ~(u32)WHDR_INQUEUE) | WHDR_DONE;
  memmove(w->queue, w->queue + 1, --w->queued * sizeof w->queue[0]); w->at = 0;
  notify(0, w, WOM_DONE, h);
}
// the header playing has been played through: the next one, back to the start of the loop it ends, or done (with
// the loop's others, when it ends one)
static void header_end(Wave *w) {
  u32 flags = M32(w->queue[w->cur] + H_FLAGS); w->at = 0;
  if (w->in_loop && !(flags & WHDR_ENDLOOP)) { w->cur++; return; }
  if (w->in_loop && w->loops > 1) { w->loops--; w->cur = w->loop_from; return; }
  w->in_loop = 0;
  for (u32 k = w->cur + 1; k; k--) header_done(w);
  w->cur = 0;
}
// the next frame of the queue into f; 0 when the queue is empty
static int take_frame(Wave *w, float *f) {
  while (w->cur < w->queued) {
    u64 h = w->queue[w->cur]; u32 len = M32(h + H_LENGTH);
    if (!w->at && !w->in_loop && (M32(h + H_FLAGS) & WHDR_BEGINLOOP)) { w->in_loop = 1; w->loop_from = w->cur; w->loops = M32(h + H_LOOPS); }
    if (w->at + w->block > len) { header_end(w); continue; }
    u64 p = MP(h + H_DATA) + w->at;
    for (u32 ch = 0; ch < w->channels && ch < 8; ch++) f[ch] = wave_sample(w, p, ch);
    w->at += w->block; w->taken++;
    if (w->at + w->block > len) header_end(w);
    return 1;
  }
  return 0;
}
static void wave_mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  for (Wave *w = waves; w; w = w->next_stream) {
    if (w->paused) continue;
    // a channel's weight on the left and on the right (wasapi.c's): front left, right, centre, then the others
    // alternately left and right, the low-frequency channel left out
    float g[8][2];
    for (u32 ch = 0; ch < w->channels && ch < 8; ch++) {
      if (w->channels == 1) { g[ch][0] = w->left; g[ch][1] = w->right; continue; }
      float side = ch < 2 ? 1.0f : 0.7071f; int l = ch == 0 || ch == 2 || (ch >= 4 && !(ch & 1)), r = ch == 1 || ch == 2 || (ch >= 4 && (ch & 1));
      if (ch == 3) l = r = 0;
      g[ch][0] = l ? side * w->left : 0; g[ch][1] = r ? side * w->right : 0;
    }
    double step = (double)w->rate / MIXER_RATE;
    for (u32 n = 0; n < frames; n++) {
      while (w->have < 2 || w->t >= 1.0) {
        float f[8];
        if (!take_frame(w, f)) break;   // nothing written: silence until something is
        if (w->have < 2) { memcpy(w->have ? w->next : w->prev, f, sizeof f); w->have++; continue; }
        memcpy(w->prev, w->next, sizeof f); memcpy(w->next, f, sizeof f); w->t -= 1.0;
      }
      if (w->have < 2 || w->t >= 1.0) break;
      float t = (float)w->t;
      for (u32 ch = 0; ch < w->channels && ch < 8; ch++) {
        float x = w->prev[ch] + (w->next[ch] - w->prev[ch]) * t;
        out[2 * n] += x * g[ch][0]; out[2 * n + 1] += x * g[ch][1];
      }
      w->t += step;
    }
  }
}

// ---- the functions ----
static void wave_start(void) { static int added; if (!added) { added = 1; mixer_add_source(wave_mix, 0); } mixer_start(); }
// a WAVEFORMATEX the device plays: PCM or float, directly or as WAVEFORMATEXTENSIBLE's subformat
static int wave_format(u64 f, Wave *w) {
  if (!f) return 0;
  u32 tag = M16(f), ch = M16(f + 2), rate = M32(f + 4), block = M16(f + 12), bits = M16(f + 14);
  if (tag == 0xFFFE) {   // WAVE_FORMAT_EXTENSIBLE: the subformat's first word is the tag (KSDATAFORMAT_SUBTYPE_PCM, ..._IEEE_FLOAT)
    if (M16(f + 16) < 22) return 0;
    tag = M32(f + 24);
    static const u8 rest[12] = {0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    if (memcmp((const void *)GP(f + 28), rest, 12)) return 0;
  }
  int is_float = tag == 3;
  if (tag != 1 && !is_float) return 0;
  if (is_float ? bits != 32 : (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return 0;
  if (ch < 1 || ch > 8 || rate < 1000 || rate > 384000 || block != ch * bits / 8) return 0;
  if (w) { w->channels = ch; w->bits = bits; w->rate = rate; w->block = block; w->is_float = is_float; }
  return 1;
}
// (&handle, device, format, callback, instance, flags)
IMP(winmm, waveOutOpen) {
  u32 device = (u32)ARG(1), flags = (u32)ARG(5);
  if (device != 0 && device != 0xFFFFFFFFu) { RET(MMSYSERR_BADDEVICEID); return; }
  Wave w = {0};
  if (!wave_format(ARG(2), &w)) {
    if (rt_trace && ARG(2)) rt_log("waveOutOpen: a format the device does not play (tag 0x%x, %u channels, %u Hz, %u bits)", M16(ARG(2)), M16(ARG(2) + 2), M32(ARG(2) + 4), M16(ARG(2) + 14));
    RET(ARG(2) ? WAVERR_BADFORMAT : MMSYSERR_INVALPARAM); return;
  }
  if (flags & WAVE_FORMAT_QUERY) { RET(MMSYSERR_NOERROR); return; }
  if (!ARG(0)) { RET(MMSYSERR_INVALPARAM); return; }
  u32 kind = flags & CALLBACK_TYPEMASK;
  if (kind && kind != CALLBACK_EVENT && kind != CALLBACK_WINDOW && kind != CALLBACK_THREAD && kind != CALLBACK_FUNCTION) { RET(MMSYSERR_INVALFLAG); return; }
  if (kind == CALLBACK_EVENT && !rt_handle_get(ARG(3))) { RET(MMSYSERR_INVALPARAM); return; }
  Wave *s = calloc(1, sizeof *s); *s = w;
  s->magic = WMAGIC; s->kind = kind; s->callback = ARG(3); s->instance = ARG(4); s->left = s->right = 1.0f;
  if (kind == CALLBACK_FUNCTION) {
    s->wake = rt_object_new(OBJ_EVENT); s->wake_h = rt_handle_new(s->wake);
    s->gone = rt_object_new(OBJ_EVENT); s->gone->manual = 1; s->gone_h = rt_handle_new(s->gone);
    rt_spawn_native(callback_thread, s);
  }
  if (rt_trace) rt_log("waveOutOpen: %u Hz, %u bits%s, %u channels, callback kind 0x%x", s->rate, s->bits, s->is_float ? " float" : "", s->channels, kind);
  wave_start();
  mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock); s->next_stream = waves; waves = s; pthread_mutex_unlock(&mixer_lock);
  MP(ARG(0)) = (uptr)s;
  notify(c, s, WOM_OPEN, 0);
  RET(MMSYSERR_NOERROR);
}
#define WAVE(h) Wave *w = wave_of(h); if (!w) { RET(MMSYSERR_INVALHANDLE); return; }
IMP(winmm, waveOutClose) {
  WAVE(ARG(0));
  mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock);
  if (w->queued) { pthread_mutex_unlock(&mixer_lock); RET(WAVERR_STILLPLAYING); return; }
  for (Wave **p = &waves; *p; p = &(*p)->next_stream) if (*p == w) { *p = w->next_stream; break; }
  w->closing = 1;
  pthread_mutex_unlock(&mixer_lock);
  if (w->kind == CALLBACK_FUNCTION) {   // what its thread has still to report, then the thread ends
    set_event(w->wake); rt_wait(c, 1, &w->gone_h, 0, 0xFFFFFFFF);
    rt_handle_close(w->wake_h); rt_handle_close(w->gone_h);
  }
  notify(c, w, WOM_CLOSE, 0);
  w->magic = 0; free(w);
  RET(MMSYSERR_NOERROR);
}
// (handle, header, its size)
IMP(winmm, waveOutPrepareHeader) {
  WAVE(ARG(0)); u64 h = ARG(1);
  if (!h || (u32)ARG(2) < WAVEHDR_SIZE) { RET(MMSYSERR_INVALPARAM); return; }
  if (M32(h + H_FLAGS) & WHDR_INQUEUE) { RET(WAVERR_STILLPLAYING); return; }
  M32(h + H_FLAGS) |= WHDR_PREPARED; RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutUnprepareHeader) {
  WAVE(ARG(0)); u64 h = ARG(1);
  if (!h || (u32)ARG(2) < WAVEHDR_SIZE) { RET(MMSYSERR_INVALPARAM); return; }
  if (M32(h + H_FLAGS) & WHDR_INQUEUE) { RET(WAVERR_STILLPLAYING); return; }
  M32(h + H_FLAGS) &= ~(u32)WHDR_PREPARED; RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutWrite) {
  WAVE(ARG(0)); u64 h = ARG(1);
  if (!h || (u32)ARG(2) < WAVEHDR_SIZE) { RET(MMSYSERR_INVALPARAM); return; }
  u32 flags = M32(h + H_FLAGS);
  if (!(flags & WHDR_PREPARED)) { RET(WAVERR_UNPREPARED); return; }
  if (flags & WHDR_INQUEUE) { RET(WAVERR_STILLPLAYING); return; }
  mixer_clock_moved();   // what was due before is played first: the header plays from now on
  pthread_mutex_lock(&mixer_lock);
  if (w->queued == QUEUE_MAX) { pthread_mutex_unlock(&mixer_lock); RET(MMSYSERR_NOMEM); return; }
  M32(h + H_FLAGS) = (flags & ~(u32)WHDR_DONE) | WHDR_INQUEUE;
  w->queue[w->queued++] = h;
  if (rt_trace && (flags & WHDR_BEGINLOOP)) rt_log("waveOutWrite: a loop from a header of %u bytes, %u rounds", M32(h + H_LENGTH), M32(h + H_LOOPS));
  pthread_mutex_unlock(&mixer_lock);
  RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutPause) { WAVE(ARG(0)); mixer_clock_moved(); pthread_mutex_lock(&mixer_lock); w->paused = 1; pthread_mutex_unlock(&mixer_lock); RET(MMSYSERR_NOERROR); }
IMP(winmm, waveOutRestart) { WAVE(ARG(0)); mixer_clock_moved(); pthread_mutex_lock(&mixer_lock); w->paused = 0; pthread_mutex_unlock(&mixer_lock); RET(MMSYSERR_NOERROR); }
// every header queued is done, the position goes back to 0; a paused stream stays paused
IMP(winmm, waveOutReset) {
  WAVE(ARG(0));
  mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock);
  while (w->queued) header_done(w);
  w->cur = 0; w->in_loop = 0; w->taken = 0; w->have = 0; w->t = 0;
  pthread_mutex_unlock(&mixer_lock);
  RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutBreakLoop) { WAVE(ARG(0)); pthread_mutex_lock(&mixer_lock); if (w->in_loop) w->loops = 1; pthread_mutex_unlock(&mixer_lock); RET(MMSYSERR_NOERROR); }
// (handle, MMTIME *, its size): what has been played, in the unit asked for (bytes when it is not one of these)
IMP(winmm, waveOutGetPosition) {
  WAVE(ARG(0)); u64 t = ARG(1);
  if (!t || (u32)ARG(2) < 12) { RET(MMSYSERR_INVALPARAM); return; }
  mixer_clock_moved();
  // the frames taken, less the one the resampler holds ahead while more are queued (the last one of all counts as played)
  pthread_mutex_lock(&mixer_lock); u64 frames = w->taken - (w->have == 2 && w->cur < w->queued); pthread_mutex_unlock(&mixer_lock);
  u32 type = M32(t);
  if (type == TIME_SAMPLES) M32(t + 4) = (u32)frames;
  else if (type == TIME_MS) M32(t + 4) = (u32)(frames * 1000 / w->rate);
  else { M32(t) = TIME_BYTES; M32(t + 4) = (u32)(frames * w->block); }
  RET(MMSYSERR_NOERROR);
}
// the volume: the left channel's in the low word, the right's in the high word, 0xFFFF the loudest
IMP(winmm, waveOutSetVolume) {
  u32 v = (u32)ARG(1); Wave *w = wave_of(ARG(0));
  if (!w) { RET(ARG(0) == 0 ? MMSYSERR_NOERROR : MMSYSERR_INVALHANDLE); return; }   // the device's own: accepted
  pthread_mutex_lock(&mixer_lock); w->left = (float)(v & 0xFFFF) / 65535.0f; w->right = (float)(v >> 16) / 65535.0f; pthread_mutex_unlock(&mixer_lock);
  RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutGetVolume) {
  if (!ARG(1)) { RET(MMSYSERR_INVALPARAM); return; }
  Wave *w = wave_of(ARG(0));
  M32(ARG(1)) = w ? (u32)(w->left * 65535.0f + 0.5f) | (u32)(w->right * 65535.0f + 0.5f) << 16 : 0xFFFFFFFFu;
  RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutGetNumDevs) { RET(1); }
IMP(winmm, waveOutGetID) { WAVE(ARG(0)); if (!ARG(1)) { RET(MMSYSERR_INVALPARAM); return; } M32(ARG(1)) = 0; RET(MMSYSERR_NOERROR); }
IMP(winmm, waveOutGetPitch) { WAVE(ARG(0)); RET(MMSYSERR_NOTSUPPORTED); }
IMP(winmm, waveOutGetPlaybackRate) { WAVE(ARG(0)); RET(MMSYSERR_NOTSUPPORTED); }
IMP(winmm, waveOutSetPitch) { WAVE(ARG(0)); RET(MMSYSERR_NOTSUPPORTED); }
IMP(winmm, waveOutSetPlaybackRate) { WAVE(ARG(0)); RET(MMSYSERR_NOTSUPPORTED); }
// WAVEOUTCAPS: manufacturer, product, driver version, name (32 characters), formats, channels, reserved, what it supports
static void wave_caps(Cpu *c, int wide) {
  u32 device = (u32)ARG(0), size = (u32)ARG(2); u64 p = ARG(1);
  if (device != 0 && device != 0xFFFFFFFFu && !wave_of(ARG(0))) { RET(MMSYSERR_BADDEVICEID); return; }
  if (!p) { RET(MMSYSERR_INVALPARAM); return; }
  u8 caps[84] = {0}; u32 name = 8, after = wide ? 72 : 40;
  caps[0] = 1; caps[2] = 100;   // MM_MICROSOFT; MM_MSFT_WDMAUDIO_WAVEOUT
  caps[4] = 0; caps[5] = 5;     // driver version 5.0
  const char *n = "PISCO sound output";
  for (u32 i = 0; n[i]; i++) caps[name + (wide ? 2 * i : i)] = (u8)n[i];
  u32 formats = 0xFFFFF, support = 0x4 | 0x8 | 0x20;   // every WAVE_FORMAT_* of 11 to 96 kHz; WAVECAPS_VOLUME, _LRVOLUME, _SAMPLEACCURATE
  memcpy(caps + after, &formats, 4); caps[after + 4] = 2; memcpy(caps + after + 8, &support, 4);
  memcpy((void *)GP(p), caps, size < after + 12 ? size : after + 12);
  RET(MMSYSERR_NOERROR);
}
IMP(winmm, waveOutGetDevCapsA) { wave_caps(c, 0); }
IMP(winmm, waveOutGetDevCapsW) { wave_caps(c, 1); }
// (MMRESULT, buffer, characters): the error as text, for a log; cut to the buffer
IMP(winmm, waveOutGetErrorTextW) {
  u64 to = ARG(1); u32 n = (u32)ARG(2); char t[64];
  if (!to || !n) { RET(MMSYSERR_INVALPARAM); return; }
  if ((u32)ARG(0)) snprintf(t, sizeof t, "The wave device answered with the error %u.", (u32)ARG(0)); else strcpy(t, "The specified command was carried out.");
  u32 i = 0; for (; t[i] && i + 1 < n; i++) M16(to + 2 * i) = (u8)t[i];
  M16(to + 2 * i) = 0; RET(MMSYSERR_NOERROR);
}

// A virtual clock's wait on a stream's event (CALLBACK_EVENT's, or the thread of CALLBACK_FUNCTION's): the time, in
// microseconds, until the mixer is at the end of the header playing, when it may set the event (a loop's headers are
// done when it ends: the wait asks again from there); 0 when no such stream waits (process.c's rt_wait_device asks)
u64 rt_wave_wait_us(Object *const *os, u32 n) {
  u64 frames = 0;
  pthread_mutex_lock(&mixer_lock);
  for (Wave *w = waves; w && !frames; w = w->next_stream) {
    if ((w->kind != CALLBACK_EVENT && w->kind != CALLBACK_FUNCTION) || w->paused || w->cur >= w->queued) continue;
    Object *e = w->kind == CALLBACK_EVENT ? rt_handle_get(w->callback) : w->wake;
    for (u32 i = 0; i < n; i++) if (os[i] == e) {
      u32 left = (M32(w->queue[w->cur] + H_LENGTH) - w->at) / w->block;
      frames = ((u64)left * MIXER_RATE + w->rate - 1) / w->rate + 1;
      break;
    }
  }
  pthread_mutex_unlock(&mixer_lock);
  return frames ? (frames * 1000000 + MIXER_RATE - 1) / MIXER_RATE : 0;
}
#if GUEST_BITS == 32
// A virtual clock's wait on an object a sound device sets (process.c asks; on the 64-bit base wasapi.c answers and
// asks rt_wave_wait_us in turn): a wave stream's event, or a DirectSound buffer's notification (dsound.c, when the
// app has that library)
__attribute__((weak)) u64 rt_dsound_wait_us(Object *const *os, u32 n);
u64 rt_wait_device(Object *const *os, u32 n) {
  u64 us = rt_wave_wait_us(os, n);
  if (!us && rt_dsound_wait_us) us = rt_dsound_wait_us(os, n);
  return us;
}
#endif
