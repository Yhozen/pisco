// SPDX-License-Identifier: GPL-2.0-or-later
// wsprintfW and wsprintfA: user32's own formatter, not the C runtime's. %d %i %u %x %X %p %c %C %s %S, the flags - and # in any order and number, then 0, a
// width, a precision, and h l w I I32 I64. No floating point, no '+', ' ', '*' or ll: what it does not know is written as its
// letters. At most 1024 characters (bytes, from wsprintfA), and a zero after them
#include <string.h>
#include "rt.h"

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
// The other way, for wsprintfA: wide text of n units as UTF-8, as much of it as `most` bytes hold in whole letters. In a 32-bit
// app too, where WideCharToMultiByte (rt/kernel32.c) gives a byte a letter, and each half of a pair by itself, as rt_narrow
// does: CreateFileA finds a file by such a name alone
static s64 narrow(u8 *to, u64 s, s64 n, s64 most) {
  s64 len = 0;
  for (s64 i = 0; i < n; i++) {
    u32 ch = M16(s + 2 * i); int more = ch < 0x80 ? 0 : ch < 0x800 ? 1 : 2;
    if (len + more >= most) break;
    to[len++] = (u8)(more ? 0xFF80 >> more | ch >> 6 * more : ch);
    while (more--) to[len++] = 0x80 | (ch >> 6 * more & 0x3F);
  }
  return len;
}
// One wide letter as a byte (%C of wsprintfA): Windows writes one byte whatever the letter, and a program's buffer is sized for that.
// 1252's own 27 letters above Latin-1 have theirs, one it lacks is '?' (Windows puts a similar letter where there is one). U+0080
// to U+009F stay their byte: MultiByteToWideChar (rt/kernel32.c) reads the bytes so
static u8 one_byte(u16 ch) {
  static const u16 page[32] = {0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};
  if (ch < 0x100) return (u8)ch;
  for (int i = 0; i < 32; i++) if (page[i] == ch) return (u8)(0x80 + i);
  return '?';
}
static void format(Cpu *c, int wide) { // (buffer, format, ...): the characters written, without the zero
  Out o = {ARG(0), 0, wide}; u64 f = ARG(1); int next = 2, step = wide ? 2 : 1;
#define CH(at) (wide ? M16(at) : M8(at))
  for (u32 ch; (ch = CH(f)); ) {
    f += step; if (ch != '%') { put(&o, ch); continue; }
    if (CH(f) == '%') { put(&o, '%'); f += step; continue; }
    int left = 0, zero = 0, prefix = 0, bits = 32, size = 0; s64 width = 0, precision = -1;
    for (; CH(f) == '-' || CH(f) == '#'; f += step) if (CH(f) == '-') left = 1; else prefix = 1;
    if (CH(f) == '0') { zero = 1; f += step; }
    for (; CH(f) >= '0' && CH(f) <= '9'; f += step) if (width < 4096) width = width * 10 + CH(f) - '0';
    if (CH(f) == '.') { precision = 0; for (f += step; CH(f) >= '0' && CH(f) <= '9'; f += step) if (precision < 4096) precision = precision * 10 + CH(f) - '0'; }
    if (CH(f) == 'l') { size = 'l'; f += step; }
    else if (CH(f) == 'h' || CH(f) == 'w') { size = CH(f) == 'h' ? 'h' : 'l'; f += step; }
    else if (CH(f) == 'I') {
      f += step; if (CH(f) == '6' && CH(f + step) == '4') { bits = 64; f += 2 * step; } else if (CH(f) == '3' && CH(f + step) == '2') f += 2 * step; else bits = GUEST_BITS;
    }
    u32 k = CH(f), fill = zero ? '0' : ' '; if (!k) break; f += step;   // (fill: of letters and text, on either side; of a number see below)
    int other = k == 'C' || k == 'S', units = size == 'h' ? 0 : size == 'l' ? 1 : wide != other;   // %c and %s: of the function's kind, %C and %S: of the other; h and l say which
    if (k == 'c' || k == 'C') {
      u16 one = units ? (u16)arg_at(c, &next, 32) : (u8)arg_at(c, &next, 32); s64 n = precision != 0;   // (a precision of 0: no letter, only the width)
      if (wide != units && (width > n ? width : n) > 1023 - (s64)o.len) break;   // (as text that does not fit, below)
      if (!left) pad(&o, width - n, fill);
      if (n) put(&o, wide ? one : one_byte(one));
      if (left) pad(&o, width - n, fill);
    } else if (k == 's' || k == 'S') {
      u64 s = arg_at(c, &next, GUEST_BITS); s64 n = 0;   // (a null one is empty)
      union { u16 w[1025]; u8 b[1024]; } text; s64 most = !s ? 0 : precision < 0 || precision > 1025 ? 1025 : precision, room = 1023 - (s64)o.len;
      if (wide && !units) n = s ? widen(text.w, (const u8 *)GP(s), most) : 0; else while (n < most && (units ? M16(s + 2 * n) : M8(s + n))) n++;
      if (wide != units && (width > n ? width : n) > room) break;   // (converted text that does not fit in its width, with a zero, is left out, and ends all of it: Windows counts a letter as one)
      if (!wide && units) n = narrow(text.b, s, n, precision >= 0 && precision < room ? precision : room);   // (a precision guards the program's buffer: it counts bytes too)
      if (!left) pad(&o, width - n, fill);
      for (s64 i = 0; i < n; i++) put(&o, wide == units ? CH(s + step * i) : wide ? text.w[i] : text.b[i]);
      if (left) pad(&o, width - n, fill);
    } else if (k == 'd' || k == 'i' || k == 'u' || k == 'x' || k == 'X' || k == 'p') {
      if (k == 'p') { bits = GUEST_BITS; if (precision < 0) precision = GUEST_BITS / 4; }
      u64 v = arg_at(c, &next, bits); if (size == 'h' && (k == 'd' || k == 'i')) v = (u32)(s32)(s16)v;   // (h cuts only these)
      int minus = 0, hex = k != 'd' && k != 'i' && k != 'u'; prefix = prefix && hex;
      if ((k == 'd' || k == 'i') && (bits == 64 ? (s64)v < 0 : (s32)v < 0)) { minus = 1; v = bits == 64 ? 0 - v : (u32)(0 - (u32)v); }
      char d[24]; int n = 0; do { u32 q = (u32)(v % (hex ? 16 : 10)); d[n++] = (k == 'x' ? "0123456789abcdef" : "0123456789ABCDEF")[q]; v /= hex ? 16 : 10; } while (v);
      if (zero && !left && precision < 0) precision = width - minus;   // (the width counts the sign, the precision does not, and neither "0x")
      if (precision < n) precision = n;
      if (!left) pad(&o, width - minus - precision, ' ');
      if (minus) put(&o, '-'); if (prefix) { put(&o, '0'); put(&o, k == 'p' ? 'X' : k); }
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
