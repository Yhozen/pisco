// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/wasapi: Windows Core Audio (WASAPI) in shared mode, as a 64-bit Windows program. It opens the default
// render endpoint, prints what the device says (its mix format, its periods, its buffer sizes, the errors of calls
// made out of order), then plays two tones of a second each: 440 Hz in the mix format, the app polling the padding
// between sleeps; then 660 Hz as 16-bit PCM at 44.1 kHz converted by the engine (AUTOCONVERTPCM), the app waiting on
// the event the engine signals each period. It prints only what is the same on every run (no padding, no count of
// waits), so its output under Wine is the oracle (expected.txt).
// With --threads it prints the same lines, but each tone plays on a thread of its own, made for it, while the main
// thread waits for it: on a virtual clock the mixer runs on the thread that moves the clock, so two threads mix in
// turn (a recording made with SW_AUDIO_WAV is written by both: tests/run.sh wasapi).
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CHECK(what, hr) do { HRESULT h_ = (hr); printf("%s: 0x%08lx\n", what, (unsigned long)h_); if (FAILED(h_)) return 1; } while (0)
static const double PI = 3.14159265358979323846;
static double phase;   // the tone's, carried from one buffer to the next

// `n` frames of a tone into a buffer of the given format (32-bit float or 16-bit PCM, any channel count)
static void tone(BYTE *p, UINT32 n, const WAVEFORMATEX *f, int is_float, double hz) {
  for (UINT32 i = 0; i < n; i++) {
    double v = 0.25 * sin(phase); phase += 2 * PI * hz / f->nSamplesPerSec; if (phase > 2 * PI) phase -= 2 * PI;
    for (int ch = 0; ch < f->nChannels; ch++) {
      if (is_float) ((float *)p)[i * f->nChannels + ch] = (float)v;
      else ((short *)p)[i * f->nChannels + ch] = (short)lrint(v * 32767);
    }
  }
}
static void print_format(const char *what, const WAVEFORMATEX *f) {
  printf("%s: tag 0x%04x, %u channels, %lu Hz, %u bits, block %u, %lu bytes/s, extra %u", what, f->wFormatTag, f->nChannels,
         f->nSamplesPerSec, f->wBitsPerSample, f->nBlockAlign, f->nAvgBytesPerSec, f->cbSize);
  if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) {
    const WAVEFORMATEXTENSIBLE *e = (const WAVEFORMATEXTENSIBLE *)f;
    printf(", valid bits %u, mask 0x%lx, %s", e->Samples.wValidBitsPerSample, e->dwChannelMask,
           IsEqualGUID(&e->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT) ? "float" : IsEqualGUID(&e->SubFormat, &KSDATAFORMAT_SUBTYPE_PCM) ? "PCM" : "other");
  }
  printf("\n");
}

// the first tone: the mix format, a 100 ms buffer, the padding polled between sleeps of 5 ms
static int polling(IMMDevice *dev) {
  IAudioClient *ac; CHECK("polling: Activate IAudioClient", IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&ac));
  UINT32 size; printf("polling: GetBufferSize before Initialize: 0x%08lx\n", (unsigned long)IAudioClient_GetBufferSize(ac, &size));
  WAVEFORMATEX *f; CHECK("polling: GetMixFormat", IAudioClient_GetMixFormat(ac, &f));
  int is_float = f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && IsEqualGUID(&((WAVEFORMATEXTENSIBLE *)f)->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));
  CHECK("polling: Initialize", IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, f, NULL));
  printf("polling: Initialize again: 0x%08lx\n", (unsigned long)IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, f, NULL));
  CHECK("polling: GetBufferSize", IAudioClient_GetBufferSize(ac, &size)); printf("polling: buffer %u frames\n", size);
  REFERENCE_TIME latency; CHECK("polling: GetStreamLatency", IAudioClient_GetStreamLatency(ac, &latency));
  UINT32 pad; CHECK("polling: GetCurrentPadding", IAudioClient_GetCurrentPadding(ac, &pad)); printf("polling: padding %u before Start\n", pad);
  IAudioRenderClient *rc; CHECK("polling: GetService IAudioRenderClient", IAudioClient_GetService(ac, &IID_IAudioRenderClient, (void **)&rc));
  IAudioClock *clock; CHECK("polling: GetService IAudioClock", IAudioClient_GetService(ac, &IID_IAudioClock, (void **)&clock));
  ISimpleAudioVolume *vol; CHECK("polling: GetService ISimpleAudioVolume", IAudioClient_GetService(ac, &IID_ISimpleAudioVolume, (void **)&vol));
  float level; CHECK("polling: GetMasterVolume", ISimpleAudioVolume_GetMasterVolume(vol, &level)); printf("polling: volume %.3f\n", level);
  UINT64 freq; CHECK("polling: GetFrequency", IAudioClock_GetFrequency(clock, &freq)); printf("polling: clock %llu a second\n", freq);
  BYTE *p; printf("polling: GetBuffer of more than the buffer: 0x%08lx\n", (unsigned long)IAudioRenderClient_GetBuffer(rc, size + 1, &p));
  UINT32 total = f->nSamplesPerSec, written = 0;
  CHECK("polling: GetBuffer (the whole buffer)", IAudioRenderClient_GetBuffer(rc, size, &p));
  tone(p, size, f, is_float, 440); written += size;
  CHECK("polling: ReleaseBuffer", IAudioRenderClient_ReleaseBuffer(rc, size, 0));
  CHECK("polling: Start", IAudioClient_Start(ac));
  printf("polling: Start again: 0x%08lx\n", (unsigned long)IAudioClient_Start(ac));
  while (written < total) {
    if (FAILED(IAudioClient_GetCurrentPadding(ac, &pad))) { printf("polling: GetCurrentPadding failed\n"); return 1; }
    UINT32 n = size - pad; if (n > total - written) n = total - written;
    if (!n) { Sleep(5); continue; }
    if (FAILED(IAudioRenderClient_GetBuffer(rc, n, &p))) { printf("polling: GetBuffer failed\n"); return 1; }
    tone(p, n, f, is_float, 440); written += n;
    if (FAILED(IAudioRenderClient_ReleaseBuffer(rc, n, 0))) { printf("polling: ReleaseBuffer failed\n"); return 1; }
  }
  for (int i = 0; i < 400; i++) { IAudioClient_GetCurrentPadding(ac, &pad); if (!pad) break; Sleep(5); }
  printf("polling: %u frames written, the padding %s\n", written, pad ? "not drained" : "drained");
  UINT64 pos, qpc; CHECK("polling: GetPosition", IAudioClock_GetPosition(clock, &pos, &qpc));
  printf("polling: position %s the frames written\n", pos == (UINT64)written * freq / f->nSamplesPerSec ? "is" : pos > (UINT64)written * freq / f->nSamplesPerSec ? "is past" : "is short of");
  CHECK("polling: Stop", IAudioClient_Stop(ac));
  printf("polling: Stop again: 0x%08lx\n", (unsigned long)IAudioClient_Stop(ac));
  CHECK("polling: Reset", IAudioClient_Reset(ac));
  CHECK("polling: GetPosition after Reset", IAudioClock_GetPosition(clock, &pos, NULL)); printf("polling: position %llu after Reset\n", pos);
  ISimpleAudioVolume_Release(vol); IAudioClock_Release(clock); IAudioRenderClient_Release(rc); IAudioClient_Release(ac); CoTaskMemFree(f);
  return 0;
}

// the second tone: 16-bit PCM at 44.1 kHz, which the engine converts; the event signalled each period
static int event_driven(IMMDevice *dev) {
  IAudioClient *ac; CHECK("event: Activate IAudioClient", IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&ac));
  WAVEFORMATEX f = {WAVE_FORMAT_PCM, 2, 44100, 44100 * 4, 4, 16, 0}; print_format("event: format", &f);
  WAVEFORMATEX *closest = NULL;
  HRESULT hr = IAudioClient_IsFormatSupported(ac, AUDCLNT_SHAREMODE_SHARED, &f, &closest);
  printf("event: IsFormatSupported: 0x%08lx, %s\n", (unsigned long)hr, closest ? "a closest format" : "no closest format");
  if (closest) CoTaskMemFree(closest);
  printf("event: SetEventHandle before Initialize: 0x%08lx\n", (unsigned long)IAudioClient_SetEventHandle(ac, NULL));
  DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
  CHECK("event: Initialize", IAudioClient_Initialize(ac, AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &f, NULL));
  UINT32 size; CHECK("event: GetBufferSize", IAudioClient_GetBufferSize(ac, &size)); printf("event: buffer %u frames\n", size);
  printf("event: Start without an event: 0x%08lx\n", (unsigned long)IAudioClient_Start(ac));
  HANDLE ev = CreateEventW(NULL, FALSE, FALSE, NULL);
  CHECK("event: SetEventHandle", IAudioClient_SetEventHandle(ac, ev));
  IAudioRenderClient *rc; CHECK("event: GetService IAudioRenderClient", IAudioClient_GetService(ac, &IID_IAudioRenderClient, (void **)&rc));
  IAudioClock *clock; CHECK("event: GetService IAudioClock", IAudioClient_GetService(ac, &IID_IAudioClock, (void **)&clock));
  UINT64 freq; CHECK("event: GetFrequency", IAudioClock_GetFrequency(clock, &freq)); printf("event: clock %llu a second\n", freq);
  UINT32 total = f.nSamplesPerSec, written = 0, timeouts = 0, pad; BYTE *p;
  CHECK("event: GetBuffer (the whole buffer)", IAudioRenderClient_GetBuffer(rc, size, &p));
  tone(p, size, &f, 0, 660); written += size;
  CHECK("event: ReleaseBuffer", IAudioRenderClient_ReleaseBuffer(rc, size, 0));
  CHECK("event: Start", IAudioClient_Start(ac));
  while (written < total) {
    if (WaitForSingleObject(ev, 2000) != WAIT_OBJECT_0) { timeouts++; if (timeouts > 3) break; continue; }
    if (FAILED(IAudioClient_GetCurrentPadding(ac, &pad))) { printf("event: GetCurrentPadding failed\n"); return 1; }
    UINT32 n = size - pad; if (n > total - written) n = total - written;
    if (!n) continue;
    if (FAILED(IAudioRenderClient_GetBuffer(rc, n, &p))) { printf("event: GetBuffer failed\n"); return 1; }
    tone(p, n, &f, 0, 660); written += n;
    if (FAILED(IAudioRenderClient_ReleaseBuffer(rc, n, 0))) { printf("event: ReleaseBuffer failed\n"); return 1; }
  }
  for (int i = 0; i < 400; i++) { IAudioClient_GetCurrentPadding(ac, &pad); if (!pad) break; if (WaitForSingleObject(ev, 2000) != WAIT_OBJECT_0) timeouts++; }
  printf("event: %u frames written, %u waits timed out, the padding %s\n", written, timeouts, pad ? "not drained" : "drained");
  UINT64 pos; CHECK("event: GetPosition", IAudioClock_GetPosition(clock, &pos, NULL));
  printf("event: position %s the frames written\n", pos == (UINT64)written * freq / f.nSamplesPerSec ? "is" : pos > (UINT64)written * freq / f.nSamplesPerSec ? "is past" : "is short of");
  CHECK("event: Stop", IAudioClient_Stop(ac));
  IAudioClock_Release(clock); IAudioRenderClient_Release(rc); IAudioClient_Release(ac); CloseHandle(ev);
  return 0;
}

// --threads: a tone's function on a thread of its own, the caller waiting for it to end
static IMMDevice *thread_dev;
static DWORD WINAPI polling_thread(void *arg) { (void)arg; CoInitializeEx(NULL, COINIT_MULTITHREADED); DWORD r = polling(thread_dev); CoUninitialize(); return r; }
static DWORD WINAPI event_thread(void *arg) { (void)arg; CoInitializeEx(NULL, COINIT_MULTITHREADED); DWORD r = event_driven(thread_dev); CoUninitialize(); return r; }
static int on_thread(LPTHREAD_START_ROUTINE fn) {
  HANDLE t = CreateThread(NULL, 0, fn, NULL, 0, NULL); DWORD r = 1;
  if (!t) { printf("CreateThread failed\n"); return 1; }
  WaitForSingleObject(t, INFINITE); GetExitCodeThread(t, &r); CloseHandle(t);
  return (int)r;
}

int main(int argc, char **argv) {
  int threads = argc > 1 && !strcmp(argv[1], "--threads");
  setvbuf(stdout, NULL, _IONBF, 0);
  CHECK("CoInitializeEx", CoInitializeEx(NULL, COINIT_MULTITHREADED));
  IMMDeviceEnumerator *en; CHECK("CoCreateInstance MMDeviceEnumerator", CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&en));
  IMMDeviceCollection *all; CHECK("EnumAudioEndpoints", IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &all));
  UINT count; CHECK("GetCount", IMMDeviceCollection_GetCount(all, &count)); printf("render endpoints: %s\n", count ? "at least one" : "none");   // Wine on PipeWire has two
  IMMDevice *dev; CHECK("GetDefaultAudioEndpoint", IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eConsole, &dev));
  DWORD state; CHECK("GetState", IMMDevice_GetState(dev, &state)); printf("state: %lu\n", state);
  LPWSTR id; CHECK("GetId", IMMDevice_GetId(dev, &id)); printf("id: %s\n", id && id[0] ? "a string" : "empty"); CoTaskMemFree(id);
  IMMDevice *first; CHECK("Item 0", IMMDeviceCollection_Item(all, 0, &first)); IMMDevice_Release(first); IMMDeviceCollection_Release(all);
  IMMEndpoint *ep; CHECK("QueryInterface IMMEndpoint", IMMDevice_QueryInterface(dev, &IID_IMMEndpoint, (void **)&ep));
  EDataFlow flow; CHECK("GetDataFlow", IMMEndpoint_GetDataFlow(ep, &flow)); printf("data flow: %d\n", flow); IMMEndpoint_Release(ep);
  IPropertyStore *props; CHECK("OpenPropertyStore", IMMDevice_OpenPropertyStore(dev, STGM_READ, &props));
  PROPVARIANT v; PropVariantInit(&v);
  CHECK("GetValue FriendlyName", IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &v));
  printf("friendly name: type %u, %s\n", v.vt, v.vt == VT_LPWSTR && v.pwszVal && v.pwszVal[0] ? "a string" : "empty");
  PropVariantClear(&v); IPropertyStore_Release(props);
  IAudioClient *ac; CHECK("Activate IAudioClient", IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&ac));
  WAVEFORMATEX *mix; CHECK("GetMixFormat", IAudioClient_GetMixFormat(ac, &mix)); print_format("mix format", mix); CoTaskMemFree(mix);
  REFERENCE_TIME def, min; CHECK("GetDevicePeriod", IAudioClient_GetDevicePeriod(ac, &def, &min)); printf("period: default %lld, minimum %lld (100 ns)\n", def, min);
  IAudioClient_Release(ac);
  thread_dev = dev;
  if (threads ? on_thread(polling_thread) || on_thread(event_thread) : polling(dev) || event_driven(dev)) return 1;
  IMMDevice_Release(dev); IMMDeviceEnumerator_Release(en); CoUninitialize();
  printf("done\n");
  return 0;
}
