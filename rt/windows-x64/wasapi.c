// SPDX-License-Identifier: GPL-2.0-or-later
// Windows Core Audio (MMDevAPI.dll, WASAPI) for 64-bit Windows titles: one render endpoint, shared mode only, on
// the runtime's mixer (rt/mixer.c: 48 kHz stereo float). FMOD Studio's and miniaudio's Windows outputs use it.
// The objects: the device enumerator (CoCreateInstance with CLSID_MMDeviceEnumerator, wic.c), a collection of the
// one device, the device (IMMDevice, IMMEndpoint), its property store (the friendly name, the engine's format), the
// audio client (IAudioClient, ...2, ...3) and its services: the render client, the clock, the session's volume
// (ISimpleAudioVolume), the stream's (IAudioStreamVolume), the session control.
// A stream is a mixer source. Its buffer is a ring of the frames the app released; the mixer takes them as it plays,
// converting 8 / 16 / 24 / 32-bit PCM or float, at any rate (AUTOCONVERTPCM: linearly interpolated) and up to 8
// channels, to its own format. The event of an event-driven stream is signalled every period the mixer plays (10 ms,
// whether the stream had frames or not), as Windows' engine does.
// Under a virtual clock (SW_CLOCK) the mixer plays only when the clock moves (mixer.h), so a thread that waits on a
// stream's event, with nothing else to wake it, waits until the clock reaches the stream's next period
// (rt_wait_device, called by rt_wait): as for a Sleep, that time passes at once before the first frame and on the
// thread that presents frames, and another thread waits for the clock to get there.
// What Wine answers is the oracle (fixtures/wasapi): its device periods, its buffer sizes (at least three periods),
// its error codes. No exclusive mode, no capture devices, no notifications of devices coming and going.
#include <strings.h>
#include "rt.h"
#include "mixer.h"

#define S_OK 0
#define S_FALSE 1
#define E_NOINTERFACE 0x80004002u
#define E_POINTER 0x80004003u
#define E_INVALIDARG 0x80070057u
#define E_NOTFOUND 0x80070490u
#define AUDCLNT_E_NOT_INITIALIZED 0x88890001u
#define AUDCLNT_E_ALREADY_INITIALIZED 0x88890002u
#define AUDCLNT_E_NOT_STOPPED 0x88890005u
#define AUDCLNT_E_BUFFER_TOO_LARGE 0x88890006u
#define AUDCLNT_E_OUT_OF_ORDER 0x88890007u
#define AUDCLNT_E_UNSUPPORTED_FORMAT 0x88890008u
#define AUDCLNT_E_INVALID_SIZE 0x88890009u
#define AUDCLNT_E_BUFFER_OPERATION_PENDING 0x8889000Bu
#define AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED 0x8889000Eu
#define AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED 0x88890013u
#define AUDCLNT_E_EVENTHANDLE_NOT_SET 0x88890014u
#define FLAG_EVENTCALLBACK 0x40000u
#define FLAG_AUTOCONVERTPCM 0x80000000u
#define FLAG_RATEADJUST 0x00100000u   // the stream has a sample rate of its own (SDL2 plays 44.1 kHz so), its channels are the mixer's
#define PERIOD 100000   // 100 ns: the engine's period, Wine's default (10 ms)
#define MIN_PERIOD 26666   // Wine's minimum
#define PERIOD_FRAMES (MIXER_RATE / 100)

static int guid_is(u64 p, const char *s) { // p: a GUID in guest memory; s: "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
  if (!p) return 0;
  unsigned v[11]; u8 want[16];
  if (sscanf(s, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]) != 11) return 0;
  memcpy(want, &v[0], 4); u16 b = (u16)v[1], c = (u16)v[2]; memcpy(want + 4, &b, 2); memcpy(want + 6, &c, 2);
  for (int i = 0; i < 8; i++) want[8 + i] = (u8)v[3 + i];
  return !memcmp((const void *)GP(p), want, 16);
}
static u32 guid_head(u64 p) { const u8 *g = (const u8 *)GP(p); return p ? (u32)(g[0] | g[1] << 8 | g[2] << 16 | (u32)g[3] << 24) : 0; }
#define IUNKNOWN "00000000-0000-0000-c000-000000000046"
#define CLSID_ENUMERATOR "bcde0395-e52f-467c-8e3d-c4579291692e"
#define IID_ENUMERATOR "a95664d2-9614-4f35-a746-de8db63617e6"
#define IID_COLLECTION "0bd7a1be-7a1a-44db-8397-cc5392387b5e"
#define IID_DEVICE "d666063f-1587-4e43-81f1-b948e807363f"
#define IID_ENDPOINT "1be09788-6894-4089-8586-9a2a6c265ac5"
#define IID_PROPSTORE "886d8eeb-8cf2-4446-8d02-cdba1dbdcf99"
#define IID_CLIENT "1cb9ad4c-dbfa-4c32-b178-c2f568a703b2"
#define IID_CLIENT2 "726778cd-f60a-4eda-82de-e47610cd78aa"
#define IID_CLIENT3 "7ed4ee07-8e67-4cd4-8c1a-2b7a5987ad42"
#define IID_RENDER "f294acfc-3146-4483-a7bf-addca7c260e2"
#define IID_CLOCK "cd63314f-3fba-4a1b-812c-ef96358728e7"
#define IID_SIMPLEVOLUME "87ce5498-68d6-44e5-9215-6da47ef883d8"
#define IID_STREAMVOLUME "93014887-242d-4068-8a15-cf5e93b90fe3"
#define IID_SESSION "f4b1a599-7266-4319-a8ca-e70acb11e8cd"
#define IID_SESSION2 "bfb7ff88-7239-4fc9-8fa2-07c950be9c6d"
#define IID_OPERATION "72a22d78-cde4-431d-b8cc-843a71199b6d"
#define SUBTYPE_PCM "00000001-0000-0010-8000-00aa00389b71"
#define SUBTYPE_FLOAT "00000003-0000-0010-8000-00aa00389b71"

// ---- ole32: the memory COM hands out (also in desktop.c on the EZ line: these are weak, so either links) ----
__attribute__((weak)) IMP(ole32, CoTaskMemAlloc) { RET((uptr)malloc(ARG(0) ? ARG(0) : 1)); }
__attribute__((weak)) IMP(ole32, CoTaskMemFree) { free((void *)GP(ARG(0))); }
__attribute__((weak)) IMP(ole32, CoTaskMemRealloc) { RET((uptr)realloc((void *)GP(ARG(0)), ARG(1) ? ARG(1) : 1)); }
// PROPVARIANT: its type at 0, its value at 8; strings and blobs are the callee's CoTaskMemAlloc
__attribute__((weak)) IMP(ole32, PropVariantClear) {
  u64 v = ARG(0); if (!v) { RET(S_OK); return; }
  u16 vt = M16(v);
  if (vt == 31 || vt == 30) free((void *)GP(M64(v + 8)));   // VT_LPWSTR, VT_LPSTR
  if (vt == 65) free((void *)GP(M64(v + 16)));              // VT_BLOB: size, then the bytes
  memset((void *)GP(v), 0, 24); RET(S_OK);
}
// avrt.dll: a thread's scheduling class for audio (FMOD and miniaudio ask for "Pro Audio"); nothing changes here
IMP(avrt, AvSetMmThreadCharacteristicsW) { if (ARG(1)) M32(ARG(1)) = 1; RET(0x100); }
IMP(avrt, AvSetMmThreadCharacteristicsA) { if (ARG(1)) M32(ARG(1)) = 1; RET(0x100); }
IMP(avrt, AvRevertMmThreadCharacteristics) { RET(1); }
IMP(avrt, AvSetMmThreadPriority) { RET(1); }

// ---- a stream: what the app releases, what the mixer has played ----
typedef struct Stream {
  int initialized, started, pending;   // pending: frames GetBuffer gave and ReleaseBuffer has not taken back
  u32 flags, channels, rate, bits, is_float, block, size;   // size: the buffer, in the stream's frames
  u8 *ring, *staging;                  // the buffer; what GetBuffer hands out (copied into the ring on release)
  u64 written; double read;            // frames released since Start / Reset; frames the mixer has played
  u64 event; Object *event_obj; u32 period_left;   // device frames to the next signal
  float volume, channel_volume[8]; int mute;
  struct Stream *next;
} Stream;
static Stream *streams;   // every initialized stream, the mixer's to walk (mixer_lock)

static float sample(const Stream *s, u64 frame, u32 ch) {
  const u8 *p = s->ring + (frame % s->size) * s->block + ch * (s->bits / 8);
  if (s->is_float) { float f; memcpy(&f, p, 4); return f; }
  if (s->bits == 8) return ((float)p[0] - 128.0f) / 128.0f;
  if (s->bits == 16) return (float)(s16)(p[0] | p[1] << 8) / 32768.0f;
  if (s->bits == 24) return (float)(s32)((u32)p[0] << 8 | (u32)p[1] << 16 | (u32)p[2] << 24) / 2147483648.0f;
  if (s->bits == 32) return (float)(s32)((u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24) / 2147483648.0f;
  return 0;
}
static void signal_event(Stream *s) {
  if (!s->event_obj) return;
  pthread_mutex_lock(&rt_wait_lock); s->event_obj->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock);
}
// the mixer's source (mixer.h): `n` frames of every started stream added into out, and the events of the periods played
static void mix(Cpu *c, float *out, u32 n, void *ctx) {
  (void)c; (void)ctx;
  for (Stream *s = streams; s; s = s->next) {
    if (!s->started) continue;
    // a channel's weight on the left and on the right: front left, right, centre, (LFE left out), then the others
    // alternately left and right
    float g[8][2]; float v = s->mute ? 0 : s->volume;
    for (u32 ch = 0; ch < s->channels && ch < 8; ch++) {
      float k = v * s->channel_volume[ch];
      if (s->channels == 1) { g[ch][0] = g[ch][1] = k; continue; }
      float side = ch < 2 ? 1.0f : 0.7071f; int left = ch == 0 || (ch >= 4 && !(ch & 1)), right = ch == 1 || (ch >= 4 && (ch & 1));
      if (ch == 2) left = right = 1;
      g[ch][0] = left ? k * side : 0; g[ch][1] = right ? k * side : 0;
    }
    double step = (double)s->rate / MIXER_RATE;
    for (u32 i = 0; i < n; i++) {
      u64 f0 = (u64)s->read;
      if (f0 < s->written) {
        u64 f1 = f0 + 1 < s->written ? f0 + 1 : f0; float t = (float)(s->read - (double)f0);
        for (u32 ch = 0; ch < s->channels && ch < 8; ch++) {
          float a = sample(s, f0, ch), x = t == 0 ? a : a + (sample(s, f1, ch) - a) * t;
          out[2 * i] += x * g[ch][0]; out[2 * i + 1] += x * g[ch][1];
        }
        s->read += step; if (s->read > (double)s->written) s->read = (double)s->written;
      }
      if (--s->period_left == 0) { s->period_left = PERIOD_FRAMES; signal_event(s); }
    }
  }
}
static void start_mixer(void) { static int added; if (!added) { added = 1; mixer_add_source(mix, 0); } mixer_start(); }
static u32 padding(const Stream *s) { return (u32)(s->written - (u64)s->read); }

// rt_wait's question under a virtual clock: is one of these objects a started stream's event? Then the time to that
// stream's next period, in microseconds: once the clock has moved that far the mixer has played it and signalled the
// event (rt_wait moves the clock there, or waits for it: docs/spec/sessions.md, Time). Otherwise winmm's answer for its
// wave streams' events, DirectSound's for its buffers' notifications, or 0.
u64 rt_wave_wait_us(Object *const *os, u32 n);   // winmm.c: a wave output stream's event
__attribute__((weak)) u64 rt_dsound_wait_us(Object *const *os, u32 n);   // dsound.c, in a build that has it: a buffer's notification
u64 rt_wait_device(Object *const *os, u32 n) {
  u32 frames = 0;
  pthread_mutex_lock(&mixer_lock);
  for (Stream *s = streams; s && !frames; s = s->next)
    for (u32 i = 0; i < n; i++) if (s->started && s->event_obj && s->event_obj == os[i]) { frames = s->period_left; break; }
  pthread_mutex_unlock(&mixer_lock);
  if (frames) return ((u64)frames * 1000000 + MIXER_RATE - 1) / MIXER_RATE;
  u64 us = rt_wave_wait_us(os, n);
  return us || !rt_dsound_wait_us ? us : rt_dsound_wait_us(os, n);
}

// ---- the objects: one structure for all of them ----
enum { K_ENUMERATOR, K_COLLECTION, K_DEVICE, K_ENDPOINT, K_PROPS, K_CLIENT, K_RENDER, K_CLOCK, K_SIMPLEVOLUME, K_STREAMVOLUME, K_SESSION, K_OPERATION, K_COUNT };
typedef struct Obj { u64 vtbl; u32 magic, refs, kind, count; Stream *s; struct Obj *owner; u64 result; } Obj;   // count: a collection's devices, an operation's HRESULT; result: its interface
#define OMAGIC 0x57415331u
static Obj *self(Cpu *c) { Obj *o = (Obj *)GP(ARG(0)); return ARG(0) && o->magic == OMAGIC ? o : 0; }
static const char *const UNKNOWN[] = {"QueryInterface", "AddRef", "Release"};
static u64 vt(const char *prefix, const char *const *names, unsigned n) {
  const char *all[40]; for (unsigned i = 0; i < 3; i++) all[i] = UNKNOWN[i]; for (unsigned i = 0; i < n; i++) all[3 + i] = names[i];
  return rt_com_vtable("mmdevapi", prefix, all, 3 + n);
}
#define N(a) (sizeof a / sizeof *a)
static Obj *make(u32 kind, Obj *owner) {
  static u64 vts[K_COUNT];
  static const char *const enumerator[] = {"EnumAudioEndpoints", "GetDefaultAudioEndpoint", "GetDevice", "RegisterEndpointNotificationCallback", "UnregisterEndpointNotificationCallback"};
  static const char *const collection[] = {"GetCount", "Item"};
  static const char *const device[] = {"Activate", "OpenPropertyStore", "GetId", "GetState"};
  static const char *const endpoint[] = {"GetDataFlow"};
  static const char *const props[] = {"GetCount", "GetAt", "GetValue", "SetValue", "Commit"};
  static const char *const client[] = {"Initialize", "GetBufferSize", "GetStreamLatency", "GetCurrentPadding", "IsFormatSupported", "GetMixFormat", "GetDevicePeriod", "Start", "Stop", "Reset", "SetEventHandle", "GetService",
                                       "IsOffloadCapable", "SetClientProperties", "GetBufferSizeLimits", "GetSharedModeEnginePeriod", "GetCurrentSharedModeEnginePeriod", "InitializeSharedAudioStream"};
  static const char *const render[] = {"GetBuffer", "ReleaseBuffer"};
  static const char *const clock[] = {"GetFrequency", "GetPosition", "GetCharacteristics"};
  static const char *const simple[] = {"SetMasterVolume", "GetMasterVolume", "SetMute", "GetMute"};
  static const char *const stream[] = {"GetChannelCount", "SetChannelVolume", "GetChannelVolume", "SetAllVolumes", "GetAllVolumes"};
  static const char *const session[] = {"GetState", "GetDisplayName", "SetDisplayName", "GetIconPath", "SetIconPath", "GetGroupingParam", "SetGroupingParam", "RegisterAudioSessionNotification", "UnregisterAudioSessionNotification",
                                        "GetSessionIdentifier", "GetSessionInstanceIdentifier", "GetProcessId", "IsSystemSoundsSession", "SetDuckingPreference"};
  static const char *const operation[] = {"GetActivateResult"};
  if (!vts[kind]) switch (kind) {
    case K_ENUMERATOR: vts[kind] = vt("Enumerator_", enumerator, N(enumerator)); break;
    case K_COLLECTION: vts[kind] = vt("Collection_", collection, N(collection)); break;
    case K_DEVICE: vts[kind] = vt("Device_", device, N(device)); break;
    case K_ENDPOINT: vts[kind] = vt("Endpoint_", endpoint, N(endpoint)); break;
    case K_PROPS: vts[kind] = vt("Props_", props, N(props)); break;
    case K_CLIENT: vts[kind] = vt("Client_", client, N(client)); break;
    case K_RENDER: vts[kind] = vt("Render_", render, N(render)); break;
    case K_CLOCK: vts[kind] = vt("Clock_", clock, N(clock)); break;
    case K_SIMPLEVOLUME: vts[kind] = vt("SimpleVolume_", simple, N(simple)); break;
    case K_STREAMVOLUME: vts[kind] = vt("StreamVolume_", stream, N(stream)); break;
    case K_SESSION: vts[kind] = vt("Session_", session, N(session)); break;
    case K_OPERATION: vts[kind] = vt("Operation_", operation, N(operation)); break;
  }
  Obj *o = calloc(1, sizeof *o); o->vtbl = vts[kind]; o->magic = OMAGIC; o->refs = 1; o->kind = kind; o->owner = owner;
  if (owner) { owner->refs++; o->s = owner->s; }
  return o;
}
static void drop(Obj *o) {
  if (!o || --o->refs) return;
  if (o->kind == K_CLIENT && o->s) {
    Stream *s = o->s;
    pthread_mutex_lock(&mixer_lock);
    for (Stream **p = &streams; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; }
    pthread_mutex_unlock(&mixer_lock);
    if (s->event_obj) { pthread_mutex_lock(&rt_wait_lock); if (--s->event_obj->refs == 0) free(s->event_obj); pthread_mutex_unlock(&rt_wait_lock); }
    free(s->ring); free(s->staging); free(s);
  }
  Obj *owner = o->owner, *made = o->kind == K_OPERATION ? (Obj *)GP(o->result) : 0; o->magic = 0; free(o);
  drop(owner); drop(made);
}
// what QueryInterface answers: each kind's own interfaces (and IUnknown); the device's IMMEndpoint is an object of its own
static int answers(u32 kind, u64 iid) {
  if (guid_is(iid, IUNKNOWN)) return 1;
  switch (kind) {
    case K_ENUMERATOR: return guid_is(iid, IID_ENUMERATOR);
    case K_COLLECTION: return guid_is(iid, IID_COLLECTION);
    case K_DEVICE: return guid_is(iid, IID_DEVICE);
    case K_ENDPOINT: return guid_is(iid, IID_ENDPOINT);
    case K_PROPS: return guid_is(iid, IID_PROPSTORE);
    case K_CLIENT: return guid_is(iid, IID_CLIENT) || guid_is(iid, IID_CLIENT2) || guid_is(iid, IID_CLIENT3);
    case K_RENDER: return guid_is(iid, IID_RENDER);
    case K_CLOCK: return guid_is(iid, IID_CLOCK);
    case K_SIMPLEVOLUME: return guid_is(iid, IID_SIMPLEVOLUME);
    case K_STREAMVOLUME: return guid_is(iid, IID_STREAMVOLUME);
    case K_SESSION: return guid_is(iid, IID_SESSION) || guid_is(iid, IID_SESSION2);
    case K_OPERATION: return guid_is(iid, IID_OPERATION);
  }
  return 0;
}
static void query(Cpu *c) {
  Obj *o = self(c); u64 ppv = ARG(2);
  if (!ppv) { RET(E_POINTER); return; }
  if (o && answers(o->kind, ARG(1))) { o->refs++; M64(ppv) = ARG(0); RET(S_OK); return; }
  if (o && o->kind == K_DEVICE && guid_is(ARG(1), IID_ENDPOINT)) { M64(ppv) = (uptr)make(K_ENDPOINT, 0); RET(S_OK); return; }
  if (o && rt_trace) rt_log("mmdevapi: QueryInterface of {%08x-...} on an object of kind %u: E_NOINTERFACE", guid_head(ARG(1)), o->kind);
  M64(ppv) = 0; RET(E_NOINTERFACE);
}
static void add_ref(Cpu *c) { Obj *o = self(c); RET(o ? ++o->refs : 0); }
static void release(Cpu *c) { Obj *o = self(c); if (!o) { RET(0); return; } u32 r = o->refs - 1; drop(o); RET(r); }
IMP(mmdevapi, Enumerator_QueryInterface) { query(c); }
IMP(mmdevapi, Enumerator_AddRef) { add_ref(c); }
IMP(mmdevapi, Enumerator_Release) { release(c); }
IMP(mmdevapi, Collection_QueryInterface) { query(c); }
IMP(mmdevapi, Collection_AddRef) { add_ref(c); }
IMP(mmdevapi, Collection_Release) { release(c); }
IMP(mmdevapi, Device_QueryInterface) { query(c); }
IMP(mmdevapi, Device_AddRef) { add_ref(c); }
IMP(mmdevapi, Device_Release) { release(c); }
IMP(mmdevapi, Endpoint_QueryInterface) { query(c); }
IMP(mmdevapi, Endpoint_AddRef) { add_ref(c); }
IMP(mmdevapi, Endpoint_Release) { release(c); }
IMP(mmdevapi, Props_QueryInterface) { query(c); }
IMP(mmdevapi, Props_AddRef) { add_ref(c); }
IMP(mmdevapi, Props_Release) { release(c); }
IMP(mmdevapi, Client_QueryInterface) { query(c); }
IMP(mmdevapi, Client_AddRef) { add_ref(c); }
IMP(mmdevapi, Client_Release) { release(c); }
IMP(mmdevapi, Render_QueryInterface) { query(c); }
IMP(mmdevapi, Render_AddRef) { add_ref(c); }
IMP(mmdevapi, Render_Release) { release(c); }
IMP(mmdevapi, Clock_QueryInterface) { query(c); }
IMP(mmdevapi, Clock_AddRef) { add_ref(c); }
IMP(mmdevapi, Clock_Release) { release(c); }
IMP(mmdevapi, SimpleVolume_QueryInterface) { query(c); }
IMP(mmdevapi, SimpleVolume_AddRef) { add_ref(c); }
IMP(mmdevapi, SimpleVolume_Release) { release(c); }
IMP(mmdevapi, StreamVolume_QueryInterface) { query(c); }
IMP(mmdevapi, StreamVolume_AddRef) { add_ref(c); }
IMP(mmdevapi, StreamVolume_Release) { release(c); }
IMP(mmdevapi, Session_QueryInterface) { query(c); }
IMP(mmdevapi, Session_AddRef) { add_ref(c); }
IMP(mmdevapi, Session_Release) { release(c); }
IMP(mmdevapi, Operation_QueryInterface) { query(c); }
IMP(mmdevapi, Operation_AddRef) { add_ref(c); }
IMP(mmdevapi, Operation_Release) { release(c); }

// ---- the enumerator and the one device ----
u64 rt_mmdevice_enumerator(void) { return (uptr)make(K_ENUMERATOR, 0); }   // wic.c's CoCreateInstance
static const char *const DEVICE_ID = "{0.0.0.00000000}.{70697363-6f00-4000-8000-000000000001}";
static const char *const DEVICE_NAME = "Speakers (PISCO)";
static u64 wide(const char *s) { size_t n = strlen(s); u16 *w = malloc(2 * (n + 1)); for (size_t i = 0; i <= n; i++) w[i] = (u8)s[i]; return (uptr)w; }
// EDataFlow: 0 render, 1 capture, 2 all
IMP(mmdevapi, Enumerator_EnumAudioEndpoints) { // (flow, state mask, &collection)
  if (!ARG(3)) { RET(E_POINTER); return; }
  u32 flow = (u32)ARG(1); if (flow > 2) { RET(E_INVALIDARG); return; }
  Obj *o = make(K_COLLECTION, 0); o->count = flow != 1 && (ARG(2) & 1) ? 1 : 0;   // DEVICE_STATE_ACTIVE
  M64(ARG(3)) = (uptr)o; RET(S_OK);
}
IMP(mmdevapi, Enumerator_GetDefaultAudioEndpoint) { // (flow, role, &device)
  if (!ARG(3)) { RET(E_POINTER); return; }
  if ((u32)ARG(1) != 0) { M64(ARG(3)) = 0; RET(E_NOTFOUND); return; }   // no capture device
  M64(ARG(3)) = (uptr)make(K_DEVICE, 0); RET(S_OK);
}
IMP(mmdevapi, Enumerator_GetDevice) { // (id, &device)
  if (!ARG(1) || !ARG(2)) { RET(E_POINTER); return; }
  char *id = rt_narrow(GWSTR(ARG(1))); int ours = !strcmp(id, DEVICE_ID); free(id);
  M64(ARG(2)) = ours ? (uptr)make(K_DEVICE, 0) : 0; RET(ours ? S_OK : E_NOTFOUND);
}
IMP(mmdevapi, Enumerator_RegisterEndpointNotificationCallback) { RET(ARG(1) ? S_OK : E_POINTER); }   // no device ever comes or goes
IMP(mmdevapi, Enumerator_UnregisterEndpointNotificationCallback) { RET(ARG(1) ? S_OK : E_POINTER); }
IMP(mmdevapi, Collection_GetCount) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = o->count; RET(S_OK); }
IMP(mmdevapi, Collection_Item) { // (index, &device)
  Obj *o = self(c); if (!o || !ARG(2)) { RET(E_POINTER); return; }
  if ((u32)ARG(1) >= o->count) { M64(ARG(2)) = 0; RET(E_INVALIDARG); return; }
  M64(ARG(2)) = (uptr)make(K_DEVICE, 0); RET(S_OK);
}
IMP(mmdevapi, Device_GetId) { if (!ARG(1)) { RET(E_POINTER); return; } M64(ARG(1)) = wide(DEVICE_ID); RET(S_OK); }
IMP(mmdevapi, Device_GetState) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 1; RET(S_OK); }   // DEVICE_STATE_ACTIVE
IMP(mmdevapi, Endpoint_GetDataFlow) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 0; RET(S_OK); }   // eRender
IMP(mmdevapi, Device_OpenPropertyStore) { if (!ARG(2)) { RET(E_POINTER); return; } M64(ARG(2)) = (uptr)make(K_PROPS, 0); RET(S_OK); }
static u64 client(void) {
  Obj *o = make(K_CLIENT, 0); Stream *s = calloc(1, sizeof *s); s->volume = 1; for (int i = 0; i < 8; i++) s->channel_volume[i] = 1;
  o->s = s; return (uptr)o;
}
IMP(mmdevapi, Device_Activate) { // (iid, context, params, &interface)
  if (!ARG(4)) { RET(E_POINTER); return; }
  if (guid_is(ARG(1), IID_CLIENT) || guid_is(ARG(1), IID_CLIENT2) || guid_is(ARG(1), IID_CLIENT3)) {
    M64(ARG(4)) = client(); RET(S_OK); return;
  }
  rt_log("mmdevapi: IMMDevice::Activate of {%08x-...}, an interface not answered here", guid_head(ARG(1)));
  M64(ARG(4)) = 0; RET(E_NOINTERFACE);
}
// ActivateAudioInterfaceAsync(device's path, iid, params, IActivateAudioInterfaceCompletionHandler *, &operation), which
// mmdevapi.dll exports by its ordinal too: the path is a device's id, or the GUID of a class of devices for its default one
// (DEVINTERFACE_AUDIO_RENDER). Windows calls ActivateCompleted (slot 3) from a thread of its own; here it is called before
// this returns, with the operation already stored
IMP(mmdevapi, ActivateAudioInterfaceAsync) {
  u64 path = ARG(0), iid = ARG(1), handler = ARG(3), out = ARG(4); if (!path || !iid || !handler || !out) { RET(E_POINTER); return; }
  char *n = rt_narrow(GWSTR(path)); int ours = !strcasecmp(n, "{e6327cad-dcec-4949-ae8a-991e976a79d2}") || strstr(n, DEVICE_ID) != 0; free(n);
  Obj *op = make(K_OPERATION, 0); op->count = E_NOTFOUND;
  if (ours) {
    if (guid_is(iid, IID_CLIENT) || guid_is(iid, IID_CLIENT2) || guid_is(iid, IID_CLIENT3)) { op->result = client(); op->count = S_OK; }
    else { rt_log("mmdevapi: ActivateAudioInterfaceAsync of {%08x-...}, an interface not answered here", guid_head(iid)); op->count = E_NOINTERFACE; }
  }
  M64(out) = (uptr)op; op->refs++;
  rt_guest_call(c, M64(M64(handler) + 24), handler, (uptr)op, 0, 0);
  drop(op); RET(S_OK);
}
ALIAS(mmdevapi, "#17", ActivateAudioInterfaceAsync, -1);
IMP(mmdevapi, Operation_GetActivateResult) { // (&HRESULT, &interface)
  Obj *o = self(c); if (!o || !ARG(1) || !ARG(2)) { RET(E_POINTER); return; }
  M32(ARG(1)) = o->count; M64(ARG(2)) = o->result; if (o->result) ((Obj *)GP(o->result))->refs++; RET(S_OK);
}

// ---- the property store: the device's names and the engine's format ----
// the mix format, WAVEFORMATEXTENSIBLE (40 bytes): 48 kHz, two channels, 32-bit float, front left and right
static void mix_format(u64 f) {
  M16(f) = 0xFFFE; M16(f + 2) = 2; M32(f + 4) = MIXER_RATE; M32(f + 8) = MIXER_RATE * 8; M16(f + 12) = 8; M16(f + 14) = 32; M16(f + 16) = 22;
  M16(f + 18) = 32; M32(f + 20) = 3;
  static const u8 sub[16] = {3, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}; memcpy((void *)GP(f + 24), sub, 16);
}
static int key_is(u64 k, const char *fmtid, u32 pid) { return guid_is(k, fmtid) && M32(k + 16) == pid; }
#define DEVICE_KEYS "a45c254e-df1c-4efd-8020-67d146a850e0"           // PKEY_Device_*: 14 the friendly name, 2 the description
#define INTERFACE_KEYS "026e516e-b814-414b-83cd-856d6fef4822"        // PKEY_DeviceInterface_FriendlyName: 2
#define ENDPOINT_KEYS "1da5d803-d492-4edd-8c23-e0c0ffee7f0e"         // PKEY_AudioEndpoint_*: 0 form factor, 3 speakers, 4 GUID
#define ENGINE_KEYS "f19f064d-082c-4e27-bc73-6882a1bb8e4c"           // PKEY_AudioEngine_DeviceFormat: 0
IMP(mmdevapi, Props_GetCount) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 0; RET(S_OK); }
IMP(mmdevapi, Props_GetAt) { RET(E_INVALIDARG); }
IMP(mmdevapi, Props_GetValue) { // (key, &PROPVARIANT)
  u64 k = ARG(1), v = ARG(2); if (!k || !v) { RET(E_POINTER); return; }
  memset((void *)GP(v), 0, 24);
  if (key_is(k, DEVICE_KEYS, 14) || key_is(k, INTERFACE_KEYS, 2) || key_is(k, DEVICE_KEYS, 2)) { M16(v) = 31; M64(v + 8) = wide(key_is(k, DEVICE_KEYS, 14) ? DEVICE_NAME : key_is(k, DEVICE_KEYS, 2) ? "Speakers" : "PISCO"); }
  else if (key_is(k, ENDPOINT_KEYS, 0)) { M16(v) = 19; M32(v + 8) = 1; }   // VT_UI4: Speakers
  else if (key_is(k, ENDPOINT_KEYS, 3)) { M16(v) = 19; M32(v + 8) = 3; }   // front left and right
  else if (key_is(k, ENDPOINT_KEYS, 4)) { M16(v) = 31; M64(v + 8) = wide("{70697363-6f00-4000-8000-000000000001}"); }
  else if (key_is(k, ENGINE_KEYS, 0)) { u64 f = (uptr)malloc(40); mix_format(f); M16(v) = 65; M32(v + 8) = 40; M64(v + 16) = f; }   // VT_BLOB
  else if (rt_trace) rt_log("mmdevapi: property {%08x-...},%u not known: VT_EMPTY", guid_head(k), M32(k + 16));
  RET(S_OK);
}
IMP(mmdevapi, Props_SetValue) { RET(0x80030005u); }   // STG_E_ACCESSDENIED: opened for reading
IMP(mmdevapi, Props_Commit) { RET(S_OK); }

// ---- the audio client ----
// a format the engine plays (PCM 8 to 32 bits or float, 1 to 8 channels): its fields into s (when s is not 0), 1
static int format(u64 f, Stream *s) {
  u16 tag = M16(f), ch = M16(f + 2), bits = M16(f + 14), block = M16(f + 12); u32 rate = M32(f + 4); int fl;
  if (tag == 0xFFFE) { if (M16(f + 16) < 22) return 0; fl = guid_is(f + 24, SUBTYPE_FLOAT); if (!fl && !guid_is(f + 24, SUBTYPE_PCM)) return 0; }
  else if (tag == 1 || tag == 3) fl = tag == 3; else return 0;
  if (!ch || ch > 8 || !rate || rate > 384000 || block != ch * bits / 8) return 0;
  if (fl ? bits != 32 : bits != 8 && bits != 16 && bits != 24 && bits != 32) return 0;
  if (s) { s->channels = ch; s->rate = rate; s->bits = bits; s->is_float = fl; s->block = block; }
  return 1;
}
static int is_mix(u64 f) { Stream t; return format(f, &t) && t.is_float && t.rate == MIXER_RATE && t.channels == 2; }
static Stream *stream(Cpu *c) { Obj *o = self(c); return o ? o->s : 0; }
static u32 init(Stream *s, u32 mode, u32 flags, s64 duration, u64 f) {
  if (!s || !f) return E_POINTER;
  if (s->initialized) return AUDCLNT_E_ALREADY_INITIALIZED;
  if (mode != 0) return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;   // no exclusive mode
  Stream t; if (!format(f, &t) || (t.rate != MIXER_RATE && !(flags & (FLAG_AUTOCONVERTPCM | FLAG_RATEADJUST))) || (t.channels != 2 && !(flags & FLAG_AUTOCONVERTPCM))) return AUDCLNT_E_UNSUPPORTED_FORMAT;
  if (duration < 3 * PERIOD) duration = 3 * PERIOD;   // as Wine: at least three periods
  pthread_mutex_lock(&mixer_lock);
  s->channels = t.channels; s->rate = t.rate; s->bits = t.bits; s->is_float = t.is_float; s->block = t.block; s->flags = flags;
  s->size = (u32)(((u64)duration * s->rate + 5000000) / 10000000);
  s->ring = calloc(s->size, s->block); s->staging = calloc(s->size, s->block);
  s->period_left = PERIOD_FRAMES; s->initialized = 1;
  s->next = streams; streams = s;
  pthread_mutex_unlock(&mixer_lock);
  if (rt_trace) rt_log("mmdevapi: a stream of %u Hz, %u channels, %u bits%s, %u frames%s", s->rate, s->channels, s->bits, s->is_float ? " float" : "", s->size, flags & FLAG_EVENTCALLBACK ? ", event-driven" : "");
  return S_OK;
}
IMP(mmdevapi, Client_Initialize) { RET(init(stream(c), (u32)ARG(1), (u32)ARG(2), (s64)ARG(3), ARG(5))); }   // (mode, flags, duration, periodicity, format, session)
IMP(mmdevapi, Client_InitializeSharedAudioStream) { RET(init(stream(c), 0, (u32)ARG(1), 0, ARG(3))); }   // (flags, period frames, format, session)
IMP(mmdevapi, Client_GetBufferSize) {
  Stream *s = stream(c); if (!s || !ARG(1)) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  M32(ARG(1)) = s->size; RET(S_OK);
}
IMP(mmdevapi, Client_GetStreamLatency) {
  Stream *s = stream(c); if (!s || !ARG(1)) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  M64(ARG(1)) = PERIOD; RET(S_OK);
}
IMP(mmdevapi, Client_GetCurrentPadding) {
  Stream *s = stream(c); if (!s || !ARG(1)) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  pthread_mutex_lock(&mixer_lock); u32 p = padding(s); pthread_mutex_unlock(&mixer_lock);
  M32(ARG(1)) = p;
  if (p == s->size) rt_clock_polled();   // an app that polls a full buffer in a loop: a virtual clock moves on
  RET(S_OK);
}
IMP(mmdevapi, Client_IsFormatSupported) { // (mode, format, &closest)
  u32 mode = (u32)ARG(1); u64 f = ARG(2), closest = ARG(3);
  if (!f || (mode == 0 && !closest)) { RET(E_POINTER); return; }
  if (closest) M64(closest) = 0;
  if (mode != 0 || !format(f, 0)) { RET(AUDCLNT_E_UNSUPPORTED_FORMAT); return; }
  if (is_mix(f)) { RET(S_OK); return; }
  u64 m = (uptr)malloc(40); mix_format(m); M64(closest) = m; RET(S_FALSE);   // as Wine: the mix format is closest
}
IMP(mmdevapi, Client_GetMixFormat) { if (!ARG(1)) { RET(E_POINTER); return; } u64 f = (uptr)malloc(40); mix_format(f); M64(ARG(1)) = f; RET(S_OK); }
IMP(mmdevapi, Client_GetDevicePeriod) { if (!ARG(1) && !ARG(2)) { RET(E_POINTER); return; } if (ARG(1)) M64(ARG(1)) = PERIOD; if (ARG(2)) M64(ARG(2)) = MIN_PERIOD; RET(S_OK); }
IMP(mmdevapi, Client_Start) {
  Stream *s = stream(c); if (!s) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  if ((s->flags & FLAG_EVENTCALLBACK) && !s->event_obj) { RET(AUDCLNT_E_EVENTHANDLE_NOT_SET); return; }
  if (s->started) { RET(AUDCLNT_E_NOT_STOPPED); return; }
  start_mixer();
  pthread_mutex_lock(&mixer_lock); s->started = 1; pthread_mutex_unlock(&mixer_lock);
  RET(S_OK);
}
IMP(mmdevapi, Client_Stop) {
  Stream *s = stream(c); if (!s) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  if (!s->started) { RET(S_FALSE); return; }
  pthread_mutex_lock(&mixer_lock); s->started = 0; pthread_mutex_unlock(&mixer_lock);
  RET(S_OK);
}
IMP(mmdevapi, Client_Reset) { // what was released and not played is dropped; the position goes back to 0
  Stream *s = stream(c); if (!s) { RET(E_POINTER); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  if (s->started) { RET(AUDCLNT_E_NOT_STOPPED); return; }
  if (s->pending) { RET(AUDCLNT_E_BUFFER_OPERATION_PENDING); return; }
  pthread_mutex_lock(&mixer_lock); s->written = 0; s->read = 0; pthread_mutex_unlock(&mixer_lock);
  RET(S_OK);
}
IMP(mmdevapi, Client_SetEventHandle) {
  Stream *s = stream(c); if (!s) { RET(E_POINTER); return; }
  Object *ev = rt_handle_get(ARG(1));
  if (!ARG(1)) { RET(E_INVALIDARG); return; }
  if (!s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  if (!(s->flags & FLAG_EVENTCALLBACK)) { RET(AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED); return; }
  if (!ev || ev->type != OBJ_EVENT) { RET(E_INVALIDARG); return; }
  pthread_mutex_lock(&rt_wait_lock); ev->refs++; Object *old = s->event_obj; if (old && --old->refs == 0) free(old); pthread_mutex_unlock(&rt_wait_lock);
  pthread_mutex_lock(&mixer_lock); s->event = ARG(1); s->event_obj = ev; pthread_mutex_unlock(&mixer_lock);
  RET(S_OK);
}
IMP(mmdevapi, Client_GetService) { // (iid, &service)
  Obj *o = self(c); u64 iid = ARG(1), ppv = ARG(2);
  if (!o || !ppv) { RET(E_POINTER); return; }
  M64(ppv) = 0;
  if (!o->s->initialized) { RET(AUDCLNT_E_NOT_INITIALIZED); return; }
  u32 kind = guid_is(iid, IID_RENDER) ? K_RENDER : guid_is(iid, IID_CLOCK) ? K_CLOCK : guid_is(iid, IID_SIMPLEVOLUME) ? K_SIMPLEVOLUME
           : guid_is(iid, IID_STREAMVOLUME) ? K_STREAMVOLUME : guid_is(iid, IID_SESSION) || guid_is(iid, IID_SESSION2) ? K_SESSION : K_COUNT;
  if (kind == K_COUNT) { rt_log("mmdevapi: IAudioClient::GetService of {%08x-...}, a service not answered here", guid_head(iid)); RET(E_NOINTERFACE); return; }
  M64(ppv) = (uptr)make(kind, o); RET(S_OK);
}
IMP(mmdevapi, Client_IsOffloadCapable) { if (!ARG(2)) { RET(E_POINTER); return; } M32(ARG(2)) = 0; RET(S_OK); }
IMP(mmdevapi, Client_SetClientProperties) { RET(ARG(1) ? S_OK : E_POINTER); }
IMP(mmdevapi, Client_GetBufferSizeLimits) { // (format, event-driven, &min, &max): 100 ns
  if (!ARG(1) || !ARG(3) || !ARG(4)) { RET(E_POINTER); return; }
  M64(ARG(3)) = 3 * PERIOD; M64(ARG(4)) = 20000000; RET(S_OK);
}
IMP(mmdevapi, Client_GetSharedModeEnginePeriod) { // (format, &default, &fundamental, &min, &max): frames
  u32 frames = ARG(1) ? M32(ARG(1) + 4) / 100 : PERIOD_FRAMES;
  for (int i = 2; i <= 5; i++) if (ARG(i)) M32(ARG(i)) = frames;
  RET(S_OK);
}
IMP(mmdevapi, Client_GetCurrentSharedModeEnginePeriod) { // (&format, &period)
  if (!ARG(1) || !ARG(2)) { RET(E_POINTER); return; }
  u64 f = (uptr)malloc(40); mix_format(f); M64(ARG(1)) = f; M32(ARG(2)) = PERIOD_FRAMES; RET(S_OK);
}

// ---- the render client ----
IMP(mmdevapi, Render_GetBuffer) { // (frames, &data)
  Obj *o = self(c); u32 n = (u32)ARG(1); u64 pp = ARG(2);
  if (!o || !pp) { RET(E_POINTER); return; }
  Stream *s = o->s; M64(pp) = 0;
  if (s->pending) { RET(AUDCLNT_E_OUT_OF_ORDER); return; }
  pthread_mutex_lock(&mixer_lock); u32 free_frames = s->size - padding(s); pthread_mutex_unlock(&mixer_lock);
  if (n > free_frames) { RET(AUDCLNT_E_BUFFER_TOO_LARGE); return; }
  s->pending = (int)n;
  if (n) M64(pp) = (uptr)s->staging;
  RET(S_OK);
}
IMP(mmdevapi, Render_ReleaseBuffer) { // (frames, flags: 2 silent)
  Obj *o = self(c); u32 n = (u32)ARG(1), flags = (u32)ARG(2);
  if (!o) { RET(E_POINTER); return; }
  Stream *s = o->s;
  if (!n) { s->pending = 0; RET(S_OK); return; }
  if (!s->pending) { RET(AUDCLNT_E_OUT_OF_ORDER); return; }
  if (n > (u32)s->pending) { RET(AUDCLNT_E_INVALID_SIZE); return; }
  if (flags & 2) { if (s->bits == 8 && !s->is_float) memset(s->staging, 128, (size_t)n * s->block); else memset(s->staging, 0, (size_t)n * s->block); }
  pthread_mutex_lock(&mixer_lock);
  u32 at = (u32)(s->written % s->size), first = s->size - at < n ? s->size - at : n;
  memcpy(s->ring + (size_t)at * s->block, s->staging, (size_t)first * s->block);
  memcpy(s->ring, s->staging + (size_t)first * s->block, (size_t)(n - first) * s->block);
  s->written += n; s->pending = 0;
  pthread_mutex_unlock(&mixer_lock);
  RET(S_OK);
}

// ---- the clock: in shared mode its unit is the stream's byte (Wine, Windows) ----
IMP(mmdevapi, Clock_GetFrequency) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } M64(ARG(1)) = (u64)o->s->rate * o->s->block; RET(S_OK); }
IMP(mmdevapi, Clock_GetPosition) { // (&position, &performance counter in 100 ns)
  Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; }
  pthread_mutex_lock(&mixer_lock); u64 played = (u64)o->s->read; pthread_mutex_unlock(&mixer_lock);
  M64(ARG(1)) = played * o->s->block;
  if (ARG(2)) M64(ARG(2)) = rt_uptime_us() * 10;
  RET(S_OK);
}
IMP(mmdevapi, Clock_GetCharacteristics) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 1; RET(S_OK); }   // AUDIOCLOCK_CHARACTERISTIC_FIXED_FREQ

// ---- volumes: the session's, the stream's channels ----
IMP(mmdevapi, SimpleVolume_SetMasterVolume) { Obj *o = self(c); float v = X[1].ps[0]; if (!o) { RET(E_POINTER); return; } if (v < 0 || v > 1) { RET(E_INVALIDARG); return; } o->s->volume = v; RET(S_OK); }
IMP(mmdevapi, SimpleVolume_GetMasterVolume) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } MF32(ARG(1)) = o->s->volume; RET(S_OK); }
IMP(mmdevapi, SimpleVolume_SetMute) { Obj *o = self(c); if (!o) { RET(E_POINTER); return; } o->s->mute = (u32)ARG(1) != 0; RET(S_OK); }
IMP(mmdevapi, SimpleVolume_GetMute) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = (u32)o->s->mute; RET(S_OK); }
IMP(mmdevapi, StreamVolume_GetChannelCount) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = o->s->channels; RET(S_OK); }
IMP(mmdevapi, StreamVolume_SetChannelVolume) { // (index, level)
  Obj *o = self(c); u32 i = (u32)ARG(1); float v = X[2].ps[0];
  if (!o) { RET(E_POINTER); return; } if (i >= o->s->channels || i >= 8 || v < 0 || v > 1) { RET(E_INVALIDARG); return; }
  o->s->channel_volume[i] = v; RET(S_OK);
}
IMP(mmdevapi, StreamVolume_GetChannelVolume) {
  Obj *o = self(c); u32 i = (u32)ARG(1); if (!o || !ARG(2)) { RET(E_POINTER); return; }
  if (i >= o->s->channels || i >= 8) { RET(E_INVALIDARG); return; } MF32(ARG(2)) = o->s->channel_volume[i]; RET(S_OK);
}
IMP(mmdevapi, StreamVolume_SetAllVolumes) { // (count, levels)
  Obj *o = self(c); u32 n = (u32)ARG(1); if (!o || !ARG(2)) { RET(E_POINTER); return; }
  if (n != o->s->channels) { RET(E_INVALIDARG); return; }
  for (u32 i = 0; i < n && i < 8; i++) o->s->channel_volume[i] = MF32(ARG(2) + 4 * i);
  RET(S_OK);
}
IMP(mmdevapi, StreamVolume_GetAllVolumes) {
  Obj *o = self(c); u32 n = (u32)ARG(1); if (!o || !ARG(2)) { RET(E_POINTER); return; }
  if (n != o->s->channels) { RET(E_INVALIDARG); return; }
  for (u32 i = 0; i < n && i < 8; i++) MF32(ARG(2) + 4 * i) = o->s->channel_volume[i];
  RET(S_OK);
}

// ---- the session: one, active while a stream plays; its notifications never come ----
IMP(mmdevapi, Session_GetState) { Obj *o = self(c); if (!o || !ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = o->s->started ? 1 : 0; RET(S_OK); }   // AudioSessionStateActive / Inactive
static void empty_string(Cpu *c) { if (!ARG(1)) { RET(E_POINTER); return; } M64(ARG(1)) = wide(""); RET(S_OK); }
IMP(mmdevapi, Session_GetDisplayName) { empty_string(c); }
IMP(mmdevapi, Session_SetDisplayName) { RET(S_OK); }
IMP(mmdevapi, Session_GetIconPath) { empty_string(c); }
IMP(mmdevapi, Session_SetIconPath) { RET(S_OK); }
IMP(mmdevapi, Session_GetGroupingParam) { if (!ARG(1)) { RET(E_POINTER); return; } memset((void *)GP(ARG(1)), 0, 16); RET(S_OK); }
IMP(mmdevapi, Session_SetGroupingParam) { RET(S_OK); }
IMP(mmdevapi, Session_RegisterAudioSessionNotification) { RET(ARG(1) ? S_OK : E_POINTER); }
IMP(mmdevapi, Session_UnregisterAudioSessionNotification) { RET(ARG(1) ? S_OK : E_POINTER); }
IMP(mmdevapi, Session_GetSessionIdentifier) { empty_string(c); }
IMP(mmdevapi, Session_GetSessionInstanceIdentifier) { empty_string(c); }
IMP(mmdevapi, Session_GetProcessId) { if (!ARG(1)) { RET(E_POINTER); return; } M32(ARG(1)) = 4; RET(S_OK); }
IMP(mmdevapi, Session_IsSystemSoundsSession) { RET(S_FALSE); }
IMP(mmdevapi, Session_SetDuckingPreference) { RET(S_OK); }
