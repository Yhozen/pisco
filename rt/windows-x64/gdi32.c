// SPDX-License-Identifier: GPL-2.0-or-later
// gdi32 for 64-bit programs. What a program draws with GDI on the screen or in a window is shown nowhere: a window shows
// the frames of Direct3D and Vulkan. Those calls succeed. A bitmap has real pixels: rectangles, lines, points and copies
// between bitmaps are done. Text has no font here (the 32-bit runtime's gdi32 has: its Liberation Sans would be in every
// module), so a text function says it failed, as do shapes that are not done, once in the log. Regions are real.
#include "rt.h"

#include "screen.h"
enum { T_DC = 1, T_BITMAP, T_FONT, T_BRUSH, T_PEN, T_REGION };
enum { STOCK = 0x80000000u, FIRST = 0x05050000, OBJECTS = 4096, HDC_SCREEN = 0x01010000, HDC_WINDOW = HDC_SCREEN + 0x100, WINDOW_DCS = 64 };
typedef struct { s32 l, t, r, b; } Box;
typedef struct {
  u8 type, screen, top_down, dib;   // a DC: the screen's or a window's; a bitmap: its first row is the top one, it is a DIB section
  u32 handle;
  s32 w, h; u32 bpp, pitch, comp, masks[3]; u8 *bits;                                // a bitmap
  u8 logfont[92];                                                                    // a font: LOGFONTW
  u32 color, style; s32 width;                                                       // a brush (BS_SOLID 0, BS_NULL 1), a pen (PS_SOLID 0 .. PS_NULL 5)
  u32 bitmap, font, brush, pen, text_color, bk_color, bk_mode, align; s32 x, y;      // a DC
  Box *boxes; u32 n;                                                                 // a region: rows of rectangles, none over another
} Gdi;
static Gdi *objects[OBJECTS], stock[21], screen_dcs[3], window_dcs[WINDOW_DCS];
static u64 dc_windows[WINDOW_DCS]; static u8 dc_formats[WINDOW_DCS];   // the window a DC is of, and its pixel format
static pthread_mutex_t gdi_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t stock_once = PTHREAD_ONCE_INIT;
static void dc_reset(Gdi *d) { d->type = T_DC; d->bitmap = STOCK + 20; d->font = STOCK + 13; d->brush = STOCK; d->pen = STOCK + 7; d->bk_color = 0xFFFFFF; d->bk_mode = 2; }   // what a new DC has: a bitmap of one point, SYSTEM_FONT, WHITE_BRUSH, BLACK_PEN; OPAQUE
static void stock_make(void) { // GetStockObject's: brushes 0 to 5 and 18, pens 6 to 8 and 19, fonts 10 to 17; 20 is ours, a new DC's bitmap
  static const u32 gray[5] = {0xFFFFFF, 0xC0C0C0, 0x808080, 0x404040, 0};
  for (u32 i = 0; i < 21; i++) {
    Gdi *o = &stock[i]; o->handle = STOCK + i;
    if (i < 6 || i == 18) { o->type = T_BRUSH; o->color = i < 5 ? gray[i] : 0xFFFFFF; o->style = i == 5; }
    else if (i < 9 || i == 19) { o->type = T_PEN; o->color = i == 6 ? 0xFFFFFF : 0; o->style = i == 8 ? 5 : 0; }
    else if (i >= 10 && i < 18 && i != 15) {
      o->type = T_FONT; s32 h = i == 17 ? -11 : 16; memcpy(o->logfont, &h, 4); s32 w = i == 17 ? 400 : 700; memcpy(o->logfont + 16, &w, 4);
      const char *f = i == 17 ? "MS Shell Dlg" : "System"; for (u32 k = 0; f[k]; k++) o->logfont[28 + 2 * k] = (u8)f[k];
    } else if (i == 20) { o->type = T_BITMAP; o->w = o->h = 1; o->bpp = 1; o->pitch = 4; o->bits = calloc(1, 4); }
  }
  for (u32 i = 1; i < 3; i++) { dc_reset(&screen_dcs[i]); screen_dcs[i].screen = 1; screen_dcs[i].handle = HDC_SCREEN + i; }
  for (u32 i = 0; i < WINDOW_DCS; i++) { dc_reset(&window_dcs[i]); window_dcs[i].screen = 1; window_dcs[i].handle = HDC_WINDOW + i; }
}
static Gdi *get(u64 h, int type) {
  pthread_once(&stock_once, stock_make); Gdi *o = 0;
  if (h >= STOCK && h < STOCK + 21) o = &stock[h - STOCK];
  else if (h > HDC_SCREEN && h < HDC_SCREEN + 3) o = &screen_dcs[h - HDC_SCREEN];
  else if (h >= HDC_WINDOW && h < HDC_WINDOW + WINDOW_DCS) o = &window_dcs[h - HDC_WINDOW];
  else if (h > FIRST && h < FIRST + OBJECTS) o = __atomic_load_n(&objects[h - FIRST], __ATOMIC_ACQUIRE);
  return o && (!type || o->type == type) ? o : 0;
}
static Gdi *make(Cpu *c, int type) {
  pthread_once(&stock_once, stock_make); Gdi *o = calloc(1, sizeof *o); u32 i = 1; if (!o) { SET_LAST_ERROR(8); return 0; }
  o->type = (u8)type;
  pthread_mutex_lock(&gdi_lock); while (i < OBJECTS && objects[i]) i++; if (i < OBJECTS) { o->handle = FIRST + i; objects[i] = o; } pthread_mutex_unlock(&gdi_lock);
  if (i == OBJECTS) { free(o); SET_LAST_ERROR(8); return 0; }
  return o;
}
static void drop(Gdi *o) { pthread_mutex_lock(&gdi_lock); objects[o->handle - FIRST] = 0; pthread_mutex_unlock(&gdi_lock); free(o->bits); free(o->boxes); free(o); }
IMP(gdi32, GetStockObject) { u32 n = (u32)ARG(0); Gdi *o = n < 20 ? get(STOCK + n, 0) : 0; RET(o && o->type ? o->handle : 0); }
IMP(gdi32, DeleteObject) {   // a stock object stays
  Gdi *o = get(ARG(0), 0); if (!o || !o->type || o->type == T_DC) { RET(0); return; }
  if (o->handle < STOCK) drop(o);
  RET(1);
}
IMP(gdi32, GetICMProfileW) { SET_LAST_ERROR(2); RET(0); }   // (dc, &size, file name): the display has no colour profile

// ---- device contexts ----
// (window or 0): the screen has one, and a window one of its own, the same at every call (OpenGL draws into the window its DC is
// of). DestroyWindow gives it back (gdi_window_gone). While 64 windows have one, another gets the screen's
void imp_user32_IsWindow(Cpu *c);
static int is_window(Cpu *c, u64 h) { u64 a = R[RCX], r = R[RAX]; R[RCX] = h; imp_user32_IsWindow(c); int v = R[RAX] != 0; R[RCX] = a; R[RAX] = r; return v; }
u64 gdi_window_dc(Cpu *c, u64 window) {
  u32 i = 0; pthread_once(&stock_once, stock_make); pthread_mutex_lock(&gdi_lock);
  while (i < WINDOW_DCS && dc_windows[i] != window) i++;
  if (i == WINDOW_DCS) for (i = 0; i < WINDOW_DCS && dc_windows[i];) i++;
  if (i < WINDOW_DCS && dc_windows[i] != window) { dc_windows[i] = window; dc_formats[i] = 0; dc_reset(&window_dcs[i]); }
  pthread_mutex_unlock(&gdi_lock);
  return i < WINDOW_DCS ? HDC_WINDOW + i : HDC_SCREEN + 1;
}
__attribute__((weak)) void gl_window_gone(u64 window);   // opengl32.c, where the recipe names it
void gdi_window_gone(u64 window) { if (gl_window_gone) gl_window_gone(window); pthread_mutex_lock(&gdi_lock); for (u32 i = 0; i < WINDOW_DCS; i++) if (dc_windows[i] == window) { dc_windows[i] = 0; dc_formats[i] = 0; } pthread_mutex_unlock(&gdi_lock); }   // DestroyWindow's
u64 gdi_dc_window(u64 dc) { return dc >= HDC_WINDOW && dc < HDC_WINDOW + WINDOW_DCS ? dc_windows[dc - HDC_WINDOW] : 0; }   // 0: no window's
static void window_dc(Cpu *c) { if (!ARG(0)) { RET(HDC_SCREEN + 1); return; } if (!is_window(c, ARG(0))) { SET_LAST_ERROR(1400); RET(0); return; } RET(gdi_window_dc(c, ARG(0))); }
IMP(user32, GetDC) { window_dc(c); }
IMP(user32, GetDCEx) { window_dc(c); }   // (window, region, flags)
IMP(user32, ReleaseDC) { Gdi *d = get(ARG(1), T_DC); RET(d && d->screen); }
IMP(gdi32, CreateDCW) { RET(HDC_SCREEN + 2); }   // (driver "DISPLAY" or a monitor's device, ...): the display's
IMP(gdi32, CreateCompatibleDC) { Gdi *d = make(c, T_DC); if (d) dc_reset(d); RET(d ? d->handle : 0); }
IMP(gdi32, DeleteDC) { Gdi *d = get(ARG(0), T_DC); if (d && !d->screen) drop(d); RET(d != 0); }
// (dc, index): the display's, at 96 dpi
IMP(gdi32, GetDeviceCaps) {
  switch ((s32)ARG(1)) {
  case 2: RET(1); return;                                          // TECHNOLOGY: DT_RASDISPLAY
  case 4: RET(SCREEN_W * 254 / 960); return; case 6: RET(SCREEN_H * 254 / 960); return;   // HORZSIZE, VERTSIZE in mm
  case 8: case 118: RET(SCREEN_W); return; case 10: case 117: RET(SCREEN_H); return;      // HORZRES, VERTRES, DESKTOPHORZRES, DESKTOPVERTRES
  case 12: RET(32); return; case 14: RET(1); return;               // BITSPIXEL, PLANES
  case 24: RET(-1); return;                                        // NUMCOLORS: more than 256
  case 88: case 90: RET(96); return;                               // LOGPIXELSX, LOGPIXELSY
  case 108: RET(24); return;                                       // COLORRES
  case 116: RET(60); return;                                       // VREFRESH
  default: RET(0); return;
  }
}
// (dc, object): the object of that kind the DC had. A bitmap goes in a memory DC alone. A region clips nothing here
IMP(gdi32, SelectObject) {
  Gdi *d = get(ARG(0), T_DC), *o = get(ARG(1), 0);
  if (!d || !o || !o->type || o->type == T_DC || (o->type == T_BITMAP && d->screen)) { RET(0); return; }
  if (o->type == T_REGION) { RET(o->n > 1 ? 3 : o->n + 1); return; }   // NULLREGION, SIMPLEREGION, COMPLEXREGION
  u32 *slot = o->type == T_BITMAP ? &d->bitmap : o->type == T_FONT ? &d->font : o->type == T_BRUSH ? &d->brush : &d->pen, old = *slot;
  *slot = o->handle; RET(old);
}
// the setters give what was set before, or their own value for no DC
#define SET(field, none) do { Gdi *d = get(ARG(0), T_DC); if (!d) { RET(none); return; } u32 old = d->field; d->field = (u32)ARG(1); RET(old); } while (0)
IMP(gdi32, SetTextColor) { SET(text_color, 0xFFFFFFFFu); }
IMP(gdi32, SetBkColor) { SET(bk_color, 0xFFFFFFFFu); }
IMP(gdi32, SetBkMode) { SET(bk_mode, 0); }
IMP(gdi32, SetTextAlign) { SET(align, 0xFFFFFFFFu); }
IMP(gdi32, MoveToEx) { // (dc, x, y, POINT * for the place before)
  Gdi *d = get(ARG(0), T_DC); if (!d) { RET(0); return; }
  if (ARG(3)) { M32(ARG(3)) = (u32)d->x; M32(ARG(3) + 4) = (u32)d->y; }
  d->x = (s32)ARG(1); d->y = (s32)ARG(2); RET(1);
}

// ---- brushes, pens, fonts ----
IMP(gdi32, CreateSolidBrush) { Gdi *o = make(c, T_BRUSH); if (o) o->color = (u32)ARG(0) & 0xFFFFFF; RET(o ? o->handle : 0); }
IMP(gdi32, CreatePen) { Gdi *o = make(c, T_PEN); if (o) { o->style = (u32)ARG(0); o->width = (s32)ARG(1); o->color = (u32)ARG(2) & 0xFFFFFF; } RET(o ? o->handle : 0); }   // (style, width, colour)
IMP(gdi32, CreateFontIndirectW) { if (!ARG(0)) { RET(0); return; } Gdi *o = make(c, T_FONT); if (o) memcpy(o->logfont, (void *)GP(ARG(0)), 92); RET(o ? o->handle : 0); }
IMP(gdi32, CreateFontW) { // a LOGFONTW's fields, one argument each: five numbers, eight bytes, the name
  Gdi *o = make(c, T_FONT); if (!o) { RET(0); return; }
  for (u32 i = 0; i < 5; i++) { u32 v = (u32)ARG(i); memcpy(o->logfont + 4 * i, &v, 4); }
  for (u32 i = 0; i < 8; i++) o->logfont[20 + i] = (u8)ARG(5 + i);
  if (ARG(13)) for (u32 i = 0; i < 31 && M16(ARG(13) + 2 * i); i++) { u16 ch = M16(ARG(13) + 2 * i); memcpy(o->logfont + 28 + 2 * i, &ch, 2); }
  RET(o->handle);
}

// ---- bitmaps ----
static Gdi *bitmap(Cpu *c, s32 w, s32 h, u32 bpp) {
  if (w < 0) w = -w; if (w > 32768 || h > 32768 || w <= 0 || h <= 0) { SET_LAST_ERROR(87); return 0; }
  Gdi *b = make(c, T_BITMAP); if (!b) return 0;
  b->w = w; b->h = h; b->bpp = bpp; b->pitch = (((u32)w * bpp + 31) / 32) * 4; b->bits = calloc(b->pitch, (size_t)h);
  if (!b->bits) { drop(b); SET_LAST_ERROR(8); return 0; }
  if (bpp == 16) { b->masks[0] = 0x7C00; b->masks[1] = 0x3E0; b->masks[2] = 0x1F; } else if (bpp >= 24) { b->masks[0] = 0xFF0000; b->masks[1] = 0xFF00; b->masks[2] = 0xFF; }
  return b;
}
IMP(gdi32, CreateCompatibleBitmap) { // (dc, width, height): the display's format, black. A new memory DC's is of one bit, as documented
  Gdi *d = get(ARG(0), T_DC), *held = d && !d->screen ? get(d->bitmap, T_BITMAP) : 0; s32 h = (s32)ARG(2);
  if (!d) { SET_LAST_ERROR(6); RET(0); return; }
  if (!(s32)ARG(1) || !h) { RET(STOCK + 20); return; }
  Gdi *b = bitmap(c, (s32)ARG(1), h < 0 ? -h : h, held ? held->bpp : 32); RET(b ? b->handle : 0);
}
IMP(gdi32, CreateBitmap) { // (width, height, planes, bits a pixel, bits or 0): rows from the top, each a whole number of 16-bit words
  s32 w = (s32)ARG(0), h = (s32)ARG(1); u32 bpp = (u32)ARG(3); u64 in = ARG(4);
  if (w < 0) w = -w; if (h < 0) h = -h;
  if (!w || !h) { RET(STOCK + 20); return; }
  if ((u32)ARG(2) != 1 || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)) { SET_LAST_ERROR(87); RET(0); return; }
  Gdi *b = bitmap(c, w, h, bpp); if (!b) { RET(0); return; }
  b->top_down = 1; u32 row = (((u32)w * bpp + 15) / 16) * 2;
  if (in) for (s32 y = 0; y < h; y++) memcpy(b->bits + (size_t)b->pitch * (size_t)y, (void *)GP(in + (u64)row * (u64)y), row);
  RET(b->handle);
}
// (dc, BITMAPINFO *, usage, &bits, file mapping, offset): uncompressed (BI_RGB 0) or with masks (BI_BITFIELDS 3); a height
// below zero puts the top row first. Its pixels in a file mapping are not done
IMP(gdi32, CreateDIBSection) {
  u64 bi = ARG(1), out = ARG(3); if (out) M64(out) = 0;
  if (!bi || M32(bi) < 40 || ARG(4)) { SET_LAST_ERROR(87); RET(0); return; }
  s32 w = (s32)M32(bi + 4), h = (s32)M32(bi + 8); u32 bpp = M16(bi + 14), comp = M32(bi + 16);
  if (w <= 0 || !h || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) || (comp && (comp != 3 || (bpp != 16 && bpp != 32)))) { SET_LAST_ERROR(87); RET(0); return; }
  Gdi *b = bitmap(c, w, h < 0 ? -h : h, bpp); if (!b) { RET(0); return; }
  b->dib = 1; b->top_down = h < 0; b->comp = comp; if (comp == 3) memcpy(b->masks, (void *)GP(bi + 40), 12);
  if (out) M64(out) = (uptr)b->bits;
  RET(b->handle);
}
// a pixel as 0x00rrggbb; one of 4 or 8 bits has a colour table, which is not kept: neither read nor written
static int drawable(const Gdi *b) { return b && b->bits && (b->bpp == 1 || b->bpp >= 24 || b->bpp == 16); }
static u8 *row_of(const Gdi *b, s32 y) { return b->bits + (size_t)b->pitch * (size_t)(b->top_down ? y : b->h - 1 - y); }
static u32 field(u32 v, u32 mask) { if (!mask) return 0; int s = __builtin_ctz(mask); u32 top = mask >> s; return ((v & mask) >> s) * 255 / top; }
static u32 unfield(u32 v, u32 mask) { if (!mask) return 0; int s = __builtin_ctz(mask); u32 top = mask >> s; return (v * top + 127) / 255 << s; }
static u32 px_get(const Gdi *b, s32 x, s32 y) {
  const u8 *r = row_of(b, y); u32 v = 0;
  if (b->bpp == 1) return r[x >> 3] >> (7 - (x & 7)) & 1 ? 0xFFFFFF : 0;
  memcpy(&v, r + (size_t)x * (b->bpp / 8), b->bpp / 8);
  return field(v, b->masks[0]) << 16 | field(v, b->masks[1]) << 8 | field(v, b->masks[2]);
}
static void px_put(const Gdi *b, s32 x, s32 y, u32 rgb) {
  if (x < 0 || y < 0 || x >= b->w || y >= b->h) return;
  u8 *r = row_of(b, y);
  if (b->bpp == 1) { u8 bit = (u8)(0x80 >> (x & 7)); if ((rgb >> 16 & 255) + (rgb >> 8 & 255) + (rgb & 255) >= 384) r[x >> 3] |= bit; else r[x >> 3] &= (u8)~bit; return; }
  u32 v = unfield(rgb >> 16 & 255, b->masks[0]) | unfield(rgb >> 8 & 255, b->masks[1]) | unfield(rgb & 255, b->masks[2]);
  memcpy(r + (size_t)x * (b->bpp / 8), &v, b->bpp / 8);
}
static u32 rgb_of(u32 colorref) { return (colorref & 0xFF) << 16 | (colorref & 0xFF00) | (colorref >> 16 & 0xFF); }
// (dc, bitmap, first line, lines, bits or 0, BITMAPINFO *, DIB_RGB_COLORS 0): with no bits, the format. A header
// whose biBitCount is 0 gets the bitmap's (32 bits, BI_BITFIELDS); one that says 32 bits and BI_BITFIELDS gets its
// three masks after it (red 0xFF0000, green, blue). With bits, the pixels in 32 or 24 bits; from
// 32 to 32 with their fourth byte, which may be an icon's alpha
IMP(gdi32, GetDIBits) {
  Gdi *b = get(ARG(1), T_BITMAP); u64 bi = ARG(5);
  if (!b || !get(ARG(0), T_DC) || !bi || M32(bi) < 40) { RET(0); return; }
  if (!ARG(4)) {
    if (M16(bi + 14) == 0) {
      M32(bi + 4) = (u32)b->w; M32(bi + 8) = (u32)b->h; M16(bi + 12) = 1; M16(bi + 14) = 32; M32(bi + 16) = 3;   // BI_BITFIELDS
      M32(bi + 20) = (u32)(b->w * b->h * 4); M32(bi + 24) = 0; M32(bi + 28) = 0; M32(bi + 32) = 0; M32(bi + 36) = 0;
    } else if (M16(bi + 14) == 32 && M32(bi + 16) == 3) { M32(bi + 40) = 0xFF0000; M32(bi + 44) = 0xFF00; M32(bi + 48) = 0xFF; }
    RET(1); return;
  }
  u32 bpp = M16(bi + 14), first = (u32)ARG(2), lines = (u32)ARG(3); s32 w = (s32)M32(bi + 4), way = (s32)M32(bi + 8);
  if ((bpp != 32 && bpp != 24) || w <= 0 || first >= (u32)b->h || !drawable(b)) { RET(0); return; }
  if (lines > (u32)b->h - first) lines = (u32)b->h - first;
  u32 pitch = ((u32)w * bpp / 8 + 3) & ~3u;
  for (u32 k = 0; k < lines; k++) {   // scan lines are counted from the bottom one, or from the top for a height below zero
    u8 *to = (u8 *)GP(ARG(4) + (u64)pitch * k); s32 y = way < 0 ? (s32)(first + k) : b->h - 1 - (s32)(first + k);
    memset(to, 0, pitch); if (bpp == 32 && b->bpp == 32 && b->masks[0] == 0xFF0000) { memcpy(to, row_of(b, y), 4 * (size_t)(w < b->w ? w : b->w)); continue; }
    for (s32 x = 0; x < w && x < b->w; x++) { u32 v = px_get(b, x, y); memcpy(to + (size_t)x * (bpp / 8), &v, bpp / 8); }
  }
  RET(lines);
}
// (object, bytes, buffer or 0): BITMAP (32), a DIB section's DIBSECTION (104), LOGFONTW (92), LOGBRUSH (16) or LOGPEN (16): the bytes
IMP(gdi32, GetObjectW) {
  Gdi *o = get(ARG(0), 0); u32 size = (u32)ARG(1), n = 0; u64 out = ARG(2); u8 d[104] = {0};
#define PUT(at, val) do { u32 v_ = (u32)(val); memcpy(d + (at), &v_, 4); } while (0)
  if (o && o->type == T_BITMAP) {
    n = 32; PUT(4, o->w); PUT(8, o->h); PUT(12, o->dib ? o->pitch : ((u32)o->w * o->bpp + 15) / 16 * 2); d[16] = 1; d[18] = (u8)o->bpp;   // type 0, width, height, bytes a row (whole 32-bit words in a DIB, 16-bit ones else), planes, bits a pixel, the bits
    if (o->dib) {
      u64 at = (uptr)o->bits; memcpy(d + 24, &at, 8);
      if (size >= 104) { n = 104; PUT(32, 40); PUT(36, o->w); PUT(40, o->h); d[44] = 1; d[46] = (u8)o->bpp; PUT(48, o->comp); PUT(52, o->pitch * (u32)o->h); if (o->comp == 3) memcpy(d + 72, o->masks, 12); }   // the BITMAPINFOHEADER, the masks
    }
  } else if (o && o->type == T_FONT) { n = 92; memcpy(d, o->logfont, 92); }
  else if (o && o->type == T_BRUSH) { n = 16; PUT(0, o->style); PUT(4, o->color); }
  else if (o && o->type == T_PEN) { n = 16; PUT(0, o->style); PUT(4, o->width); PUT(12, o->color); }
#undef PUT
  if (!n) { SET_LAST_ERROR(6); RET(0); return; }
  if (!out) { RET(n); return; }
  if (size < n) { if (o->type != T_FONT) { RET(0); return; } n = size; }
  memcpy((void *)GP(out), d, n); RET(n);
}
IMP(gdi32, GetObjectA) {   // the same, but for a font, whose name is narrow (LOGFONTA, 60 bytes)
  Gdi *o = get(ARG(0), T_FONT); if (!o) { imp_gdi32_GetObjectW(c); return; }
  u32 size = (u32)ARG(1); u8 d[60] = {0}; memcpy(d, o->logfont, 28); for (int i = 0; i < 31; i++) d[28 + i] = o->logfont[28 + 2 * i];
  if (!ARG(2)) { RET(60); return; }
  if (size > 60) size = 60; memcpy((void *)GP(ARG(2)), d, size); RET(size);
}

// ---- drawing ----
// What is not done: on the screen and in a window it makes no difference, so TRUE; in a bitmap FALSE, and said once for each
static u64 not_drawn(Cpu *c, const char *what, u32 bit) {
  Gdi *d = get(ARG(0), T_DC); static u32 told;
  if (!d) { SET_LAST_ERROR(6); return 0; }
  if (d->screen) return 1;
  if (!(__atomic_fetch_or(&told, 1u << bit, __ATOMIC_RELAXED) & 1u << bit)) rt_log("gdi32: %s into a bitmap is not done", what);
  return 0;
}
static u64 no_text(Cpu *c) { static int told; if (!told++) rt_log("gdi32: there is no font here: text is neither drawn nor measured"); (void)c; return 0; }
static Gdi *target(Gdi *d) { Gdi *b = d && !d->screen ? get(d->bitmap, T_BITMAP) : 0; return drawable(b) ? b : 0; }
static void fill(const Gdi *b, s32 l, s32 t, s32 r, s32 bo, u32 rgb) {
  if (l < 0) l = 0; if (t < 0) t = 0; if (r > b->w) r = b->w; if (bo > b->h) bo = b->h;
  for (s32 y = t; y < bo; y++) for (s32 x = l; x < r; x++) px_put(b, x, y, rgb);
}
// the system's colours, as Windows 10 has them: 0x00bbggrr
static const u32 sys_colors[31] = {
  0xC8C8C8, 0x000000, 0xD1B499, 0xDBCDBF, 0xF0F0F0, 0xFFFFFF, 0x646464, 0x000000, 0x000000, 0x000000,
  0xB4B4B4, 0xFCF7F4, 0xABABAB, 0xD77800, 0xFFFFFF, 0xF0F0F0, 0xA0A0A0, 0x6D6D6D, 0x000000, 0x000000,
  0xFFFFFF, 0x696969, 0xE3E3E3, 0x000000, 0xE1FFFF, 0x000000, 0xCC6600, 0xEAD1B9, 0xF2E4D7, 0xD77800, 0xF0F0F0};
IMP(user32, GetSysColor) { u32 i = (u32)ARG(0); RET(i < 31 ? sys_colors[i] : 0); }
static int brush_color(u64 h, u32 *color) { // 1 a colour, 0 none to paint with, -1 no brush. A system colour's number and one more is a brush too, and GetSysColorBrush's (rt/gdk/window.c)
  if (h >= 1 && h <= 31) { *color = sys_colors[h - 1]; return 1; }
  if (h >= 0x10100 && h < 0x10100 + 31) { *color = sys_colors[h - 0x10100]; return 1; }
  Gdi *o = get(h, T_BRUSH); if (!o) return -1;
  *color = o->color; return o->style != 1;
}
IMP(user32, FillRect) { // (dc, RECT *, brush)
  Gdi *d = get(ARG(0), T_DC), *b = target(d); u64 r = ARG(1); u32 color; int k = brush_color(ARG(2), &color);
  if (!d || !r || k < 0) { SET_LAST_ERROR(6); RET(0); return; }
  if (b && k) fill(b, (s32)M32(r), (s32)M32(r + 4), (s32)M32(r + 8), (s32)M32(r + 12), rgb_of(color));
  RET(b || d->screen);
}
IMP(gdi32, Rectangle) { // (dc, left, top, right, bottom): the brush inside, the pen one point wide around
  Gdi *d = get(ARG(0), T_DC), *b = target(d), *p = d ? get(d->pen, T_PEN) : 0; u32 color; s32 l = (s32)ARG(1), t = (s32)ARG(2), r = (s32)ARG(3), bo = (s32)ARG(4);
  if (!d) { SET_LAST_ERROR(6); RET(0); return; }
  if (b && l < r && t < bo) {
    if (brush_color(d->brush, &color) > 0) fill(b, l, t, r, bo, rgb_of(color));
    if (p && p->style != 5) { u32 q = rgb_of(p->color); fill(b, l, t, r, t + 1, q); fill(b, l, bo - 1, r, bo, q); fill(b, l, t, l + 1, bo, q); fill(b, r - 1, t, r, bo, q); }
  }
  RET(b || d->screen);
}
IMP(gdi32, LineTo) { // (dc, x, y): from the pen's place to there, that point left out, one point wide; the pen's place is then there
  Gdi *d = get(ARG(0), T_DC), *b = target(d), *p = d ? get(d->pen, T_PEN) : 0; s32 x1 = (s32)ARG(1), y1 = (s32)ARG(2);
  if (!d) { SET_LAST_ERROR(6); RET(0); return; }
  if (b && p && p->style != 5) {
    s64 dx = llabs((s64)x1 - d->x), dy = llabs((s64)y1 - d->y), n = dx > dy ? dx : dy;
    for (s64 i = 0; i < n && i < 65536; i++) px_put(b, (s32)(d->x + (2 * i * (x1 - (s64)d->x) + (x1 > d->x ? n : -n)) / (2 * n)), (s32)(d->y + (2 * i * (y1 - (s64)d->y) + (y1 > d->y ? n : -n)) / (2 * n)), rgb_of(p->color));
  }
  d->x = x1; d->y = y1; RET(b || d->screen);
}
IMP(gdi32, RoundRect) { RET(not_drawn(c, "RoundRect", 0)); }
IMP(gdi32, Polygon) { RET(not_drawn(c, "Polygon", 1)); }
// (dc, x, y, width, height, from dc, x, y, operation): between bitmaps SRCCOPY, SRCPAINT, SRCAND, SRCINVERT, and BLACKNESS, WHITENESS
// and PATCOPY, which take nothing. The screen cannot be read: FALSE
IMP(gdi32, BitBlt) {
  Gdi *d = get(ARG(0), T_DC), *s = get(ARG(5), T_DC), *b = target(d), *a = target(s); s32 x = (s32)ARG(1), y = (s32)ARG(2), w = (s32)ARG(3), h = (s32)ARG(4), sx = (s32)ARG(6), sy = (s32)ARG(7);
  u32 op = (u32)ARG(8) & 0xFFFFFF, color; int takes = op != 0x42 && op != 0xFF0062 && op != 0xF00021;
  if (!d || (takes && !s)) { SET_LAST_ERROR(6); RET(0); return; }
  if (takes && s->screen) { static int told; if (!told++) rt_log("gdi32: BitBlt from the screen: what it shows cannot be read here"); SET_LAST_ERROR(6); RET(0); return; }
  if (d->screen) { RET(1); return; }
  if (!b || (takes && !a) || (takes && op != 0xCC0020 && op != 0xEE0086 && op != 0x8800C6 && op != 0x660046)) { RET(not_drawn(c, "a BitBlt of this kind", 2)); return; }
  if (!takes) { int k = op == 0xF00021 ? brush_color(d->brush, &color) : 1; if (k > 0) fill(b, x, y, x + w, y + h, op == 0x42 ? 0 : op == 0xFF0062 ? 0xFFFFFF : rgb_of(color)); RET(1); return; }
  int up = a == b && sy < y, back = a == b && sx < x;   // over itself: from the end that is not written yet
  for (s32 j = 0; j < h; j++) for (s32 i = 0; i < w; i++) {
    s32 u = back ? w - 1 - i : i, v = up ? h - 1 - j : j; if (sx + u < 0 || sy + v < 0 || sx + u >= a->w || sy + v >= a->h || x + u < 0 || y + v < 0 || x + u >= b->w || y + v >= b->h) continue;
    u32 p = px_get(a, sx + u, sy + v); if (op != 0xCC0020) { u32 q = px_get(b, x + u, y + v); p = op == 0xEE0086 ? p | q : op == 0x8800C6 ? p & q : p ^ q; }
    if (a->bpp == 32 && b->bpp == 32 && op == 0xCC0020 && a->masks[0] == b->masks[0]) memcpy(row_of(b, y + v) + 4 * (size_t)(x + u), row_of(a, sy + v) + 4 * (size_t)(sx + u), 4);   // (with its fourth byte)
    else px_put(b, x + u, y + v, p);
  }
  RET(1);
}
IMP(gdi32, TextOutW) { RET(no_text(c)); }
IMP(gdi32, ExtTextOutW) { RET(no_text(c)); }
IMP(gdi32, GetTextExtentPoint32W) { if (ARG(3)) M64(ARG(3)) = 0; RET(no_text(c)); }   // (dc, text, characters, SIZE *)
IMP(gdi32, GetTextExtentPoint32A) { if (ARG(3)) M64(ARG(3)) = 0; RET(no_text(c)); }
IMP(gdi32, GetTextMetricsW) { RET(no_text(c)); }   // (dc, TEXTMETRICW *)
// (dc, 3 x 256 words): the display's gamma cannot be read or set
IMP(gdi32, GetDeviceGammaRamp) { SET_LAST_ERROR(50); RET(0); }
IMP(gdi32, SetDeviceGammaRamp) { SET_LAST_ERROR(50); RET(0); }
IMP(user32, DrawTextW) { RET(no_text(c)); }
// icons, cursors and states are handles nothing draws
IMP(user32, DrawIconEx) { RET(not_drawn(c, "DrawIconEx", 3)); }
IMP(user32, DrawStateW) { RET(not_drawn(c, "DrawState", 4)); }
// ---- a window as OpenGL draws into it: pixel formats and SwapBuffers. Without the library opengl32 (opengl32.c) there is no
// pixel format to choose and none to set (ERROR_INVALID_PIXEL_FORMAT) ----
__attribute__((weak)) int gl_swap_buffers(u64 dc);
// As DescribePixelFormat numbers them from 1: 32 bits of colour with 24 of depth and 8 of stencil, then without stencil. Double-buffered,
// and not GDI's own (no PFD_GENERIC_FORMAT). Which one a window has is kept; every one draws into the same buffers
enum { FORMATS = 2 };
static int no_format(Cpu *c) { SET_LAST_ERROR(2000); return 0; }
IMP(gdi32, DescribePixelFormat) {   // (dc, number, size, PIXELFORMATDESCRIPTOR * of 40 bytes or 0): how many there are
  u32 i = (u32)ARG(1); u64 p = ARG(3); if (!gl_swap_buffers || !get(ARG(0), T_DC) || (p && (i < 1 || i > FORMATS || (u32)ARG(2) < 40))) { RET(no_format(c)); return; }
  if (p) {
    static const u8 rgba[9] = {32, 8, 16, 8, 8, 8, 0, 8, 24};   // colour bits, then the bits and the shift of red, green, blue, alpha
    memset((void *)GP(p), 0, 40); M16(p) = 40; M16(p + 2) = 1; M32(p + 4) = 4 | 0x20 | 1;   // PFD_DRAW_TO_WINDOW, PFD_SUPPORT_OPENGL, PFD_DOUBLEBUFFER
    memcpy((void *)GP(p + 9), rgba, 9); M8(p + 23) = 24; M8(p + 24) = i == 1 ? 8 : 0;
  }
  RET(FORMATS);
}
IMP(gdi32, ChoosePixelFormat) {   // (dc, what is asked for): without stencil when none is asked for
  if (!gl_swap_buffers || !get(ARG(0), T_DC) || !ARG(1)) { RET(no_format(c)); return; }
  RET(M8(ARG(1) + 24) ? 1 : 2);
}
IMP(gdi32, SetPixelFormat) {   // (dc, number, description): once for a window, as documented
  u32 i = (u32)ARG(1); u8 *f = gdi_dc_window(ARG(0)) ? &dc_formats[ARG(0) - HDC_WINDOW] : 0;
  if (!gl_swap_buffers || !f || i < 1 || i > FORMATS || (*f && *f != i)) { RET(no_format(c)); return; }
  *f = (u8)i; RET(1);
}
IMP(gdi32, GetPixelFormat) { u32 i = gdi_dc_window(ARG(0)) ? dc_formats[ARG(0) - HDC_WINDOW] : 0; if (!i) { RET(no_format(c)); return; } RET(i); }
IMP(gdi32, SwapBuffers) { if (!gl_swap_buffers) { RET(no_format(c)); return; } if (!gl_swap_buffers(ARG(0))) { SET_LAST_ERROR(6); RET(0); return; } RET(1); }

// ---- regions ----
static int region_kind(const Gdi *g) { return g->n > 1 ? 3 : (int)g->n + 1; }   // NULLREGION 1, SIMPLEREGION 2, COMPLEXREGION 3
static void box_add(Gdi *g, Box b) {
  if (b.l >= b.r || b.t >= b.b) return;
  if (g->n) { Box *p = &g->boxes[g->n - 1]; if (p->t == b.t && p->b == b.b && p->r == b.l) { p->r = b.r; return; } }
  g->boxes = realloc(g->boxes, (g->n + 1) * sizeof *g->boxes); g->boxes[g->n++] = b;
}
static int in_region(const Gdi *g, s32 x, s32 y) { for (u32 i = 0; i < g->n; i++) { const Box *b = &g->boxes[i]; if (x >= b->l && x < b->r && y >= b->t && y < b->b) return 1; } return 0; }
IMP(gdi32, CreateRectRgn) {
  Gdi *g = make(c, T_REGION); if (!g) { RET(0); return; }
  s32 l = (s32)ARG(0), t = (s32)ARG(1), r = (s32)ARG(2), b = (s32)ARG(3); box_add(g, (Box){l < r ? l : r, t < b ? t : b, l < r ? r : l, t < b ? b : t}); RET(g->handle);
}
IMP(gdi32, CreateRoundRectRgn) { // (left, top, right, bottom, the corners' ellipse: width, height): a rectangle for each row of the corners
  Gdi *g = make(c, T_REGION); if (!g) { RET(0); return; }
  s32 l = (s32)ARG(0), t = (s32)ARG(1), r = (s32)ARG(2) - 1, b = (s32)ARG(3) - 1, w = abs((s32)ARG(4)), h = abs((s32)ARG(5));   // (Windows leaves the last row and column out)
  if (w > r - l) w = r - l; if (h > b - t) h = b - t;
  s32 q = h / 2;
  for (s32 y = 0; y < q; y++) { double v = (q - y - 0.5) / q; s32 in = (s32)(w / 2.0 * (1 - __builtin_sqrt(1 - v * v)) + 0.5); box_add(g, (Box){l + in, t + y, r - in, t + y + 1}); }
  box_add(g, (Box){l, t + q, r, b - q});
  for (s32 y = q; y-- > 0;) { double v = (q - y - 0.5) / q; s32 in = (s32)(w / 2.0 * (1 - __builtin_sqrt(1 - v * v)) + 0.5); box_add(g, (Box){l + in, b - y - 1, r - in, b - y}); }
  RET(g->handle);
}
static int by_number(const void *a, const void *b) { s32 x = *(const s32 *)a, y = *(const s32 *)b; return x < y ? -1 : x > y; }
static u32 edges(const Gdi *a, const Gdi *b, int down, s32 **out) {
  s32 *e = malloc((a->n + b->n) * 2 * sizeof *e + 4); u32 n = 0, k = 0;
  for (int g = 0; g < 2; g++) { const Gdi *o = g ? b : a; for (u32 i = 0; i < o->n; i++) { e[n++] = down ? o->boxes[i].t : o->boxes[i].l; e[n++] = down ? o->boxes[i].b : o->boxes[i].r; } }
  qsort(e, n, sizeof *e, by_number); for (u32 i = 0; i < n; i++) if (!k || e[k - 1] != e[i]) e[k++] = e[i];
  *out = e; return k;
}
IMP(gdi32, CombineRgn) { // (result, a, b, RGN_AND 1 / OR 2 / XOR 3 / DIFF 4 / COPY 5): the result's kind, or ERROR (0)
  Gdi *to = get(ARG(0), T_REGION), *a = get(ARG(1), T_REGION), *b = get(ARG(2), T_REGION), none = {0}; u32 mode = (u32)ARG(3); Gdi out = {0};
  if (!to || !a || mode < 1 || mode > 5 || (mode != 5 && !b)) { SET_LAST_ERROR(6); RET(0); return; }
  if (mode == 5) b = &none;
  s32 *xs, *ys; u32 nx = edges(a, b, 0, &xs), ny = edges(a, b, 1, &ys);
  for (u32 j = 0; j + 1 < ny; j++) for (u32 i = 0; i + 1 < nx; i++) {
    int p = in_region(a, xs[i], ys[j]), q = in_region(b, xs[i], ys[j]);
    if (mode == 1 ? p && q : mode == 2 ? p || q : mode == 3 ? p != q : mode == 4 ? p && !q : p) box_add(&out, (Box){xs[i], ys[j], xs[i + 1], ys[j + 1]});
  }
  free(xs); free(ys);
  if (out.n > 1) { // rows that say the same are one; a rectangle is then one box
    int one = 1; for (u32 i = 1; i < out.n; i++) if (out.boxes[i].l != out.boxes[0].l || out.boxes[i].r != out.boxes[0].r || out.boxes[i].t != out.boxes[i - 1].b) one = 0;
    if (one) { out.boxes[0].b = out.boxes[out.n - 1].b; out.n = 1; }
  }
  free(to->boxes); to->boxes = out.boxes; to->n = out.n; RET(region_kind(to));
}
IMP(gdi32, PtInRegion) { Gdi *g = get(ARG(0), T_REGION); RET(g && in_region(g, (s32)ARG(1), (s32)ARG(2))); }
int rt_region_taken(u64 h) { Gdi *g = get(h, T_REGION); if (g) drop(g); return g != 0; }   // SetWindowRgn: the region is the system's from then on (user32.c)
