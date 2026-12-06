// SPDX-License-Identifier: GPL-2.0-or-later
// Drawing a React Native frame on the CPU: the views' rectangles (rounded, with borders) and their texts, into one
// RGBA picture that host.c presents. Lengths come in dp and are drawn at the screen's scale. Texts are Liberation
// Sans (the font gdi32 draws with, SIL Open Font License), regular; bold is the regular face drawn twice, a little
// apart. Lines break at spaces when a text is wider than its box.
#include "rt.h"
#include "react-native/rn.h"
#include <math.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "windows-x86/third_party/stb_truetype.h"

static const unsigned char font_data[] = {
#embed "../windows-x86/fonts/LiberationSans-Regular.ttf"
};
static stbtt_fontinfo font;
static int font_ready, f_ascent, f_descent, f_gap;
static void font_init(void) {
  if (font_ready) return;
  if (!stbtt_InitFont(&font, font_data, stbtt_GetFontOffsetForIndex(font_data, 0))) rn_fatal("react-native: the font does not load");
  stbtt_GetFontVMetrics(&font, &f_ascent, &f_descent, &f_gap);
  font_ready = 1;
}

// ---- the picture ----
u32 *rn_pixels; u32 rn_width, rn_height; static float S = 1;   // pixels per dp
void rn_frame_size(u32 w, u32 h, float scale) {
  if (w != rn_width || h != rn_height) { free(rn_pixels); rn_pixels = malloc((size_t)w * h * 4); rn_width = w; rn_height = h; }
  S = scale;
}
// 0xAARRGGBB (Android's colours, as React Native gives them) to the picture's bytes, R first
static inline void blend(u32 *d, u32 argb, float a) {
  a *= (float)(argb >> 24) / 255.f;
  if (a <= 0.f) return;
  u32 r = argb >> 16 & 255, g = argb >> 8 & 255, b = argb & 255;
  if (a >= 0.999f) { *d = 0xFF000000u | b << 16 | g << 8 | r; return; }
  u32 o = *d; float k = 1.f - a;
  u32 nr = (u32)((float)(o & 255) * k + (float)r * a + 0.5f), ng = (u32)((float)(o >> 8 & 255) * k + (float)g * a + 0.5f),
      nb = (u32)((float)(o >> 16 & 255) * k + (float)b * a + 0.5f);
  *d = 0xFF000000u | nb << 16 | ng << 8 | nr;
}
void rn_frame_begin(uint32_t argb) {
  u32 c = 0xFF000000u | (argb & 255) << 16 | (argb & 0xFF00) | (argb >> 16 & 255);
  for (size_t i = 0, n = (size_t)rn_width * rn_height; i < n; i++) rn_pixels[i] = c;
}

// how much of the pixel centred at (px, py) a rounded box covers: its signed distance, to coverage
static inline float cover(float px, float py, float x0, float y0, float x1, float y1, float r) {
  float hx = (x1 - x0) * .5f, hy = (y1 - y0) * .5f;
  float qx = fabsf(px - (x0 + hx)) - (hx - r), qy = fabsf(py - (y0 + hy)) - (hy - r);
  float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  float in = qx > qy ? qx : qy; if (in > 0) in = 0;
  float d = sqrtf(ox * ox + oy * oy) + in - r;
  float c = .5f - d;
  return c < 0 ? 0 : c > 1 ? 1 : c;
}
// a box in pixels: inner (optional) is cut out of it, for a border
static void fill(float x0, float y0, float x1, float y1, float r, int hole, float ix0, float iy0, float ix1, float iy1, float ir,
                 u32 argb, float alpha) {
  float m = (x1 - x0 < y1 - y0 ? x1 - x0 : y1 - y0) * .5f; if (r > m) r = m; if (r < 0) r = 0;
  int ax = (int)floorf(x0), ay = (int)floorf(y0), bx = (int)ceilf(x1), by = (int)ceilf(y1);
  if (ax < 0) ax = 0; if (ay < 0) ay = 0; if (bx > (int)rn_width) bx = (int)rn_width; if (by > (int)rn_height) by = (int)rn_height;
  for (int y = ay; y < by; y++) {
    u32 *row = rn_pixels + (size_t)y * rn_width; float py = (float)y + .5f;
    for (int x = ax; x < bx; x++) {
      float px = (float)x + .5f;
      float c = cover(px, py, x0, y0, x1, y1, r);
      if (hole && c > 0) { float h = cover(px, py, ix0, iy0, ix1, iy1, ir); c -= h; }
      if (c > 0) blend(row + x, argb, c * alpha);
    }
  }
}
void rn_rect(float x, float y, float w, float h, uint32_t argb, float radius, float alpha) {
  if (w <= 0 || h <= 0) return;
  fill(x * S, y * S, (x + w) * S, (y + h) * S, radius * S, 0, 0, 0, 0, 0, 0, argb, alpha);
}
void rn_border(float x, float y, float w, float h, uint32_t argb, float radius, float width, float alpha) {
  if (w <= 0 || h <= 0 || width <= 0) return;
  float ir = radius - width; if (ir < 0) ir = 0;
  fill(x * S, y * S, (x + w) * S, (y + h) * S, radius * S, 1, (x + width) * S, (y + width) * S, (x + w - width) * S,
       (y + h - width) * S, ir * S, argb, alpha);
}

// ---- texts ----
static u32 next_cp(const char *s, u32 n, u32 *i) {
  const unsigned char *u = (const unsigned char *)s; u32 c = u[*i];
  int k = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
  if (k) c &= 0x3F >> k;
  (*i)++;
  while (k-- && *i < n) c = c << 6 | (u[(*i)++] & 0x3F);
  return c;
}
typedef struct { u32 from, to; float width; } Line;
// the text broken into lines no wider than max (< 0: no limit), in units of the em scale given
static u32 lines_of(const char *s, u32 n, float em, float max, Line *out, u32 cap) {
  font_init();
  u32 count = 0, from = 0, i = 0, brk = 0; float w = 0, at_brk = 0; u32 prev = 0;
  while (i < n) {
    u32 at = i, c = next_cp(s, n, &i);
    if (c == '\n') { if (count < cap) out[count++] = (Line){ from, at, w }; from = i; w = 0; brk = 0; prev = 0; continue; }
    int adv, lsb; stbtt_GetCodepointHMetrics(&font, (int)c, &adv, &lsb);
    float cw = (float)adv * em + (prev ? (float)stbtt_GetCodepointKernAdvance(&font, (int)prev, (int)c) * em : 0);
    if (c == ' ') { brk = i; at_brk = w; }
    if (max >= 0 && w + cw > max + .01f && at > from) {
      if (brk > from) { if (count < cap) out[count++] = (Line){ from, brk - 1, at_brk }; i = brk; from = brk; }
      else { if (count < cap) out[count++] = (Line){ from, at, w }; i = at; from = at; }
      w = 0; brk = 0; prev = 0; continue;
    }
    w += cw; prev = c;
  }
  if (count < cap && (from < n || count == 0)) out[count++] = (Line){ from, n, w };
  return count;
}
static float natural_line(float em) { return (float)(f_ascent - f_descent + f_gap) * em; }

void rn_text_measure(const char *s, uint32_t n, float size, int bold, float max_width, float line_height, float *w, float *h) {
  font_init();
  float em = stbtt_ScaleForMappingEmToPixels(&font, size);
  Line lines[256]; u32 k = lines_of(s, n, em, max_width, lines, 256);
  float mw = 0; for (u32 i = 0; i < k; i++) if (lines[i].width > mw) mw = lines[i].width;
  if (bold) mw += size / 24.f;
  *w = ceilf(mw); *h = ceilf((float)k * (line_height > 0 ? line_height : natural_line(em)));
}

// one glyph's coverage at a size in pixels and a quarter-pixel offset, kept once drawn; the table is emptied when
// three quarters full (many characters, or many sizes), so that a probe always ends at a free slot
typedef struct { u32 cp, size4, shift; int x0, y0, w, h; unsigned char *bits; } Glyph;
static Glyph cache[2048]; static u32 cached;
static Glyph *glyph(u32 cp, float px, float shift) {
  u32 size4 = (u32)(px * 4.f + .5f), sh = (u32)(shift * 4.f) & 3;
  if (cached >= 1536) { for (u32 i = 0; i < 2048; i++) free(cache[i].bits); memset(cache, 0, sizeof cache); cached = 0; }
  u32 hsh = (cp * 2654435761u ^ size4 * 40503u ^ sh) & 2047;
  for (u32 probe = 0; probe < 2048; probe++, hsh = (hsh + 1) & 2047) {
    Glyph *g = &cache[hsh];
    if (g->bits && g->cp == cp && g->size4 == size4 && g->shift == sh) return g;
    if (!g->bits) {
      float sc = stbtt_ScaleForMappingEmToPixels(&font, (float)size4 / 4.f);
      int x0, y0, x1, y1; stbtt_GetCodepointBitmapBoxSubpixel(&font, (int)cp, sc, sc, (float)sh / 4.f, 0, &x0, &y0, &x1, &y1);
      int w = x1 - x0, h = y1 - y0; if (w < 0) w = 0; if (h < 0) h = 0;
      g->bits = calloc(1, (size_t)(w * h) + 1);
      if (w && h) stbtt_MakeCodepointBitmapSubpixel(&font, g->bits, w, h, w, sc, sc, (float)sh / 4.f, 0, (int)cp);
      cached++;
      g->cp = cp; g->size4 = size4; g->shift = sh; g->x0 = x0; g->y0 = y0; g->w = w; g->h = h;
      return g;
    }
  }
  return 0;
}
void rn_text(float x, float y, float w, float h, const char *s, uint32_t n, float size, int bold, uint32_t argb, int align,
             float line_height, float alpha) {
  (void)h;
  font_init();
  float em = stbtt_ScaleForMappingEmToPixels(&font, size);
  Line lines[256]; u32 k = lines_of(s, n, em, w + .5f, lines, 256);
  float lh = line_height > 0 ? line_height : natural_line(em);
  float base = (float)f_ascent * em + (lh - natural_line(em)) * .5f;
  float px = size * S, pem = em * S;
  for (u32 l = 0; l < k; l++) {
    float lx = align == 1 ? x + (w - lines[l].width) * .5f : align == 2 ? x + w - lines[l].width : x;
    float pen = lx * S, by = (y + (float)l * lh + base) * S;
    u32 i = lines[l].from, prev = 0;
    while (i < lines[l].to) {
      u32 c = next_cp(s, lines[l].to, &i);
      if (prev) pen += (float)stbtt_GetCodepointKernAdvance(&font, (int)prev, (int)c) * pem;
      float fx = floorf(pen); Glyph *g = glyph(c, px, pen - fx);
      int ox = (int)fx + g->x0, oy = (int)floorf(by + .5f) + g->y0;
      for (int pass = 0; pass <= bold; pass++) {
        int dx = pass ? (int)(px / 24.f + 1.f) : 0;
        for (int gy = 0; gy < g->h; gy++) {
          int yy = oy + gy; if (yy < 0 || yy >= (int)rn_height) continue;
          u32 *row = rn_pixels + (size_t)yy * rn_width;
          for (int gx = 0; gx < g->w; gx++) {
            int xx = ox + gx + dx; if (xx < 0 || xx >= (int)rn_width) continue;
            unsigned char v = g->bits[gy * g->w + gx];
            if (v) blend(row + xx, argb, alpha * (float)v / 255.f);
          }
        }
      }
      int adv, lsb; stbtt_GetCodepointHMetrics(&font, (int)c, &adv, &lsb);
      pen += (float)adv * pem; prev = c;
    }
  }
}
