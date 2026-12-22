// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/winaudio: the sound devices a Windows program finds, as FMOD Ex, Miles and Bink drive them
// (tests/run.sh winaudio). Built for 32 and 64 bits; the 64-bit one leaves out COM's classes, which its
// base does not answer. Each line it prints is a fact that does not depend on the machine's speed; a line that
// starts with "time:" is one on the app's clock, the same on every run on a virtual clock (SW_CLOCK), which
// tests/audio/winaudio.sh checks apart. What it plays, in this order (each tone a quarter of full scale):
//   winmm: 4 x 100 ms at 440 Hz (CALLBACK_FUNCTION), 3 x 100 ms at 550 Hz (CALLBACK_EVENT), 2 x 100 ms at 660 Hz
//   (CALLBACK_WINDOW), 2 x 100 ms at 770 Hz (CALLBACK_THREAD), a 100 ms header at 880 Hz looped 3 times, one at
//   930 Hz looped until waveOutBreakLoop, 100 ms of a 1 s header at 990 Hz before a pause, then a reset;
//   DirectSound: a looping buffer of 1 s refilled by halves at each notification (440, 550, 660, 770, 880 Hz), then a
//   buffer of 100 ms played once (1100 Hz).
#define INITGUID
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <msacm.h>
#include <dsound.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RATE 48000
static DWORD t0;
static unsigned now(void) { return (unsigned)(timeGetTime() - t0); }
// a sine of f Hz at a quarter of full scale into n stereo 16-bit frames, by a rotation (no libm): its phase goes on
// from where the last call for the same tone left it
static void tone(short *p, unsigned n, double f, double *c, double *s) {
  double w = 2 * 3.14159265358979 * f / RATE, w2 = w * w;
  double cw = 1 - w2 / 2 + w2 * w2 / 24 - w2 * w2 * w2 / 720, sw = w - w * w2 / 6 + w * w2 * w2 / 120 - w * w2 * w2 * w2 / 5040;
  if (*c == 0 && *s == 0) *c = 1;
  for (unsigned i = 0; i < n; i++) {
    short v = (short)(*s * 8192); p[2 * i] = v; p[2 * i + 1] = v;
    double c2 = *c * cw - *s * sw, s2 = *s * cw + *c * sw; *c = c2; *s = s2;
  }
}
static short *make_tone(unsigned frames, double f) { short *p = calloc(frames, 4); double c = 0, s = 0; tone(p, frames, f, &c, &s); return p; }
static WAVEFORMATEX pcm16(void) { WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0}; return f; }
static void header(WAVEHDR *h, short *data, unsigned frames) { memset(h, 0, sizeof *h); h->lpData = (char *)data; h->dwBufferLength = frames * 4; }
static unsigned position(HWAVEOUT w, UINT type) { MMTIME t = {type}; waveOutGetPosition(w, &t, sizeof t); return t.wType == TIME_MS ? t.u.ms : t.wType == TIME_SAMPLES ? t.u.sample : t.u.cb; }

// ---- winmm: what there is ----
static void devices(void) {
  printf("waveOut devices: %u\n", waveOutGetNumDevs());
  WAVEOUTCAPSA caps; MMRESULT r = waveOutGetDevCapsA(0, &caps, sizeof caps);
  printf("waveOutGetDevCapsA: %u, %u channels\n", r, caps.wChannels);
  printf("waveIn devices: %u\n", waveInGetNumDevs());
  WAVEINCAPSA icaps; printf("waveInGetDevCapsA: %u\n", waveInGetDevCapsA(0, &icaps, sizeof icaps));
  HWAVEIN in; WAVEFORMATEX f = pcm16(); printf("waveInOpen: %u\n", waveInOpen(&in, WAVE_MAPPER, &f, 0, 0, 0));
}
static void formats(void) {
  WAVEFORMATEX f = pcm16();
  printf("query 48000 Hz 16 bits stereo: %u\n", waveOutOpen(NULL, 0, &f, 0, 0, WAVE_FORMAT_QUERY));
  f = (WAVEFORMATEX){WAVE_FORMAT_PCM, 1, 11025, 11025, 1, 8, 0};
  printf("query 11025 Hz 8 bits mono: %u\n", waveOutOpen(NULL, 0, &f, 0, 0, WAVE_FORMAT_QUERY));
  f = (WAVEFORMATEX){WAVE_FORMAT_IEEE_FLOAT, 2, 44100, 44100 * 8, 8, 32, 0};
  printf("query 44100 Hz float stereo: %u\n", waveOutOpen(NULL, 0, &f, 0, 0, WAVE_FORMAT_QUERY));
  WAVEFORMATEXTENSIBLE x = {{WAVE_FORMAT_EXTENSIBLE, 2, RATE, RATE * 4, 4, 16, 22}};
  x.Samples.wValidBitsPerSample = 16; x.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT; x.SubFormat = (GUID){0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};   // KSDATAFORMAT_SUBTYPE_PCM
  printf("query WAVEFORMATEXTENSIBLE 16 bits stereo: %u\n", waveOutOpen(NULL, 0, &x.Format, 0, 0, WAVE_FORMAT_QUERY));
  f = (WAVEFORMATEX){WAVE_FORMAT_ADPCM, 1, 22050, 11155, 512, 4, 0};
  printf("query ADPCM on device 0: %u\n", waveOutOpen(NULL, 0, &f, 0, 0, WAVE_FORMAT_QUERY));
}

// ---- winmm: the four kinds of callback ----
static volatile LONG done_count, done_order[8], done_other_thread, opens, closes;
static DWORD main_thread; static HANDLE all_done;
static void CALLBACK on_wave(HWAVEOUT w, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2) {
  (void)w; (void)p2;
  if (msg == WOM_OPEN) opens++;
  if (msg == WOM_CLOSE) closes++;
  if (msg != WOM_DONE) return;
  WAVEHDR *h = (WAVEHDR *)p1; LONG k = InterlockedIncrement(&done_count) - 1;
  if (k < 8) done_order[k] = (LONG)h->dwUser;
  if (GetCurrentThreadId() != main_thread) done_other_thread++;
  if (k + 1 == (LONG)inst) SetEvent(all_done);
}
static void by_function(void) {
  WAVEFORMATEX f = pcm16(); HWAVEOUT w; WAVEHDR h[4]; short *data = make_tone(4 * 4800, 440);
  main_thread = GetCurrentThreadId(); all_done = CreateEventA(NULL, FALSE, FALSE, NULL);
  MMRESULT r = waveOutOpen(&w, WAVE_MAPPER, &f, (DWORD_PTR)on_wave, 4, CALLBACK_FUNCTION);
  printf("function: open %u, WOM_OPEN %ld\n", r, opens);
  unsigned start = now();
  for (int i = 0; i < 4; i++) { header(&h[i], data + 2 * 4800 * i, 4800); h[i].dwUser = i; waveOutPrepareHeader(w, &h[i], sizeof h[i]); waveOutWrite(w, &h[i], sizeof h[i]); }
  DWORD got = WaitForSingleObject(all_done, 5000);
  printf("function: %s; WOM_DONE %ld times, for headers %ld %ld %ld %ld, %ld of them on another thread\n", got == WAIT_OBJECT_0 ? "done" : "timed out", done_count, done_order[0], done_order[1], done_order[2], done_order[3], done_other_thread);
  printf("time: function: done after %u ms\n", now() - start);
  printf("function: position %u samples, %u bytes, %u ms\n", position(w, TIME_SAMPLES), position(w, TIME_BYTES), position(w, TIME_MS));
  for (int i = 0; i < 4; i++) waveOutUnprepareHeader(w, &h[i], sizeof h[i]);
  r = waveOutClose(w);
  printf("function: close %u, WOM_CLOSE %ld\n", r, closes);
}
static void by_event(void) {
  WAVEFORMATEX f = pcm16(); HWAVEOUT w; WAVEHDR h[3]; short *data = make_tone(3 * 4800, 550);
  HANDLE e = CreateEventA(NULL, FALSE, FALSE, NULL);
  MMRESULT r = waveOutOpen(&w, 0, &f, (DWORD_PTR)e, 0, CALLBACK_EVENT);
  printf("event: open %u, the event %s\n", r, WaitForSingleObject(e, 0) == WAIT_OBJECT_0 ? "set" : "not set");
  unsigned start = now(); int wakes = 0;
  for (int i = 0; i < 3; i++) { header(&h[i], data + 2 * 4800 * i, 4800); waveOutPrepareHeader(w, &h[i], sizeof h[i]); waveOutWrite(w, &h[i], sizeof h[i]); }
  printf("event: header 0 queued: %s\n", (h[0].dwFlags & (WHDR_INQUEUE | WHDR_DONE)) == WHDR_INQUEUE ? "WHDR_INQUEUE" : "?");
  while (!(h[2].dwFlags & WHDR_DONE) && wakes < 50) { WaitForSingleObject(e, 1000); wakes++; }
  printf("event: %s; header 0 %s\n", h[2].dwFlags & WHDR_DONE ? "the 3 headers done" : "not done", (h[0].dwFlags & (WHDR_INQUEUE | WHDR_DONE)) == WHDR_DONE ? "WHDR_DONE" : "?");
  printf("time: event: done after %u ms, %d waits\n", now() - start, wakes);
  printf("event: position %u samples\n", position(w, TIME_SAMPLES));
  for (int i = 0; i < 3; i++) waveOutUnprepareHeader(w, &h[i], sizeof h[i]);
  waveOutClose(w);
  printf("event: set on close: %s\n", WaitForSingleObject(e, 0) == WAIT_OBJECT_0 ? "yes" : "no");
  CloseHandle(e);
}
// MM_WOM_* in the window's or the thread's queue, read with PeekMessage (Sleep between, as a game's loop does)
static void messages(HWND hwnd, const char *name) {
  WAVEFORMATEX f = pcm16(); HWAVEOUT w; WAVEHDR h[2]; short *data = make_tone(2 * 4800, hwnd ? 660 : 770);
  MMRESULT r = waveOutOpen(&w, 0, &f, hwnd ? (DWORD_PTR)hwnd : GetCurrentThreadId(), 0, hwnd ? CALLBACK_WINDOW : CALLBACK_THREAD);
  for (int i = 0; i < 2; i++) { header(&h[i], data + 2 * 4800 * i, 4800); h[i].dwUser = 10 + i; waveOutPrepareHeader(w, &h[i], sizeof h[i]); waveOutWrite(w, &h[i], sizeof h[i]); }
  char seen[160] = ""; int dones = 0, closed = 0;
  for (int tries = 0; tries < 300 && !closed; tries++) {
    MSG m;
    while (PeekMessageA(&m, NULL, MM_WOM_OPEN, MM_WOM_DONE, PM_REMOVE)) {
      int mine = m.hwnd == hwnd && (HWAVEOUT)m.wParam == w;
      if (m.message == MM_WOM_OPEN) strcat(seen, mine ? " OPEN" : " OPEN?");
      if (m.message == MM_WOM_DONE) { char t[16]; snprintf(t, sizeof t, " DONE(%lu)", mine ? (DWORD)((WAVEHDR *)m.lParam)->dwUser : 99); strcat(seen, t); dones++; }
      if (m.message == MM_WOM_CLOSE) { strcat(seen, mine ? " CLOSE" : " CLOSE?"); closed = 1; }
    }
    if (dones == 2 && !closed) { for (int i = 0; i < 2; i++) waveOutUnprepareHeader(w, &h[i], sizeof h[i]); waveOutClose(w); dones = 3; continue; }
    Sleep(10);
  }
  printf("%s: open %u, messages%s\n", name, r, seen);
}
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProcA(h, m, wp, lp); }

// ---- winmm: loops, pause, reset ----
static void loops(void) {
  WAVEFORMATEX f = pcm16(); HWAVEOUT w; WAVEHDR h; short *data = make_tone(4800, 880);
  HANDLE e = CreateEventA(NULL, FALSE, FALSE, NULL);
  waveOutOpen(&w, 0, &f, (DWORD_PTR)e, 0, CALLBACK_EVENT);
  header(&h, data, 4800); h.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP; h.dwLoops = 3;
  waveOutPrepareHeader(w, &h, sizeof h);
  unsigned start = now(); waveOutWrite(w, &h, sizeof h);
  while (!(h.dwFlags & WHDR_DONE)) WaitForSingleObject(e, 1000);
  printf("loop of 3: position %u samples\n", position(w, TIME_SAMPLES));
  printf("time: loop of 3: done after %u ms\n", now() - start);
  waveOutUnprepareHeader(w, &h, sizeof h);
  header(&h, make_tone(4800, 930), 4800); h.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP; h.dwLoops = 1000;
  waveOutPrepareHeader(w, &h, sizeof h);
  start = now(); waveOutWrite(w, &h, sizeof h);
  Sleep(150);
  waveOutBreakLoop(w);
  while (!(h.dwFlags & WHDR_DONE)) WaitForSingleObject(e, 1000);
  printf("time: loop broken at 150 ms: done after %u ms, position %u samples\n", now() - start, position(w, TIME_SAMPLES));
  waveOutUnprepareHeader(w, &h, sizeof h);
  waveOutClose(w); CloseHandle(e);
}
static void pause_reset(void) {
  WAVEFORMATEX f = pcm16(); HWAVEOUT w; WAVEHDR h; short *data = make_tone(RATE, 990);
  waveOutOpen(&w, 0, &f, 0, 0, CALLBACK_NULL);
  header(&h, data, RATE); waveOutPrepareHeader(w, &h, sizeof h);
  printf("unprepare while queued: %u\n", (waveOutWrite(w, &h, sizeof h), waveOutUnprepareHeader(w, &h, sizeof h)));
  Sleep(100);
  waveOutPause(w);
  unsigned p1 = position(w, TIME_SAMPLES); Sleep(100); unsigned p2 = position(w, TIME_SAMPLES);
  printf("pause: the position %s\n", p1 == p2 && p1 ? "holds" : "moves");
  printf("time: paused at %u samples\n", p1);
  printf("close while queued: %u\n", waveOutClose(w));
  waveOutRestart(w);
  waveOutReset(w);
  printf("reset: header %s, position %u\n", (h.dwFlags & (WHDR_DONE | WHDR_INQUEUE)) == WHDR_DONE ? "done" : "not done", position(w, TIME_SAMPLES));
  waveOutUnprepareHeader(w, &h, sizeof h);
  printf("close: %u\n", waveOutClose(w));
}

// ---- DirectSound ----
static int entries, first_null;
static BOOL CALLBACK on_device(LPGUID g, LPCSTR desc, LPCSTR module, LPVOID ctx) { (void)desc; (void)module; (void)ctx; if (!entries++) first_null = g == NULL; return TRUE; }
static int captures;
static BOOL CALLBACK on_capture(LPGUID g, LPCSTR desc, LPCSTR module, LPVOID ctx) { (void)g; (void)desc; (void)module; (void)ctx; captures++; return TRUE; }
static DSBUFFERDESC buffer_desc(DWORD flags, DWORD bytes, WAVEFORMATEX *f) { DSBUFFERDESC d = {sizeof d, flags, bytes, 0, f, {0}}; return d; }
static void fill(IDirectSoundBuffer8 *b, DWORD off, DWORD bytes, double f) {
  void *p1, *p2; DWORD n1, n2; double c = 0, s = 0;
  if (IDirectSoundBuffer8_Lock(b, off, bytes, &p1, &n1, &p2, &n2, 0)) { printf("Lock failed\n"); return; }
  tone(p1, n1 / 4, f, &c, &s); if (p2) tone(p2, n2 / 4, f, &c, &s);
  IDirectSoundBuffer8_Unlock(b, p1, n1, p2, n2);
}
static void directsound(void) {
  printf("DirectSoundEnumerateA: %lu, %d entries, the first %s\n", DirectSoundEnumerateA(on_device, NULL), entries, first_null ? "the primary driver (no GUID)" : "a device");
  printf("DirectSoundCaptureEnumerateA: %lu, %d devices\n", DirectSoundCaptureEnumerateA(on_capture, NULL), captures);
  IDirectSoundCapture *cap = NULL; printf("DirectSoundCaptureCreate8: 0x%lx\n", DirectSoundCaptureCreate8(NULL, &cap, NULL));
  IDirectSound8 *ds; HRESULT r = DirectSoundCreate8(NULL, &ds, NULL);
  printf("DirectSoundCreate8: 0x%lx\n", r);
  if (r) return;
  printf("SetCooperativeLevel: 0x%lx\n", IDirectSound8_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_PRIORITY));
  DSCAPS caps = {sizeof caps}; printf("GetCaps: 0x%lx\n", IDirectSound8_GetCaps(ds, &caps));
  IDirectSoundBuffer *primary; DSBUFFERDESC d = buffer_desc(DSBCAPS_PRIMARYBUFFER, 0, NULL);
  printf("primary buffer: 0x%lx\n", IDirectSound8_CreateSoundBuffer(ds, &d, &primary, NULL));
  WAVEFORMATEX f = pcm16(), got = {0};
  printf("primary SetFormat: 0x%lx\n", IDirectSoundBuffer_SetFormat(primary, &f));
  IDirectSoundBuffer_GetFormat(primary, &got, sizeof got, NULL);
  printf("primary format: %lu Hz, %u bits, %u channels\n", got.nSamplesPerSec, got.wBitsPerSample, got.nChannels);

  // a looping buffer of a second, refilled by halves: notifications at the last byte of each half
  const DWORD bytes = RATE * 4, half = bytes / 2;
  IDirectSoundBuffer *b1; d = buffer_desc(DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_CTRLVOLUME | DSBCAPS_GLOBALFOCUS, bytes, &f);
  printf("secondary buffer: 0x%lx\n", IDirectSound8_CreateSoundBuffer(ds, &d, &b1, NULL));
  IDirectSoundBuffer8 *b; printf("QueryInterface IDirectSoundBuffer8: 0x%lx\n", IDirectSoundBuffer_QueryInterface(b1, &IID_IDirectSoundBuffer8, (void **)&b));
  IDirectSoundNotify *n; printf("QueryInterface IDirectSoundNotify: 0x%lx\n", IDirectSoundBuffer8_QueryInterface(b, &IID_IDirectSoundNotify, (void **)&n));
  IDirectSound3DBuffer *b3; printf("QueryInterface IDirectSound3DBuffer: 0x%lx\n", IDirectSoundBuffer8_QueryInterface(b, &IID_IDirectSound3DBuffer, (void **)&b3));
  DSBCAPS bc = {sizeof bc}; IDirectSoundBuffer8_GetCaps(b, &bc); printf("buffer caps: %lu bytes, %s\n", bc.dwBufferBytes, bc.dwFlags & DSBCAPS_LOCSOFTWARE ? "in software" : "in hardware");
  HANDLE ev[3]; for (int i = 0; i < 3; i++) ev[i] = CreateEventA(NULL, FALSE, FALSE, NULL);
  DSBPOSITIONNOTIFY pos[3] = {{half - 1, ev[0]}, {bytes - 1, ev[1]}, {DSBPN_OFFSETSTOP, ev[2]}};
  printf("SetNotificationPositions: 0x%lx\n", IDirectSoundNotify_SetNotificationPositions(n, 3, pos));
  void *p1, *p2; DWORD n1, n2;
  r = IDirectSoundBuffer8_Lock(b, bytes * 3 / 4, half, &p1, &n1, &p2, &n2, 0);
  printf("Lock across the end: 0x%lx, %lu + %lu bytes, the second at the start: %s\n", r, n1, n2, p2 && (char *)p1 - (char *)p2 == (long)(bytes * 3 / 4) ? "yes" : "no");
  IDirectSoundBuffer8_Unlock(b, p1, n1, p2, n2);
  r = IDirectSoundBuffer8_Lock(b, 0, 0, &p1, &n1, &p2, &n2, DSBLOCK_ENTIREBUFFER);
  printf("Lock the entire buffer: 0x%lx, %lu + %lu bytes\n", r, n1, n2);
  IDirectSoundBuffer8_Unlock(b, p1, n1, p2, n2);
  fill(b, 0, bytes, 440);
  DWORD status; IDirectSoundBuffer8_GetStatus(b, &status); printf("status before Play: %lu\n", status);
  unsigned start = now();
  printf("Play looping: 0x%lx\n", IDirectSoundBuffer8_Play(b, 0, 0, DSBPLAY_LOOPING));
  IDirectSoundBuffer8_GetStatus(b, &status); printf("status: %s\n", status == (DSBSTATUS_PLAYING | DSBSTATUS_LOOPING) ? "playing, looping" : "?");
  static const double next[4] = {550, 660, 770, 880};
  char order[64] = ""; unsigned when[4] = {0}; DWORD cursor[4] = {0};
  for (int i = 0; i < 4; i++) {
    DWORD k = WaitForMultipleObjects(2, ev, FALSE, 3000);
    if (k > 1) { strcat(order, " timeout"); break; }
    when[i] = now() - start; DWORD play, write; IDirectSoundBuffer8_GetCurrentPosition(b, &play, &write); cursor[i] = play;
    strcat(order, k == 0 ? " half" : " end");
    fill(b, k == 0 ? 0 : half, half, next[i]);   // the half the cursor has left
  }
  printf("notifications:%s\n", order);
  printf("time: notifications at %u %u %u %u ms, the play cursor at %lu %lu %lu %lu\n", when[0], when[1], when[2], when[3], cursor[0], cursor[1], cursor[2], cursor[3]);
  printf("Stop: 0x%lx, the stop notification %s\n", IDirectSoundBuffer8_Stop(b), WaitForSingleObject(ev[2], 0) == WAIT_OBJECT_0 ? "set" : "not set");
  IDirectSoundBuffer8_GetStatus(b, &status); printf("status after Stop: %lu\n", status);
  // played once: it stops at its end and says so
  IDirectSoundBuffer *o1; d = buffer_desc(DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_GETCURRENTPOSITION2, RATE / 10 * 4, &f);
  IDirectSound8_CreateSoundBuffer(ds, &d, &o1, NULL);
  IDirectSoundNotify *on; IDirectSoundBuffer_QueryInterface(o1, &IID_IDirectSoundNotify, (void **)&on);
  DSBPOSITIONNOTIFY stop = {DSBPN_OFFSETSTOP, ev[2]}; IDirectSoundNotify_SetNotificationPositions(on, 1, &stop);
  IDirectSoundBuffer8 *o; IDirectSoundBuffer_QueryInterface(o1, &IID_IDirectSoundBuffer8, (void **)&o);
  fill(o, 0, RATE / 10 * 4, 1100);
  start = now(); IDirectSoundBuffer8_Play(o, 0, 0, 0);
  DWORD k = WaitForSingleObject(ev[2], 2000);
  IDirectSoundBuffer8_GetStatus(o, &status);
  printf("played once: %s, status %lu\n", k == WAIT_OBJECT_0 ? "the stop notification set" : "timed out", status);
  printf("time: played once: stopped after %u ms\n", now() - start);
  IDirectSoundNotify_Release(on); IDirectSoundBuffer8_Release(o); IDirectSoundBuffer_Release(o1);
  IDirectSoundNotify_Release(n); IDirectSoundBuffer8_Release(b); printf("last Release of the buffer: %lu\n", IDirectSoundBuffer_Release(b1));
  IDirectSoundBuffer_Release(primary);
  printf("last Release of the device: %lu\n", IDirectSound8_Release(ds));
}
#ifndef _WIN64
// COM's classes: DirectSound's device (initialised by the app), and Core Audio's device enumerator
static void classes(void) {
  CoInitialize(NULL);
  IDirectSound8 *ds = NULL;
  HRESULT r = CoCreateInstance(&CLSID_DirectSound8, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectSound8, (void **)&ds);
  printf("CoCreateInstance(CLSID_DirectSound8): 0x%lx\n", r);
  if (!r) { printf("Initialize: 0x%lx\n", IDirectSound8_Initialize(ds, NULL)); IDirectSound8_Release(ds); }
  static const GUID mmde = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
  static const GUID imde = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
  void *e = NULL; r = CoCreateInstance(&mmde, NULL, CLSCTX_ALL, &imde, &e);
  printf("CoCreateInstance(CLSID_MMDeviceEnumerator): 0x%lx\n", r);
  CoUninitialize();
}
#endif
// msacm32: a codec for IMA ADPCM, which FMOD Ex would ask for a WAV file holding it
static void acm(void) {
  struct { WAVEFORMATEX f; WORD samples; } ima = {{WAVE_FORMAT_IMA_ADPCM, 1, 22050, 11100, 512, 4, 2}, 1017};
  WAVEFORMATEX pcm = {0};
  printf("acmFormatSuggest(IMA ADPCM to PCM): %u\n", acmFormatSuggest(NULL, &ima.f, &pcm, sizeof pcm, ACM_FORMATSUGGESTF_WFORMATTAG | 0));
  pcm = (WAVEFORMATEX){WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0};
  HACMSTREAM s = (HACMSTREAM)1; MMRESULT r = acmStreamOpen(&s, NULL, &ima.f, &pcm, NULL, 0, 0, 0);
  printf("acmStreamOpen(IMA ADPCM to PCM): %u%s\n", r, r ? (s ? ", a handle" : ", no handle") : "");
  if (!r) acmStreamClose(s, 0);
  DWORD size = 7; printf("without a stream, acmStreamSize: %u; without a mixer or a capture device, mixerGetDevCapsW: %u, mixerGetLineInfoW: %u, waveInMessage: %u\n",
                         acmStreamSize(s, 512, &size, ACM_STREAMSIZEF_SOURCE), mixerGetDevCapsW(0, &(MIXERCAPSW){0}, sizeof(MIXERCAPSW)), mixerGetLineInfoW(0, &(MIXERLINEW){sizeof(MIXERLINEW)}, MIXER_OBJECTF_MIXER), waveInMessage(0, 0, 0, 0));
}

// ---- a stream: a thread fills a looping buffer while it plays, 1.5 s ahead of the play position, with 3 seconds (`stream <n>`: n) of
// counted frames (1, 2, ... 30000, 1, ... on the left, the same below zero on the right), then with silence.
// tests/audio/winaudio.sh finds the count in the recording ----
static IDirectSoundBuffer8 *stream_buffer; static unsigned stream_written, stream_seconds = 3; static volatile LONG stream_done;
static void stream_put(unsigned frames) {
  void *p[2]; DWORD n[2];
  if (IDirectSoundBuffer8_Lock(stream_buffer, stream_written % (2 * RATE) * 4, frames * 4, &p[0], &n[0], &p[1], &n[1], 0) != DS_OK) { printf("stream: Lock failed\n"); return; }
  for (int k = 0; k < 2; k++) for (DWORD i = 0; p[k] && i < n[k] / 4; i++, stream_written++) {
    short v = stream_written < stream_seconds * RATE ? (short)(stream_written % 30000 + 1) : 0;
    ((short *)p[k])[2 * i] = v; ((short *)p[k])[2 * i + 1] = (short)-v;
  }
  IDirectSoundBuffer8_Unlock(stream_buffer, p[0], n[0], p[1], n[1]);
}
static DWORD WINAPI stream_thread(void *arg) {
  (void)arg; unsigned long long played = 0; DWORD last = 0;
  while (played < (stream_seconds + 1ull) * RATE) {   // (a second of the silence after it too)
    DWORD play; IDirectSoundBuffer8_GetCurrentPosition(stream_buffer, &play, NULL);
    play /= 4; played += (play + 2 * RATE - last) % (2 * RATE); last = play;
    if (stream_written < played + 3 * RATE / 2) stream_put((unsigned)(played + 3 * RATE / 2 - stream_written));
    Sleep(10);
  }
  InterlockedExchange(&stream_done, 1);
  return 0;
}
static void stream(void) {
  IDirectSound8 *ds; DirectSoundCreate8(NULL, &ds, NULL); IDirectSound8_SetCooperativeLevel(ds, GetDesktopWindow(), DSSCL_PRIORITY);
  WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0};
  DSBUFFERDESC d = {0}; d.dwSize = sizeof d; d.dwFlags = DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS; d.dwBufferBytes = 2 * RATE * 4; d.lpwfxFormat = &f;
  if (IDirectSound8_CreateSoundBuffer(ds, &d, (IDirectSoundBuffer **)&stream_buffer, NULL) != DS_OK) { printf("stream: no buffer\n"); return; }
  stream_put(3 * RATE / 2);
  IDirectSoundBuffer8_Play(stream_buffer, 0, 0, DSBPLAY_LOOPING);
  CloseHandle(CreateThread(NULL, 0, stream_thread, NULL, 0, NULL));
  while (!stream_done) Sleep(10);
  IDirectSoundBuffer8_Stop(stream_buffer); IDirectSoundBuffer8_Release(stream_buffer); IDirectSound8_Release(ds);
  printf("stream: %u frames written\n", stream_written > stream_seconds * RATE ? stream_seconds * RATE : stream_written);
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc > 1 && !strcmp(argv[1], "stream")) { if (argc > 2) stream_seconds = (unsigned)atoi(argv[2]); stream(); return 0; }
  t0 = timeGetTime();
  devices();
  formats();
  by_function();
  by_event();
  WNDCLASSA wc = {0}; wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "winaudio";
  RegisterClassA(&wc);
  HWND hwnd = CreateWindowExA(0, "winaudio", "winaudio", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, NULL, NULL, wc.hInstance, NULL);
  messages(hwnd, "window");
  messages(NULL, "thread");
  DestroyWindow(hwnd);
  loops();
  pause_reset();
  unsigned a = now(); Sleep(50); printf("time: Sleep(50) took %u ms of timeGetTime\n", now() - a);
  directsound();
#ifndef _WIN64
  classes();
#endif
  acm();
  printf("time: the end at %u ms\n", now());
  return 0;
}
