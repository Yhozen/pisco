// SPDX-License-Identifier: GPL-2.0-or-later
// user32's small functions both Windows desktop runtimes answer the same way: made cursors, a rectangle, the caret,
// input a program makes, wsprintfW.
#include "../rt.h"

// ---- cursors a program makes. No picture is kept: the page draws one arrow for any cursor. What is kept is whether the
// cursor is blank (every AND bit 1, every XOR bit 0), as programs make one to hide the pointer. ----
#define CURSORS 0x00080002u   // CreateCursor's handles, and a blank one's of CreateIconIndirect's: CURSORS + 4 n, n from 1. No icon has one: theirs (rt/windows-x86/user32.c) are multiples of 4
enum { MADE = 1, BLANK = 2, CURSOR_MOST = 0x3FFF };
static u8 cursors[CURSOR_MOST + 1]; static pthread_mutex_t cursor_lock = PTHREAD_MUTEX_INITIALIZER;
static u32 made_cursor(u32 h) { u32 n = (h - CURSORS) / 4; return h > CURSORS && (h & 3) == 2 && n <= CURSOR_MOST ? n : 0; }   // its place, 0 for another's handle
// A cursor of CreateCursor's that was destroyed: a handle of nothing
int win32_cursor_gone(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return 0;
  pthread_mutex_lock(&cursor_lock); int gone = !cursors[n]; pthread_mutex_unlock(&cursor_lock);
  return gone;
}
int win32_cursor_shows(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return cursor != 0;
  pthread_mutex_lock(&cursor_lock); int blank = cursors[n] == (MADE | BLANK); pthread_mutex_unlock(&cursor_lock);
  return !blank;
}
static u32 new_cursor(u8 as) { // its handle, 0 when there is no place. The places are taken in turn, so that a destroyed handle is not at once another's
  static u32 last; u32 n = 0;
  pthread_mutex_lock(&cursor_lock);
  for (u32 i = 0; i < CURSOR_MOST && !n; i++) { last = last % CURSOR_MOST + 1; if (!cursors[last]) n = last; }
  if (n) cursors[n] = as;
  pthread_mutex_unlock(&cursor_lock);
  return n ? CURSORS + 4 * n : 0;
}
u32 win32_cursor_blank(void) { return new_cursor(MADE | BLANK); }   // CreateIconIndirect's of a blank picture (rt/windows-x86/user32.c)
// CopyImage's work for a cursor or an icon: a made one has a copy with a life of its own; any other is itself, as it has none
u32 win32_cursor_copy(u32 cursor) {
  u32 n = made_cursor(cursor); if (!n) return cursor;
  pthread_mutex_lock(&cursor_lock); u8 as = cursors[n]; pthread_mutex_unlock(&cursor_lock);
  return as ? new_cursor(as) : 0;
}
// (instance, hot spot x, y, width, height, AND mask, XOR mask): a bit a pixel, the first the highest; a line takes whole 16 bits
IMP(user32, CreateCursor) {
  s32 w = (s32)ARG(3), h = (s32)ARG(4); u64 and = ARG(5), xor = ARG(6), line = ((u64)(u32)w + 15) / 16 * 2;
  if (w <= 0 || h <= 0 || !and || !xor) { if (w >= 0) SET_LAST_ERROR(87); RET(0); return; }   // (Windows says nothing of a width below 0; at a null mask the program ends there)
  int blank = 1;
  for (s32 y = 0; blank && y < h; y++) for (s32 x = 0; blank && x < w; x++) {
    u64 at = (u64)y * line + (u64)(x >> 3); int bit = 7 - (x & 7);
    if (!(M8(and + at) >> bit & 1) || (M8(xor + at) >> bit & 1)) blank = 0;
  }
  u32 made = new_cursor(blank ? MADE | BLANK : MADE);
  if (!made) { SET_LAST_ERROR(1158); RET(0); return; }   // ERROR_NO_MORE_USER_HANDLES
  if (rt_trace) rt_log("CreateCursor %dx%d: 0x%x%s", w, h, made, blank ? ", blank" : "");
  RET(made);
}
// A made one once; LoadCursor's are shared and stay. The pointer on the page stays as it is until the next SetCursor
IMP(user32, DestroyCursor) {
  u32 h = (u32)ARG(0), n = made_cursor(h); if (!n) { if (!h) SET_LAST_ERROR(1402); RET(h != 0); return; }   // ERROR_INVALID_CURSOR_HANDLE
  pthread_mutex_lock(&cursor_lock); int was = cursors[n] != 0; cursors[n] = 0; pthread_mutex_unlock(&cursor_lock);
  if (!was) SET_LAST_ERROR(1402);
  RET(was);
}
IMP(user32, DestroyIcon) { imp_user32_DestroyCursor(c); }   // (Windows takes either for both)

IMP(user32, OffsetRect) { // (RECT *, x, y)
  u64 r = ARG(0); if (!r) { RET(0); return; }
  M32(r) += (u32)ARG(1); M32(r + 4) += (u32)ARG(2); M32(r + 8) += (u32)ARG(1); M32(r + 12) += (u32)ARG(2); RET(1);
}
// (x, y): there is no caret here (no CreateCaret), and only the program that has one may move it
IMP(user32, SetCaretPos) {
  static int told; if (!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("user32: SetCaretPos: there is no caret here");
  SET_LAST_ERROR(5); RET(0);
}
// (count, INPUTs, size): how many were inserted. None is: input is not made by the program here. Windows says
// ERROR_ACCESS_DENIED where another thread or a higher program holds input back
IMP(user32, SendInput) {
  static int told; u32 e = (u32)ARG(2) != (GUEST_BITS == 32 ? 28 : 40) || !(u32)ARG(0) ? 87 : !ARG(1) ? (GUEST_BITS == 32 ? 87 : 998) : 5;
  if (e == 5 && !__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED)) rt_log("user32: SendInput: input is not made by the program here");
  SET_LAST_ERROR(e); RET(0);
}

// ---- wsprintfW: user32's own formatter, not the C runtime's. %d %i %u %x %X %p %c %C %s %S, the flags - 0 #, a width, a
// precision, and h l w I I32 I64. No floating point, no '+', ' ', '*' or ll: what it does not know is written as its
// letters. At most 1024 characters, and a zero after them. ----
typedef struct { u64 to; u32 len; } Wide;
static void put(Wide *o, u32 ch) { if (o->len < 1024) M16(o->to + 2 * o->len++) = (u16)ch; }
static void pad(Wide *o, s64 n, u32 ch) { for (; n > 0 && o->len < 1024; n--) put(o, ch); }
static u64 arg_at(Cpu *c, int *i, int bits) { // the next argument of the call: 64 bits take two places of a 32-bit call
  int k = *i; u64 v = ARG(k); *i = k + 1;
#if GUEST_BITS == 32
  if (bits == 64) { int m = k + 1; v = (u32)v | (u64)(u32)ARG(m) << 32; *i = k + 2; }
#endif
  return bits == 32 ? (u32)v : v;
}
// A string of bytes as at most `most` UTF-16 units: a single-byte code page (1252, read as Latin-1) in a 32-bit app, UTF-8 in
// a 64-bit one, as GetACP says. It reads what is no UTF-8 as MultiByteToWideChar does (rt/kernel32.c): a program sizes its buffer with that. But for a text that ends within a
// sequence: that one takes the zero into it, this one stops there
static s64 widen(u16 *to, u64 s, s64 most) {
  s64 n = 0;
  for (u32 b; n < most && (b = M8(s)); ) {
    s++; if (GUEST_BITS == 32 || b < 0xC0) { to[n++] = (u16)b; continue; }
    int more = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1; b &= 0x3F >> more;
    while (more-- && M8(s)) b = b << 6 | (M8(s++) & 0x3F);
    if (b >= 0x10000) { if (n + 2 > most) break; to[n++] = (u16)(0xD800 | (b - 0x10000) >> 10); b = 0xDC00 | (b & 0x3FF); }
    to[n++] = (u16)b;
  }
  return n;
}
IMP(user32, wsprintfW) { // (buffer, format, ...): the characters written, without the zero
  Wide o = {ARG(0), 0}; u64 f = ARG(1); int next = 2;
  for (u32 ch; (ch = M16(f)); ) {
    f += 2; if (ch != '%') { put(&o, ch); continue; }
    if (M16(f) == '%') { put(&o, '%'); f += 2; continue; }
    int left = 0, zero = 0, prefix = 0, bits = 32, size = 0; s64 width = 0, precision = -1;
    if (M16(f) == '-') { left = 1; f += 2; }
    if (M16(f) == '#') { prefix = 1; f += 2; }
    if (M16(f) == '0') { zero = 1; f += 2; }
    for (; M16(f) >= '0' && M16(f) <= '9'; f += 2) if (width < 4096) width = width * 10 + M16(f) - '0';
    if (M16(f) == '.') { precision = 0; for (f += 2; M16(f) >= '0' && M16(f) <= '9'; f += 2) if (precision < 4096) precision = precision * 10 + M16(f) - '0'; }
    if (M16(f) == 'l') { size = 'l'; f += 2; }
    else if (M16(f) == 'h' || M16(f) == 'w') { size = M16(f) == 'h' ? 'h' : 'l'; f += 2; }
    else if (M16(f) == 'I') {
      f += 2; if (M16(f) == '6' && M16(f + 2) == '4') { bits = 64; f += 4; } else if (M16(f) == '3' && M16(f + 2) == '2') f += 4; else bits = GUEST_BITS;
    }
    u32 k = M16(f); if (!k) break; f += 2;
    if (k == 'c' || k == 'C') { // (%c: wide, %C: a byte; h and l say which)
      u32 v = (u32)arg_at(c, &next, 32); v = size == 'h' || (k == 'C' && size != 'l') ? (u8)v : (u16)v;
      if (!left) pad(&o, width - 1, ' '); put(&o, v); if (left) pad(&o, width - 1, ' ');
    } else if (k == 's' || k == 'S') {
      u64 s = arg_at(c, &next, GUEST_BITS); int bytes = s && (size == 'h' || (k == 'S' && size != 'l')); s64 n = 0;   // (a null one is empty)
      u16 text[1024]; s64 most = !s ? 0 : precision < 0 || precision > 1024 ? 1024 : precision;   // (more is never written)
      if (bytes) n = widen(text, s, most); else while (n < most && M16(s + 2 * n)) n++;
      if (!left) pad(&o, width - n, ' ');
      for (s64 i = 0; i < n; i++) put(&o, bytes ? text[i] : M16(s + 2 * i));
      if (left) pad(&o, width - n, ' ');
    } else if (k == 'd' || k == 'i' || k == 'u' || k == 'x' || k == 'X' || k == 'p') {
      if (k == 'p') { bits = GUEST_BITS; precision = GUEST_BITS / 4; prefix = zero = 0; }
      u64 v = arg_at(c, &next, bits); if (size == 'h' && (k == 'd' || k == 'i')) v = (u32)(s32)(s16)v;   // (h cuts only these)
      int minus = 0, hex = k != 'd' && k != 'i' && k != 'u'; prefix = prefix && hex;
      if ((k == 'd' || k == 'i') && (bits == 64 ? (s64)v < 0 : (s32)v < 0)) { minus = 1; v = bits == 64 ? 0 - v : (u32)(0 - (u32)v); }
      char d[24]; int n = 0; do { u32 q = (u32)(v % (hex ? 16 : 10)); d[n++] = (k == 'x' ? "0123456789abcdef" : "0123456789ABCDEF")[q]; v /= hex ? 16 : 10; } while (v);
      if (zero && !left && precision < 0) precision = width - minus;   // (the width counts the sign, the precision does not, and neither "0x")
      if (precision < n) precision = n;
      if (!left) pad(&o, width - minus - precision, ' ');
      if (minus) put(&o, '-'); if (prefix) { put(&o, '0'); put(&o, k); }
      pad(&o, precision - n, '0'); while (n) put(&o, (u8)d[--n]);
      if (left) pad(&o, width - minus - precision, ' ');
    } else put(&o, k);
  }
  M16(o.to + 2 * o.len) = 0; RET(o.len);
}
