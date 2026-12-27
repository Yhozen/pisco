// SPDX-License-Identifier: GPL-2.0-or-later
// user32's small functions both Windows desktop runtimes answer the same way: made cursors, a rectangle, the caret,
// input a program makes, wsprintfW.
#include "../rt.h"

// ---- cursors a program makes. No picture is kept: the page draws one arrow for any cursor. What is kept is whether the
// cursor is blank (every AND bit 1, every XOR bit 0), as programs make one to hide the pointer. ----
#define CURSORS 0x00080002u   // CreateCursor's handles: CURSORS + 4 n, n from 1. No icon has one: theirs (rt/windows-x86/user32.c) are multiples of 4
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

// ---- wsprintfW and wsprintfA: user32's own formatter, not the C runtime's. %d %i %u %x %X %p %c %C %s %S, the flags - 0 #, a
// width, a precision, and h l w I I32 I64. No floating point, no '+', ' ', '*' or ll: what it does not know is written as its
// letters. At most 1024 characters (bytes, from wsprintfA), and a zero after them. ----
typedef struct { u64 to; u32 len; int wide; } Out;
static void put(Out *o, u32 ch) { if (o->len < 1024) { if (o->wide) M16(o->to + 2 * o->len++) = (u16)ch; else M8(o->to + o->len++) = (u8)ch; } }
static void pad(Out *o, s64 n, u32 ch) { for (; n > 0 && o->len < 1024; n--) put(o, ch); }
static u64 arg_at(Cpu *c, int *i, int bits) { // the next argument of the call: 64 bits take two places of a 32-bit call
  int k = *i; u64 v = ARG(k); *i = k + 1;
#if GUEST_BITS == 32
  if (bits == 64) { int m = k + 1; v = (u32)v | (u64)(u32)ARG(m) << 32; *i = k + 2; }
#endif
  return bits == 32 ? (u32)v : v;
}
// A string of bytes as at most `most` UTF-16 units: a single-byte code page (1252, read as Latin-1) in a 32-bit app, UTF-8 in
// a 64-bit one, as GetACP says and MultiByteToWideChar reads them (rt/kernel32.c)
static s64 widen(u16 *to, const u8 *s, s64 most) {
  s64 n = 0, at = 0;
  while (n < most && s[at]) {
    u32 ch = GUEST_BITS == 32 ? s[at++] : rt_text_next(s, INT64_MAX, &at);   // (a zero ends a sequence too)
    if (ch >= 0x10000) { if (n + 2 > most) break; to[n++] = (u16)(0xD800 | (ch - 0x10000) >> 10); ch = 0xDC00 | (ch & 0x3FF); }
    to[n++] = (u16)ch;
  }
  return n;
}
// The other way, for wsprintfA: wide text of n units as the bytes WideCharToMultiByte gives (rt/kernel32.c). -1 when `most` are too few
static s64 narrow(u8 *to, u64 s, s64 n, s64 most) {
  s64 len = 0;
  for (s64 i = 0; i < n; i++) {
    u32 ch = M16(s + 2 * i); u8 b[4]; int k = 0;
    if (GUEST_BITS == 32) b[k++] = ch < 0x100 ? (u8)ch : '?';
    else {
      if ((ch & 0xFC00) == 0xD800 && i + 1 < n && (M16(s + 2 * i + 2) & 0xFC00) == 0xDC00) ch = 0x10000 + ((ch & 0x3FF) << 10 | (M16(s + 2 * ++i) & 0x3FF));
      if (ch < 0x80) b[k++] = (u8)ch;
      else { int more = ch < 0x800 ? 1 : ch < 0x10000 ? 2 : 3; b[k++] = (u8)(0xFF80 >> more | ch >> 6 * more); while (more--) b[k++] = 0x80 | (ch >> 6 * more & 0x3F); }
    }
    if (len + k > most) return -1;
    memcpy(to + len, b, k); len += k;
  }
  return len;
}
static void format(Cpu *c, int wide) { // (buffer, format, ...): the characters written, without the zero
  Out o = {ARG(0), 0, wide}; u64 f = ARG(1); int next = 2, step = wide ? 2 : 1;
#define CH(at) (wide ? M16(at) : M8(at))
  for (u32 ch; (ch = CH(f)); ) {
    f += step; if (ch != '%') { put(&o, ch); continue; }
    if (CH(f) == '%') { put(&o, '%'); f += step; continue; }
    int left = 0, zero = 0, prefix = 0, bits = 32, size = 0; s64 width = 0, precision = -1;
    if (CH(f) == '-') { left = 1; f += step; }
    if (CH(f) == '#') { prefix = 1; f += step; }
    if (CH(f) == '0') { zero = 1; f += step; }
    for (; CH(f) >= '0' && CH(f) <= '9'; f += step) if (width < 4096) width = width * 10 + CH(f) - '0';
    if (CH(f) == '.') { precision = 0; for (f += step; CH(f) >= '0' && CH(f) <= '9'; f += step) if (precision < 4096) precision = precision * 10 + CH(f) - '0'; }
    if (CH(f) == 'l') { size = 'l'; f += step; }
    else if (CH(f) == 'h' || CH(f) == 'w') { size = CH(f) == 'h' ? 'h' : 'l'; f += step; }
    else if (CH(f) == 'I') {
      f += step; if (CH(f) == '6' && CH(f + step) == '4') { bits = 64; f += 2 * step; } else if (CH(f) == '3' && CH(f + step) == '2') f += 2 * step; else bits = GUEST_BITS;
    }
    u32 k = CH(f); if (!k) break; f += step;
    int other = k == 'C' || k == 'S', units = size == 'h' ? 0 : size == 'l' ? 1 : wide != other;   // %c and %s: of the function's kind, %C and %S: of the other; h and l say which
    if (k == 'c' || k == 'C') {
      u16 one = units ? (u16)arg_at(c, &next, 32) : (u8)arg_at(c, &next, 32); u8 b[4] = {(u8)one}; s64 n = !wide && units ? narrow(b, (uptr)&one, 1, 4) : 1;
      if (!left) pad(&o, width - n, ' ');
      for (s64 i = 0; i < n; i++) put(&o, wide ? one : b[i]);
      if (left) pad(&o, width - n, ' ');
    } else if (k == 's' || k == 'S') {
      u64 s = arg_at(c, &next, GUEST_BITS); s64 n = 0;   // (a null one is empty)
      union { u16 w[1025]; u8 b[1024]; } text; s64 most = !s ? 0 : precision < 0 || precision > 1025 ? 1025 : precision, room = 1023 - (s64)o.len;
      if (wide && !units) n = s ? widen(text.w, (const u8 *)GP(s), most) : 0; else while (n < most && (units ? M16(s + 2 * n) : M8(s + n))) n++;
      if (!wide && units) n = narrow(text.b, s, n, room);
      if (wide != units && (n < 0 || n > room)) break;   // (converted text that does not fit, with a zero, is left out, and ends all of it)
      if (!left) pad(&o, width - n, ' ');
      for (s64 i = 0; i < n; i++) put(&o, wide == units ? CH(s + step * i) : wide ? text.w[i] : text.b[i]);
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
#undef CH
  if (wide) M16(o.to + 2 * o.len) = 0; else M8(o.to + o.len) = 0;
  RET(o.len);
}
IMP(user32, wsprintfW) { format(c, 1); }
IMP(user32, wsprintfA) { format(c, 0); }
