// SPDX-License-Identifier: GPL-2.0-or-later
// The React Native runtime's C side (docs/react-native.md), as main.cpp (Hermes and the bundle's JavaScript) calls it.
// It is plain C so that main.cpp need not include rt.h, whose short register macros (R, X) are lifted code's.
// Lengths are in dp (React Native's density-independent pixels) unless a name says pixels.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

void rn_log(int level, const char *text, uint32_t len);   // React Native's levels: 0 trace .. 4 fatal
void rn_fatal(const char *what) __attribute__((noreturn));
double rn_now_ms(void);                                   // the app's clock (virtual with SW_CLOCK), in milliseconds
int64_t rn_file_size(const char *path);                   // a file of the app's drive: its size, -1 when missing
int rn_file_read(const char *path, void *dst, uint64_t len);  // 1 when it was read whole
void rn_screen(float *width, float *height, float *scale);    // the window in dp, and pixels per dp

// a frame: cleared, drawn into, then presented
void rn_frame_begin(uint32_t argb);
void rn_rect(float x, float y, float w, float h, uint32_t argb, float radius, float alpha);
void rn_border(float x, float y, float w, float h, uint32_t argb, float radius, float width, float alpha);
// align: 0 left (auto), 1 center, 2 right; line_height 0: the font's
void rn_text(float x, float y, float w, float h, const char *s, uint32_t n, float size, int bold, uint32_t argb, int align,
             float line_height, float alpha);
void rn_frame_end(void);
// a text's size when laid out in at most max_width (< 0: no limit)
void rn_text_measure(const char *s, uint32_t n, float size, int bold, float max_width, float line_height, float *w, float *h);

// touches: kind 1 down, 2 move, 3 up, at a point in dp; 0 when none is waiting
int rn_poll(float *x, float *y);
// waits for input, at most ms milliseconds (< 0: until input comes)
void rn_wait(double ms);

#ifdef __cplusplus
}
#endif
