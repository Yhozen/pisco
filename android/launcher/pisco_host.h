/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * pisco_host.h: everything the Android runtime asks of its host, in plain C.
 *
 * One library implements it (libpisco_host.so). The "native" backend (host_native.c) writes frames as PNG files
 * and reads input from a text file; another backend (port-I/O hypercalls on the lifted machine) can replace it
 * without touching the launcher or the Java side. No C++ types, no callbacks: the guest polls.
 */
#ifndef PISCO_HOST_H
#define PISCO_HOST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PISCO_HOST_ABI 1

/* Event types. */
#define PISCO_EV_TOUCH 1 /* action: 0 down, 1 up, 2 move (Android's MotionEvent actions); x, y in pixels */
#define PISCO_EV_KEY 2   /* action: 0 down, 1 up (KeyEvent actions); keycode: an Android keycode; meta: meta state */
#define PISCO_EV_TEXT 3  /* text: UTF-8, NUL-terminated, committed as if typed on a soft keyboard */

struct pisco_event {
  int32_t type;
  int32_t action;
  float x, y;
  int32_t keycode;
  int32_t meta;
  char text[64];
};

/* Called once, before anything else. Returns PISCO_HOST_ABI, or a negative number if the host is unusable. */
int pisco_host_init(void);

/* The screen size the host wants, in pixels, and its density in dots per inch. */
void pisco_host_screen(int32_t* width, int32_t* height, int32_t* dpi);

/* A frame: rows of width RGBA pixels (bytes R, G, B, A; alpha premultiplied), stride bytes apart. */
void pisco_host_present(const void* rgba, int32_t width, int32_t height, int32_t stride);

/* Takes the next input event, if any: returns 1 and fills *ev, or 0 if none is pending. Never blocks. */
int pisco_host_poll(struct pisco_event* ev);

/*
 * A file descriptor that turns readable when input may be pending, for the guest's event loop; -1 if the host has
 * none, and the guest then polls on a timer.
 */
int pisco_host_event_fd(void);

/* A log line. priority: Android's (2 verbose ... 6 error). */
void pisco_host_log(int32_t priority, const char* tag, const char* msg);

/* Monotonic time in nanoseconds. */
int64_t pisco_host_time_ns(void);

/*
 * Video, decoded by the host (MediaCodec's decoders, pisco.android.Media): a decoder of mime ("video/avc",
 * "video/hevc") whose frames come out at width x height. Returns its id, or -1 if the host decodes nothing.
 */
int32_t pisco_host_video_open(const char* mime, int32_t width, int32_t height);
/* An access unit (Annex B, the codec's configuration first), and its presentation time in microseconds. */
void pisco_host_video_queue(int32_t id, const void* data, int32_t len, int64_t pts_us);
/* The decoded frame to show at pts_us (the latest at or before it) as RGBA into rgba: 1, or 0 if none yet. */
int32_t pisco_host_video_frame(int32_t id, int64_t pts_us, void* rgba);
/* Drops what was queued (a seek); closes the decoder. */
void pisco_host_video_flush(int32_t id);
void pisco_host_video_close(int32_t id);

/*
 * Audio, decoded by the host: an AAC decoder for a stream of `rate` and `channels`, csd its AudioSpecificConfig.
 * Returns its id, or -1 if the host decodes none (then MediaCodec gives silence of the right length).
 */
int32_t pisco_host_adec_open(int32_t rate, int32_t channels, const void* csd, int32_t csd_len);
/* An AAC frame (raw) and its presentation time in microseconds. */
void pisco_host_adec_queue(int32_t id, const void* data, int32_t len, int64_t pts_us);
/* Up to cap bytes of the 16-bit PCM decoded so far, whole frames: the bytes written, 0 if none yet. */
int32_t pisco_host_adec_pcm(int32_t id, void* dst, int32_t cap);
void pisco_host_adec_flush(int32_t id);
void pisco_host_adec_close(int32_t id);
/* The video the host decodes: 1 H.264, 2 HEVC. */
int32_t pisco_host_video_codecs(void);
/* What an AudioTrack plays: PCM of `encoding` (Android's: 2 16-bit, 4 float) at rate and channels, to the speakers. */
void pisco_host_sound(const void* pcm, int32_t bytes, int32_t rate, int32_t channels, int32_t encoding);

#ifdef __cplusplus
}
#endif

#endif
