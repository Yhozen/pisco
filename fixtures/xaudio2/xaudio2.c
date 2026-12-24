// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/xaudio2: XAudio2's callbacks, as a 64-bit Windows program of our own (docs/spec/base.md). The engine works in
// passes of 10 ms and calls the program at each one's start and end, whether a voice plays or not: an audio library may
// wait for that (Wwise's output thread does) and mix nothing without it. A started voice is told at each pass how many
// bytes it lacks, also with no buffer at all, and the program may submit one there. The program plays a tone of a second
// so, buffer by buffer from the callback, then stops the engine and starts it again. It prints only what is the same on
// every run.
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <xaudio2.h>
#include <math.h>
#include <stdio.h>

enum { RATE = 48000, PASS = RATE / 100, PASSES = 100 };
static short tone[PASSES][PASS];
static volatile LONG starts, ends, wrong, others, voice_starts, voice_ends, buffer_starts, buffer_ends, stream_ends, lacked, sent, playing;
static volatile LONG state;   // 0 between passes, 1 in one, 2 its voice was told, 3 the voice's end
static HANDLE passed, ended; static DWORD main_thread, audio_thread; static IXAudio2SourceVoice *voice;

static void step(LONG from, LONG from2, LONG to) { if (state != from && state != from2) InterlockedIncrement(&wrong); state = to; }
static void STDMETHODCALLTYPE pass_start(IXAudio2EngineCallback *t) {
  (void)t; const DWORD me = GetCurrentThreadId();
  if (!audio_thread) audio_thread = me;
  if (me != audio_thread || me == main_thread) InterlockedIncrement(&others);
  step(0, 0, 1); InterlockedIncrement(&starts); SetEvent(passed);
}
static void STDMETHODCALLTYPE pass_end(IXAudio2EngineCallback *t) { (void)t; step(1, 3, 0); InterlockedIncrement(&ends); }
static void STDMETHODCALLTYPE critical(IXAudio2EngineCallback *t, HRESULT e) { (void)t; (void)e; InterlockedIncrement(&wrong); }
static void STDMETHODCALLTYPE voice_start(IXAudio2VoiceCallback *t, UINT32 bytes) {
  (void)t; step(1, 1, 2); InterlockedIncrement(&voice_starts);
  if (bytes && !lacked) lacked = (LONG)bytes;
  while (playing && bytes && sent < PASSES) {
    const XAUDIO2_BUFFER b = {sent == PASSES - 1 ? XAUDIO2_END_OF_STREAM : 0, sizeof tone[0], (const BYTE *)tone[sent], 0, 0, 0, 0, 0, (void *)(tone + sent)};
    if (FAILED(IXAudio2SourceVoice_SubmitSourceBuffer(voice, &b, 0))) InterlockedIncrement(&wrong);
    sent++; bytes = bytes > sizeof tone[0] ? bytes - (UINT32)sizeof tone[0] : 0;
  }
}
static void STDMETHODCALLTYPE voice_end(IXAudio2VoiceCallback *t) { (void)t; step(2, 2, 3); InterlockedIncrement(&voice_ends); }
static void STDMETHODCALLTYPE stream_end(IXAudio2VoiceCallback *t) { (void)t; InterlockedIncrement(&stream_ends); SetEvent(ended); }
static void STDMETHODCALLTYPE buffer_start(IXAudio2VoiceCallback *t, void *c) { (void)t; if (c != tone + buffer_starts) InterlockedIncrement(&wrong); InterlockedIncrement(&buffer_starts); }
static void STDMETHODCALLTYPE buffer_end(IXAudio2VoiceCallback *t, void *c) { (void)t; if (c != tone + buffer_ends) InterlockedIncrement(&wrong); InterlockedIncrement(&buffer_ends); }
static void STDMETHODCALLTYPE loop_end(IXAudio2VoiceCallback *t, void *c) { (void)t; (void)c; InterlockedIncrement(&wrong); }
static void STDMETHODCALLTYPE voice_error(IXAudio2VoiceCallback *t, void *c, HRESULT e) { (void)t; (void)c; (void)e; InterlockedIncrement(&wrong); }

static const char *yes(int b) { return b ? "yes" : "no"; }
static int check(const char *what, HRESULT hr) { printf("%s: 0x%08lx\n", what, (unsigned long)hr); fflush(stdout); return SUCCEEDED(hr); }

int main(void) {
  static const IXAudio2EngineCallbackVtbl ev = {pass_start, pass_end, critical}; IXAudio2EngineCallback engine_calls = {(IXAudio2EngineCallbackVtbl *)&ev};
  static const IXAudio2VoiceCallbackVtbl vv = {voice_start, voice_end, stream_end, buffer_start, buffer_end, loop_end, voice_error}; IXAudio2VoiceCallback voice_calls = {(IXAudio2VoiceCallbackVtbl *)&vv};
  for (int i = 0; i < PASSES * PASS; i++) tone[i / PASS][i % PASS] = (short)(8192 * sin(2 * 3.14159265358979323846 * 440 * i / RATE));
  main_thread = GetCurrentThreadId(); passed = CreateEventA(0, FALSE, FALSE, 0); ended = CreateEventA(0, FALSE, FALSE, 0);
  IXAudio2 *engine; IXAudio2MasteringVoice *master;
  if (!check("XAudio2Create", XAudio2Create(&engine, 0, XAUDIO2_DEFAULT_PROCESSOR))) return 1;
  if (!check("RegisterForCallbacks", IXAudio2_RegisterForCallbacks(engine, &engine_calls))) return 1;
  if (!check("CreateMasteringVoice", IXAudio2_CreateMasteringVoice(engine, &master, 2, RATE, 0, 0, 0, AudioCategory_GameEffects))) return 1;
  printf("the engine calls at a pass, with no voice: %s\n", yes(WaitForSingleObject(passed, 5000) == WAIT_OBJECT_0));

  const WAVEFORMATEX f = {WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0};
  if (!check("CreateSourceVoice", IXAudio2_CreateSourceVoice(engine, &voice, &f, 0, 2.0f, &voice_calls, 0, 0))) return 1;
  if (!check("Start", IXAudio2SourceVoice_Start(voice, 0, 0))) return 1;
  for (int i = 0; i < 500 && !lacked; i++) Sleep(10);
  printf("a started voice without a buffer lacks %ld bytes a pass\n", lacked);
  LONG at = starts; const DWORD t0 = GetTickCount(); playing = 1;
  printf("the stream ended: %s\n", yes(WaitForSingleObject(ended, 20000) == WAIT_OBJECT_0));
  const LONG passes = starts - at; const DWORD ms = GetTickCount() - t0;
  printf("buffers submitted in the callback %ld, started %ld, ended %ld, streams ended %ld\n", sent, buffer_starts, buffer_ends, stream_ends);
  printf("about 100 passes a second: %s\n", yes(passes >= 100 && passes * 1000.0 / (ms ? ms : 1) > 50 && passes * 1000.0 / (ms ? ms : 1) < 200));

  IXAudio2_StopEngine(engine); at = starts; Sleep(300);
  printf("a stopped engine makes no pass: %s\n", yes(starts == at));
  check("StartEngine", IXAudio2_StartEngine(engine)); ResetEvent(passed);
  printf("started again, it does: %s\n", yes(WaitForSingleObject(passed, 5000) == WAIT_OBJECT_0));
  printf("each pass ended: %s; each voice's too: %s; out of order or unexpected %ld; on another thread %ld\n", yes(starts - ends >= 0 && starts - ends <= 1), yes(voice_starts - voice_ends >= 0 && voice_starts - voice_ends <= 1), wrong, others);
  IXAudio2_UnregisterForCallbacks(engine, &engine_calls); at = starts; Sleep(100);
  printf("no call after UnregisterForCallbacks: %s\n", yes(starts == at));
  IXAudio2_Release(engine); printf("done\n"); fflush(stdout);
  return 0;
}
