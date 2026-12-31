// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/xaudio27: XAudio2 2.7 as a 32-bit Windows program of the DirectX SDK of June 2010 uses it (rt/windows-x86/xaudio2_7.c):
// the class made with CoCreateInstance, the device's details, then sounds played one after another, each a tone of its own:
// PCM, Microsoft's ADPCM (encoded here), a loop inside a buffer, a stream fed from OnBufferEnd, a submix voice and an output
// matrix. The interfaces are declared here, since llvm-mingw's xaudio2.h is 2.9's. It prints only what is the same on every run.
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#pragma pack(push, 1)
typedef struct { UINT32 Flags, AudioBytes; const BYTE *pAudioData; UINT32 PlayBegin, PlayLength, LoopBegin, LoopLength, LoopCount; void *pContext; } BUFFER;
typedef struct { void *pContext; UINT32 BuffersQueued; UINT64 SamplesPlayed; } STATE;
typedef struct { UINT32 Flags; void *pVoice; } SEND; typedef struct { UINT32 Count; SEND *pSends; } SENDS;
typedef struct { UINT32 Flags, Channels, Rate; } DETAILS;
typedef struct { WORD tag, channels; DWORD rate, bytes; WORD block, bits, extra, samples, coefs; short coef[14]; } ADPCM;
#pragma pack(pop)
// a method of an object by its slot in the vtable, stdcall
#define CALL(ret, o, slot, types, ...) ((ret(__stdcall *) types)(*(void ***)(o))[slot])(o, ##__VA_ARGS__)
enum { E_RELEASE = 2, E_COUNT = 3, E_DEVICE = 4, E_INIT = 5, E_SOURCE = 8, E_SUBMIX = 9, E_MASTER = 10, E_START = 11, E_STOP = 12, V_DETAILS = 0, V_SETVOLUME = 12, V_GETVOLUME = 13, V_MATRIX = 16, V_DESTROY = 18,
  S_START = 19, S_STOP = 20, S_SUBMIT = 21, S_FLUSH = 22, S_EXITLOOP = 24, S_STATE = 25, S_RATIO = 26 };
static const GUID CLSID_27 = {0x5a508685, 0xa254, 0x4fba, {0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf}}, IID_27 = {0x8bcf1f58, 0x9fe7, 0x4583, {0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb}};

enum { RATE = 44100, HALF = RATE / 2 };
static short tone[RATE * 2]; static BYTE coded[RATE * 2];
static void *engine, *master; static HANDLE done;
static volatile LONG starts, ends, loops, streams, fed, knocking; static void *feeding;
static CRITICAL_SECTION app; static int guarded, naps; static HANDLE inside; static volatile LONG woke;   // a lock of the app's, which a callback wants too when `guarded`
static int check(const char *what, HRESULT hr) { printf("%s: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); return SUCCEEDED(hr); }

static BUFFER part(int i) { BUFFER b = {i == 4 ? 0x40 : 0, HALF / 5 * 2, (const BYTE *)(tone + i * (HALF / 5)), 0, 0, 0, 0, 0, (void *)(INT_PTR)(i + 1)}; return b; }
static void __stdcall pass_start(void *t, UINT32 n) { (void)t; (void)n; }
static void __stdcall pass_end(void *t) { (void)t; }
static void __stdcall stream_end(void *t) { (void)t; InterlockedIncrement(&streams); SetEvent(done); }
static void __stdcall buffer_start(void *t, void *c) { (void)t; (void)c; InterlockedIncrement(&starts); }
static void __stdcall buffer_end(void *t, void *c) {   // a stream is fed from here, as Super Meat Boy's music is
  (void)t; (void)c; InterlockedIncrement(&ends);
  if (guarded) { InterlockedIncrement(&knocking); EnterCriticalSection(&app); LeaveCriticalSection(&app); }
  if (naps) { if (inside) SetEvent(inside); Sleep(naps); InterlockedIncrement(&woke); }
  if (feeding && fed < 5) { BUFFER b = part(fed++); CALL(HRESULT, feeding, S_SUBMIT, (void *, const BUFFER *, void *), &b, NULL); }
}
static void __stdcall loop_end(void *t, void *c) { (void)t; (void)c; InterlockedIncrement(&loops); }
static void __stdcall voice_error(void *t, void *c, HRESULT e) { (void)t; (void)c; (void)e; }
static void *const callback_table[] = {pass_start, pass_end, stream_end, buffer_start, buffer_end, loop_end, voice_error};
static const void *callbacks = callback_table;

static void sine(double hz, int channels) { for (int i = 0; i < RATE; i++) for (int k = 0; k < channels; k++) tone[i * channels + k] = (short)(8192 * sin(2 * 3.14159265358979323846 * hz * i / RATE)); }
// Microsoft's ADPCM, one channel: the first pair of coefficients (256, 0) for every block
static int encode(const short *in, int frames, int block, BYTE *out) {
  static const int adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
  int per = (block - 7) * 2 + 2, n = 0;
  for (int at = 0; at + per <= frames; at += per, n++, out += block) {
    int delta = 512, s1 = in[at + 1]; memset(out, 0, block);
    out[1] = delta & 255; out[2] = delta >> 8; memcpy(out + 3, &in[at + 1], 2); memcpy(out + 5, &in[at], 2);
    for (int i = 2; i < per; i++) {
      int e = (int)lround((double)(in[at + i] - s1) / delta); if (e > 7) e = 7; if (e < -8) e = -8;
      int x = s1 + e * delta; if (x > 32767) x = 32767; if (x < -32768) x = -32768;
      out[7 + (i - 2) / 2] |= (BYTE)((e & 15) << (i & 1 ? 0 : 4)); s1 = x; delta = adapt[e & 15] * delta / 256; if (delta < 16) delta = 16;
    }
  }
  return n * block;
}
static void *source(const void *format, const SENDS *sends) {
  void *v = 0; HRESULT hr = CALL(HRESULT, engine, E_SOURCE, (void *, void **, const void *, UINT32, float, const void *, const SENDS *, const void *), &v, format, 0, 2.0f, &callbacks, sends, NULL);
  if (FAILED(hr)) check("CreateSourceVoice", hr);
  return v;
}
// an engine of its own, with its mastering voice
static HRESULT engine_new(void **e, void **m) {
  HRESULT hr = CoCreateInstance(&CLSID_27, 0, CLSCTX_INPROC_SERVER, &IID_27, e); if (FAILED(hr)) return hr;
  hr = CALL(HRESULT, *e, E_INIT, (void *, UINT32, UINT32), 0, 0xFFFFFFFF);
  return FAILED(hr) || !m ? hr : CALL(HRESULT, *e, E_MASTER, (void *, void **, UINT32, UINT32, UINT32, UINT32, const void *), m, 0, 0, 0, 0, NULL);
}
static DWORD WINAPI ticks(void *p) { (void)p; for (int i = 0; i < 400; i++) Sleep(1); return 0; }   // (as many each time: where the clock stands after it is the same)
static HANDLE held, over; static volatile double sum;
static void computes(int millions) { for (int i = 0; i < millions * 1000000; i++) sum += i; }
static DWORD WINAPI waits_long(void *go) { WaitForSingleObject(go, 0x7FFFFFFF); return 0; }
static DWORD WINAPI owns(void *p) { (void)p; EnterCriticalSection(&app); SetEvent(held); Sleep(10); computes(400); LeaveCriticalSection(&app); SetEvent(over); return 0; }
// plays to the end of the stream, says what the callbacks counted, and leaves a tenth of a second of silence
static void play_on(const char *what, void *v, const BUFFER *b) {
  starts = ends = loops = streams = 0; ResetEvent(done);
  HRESULT hr = b ? CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), b, NULL) : S_OK;
  if (SUCCEEDED(hr)) hr = CALL(HRESULT, v, S_START, (void *, UINT32, UINT32), 0, 0);
  for (int i = 0; i < 500 && WaitForSingleObject(done, 0) != WAIT_OBJECT_0; i++) Sleep(10);
  STATE s; memset(&s, 0xCC, sizeof s); CALL(void, v, S_STATE, (void *, STATE *), &s);
  printf("%s: 0x%08lx, buffers %ld started, %ld ended, %ld loops, %ld stream ends, %u queued\n", what, (unsigned long)hr, starts, ends, loops, streams, s.BuffersQueued); fflush(stdout);
}
static void play(const char *what, void *v, const BUFFER *b) { play_on(what, v, b); CALL(void, v, V_DESTROY, (void *)); Sleep(100); }

int main(void) {
  done = CreateEventA(0, TRUE, FALSE, 0); CoInitializeEx(0, 0);
  if (!check("CoCreateInstance", CoCreateInstance(&CLSID_27, 0, CLSCTX_INPROC_SERVER, &IID_27, &engine))) return 1;
  if (!check("Initialize", CALL(HRESULT, engine, E_INIT, (void *, UINT32, UINT32), 0, 0xFFFFFFFF))) return 1;
  UINT32 count = 0; static BYTE device[1068]; CALL(HRESULT, engine, E_COUNT, (void *, UINT32 *), &count);
  check("GetDeviceDetails", CALL(HRESULT, engine, E_DEVICE, (void *, UINT32, void *), 0, device));
  printf("devices: %u, of %u channels\n", count, *(WORD *)(device + 1030));
  const WAVEFORMATEX mono = {WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0}, stereo = {WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0};
  void *early = (void *)1; printf("a source voice before the mastering voice: 0x%08lx\n", (unsigned long)CALL(HRESULT, engine, E_SOURCE, (void *, void **, const void *, UINT32, float, const void *, const SENDS *, const void *), &early, &mono, 0, 2.0f, NULL, NULL, NULL));
  if (!check("CreateMasteringVoice", CALL(HRESULT, engine, E_MASTER, (void *, void **, UINT32, UINT32, UINT32, UINT32, const void *), &master, 0, 0, 0, 0, NULL))) return 1;
  DETAILS d; CALL(void, master, V_DETAILS, (void *, DETAILS *), &d); printf("the mastering voice: %u channels\n", d.Channels);

  sine(440, 1); BUFFER b = {0x40, HALF * 2, (const BYTE *)tone};
  play("PCM, 440 Hz", source(&mono, 0), &b);

  static const short pairs[14] = {256, 0, 512, -256, 0, 0, 192, 64, 240, 0, 460, -208, 392, -232};
  ADPCM f = {2, 1, RATE, RATE * 256 / 500, 256, 4, 32, 500, 7}; memcpy(f.coef, pairs, sizeof pairs);
  sine(550, 1); BUFFER a = {0x40, encode(tone, HALF, 256, coded), coded};
  play("ADPCM, 550 Hz", source(&f, 0), &a);

  // the same, cut into three buffers at places that are no block's end: the block goes on in the next buffer
  sine(1100, 1); static BYTE piece[3][5000]; int bytes = encode(tone, HALF, 256, coded); void *cut = source(&f, 0); BUFFER c[3];
  for (int i = 0; i < 3; i++) {
    int n = i < 2 ? 5000 : bytes - 10000; memcpy(piece[i], coded + 5000 * i, n); memset(&c[i], 0, sizeof c[i]); c[i].Flags = i == 2 ? 0x40 : 0; c[i].AudioBytes = n; c[i].pAudioData = piece[i];
    if (i < 2) CALL(HRESULT, cut, S_SUBMIT, (void *, const BUFFER *, void *), &c[i], NULL);
  }
  play("ADPCM in three buffers cut inside a block, 1100 Hz", cut, &c[2]);

  // ten periods of 660 Hz (668 frames) of a second played, then nine times more
  sine(660, 1); BUFFER l = {0x40, RATE * 2, (const BYTE *)tone, 0, 2004, 668, 668, 9};
  play("a loop of 668 frames, 660 Hz", source(&mono, 0), &l);

  sine(770, 1); void *v = feeding = source(&mono, 0); fed = 2; BUFFER first = part(0), second = part(1); CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &first, NULL);
  play("a stream fed from OnBufferEnd, 770 Hz", v, &second); feeding = 0;

  // through a submix voice at a half, and only to the left speaker
  void *mix = 0; check("CreateSubmixVoice", CALL(HRESULT, engine, E_SUBMIX, (void *, void **, UINT32, UINT32, UINT32, UINT32, const SENDS *, const void *), &mix, 2, RATE, 0, 0, NULL, NULL));
  CALL(HRESULT, mix, V_SETVOLUME, (void *, float, UINT32), 0.5f, 0); SEND to = {0, mix}; SENDS sends = {1, &to};
  static const float left[4] = {1, 0, 0, 0};
  sine(880, 2); v = source(&stereo, &sends); check("SetOutputMatrix", CALL(HRESULT, v, V_MATRIX, (void *, void *, UINT32, UINT32, const float *, UINT32), mix, 2, 2, left, 0));
  BUFFER s = {0x40, HALF * 4, (const BYTE *)tone}; play("a submix voice, 880 Hz", v, &s);

  // an octave up by the ratio, at a quarter
  sine(495, 1); v = source(&mono, 0); CALL(HRESULT, v, S_RATIO, (void *, float, UINT32), 2.0f, 0); CALL(HRESULT, v, V_SETVOLUME, (void *, float, UINT32), 0.25f, 0);
  float volume = 0; CALL(void, v, V_GETVOLUME, (void *, float *), &volume); printf("the volume: %.2f\n", volume);
  BUFFER r = {0x40, RATE * 2, (const BYTE *)tone}; play("twice the rate, 990 Hz", v, &r);

  // one voice for two sounds: the first ends inside a block, and nothing of that block is in the second
  sine(605, 1); encode(tone, HALF, 256, coded); v = source(&f, 0); BUFFER one = {0x40, 256 * 20 + 100, coded}; play_on("a sound that ends inside a block, 605 Hz", v, &one);
  STATE st; CALL(void, v, S_STATE, (void *, STATE *), &st); printf("samples played, from the stream's end: %u\n", (unsigned)st.SamplesPlayed); Sleep(100);
  sine(1210, 1); BUFFER two = {0x40, encode(tone, HALF, 256, coded), coded}; play("the next sound of the same voice, 1210 Hz", v, &two);

  // a callback that waits for a lock of the app's, whose owner calls the voice meanwhile
  InitializeCriticalSection(&app); sine(440, 1); v = source(&mono, 0); BUFFER shortly = {0x40, HALF / 5 * 2, (const BYTE *)tone};
  guarded = 1; streams = 0; EnterCriticalSection(&app); CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &shortly, NULL); CALL(HRESULT, v, S_START, (void *, UINT32, UINT32), 0, 0);
  for (int i = 0; i < 500 && !knocking; i++) Sleep(10);
  CALL(void, v, S_STATE, (void *, STATE *), &st); LeaveCriticalSection(&app);
  for (int i = 0; i < 500 && !streams; i++) Sleep(10);
  printf("a callback that waits for the app's lock: called %ld, the owner asks the voice: %u queued, stream ends %ld\n", knocking, st.BuffersQueued, streams); fflush(stdout);
  guarded = 0; CALL(void, v, V_DESTROY, (void *)); Sleep(100);

  // a callback that sleeps for three passes: the clock moves inside the mix. The tone is whole
  naps = 30; sine(1540, 1); v = source(&mono, 0); BUFFER half[2] = {{0, HALF, (const BYTE *)tone}, {0x40, HALF, (const BYTE *)(tone + HALF / 2)}};
  CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &half[0], NULL); play("a callback that sleeps, 1540 Hz", v, &half[1]);
  // DestroyVoice while its callback sleeps, on whichever thread that is: it is over when DestroyVoice returns
  inside = CreateEventA(0, TRUE, FALSE, 0); HANDLE other_thread = CreateThread(0, 0, ticks, 0, 0, 0); woke = 0;
  v = source(&mono, 0); shortly.pAudioData = (const BYTE *)tone; CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &shortly, NULL); CALL(HRESULT, v, S_START, (void *, UINT32, UINT32), 0, 0);
  DWORD in_it = WaitForSingleObject(inside, 10000); CALL(void, v, V_DESTROY, (void *)); printf("DestroyVoice while its callback sleeps: %lu, the callback over %ld\n", in_it, woke); fflush(stdout);
  naps = 0; WaitForSingleObject(other_thread, INFINITE); Sleep(100);

  // beside a wait of 24 days, a callback waits for a lock whose owner computes: the clock stays where it is. (The main thread is
  // the last to wait, so on a virtual clock it moves the clock, mixes, and has the callback)
  HANDLE go = CreateEventA(0, TRUE, FALSE, 0), far_one = CreateThread(0, 0, waits_long, go, 0, 0); held = CreateEventA(0, FALSE, FALSE, 0); over = CreateEventA(0, FALSE, FALSE, 0);
  v = source(&mono, 0); BUFFER brief = {0x40, 200, (const BYTE *)tone}; knocking = 0; guarded = 1; DWORD then = GetTickCount(); HANDLE owner = CreateThread(0, 0, owns, 0, 0, 0); WaitForSingleObject(held, INFINITE);
  CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &brief, NULL); CALL(HRESULT, v, S_START, (void *, UINT32, UINT32), 0, 0); computes(40);
  WaitForSingleObject(over, INFINITE); then = GetTickCount() - then; printf("a callback waits for a lock whose owner computes, beside a wait of 24 days: called %ld, under a minute %d\n", knocking, then < 60000); fflush(stdout);
  WaitForSingleObject(owner, INFINITE); SetEvent(go); WaitForSingleObject(far_one, INFINITE); guarded = 0; CALL(void, v, V_DESTROY, (void *)); Sleep(100);

  // a second engine beside the first: its Release leaves the first one's voices alone, and a later one starts with no mastering voice
  void *kept = engine, *other = 0, *its = 0; check("a second engine", engine_new(&other, &its)); engine = other;
  // the first engine's callback waits for the app's lock, whose owner stops the second: that has no callback to wait for
  engine = kept; sine(440, 1); v = source(&mono, 0); knocking = streams = 0; guarded = 1; EnterCriticalSection(&app);
  CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &shortly, NULL); CALL(HRESULT, v, S_START, (void *, UINT32, UINT32), 0, 0);
  for (int i = 0; i < 500 && !knocking; i++) Sleep(10);
  CALL(void, other, E_STOP, (void *)); LeaveCriticalSection(&app); for (int i = 0; i < 500 && !streams; i++) Sleep(10);
  printf("StopEngine of the second while a callback of the first waits: called %ld, stream ends %ld; started again 0x%08lx\n", knocking, streams, (unsigned long)CALL(HRESULT, other, E_START, (void *))); fflush(stdout);
  guarded = 0; CALL(void, v, V_DESTROY, (void *)); Sleep(100); engine = other;
  sine(1320, 1); play("a tone of the second engine, 1320 Hz", source(&mono, 0), &b); printf("its Release: %lu\n", CALL(ULONG, other, E_RELEASE, (void *))); engine = kept;
  sine(1430, 1); play("the first engine after that, 1430 Hz", source(&mono, 0), &b);
  check("a third engine", engine_new(&other, 0));
  printf("a source voice before its mastering voice: 0x%08lx", (unsigned long)CALL(HRESULT, other, E_SOURCE, (void *, void **, const void *, UINT32, float, const void *, const SENDS *, const void *), &early, &mono, 0, 2.0f, NULL, NULL, NULL));
  printf("; its Release: %lu\n", CALL(ULONG, other, E_RELEASE, (void *)));

  BUFFER bad = {0, HALF * 2, (const BYTE *)tone, HALF, 0}; v = source(&mono, 0);
  printf("a buffer that begins past its end: 0x%08lx\n", (unsigned long)CALL(HRESULT, v, S_SUBMIT, (void *, const BUFFER *, void *), &bad, NULL));
  CALL(void, v, V_DESTROY, (void *)); CALL(void, mix, V_DESTROY, (void *)); CALL(void, master, V_DESTROY, (void *));
  printf("Release: %lu\n", CALL(ULONG, engine, E_RELEASE, (void *)));
  return 0;
}
