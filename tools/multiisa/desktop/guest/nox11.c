// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// For gpicview (LD_PRELOAD): it asks an X server how large the desktop's free area is, without a check that there is one,
// and crashes on Wayland. These are the calls it does that with: no property, so it takes the whole screen's size.
void *gdk_x11_display_get_xdisplay(void *d) { return 0; }
void *gdk_x11_screen_get_xscreen(void *s) { return 0; }
unsigned long XRootWindowOfScreen(void *s) { return 0; }
unsigned long XInternAtom(void *d, const char *name, int only) { return 0; }
int XGetWindowProperty(void *d, unsigned long w, unsigned long prop, long off, long len, int del, unsigned long req,
	unsigned long *type, int *format, unsigned long *n, unsigned long *after, unsigned char **data) {
	*type = 0; *format = 0; *n = 0; *after = 0; *data = 0;
	return 1;
}
int XFree(void *p) { return 0; }
