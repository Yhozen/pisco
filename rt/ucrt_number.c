// SPDX-License-Identifier: GPL-2.0-or-later
// The C runtime's numbers from UTF-16 text (_wtoi, wcstol, wcstod and their kin), the narrow functions that take a locale
// (_strtol_l), div and logbf. The locale is the "C" one, as everywhere here: a locale given is not looked at.
// Windows' long is 32 bits in both widths. fixtures/unreal64 calls each (tests/run.sh unreal64).
#include <errno.h>
#include <math.h>
#include "rt.h"

#define ERRNO(e) (M32(THREAD(c)->teb + TEB_ERRNO) = (u32)(e))
static int is_blank(u32 ch) { return ch == ' ' || (ch >= '\t' && ch <= '\r') || ch == 0x85 || ch == 0xA0 || ch == 0x1680 || (ch >= 0x2000 && ch <= 0x200A) || ch == 0x2028 || ch == 0x2029 || ch == 0x202F || ch == 0x205F || ch == 0x3000; }
// The characters a number can have, from the first that is not white space, as narrow text: `*skip` is how many came
// before it. A text of any length is read whole (malloc'd when it is long); 0 when there is no memory
typedef struct { char small[128], *s; size_t skip; } Narrow;
static int number_text(Narrow *t, u64 text) {
  const wchar16 *w = GWSTR(text); size_t n = 0; t->skip = 0;
  while (is_blank(w[t->skip])) t->skip++;
  w += t->skip;
  while ((w[n] >= '0' && w[n] <= '9') || ((w[n] | 32) >= 'a' && (w[n] | 32) <= 'z') || w[n] == '+' || w[n] == '-' || w[n] == '.' || w[n] == '(' || w[n] == ')' || w[n] == '_') n++;
  t->s = n < sizeof t->small ? t->small : malloc(n + 1); if (!t->s) return 0;
  for (size_t i = 0; i < n; i++) t->s[i] = (char)w[i];
  t->s[n] = 0; return 1;
}
// Where the number ended, in the text the app gave: its start when there was none
static void number_end(Narrow *t, u64 text, u64 endp, const char *e) {
  if (endp) MP(endp) = e == t->s ? text : text + 2 * (t->skip + (u64)(e - t->s));
  if (t->s != t->small) free(t->s);
}
// No text is EINVAL (the UCRT calls the invalid parameter handler, which here lets it return); so is a base that is none
static int bad_text(Cpu *c, u64 text, u64 endp, s32 base) {
  if (text && (base == 0 || (base >= 2 && base <= 36))) return 0;
  if (endp) MP(endp) = text;
  ERRNO(22); return 1;
}
// A whole number of `bits` bits: one that does not fit is the nearest there is, with ERANGE. An unsigned one takes a
// minus sign and is negated, as C says
static u64 whole(Cpu *c, u64 text, u64 endp, s32 base, int bits, int is_signed) {
  Narrow t; char *e; u64 v; int range;
  if (bad_text(c, text, endp, base) || !number_text(&t, text)) return 0;
  errno = 0;
  if (is_signed) {
    s64 s = strtoll(t.s, &e, base); range = errno == ERANGE;
    if (bits == 32 && s != (s32)s) { s = s < 0 ? -0x7FFFFFFFll - 1 : 0x7FFFFFFFll; range = 1; }
    v = (u64)s;
  } else {
    v = strtoull(t.s, &e, base); range = errno == ERANGE;
    if (bits == 32 && !range) { u64 size = t.s[0] == '-' ? 0 - v : v; if (size > 0xFFFFFFFFull) { v = 0xFFFFFFFFull; range = 1; } }
    if (bits == 32) v = (u32)v;
  }
  if (range) ERRNO(34);
  number_end(&t, text, endp, e); return v;
}
static double real(Cpu *c, u64 text, u64 endp, int single) {
  Narrow t; char *e; double v;
  if (bad_text(c, text, endp, 10) || !number_text(&t, text)) return 0;
  errno = 0; v = single ? (double)strtof(t.s, &e) : strtod(t.s, &e);
  if (errno == ERANGE) ERRNO(34);
  number_end(&t, text, endp, e); return v;
}
IMP(ucrtbase, wcstol) { RET((s64)(s32)whole(c, ARG(0), ARG(1), (s32)ARG(2), 32, 1)); }
IMP(ucrtbase, _wcstol_l) { RET((s64)(s32)whole(c, ARG(0), ARG(1), (s32)ARG(2), 32, 1)); }
IMP(ucrtbase, _wcstoul_l) { RET((u32)whole(c, ARG(0), ARG(1), (s32)ARG(2), 32, 0)); }
IMP(ucrtbase, _wcstoi64) { u64 v = whole(c, ARG(0), ARG(1), (s32)ARG(2), 64, 1); RET64(v); }
IMP(ucrtbase, _wcstoui64) { u64 v = whole(c, ARG(0), ARG(1), (s32)ARG(2), 64, 0); RET64(v); }
IMP(ucrtbase, wcstoll) { u64 v = whole(c, ARG(0), ARG(1), (s32)ARG(2), 64, 1); RET64(v); }
IMP(ucrtbase, wcstoull) { u64 v = whole(c, ARG(0), ARG(1), (s32)ARG(2), 64, 0); RET64(v); }
IMP(ucrtbase, _wtoi) { RET((s64)(s32)whole(c, ARG(0), 0, 10, 32, 1)); }
IMP(ucrtbase, _wtol) { RET((s64)(s32)whole(c, ARG(0), 0, 10, 32, 1)); }
IMP(ucrtbase, _wtoi64) { u64 v = whole(c, ARG(0), 0, 10, 64, 1); RET64(v); }
IMP(ucrtbase, _wtoll) { u64 v = whole(c, ARG(0), 0, 10, 64, 1); RET64(v); }
IMP(ucrtbase, _wtof) { double v = real(c, ARG(0), 0, 0); DRET(v); }
IMP(ucrtbase, wcstod) { double v = real(c, ARG(0), ARG(1), 0); DRET(v); }
IMP(ucrtbase, _wcstod_l) { double v = real(c, ARG(0), ARG(1), 0); DRET(v); }
IMP(ucrtbase, wcstof) { double v = real(c, ARG(0), ARG(1), 1); FRET(v); }

// ---- narrow text, with a locale after the other arguments ----
void imp_msvcrt_strtol(Cpu *), imp_msvcrt_strtoul(Cpu *), imp_msvcrt__strtoi64(Cpu *), imp_msvcrt__strtoui64(Cpu *), imp_msvcrt_strtod(Cpu *), imp_ucrtbase_strtof(Cpu *);
IMP(ucrtbase, _strtol_l) { imp_msvcrt_strtol(c); }
IMP(ucrtbase, _strtoul_l) { imp_msvcrt_strtoul(c); }
IMP(ucrtbase, _strtoi64_l) { imp_msvcrt__strtoi64(c); }
IMP(ucrtbase, _strtoui64_l) { imp_msvcrt__strtoui64(c); }
IMP(ucrtbase, _strtod_l) { imp_msvcrt_strtod(c); }
IMP(ucrtbase, _strtof_l) { imp_ucrtbase_strtof(c); }

// ---- arithmetic ----
// div_t is two ints, returned as one 64-bit value: the quotient low. A division by zero faults on Windows: it stops the run
IMP(ucrtbase, div) {
  s32 a = (s32)ARG(0), b = (s32)ARG(1);
  if (!b) rt_fatal("div by zero (called from 0x%llx)", (unsigned long long)MP(R[RSP]));
  s64 q = (s64)a / b, r = (s64)a % b; RET64((u64)(u32)q | (u64)(u32)r << 32);
}
IMP(ucrtbase, logbf) { FRET(logbf(FA(0))); }
IMP(ucrtbase, logb) { DRET(logb(DA(0))); }

// ---- characters in UTF-16 text: vcruntime140.dll's and msvcrt.dll's, for an app without Microsoft's own beside it ----
IMP(ucrtbase, wcschr) { u16 ch = (u16)ARG(1); u64 p = ARG(0); for (;; p += 2) { if (M16(p) == ch) { RET(p); return; } if (!M16(p)) { RET(0); return; } } }
IMP(ucrtbase, wcsrchr) { u16 ch = (u16)ARG(1); u64 p = ARG(0), at = 0; for (;; p += 2) { if (M16(p) == ch) at = p; if (!M16(p)) break; } RET(at); }
IMP(ucrtbase, wcsstr) {
  u64 p = ARG(0); const wchar16 *n = GWSTR(ARG(1));
  for (;; p += 2) { const wchar16 *a = GWSTR(p); size_t i = 0; while (n[i] && a[i] == n[i]) i++; if (!n[i]) { RET(p); return; } if (!a[i]) { RET(0); return; } }
}
