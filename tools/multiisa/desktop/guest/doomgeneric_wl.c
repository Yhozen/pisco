// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// doomgeneric backend for the desktop: a Wayland window of its own, for each instruction set. It speaks the protocol's
// wire format itself (the few requests a window with a picture and a keyboard needs), so the program is one static
// file, built the same for every ISA, with no library to load.
//   doom -iwad W                        play, in a window
//   doom -iwad W -wlout - -wlkeys F     play without one: each frame goes to stdout ("KWFRAME8", a u32 frame number, the
//                                       256-entry XRGB palette, 320x200 bytes), keys are read from F as they are
//                                       appended (2 bytes each: pressed, Doom's key). What pisco's translation runs: wasm
//                                       through kwwasi, which has no sockets
//   doom -wlrelay FIFO -wlkeys F        a window that shows those frames and writes those keys
// The picture is 320x200, shown at 4:3 and scaled by the compositor (wp_viewport): a larger window costs nothing here.
#define _GNU_SOURCE
#include "doomgeneric.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

extern unsigned char *I_VideoBuffer;
enum { W = DOOMGENERIC_RESX, H = DOOMGENERIC_RESY, BUFS = 3 };
static int argc_;
static char **argv_;
static const char *opt(const char *n) {
	for (int i = 1; i + 1 < argc_; i++) if (!strcmp(argv_[i], n)) return argv_[i + 1];
	return 0;
}

// ---- keys: evdev codes to Doom's
static uint8_t keyq[64][2];
static unsigned kq_in, kq_out;
static int keyfd = -1;
static uint8_t doomkey(uint32_t c) {
	static const char row1[] = "1234567890-=", rowq[] = "qwertyuiop[]", rowa[] = "asdfghjkl;'", rowz[] = "zxcvbnm,./";
	switch (c) {
	case 1: return 27; case 28: case 96: return 13; case 15: return 9; case 14: return 0x7f;
	case 103: case 17: return 0xad; case 108: case 31: return 0xaf; // up, w; down, s
	case 105: return 0xac; case 106: return 0xae;
	case 30: return 0xa0; case 32: return 0xa1;  // a, d: sideways
	case 29: case 97: return 0xa3;               // ctrl: fire
	case 57: return 0xa2;                        // space: use
	case 42: case 54: return 0x80 + 0x36; case 56: case 100: return 0x80 + 0x38;
	}
	if (c >= 2 && c <= 13) return row1[c - 2];
	if (c >= 16 && c <= 27) return rowq[c - 16];
	if (c >= 30 && c <= 40) return rowa[c - 30];
	if (c >= 44 && c <= 53) return rowz[c - 44];
	if (c >= 59 && c <= 68) return 0x80 + 0x3b + (c - 59); // F1 to F10
	return 0;
}
static void key(uint32_t code, int down) {
	uint8_t k[2] = {down, doomkey(code)};
	if (!k[1]) return;
	if (keyfd >= 0 && opt("-wlrelay")) { if (write(keyfd, k, 2) != 2) {} return; }
	if (kq_in - kq_out < 64) memcpy(keyq[kq_in++ % 64], k, 2);
}

// ---- the wire
enum { DISPLAY = 1, REGISTRY, COMPOSITOR, SHM, WM_BASE, SEAT, VIEWPORTER, DECO, SURFACE, XSURFACE, TOPLEVEL, KEYBOARD, VIEWPORT, TDECO, POOL, BUF0, FRAME = BUF0 + BUFS };
static int wl = -1, configured, closed, frame_due = 1, width = 640, height = 480, cw, ch, down[256];
static uint32_t out[256], nout;
static uint32_t *pixels;
static int busy[BUFS];
static uint32_t bound; // the globals there are, a bit each

static void fail(const char *s) { fprintf(stderr, "doom: %s: %s\n", s, strerror(errno)); exit(1); }
static void flush_fd(int fd) {
	struct iovec v = {out, nout * 4};
	char c[CMSG_SPACE(sizeof(int))] = {0};
	struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1};
	if (fd >= 0) {
		m.msg_control = c; m.msg_controllen = sizeof c;
		struct cmsghdr *h = CMSG_FIRSTHDR(&m);
		h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(h), &fd, sizeof fd);
	}
	while (v.iov_len) {
		ssize_t n = sendmsg(wl, &m, MSG_NOSIGNAL);
		if (n < 0) { if (errno == EINTR) continue; exit(0); } // the desktop is gone
		v.iov_base = (char *)v.iov_base + n; v.iov_len -= n;
		m.msg_control = 0; m.msg_controllen = 0;
	}
	nout = 0;
}
static void req(uint32_t obj, uint32_t op, int n, const uint32_t *args) {
	if (nout + n + 2 > 200) flush_fd(-1);
	out[nout++] = obj;
	out[nout++] = (uint32_t)(n + 2) * 4 << 16 | op;
	memcpy(out + nout, args, n * 4);
	nout += n;
}
#define REQ(obj, op, ...) do { uint32_t a_[] = {__VA_ARGS__}; req(obj, op, sizeof a_ / 4, a_); } while (0)
static int str(uint32_t *a, const char *s) {
	uint32_t n = strlen(s) + 1;
	a[0] = n; a[(n + 3) / 4] = 0;
	memcpy(a + 1, s, n);
	return 1 + (n + 3) / 4;
}
static void reqs(uint32_t obj, uint32_t op, const char *s) { uint32_t a[64] = {0}; req(obj, op, str(a, s), a); }

static void event(uint32_t obj, uint32_t op, const uint32_t *a, uint32_t n) {
	static const struct { const char *name; uint32_t id, ver; } want[] = {
		{"wl_compositor", COMPOSITOR, 4}, {"wl_shm", SHM, 1}, {"xdg_wm_base", WM_BASE, 1}, {"wl_seat", SEAT, 1}, {"wp_viewporter", VIEWPORTER, 1}, {"zxdg_decoration_manager_v1", DECO, 1}};
	if (obj == DISPLAY && op == 0) { fprintf(stderr, "doom: wayland error on %u: %s\n", a[0], (const char *)(a + 3)); exit(1); }
	if (obj == REGISTRY && op == 0) {
		for (unsigned i = 0; i < sizeof want / sizeof *want; i++)
			if (!strcmp((const char *)(a + 2 - 0), want[i].name)) {
				uint32_t b[32] = {a[0]};
				int k = 1 + str(b + 1, want[i].name);
				b[k++] = want[i].ver; b[k++] = want[i].id;
				req(REGISTRY, 0, k, b);
				bound |= 1u << want[i].id;
			}
	} else if (obj == FRAME && op == 0) {
		if (configured < 0) configured = 0; else frame_due = 1;
	} else if (obj >= BUF0 && obj < BUF0 + BUFS) busy[obj - BUF0] = 0;
	else if (obj == WM_BASE) REQ(WM_BASE, 3, a[0]);
	else if (obj == TOPLEVEL && op == 0) { cw = a[0]; ch = a[1]; }
	else if (obj == TOPLEVEL && op == 1) closed = 1;
	else if (obj == XSURFACE) {
		// The largest 4:3 picture in what the desktop gives.
		if (cw > 0 && ch > 0) { width = cw; height = cw * 3 / 4; if (height > ch) { height = ch; width = ch * 4 / 3; } }
		REQ(XSURFACE, 4, a[0]);
		REQ(VIEWPORT, 2, width, height);
		configured = 2; // the next picture is due now: it answers this size
	} else if (obj == KEYBOARD && op == 3 && n >= 4) {
		if (a[2] < 256) { down[a[2]] = a[3]; key(a[2], a[3]); }
	} else if (obj == KEYBOARD && op == 2) // the keyboard went elsewhere: nothing stays pressed
		for (int i = 0; i < 256; i++) if (down[i]) { down[i] = 0; key(i, 0); }
}
/** What the desktop sent; waits for the first of it with `wait` ms. */
static void pump(int wait) {
	static uint8_t in[16384];
	static uint32_t have;
	struct pollfd p = {wl, POLLIN, 0};
	if (nout) flush_fd(-1);
	while (poll(&p, 1, wait) > 0) {
		wait = 0;
		struct iovec v = {in + have, sizeof in - have};
		char c[CMSG_SPACE(sizeof(int) * 8)];
		struct msghdr m = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = c, .msg_controllen = sizeof c};
		ssize_t n = recvmsg(wl, &m, 0);
		if (n <= 0) exit(0);
		// The one file that comes is the keymap: key codes are enough here.
		for (struct cmsghdr *h = CMSG_FIRSTHDR(&m); h; h = CMSG_NXTHDR(&m, h))
			if (h->cmsg_type == SCM_RIGHTS) for (unsigned i = 0; i < (h->cmsg_len - CMSG_LEN(0)) / sizeof(int); i++) { int fd; memcpy(&fd, CMSG_DATA(h) + i * sizeof fd, sizeof fd); close(fd); }
		have += n;
		uint32_t at = 0;
		while (have - at >= 8) {
			uint32_t h[2];
			memcpy(h, in + at, 8);
			uint32_t len = h[1] >> 16;
			if (len < 8 || have - at < len) break;
			static uint32_t a[4096];
			memcpy(a, in + at + 8, len - 8);
			event(h[0], h[1] & 0xffff, a, (len - 8) / 4);
			at += len;
		}
		memmove(in, in + at, have -= at);
	}
	if (nout) flush_fd(-1);
	if (closed) exit(0);
}
static void window(const char *title) {
	const char *dir = getenv("XDG_RUNTIME_DIR"), *disp = getenv("WAYLAND_DISPLAY");
	struct sockaddr_un sa = {.sun_family = AF_UNIX};
	if (!disp) disp = "wayland-0";
	snprintf(sa.sun_path, sizeof sa.sun_path, *disp == '/' ? "%.0s%s" : "%s/%s", dir ? dir : "", disp);
	wl = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (wl < 0 || connect(wl, (void *)&sa, sizeof sa)) fail(sa.sun_path);
	REQ(DISPLAY, 1, REGISTRY);
	REQ(DISPLAY, 0, FRAME); // (a round trip: FRAME stands for its callback)
	configured = -1;
	while (configured < 0) pump(1000);
	const uint32_t need = 1u << COMPOSITOR | 1u << SHM | 1u << WM_BASE | 1u << SEAT | 1u << VIEWPORTER;
	if ((bound & need) != need) { fprintf(stderr, "doom: the compositor lacks something (%x)\n", bound); exit(1); }
	size_t size = (size_t)W * H * 4 * BUFS;
	int fd = memfd_create("doom", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, size)) fail("memfd");
	pixels = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (pixels == MAP_FAILED) fail("mmap");
	REQ(COMPOSITOR, 0, SURFACE);
	REQ(WM_BASE, 2, XSURFACE, SURFACE);
	REQ(XSURFACE, 1, TOPLEVEL);
	REQ(SEAT, 1, KEYBOARD);
	REQ(VIEWPORTER, 1, VIEWPORT, SURFACE);
	if (bound >> DECO & 1) { REQ(DECO, 1, TDECO, TOPLEVEL); REQ(TDECO, 1, 2); }
	else REQ(DISPLAY, 0, TDECO); // (ids are used in order)
	reqs(TOPLEVEL, 2, title);
	reqs(TOPLEVEL, 3, "doom");
	REQ(TOPLEVEL, 8, W, 240);
	flush_fd(-1);
	REQ(SHM, 0, POOL, size);
	flush_fd(fd);
	close(fd);
	for (int i = 0; i < BUFS; i++) REQ(POOL, 0, BUF0 + i, i * W * H * 4, W, H, W * 4, 1);
	req(SURFACE, 6, 0, 0);
	while (!configured) pump(1000);
}
static void show(const uint32_t *px) {
	pump(0);
	// One picture for each the desktop shows (none while the window is hidden), or for a new size.
	if (!frame_due && configured != 2) return;
	int b = 0;
	while (b < BUFS && busy[b]) b++;
	if (b == BUFS) return;
	uint32_t *d = pixels + (size_t)b * W * H;
	memcpy(d, px, W * H * 4);
	busy[b] = 1;
	REQ(SURFACE, 1, BUF0 + b, 0, 0);
	REQ(SURFACE, 9, 0, 0, W, H);
	if (frame_due) { REQ(SURFACE, 3, FRAME); frame_due = 0; }
	req(SURFACE, 6, 0, 0);
	configured = 1;
	pump(0);
}

// ---- doomgeneric
static int outfd = -1;
static uint32_t frames;
static int writeall(int fd, const void *p, size_t n) {
	const uint8_t *b = p;
	while (n) { ssize_t w = write(fd, b, n); if (w <= 0) return -1; b += w; n -= (size_t)w; }
	return 0;
}
static int readall(int fd, void *p, size_t n) {
	uint8_t *b = p;
	while (n) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
	return 0;
}
void DG_Init(void) {
	const char *k = opt("-wlkeys");
	if (opt("-wlout")) { outfd = 1; if (k) keyfd = open(k, O_RDONLY); }
	else window("Freedoom");
}
void DG_DrawFrame(void) {
	frames++;
	if (outfd < 0) { show(DG_ScreenBuffer); return; }
	fflush(stdout); // the game's messages go between the frames
	static uint32_t pal[256];
	for (int i = 0; i < W * H; i++) pal[I_VideoBuffer[i]] = DG_ScreenBuffer[i];
	if (writeall(1, "KWFRAME8", 8) || writeall(1, &frames, 4) || writeall(1, pal, sizeof pal) || writeall(1, I_VideoBuffer, W * H)) exit(0);
	uint8_t kk[32];
	ssize_t n = keyfd >= 0 ? read(keyfd, kk, sizeof kk) : 0;
	for (ssize_t i = 0; i + 1 < n; i += 2) if (kq_in - kq_out < 64) memcpy(keyq[kq_in++ % 64], kk + i, 2);
}
void DG_SleepMs(uint32_t ms) { if (wl >= 0) pump(ms); else usleep(ms * 1000); }
uint32_t DG_GetTicksMs(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
int DG_GetKey(int *pressed, unsigned char *k) {
	if (kq_in == kq_out) return 0;
	*pressed = keyq[kq_out % 64][0];
	*k = keyq[kq_out++ % 64][1];
	return 1;
}
void DG_SetWindowTitle(const char *t) { (void)t; }

static int relay(const char *path) {
	const char *k = opt("-wlkeys");
	if (k) keyfd = open(k, O_WRONLY | O_APPEND);
	window("Freedoom");
	int fd = open(path, O_RDONLY);
	if (fd < 0) fail(path);
	static uint32_t pix[W * H], pal[256];
	static uint8_t idx[W * H];
	for (;;) {
		struct pollfd p[2] = {{fd, POLLIN, 0}, {wl, POLLIN, 0}};
		poll(p, 2, -1);
		if (p[1].revents) pump(0);
		if (!p[0].revents) continue;
		static const char magic[] = "KWFRAME8";
		uint32_t n;
		char c;
		for (int m = 0; m < 8;) { if (read(fd, &c, 1) != 1) return 0; m = c == magic[m] ? m + 1 : c == magic[0]; }
		if (readall(fd, &n, 4) || readall(fd, pal, sizeof pal) || readall(fd, idx, sizeof idx)) return 0;
		for (int i = 0; i < W * H; i++) pix[i] = pal[idx[i]];
		show(pix);
	}
}
int main(int argc, char **argv) {
	argc_ = argc; argv_ = argv;
	const char *r = opt("-wlrelay");
	if (r) return relay(r);
	doomgeneric_Create(argc, argv);
	for (;;) doomgeneric_Tick();
}
