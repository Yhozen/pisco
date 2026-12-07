// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// doomgeneric backend for the multi-ISA demo: draws the 320x200 picture into
// one slot of a shared Linux framebuffer (/dev/fb0, XRGB8888), so several
// copies (one per ISA) share one display side by side. Slot n is the
// rectangle x = n*320 .. n*320+319, y = 0..199. Row 200 carries one 32-bit
// counter per slot (at x = n*320): frames drawn so far, read by the page to
// show frames per second. No input: the game runs its attract-mode demos.
//   exec 3<>/dev/fb0; DOOM_FB_FD=3 DOOM_SLOT=n doom -iwad freedoom1.wad &
// The same as options (for runtimes that do not pass the environment, like
// pisco's AOT build run through kwwasi): -kwslot N, -kwfd N, -kwnofb, -kwfps.
// A program that cannot map the framebuffer (pisco's AOT build) streams its
// frames instead, and a native copy draws them:
//   doom.aot -kwout - -iwad ... | doom -kwslot 3 -kwrelay -
// (-kwout: each frame as "KWFRAME8", a u32 frame number, the 256-entry
// XRGB8888 palette and Doom's 320x200 8-bit picture (65 KB, not 256), on
// stdout ("-") or a file; the game's own messages on stdout land
// between frames. -kwrelay: finds those frames and draws them into its slot,
// without playing.)
#include "doomgeneric.h"
#include <fcntl.h>
#ifndef __wasi__
#include <linux/fb.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef __wasi__
#include <sys/ioctl.h>
#include <sys/mman.h>
#endif
#include <time.h>
#include <unistd.h>

extern unsigned char *I_VideoBuffer; // Doom's 8-bit picture (i_video.c)
#include "i_system.h"                // I_AtExit

static uint8_t *fb;
static uint32_t stride, xres, yres, slot;
static uint32_t frames;
static int argc_; static char **argv_;
static int outfd = -1;

// -name value (or -name alone: "1"), else the environment variable.
static const char *opt(const char *name, const char *env) {
	for (int i = 1; i < argc_; i++)
		if (!strcmp(argv_[i], name)) return i + 1 < argc_ && (argv_[i + 1][0] != '-' || !strcmp(argv_[i + 1], "-")) ? argv_[i + 1] : "1";
	return getenv(env);
}

static int writeall(int fd, const void *p, size_t n) {
	const uint8_t *b = p;
	while (n) { ssize_t w = write(fd, b, n); if (w <= 0) return -1; b += w; n -= (size_t)w; }
	return 0;
}

static void map_fb(void);
static uint32_t t_first;
// -kwfps: at exit (a timedemo ends with I_Error, which exits), frames drawn and the time since the first one.
// With the FNV-1a hash of the last 8-bit picture: a timedemo is deterministic, so every ISA and engine
// that runs it right ends on the same picture (a differential check against native and qemu-user).
static void report(void) {
	uint32_t h = 2166136261u;
	if (I_VideoBuffer)
		for (int i = 0; i < DOOMGENERIC_RESX * DOOMGENERIC_RESY; i++) h = (h ^ I_VideoBuffer[i]) * 16777619u;
	fprintf(stderr, "kwdoom: %u frames in %u ms, last picture fnv1a %08x\n", frames, frames ? DG_GetTicksMs() - t_first : 0, h);
}

void DG_Init(void) {
	const char *s = opt("-kwslot", "DOOM_SLOT");
	slot = s ? (uint32_t)atoi(s) : 0;
	const char *out = opt("-kwout", "DOOM_OUT");
	if (out) {
		outfd = strcmp(out, "-") ? open(out, O_WRONLY) : 1;
		if (outfd < 0) { perror(out); exit(1); }
	}
	// DOOM_NOFB=1 / -kwnofb (and -kwout): draw into memory only (timedemo on a host without a framebuffer).
	if (out || opt("-kwnofb", "DOOM_NOFB")) {
		xres = (slot + 1) * DOOMGENERIC_RESX; yres = DOOMGENERIC_RESY + 1; stride = xres * 4;
		fb = calloc(yres, stride);
		return;
	}
	map_fb();
}

static void map_fb(void) {
#ifdef __wasi__
	// built straight to wasm (wasm32-wasi, for comparison): no framebuffer; -kwnofb or -kwout only
	fputs("doom: no framebuffer in a wasm build (-kwnofb, -kwout)\n", stderr);
	exit(1);
#else
	// kwfb takes one user open file at a time, so the copies share one:
	// the shell opens it (exec 3<>/dev/fb0) and DOOM_FB_FD=3 names it.
	const char *fdenv = opt("-kwfd", "DOOM_FB_FD");
	int fd = fdenv ? atoi(fdenv) : open("/dev/fb0", O_RDWR);
	if (fd < 0) { perror("/dev/fb0"); exit(1); }
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) { perror("fb ioctl"); exit(1); }
	xres = v.xres; yres = v.yres; stride = f.line_length;
	fb = mmap(0, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb == MAP_FAILED) { perror("fb mmap"); exit(1); }
	if ((slot + 1) * DOOMGENERIC_RESX > xres || yres < DOOMGENERIC_RESY + 1) {
		fprintf(stderr, "doom: framebuffer %ux%u has no slot %u\n", xres, yres, slot);
		exit(1);
	}
#endif
}

void DG_DrawFrame(void) {
	uint32_t x0 = slot * DOOMGENERIC_RESX * 4;
	for (int y = 0; y < DOOMGENERIC_RESY; y++)
		memcpy(fb + (size_t)y * stride + x0, DG_ScreenBuffer + (size_t)y * DOOMGENERIC_RESX, DOOMGENERIC_RESX * 4);
	if (!frames++) {
		t_first = DG_GetTicksMs();
		// -kwfps: on Doom's own exit list (I_Error runs it too), put there at the first frame so that it runs
		// before G_CheckDemoStatus (last in, first out): in a wasm build that entry traps (a boolean function
		// called through a void pointer).
		if (opt("-kwfps", "DOOM_FPS")) I_AtExit(report, true);
	}
	memcpy(fb + (size_t)DOOMGENERIC_RESY * stride + x0, &frames, 4);
	// -kwout: at most one frame per 14 ms (a timedemo draws far more than a display shows), and at most
	// a fifth of the time in writing them (through kwwasi, a write waits for the guest's CPU, which the
	// emulated copies keep busy).
	static uint32_t t_sent, gap = 14;
	if (outfd >= 0 && (frames == 1 || DG_GetTicksMs() - t_sent >= gap)) {
		t_sent = DG_GetTicksMs();
		fflush(stdout); // the game's messages go before the frame, not into it
		// the palette as drawn: DG_ScreenBuffer is I_VideoBuffer through it, pixel for pixel at this size
		static uint32_t pal[256];
		const uint8_t *v = I_VideoBuffer;
		for (int i = 0; i < DOOMGENERIC_RESX * DOOMGENERIC_RESY; i++) pal[v[i]] = DG_ScreenBuffer[i];
		if (writeall(outfd, "KWFRAME8", 8) || writeall(outfd, &frames, 4) || writeall(outfd, pal, sizeof pal) ||
		    writeall(outfd, v, DOOMGENERIC_RESX * DOOMGENERIC_RESY))
			exit(0); // the reader went away
		uint32_t w = DG_GetTicksMs() - t_sent;
		gap = w * 4 > 14 ? w * 4 : 14;
	}
	// DOOM_FPS=1: frames per second on stderr every 2 s (for the CLI).
	static int fps = -1;
	static uint32_t t0, f0;
	if (fps < 0) fps = opt("-kwfps", "DOOM_FPS") != 0;
	if (fps) {
		uint32_t t = DG_GetTicksMs();
		if (!t0) t0 = t;
		if (t - t0 >= 2000) {
			fprintf(stderr, "fps %.1f frames %u\n", (frames - f0) * 1000.0 / (t - t0), frames);
			t0 = t; f0 = frames;
		}
	}
}

void DG_SleepMs(uint32_t ms) { usleep(ms * 1000); }

uint32_t DG_GetTicksMs(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

int DG_GetKey(int *pressed, unsigned char *key) { (void)pressed; (void)key; return 0; }
void DG_SetWindowTitle(const char *title) { (void)title; }

static int readall(int fd, void *p, size_t n) {
	uint8_t *b = p;
	while (n) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
	return 0;
}

// -kwrelay PATH: draw the frames another copy streams (-kwout) into this slot.
static int relay(const char *path) {
	const char *s = opt("-kwslot", "DOOM_SLOT");
	slot = s ? (uint32_t)atoi(s) : 0;
	map_fb();
	// -kwloop (with a FIFO): on end of stream wait for the next writer, so the drawing copy outlives the
	// streaming one (in a forked machine the pisco copy is started again into the same FIFO).
	int loop = opt("-kwloop", "DOOM_RELAY_LOOP_UNUSED") != 0;
	int fd = strcmp(path, "-") ? open(path, O_RDONLY) : 0;
	if (fd < 0) { perror(path); return 1; }
again:;
	static uint32_t pix[DOOMGENERIC_RESX * DOOMGENERIC_RESY];
	uint32_t n, x0 = slot * DOOMGENERIC_RESX * 4;
	for (;;) {
		// skip to the next "KWFRAME1" (text may sit between frames)
		static const char magic[] = "KWFRAME8";
		int m = 0;
		char c;
		while (m < 8) {
			if (read(fd, &c, 1) != 1) goto eof;
			m = c == magic[m] ? m + 1 : c == magic[0] ? 1 : 0;
		}
		static uint32_t pal[256];
		static uint8_t idx[DOOMGENERIC_RESX * DOOMGENERIC_RESY];
		if (readall(fd, &n, 4) || readall(fd, pal, sizeof pal) || readall(fd, idx, sizeof idx)) goto eof;
		for (int i = 0; i < DOOMGENERIC_RESX * DOOMGENERIC_RESY; i++) pix[i] = pal[idx[i]];
		for (int y = 0; y < DOOMGENERIC_RESY; y++)
			memcpy(fb + (size_t)y * stride + x0, pix + (size_t)y * DOOMGENERIC_RESX, DOOMGENERIC_RESX * 4);
		memcpy(fb + (size_t)DOOMGENERIC_RESY * stride + x0, &n, 4);
	}
eof:
	if (loop && fd != 0) {
		close(fd);
		fd = open(path, O_RDONLY); // blocks until the next writer opens the FIFO
		if (fd >= 0) goto again;
	}
	return 0;
}

int main(int argc, char **argv) {
	argc_ = argc; argv_ = argv;
	const char *r = opt("-kwrelay", "DOOM_RELAY_UNUSED");
	if (r) return relay(r);
	doomgeneric_Create(argc, argv);
	for (;;) doomgeneric_Tick();
}
