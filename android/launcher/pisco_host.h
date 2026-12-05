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

#ifdef __cplusplus
}
#endif

#endif
