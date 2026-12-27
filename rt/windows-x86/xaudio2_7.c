// SPDX-License-Identifier: GPL-2.0-or-later
// XAudio2 2.7 (xaudio2_7.dll, the DirectX SDK of June 2010) for a 32-bit app: a COM class (CoCreateInstance of
// CLSID_XAudio2, ole32.c), whose engine is then initialised (IXAudio2::Initialize). The 64-bit bases' XAudio2 2.9 is
// rt/gdk/xaudio2.c: another vtable (2.7 has GetDeviceCount, GetDeviceDetails and Initialize, and no GetChannelMask),
// other structures (32-bit pointers, pack(1)), and stdcall methods.
// Source voices play PCM (8, 16, 24, 32 bits), 32-bit float and Microsoft's ADPCM at any rate, through each voice's volume, its
// channels' volumes and its output matrices, and those of the submix voices it is sent to, into the mixer's stereo
// (mixer.h). The engine works in passes of 10 ms, with its callbacks and each started voice's, as 2.9's does.
// ADPCM is decoded a block at a time while it plays (a song is minutes long, and its loop may start anywhere), with the
// format's seven standard pairs of coefficients. Its buffers are one stream of bytes: a block that a buffer's end cuts goes
// on at the next one's start (Super Meat Boy streams its songs, blocks of 140 bytes, in buffers of 102,400, each marked as
// the stream's end: found from what it submits, not measured on Windows). A voice that has played all it had, and
// FlushSourceBuffers, begin a new stream: the next buffer starts with a block of its own.
// Each CoCreateInstance gives an engine of its own, with its mastering voice, its voices and its callbacks. The last
// Release stops it: its voices play nothing and call nobody after that, and take their methods' calls until destroyed.
// A callback runs with the mixer's lock let go, as an app may hold a lock of its own that the callback wants while it calls
// a voice. DestroyVoice, StopEngine, UnregisterForCallbacks and the last Release wait for a callback under way on another thread.
// Not done: xWMA and XMA (such a voice is refused, XAUDIO2_E_INVALID_CALL), effects (reverb), filters, operation sets (a change
// is made at once): each says so once, or stops the run in strict mode.
// On a virtual clock the app's own thread mixes and the mixer hands no Cpu over (mixer.h): the callbacks run on that thread's.
#include <math.h>
#include "../windows/com.h"
#include "../mixer.h"

#define S_OK 0u
#define E_INVALIDARG 0x80070057u
#define E_NOINTERFACE 0x80004002u
#define REGDB_E_CLASSNOTREG 0x80040154u
#define XAUDIO2_E_INVALID_CALL 0x88960001u
#define RATE MIXER_RATE
#define PASS (RATE / 100)
enum { QMAX = 64, CHANNELS = 8, SENDS = 4, SOURCE = 0, SUBMIX = 1, MASTER = 2, END_OF_STREAM = 0x40, LOOP_INFINITE = 255 };

// ---- the vtables, from xaudio2.idl (mingw-w64, from Wine) at XAUDIO2_VER 7: the bytes hold `this` ----
static const ComMethod engine_methods[] = {{"QueryInterface", 12}, {"AddRef", 4}, {"Release", 4}, {"GetDeviceCount", 8}, {"GetDeviceDetails", 12}, {"Initialize", 12},
  {"RegisterForCallbacks", 8}, {"UnregisterForCallbacks", 8}, {"CreateSourceVoice", 32}, {"CreateSubmixVoice", 32}, {"CreateMasteringVoice", 28}, {"StartEngine", 4},
  {"StopEngine", 4}, {"CommitChanges", 8}, {"GetPerformanceData", 8}, {"SetDebugConfiguration", 12}};
#define VOICE_METHODS {"GetVoiceDetails", 8}, {"SetOutputVoices", 8}, {"SetEffectChain", 8}, {"EnableEffect", 12}, {"DisableEffect", 12}, {"GetEffectState", 12}, \
  {"SetEffectParameters", 20}, {"GetEffectParameters", 16}, {"SetFilterParameters", 12}, {"GetFilterParameters", 8}, {"SetOutputFilterParameters", 16}, \
  {"GetOutputFilterParameters", 12}, {"SetVolume", 12}, {"GetVolume", 8}, {"SetChannelVolumes", 16}, {"GetChannelVolumes", 12}, {"SetOutputMatrix", 24}, \
  {"GetOutputMatrix", 20}, {"DestroyVoice", 4}
static const ComMethod voice_methods[] = {VOICE_METHODS};
static const ComMethod source_methods[] = {VOICE_METHODS, {"Start", 12}, {"Stop", 12}, {"SubmitSourceBuffer", 12}, {"FlushSourceBuffers", 4}, {"Discontinuity", 4},
  {"ExitLoop", 8}, {"GetState", 8}, {"SetFrequencyRatio", 12}, {"GetFrequencyRatio", 8}, {"SetSourceSampleRate", 8}};
#define COUNT(a) (sizeof(a) / sizeof *(a))
static const ComInterface engine_iface = {"IXAudio2", "8bcf1f58-9fe7-4583-8ac6-e2adc465c8bb", engine_methods, COUNT(engine_methods)};
// (the names are one family: the methods every voice has are found by the same name in both tables)
static const ComInterface voice_iface = {"Voice", "", voice_methods, COUNT(voice_methods)};
static const ComInterface source_iface = {"Voice", "", source_methods, COUNT(source_methods)};

// ---- the voices ----
typedef struct { u32 flags, bytes, data, begin, length, loop_begin, loop_length, loop_count, context; u32 head, joined; } Buf;   // XAUDIO2_BUFFER (36 bytes);
// ADPCM: how many bytes of its first block came with the buffer before, and that block put together
enum { BUFFER_BYTES = 36 };
typedef struct Voice Voice; typedef struct Engine Engine;
typedef struct { Voice *to; int set; float m[CHANNELS * CHANNELS]; } Send;   // m[destination channel * source channels + source channel]
struct Voice {
  u32 vtbl, magic, kind, flags;
  u32 channels, rate, bits, tag, block, block_frames;   // block_frames: 1, or an ADPCM block's
  float volume, channel_volume[CHANNELS], ratio, most;   // most: the highest ratio, given when it was made
  u32 callback;
  Send sends[SENDS]; u32 send_count;
  Buf q[QMAX]; u32 qhead, qn;
  double pos, over;   // frames into the first buffer's data; how far past its last buffer's end a voice with none is
  int started, told_start, in_pass;
  u64 played; double played_part;
  s16 *pcm; u32 pcm_at[2]; u32 pcm_next;   // ADPCM: the two blocks decoded last, by their guest address
  u8 *part; u32 tail;   // ADPCM: the blocks put together, one for each place of the queue, then the `tail` bytes the last buffer left over
  Voice *next, *next_dead; Engine *engine;   // engine: 0 when that is gone
};
#define VMAGIC 0x37324158u
struct Engine { u32 vtbl, magic, refs; int on; u32 pass_left, calls[8], calls_n; Voice *voices, *master; Engine *next; };
#define EMAGIC 0x37324145u
static Engine *engines;   // (one that was released stays in the list, some hundred bytes)
#define lock() pthread_mutex_lock(&mixer_lock)
#define unlock() pthread_mutex_unlock(&mixer_lock)
Cpu *rt_this_cpu(void); void rt_clock_at_work(void);   // process.c
// a mix under way (one at a time: mixer.c), the voices destroyed during it, and whom a callback is running for
static int mixing; static Voice *dead; static const void *calling; static const Engine *calling_for; static pthread_t caller; static pthread_cond_t called = PTHREAD_COND_INITIALIZER;

static Engine *engine(u64 p) { Engine *e = (Engine *)GP(p); return p && e->magic == EMAGIC && e->refs ? e : 0; }
static Voice *voice(u64 p) { Voice *v = (Voice *)GP(p); return p && v->magic == VMAGIC ? v : 0; }
static void once(const char *what) {
  static const char *said[16]; static unsigned n;
  for (unsigned i = 0; i < n; i++) if (said[i] == what) return;
  if (n < 16) said[n++] = what;
  com_unsure("xaudio2_7: %s", what);
}
// (lock held, once: let go while the app's function runs, so a voice may be stopped, flushed or destroyed when this returns)
static void app_call(Cpu *c, const Engine *e, const void *whose, u32 object, int slot, u32 arg) {
  u32 fn = M32(M32(object) + 4 * slot); if (!fn) return;
  calling = whose; calling_for = e; caller = pthread_self(); unlock(); rt_clock_at_work();
  rt_guest_call(c, fn, object, arg, 0, 0);
  lock(); calling = 0; if (rt_clock_virtual()) rt_clock_release(&called); pthread_cond_broadcast(&called);
}
static void voice_call(Cpu *c, Voice *v, int slot, u32 arg) { if (v->callback && v->engine && v->engine->on) app_call(c, v->engine, v, v->callback, slot, arg); }
static void engine_call(Cpu *c, Engine *e, int slot) {
  u32 all[COUNT(e->calls)], n = e->calls_n; memcpy(all, e->calls, sizeof all);   // (one may take itself or another out while it is called)
  for (u32 i = 0; e->on && i < n; i++) for (u32 k = 0; k < e->calls_n; k++) if (e->calls[k] == all[i]) { app_call(c, e, e, all[i], slot, 0); break; }
}
// lock held: until no callback of `whose` (0: of any voice of the engine's, or of the engine) runs on another thread. One that ends
// its thread is waited for ever
static void called_out(const Engine *e, const void *whose) {
  ClockWait w = {0}; int virt = rt_clock_virtual();
  while (calling && (whose ? calling == whose : calling_for == e) && !pthread_equal(caller, pthread_self())) { if (virt) rt_clock_wait(&w, &mixer_lock, &called, &called, CLOCK_NEVER); else pthread_cond_wait(&called, &mixer_lock); }
  rt_clock_wait_end(&w);
}
static void voice_free(Voice *v) { if (mixing) { v->next_dead = dead; dead = v; } else { free(v->pcm); free(v->part); free(v); } }   // (lock held; the mix still holds it)

// ---- Microsoft's ADPCM: a block has, for each channel, its predictor, its step and its first two samples, then a nibble a
// sample, the channels in turn ----
static void adpcm_block(const Voice *v, const u8 *b, s16 *out) {
  static const s16 c1[7] = {256, 512, 0, 192, 240, 460, 392}, c2[7] = {0, -256, 0, 64, 0, -208, -232};
  static const s16 adapt[16] = {230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230};
  u32 n = v->channels; int k[2], delta[2], s1[2], s2[2];
  const u8 *p = b;
  for (u32 i = 0; i < n; i++) k[i] = *p++ % 7;
  for (u32 i = 0; i < n; i++, p += 2) delta[i] = (s16)(p[0] | p[1] << 8);
  for (u32 i = 0; i < n; i++, p += 2) s1[i] = (s16)(p[0] | p[1] << 8);
  for (u32 i = 0; i < n; i++, p += 2) s2[i] = (s16)(p[0] | p[1] << 8);
  for (u32 i = 0; i < n; i++) { out[i] = (s16)s2[i]; out[n + i] = (s16)s1[i]; }
  for (u32 at = 2 * n, half = 0; at < v->block_frames * n; at++, half ^= 1) {
    u32 i = at % n; int nib = half ? *p++ & 15 : *p >> 4, e = nib & 8 ? nib - 16 : nib;
    int x = (s1[i] * c1[k[i]] + s2[i] * c2[k[i]]) / 256 + e * delta[i];
    if (x > 32767) x = 32767; if (x < -32768) x = -32768;
    s2[i] = s1[i]; s1[i] = x; out[at] = (s16)x;
    delta[i] = adapt[nib] * delta[i] / 256; if (delta[i] < 16) delta[i] = 16; if (delta[i] > 1 << 21) delta[i] = 1 << 21;   // (no sound gets there: no overflow above)
  }
}
static u32 data_frames(const Voice *v, const Buf *b) { return (b->head + b->bytes) / v->block * v->block_frames; }
static u32 play_end(const Voice *v, const Buf *b) { u32 n = data_frames(v, b); return b->length && b->begin + b->length < n ? b->begin + b->length : n; }
static u32 loop_end(const Voice *v, const Buf *b) { u32 e = play_end(v, b); return b->loop_length && b->loop_begin + b->loop_length < e ? b->loop_begin + b->loop_length : e; }
static void frame(Voice *v, const Buf *b, u32 at, float *out) {
  if (v->tag == 2) {
    u32 k = at / v->block_frames, block = !k && b->head ? b->joined : b->data - b->head + k * v->block; int s = v->pcm_at[0] == block ? 0 : v->pcm_at[1] == block ? 1 : -1;
    if (s < 0) { s = (int)v->pcm_next; v->pcm_next ^= 1; v->pcm_at[s] = block; adpcm_block(v, (const u8 *)GP(block), v->pcm + (u32)s * v->block_frames * v->channels); }
    const s16 *p = v->pcm + ((u32)s * v->block_frames + at % v->block_frames) * v->channels;
    for (u32 i = 0; i < v->channels; i++) out[i] = p[i] / 32768.0f;
    return;
  }
  u32 p = b->data + at * v->block, w = v->bits / 8;
  for (u32 i = 0; i < v->channels; i++, p += w)
    out[i] = v->tag == 3 ? MF32(p) : w == 1 ? (M8(p) - 128.0f) / 128.0f : w == 2 ? (s16)M16(p) / 32768.0f
      : w == 3 ? (s32)((u32)M8(p) << 8 | (u32)M8(p + 1) << 16 | (u32)M8(p + 2) << 24) / 2147483648.0f : (s32)M32(p) / 2147483648.0f;
}

// ---- where a voice is heard: its sends' matrices, through submix voices, to the two speakers ----
static float level(const Voice *v, const Send *s, u32 to, u32 from) {
  if (s->set) return s->m[to * v->channels + from];
  u32 d = s->to->channels;
  if (v->channels == 1) return to < 2 ? 1.0f : 0.0f;   // one channel: both front speakers
  if (d == 1) return 1.0f / v->channels;
  return to == from ? 1.0f : 0.0f;
}
// adds what a frame of `v` with only channel `from` at 1 gives the speakers (depth: a submix voice sent to itself ends)
static void heard(const Voice *v, u32 from, float gain, float out[2], int depth) {
  gain *= v->volume * v->channel_volume[from];
  if (v->kind == MASTER) { if (from < 2) out[from] += gain; return; }
  if (gain == 0 || depth > 8) return;
  for (u32 i = 0; i < v->send_count; i++) { const Send *s = &v->sends[i]; for (u32 d = 0; d < s->to->channels; d++) { float l = level(v, s, d, from); if (l != 0) heard(s->to, d, gain * l, out, depth + 1); } }
}

// ---- the passes ----
static void retire(Cpu *c, Voice *v, double over) {   // the first buffer is done, `over` frames past its end: the next goes on from there, without a step
  u32 ctx = v->q[v->qhead].context, end = v->q[v->qhead].flags & END_OF_STREAM;
  v->qhead = (v->qhead + 1) % QMAX; v->qn--; v->told_start = 0;
  v->over = end ? 0 : over; if (v->qn) v->pos = v->q[v->qhead].begin + v->over;
  if (end) { v->played = 0; v->played_part = 0; }   // (counted from the stream's end)
  voice_call(c, v, 4, ctx); if (end) voice_call(c, v, 2, 0);
  if (!v->qn) v->tail = 0;   // (what is submitted from those two still goes on from this buffer)
}
static void play(Cpu *c, Voice *v, float *out, u32 n) {
  float g[CHANNELS][2]; memset(g, 0, sizeof g);
  for (u32 i = 0; i < v->channels; i++) heard(v, i, 1, g[i], 0);
  double step = (double)v->rate * v->ratio / RATE;
  for (u32 i = 0; i < n && v->qn && v->started;) {
    Buf *b = &v->q[v->qhead];
    if (!v->told_start) { v->told_start = 1; voice_call(c, v, 3, b->context); continue; }
    u32 end = b->loop_count ? loop_end(v, b) : play_end(v, b);
    if (v->pos >= end) {
      if (b->loop_count && end > b->loop_begin) {
        double over = v->pos - end; v->pos = b->loop_begin + fmod(over, end - b->loop_begin);
        if (b->loop_count != LOOP_INFINITE) b->loop_count--;
        voice_call(c, v, 5, b->context); continue;
      }
      retire(c, v, v->pos - end); continue;
    }
    u32 f0 = (u32)v->pos, f1 = f0 + 1; float t = (float)(v->pos - f0), a[CHANNELS], z[CHANNELS];
    const Buf *b1 = b;   // the frame after the last one: the loop's first, or the next buffer's
    if (f1 >= end) { if (b->loop_count && end > b->loop_begin) f1 = b->loop_begin; else if (v->qn > 1 && !(b->flags & END_OF_STREAM)) { b1 = &v->q[(v->qhead + 1) % QMAX]; f1 = b1->begin; } else f1 = f0; }
    frame(v, b, f0, a); if (t > 0) frame(v, b1, f1, z); else memcpy(z, a, sizeof z);
    for (u32 k = 0; k < v->channels; k++) { float x = a[k] + (z[k] - a[k]) * t; out[2 * i] += x * g[k][0]; out[2 * i + 1] += x * g[k][1]; }
    v->pos += step; v->played_part += step; u32 whole = (u32)v->played_part; v->played += whole; v->played_part -= whole;
    i++;
  }
}
static u32 lacks(const Voice *v) {   // the bytes a voice lacks for the pass about to start
  double need = (double)PASS * v->rate * v->ratio / RATE, have = 0;
  for (u32 i = 0; i < v->qn && have < need; i++) { const Buf *b = &v->q[(v->qhead + i) % QMAX]; if (b->loop_count) return 0; have += play_end(v, b) - (i ? b->begin : v->pos); }
  return have >= need ? 0 : (u32)ceil((need - have) / v->block_frames) * v->block;
}
static void mix_engine(Cpu *c, Engine *e, float *out, u32 n) {
  while (n && e->on) {
    if (!e->pass_left) {
      engine_call(c, e, 0);
      for (Voice *v = e->voices; v; v = v->next) if ((v->in_pass = v->kind == SOURCE && v->started)) voice_call(c, v, 0, lacks(v));
      if (!e->on) return;
      e->pass_left = PASS;
    }
    u32 k = n < e->pass_left ? n : e->pass_left;
    for (Voice *v = e->voices; v && e->master; v = v->next) if (v->kind == SOURCE && v->in_pass) play(c, v, out, k);
    out += 2 * k; n -= k; if (!e->on) return;
    if (!(e->pass_left -= k)) { for (Voice *v = e->voices; v; v = v->next) if (v->in_pass) { v->in_pass = 0; voice_call(c, v, 1, 0); } engine_call(c, e, 1); }
  }
}
static void mix(Cpu *c, float *out, u32 n, void *ctx) {
  (void)ctx;
  // (on a virtual clock this is inside a call the app made, Sleep or Present: what that call has put in the registers stays)
  u64 kept[3]; int own = !c; if (own) { if (!(c = rt_this_cpu())) return; kept[0] = R[RAX]; kept[1] = R[RCX]; kept[2] = R[RDX]; }
  mixing = 1; for (Engine *e = engines; e; e = e->next) mix_engine(c, e, out, n);
  mixing = 0; while (dead) { Voice *v = dead; dead = v->next_dead; voice_free(v); }
  if (own) { R[RAX] = kept[0]; R[RCX] = kept[1]; R[RDX] = kept[2]; }
}

// ---- the engine ----
// ole32.c: the object for CLSID_XAudio2 or CLSID_XAudio2Debug of 2.7, and the interface asked for
u32 rt_xaudio2_class(u64 clsid, u64 iid, u64 out) {
  if (!com_is_iid(clsid, "5a508685-a254-4fba-9b82-9a24b00306af") && !com_is_iid(clsid, "db05ea35-0329-4d4b-a53a-6dead03d3852")) return REGDB_E_CLASSNOTREG;
  if (!com_is_iid(iid, engine_iface.iid) && !com_is_iid(iid, "00000000-0000-0000-c000-000000000046")) return E_NOINTERFACE;
  Engine *e = (Engine *)GP(com_new("xaudio2_7", &engine_iface, sizeof *e)); e->magic = EMAGIC; e->refs = 1;
  lock(); Engine **p = &engines; while (*p) p = &(*p)->next; *p = e; unlock();   // (at the end: the engines are mixed in the order they were made)
  M32(out) = (u32)(uptr)e; return S_OK;
}
IMP(xaudio2_7, IXAudio2_QueryInterface) {
  if (!ARG(2)) { RET(0x80004003u); return; }
  if (!com_is_iid(ARG(1), engine_iface.iid) && !com_is_iid(ARG(1), "00000000-0000-0000-c000-000000000046")) { M32(ARG(2)) = 0; RET(E_NOINTERFACE); return; }
  Engine *e = engine(ARG(0)); if (!e) { RET(E_INVALIDARG); return; }
  lock(); e->refs++; unlock(); M32(ARG(2)) = (u32)ARG(0); RET(S_OK);
}
IMP(xaudio2_7, IXAudio2_AddRef) { Engine *e = engine(ARG(0)); lock(); u32 n = e ? ++e->refs : 0; unlock(); RET(n); }
IMP(xaudio2_7, IXAudio2_Release) {   // the last one: nothing plays and nobody is called any more
  Engine *e = engine(ARG(0)); if (!e) { RET(0); return; }
  lock(); u32 n = --e->refs;
  if (!n) {
    e->on = 0; e->calls_n = 0; called_out(e, 0);
    for (Voice *v = e->voices; v; v = v->next) { v->started = v->in_pass = 0; v->qn = 0; v->callback = 0; v->send_count = 0; v->engine = 0; }
    e->voices = e->master = 0;
  }
  unlock(); RET(n);
}
IMP(xaudio2_7, IXAudio2_GetDeviceCount) { if (!ARG(1)) { RET(E_INVALIDARG); return; } M32(ARG(1)) = 1; RET(S_OK); }
// (index, XAUDIO2_DEVICE_DETAILS *): the id and the name (256 characters each), the role, and a WAVEFORMATEXTENSIBLE
IMP(xaudio2_7, IXAudio2_GetDeviceDetails) {
  u32 d = (u32)ARG(2); if (ARG(1) || !d) { RET(E_INVALIDARG); return; }
  memset((void *)GP(d), 0, 1068);
  const char *name = "Speakers"; for (u32 i = 0; name[i]; i++) M16(d + 2 * i) = M16(d + 512 + 2 * i) = (u8)name[i];
  M32(d + 1024) = 15; u32 f = d + 1028;   // GlobalDefaultDevice
  M16(f) = 0xFFFE; M16(f + 2) = 2; M32(f + 4) = RATE; M32(f + 8) = RATE * 8; M16(f + 12) = 8; M16(f + 14) = 32; M16(f + 16) = 22;
  M16(f + 18) = 32; M32(f + 20) = 3; static const u8 is_float[16] = {3, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71}; memcpy((void *)GP(f + 24), is_float, 16);
  RET(S_OK);
}
#define ENGINE Engine *e = engine(ARG(0)); if (!e) { RET(E_INVALIDARG); return; }
IMP(xaudio2_7, IXAudio2_Initialize) { ENGINE lock(); e->on = 1; unlock(); RET(S_OK); }   // (flags, processor): it is started then
IMP(xaudio2_7, IXAudio2_RegisterForCallbacks) {
  ENGINE if (!ARG(1)) { RET(E_INVALIDARG); return; }
  lock(); int room = e->calls_n < COUNT(e->calls); if (room) e->calls[e->calls_n++] = (u32)ARG(1); unlock();
  RET(room ? S_OK : 0x8007000Eu);
}
IMP(xaudio2_7, IXAudio2_UnregisterForCallbacks) {
  Engine *e = engine(ARG(0)); if (!e) return;
  lock(); called_out(e, e);
  for (u32 i = 0; i < e->calls_n; i++) if (e->calls[i] == (u32)ARG(1)) { e->calls_n--; memmove(e->calls + i, e->calls + i + 1, (e->calls_n - i) * sizeof *e->calls); break; }
  unlock();
}
IMP(xaudio2_7, IXAudio2_StartEngine) { ENGINE lock(); e->on = 1; unlock(); RET(S_OK); }
IMP(xaudio2_7, IXAudio2_StopEngine) { Engine *e = engine(ARG(0)); if (!e) return; lock(); e->on = 0; called_out(e, 0); unlock(); }
IMP(xaudio2_7, IXAudio2_CommitChanges) { RET(S_OK); }
IMP(xaudio2_7, IXAudio2_GetPerformanceData) {   // the voices are counted; no time and no memory is
  Engine *e = engine(ARG(0)); u32 d = (u32)ARG(1); if (!e || !d) return; memset((void *)GP(d), 0, 64); u32 on = 0, all = 0, sub = 0;
  lock(); for (Voice *v = e->voices; v; v = v->next) { if (v->kind == SOURCE) { all++; on += v->started && v->qn; } sub += v->kind == SUBMIX; } unlock();
  M32(d + 36) = on; M32(d + 40) = all; M32(d + 44) = sub;
}
IMP(xaudio2_7, IXAudio2_SetDebugConfiguration) {}

// XAUDIO2_VOICE_SENDS (0: to the mastering voice): a count, then { flags, voice } each. With the lock held
static u32 set_sends(Voice *v, u32 list) {
  Send s[SENDS]; memset(s, 0, sizeof s); u32 n = 0;
  Engine *e = v->engine; if (!e) return XAUDIO2_E_INVALID_CALL;
  if (!list) { if (!e->master) return XAUDIO2_E_INVALID_CALL; s[n++].to = e->master; }
  else {
    u32 count = M32(list), at = M32(list + 4); if (count > SENDS) { once("a voice with more than four sends"); return E_INVALIDARG; }
    for (; n < count; n++) { if (M32(at + 8 * n)) once("a send with a filter"); if (!(s[n].to = voice(M32(at + 8 * n + 4))) || s[n].to->kind == SOURCE || s[n].to->engine != e) return E_INVALIDARG; }
  }
  memcpy(v->sends, s, sizeof s); v->send_count = n; return S_OK;
}
static Voice *voice_new(Engine *e, int kind, u32 channels, u32 rate, u32 flags) {
  Voice *v = calloc(1, sizeof *v);
  v->vtbl = com_vtable("xaudio2_7", kind == SOURCE ? &source_iface : &voice_iface); v->magic = VMAGIC; v->kind = (u32)kind; v->flags = flags; v->engine = e;
  v->channels = channels; v->rate = rate; v->volume = v->ratio = 1; v->block_frames = 1;
  for (u32 i = 0; i < CHANNELS; i++) v->channel_volume[i] = 1;
  return v;
}
static void link_voice(Voice *v) { v->next = v->engine->voices; v->engine->voices = v; }
IMP(xaudio2_7, IXAudio2_CreateSourceVoice) {   // (&voice, format, flags, the highest ratio, callback, sends, effects)
  ENGINE u32 f = (u32)ARG(2); if (!ARG(1) || !f) { RET(E_INVALIDARG); return; }
  M32(ARG(1)) = 0;
  u32 tag = M16(f), ch = M16(f + 2), block = M16(f + 12), bits = M16(f + 14);
  if (tag == 0xFFFE && M16(f + 16) >= 22) tag = M16(f + 24);   // WAVEFORMATEXTENSIBLE: the subformat
  int ok = ch && ch <= CHANNELS && block && (tag == 1 ? bits >= 8 && bits <= 32 && !(bits & 7) && block == ch * bits / 8 : tag == 3 ? bits == 32 && block == ch * 4 : tag == 2 && ch <= 2 && block > 7 * ch);
  if (!ok) { rt_log("xaudio2_7: a source voice of format 0x%x (%u channels, %u bits, blocks of %u) is not played", tag, ch, bits, block); RET(XAUDIO2_E_INVALID_CALL); return; }
  if (ARG(7) && M32(ARG(7))) once("effects are not applied");
  Voice *v = voice_new(e, SOURCE, ch, M32(f + 4), (u32)ARG(3));
  u32 most = (u32)ARG(4); memcpy(&v->most, &most, 4); if (!(v->most >= 1 / 1024.0f)) v->most = 1 / 1024.0f; if (v->most > 1024) v->most = 1024;
  v->tag = tag; v->bits = bits; v->block = block; v->callback = (u32)ARG(5);
  if (tag == 2) {
    v->block_frames = (block - 7 * ch) * 2 / ch + 2; v->pcm = malloc(2ull * 2 * v->block_frames * ch);
    u32 says = M16(f + 16) >= 2 ? M16(f + 18) : 0;   // wSamplesPerBlock, which may leave a block's last samples out
    if (says && says != v->block_frames) once("ADPCM whose blocks are not full");
  }
  lock(); u32 hr = set_sends(v, (u32)ARG(6)); if (hr == S_OK) link_voice(v); unlock();
  if (hr != S_OK) { free(v->pcm); free(v->part); free(v); RET(hr); return; }
  if (rt_trace) rt_log("xaudio2_7: a source voice: format %u, %u channels, %u Hz, %u bits, blocks of %u (%u frames)", tag, ch, v->rate, bits, block, v->block_frames);
  M32(ARG(1)) = (u32)(uptr)v; RET(S_OK);
}
IMP(xaudio2_7, IXAudio2_CreateSubmixVoice) {   // (&voice, channels, rate, flags, stage, sends, effects)
  ENGINE u32 ch = (u32)ARG(2); if (!ARG(1) || !ch || ch > CHANNELS) { RET(E_INVALIDARG); return; }
  if (ARG(7) && M32(ARG(7))) once("effects are not applied");
  Voice *v = voice_new(e, SUBMIX, ch, (u32)ARG(3), (u32)ARG(4));
  lock(); u32 hr = set_sends(v, (u32)ARG(6)); if (hr == S_OK) link_voice(v); unlock();
  if (hr != S_OK) free(v);
  M32(ARG(1)) = hr == S_OK ? (u32)(uptr)v : 0; RET(hr);
}
IMP(xaudio2_7, IXAudio2_CreateMasteringVoice) {   // (&voice, channels, rate, flags, device, effects): 0 channels or rate, the device's
  ENGINE u32 ch = (u32)ARG(2) ? (u32)ARG(2) : 2; if (!ARG(1) || ch > CHANNELS || ARG(5)) { RET(E_INVALIDARG); return; }
  if (ARG(6) && M32(ARG(6))) once("effects are not applied");
  lock(); if (e->master) { unlock(); M32(ARG(1)) = 0; RET(XAUDIO2_E_INVALID_CALL); return; }   // an engine has one
  Voice *v = e->master = voice_new(e, MASTER, ch, (u32)ARG(3) ? (u32)ARG(3) : RATE, (u32)ARG(4)); link_voice(v); unlock();
  static int added; if (!added) { added = 1; mixer_add_source(mix, 0); } mixer_start();
  M32(ARG(1)) = (u32)(uptr)v; RET(S_OK);
}

// ---- every voice ----
IMP(xaudio2_7, Voice_GetVoiceDetails) { Voice *v = voice(ARG(0)); u32 d = (u32)ARG(1); if (!v || !d) return; M32(d) = v->flags; M32(d + 4) = v->channels; M32(d + 8) = v->rate; }
IMP(xaudio2_7, Voice_SetOutputVoices) { Voice *v = voice(ARG(0)); if (!v || v->kind == MASTER) { RET(XAUDIO2_E_INVALID_CALL); return; } lock(); u32 hr = set_sends(v, (u32)ARG(1)); unlock(); RET(hr); }
IMP(xaudio2_7, Voice_SetEffectChain) { if (ARG(1) && M32(ARG(1))) once("effects are not applied"); RET(S_OK); }
IMP(xaudio2_7, Voice_EnableEffect) { RET(XAUDIO2_E_INVALID_CALL); }    // no voice has an effect
IMP(xaudio2_7, Voice_DisableEffect) { RET(XAUDIO2_E_INVALID_CALL); }
IMP(xaudio2_7, Voice_GetEffectState) { if (ARG(2)) M32(ARG(2)) = 0; }
IMP(xaudio2_7, Voice_SetEffectParameters) { RET(XAUDIO2_E_INVALID_CALL); }
IMP(xaudio2_7, Voice_GetEffectParameters) { RET(XAUDIO2_E_INVALID_CALL); }
IMP(xaudio2_7, Voice_SetFilterParameters) { once("filters are not applied"); RET(S_OK); }
IMP(xaudio2_7, Voice_GetFilterParameters) { if (ARG(1)) { M32(ARG(1)) = 0; MF32(ARG(1) + 4) = 1; MF32(ARG(1) + 8) = 1; } }   // a low-pass that lets all through
IMP(xaudio2_7, Voice_SetOutputFilterParameters) { once("filters are not applied"); RET(S_OK); }
IMP(xaudio2_7, Voice_GetOutputFilterParameters) { if (ARG(2)) { M32(ARG(2)) = 0; MF32(ARG(2) + 4) = 1; MF32(ARG(2) + 8) = 1; } }
IMP(xaudio2_7, Voice_SetVolume) { Voice *v = voice(ARG(0)); if (!v) { RET(XAUDIO2_E_INVALID_CALL); return; } u32 x = (u32)ARG(1); lock(); memcpy(&v->volume, &x, 4); unlock(); RET(S_OK); }
IMP(xaudio2_7, Voice_GetVolume) { Voice *v = voice(ARG(0)); if (ARG(1)) MF32(ARG(1)) = v ? v->volume : 1; }
IMP(xaudio2_7, Voice_SetChannelVolumes) {   // (channels, volumes, operation set)
  Voice *v = voice(ARG(0)); if (!v || !ARG(2) || (u32)ARG(1) != v->channels) { RET(E_INVALIDARG); return; }
  lock(); for (u32 i = 0; i < v->channels; i++) v->channel_volume[i] = MF32(ARG(2) + 4 * i); unlock(); RET(S_OK);
}
IMP(xaudio2_7, Voice_GetChannelVolumes) { Voice *v = voice(ARG(0)); if (v && ARG(2)) for (u32 i = 0; i < (u32)ARG(1) && i < v->channels; i++) MF32(ARG(2) + 4 * i) = v->channel_volume[i]; }
static Send *send_to(Voice *v, u32 to) { if (!to) return v->send_count == 1 ? v->sends : 0; for (u32 i = 0; i < v->send_count; i++) if ((u32)(uptr)v->sends[i].to == to) return &v->sends[i]; return 0; }
IMP(xaudio2_7, Voice_SetOutputMatrix) {   // (destination, source channels, destination channels, levels, operation set)
  Voice *v = voice(ARG(0)); if (!v || !ARG(4)) { RET(E_INVALIDARG); return; }
  lock(); Send *s = send_to(v, (u32)ARG(1)); u32 hr = !s || (u32)ARG(2) != v->channels || (u32)ARG(3) != s->to->channels ? XAUDIO2_E_INVALID_CALL : S_OK;
  if (hr == S_OK) { for (u32 i = 0; i < v->channels * s->to->channels; i++) s->m[i] = MF32(ARG(4) + 4 * i); s->set = 1; }
  unlock(); RET(hr);
}
IMP(xaudio2_7, Voice_GetOutputMatrix) {
  Voice *v = voice(ARG(0)); if (!v || !ARG(4)) return;
  lock(); Send *s = send_to(v, (u32)ARG(1));
  if (s && (u32)ARG(2) == v->channels && (u32)ARG(3) == s->to->channels) for (u32 d = 0; d < s->to->channels; d++) for (u32 k = 0; k < v->channels; k++) MF32(ARG(4) + 4 * (d * v->channels + k)) = level(v, s, d, k);
  unlock();
}
IMP(xaudio2_7, Voice_DestroyVoice) {   // a voice others are sent to stays, as XAudio2 leaves it
  Voice *v = voice(ARG(0)); if (!v) return;
  lock(); Engine *e = v->engine;
  for (Voice *o = e ? e->voices : 0; o; o = o->next) for (u32 i = 0; i < o->send_count; i++) if (o->sends[i].to == v) { unlock(); rt_log("xaudio2_7: DestroyVoice of a voice another is sent to: it stays"); return; }
  for (Voice **p = e ? &e->voices : &v; e && *p; p = &(*p)->next) if (*p == v) { *p = v->next; break; }
  if (e && e->master == v) e->master = 0;
  v->started = v->in_pass = 0; v->qn = 0; v->callback = 0; called_out(v->engine, v);   // (nobody is called for it any more when this returns)
  v->magic = 0; voice_free(v);
  unlock();
}

// ---- source voices ----
IMP(xaudio2_7, Voice_Start) { Voice *v = voice(ARG(0)); if (!v) { RET(XAUDIO2_E_INVALID_CALL); return; } lock(); v->started = 1; unlock(); RET(S_OK); }
IMP(xaudio2_7, Voice_Stop) { Voice *v = voice(ARG(0)); if (!v) { RET(XAUDIO2_E_INVALID_CALL); return; } lock(); v->started = 0; unlock(); RET(S_OK); }
IMP(xaudio2_7, Voice_SubmitSourceBuffer) {   // (XAUDIO2_BUFFER *, XAUDIO2_BUFFER_WMA *)
  Voice *v = voice(ARG(0)); u32 b = (u32)ARG(1); if (!v || !b || ARG(2)) { RET(E_INVALIDARG); return; }
  Buf q = {0}; memcpy(&q, (const void *)GP(b), BUFFER_BYTES);
  lock(); if (v->tag == 2) q.head = v->tail;   // (0 when the voice had played all it had: retire)
  u32 n = data_frames(v, &q);
  if (!q.data || !n || q.begin >= n || (u64)q.begin + q.length > n || (q.loop_count && (q.loop_begin >= n || (u64)q.loop_begin + q.loop_length > n))) {
    unlock(); rt_log("xaudio2_7: a buffer refused: %u bytes (%u frames), play %u+%u, loop %u+%u x%u", q.bytes, n, q.begin, q.length, q.loop_begin, q.loop_length, q.loop_count); RET(XAUDIO2_E_INVALID_CALL); return; }
  int room = v->qn < QMAX;
  if (room && v->tag == 2) {
    u32 left = (q.head + q.bytes) % v->block; if (left && !v->part) v->part = malloc((size_t)(QMAX + 1) * v->block);
    u8 *tail = v->part + (size_t)QMAX * v->block, *joined = v->part + (size_t)((v->qhead + v->qn) % QMAX) * v->block; const u8 *data = (const u8 *)GP(q.data);
    if (q.head) { memcpy(joined, tail, q.head); memcpy(joined + q.head, data, v->block - q.head); q.joined = (u32)(uptr)joined; }
    if (left) memcpy(tail, data + q.bytes - left, left);
    v->tail = left;
  }
  if (room) { if (!v->qn) { v->pos = q.begin + v->over; v->over = 0; } v->pcm_at[0] = v->pcm_at[1] = 0; v->q[(v->qhead + v->qn++) % QMAX] = q; }   // (the memory may hold other sound than when its blocks were decoded)
  unlock(); RET(room ? S_OK : XAUDIO2_E_INVALID_CALL);
}
IMP(xaudio2_7, Voice_FlushSourceBuffers) {   // the buffer being played stays while the voice is started
  Voice *v = voice(ARG(0)); if (!v) { RET(XAUDIO2_E_INVALID_CALL); return; }
  lock(); u32 keep = v->started && v->qn && v->told_start; u32 gone[QMAX], n = 0;
  for (u32 i = keep; i < v->qn; i++) gone[n++] = v->q[(v->qhead + i) % QMAX].context;
  v->qn = keep; v->tail = 0; if (!keep) { v->told_start = 0; v->over = 0; }
  u32 object = v->callback; unlock();   // (its functions run with no lock held: the app may destroy the voice in one)
  for (u32 i = 0; object && i < n; i++) { u32 fn = M32(M32(object) + 16); if (fn) rt_guest_call(c, fn, object, gone[i], 0, 0); }
  RET(S_OK);
}
IMP(xaudio2_7, Voice_Discontinuity) { Voice *v = voice(ARG(0)); if (v) { lock(); if (v->qn) v->q[(v->qhead + v->qn - 1) % QMAX].flags |= END_OF_STREAM; unlock(); } RET(S_OK); }
IMP(xaudio2_7, Voice_ExitLoop) { Voice *v = voice(ARG(0)); if (v) { lock(); if (v->qn) v->q[v->qhead].loop_count = 0; unlock(); } RET(S_OK); }
IMP(xaudio2_7, Voice_GetState) {   // (XAUDIO2_VOICE_STATE *): the first buffer's context, the buffers queued, the samples played
  Voice *v = voice(ARG(0)); u32 s = (u32)ARG(1); if (!v || !s) return;
  lock(); M32(s) = v->qn ? v->q[v->qhead].context : 0; M32(s + 4) = v->qn; M64(s + 8) = v->played; unlock();
}
IMP(xaudio2_7, Voice_SetFrequencyRatio) {
  Voice *v = voice(ARG(0)); if (!v) { RET(XAUDIO2_E_INVALID_CALL); return; }
  u32 x = (u32)ARG(1); float r; memcpy(&r, &x, 4); if (!(r >= 1 / 1024.0f)) r = 1 / 1024.0f; if (r > v->most) r = v->most;
  lock(); v->ratio = r; unlock(); RET(S_OK);
}
IMP(xaudio2_7, Voice_GetFrequencyRatio) { Voice *v = voice(ARG(0)); if (ARG(1)) MF32(ARG(1)) = v ? v->ratio : 1; }
IMP(xaudio2_7, Voice_SetSourceSampleRate) { Voice *v = voice(ARG(0)); if (!v || !(u32)ARG(1)) { RET(E_INVALIDARG); return; } lock(); v->rate = (u32)ARG(1); unlock(); RET(S_OK); }
