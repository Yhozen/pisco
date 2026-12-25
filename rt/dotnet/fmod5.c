// SPDX-License-Identifier: GPL-2.0-or-later
// FMOD 5's low-level API (fmod.dll, the C functions its C# wrapper imports), as much as a game that plays files from
// memory uses: sounds (WAV, Ogg Vorbis, MP3: rt/windows-x86/audio_decode.c), channels with volume, pitch and pan, the
// master group's volume, on the runtime's mixer (rt/mixer.c). From FMOD's documentation: a channel's handle stops
// being valid when its sound ended or was stopped, and calls on it say FMOD_ERR_INVALID_HANDLE; FMOD_OPENMEMORY copies
// the file it is given; FMOD_CREATESTREAM decodes it as it plays (here when it is longer than 1 MB of samples).
// Guessed: a mono sound is panned with constant power, a stereo one balanced (its far side turned down).
#include <math.h>
#include "dotnet.h"
#include "../mixer.h"
#include "../windows-x86/audio_decode.h"

enum { OK = 0, ERR_CHANNEL_ALLOC = 2, ERR_FORMAT = 19, ERR_INVALID_HANDLE = 30, ERR_INVALID_PARAM = 31, ERR_MEMORY = 38 };
enum { LOOP_OFF = 1, LOOP_NORMAL = 2, LOOP_BIDI = 4, CREATESTREAM = 0x80, OPENMEMORY = 0x800 };
enum { CHANNELS = 512, CHUNK = 1024 };
typedef struct { u8 *file; u32 size; s16 *pcm; u64 frames; int channels, rate; u32 mode; int uses, released; } Sound;
typedef struct { Sound *snd; AudioFile *dec; u32 gen; int paused, loop, ended; float volume, pitch, pan; double at; s16 *buf; u64 buf_at; u32 buf_n; } Channel;   // at: in frames; buf: a stream's decoded frames from buf_at
static Channel ch[CHANNELS]; static u32 most = CHANNELS;
static float master = 1, group_pitch = 1; static int master_paused, system_object, group_object;

static void sound_free(Sound *s) { free(s->file); free(s->pcm); free(s); }
static void stop(Channel *c) { Sound *s = c->snd; if (!s) return; if (c->dec) audio_close(c->dec); free(c->buf); c->dec = 0; c->buf = 0; c->snd = 0; c->gen++; if (!--s->uses && s->released) sound_free(s); }
static Channel *channel(u32 h) { Channel *c = &ch[(h & 0xFFFF) - 1 < CHANNELS ? (h & 0xFFFF) - 1 : 0]; return h && c->snd && (c->gen & 0x7FFF) == h >> 16 ? c : 0; }

// ---- mixing ----
// the frame `at` of a channel's sound as two samples; 0 past the end
static int frame_at(Channel *c, u64 at, float *l, float *r) {
  Sound *s = c->snd; const s16 *p;
  if (at >= s->frames) return 0;
  if (s->pcm) p = s->pcm + at * (u64)s->channels;
  else {
    if (at < c->buf_at || at >= c->buf_at + c->buf_n) {
      if (at != c->buf_at + c->buf_n) audio_seek(c->dec, at);
      c->buf_at = at; c->buf_n = audio_read(c->dec, c->buf, CHUNK); if (!c->buf_n) return 0;
    }
    p = c->buf + (at - c->buf_at) * (u64)s->channels;
  }
  *l = p[0] / 32768.0f; *r = s->channels > 1 ? p[1] / 32768.0f : *l; return 1;
}
static void mix(Cpu *cpu, float *out, u32 n, void *ctx) {
  (void)cpu; (void)ctx; if (master_paused) return;
  for (u32 i = 0; i < most; i++) {
    Channel *c = &ch[i]; if (!c->snd || c->paused || c->ended) continue;
    Sound *s = c->snd; double step = (double)s->rate * c->pitch * group_pitch / MIXER_RATE; float g = c->volume * master, gl, gr;
    if (s->channels == 1) { gl = g * sqrtf((1 - c->pan) / 2); gr = g * sqrtf((1 + c->pan) / 2); } else { gl = g * (c->pan > 0 ? 1 - c->pan : 1); gr = g * (c->pan < 0 ? 1 + c->pan : 1); }
    if (step < 0) step = 0;
    for (u32 k = 0; k < n; k++) {
      u64 at = (u64)c->at; float t = (float)(c->at - (double)at), l0, r0, l1, r1;
      if (!frame_at(c, at, &l0, &r0)) { if (!c->loop || !s->frames) { c->ended = 1; break; } c->at = fmod(c->at, (double)s->frames); at = (u64)c->at; if (!frame_at(c, at, &l0, &r0)) { c->ended = 1; break; } }
      // (the last frame before a decoder's chunk ends is read again from the next: one frame's step, not heard)
      if (s->pcm && at + 1 < s->frames) { frame_at(c, at + 1, &l1, &r1); l0 += (l1 - l0) * t; r0 += (r1 - r0) * t; }
      else if (!s->pcm && at + 1 < c->buf_at + c->buf_n) { frame_at(c, at + 1, &l1, &r1); l0 += (l1 - l0) * t; r0 += (r1 - r0) * t; }
      out[2 * k] += l0 * gl; out[2 * k + 1] += r0 * gr; c->at += step;
    }
  }
}

// ---- the system ----
NATIVE(fmod, int, FMOD_System_Create, (void **out)) { *out = &system_object; return OK; }
NATIVE(fmod, int, FMOD_System_Init, (void *s, int channels, u32 flags, void *extra)) { (void)s; (void)flags; (void)extra; most = channels < 1 ? 1 : channels > CHANNELS ? CHANNELS : (u32)channels; static int started; if (!started++) { mixer_add_source(mix, 0); mixer_start(); } return OK; }
NATIVE(fmod, int, FMOD_System_Close, (void *s)) { if (!s) return ERR_INVALID_HANDLE; for (u32 i = 0; i < CHANNELS; i++) stop(&ch[i]); return OK; }
NATIVE(fmod, int, FMOD_System_Release, (void *s)) { return s ? OK : ERR_INVALID_HANDLE; }
NATIVE(fmod, int, FMOD_System_Update, (void *s)) { (void)s; for (u32 i = 0; i < most; i++) if (ch[i].ended) { ch[i].ended = 0; stop(&ch[i]); } return OK; }
NATIVE(fmod, int, FMOD_System_GetMasterChannelGroup, (void *s, void **out)) { (void)s; *out = &group_object; return OK; }

// ---- sounds ----
NATIVE(fmod, int, FMOD_System_CreateSound, (void *sys, const u8 *data, u32 mode, const u32 *info, void **out)) {
  (void)sys; *out = 0; if (!(mode & OPENMEMORY) || !info || !info[1] || !data) return ERR_INVALID_PARAM;   // info: FMOD_CREATESOUNDEXINFO, its second word the length
  Sound *s = calloc(1, sizeof *s); s->size = info[1]; s->mode = mode; s->file = malloc(s->size); if (!s->file) { free(s); return ERR_MEMORY; } memcpy(s->file, data, s->size);
  AudioFile *f = audio_open(s->file, s->size); if (!f) { sound_free(s); return ERR_FORMAT; }
  s->channels = audio_channels(f); s->rate = audio_rate(f); s->frames = audio_length(f);
  if (!(mode & CREATESTREAM) || s->frames * (u64)s->channels * 2 <= 1u << 20) {
    u64 bytes = s->frames * (u64)s->channels * 2 + 4; s->pcm = s->frames < 1u << 30 && bytes < 1u << 30 ? malloc((size_t)bytes) : 0;
    if (!s->pcm) { audio_close(f); sound_free(s); return ERR_MEMORY; }
    s->frames = audio_read(f, s->pcm, (u32)s->frames);
    audio_close(f); free(s->file); s->file = 0;
  } else audio_close(f);
  dn_pump(); *out = s; return OK;
}
NATIVE(fmod, int, FMOD_Sound_GetLength, (Sound *s, u32 *out, u32 unit)) {
  if (!s) return ERR_INVALID_HANDLE;
  if (unit == 1) *out = s->rate ? (u32)(s->frames * 1000 / (u64)s->rate) : 0; else if (unit == 2) *out = (u32)s->frames; else if (unit == 4) *out = (u32)(s->frames * (u64)s->channels * 2); else return ERR_INVALID_PARAM;
  return OK;
}
NATIVE(fmod, int, FMOD_Sound_Release, (Sound *s)) { if (!s) return ERR_INVALID_HANDLE; int n = s->uses; s->released = 1; if (!n) sound_free(s); else for (u32 i = 0; n; i++) if (ch[i].snd == s) { stop(&ch[i]); n--; } return OK; }

// ---- channels ----
NATIVE(fmod, int, FMOD_System_PlaySound, (void *sys, Sound *s, void *group, int paused, u32 *out)) {
  (void)sys; (void)group; *out = 0; if (!s) return ERR_INVALID_HANDLE;
  u32 i = 0; while (i < most && ch[i].snd) i++;
  if (i == most) { for (i = 0; i < most && !ch[i].ended; i++) {} if (i == most) return ERR_CHANNEL_ALLOC; stop(&ch[i]); }
  Channel *c = &ch[i]; u32 gen = (c->gen + 1) & 0x7FFF; if (!gen) gen = 1;
  *c = (Channel){.snd = s, .gen = gen, .paused = paused, .volume = 1, .pitch = 1, .loop = (s->mode & (LOOP_NORMAL | LOOP_BIDI)) != 0}; s->uses++;
  if (!s->pcm) { c->dec = audio_open(s->file, s->size); c->buf = malloc(CHUNK * 2 * (size_t)s->channels); if (!c->dec) { stop(c); return ERR_FORMAT; } }
  *out = gen << 16 | (i + 1); return OK;
}
// A group and a channel are both a ChannelControl: FMOD's C functions of one answer for the other's handle, and its C#
// wrapper calls FMOD_ChannelGroup_* for either. The master group is the only group here.
#define IS_GROUP (h == (u32)(uptr)&group_object)
#define CHANNEL Channel *c = channel(h); if (!c || c->ended) return ERR_INVALID_HANDLE
static int set_volume(u32 h, float v) { if (IS_GROUP) { master = v; return OK; } CHANNEL; c->volume = v; return OK; }
static int set_pitch(u32 h, float v) { if (IS_GROUP) { group_pitch = v; return OK; } CHANNEL; c->pitch = v; return OK; }
static int set_pan(u32 h, float v) { CHANNEL; c->pan = v < -1 ? -1 : v > 1 ? 1 : v; return OK; }
static int set_paused(u32 h, int paused) { if (IS_GROUP) { master_paused = paused != 0; return OK; } CHANNEL; c->paused = paused != 0; return OK; }
static int set_mode(u32 h, u32 mode) { CHANNEL; if (mode & (LOOP_NORMAL | LOOP_BIDI)) c->loop = 1; else if (mode & LOOP_OFF) c->loop = 0; return OK; }
static int get_paused(u32 h, int *out) { if (IS_GROUP) { *out = master_paused; return OK; } CHANNEL; *out = c->paused; return OK; }
static int get_volume(u32 h, float *out) { if (IS_GROUP) { *out = master; return OK; } CHANNEL; *out = c->volume; return OK; }
static int is_playing(u32 h, int *out) { *out = 0; if (IS_GROUP) { for (u32 i = 0; i < most; i++) if (ch[i].snd && !ch[i].ended) *out = 1; return OK; } CHANNEL; *out = 1; return OK; }
static int stop_control(u32 h) { if (IS_GROUP) { for (u32 i = 0; i < most; i++) stop(&ch[i]); return OK; } CHANNEL; stop(c); return OK; }
NATIVE(fmod, int, FMOD_ChannelGroup_SetVolume, (u32 h, float v)) { return set_volume(h, v); }
NATIVE(fmod, int, FMOD_ChannelGroup_SetPitch, (u32 h, float v)) { return set_pitch(h, v); }
NATIVE(fmod, int, FMOD_ChannelGroup_SetPan, (u32 h, float v)) { return set_pan(h, v); }
NATIVE(fmod, int, FMOD_ChannelGroup_SetPaused, (u32 h, int paused)) { return set_paused(h, paused); }
NATIVE(fmod, int, FMOD_ChannelGroup_SetMode, (u32 h, u32 mode)) { return set_mode(h, mode); }
NATIVE(fmod, int, FMOD_ChannelGroup_GetPaused, (u32 h, int *out)) { return get_paused(h, out); }
NATIVE(fmod, int, FMOD_ChannelGroup_GetVolume, (u32 h, float *out)) { return get_volume(h, out); }
NATIVE(fmod, int, FMOD_ChannelGroup_IsPlaying, (u32 h, int *out)) { return is_playing(h, out); }
NATIVE(fmod, int, FMOD_ChannelGroup_Stop, (u32 h)) { return stop_control(h); }
NATIVE(fmod, int, FMOD_Channel_SetVolume, (u32 h, float v)) { return set_volume(h, v); }
NATIVE(fmod, int, FMOD_Channel_SetPitch, (u32 h, float v)) { return set_pitch(h, v); }
NATIVE(fmod, int, FMOD_Channel_SetPan, (u32 h, float v)) { return set_pan(h, v); }
NATIVE(fmod, int, FMOD_Channel_SetPaused, (u32 h, int paused)) { return set_paused(h, paused); }
NATIVE(fmod, int, FMOD_Channel_SetMode, (u32 h, u32 mode)) { return set_mode(h, mode); }
NATIVE(fmod, int, FMOD_Channel_GetPaused, (u32 h, int *out)) { return get_paused(h, out); }
NATIVE(fmod, int, FMOD_Channel_GetVolume, (u32 h, float *out)) { return get_volume(h, out); }
NATIVE(fmod, int, FMOD_Channel_IsPlaying, (u32 h, int *out)) { return is_playing(h, out); }
NATIVE(fmod, int, FMOD_Channel_Stop, (u32 h)) { return stop_control(h); }
NATIVE(fmod, int, FMOD_Channel_GetPosition, (u32 h, u32 *out, u32 unit)) { *out = 0; CHANNEL; *out = unit == 1 ? (u32)(c->at * 1000 / c->snd->rate) : (u32)c->at; return OK; }
NATIVE(fmod, int, FMOD_Channel_SetPosition, (u32 h, u32 at, u32 unit)) { CHANNEL; double f = unit == 1 ? (double)at * c->snd->rate / 1000 : at; if (f >= (double)c->snd->frames) return ERR_INVALID_PARAM; c->at = f; return OK; }
