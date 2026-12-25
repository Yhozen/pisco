// SPDX-License-Identifier: GPL-2.0-or-later
// ucrtbase's time names and strftime: _Getdays, _Getmonths, _Gettnames (msvcp140's time_get and time_put read them,
// then free them), their _W_ forms, _Strftime, _Wcsftime, and strftime / wcsftime with the "C" locale's data.
// fixtures/ucrt checks them against Wine's ucrtbase (tests/run.sh ucrt).
#include "rt.h"

// the "C" locale's 43 names, in __lc_time_data's order: abbreviated and full days, abbreviated and full months,
// AM and PM, then the short date's, the long date's and the time's pictures
static const char *const c_names[43] = {
  "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat",
  "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday",
  "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
  "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December",
  "AM", "PM", "MM/dd/yy", "dddd, MMMM dd, yyyy", "HH:mm:ss",
};
enum { ABDAY = 0, DAY = 7, ABMON = 14, MON = 26, AM = 38, PM = 39, SDATE = 40, LDATE = 41, TIME = 42, NAMES = 43 };
// the block, as the UCRT lays it out: the narrow names, the calendar type (int), a reference count (long), the wide
// names, the locale's name (wide)
#define LC_WIDE (NAMES * PTR_SIZE + 8)
#define LC_LOCALE (LC_WIDE + NAMES * PTR_SIZE)
#define LC_BYTES (LC_LOCALE + PTR_SIZE)

static void set_errno(Cpu *c, u32 e) { M32(THREAD(c)->teb + TEB_ERRNO) = e; }

// ---- the zone, as rt/zone.c has it: read once, so _tzset finds nothing new. __timezone, __daylight, __dstbias and
// __tzname give the address of the C runtime's own: seconds west of UTC, whether there is a summer time, what it adds, and
// the two names. Only UTC's name is known; without a summer time the second name is empty ----
static u64 zone_at; static pthread_once_t zone_once = PTHREAD_ONCE_INIT;   // two pointers, three 32-bit numbers, the texts
static void zone_make(void) {
  u64 p = (uptr)calloc(1, 64); s32 west = rt_zone_standard(), summer = rt_zone_summer();
  MP(p) = p + 32; MP(p + PTR_SIZE) = p + 48; if (!west && !summer) strcpy(GSTR(p + 32), "UTC");
  M32(p + 16) = (u32)(west * 60); M32(p + 20) = summer != 0; M32(p + 24) = (u32)(summer * 60); zone_at = p;
}
static u64 zone_data(void) { pthread_once(&zone_once, zone_make); return zone_at; }
IMP(ucrtbase, _tzset) { zone_data(); }
IMP(ucrtbase, __tzname) { RET(zone_data()); }
IMP(ucrtbase, __timezone) { RET(zone_data() + 16); }
IMP(ucrtbase, __daylight) { RET(zone_data() + 20); }
IMP(ucrtbase, __dstbias) { RET(zone_data() + 24); }

// ---- the names, malloc'd in the guest's heap (the app frees them) ----
// ":Sun:Sunday:Mon:Monday:..." from `first`, `n` pairs
static u64 pairs(int first, int n, int wide) {
  size_t len = 1;
  for (int i = 0; i < n; i++) len += 2 + strlen(c_names[first + i]) + strlen(c_names[first + (first ? 12 : 7) + i]);
  u64 p = (uptr)malloc(len * (wide ? 2 : 1)); size_t k = 0;
  for (int i = 0; i < n; i++)
    for (int j = 0; j < 2; j++) {
      const char *s = c_names[first + (j ? (first ? 12 : 7) : 0) + i];
      if (wide) { M16(p + 2 * k++) = ':'; for (; *s; s++) M16(p + 2 * k++) = (u8)*s; }
      else { M8(p + k++) = ':'; for (; *s; s++) M8(p + k++) = (u8)*s; }
    }
  if (wide) M16(p + 2 * k) = 0; else M8(p + k) = 0;
  return p;
}
IMP(ucrtbase, _Getdays) { RET(pairs(ABDAY, 7, 0)); }
IMP(ucrtbase, _Getmonths) { RET(pairs(ABMON, 12, 0)); }
IMP(ucrtbase, _W_Getdays) { RET(pairs(ABDAY, 7, 1)); }
IMP(ucrtbase, _W_Getmonths) { RET(pairs(ABMON, 12, 1)); }
// one block with its strings after it, so that one free() frees it all
IMP(ucrtbase, _Gettnames) {
  static const char locale[] = "en-US";
  size_t chars = sizeof locale;
  for (int i = 0; i < NAMES; i++) chars += strlen(c_names[i]) + 1;
  u64 b = (uptr)calloc(1, LC_BYTES + 3 * chars), narrow = b + LC_BYTES, wide = narrow + chars + (chars & 1);
  for (int i = 0; i < NAMES; i++) {
    const char *s = c_names[i]; size_t l = strlen(s) + 1;
    MP(b + i * PTR_SIZE) = narrow; memcpy(GSTR(narrow), s, l); narrow += l;
    MP(b + LC_WIDE + i * PTR_SIZE) = wide; for (size_t j = 0; j < l; j++) M16(wide + 2 * j) = (u8)s[j]; wide += 2 * l;
  }
  M32(b + NAMES * PTR_SIZE) = 1;   // the calendar: Gregorian
  MP(b + LC_LOCALE) = wide; for (size_t j = 0; j < sizeof locale; j++) M16(wide + 2 * j) = (u8)locale[j];
  RET(b);
}
IMP(ucrtbase, _W_Gettnames) { imp_ucrtbase__Gettnames(c); }   // the same block, as the UCRT's

// ---- strftime: the format and the names as 16-bit characters; a narrow format's bytes are characters of the "C"
// locale (each byte its own value), so narrow and wide formats go through the same code. As the UCRT does, the
// narrow functions use the data's wide names. Given data (`lc`, a guest pointer) or, without it, the "C" locale's.
enum { SEC, MIN, HOUR, MDAY, MONTH, YEAR, WDAY, YDAY, ISDST };
static int in(int v, int lo, int hi) { return v >= lo && v <= hi; }
typedef struct { const int *tm; u64 lc; u16 *o; size_t len, cap; int bad; } Fmt;
static void put(Fmt *x, u32 ch) {
  if (x->len == x->cap) { x->cap = x->cap ? 2 * x->cap : 256; x->o = realloc(x->o, x->cap * 2); }
  x->o[x->len++] = (u16)ch;
}
static void puts_a(Fmt *x, const char *s) { while (*s) put(x, (u8)*s++); }
static void name(Fmt *x, int i) {
  if (!in(i, 0, NAMES - 1)) { x->bad = 1; return; }
  if (!x->lc) { puts_a(x, c_names[i]); return; }
  u64 p = MP(x->lc + LC_WIDE + i * PTR_SIZE); if (!p) return;
  for (; M16(p); p += 2) put(x, M16(p));
}
// a number in `width` digits (0: as few as it takes)
static void num(Fmt *x, int v, int width) { char b[16]; snprintf(b, sizeof b, "%0*d", width, v); puts_a(x, b); }
// ISO 8601: the week (1 to 53) and its year
static int iso_weeks(int y) { int p = (y + y / 4 - y / 100 + y / 400) % 7, q = (y - 1 + (y - 1) / 4 - (y - 1) / 100 + (y - 1) / 400) % 7; return p == 4 || q == 3 ? 53 : 52; }
static int iso_week(const int *tm, int *year) {
  int y = tm[YEAR] + 1900, wd = tm[WDAY] ? tm[WDAY] : 7, w = (tm[YDAY] + 1 - wd + 10) / 7;
  if (w < 1) w = iso_weeks(--y); else if (w > iso_weeks(y)) { w = 1; y++; }
  *year = y; return w;
}
static void run(Fmt *x, const u16 *f, int depth);
static void run_a(Fmt *x, const char *f, int depth) { u16 w[64]; size_t i = 0; for (; f[i]; i++) w[i] = (u8)f[i]; w[i] = 0; run(x, w, depth); }
// a picture of the locale ("dddd, MMMM dd, yyyy", "HH:mm:ss"): letters repeated, text in quotes
static void picture(Fmt *x, int i) {
  u16 b[256]; size_t n = 0;
  if (!x->lc) { for (const char *s = c_names[i]; *s; s++) b[n++] = (u8)*s; }
  else { u64 p = MP(x->lc + LC_WIDE + i * PTR_SIZE); if (p) for (; M16(p) && n < 255; p += 2) b[n++] = M16(p); }
  b[n] = 0;
  const int *tm = x->tm;
  for (const u16 *p = b; *p;) {
    u16 ch = *p; int k = 1; while (p[k] == ch) k++;
    switch (ch) {
    case '\'': p++; while (*p && *p != '\'') put(x, *p++); if (*p) p++; continue;
    case 'd': if (k > 2) name(x, (k == 3 ? ABDAY : DAY) + tm[WDAY]); else num(x, tm[MDAY], k); break;
    case 'M': if (k > 2) name(x, (k == 3 ? ABMON : MON) + tm[MONTH]); else num(x, tm[MONTH] + 1, k); break;
    case 'y': if (k > 2) num(x, tm[YEAR] + 1900, 0); else num(x, (tm[YEAR] + 1900) % 100, k); break;
    case 'h': num(x, (tm[HOUR] + 11) % 12 + 1, k > 1 ? 2 : 0); break;
    case 'H': num(x, tm[HOUR], k > 1 ? 2 : 0); break;
    case 'm': num(x, tm[MIN], k > 1 ? 2 : 0); break;
    case 's': num(x, tm[SEC], k > 1 ? 2 : 0); break;
    case 't': if (k > 1) name(x, tm[HOUR] < 12 ? AM : PM);
              else { Fmt y = {0}; y.lc = x->lc; name(&y, tm[HOUR] < 12 ? AM : PM); if (y.len) put(x, y.o[0]); free(y.o); } break;
    default: for (int j = 0; j < k; j++) put(x, ch);
    }
    p += k;
  }
}
// one conversion; `alt`: the '#' flag (numbers without leading zeros, the long date)
static void conv(Fmt *x, u16 ch, int alt, int depth) {
  const int *tm = x->tm; int z = alt ? 0 : 2, y;
  switch (ch) {
  case 'a': if (!in(tm[WDAY], 0, 6)) goto bad; name(x, ABDAY + tm[WDAY]); break;
  case 'A': if (!in(tm[WDAY], 0, 6)) goto bad; name(x, DAY + tm[WDAY]); break;
  case 'b': case 'h': if (!in(tm[MONTH], 0, 11)) goto bad; name(x, ABMON + tm[MONTH]); break;
  case 'B': if (!in(tm[MONTH], 0, 11)) goto bad; name(x, MON + tm[MONTH]); break;
  case 'c':   // the "C" locale's own form, as C99 asks; a locale's: its short date and time (#: long date)
    if (!x->lc && !alt) run_a(x, "%a %b %e %T %Y", depth);
    else { picture(x, alt ? LDATE : SDATE); put(x, ' '); picture(x, TIME); }
    break;
  case 'x': picture(x, alt ? LDATE : SDATE); break;
  case 'X': picture(x, TIME); break;
  case 'r': if (!x->lc) run_a(x, "%I:%M:%S %p", depth); else picture(x, TIME); break;
  case 'C': num(x, (tm[YEAR] + 1900) / 100, z); break;
  case 'd': num(x, tm[MDAY], z); break;
  case 'e': if (!alt && in(tm[MDAY], 0, 9)) put(x, ' '); num(x, tm[MDAY], 0); break;
  case 'D': run_a(x, "%m/%d/%y", depth); break;
  case 'F': run_a(x, "%Y-%m-%d", depth); break;
  case 'g': iso_week(tm, &y); num(x, y % 100, z); break;
  case 'G': iso_week(tm, &y); num(x, y, 0); break;
  case 'H': num(x, tm[HOUR], z); break;
  case 'I': num(x, (tm[HOUR] + 11) % 12 + 1, z); break;
  case 'j': num(x, tm[YDAY] + 1, alt ? 0 : 3); break;
  case 'm': num(x, tm[MONTH] + 1, z); break;
  case 'M': num(x, tm[MIN], z); break;
  case 'n': put(x, '\n'); break;
  case 'p': name(x, tm[HOUR] < 12 ? AM : PM); break;
  case 'R': run_a(x, "%H:%M", depth); break;
  case 'S': num(x, tm[SEC], z); break;
  case 't': put(x, '\t'); break;
  case 'T': run_a(x, "%H:%M:%S", depth); break;
  case 'u': num(x, tm[WDAY] ? tm[WDAY] : 7, 0); break;
  case 'U': num(x, (tm[YDAY] + 7 - tm[WDAY]) / 7, z); break;
  case 'V': num(x, iso_week(tm, &y), z); break;
  case 'w': num(x, tm[WDAY], 0); break;
  case 'W': num(x, (tm[YDAY] + 7 - (tm[WDAY] + 6) % 7) / 7, z); break;
  case 'y': num(x, (tm[YEAR] + 1900) % 100, z); break;
  case 'Y': num(x, tm[YEAR] + 1900, 0); break;
  case 'z': { // the offset, by the tm's own word on summer time
    s32 west = rt_zone_standard(); if (tm[ISDST] > 0) west += rt_zone_summer(); char b[8];
    snprintf(b, sizeof b, "%c%02d%02d", west > 0 ? '-' : '+', abs(west) / 60, abs(west) % 60); puts_a(x, b); break;
  }
  case 'Z': if (!rt_zone_standard() && !rt_zone_summer()) puts_a(x, "UTC"); break;   // (another zone's name is not known here)
  case '%': put(x, '%'); break;
  default: bad: x->bad = 1;
  }
}
static void run(Fmt *x, const u16 *f, int depth) {
  if (depth > 4) { x->bad = 1; return; }
  for (; *f && !x->bad; f++) {
    if (*f != '%') { put(x, *f); continue; }
    int alt = 0; f++;
    if (*f == '#') { alt = 1; f++; }
    if (*f == 'E' || *f == 'O') f++;   // the alternative forms: the same in the "C" locale
    if (!*f) { x->bad = 1; return; }
    conv(x, *f, alt, depth + 1);
  }
}
// (buffer, size in characters, format, struct tm, data or 0): the length; 0, an empty buffer and ERANGE when the
// result does not fit; 0 and EINVAL for a bad argument or conversion (the UCRT calls the invalid parameter
// handler: here it returns)
static u64 crt_strftime(Cpu *c, u64 buf, u64 cap, u64 fmt, u64 tmp, u64 lc, int wide) {
  if (!buf || !cap || !fmt || !tmp) { set_errno(c, 22); return 0; }
  size_t n = 0; while (wide ? M16(fmt + 2 * n) : M8(fmt + n)) n++;
  u16 *f = malloc((n + 1) * 2); for (size_t i = 0; i <= n; i++) f[i] = wide ? M16(fmt + 2 * i) : M8(fmt + i);
  Fmt x = {0}; x.tm = (const int *)GP(tmp); x.lc = lc;
  run(&x, f, 0); free(f);
  u64 r = 0;
  if (x.bad) set_errno(c, 22);
  else if (x.len >= cap) set_errno(c, 34);
  else { for (size_t i = 0; i < x.len; i++) { if (wide) M16(buf + 2 * i) = x.o[i]; else M8(buf + i) = x.o[i] < 256 ? (u8)x.o[i] : '?'; } r = x.len; }
  if (wide) M16(buf + 2 * r) = 0; else M8(buf + r) = 0;
  free(x.o); return r;
}
IMP(ucrtbase, _Strftime) { RET(crt_strftime(c, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), 0)); }
IMP(ucrtbase, _Wcsftime) { RET(crt_strftime(c, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), 1)); }
IMP(ucrtbase, strftime) { RET(crt_strftime(c, ARG(0), ARG(1), ARG(2), ARG(3), 0, 0)); }
IMP(ucrtbase, wcsftime) { RET(crt_strftime(c, ARG(0), ARG(1), ARG(2), ARG(3), 0, 1)); }
