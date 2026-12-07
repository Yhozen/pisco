// SPDX-License-Identifier: GPL-2.0-or-later
// The Android runtime's host (docs/android.md): what the one Android process on the machine asks of the page or
// Node, through one port. The process (android/launcher/host_machine.c, libpisco_host.so) writes a call's number to
// port 0xE6 with its arguments in RDI, RSI, RDX, R10 and R8, as for a system call, and finds the result in RAX. No
// kernel driver is involved: the machine's port I/O reaches the runtime from any ring, and the arguments' addresses
// are the process's own, read and written through its page tables (machine_user_read).
//
//   1 init                          -> the interface's version (1)
//   2 screen                        -> width | height << 16 | dpi << 32 (SW_SCREEN=<w>x<h>@<dpi>, default 960x540@160)
//   3 present(rgba, w, h, stride)   a frame: rows of RGBA (premultiplied); to the GPU ring as a texture the page shows,
//                                   and to the host's frame_dump (Node: SW_SHOT=<file.png> keeps the last one)
//   4 poll(event)                   -> 1 and the next input event written at `event` (struct pisco_event), or 0
//   5 log(priority, tag, text)      a log line on the host's console
//   6 video_open(mime, len, w | h << 16) -> a decoder's id (MediaCodec's, pisco.android.Media): the host decodes
//   7 video_queue(id, data, len, pts)    an access unit (Annex B) and its time in microseconds
//   8 video_frame(id, pts, rgba)         -> 1 and the frame for pts (the latest at or before it) as w x h RGBA at
//                                        `rgba`, or 0 when there is none newer than the one given last
//   9 video_flush(id), 10 video_close(id)
//  11 adec_open(rate | channels << 32, csd, csd_len) -> an AAC decoder's id (MediaCodec's), or -1 when the host decodes
//                                        none; csd is the stream's AudioSpecificConfig
//  12 adec_queue(id, data, len, pts)    an AAC frame (raw, as MP4 and MediaCodec carry it)
//  13 adec_pcm(id, dst, cap)            -> bytes of 16-bit PCM decoded (whole frames, at most cap) written at `dst`
//  14 adec_flush(id), 15 adec_close(id)
//  16 sound(pcm, bytes, rate | channels << 32 | encoding << 40)   what an AudioTrack plays (encoding: Android's,
//                                        2 16-bit, 4 float), to the sound output
//  17 video_codecs                      -> the video the host decodes: 1 H.264, 2 HEVC (SW_VIDEO_CODECS, default
//                                        "avc,hevc"; the page sets it from what its WebCodecs decodes)
#include "rt.h"
#include "gpu_ring.h"
#include "../microvm-x64/machine.h"

HOST("frame_dump") void host_frame_dump(u32 pixels, u32 width, u32 height, u32 frame);
// the host's decoders (web/run-node.mjs: ffmpeg): it writes each decoded frame into the decoder's ring
HOST("video_open") void host_video_open(u32 id, u32 mime, u32 mime_len, u32 width, u32 height, u32 ring);
HOST("video_queue") void host_video_queue(u32 id, u32 data, u32 len, s64 pts);
HOST("video_flush") void host_video_flush(u32 id);
HOST("video_close") void host_video_close(u32 id);
HOST("android_input_open") void host_android_input_open(u32 ring);   // the host writes input events there

// the events the host writes (web/run-node.mjs, web/browser/main.js): a ring of 256 slots after a header of
// four i32 (written, read, capacity, 0); a slot is pisco_host.h's struct pisco_event, 96 bytes
// (88 bytes of event in a 96-byte slot: the hosts write the slots 96 bytes apart)
typedef struct { s32 type, action; float x, y; s32 keycode, meta; char text[64]; } Event;
typedef struct { Event e; char pad[96 - sizeof(Event)]; } Slot;
_Static_assert(sizeof(Slot) == 96, "an input slot is 96 bytes");
typedef struct { volatile s32 written, read, cap, pad; Slot ev[256]; } Ring;
static Ring *ring;

static u32 screen_w = 960, screen_h = 540, screen_dpi = 160;
static void screen_init(void) {
  static int done; if (done) return; done = 1;
  const char *e = getenv("SW_SCREEN"); unsigned w, h, d;
  if (e && sscanf(e, "%ux%u@%u", &w, &h, &d) == 3 && w >= 160 && h >= 120 && w <= 4096 && h <= 4096) { screen_w = w; screen_h = h; screen_dpi = d; }
}

static u32 texture, tex_w, tex_h; static u64 frames; static u8 *pixels;
static void present(Cpu *c, u64 va, u32 w, u32 h, u32 stride) {
  if (!w || !h || w > 4096 || h > 4096 || stride < w * 4) return;
  if (!texture || w != tex_w || h != tex_h) {
    texture = texture ? texture + 1 : 0x7101; tex_w = w; tex_h = h;
    u32 r[14] = { texture, 2, 28, tex_w, 0, tex_h, 1, 1, 1, 0, 0, 0, 0, 0 };   // a 2D RGBA8 texture (DXGI_FORMAT_R8G8B8A8_UNORM)
    rt_gpu_rec_words(GPU_R_RESOURCE, r, 14);
    free(pixels); pixels = malloc((size_t)w * h * 4);
  }
  u32 pitch = w * 4;
  for (u32 y = 0; y < h; y++) if (!machine_user_read(c, va + (u64)y * stride, pixels + (size_t)y * pitch, pitch)) return;
  u8 *p = rt_gpu_rec_begin(GPU_R_WRITE_TEXTURE, 36 + h * pitch); u32 *q = (u32 *)p;
  q[0] = texture; q[1] = 0; q[2] = 0; q[3] = 0; q[4] = 0; q[5] = w; q[6] = h; q[7] = 1; q[8] = pitch;
  memcpy(p + 36, pixels, (size_t)h * pitch);
  rt_gpu_rec_end_quiet();
  rt_gpu_present(texture, ++frames, 0);
  host_frame_dump((u32)(uptr)pixels, w, h, (u32)frames);
}

static int poll_event(Cpu *c, u64 va) {
  if (!ring) { ring = calloc(1, sizeof *ring); ring->cap = 256; host_android_input_open((u32)(uptr)ring); }
  s32 r = ring->read; if (__atomic_load_n(&ring->written, __ATOMIC_ACQUIRE) == r) return 0;
  Event e = ring->ev[(u32)r % 256].e; e.text[63] = 0;
  __atomic_store_n(&ring->read, r + 1, __ATOMIC_RELEASE);
  return machine_user_write(c, va, &e, sizeof e) ? 1 : 0;
}

// ---- video: a decoder's frames, in a ring the host writes: {s32 written, s32 read, s32 pad[2], s64 pts[VF]}, then VF
// frames of w x h RGBA. The host writes a frame's pixels and its time, then counts it written. `read` is the frame
// chosen last: the host does not write over it or anything after it, and waits (the player renders a frame seconds
// after it queued it, and the decoder would have gone on that far). ----
enum { VF = 8, MAX_DEC = 8 };
typedef struct { volatile s32 written, read, pad[2]; s64 pts[VF]; } VRing;
typedef struct { VRing *ring; u8 *pixels; size_t size; u32 w, h; s32 given; int open; } Dec;
static Dec decs[MAX_DEC];
static s64 video_open(Cpu *c, u64 mime, u64 len, u64 wh) {
  char m[64] = ""; if (len >= sizeof m) return -1; machine_user_read(c, mime, m, (unsigned)len);
  u32 w = (u32)(wh & 0xFFFF), h = (u32)(wh >> 16 & 0xFFFF); if (!w || !h || w > 4096 || h > 4096) return -1;
  for (u32 id = 0; id < MAX_DEC; id++) {
    if (decs[id].open) continue;
    Dec *d = &decs[id]; size_t need = sizeof(VRing) + (size_t)VF * w * h * 4;
    if (need > d->size) { VRing *r = calloc(1, need); if (!r) return -1; d->ring = r; d->size = need; }   // (a smaller one is left: see video_close)
    memset(d->ring, 0, sizeof(VRing));
    d->pixels = (u8 *)(d->ring + 1); d->w = w; d->h = h; d->given = -1; d->open = 1;
    host_video_open(id, (u32)(uptr)m, (u32)len, w, h, (u32)(uptr)d->ring);
    return id;
  }
  return -1;
}
static void video_queue(Cpu *c, u64 id, u64 data, u64 len, s64 pts) {
  if (id >= MAX_DEC || !decs[id].open || !len || len > (32u << 20)) return;
  u8 *b = malloc(len); if (!b) return;
  if (machine_user_read(c, data, b, (unsigned)len)) host_video_queue((u32)id, (u32)(uptr)b, (u32)len, pts);
  free(b);
}
static int video_frame(Cpu *c, u64 id, s64 pts, u64 dst) {
  if (id >= MAX_DEC || !decs[id].open) return 0;
  Dec *d = &decs[id]; s32 n = __atomic_load_n(&d->ring->written, __ATOMIC_ACQUIRE); if (n <= 0) return 0;
  s32 best = -1, first = n > VF ? n - VF : 0;
  for (s32 k = first; k < n; k++) { s64 t = d->ring->pts[k % VF]; if (t <= pts && (best < 0 || t >= d->ring->pts[best % VF])) best = k; }
  if (best < 0) best = first;   // (none yet at or before it: the earliest there is)
  __atomic_store_n(&d->ring->read, best, __ATOMIC_RELEASE);   // (the ones before it are done with)
  if (best == d->given) return 0;
  d->given = best;
  return machine_user_write(c, dst, d->pixels + (size_t)(best % VF) * d->w * d->h * 4, d->w * d->h * 4) ? 1 : 0;
}
static void video_flush(u64 id) { if (id < MAX_DEC && decs[id].open) { host_video_flush((u32)id); decs[id].given = -1; } }
// A closed decoder's ring is kept for the next in its place: the host may still be writing a frame into it (its
// messages arrive later than this), so it is never freed while the machine runs
static void video_close(u64 id) { if (id < MAX_DEC && decs[id].open) { host_video_close((u32)id); decs[id].open = 0; } }

// ---- audio: AAC decoders the host runs, each with a ring of the PCM it decoded: {u32 written, u32 read, u32 cap,
// u32 pad}, then cap bytes of 16-bit samples at the stream's rate and channels; byte counts, which wrap. The host
// writes no further than cap past `read`. ----
HOST("adec_open") u32 host_adec_open(u32 id, u32 rate, u32 channels, u32 csd, u32 csd_len, u32 ring);   // 1 when the host decodes
HOST("adec_queue") void host_adec_queue(u32 id, u32 data, u32 len, s64 pts);
HOST("adec_flush") void host_adec_flush(u32 id);
HOST("adec_close") void host_adec_close(u32 id);
enum { PCM_CAP = 1 << 20, MAX_ADEC = 4 };
typedef struct { volatile u32 written, read, cap, pad; u8 data[PCM_CAP]; } PRing;
typedef struct { PRing *ring; u32 frame; int open; } ADec;
static ADec adecs[MAX_ADEC];
static s64 adec_open(Cpu *c, u64 rate_ch, u64 csd, u64 csd_len) {
  u32 rate = (u32)rate_ch, ch = (u32)(rate_ch >> 32); u8 cfg[64];
  if (csd_len > sizeof cfg || !rate || rate > 192000 || !ch || ch > 8) return -1;
  if (csd_len && !machine_user_read(c, csd, cfg, (unsigned)csd_len)) return -1;
  for (u32 id = 0; id < MAX_ADEC; id++) {
    ADec *a = &adecs[id]; if (a->open) continue;
    if (!a->ring && !(a->ring = calloc(1, sizeof(PRing)))) return -1;   // (kept for the next, as a video ring is)
    a->ring->written = a->ring->read = 0; a->ring->cap = PCM_CAP; a->frame = 2 * ch;
    if (!host_adec_open(id, rate, ch, (u32)(uptr)cfg, (u32)csd_len, (u32)(uptr)a->ring)) return -1;
    a->open = 1;
    return id;
  }
  return -1;
}
static void adec_queue(Cpu *c, u64 id, u64 data, u64 len, s64 pts) {
  if (id >= MAX_ADEC || !adecs[id].open || !len || len > (1u << 20)) return;
  u8 *b = malloc(len); if (!b) return;
  if (machine_user_read(c, data, b, (unsigned)len)) host_adec_queue((u32)id, (u32)(uptr)b, (u32)len, pts);
  free(b);
}
static s64 adec_pcm(Cpu *c, u64 id, u64 dst, u64 cap) {
  if (id >= MAX_ADEC || !adecs[id].open) return 0;
  ADec *a = &adecs[id]; PRing *r = a->ring;
  u32 rd = r->read, n = __atomic_load_n(&r->written, __ATOMIC_ACQUIRE) - rd;
  if (n > cap) n = (u32)cap;
  n -= n % a->frame;
  u32 at = rd % PCM_CAP, first = n < PCM_CAP - at ? n : PCM_CAP - at;
  if (n && (!machine_user_write(c, dst, r->data + at, first) || (n > first && !machine_user_write(c, dst + first, r->data, n - first)))) return 0;
  __atomic_store_n(&r->read, rd + n, __ATOMIC_RELEASE);
  return n;
}
static void adec_flush(u64 id) { if (id < MAX_ADEC && adecs[id].open) { host_adec_flush((u32)id); adecs[id].ring->read = adecs[id].ring->written; } }
static void adec_close(u64 id) { if (id < MAX_ADEC && adecs[id].open) { host_adec_close((u32)id); adecs[id].open = 0; } }

// ---- the sound output: what the AudioTracks play, as 48 kHz stereo float frames in a ring the host plays, laid out
// as rt/mixer.c's (16 words: frames written, the host's read position, capacity, rate, channels; then the frames).
// The page plays it (an AudioWorklet); SW_AUDIO_WAV=<file> makes Node write it to a WAV file. A rate other than
// 48 kHz is resampled (linear). ----
HOST("audio_open") void host_audio_open(u32 ring);
HOST("audio_dump") void host_audio_dump(const float *frames, u32 n);
enum { OUT_FRAMES = 16384 };
static u32 *out; static float *out_data; static int out_dump;
static float res_prev[2]; static double res_t;   // the last input frame, and where the next output frame is after it
static void out_append(const float *f, u32 n) {
  u32 w = out[0];
  for (u32 i = 0; i < n; i++) { u32 at = (w + i) % OUT_FRAMES; out_data[2 * at] = f[2 * i]; out_data[2 * at + 1] = f[2 * i + 1]; }
  __atomic_store_n(&out[0], w + n, __ATOMIC_RELEASE);
  if (out_dump) host_audio_dump(f, n);
}
// n stereo frames at `rate` into the ring at 48 kHz
static void out_push(const float *in, u32 n, u32 rate) {
  if (rate == 48000) { out_append(in, n); return; }
  float o[2 * 256]; u32 m = 0; double step = rate / 48000.0;
  for (; res_t < n; res_t += step) {   // (position t: 0 is res_prev, k is in[k - 1])
    u32 i = (u32)res_t; float a = (float)(res_t - i);
    const float *l = i ? in + 2 * (i - 1) : res_prev, *r = in + 2 * i;
    o[2 * m] = l[0] + (r[0] - l[0]) * a; o[2 * m + 1] = l[1] + (r[1] - l[1]) * a;
    if (++m == 256) { out_append(o, m); m = 0; }
  }
  if (m) out_append(o, m);
  res_t -= n; res_prev[0] = in[2 * n - 2]; res_prev[1] = in[2 * n - 1];
}
static void sound(Cpu *c, u64 pcm, u64 bytes, u64 fmt) {
  u32 rate = (u32)fmt, ch = (u32)(fmt >> 32) & 0xFF, enc = (u32)(fmt >> 40) & 0xFF, size = enc == 4 ? 4 : 2;
  if (!rate || rate > 192000 || !ch || ch > 8 || (enc != 2 && enc != 4) || bytes > (8u << 20)) return;
  if (!out) {
    out = aligned_alloc(64, 64 + sizeof(float) * 2 * OUT_FRAMES); if (!out) return;
    memset(out, 0, 64 + sizeof(float) * 2 * OUT_FRAMES);
    out[2] = OUT_FRAMES; out[3] = 48000; out[4] = 2; out_data = (float *)(out + 16);
    const char *w = getenv("SW_AUDIO_WAV"); out_dump = w && *w;
    host_audio_open((u32)(uptr)out);
  }
  u8 raw[4096]; float st[2 * 512]; u32 frame = ch * size, per = sizeof raw / frame;
  for (u64 done = 0; done + frame <= bytes;) {
    u32 n = (u32)((bytes - done) / frame); if (n > per) n = per;
    if (!machine_user_read(c, pcm + done, raw, n * frame)) return;
    for (u32 i = 0; i < n; i++) {
      float l, r;
      if (enc == 4) { const float *p = (const float *)(raw + i * frame); l = p[0]; r = ch > 1 ? p[1] : l; }
      else { const s16 *p = (const s16 *)(raw + i * frame); l = p[0] / 32768.0f; r = ch > 1 ? p[1] / 32768.0f : l; }
      st[2 * i] = l; st[2 * i + 1] = r;
    }
    out_push(st, n, rate);
    done += (u64)n * frame;
  }
}

int machine_port_out(Cpu *c, u16 port, u32 v) {
  if (port != 0xE6) return 0;
  u64 a = R[RDI], b = R[RSI], d = R[RDX];
  screen_init();
  switch (v) {
  case 1: R[RAX] = 1; break;
  case 2: R[RAX] = screen_w | (u64)screen_h << 16 | (u64)screen_dpi << 32; break;
  case 3: present(c, a, (u32)b, (u32)d, (u32)R[10]); R[RAX] = 0; break;
  case 4: R[RAX] = (u64)poll_event(c, a); break;
  case 5: { char tag[64] = "", text[1024] = ""; machine_user_read(c, b, tag, sizeof tag - 1); machine_user_read(c, d, text, sizeof text - 1);
            tag[63] = 0; text[1023] = 0; rt_log("%c/%s: %s", "??VDIWEF"[a < 8 ? a : 0], tag, text); R[RAX] = 0; break; }
  case 6: R[RAX] = (u64)video_open(c, a, b, d); break;
  case 7: video_queue(c, a, b, d, (s64)R[10]); R[RAX] = 0; break;
  case 8: R[RAX] = (u64)video_frame(c, a, (s64)b, d); break;
  case 9: video_flush(a); R[RAX] = 0; break;
  case 10: video_close(a); R[RAX] = 0; break;
  case 11: R[RAX] = (u64)adec_open(c, a, b, d); break;
  case 12: adec_queue(c, a, b, d, (s64)R[10]); R[RAX] = 0; break;
  case 13: R[RAX] = (u64)adec_pcm(c, a, b, d); break;
  case 14: adec_flush(a); R[RAX] = 0; break;
  case 15: adec_close(a); R[RAX] = 0; break;
  case 16: sound(c, a, b, d); R[RAX] = 0; break;
  case 17: { const char *e = getenv("SW_VIDEO_CODECS"); if (!e) e = "avc,hevc";
             R[RAX] = (strstr(e, "avc") ? 1 : 0) | (strstr(e, "hevc") ? 2 : 0); break; }
  default: R[RAX] = (u64)-1;
  }
  return 1;
}
