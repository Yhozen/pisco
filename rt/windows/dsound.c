// SPDX-License-Identifier: GPL-2.0-or-later
// DirectSound (7 and 8) for Windows desktop apps: one device, the runtime's one sound output (mixer.c), and sound
// buffers in guest memory that the mixer plays. An app (Miles Sound System, FMOD Ex, Bink: each mixes its own voices
// into one looping buffer) writes into a buffer between Lock and Unlock and reads where playback is with
// GetCurrentPosition; the mixer moves the play position as it takes frames (48 kHz, with a virtual clock as the
// app's clock moves), so the positions an app sees follow what was really mixed. Every buffer is mixed in software:
// no hardware buffers, no effects (nor EAX's property sets), no
// capture device (DirectSoundCaptureCreate says there is no driver, the enumerations list none).
// Formats: PCM of 8, 16, 24 or 32 bits or 32-bit float, as WAVEFORMATEX or WAVEFORMATEXTENSIBLE, 1 to 8 channels,
// at any rate from 100 Hz to 200 kHz (resampled linearly to 48 kHz). A buffer made with DSBCAPS_CTRLPOSITIONNOTIFY
// answers IDirectSoundNotify: its events are set when the play position passes their offsets (DSBPN_OFFSETSTOP's
// when it stops), at the end of the block the mixer was making.
// 3D sound (DSBCAPS_CTRL3D: IDirectSound3DBuffer, and the primary buffer's IDirectSound3DListener) is mixed as well:
// each buffer's loudness by its distance and its cone, its two channels by its side of the listener, its rate by the
// Doppler effect (space(), below).
#include <math.h>
#include "com.h"
#include "../mixer.h"
#include "dsound_layout.gen.h"

#define DS_OK 0u
#define E_NOINTERFACE 0x80004002u
#define E_POINTER 0x80004003u
#define DSERR_INVALIDPARAM 0x80070057u
#define DSERR_BADFORMAT 0x88780064u
#define DSERR_UNSUPPORTED 0x80004001u
#define DSERR_INVALIDCALL 0x88780032u
#define DSERR_CONTROLUNAVAIL 0x8878001Eu
#define DSERR_NODRIVER 0x88780078u
#define CLASS_E_NOAGGREGATION 0x80040110u
#define IID_IUnknown_text "00000000-0000-0000-c000-000000000046"
#define IID_IDirectSound_text "279afa83-4981-11ce-a521-0020af0be560"
#define IID_IDirectSound8_text "c50a7e93-f395-4834-9ef6-7fa99de50966"
#define IID_IDirectSoundBuffer_text "279afa85-4981-11ce-a521-0020af0be560"
#define IID_IDirectSoundBuffer8_text "6825a449-7524-4d82-920f-50e36ab3ab1e"
#define IID_IDirectSound3DBuffer_text "279afa86-4981-11ce-a521-0020af0be560"
#define IID_IDirectSound3DListener_text "279afa84-4981-11ce-a521-0020af0be560"
#define IID_IDirectSoundNotify_text "b0210783-89cd-11d0-af08-00a0c925cd16"
enum { DSBCAPS_PRIMARYBUFFER = 1, DSBCAPS_STATIC = 2, DSBCAPS_LOCHARDWARE = 4, DSBCAPS_LOCSOFTWARE = 8, DSBCAPS_CTRL3D = 0x10, DSBCAPS_CTRLFREQUENCY = 0x20,
       DSBCAPS_CTRLPAN = 0x40, DSBCAPS_CTRLVOLUME = 0x80, DSBCAPS_CTRLPOSITIONNOTIFY = 0x100, DSBCAPS_CTRLFX = 0x200 };
enum { DSBPLAY_LOOPING = 1, DSBSTATUS_PLAYING = 1, DSBSTATUS_LOOPING = 4, DSBLOCK_FROMWRITECURSOR = 1, DSBLOCK_ENTIREBUFFER = 2 };
#define DSBPN_OFFSETSTOP 0xFFFFFFFFu
// The methods of DirectSound 8's interfaces answer for the older ones as well (theirs are the first slots), under the
// older names: IMP(dsound, IDirectSound_*) and IMP(dsound, IDirectSoundBuffer_*)
static const ComInterface device_interface = {"IDirectSound", "", IDirectSound8_methods, 12};
static const ComInterface buffer_interface = {"IDirectSoundBuffer", "", IDirectSoundBuffer8_methods, 24};

typedef struct { gptr vtable; s32 refs; u32 coop, hwnd; } Device;
typedef struct { u32 offset; Object *event; } Notify;
// DS3DBUFFER and DS3DLISTENER, as the app hands them over (64 bytes each)
typedef struct { u32 size; float pos[3], vel[3]; u32 cone_in, cone_out; float cone_dir[3]; s32 cone_volume; float min, max; u32 mode; } Space;
typedef struct { u32 size; float pos[3], vel[3], front[3], top[3], distance, rolloff, doppler; } Listener;
_Static_assert(sizeof(Space) == 64 && sizeof(Listener) == 64, "DS3DBUFFER and DS3DLISTENER");
typedef struct Buffer {
  gptr vtable; s32 refs;
  int primary;
  u32 flags, bytes; u8 *data;             // a secondary buffer's bytes (guest memory: Lock hands out pointers into them)
  u16 channels, bits; u32 rate, block;    // its format (WAVEFORMATEX); block: bytes a frame
  int is_float;
  s32 volume, pan; u32 freq;              // hundredths of a decibel, -10000 left .. 10000 right, frames a second
  int playing, looping;
  double pos;                             // the play position, in frames
  Notify *notify; u32 notify_count;       // IDirectSoundNotify's positions, in the order given
  gptr notify_obj;                        // the IDirectSoundNotify object, made once
  gptr space_obj; Space space, space_set;  // DSBCAPS_CTRL3D: its 3D object, made once; what is mixed, and what was set (deferred settings wait there)
  struct Buffer *next;
} Buffer;
typedef struct { gptr vtable; s32 refs; Buffer *buffer; } NotifyObj;
static Buffer *buffers;                   // the secondary buffers, for the mixer (mixer_lock)
static struct { u16 channels, bits; u32 rate; } primary_format = {2, 16, 22050};   // DirectSound's default primary format

// ---- 3D: the listener (one, the primary buffer's) and what a buffer sounds like from there ----
static Listener listener = {64, {0}, {0}, {0, 0, 1}, {0, 1, 0}, 1, 1, 1}, listener_set = {64, {0}, {0}, {0, 0, 1}, {0, 1, 0}, 1, 1, 1};
static const Space space_default = {64, {0}, {0}, 360, 360, {0, 0, 1}, 0, 1.0f, 1e9f, 0};
static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
// The two channels' gains and the rate's factor, from DirectSound's documentation: up to the least distance a sound is
// at its own loudness, past it that falls as the distance grows (by half for each doubling, times the rolloff factor),
// and past the greatest distance no further; outside its outer cone it is quieter by the outside volume, between the
// cones in between; its rate rises as source and listener approach (sound at 343 metres a second). How much the far
// ear hears is the one thing not documented: here the near ear hears all of it and the far one down to a tenth.
static void space(const Buffer *b, float *left, float *right, double *rate) {
  const Space *s = &b->space; const Listener *l = &listener; float d[3], v[3], gain = 1.0f;
  *left = *right = 1.0f; *rate = 1.0;
  if (s->mode == 2) return;   // DS3DMODE_DISABLE
  int head = s->mode == 1;    // DS3DMODE_HEADRELATIVE: the place is from the listener already
  for (int i = 0; i < 3; i++) { d[i] = s->pos[i] - (head ? 0 : l->pos[i]); v[i] = s->vel[i] - (head ? 0 : l->vel[i]); }
  float dist = sqrtf(dot3(d, d)), at = dist > s->max ? s->max : dist;
  if (at > s->min && s->min > 0) gain = s->min / (s->min + l->rolloff * (at - s->min));
  if (dist > 1e-6f) {
    if (s->cone_in < 360) {
      float n = sqrtf(dot3(s->cone_dir, s->cone_dir)), angle = n > 0 ? 2.0f * acosf(fmaxf(-1.0f, fminf(1.0f, -dot3(d, s->cone_dir) / (dist * n)))) * 57.29578f : 0;
      float t = angle <= (float)s->cone_in ? 0.0f : angle >= (float)s->cone_out ? 1.0f : (angle - (float)s->cone_in) / (float)(s->cone_out - s->cone_in);
      gain *= powf(10.0f, t * (float)s->cone_volume / 2000.0f);
    }
    const float *f = l->front, *u = l->top;   // left-handed axes: the right is top x front
    float r[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]}, rn = sqrtf(dot3(r, r));
    if (head) { r[0] = 1; r[1] = r[2] = 0; rn = 1; }
    float side = rn > 0 ? dot3(d, r) / (dist * rn) : 0;
    if (side > 0) *left = 1.0f - 0.9f * side; else *right = 1.0f + 0.9f * side;
    if (l->doppler > 0) {
      float away = dot3(v, d) / dist * l->distance * l->doppler;   // metres a second
      if (away > 300.0f) away = 300.0f; if (away < -171.5f) away = -171.5f;
      *rate = 343.0 / (343.0 + away);
    }
  }
  *left *= gain; *right *= gain;
}

// ---- the mixer's side ----
static float sample(const Buffer *b, u32 frame, u32 ch) {
  const u8 *p = b->data + (size_t)frame * b->block + ch * (b->bits / 8);
  if (b->is_float) { float f; memcpy(&f, p, 4); return f; }
  switch (b->bits) {
    case 8: return ((float)p[0] - 128.0f) / 128.0f;
    case 16: return (float)(s16)(p[0] | p[1] << 8) / 32768.0f;
    case 24: return (float)(s32)((u32)p[0] << 8 | (u32)p[1] << 16 | (u32)p[2] << 24) / 2147483648.0f;
    default: return (float)(s32)((u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24) / 2147483648.0f;
  }
}
static void set_event(Object *o) { if (!o) return; pthread_mutex_lock(&rt_wait_lock); o->signaled = 1; rt_signal(); pthread_mutex_unlock(&rt_wait_lock); }
// the notifications whose offsets the play position passed going from byte `from` to byte `to` (forward; wrapped:
// past the end and round to the start)
static void passed(Buffer *b, u32 from, u32 to, int wrapped) {
  for (u32 i = 0; i < b->notify_count; i++) {
    u32 o = b->notify[i].offset;
    if (o == DSBPN_OFFSETSTOP) continue;
    if (wrapped ? (o >= from || o < to) : (o >= from && o < to)) set_event(b->notify[i].event);
  }
}
static void stopped(Buffer *b) { for (u32 i = 0; i < b->notify_count; i++) if (b->notify[i].offset == DSBPN_OFFSETSTOP) set_event(b->notify[i].event); }
static void mix(Cpu *c, float *out, u32 frames, void *ctx) {
  (void)c; (void)ctx;
  for (Buffer *b = buffers; b; b = b->next) {
    if (!b->playing || !b->bytes || !b->block) continue;
    u32 total = b->bytes / b->block, from = (u32)b->pos * b->block; int wrapped = 0, ended = 0;
    float amp = b->volume <= -10000 ? 0.0f : powf(10.0f, (float)b->volume / 2000.0f);
    float gl = amp * (b->pan > 0 ? powf(10.0f, (float)-b->pan / 2000.0f) : 1.0f), gr = amp * (b->pan < 0 ? powf(10.0f, (float)b->pan / 2000.0f) : 1.0f);
    double shift = 1.0;
    if (b->flags & DSBCAPS_CTRL3D) { float sl, sr; space(b, &sl, &sr, &shift); gl *= sl; gr *= sr; }
    // a channel's weight on the left and on the right (wasapi.c's): front left, right, centre, then the others
    // alternately left and right, the low-frequency channel left out
    float g[8][2];
    for (u32 ch = 0; ch < b->channels && ch < 8; ch++) {
      if (b->channels == 1) { g[ch][0] = gl; g[ch][1] = gr; continue; }
      float side = ch < 2 ? 1.0f : 0.7071f; int l = ch == 0 || ch == 2 || (ch >= 4 && !(ch & 1)), r = ch == 1 || ch == 2 || (ch >= 4 && (ch & 1));
      if (ch == 3) l = r = 0;
      g[ch][0] = l ? side * gl : 0; g[ch][1] = r ? side * gr : 0;
    }
    double step = (double)(b->freq ? b->freq : b->rate) * shift / MIXER_RATE;
    for (u32 n = 0; n < frames; n++) {
      u32 i = (u32)b->pos, j = i + 1;
      if (j >= total) j = b->looping ? 0 : i;
      float t = (float)(b->pos - i);
      for (u32 ch = 0; ch < b->channels && ch < 8; ch++) {
        float x = sample(b, i, ch); x += (sample(b, j, ch) - x) * t;
        out[2 * n] += x * g[ch][0]; out[2 * n + 1] += x * g[ch][1];
      }
      b->pos += step;
      if (b->pos >= total) {
        if (b->looping) { b->pos -= total * floor(b->pos / total); wrapped = 1; }
        else { b->pos = 0; b->playing = 0; ended = 1; break; }   // a buffer played once stops at its end, back at the start
      }
    }
    if (!b->notify_count) continue;
    if (ended) { passed(b, from, b->bytes, 0); stopped(b); }
    else passed(b, from, (u32)b->pos * b->block, wrapped);
  }
}
static void start_output(void) { static int started; if (!started) { started = 1; mixer_add_source(mix, 0); mixer_start(); } }
// A virtual clock's wait on a buffer's notification event (winmm.c's rt_wait_device asks): the time, in
// microseconds, until the play position reaches the next offset with that event; 0 when no playing buffer has one
u64 rt_dsound_wait_us(Object *const *os, u32 n) {
  double frames = 0;
  pthread_mutex_lock(&mixer_lock);
  for (Buffer *b = buffers; b; b = b->next) {
    if (!b->playing || !b->notify_count || !b->block) continue;
    double rate = b->freq ? b->freq : b->rate, total = b->bytes / b->block;
    for (u32 k = 0; k < b->notify_count; k++) for (u32 i = 0; i < n; i++) {
      if (b->notify[k].event != os[i] || (b->notify[k].offset == DSBPN_OFFSETSTOP && b->looping)) continue;
      double d = b->notify[k].offset == DSBPN_OFFSETSTOP ? total - b->pos : (double)(b->notify[k].offset / b->block) - b->pos;   // (a buffer played once stops at its end)
      if (d < 0) d += total;
      double f = (d + 1) * MIXER_RATE / rate; if (!frames || f < frames) frames = f;
    }
  }
  pthread_mutex_unlock(&mixer_lock);
  return frames ? (u64)ceil(frames * 1000000 / MIXER_RATE) : 0;
}

// ---- DirectSoundCreate8, DirectSoundCreate, the enumerations; no capture device ----
static void create(Cpu *c) { // (device GUID or 0, IDirectSound8 **, outer)
  u64 out = ARG(1);
  if (!out) { RET(DSERR_INVALIDPARAM); return; }
  MP(out) = 0;
  if (ARG(2)) { RET(CLASS_E_NOAGGREGATION); return; }
  Device *d = (Device *)GP(com_new("dsound", &device_interface, sizeof(Device)));
  d->refs = 1; MP(out) = (gptr)(uptr)d;
  start_output();
  RET(DS_OK);
}
IMP(dsound, DirectSoundCreate) { create(c); }
IMP(dsound, DirectSoundCreate8) { create(c); }
// (callback, context): the primary sound driver (no GUID), then the one device. Callback: BOOL (GUID *, description, module, context)
static void enumerate(Cpu *c, int wide) {
  static u64 strings[2];
  u64 s = strings[wide];
  if (!s) {
    s = strings[wide] = (uptr)calloc(1, 256);
    const char *text[3] = {"Primary Sound Driver", "PISCO sound output", "pisco.drv"};
    for (int k = 0; k < 3; k++) for (int i = 0; text[k][i]; i++) { if (wide) M16(s + 64 * k + 2 * i) = (u8)text[k][i]; else M8(s + 64 * k + i) = (u8)text[k][i]; }
    M32(s + 192) = 0x5C150000u; M32(s + 196) = 0x0001;   // the device's GUID
  }
  u64 fn = ARG(0), context = ARG(1);   // (a 64-bit guest's registers are the callback's after it)
  if (!fn) { RET(DSERR_INVALIDPARAM); return; }
  if (rt_guest_call(c, fn, 0, s, s + 160, context) & 1) rt_guest_call(c, fn, s + 192, s + 64, s + 128, context);
  RET(DS_OK);
}
IMP(dsound, DirectSoundEnumerateA) { enumerate(c, 0); }
IMP(dsound, DirectSoundEnumerateW) { enumerate(c, 1); }
IMP(dsound, DirectSoundCaptureCreate) { if (ARG(1)) MP(ARG(1)) = 0; RET(DSERR_NODRIVER); }
IMP(dsound, DirectSoundCaptureCreate8) { if (ARG(1)) MP(ARG(1)) = 0; RET(DSERR_NODRIVER); }
IMP(dsound, DirectSoundCaptureEnumerateA) { RET(ARG(0) ? DS_OK : DSERR_INVALIDPARAM); }   // no device: the callback is not called
IMP(dsound, DirectSoundCaptureEnumerateW) { RET(ARG(0) ? DS_OK : DSERR_INVALIDPARAM); }
// dsound.dll's ordinals (an import by number: BioShock's exe takes DirectSoundCreate8 as #11)
ALIAS(dsound, "#1", DirectSoundCreate, 12);
ALIAS(dsound, "#2", DirectSoundEnumerateA, 8);
ALIAS(dsound, "#3", DirectSoundEnumerateW, 8);
ALIAS(dsound, "#6", DirectSoundCaptureCreate, 12);
ALIAS(dsound, "#7", DirectSoundCaptureEnumerateA, 8);
ALIAS(dsound, "#8", DirectSoundCaptureEnumerateW, 8);
ALIAS(dsound, "#11", DirectSoundCreate8, 12);
ALIAS(dsound, "#12", DirectSoundCaptureCreate8, 12);

// ---- IDirectSound8 ----
#define DEV ((Device *)GP(ARG(0)))
IMP(dsound, IDirectSound_QueryInterface) {
  if (!ARG(2)) { RET(E_POINTER); return; }
  if (com_is_iid(ARG(1), IID_IDirectSound_text) || com_is_iid(ARG(1), IID_IDirectSound8_text) || com_is_iid(ARG(1), IID_IUnknown_text)) { DEV->refs++; MP(ARG(2)) = (gptr)ARG(0); RET(DS_OK); return; }
  MP(ARG(2)) = 0; RET(E_NOINTERFACE);
}
IMP(dsound, IDirectSound_AddRef) { RET(++DEV->refs); }
IMP(dsound, IDirectSound_Release) { Device *d = DEV; u32 n = (u32)--d->refs; if (!n) { d->vtable = 0; free(d); } RET(n); }
IMP(dsound, IDirectSound_SetCooperativeLevel) { DEV->hwnd = (u32)ARG(1); DEV->coop = (u32)ARG(2); RET(DS_OK); }
IMP(dsound, IDirectSound_Compact) { RET(DS_OK); }
IMP(dsound, IDirectSound_Initialize) { RET(DS_OK); }
IMP(dsound, IDirectSound_GetSpeakerConfig) { if (ARG(1)) M32(ARG(1)) = 4 | (5u << 16); RET(DS_OK); }   // DSSPEAKER_STEREO, the wide geometry (20 degrees)
IMP(dsound, IDirectSound_SetSpeakerConfig) { RET(DS_OK); }
IMP(dsound, IDirectSound_VerifyCertification) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } M32(ARG(1)) = 0; RET(DS_OK); }   // DS_CERTIFIED
// GetCaps(DSCAPS *): a device that mixes everything in software (no hardware buffers), at any rate from 100 to 200000
IMP(dsound, IDirectSound_GetCaps) {
  u64 p = ARG(1);
  if (!p || M32(p) < 96) { RET(DSERR_INVALIDPARAM); return; }
  memset((void *)GP(p + 4), 0, 92);
  M32(p + 4) = 0x0F | 0x10 | 0xF00;   // DSCAPS_PRIMARY{MONO,STEREO,8BIT,16BIT}, CONTINUOUSRATE, SECONDARY{MONO,STEREO,8BIT,16BIT}
  M32(p + 8) = 100; M32(p + 12) = 200000; M32(p + 16) = 1;   // secondary rates, primary buffers
  RET(DS_OK);
}
static Buffer *new_buffer(void) {
  Buffer *b = (Buffer *)GP(com_new("dsound", &buffer_interface, sizeof(Buffer)));
  b->refs = 1;
  return b;
}
// a WAVEFORMATEX: tag (PCM 1, float 3, or WAVE_FORMAT_EXTENSIBLE with either as its subformat), channels, rate,
// bytes a second, block, bits
static int read_format(u64 f, u16 *channels, u16 *bits, u32 *rate, int *is_float) {
  if (!f) return 0;
  u32 tag = M16(f);
  if (tag == 0xFFFE) {
    static const u8 rest[12] = {0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71};
    if (M16(f + 16) < 22 || memcmp((const void *)GP(f + 28), rest, 12)) return 0;
    tag = M32(f + 24);
  }
  *channels = M16(f + 2); *rate = M32(f + 4); *bits = M16(f + 14); *is_float = tag == 3;
  if (tag != 1 && tag != 3) return 0;
  if (*is_float ? *bits != 32 : (*bits != 8 && *bits != 16 && *bits != 24 && *bits != 32)) return 0;
  return *channels >= 1 && *channels <= 8 && *rate >= 100 && *rate <= 200000 && M16(f + 12) == *channels * *bits / 8;
}
// CreateSoundBuffer(DSBUFFERDESC *, IDirectSoundBuffer **, outer). DSBUFFERDESC: size, flags, bytes, reserved, format,
// and from DirectX 7 on a GUID
#define DESC1_SIZE (16 + PTR_SIZE)
#define DESC_SIZE (DESC1_SIZE + 16)
IMP(dsound, IDirectSound_CreateSoundBuffer) {
  u64 desc = ARG(1), out = ARG(2);
  if (!desc || !out || (M32(desc) != DESC1_SIZE && M32(desc) != DESC_SIZE)) { RET(DSERR_INVALIDPARAM); return; }
  MP(out) = 0;
  u32 flags = M32(desc + 4), bytes = M32(desc + 8);
  if (flags & DSBCAPS_PRIMARYBUFFER) {
    Buffer *b = new_buffer(); b->primary = 1; b->flags = flags; b->playing = 1; b->looping = 1;
    MP(out) = (gptr)(uptr)b; RET(DS_OK); return;
  }
  // 3D is for 32-bit programs (IDirectSound3DBuffer's floats are read from their stack): another is refused, and takes
  // the path it has for a card without it
  if (GUEST_BITS != 32 && (flags & DSBCAPS_CTRL3D)) { RET(DSERR_UNSUPPORTED); return; }
  u16 channels, bits; u32 rate; int is_float;
  if (!read_format(MP(desc + 16), &channels, &bits, &rate, &is_float)) { com_unsure("DirectSound: a buffer of a format that is not PCM or float of 1 to 8 channels"); RET(DSERR_BADFORMAT); return; }
  if (bytes < 4 || bytes > 0x0FFFFFFF) { RET(DSERR_INVALIDPARAM); return; }
  if (rt_trace) rt_log("DirectSound: a buffer of %u bytes, %u Hz, %u bits%s, %u channels, flags 0x%x", bytes, rate, bits, is_float ? " float" : "", channels, flags);
  Buffer *b = new_buffer();
  b->flags = (flags & ~(u32)DSBCAPS_LOCHARDWARE) | DSBCAPS_LOCSOFTWARE;   // (a hardware buffer asked for is a software one)
  b->bytes = bytes; b->data = calloc(1, bytes);
  if (bits == 8) memset(b->data, 128, bytes);   // silence
  b->channels = channels; b->bits = bits; b->rate = rate; b->block = channels * bits / 8; b->freq = rate; b->is_float = is_float;
  b->space = b->space_set = space_default;
  pthread_mutex_lock(&mixer_lock); b->next = buffers; buffers = b; pthread_mutex_unlock(&mixer_lock);
  MP(out) = (gptr)(uptr)b; RET(DS_OK);
}
IMP(dsound, IDirectSound_DuplicateSoundBuffer) { com_unsure("DirectSound: DuplicateSoundBuffer is not implemented"); if (ARG(2)) MP(ARG(2)) = 0; RET(DSERR_UNSUPPORTED); }

// ---- IDirectSoundBuffer8 ----
#define BUF ((Buffer *)GP(ARG(0)))
static void notify_free(Buffer *b) {   // (mixer_lock held, or the buffer not in the list)
  for (u32 i = 0; i < b->notify_count; i++) { pthread_mutex_lock(&rt_wait_lock); if (--b->notify[i].event->refs == 0) free(b->notify[i].event); pthread_mutex_unlock(&rt_wait_lock); }
  free(b->notify); b->notify = 0; b->notify_count = 0;
}
IMP(dsound, IDirectSoundBuffer_QueryInterface) {
  Buffer *b = BUF;
  if (!ARG(2)) { RET(E_POINTER); return; }
  if (com_is_iid(ARG(1), IID_IDirectSoundBuffer_text) || com_is_iid(ARG(1), IID_IUnknown_text) || (!b->primary && com_is_iid(ARG(1), IID_IDirectSoundBuffer8_text))) { b->refs++; MP(ARG(2)) = (gptr)ARG(0); RET(DS_OK); return; }
  if (com_is_iid(ARG(1), IID_IDirectSoundNotify_text) && (b->flags & DSBCAPS_CTRLPOSITIONNOTIFY) && !b->primary) {
    if (!b->notify_obj) { NotifyObj *n = (NotifyObj *)GP(com_new("dsound", &IDirectSoundNotify_interface, sizeof(NotifyObj))); n->buffer = b; b->notify_obj = (gptr)(uptr)n; }
    b->refs++;   // the notify object's references are its buffer's
    MP(ARG(2)) = b->notify_obj; RET(DS_OK); return;
  }
  int source = !b->primary && com_is_iid(ARG(1), IID_IDirectSound3DBuffer_text), ear = b->primary && com_is_iid(ARG(1), IID_IDirectSound3DListener_text);
  // (32-bit apps only: a 64-bit one hands the methods their floats in the vector registers, which they do not read)
  if (GUEST_BITS == 32 && (source || ear) && (b->flags & DSBCAPS_CTRL3D)) {
    if (!b->space_obj) { NotifyObj *n = (NotifyObj *)GP(com_new("dsound", ear ? &IDirectSound3DListener_interface : &IDirectSound3DBuffer_interface, sizeof(NotifyObj))); n->buffer = b; b->space_obj = (gptr)(uptr)n; }
    b->refs++; MP(ARG(2)) = b->space_obj; RET(DS_OK); return;
  }
  MP(ARG(2)) = 0; RET(E_NOINTERFACE);
}
IMP(dsound, IDirectSoundBuffer_AddRef) { RET(++BUF->refs); }
static u32 release(Buffer *b) {
  u32 n = (u32)--b->refs;
  if (!n) {
    pthread_mutex_lock(&mixer_lock);
    for (Buffer **p = &buffers; *p; p = &(*p)->next) if (*p == b) { *p = b->next; break; }
    pthread_mutex_unlock(&mixer_lock);
    notify_free(b);
    if (b->space_obj) { NotifyObj *o = (NotifyObj *)GP(b->space_obj); o->vtable = 0; free(o); }
    if (b->notify_obj) { NotifyObj *o = (NotifyObj *)GP(b->notify_obj); o->vtable = 0; free(o); }
    free(b->data); b->vtable = 0; free(b);
  }
  return n;
}
IMP(dsound, IDirectSoundBuffer_Release) { RET(release(BUF)); }
IMP(dsound, IDirectSoundBuffer_GetCaps) { // DSBCAPS: size 20, flags, bytes, transfer rate, CPU overhead
  Buffer *b = BUF; u64 p = ARG(1);
  if (!p || M32(p) < 20) { RET(DSERR_INVALIDPARAM); return; }
  M32(p + 4) = b->flags; M32(p + 8) = b->primary ? 4096 : b->bytes; M32(p + 12) = 0; M32(p + 16) = 0; RET(DS_OK);
}
// The write cursor runs 10 ms ahead of the play cursor: where it is safe to write
static u32 play_cursor(const Buffer *b) { return b->bytes ? ((u32)b->pos * b->block) % b->bytes : 0; }
static u32 write_cursor(const Buffer *b) { u32 lead = (b->freq ? b->freq : b->rate) / 100 * b->block; return b->bytes ? (play_cursor(b) + (b->playing ? lead : 0)) % b->bytes : 0; }
IMP(dsound, IDirectSoundBuffer_GetCurrentPosition) { // (&play, &write)
  rt_clock_polled();
  Buffer *b = BUF;
  if (b->primary) { if (ARG(1)) M32(ARG(1)) = 0; if (ARG(2)) M32(ARG(2)) = 0; RET(DS_OK); return; }
  mixer_clock_moved();   // what is due by now is mixed: the position is the app's clock's
  pthread_mutex_lock(&mixer_lock);
  u32 pc = play_cursor(b), wc = write_cursor(b);
  pthread_mutex_unlock(&mixer_lock);
  if (ARG(1)) M32(ARG(1)) = pc; if (ARG(2)) M32(ARG(2)) = wc;
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_GetFormat) { // (WAVEFORMATEX *, size, &written)
  Buffer *b = BUF; u64 f = ARG(1);
  u16 ch = b->primary ? primary_format.channels : b->channels, bits = b->primary ? primary_format.bits : b->bits; u32 rate = b->primary ? primary_format.rate : b->rate;
  if (ARG(3)) M32(ARG(3)) = 18;
  if (!f) { RET(DS_OK); return; }
  if ((u32)ARG(2) < 16) { RET(DSERR_INVALIDPARAM); return; }
  M16(f) = !b->primary && b->is_float ? 3 : 1; M16(f + 2) = ch; M32(f + 4) = rate; M32(f + 8) = rate * ch * bits / 8; M16(f + 12) = (u16)(ch * bits / 8); M16(f + 14) = bits;
  if ((u32)ARG(2) >= 18) M16(f + 16) = 0;
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_SetFormat) {
  Buffer *b = BUF; u16 ch, bits; u32 rate; int is_float;
  if (!b->primary) { RET(DSERR_INVALIDCALL); return; }
  if (!read_format(ARG(1), &ch, &bits, &rate, &is_float)) { RET(DSERR_BADFORMAT); return; }
  primary_format.channels = ch; primary_format.bits = bits; primary_format.rate = rate; RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_GetVolume) { if (ARG(1)) M32(ARG(1)) = (u32)BUF->volume; RET(DS_OK); }
IMP(dsound, IDirectSoundBuffer_GetPan) { if (ARG(1)) M32(ARG(1)) = (u32)BUF->pan; RET(DS_OK); }
IMP(dsound, IDirectSoundBuffer_GetFrequency) { if (ARG(1)) M32(ARG(1)) = BUF->freq; RET(DS_OK); }
// An app that waits for another thread by going over its sounds (San Andreas, until a cutscene's speech is read) waits
// for time as one that reads the clock does (rt_clock_polled)
IMP(dsound, IDirectSoundBuffer_SetVolume) { rt_clock_polled(); s32 v = (s32)ARG(1); if (rt_trace) rt_log("DirectSound: %s buffer volume %d", BUF->primary ? "the primary" : "a", v); if (v > 0 || v < -10000) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); BUF->volume = v; pthread_mutex_unlock(&mixer_lock); RET(DS_OK); }
IMP(dsound, IDirectSoundBuffer_SetPan) { s32 v = (s32)ARG(1); if (v > 10000 || v < -10000) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); BUF->pan = v; pthread_mutex_unlock(&mixer_lock); RET(DS_OK); }
IMP(dsound, IDirectSoundBuffer_SetFrequency) { // 0: the buffer's own rate
  Buffer *b = BUF; u32 f = (u32)ARG(1);
  if (b->primary) { RET(DSERR_INVALIDCALL); return; }
  if (f && (f < 100 || f > 200000)) { RET(DSERR_INVALIDPARAM); return; }
  pthread_mutex_lock(&mixer_lock); b->freq = f ? f : b->rate; pthread_mutex_unlock(&mixer_lock); RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_GetStatus) {
  rt_clock_polled();
  Buffer *b = BUF;
  if (!b->primary) mixer_clock_moved();   // a buffer played once may have reached its end by now
  if (ARG(1)) M32(ARG(1)) = b->playing ? DSBSTATUS_PLAYING | (b->looping ? DSBSTATUS_LOOPING : 0) : 0;
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_Initialize) { RET(DSERR_INVALIDCALL); }   // made by CreateSoundBuffer: already initialised
// Lock(offset, bytes, &p1, &n1, &p2, &n2, flags): the bytes asked for, as one or two pieces (when they wrap)
IMP(dsound, IDirectSoundBuffer_Lock) {
  Buffer *b = BUF; u32 off = (u32)ARG(1), n = (u32)ARG(2), flags = (u32)ARG(7);
  if (b->primary) { RET(DSERR_INVALIDCALL); return; }
  if (flags & DSBLOCK_FROMWRITECURSOR) { mixer_clock_moved(); pthread_mutex_lock(&mixer_lock); off = write_cursor(b); pthread_mutex_unlock(&mixer_lock); }
  if (flags & DSBLOCK_ENTIREBUFFER) n = b->bytes;
  if (off >= b->bytes || !n || n > b->bytes || !ARG(3) || !ARG(4)) { RET(DSERR_INVALIDPARAM); return; }
  u32 first = n < b->bytes - off ? n : b->bytes - off;
  MP(ARG(3)) = (gptr)(uptr)(b->data + off); M32(ARG(4)) = first;
  if (ARG(5)) MP(ARG(5)) = first < n ? (gptr)(uptr)b->data : 0;
  if (ARG(6)) M32(ARG(6)) = n - first;
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_Unlock) { RET(DS_OK); }   // the bytes are where the mixer reads them
IMP(dsound, IDirectSoundBuffer_Play) { // (reserved, priority, flags)
  Buffer *b = BUF;
  if (b->primary) { RET(DS_OK); return; }
  mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock); b->playing = 1; b->looping = ((u32)ARG(3) & DSBPLAY_LOOPING) != 0; pthread_mutex_unlock(&mixer_lock);
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_Stop) {
  Buffer *b = BUF; mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock); if (!b->primary && b->playing) { b->playing = 0; stopped(b); } pthread_mutex_unlock(&mixer_lock);
  RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_SetCurrentPosition) {
  Buffer *b = BUF; u32 p = (u32)ARG(1);
  if (b->primary) { RET(DSERR_INVALIDCALL); return; }
  if (p >= b->bytes) { RET(DSERR_INVALIDPARAM); return; }
  mixer_clock_moved();
  pthread_mutex_lock(&mixer_lock); b->pos = p / b->block; pthread_mutex_unlock(&mixer_lock); RET(DS_OK);
}
IMP(dsound, IDirectSoundBuffer_Restore) { RET(DS_OK); }   // a buffer here is never lost
// DirectSound 8's: no effects. A buffer made without DSBCAPS_CTRLFX has none to set (DSERR_CONTROLUNAVAIL, as Windows
// says); each effect asked for is DSFXR_UNALLOCATED
IMP(dsound, IDirectSoundBuffer_SetFX) { if (ARG(3)) for (u32 i = 0; i < (u32)ARG(1); i++) M32(ARG(3) + 4 * i) = 4; RET(DSERR_CONTROLUNAVAIL); }
IMP(dsound, IDirectSoundBuffer_AcquireResources) { u64 p = ARG(3); for (u32 i = 0; p && i < (u32)ARG(2); i++) M32(p + 4 * i) = 4; RET(DS_OK); }
IMP(dsound, IDirectSoundBuffer_GetObjectInPath) { if (ARG(4)) MP(ARG(4)) = 0; RET(DSERR_CONTROLUNAVAIL); }

// ---- IDirectSoundNotify: an interface of the buffer's (its references are the buffer's) ----
#define NOTIFY_BUF (((NotifyObj *)GP(ARG(0)))->buffer)
// the call's first argument changed to the buffer
#if PTR_SIZE == 4
#define SET_THIS(b) (M32(R[RSP] + 4) = (u32)(uptr)(b))
#else
#define SET_THIS(b) (R[RCX] = (uptr)(b))
#endif
// a DSBPOSITIONNOTIFY: the offset, and the event's handle at a pointer's alignment
#define NOTIFY_OFFSET(p, i) M32((p) + 2 * PTR_SIZE * (i))
#define NOTIFY_EVENT(p, i) MP((p) + 2 * PTR_SIZE * (i) + PTR_SIZE)
IMP(dsound, IDirectSoundNotify_QueryInterface) { SET_THIS(NOTIFY_BUF); imp_dsound_IDirectSoundBuffer_QueryInterface(c); }
IMP(dsound, IDirectSoundNotify_AddRef) { RET(++NOTIFY_BUF->refs); }
IMP(dsound, IDirectSoundNotify_Release) { RET(release(NOTIFY_BUF)); }
// SetNotificationPositions(count, DSBPOSITIONNOTIFY *: offset, event): while the buffer is stopped; replaces the earlier ones
IMP(dsound, IDirectSoundNotify_SetNotificationPositions) {
  Buffer *b = NOTIFY_BUF; u32 n = (u32)ARG(1); u64 p = ARG(2);
  if (n && !p) { RET(DSERR_INVALIDPARAM); return; }
  for (u32 i = 0; i < n; i++) { u32 o = NOTIFY_OFFSET(p, i); if ((o != DSBPN_OFFSETSTOP && o >= b->bytes) || !rt_handle_get(NOTIFY_EVENT(p, i))) { RET(DSERR_INVALIDPARAM); return; } }
  pthread_mutex_lock(&mixer_lock);
  if (b->playing) { pthread_mutex_unlock(&mixer_lock); RET(DSERR_INVALIDCALL); return; }
  notify_free(b);
  b->notify = calloc(n ? n : 1, sizeof *b->notify); b->notify_count = n;
  for (u32 i = 0; i < n; i++) {
    Object *e = rt_handle_get(NOTIFY_EVENT(p, i));
    pthread_mutex_lock(&rt_wait_lock); e->refs++; pthread_mutex_unlock(&rt_wait_lock);   // held as long as the buffer holds it
    b->notify[i].offset = NOTIFY_OFFSET(p, i); b->notify[i].event = e;
  }
  pthread_mutex_unlock(&mixer_lock);
  RET(DS_OK);
}

// ---- IDirectSound3DBuffer and IDirectSound3DListener: interfaces of a buffer's (their references are the buffer's). A
// setting is heard at once (DS3D_IMMEDIATE 0) or, deferred (DS3D_DEFERRED 1), with every other one at the listener's
// CommitDeferredSettings ----
static float f32_arg(u64 v) { u32 u = (u32)v; float f; memcpy(&f, &u, 4); return f; }
static void space_done(Buffer *b, u64 deferred) { if (!deferred) b->space = b->space_set; pthread_mutex_unlock(&mixer_lock); }
static void ear_done(u64 deferred) { if (!deferred) listener = listener_set; pthread_mutex_unlock(&mixer_lock); }
static int finite3(Cpu *c) { return isfinite(f32_arg(ARG(1))) && isfinite(f32_arg(ARG(2))) && isfinite(f32_arg(ARG(3))); }
#define SPACE NOTIFY_BUF->space_set
IMP(dsound, IDirectSound3DBuffer_QueryInterface) { M32(R[RSP] + 4) = (u32)(uptr)NOTIFY_BUF; imp_dsound_IDirectSoundBuffer_QueryInterface(c); }
IMP(dsound, IDirectSound3DBuffer_AddRef) { RET(++NOTIFY_BUF->refs); }
IMP(dsound, IDirectSound3DBuffer_Release) { RET(release(NOTIFY_BUF)); }
IMP(dsound, IDirectSound3DBuffer_GetAllParameters) { u64 p = ARG(1); if (!p || M32(p) < 64) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(p), &SPACE, 64); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetAllParameters) { u64 p = ARG(1); if (!p || M32(p) < 64) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE = *(const Space *)GP(p); SPACE.size = 64; space_done(NOTIFY_BUF, ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetPosition) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), SPACE.pos, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetPosition) { if (!finite3(c)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); for (int i = 0; i < 3; i++) SPACE.pos[i] = f32_arg(ARG(1 + i)); space_done(NOTIFY_BUF, ARG(4)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetVelocity) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), SPACE.vel, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetVelocity) { if (!finite3(c)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); for (int i = 0; i < 3; i++) SPACE.vel[i] = f32_arg(ARG(1 + i)); space_done(NOTIFY_BUF, ARG(4)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetConeOrientation) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), SPACE.cone_dir, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetConeOrientation) { if (!finite3(c)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); for (int i = 0; i < 3; i++) SPACE.cone_dir[i] = f32_arg(ARG(1 + i)); space_done(NOTIFY_BUF, ARG(4)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetMinDistance) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), &SPACE.min, 4); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetMinDistance) { float v = f32_arg(ARG(1)); if (!(v > 0)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE.min = v; space_done(NOTIFY_BUF, ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetMaxDistance) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), &SPACE.max, 4); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetMaxDistance) { float v = f32_arg(ARG(1)); if (!(v > 0)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE.max = v; space_done(NOTIFY_BUF, ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_QueryInterface) { M32(R[RSP] + 4) = (u32)(uptr)NOTIFY_BUF; imp_dsound_IDirectSoundBuffer_QueryInterface(c); }
IMP(dsound, IDirectSound3DListener_AddRef) { RET(++NOTIFY_BUF->refs); }
IMP(dsound, IDirectSound3DListener_Release) { RET(release(NOTIFY_BUF)); }
IMP(dsound, IDirectSound3DListener_GetAllParameters) { u64 p = ARG(1); if (!p || M32(p) < 64) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(p), &listener_set, 64); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetAllParameters) { u64 p = ARG(1); if (!p || M32(p) < 64) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); listener_set = *(const Listener *)GP(p); listener_set.size = 64; ear_done(ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetPosition) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), listener_set.pos, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetPosition) { if (!finite3(c)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); for (int i = 0; i < 3; i++) listener_set.pos[i] = f32_arg(ARG(1 + i)); ear_done(ARG(4)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetVelocity) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), listener_set.vel, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetVelocity) { if (!finite3(c)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); for (int i = 0; i < 3; i++) listener_set.vel[i] = f32_arg(ARG(1 + i)); ear_done(ARG(4)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetDistanceFactor) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), &listener_set.distance, 4); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetDistanceFactor) { float v = f32_arg(ARG(1)); if (!(v > 0)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); listener_set.distance = v; ear_done(ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetRolloffFactor) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), &listener_set.rolloff, 4); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetRolloffFactor) { float v = f32_arg(ARG(1)); if (!(v >= 0 && v <= 10)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); listener_set.rolloff = v; ear_done(ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetDopplerFactor) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), &listener_set.doppler, 4); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetDopplerFactor) { float v = f32_arg(ARG(1)); if (!(v >= 0 && v <= 10)) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); listener_set.doppler = v; ear_done(ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetConeAngles) { if (!ARG(1) || !ARG(2)) { RET(DSERR_INVALIDPARAM); return; } M32(ARG(1)) = SPACE.cone_in; M32(ARG(2)) = SPACE.cone_out; RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetConeAngles) { u32 in = (u32)ARG(1), outer = (u32)ARG(2); if (in > outer || outer > 360) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE.cone_in = in; SPACE.cone_out = outer; space_done(NOTIFY_BUF, ARG(3)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetConeOutsideVolume) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } M32(ARG(1)) = (u32)SPACE.cone_volume; RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetConeOutsideVolume) { s32 v = (s32)ARG(1); if (v > 0 || v < -10000) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE.cone_volume = v; space_done(NOTIFY_BUF, ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_GetMode) { if (!ARG(1)) { RET(DSERR_INVALIDPARAM); return; } M32(ARG(1)) = SPACE.mode; RET(DS_OK); }
IMP(dsound, IDirectSound3DBuffer_SetMode) { if (ARG(1) > 2) { RET(DSERR_INVALIDPARAM); return; } pthread_mutex_lock(&mixer_lock); SPACE.mode = (u32)ARG(1); space_done(NOTIFY_BUF, ARG(2)); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_GetOrientation) { if (!ARG(1) || !ARG(2)) { RET(DSERR_INVALIDPARAM); return; } memcpy((void *)GP(ARG(1)), listener_set.front, 12); memcpy((void *)GP(ARG(2)), listener_set.top, 12); RET(DS_OK); }
IMP(dsound, IDirectSound3DListener_SetOrientation) { // (front x, y, z, top x, y, z, deferred)
  float v[6]; for (int i = 0; i < 6; i++) { v[i] = f32_arg(ARG(1 + i)); if (!isfinite(v[i])) { RET(DSERR_INVALIDPARAM); return; } }
  pthread_mutex_lock(&mixer_lock); memcpy(listener_set.front, v, 12); memcpy(listener_set.top, v + 3, 12); ear_done(ARG(7)); RET(DS_OK);
}
IMP(dsound, IDirectSound3DListener_CommitDeferredSettings) {
  pthread_mutex_lock(&mixer_lock); listener = listener_set;
  for (Buffer *b = buffers; b; b = b->next) if (b->flags & DSBCAPS_CTRL3D) b->space = b->space_set;
  pthread_mutex_unlock(&mixer_lock); RET(DS_OK);
}

// ---- CoCreateInstance's classes (ole32.c asks) ----
// CLSID_DirectSound, CLSID_DirectSound8: the device, with the interface asked for; the app calls Initialize, which
// changes nothing here. REGDB_E_CLASSNOTREG for any other class.
u32 rt_dsound_class(Cpu *c, u64 clsid, u64 iid, u64 out) {
  (void)c;
  if (!com_is_iid(clsid, "47d4d946-62e8-11cf-93bc-444553540000") && !com_is_iid(clsid, "3901cc3f-84b5-4fa4-ba35-aa8172b8a09b")) return 0x80040154u;
  if (!com_is_iid(iid, IID_IDirectSound_text) && !com_is_iid(iid, IID_IDirectSound8_text) && !com_is_iid(iid, IID_IUnknown_text)) return E_NOINTERFACE;
  Device *d = (Device *)GP(com_new("dsound", &device_interface, sizeof(Device)));
  d->refs = 1; MP(out) = (gptr)(uptr)d;
  start_output();
  return DS_OK;
}
