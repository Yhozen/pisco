// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// doomgeneric backend for the multi-ISA demo: draws the 320x200 picture into
// one slot of a shared Linux framebuffer (/dev/fb0, XRGB8888), so several
// copies (one per ISA) share one display side by side. Slot n is the
// rectangle x = n*320 .. n*320+319, y = 0..199. Row 200 carries one 32-bit
// counter per slot (at x = n*320): frames drawn so far, read by the page to
// show frames per second. No input: the game runs its attract-mode demos.
//   exec 3<>/dev/fb0; DOOM_FB_FD=3 DOOM_SLOT=n doom -iwad freedoom1.wad &
#include "doomgeneric.h"
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static uint8_t *fb;
static uint32_t stride, xres, yres, slot;
static uint32_t frames;

void DG_Init(void) {
	const char *s = getenv("DOOM_SLOT");
	slot = s ? (uint32_t)atoi(s) : 0;
	// DOOM_NOFB=1: draw into memory only (timedemo on a host without a framebuffer).
	if (getenv("DOOM_NOFB")) {
		xres = (slot + 1) * DOOMGENERIC_RESX; yres = DOOMGENERIC_RESY + 1; stride = xres * 4;
		fb = calloc(yres, stride);
		return;
	}
	// kwfb takes one user open file at a time, so the copies share one:
	// the shell opens it (exec 3<>/dev/fb0) and DOOM_FB_FD=3 names it.
	const char *fdenv = getenv("DOOM_FB_FD");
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
}

void DG_DrawFrame(void) {
	uint32_t x0 = slot * DOOMGENERIC_RESX * 4;
	for (int y = 0; y < DOOMGENERIC_RESY; y++)
		memcpy(fb + (size_t)y * stride + x0, DG_ScreenBuffer + (size_t)y * DOOMGENERIC_RESX, DOOMGENERIC_RESX * 4);
	frames++;
	memcpy(fb + (size_t)DOOMGENERIC_RESY * stride + x0, &frames, 4);
	// DOOM_FPS=1: frames per second on stderr every 2 s (for the CLI).
	static int fps = -1;
	static uint32_t t0, f0;
	if (fps < 0) fps = getenv("DOOM_FPS") != 0;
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

int main(int argc, char **argv) {
	doomgeneric_Create(argc, argv);
	for (;;) doomgeneric_Tick();
}
