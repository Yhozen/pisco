/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The native backend of pisco_host.h, for running the runtime on a Linux machine (in the image's root, chroot).
 *
 *   PISCO_HOST_DIR   a directory (default /data/pisco/host): frames go to frames/NNNNN.png and latest.png,
 *                    input is read from the file "input", which may grow while the app runs
 *   PISCO_SCREEN     WIDTHxHEIGHT@DPI (default 960x540@160)
 *
 * Input lines: "touch down|move|up X Y", "tap X Y", "key down|up CODE", "key CODE" (down and up), "text STRING".
 */
#include "pisco_host.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static char dir[512] = "/data/pisco/host";
static int32_t scr_w = 960, scr_h = 540, scr_dpi = 160;
static int frame_no;
static int input_fd = -1;
static long input_off;
static char line_buf[4096];
static int line_len;
static struct pisco_event queue[64];
static int q_head, q_tail;

int pisco_host_init(void) {
  const char* d = getenv("PISCO_HOST_DIR");
  if (d && *d) snprintf(dir, sizeof dir, "%s", d);
  const char* s = getenv("PISCO_SCREEN");
  if (s) sscanf(s, "%dx%d@%d", &scr_w, &scr_h, &scr_dpi);
  char p[600];
  mkdir(dir, 0755);
  snprintf(p, sizeof p, "%s/frames", dir);
  mkdir(p, 0755);
  return PISCO_HOST_ABI;
}

void pisco_host_screen(int32_t* w, int32_t* h, int32_t* dpi) {
  *w = scr_w;
  *h = scr_h;
  *dpi = scr_dpi;
}

/* PNG writing: one IDAT, zlib from the system. */
static void be32(unsigned char* p, uint32_t v) {
  p[0] = v >> 24;
  p[1] = v >> 16;
  p[2] = v >> 8;
  p[3] = v;
}

static void chunk(FILE* f, const char* type, const unsigned char* data, uint32_t n) {
  unsigned char h[8];
  be32(h, n);
  memcpy(h + 4, type, 4);
  fwrite(h, 1, 8, f);
  if (n) fwrite(data, 1, n, f);
  uLong c = crc32(0, (const Bytef*)type, 4);
  if (n) c = crc32(c, data, n);
  be32(h, (uint32_t)c);
  fwrite(h, 1, 4, f);
}

static int write_png(const char* path, const unsigned char* px, int w, int h, int stride) {
  size_t raw_n = (size_t)h * (1 + (size_t)w * 4);
  unsigned char* raw = malloc(raw_n);
  if (!raw) return -1;
  for (int y = 0; y < h; y++) {
    unsigned char* r = raw + (size_t)y * (1 + (size_t)w * 4);
    r[0] = 0;
    const unsigned char* s = px + (size_t)y * stride;
    /* Un-premultiply would change opaque pixels not at all; frames are opaque windows, so copy. */
    memcpy(r + 1, s, (size_t)w * 4);
  }
  uLongf z_n = compressBound(raw_n);
  unsigned char* z = malloc(z_n);
  if (!z || compress2(z, &z_n, raw, raw_n, 1) != Z_OK) {
    free(raw);
    free(z);
    return -1;
  }
  free(raw);
  FILE* f = fopen(path, "wb");
  if (!f) {
    free(z);
    return -1;
  }
  static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  fwrite(sig, 1, 8, f);
  unsigned char ihdr[13];
  be32(ihdr, w);
  be32(ihdr + 4, h);
  ihdr[8] = 8;  /* bits */
  ihdr[9] = 6;  /* RGBA */
  ihdr[10] = 0; /* deflate */
  ihdr[11] = 0;
  ihdr[12] = 0;
  chunk(f, "IHDR", ihdr, 13);
  chunk(f, "IDAT", z, z_n);
  chunk(f, "IEND", NULL, 0);
  fclose(f);
  free(z);
  return 0;
}

void pisco_host_present(const void* rgba, int32_t w, int32_t h, int32_t stride) {
  char p[700], t[700];
  snprintf(p, sizeof p, "%s/frames/%05d.png", dir, frame_no++);
  if (write_png(p, rgba, w, h, stride) != 0) return;
  snprintf(t, sizeof t, "%s/latest.png.tmp", dir);
  if (write_png(t, rgba, w, h, stride) == 0) {
    snprintf(p, sizeof p, "%s/latest.png", dir);
    rename(t, p);
  }
}

static void push(const struct pisco_event* e) {
  int next = (q_tail + 1) % 64;
  if (next == q_head) return; /* full: drop */
  queue[q_tail] = *e;
  q_tail = next;
}

static int action_of(const char* a) {
  if (!strcmp(a, "down")) return 0;
  if (!strcmp(a, "up")) return 1;
  if (!strcmp(a, "move")) return 2;
  return -1;
}

static void parse_line(char* l) {
  struct pisco_event e;
  memset(&e, 0, sizeof e);
  char w1[16] = "", w2[16] = "";
  float x = 0, y = 0;
  int code = 0;
  if (!strncmp(l, "text ", 5)) {
    e.type = PISCO_EV_TEXT;
    snprintf(e.text, sizeof e.text, "%s", l + 5);
    push(&e);
  } else if (sscanf(l, "touch %15s %f %f", w2, &x, &y) == 3 && action_of(w2) >= 0) {
    e.type = PISCO_EV_TOUCH;
    e.action = action_of(w2);
    e.x = x;
    e.y = y;
    push(&e);
  } else if (sscanf(l, "tap %f %f", &x, &y) == 2) {
    e.type = PISCO_EV_TOUCH;
    e.x = x;
    e.y = y;
    push(&e);
    e.action = 1;
    push(&e);
  } else if (sscanf(l, "key %15s %d", w2, &code) == 2 && action_of(w2) >= 0) {
    e.type = PISCO_EV_KEY;
    e.action = action_of(w2);
    e.keycode = code;
    push(&e);
  } else if (sscanf(l, "key %d", &code) == 1) {
    e.type = PISCO_EV_KEY;
    e.keycode = code;
    push(&e);
    e.action = 1;
    push(&e);
  } else if (sscanf(l, "%15s", w1) == 1) {
    pisco_host_log(5, "pisco_host", "input: line not understood");
  }
}

static void read_input(void) {
  if (input_fd < 0) {
    char p[600];
    snprintf(p, sizeof p, "%s/input", dir);
    input_fd = open(p, O_RDONLY | O_CLOEXEC);
    if (input_fd < 0) return;
  }
  char buf[1024];
  for (;;) {
    ssize_t n = pread(input_fd, buf, sizeof buf, input_off);
    if (n <= 0) break;
    input_off += n;
    for (ssize_t i = 0; i < n; i++) {
      if (buf[i] == '\n') {
        line_buf[line_len] = 0;
        parse_line(line_buf);
        line_len = 0;
      } else if (line_len < (int)sizeof line_buf - 1) {
        line_buf[line_len++] = buf[i];
      }
    }
  }
}

int pisco_host_poll(struct pisco_event* ev) {
  if (q_head == q_tail) read_input();
  if (q_head == q_tail) return 0;
  *ev = queue[q_head];
  q_head = (q_head + 1) % 64;
  return 1;
}

int pisco_host_event_fd(void) { return -1; }

void pisco_host_log(int32_t prio, const char* tag, const char* msg) {
  static const char P[] = "??VDIWEF";
  fprintf(stderr, "%c/%s: %s\n", prio >= 0 && prio < 8 ? P[prio] : '?', tag, msg);
}

int64_t pisco_host_time_ns(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec;
}

/* (no video decoding natively: the oracle stops where a video would play) */
int32_t pisco_host_video_open(const char* mime, int32_t width, int32_t height) { (void)mime; (void)width; (void)height; return -1; }
void pisco_host_video_queue(int32_t id, const void* data, int32_t len, int64_t pts_us) { (void)id; (void)data; (void)len; (void)pts_us; }
int32_t pisco_host_video_frame(int32_t id, int64_t pts_us, void* rgba) { (void)id; (void)pts_us; (void)rgba; return 0; }
void pisco_host_video_flush(int32_t id) { (void)id; }
void pisco_host_video_close(int32_t id) { (void)id; }
/* (nor audio: MediaCodec gives silence, and nothing is played) */
int32_t pisco_host_adec_open(int32_t rate, int32_t channels, const void* csd, int32_t csd_len) { (void)rate; (void)channels; (void)csd; (void)csd_len; return -1; }
void pisco_host_adec_queue(int32_t id, const void* data, int32_t len, int64_t pts_us) { (void)id; (void)data; (void)len; (void)pts_us; }
int32_t pisco_host_adec_pcm(int32_t id, void* dst, int32_t cap) { (void)id; (void)dst; (void)cap; return 0; }
void pisco_host_adec_flush(int32_t id) { (void)id; }
void pisco_host_adec_close(int32_t id) { (void)id; }
int32_t pisco_host_video_codecs(void) { return 3; }   /* (offered, as before; nothing decodes them here) */
void pisco_host_sound(const void* pcm, int32_t bytes, int32_t rate, int32_t channels, int32_t encoding) { (void)pcm; (void)bytes; (void)rate; (void)channels; (void)encoding; }
