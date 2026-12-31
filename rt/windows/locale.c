// SPDX-License-Identifier: GPL-2.0-or-later
// The locale of both Windows runtimes' apps: English (United States), code page 1252 (its characters as Latin-1's),
// one installed locale. Character types, case mapping and comparison code unit by code unit; the locale's values;
// dates and times as text.
#include <ctype.h>
#include <time.h>
#include "../rt.h"

// Characters of code page 1252 as Latin-1 (0x80..0x9F differ in a few symbols no table here depends on)
static int is_upper(u32 ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 0xC0 && ch <= 0xDE && ch != 0xD7); }
static int is_lower(u32 ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 0xDF && ch <= 0xFF && ch != 0xF7); }
static u32 to_lower(u32 ch) { return is_upper(ch) ? ch + 32 : ch; }
static u32 to_upper(u32 ch) { return (is_lower(ch) && ch != 0xDF && ch != 0xFF) ? ch - 32 : ch; }
static u16 ctype1(u32 ch) { // C1_*: UPPER 1, LOWER 2, DIGIT 4, SPACE 8, PUNCT 0x10, CNTRL 0x20, BLANK 0x40, XDIGIT 0x80, ALPHA 0x100, DEFINED 0x200
  u16 t = 0x200;
  if (ch > 0xFF) return t;
  if (is_upper(ch)) t |= 0x101; if (is_lower(ch)) t |= 0x102;
  if (ch >= '0' && ch <= '9') t |= 0x84;
  if ((ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) t |= 0x80;
  if (ch == ' ' || (ch >= 9 && ch <= 13) || ch == 0xA0) t |= 8;
  if (ch == ' ' || ch == 9 || ch == 0xA0) t |= 0x40;
  if (ch < 0x20 || ch == 0x7F || (ch >= 0x80 && ch <= 0x9F)) t |= 0x20;
  if ((ch > 0x20 && ch < 0x7F && !isalnum((int)ch)) || (ch > 0xA0 && ch < 0xC0) || ch == 0xD7 || ch == 0xF7) t |= 0x10;
  return t;
}
IMP(kernel32, GetStringTypeW) {
  u32 type = (u32)ARG(0); const wchar16 *s = GWSTR(ARG(1)); s32 n = (s32)ARG(2); u64 out = ARG(3);
  if (n < 0) n = (s32)rt_wcslen(s) + 1;
  for (s32 i = 0; i < n; i++) M16(out + 2 * i) = type == 1 ? ctype1(s[i]) : 0; // CT_CTYPE1; the other two tables: nothing set
  RET(1);
}
IMP(kernel32, GetStringTypeA) {
  u32 type = (u32)ARG(1); const u8 *s = (const u8 *)GP(ARG(2)); s32 n = (s32)ARG(3); u64 out = ARG(4);
  if (n < 0) n = (s32)strlen((const char *)s) + 1;
  for (s32 i = 0; i < n; i++) M16(out + 2 * i) = type == 1 ? ctype1(s[i]) : 0;
  RET(1);
}
// The same with the locale first, for both: (locale, type, text, characters, types). A type that is none: ERROR_INVALID_FLAGS
static void string_type_ex(Cpu *c, int wide) {
  u32 type = (u32)ARG(1); u64 s = ARG(2), out = ARG(4); s32 n = (s32)ARG(3);
  if (type != 1 && type != 2 && type != 4) { SET_LAST_ERROR(1004); RET(0); return; }
  if (n < 0) n = 1 + (s32)(wide ? rt_wcslen(GWSTR(s)) : strlen(GSTR(s)));
  for (s32 i = 0; i < n; i++) M16(out + 2 * i) = type == 1 ? ctype1(wide ? M16(s + 2 * i) : M8(s + i)) : 0;
  RET(1);
}
IMP(kernel32, GetStringTypeExA) { string_type_ex(c, 0); }
IMP(kernel32, GetStringTypeExW) { string_type_ex(c, 1); }
// LCMAP_LOWERCASE 0x100, LCMAP_UPPERCASE 0x200; anything else copies. A size of 0 asks how much room is needed.
IMP(kernel32, LCMapStringW) {
  u32 flags = (u32)ARG(1); const wchar16 *s = GWSTR(ARG(2)); s32 n = (s32)ARG(3), cap = (s32)ARG(5); wchar16 *out = GWSTR(ARG(4));
  if (n < 0) n = (s32)rt_wcslen(s) + 1;
  if (!cap) { RET(n); return; }
  if (cap < n) { SET_LAST_ERROR(122); RET(0); return; }
  for (s32 i = 0; i < n; i++) out[i] = (flags & 0x100) ? to_lower(s[i]) : (flags & 0x200) ? to_upper(s[i]) : s[i];
  RET(n);
}
IMP(kernel32, LCMapStringA) {
  u32 flags = (u32)ARG(1); const u8 *s = (const u8 *)GP(ARG(2)); s32 n = (s32)ARG(3), cap = (s32)ARG(5); u8 *out = (u8 *)GP(ARG(4));
  if (n < 0) n = (s32)strlen((const char *)s) + 1;
  if (!cap) { RET(n); return; }
  if (cap < n) { SET_LAST_ERROR(122); RET(0); return; }
  for (s32 i = 0; i < n; i++) out[i] = (flags & 0x100) ? to_lower(s[i]) : (flags & 0x200) ? to_upper(s[i]) : s[i];
  RET(n);
}
// CharLower and CharUpper of (text): changed where it lies, up to its zero, and given back. A parameter below 0x10000 is
// no address but one character (the high word zero), and the changed character comes back
static void char_case(Cpu *c, u32 (*to)(u32)) {
  u64 p = ARG(0); if (!(p >> 16)) { RET(to((u32)p)); return; }
  for (wchar16 *s = GWSTR(p); *s; s++) *s = (wchar16)to(*s);
  RET(p);
}
IMP(user32, CharLowerW) { char_case(c, to_lower); }
IMP(user32, CharUpperW) { char_case(c, to_upper); }
// (buffer, count): that many characters, zeros among them; the count
static void buffer_case(Cpu *c, u32 (*to)(u32)) {
  wchar16 *s = GWSTR(ARG(0)); u32 n = (u32)ARG(1);
  for (u32 i = 0; i < n; i++) s[i] = (wchar16)to(s[i]);
  RET(n);
}
IMP(user32, CharLowerBuffW) { buffer_case(c, to_lower); }
IMP(user32, CharUpperBuffW) { buffer_case(c, to_upper); }
// CSTR_LESS_THAN 1, CSTR_EQUAL 2, CSTR_GREATER_THAN 3; NORM_IGNORECASE is flag 1. Character by character, by code.
IMP(kernel32, CompareStringA) {
  u32 flags = (u32)ARG(1); const u8 *a = (const u8 *)GP(ARG(2)), *b = (const u8 *)GP(ARG(4)); s32 na = (s32)ARG(3), nb = (s32)ARG(5);
  if (na < 0) na = (s32)strlen((const char *)a); if (nb < 0) nb = (s32)strlen((const char *)b);
  for (s32 i = 0; i < na && i < nb; i++) {
    u32 x = a[i], y = b[i];
    if (flags & 1) { x = to_lower(x); y = to_lower(y); }
    if (x != y) { RET(x < y ? 1 : 3); return; }
  }
  RET(na == nb ? 2 : na < nb ? 1 : 3);
}
IMP(kernel32, GetUserDefaultLCID) { RET(0x0409); } // English (United States)
IMP(kernel32, IsValidLocale) { RET(1); }
IMP(kernel32, IsValidCodePage) { u32 cp = (u32)ARG(0); RET(cp == 1252 || cp == 437 || cp == 65001 || cp == 20127); }

// ---- the locale: English (United States), code page 1252, as the rest of this file says ----
// GetLocaleInfoA / W (lcid, LCTYPE, buffer, characters): the values an old C runtime and its setlocale read
static const char *locale_value(u32 type) {
  switch (type & 0xFFFF) {   // without LOCALE_NOUSEROVERRIDE / LOCALE_RETURN_NUMBER
  case 0x01: return "0409";            // LOCALE_ILANGUAGE
  case 0x03: return "ENU";             // LOCALE_SABBREVLANGNAME
  case 0x05: return "1";               // LOCALE_ICOUNTRY
  case 0x07: return "USA";             // LOCALE_SABBREVCTRYNAME
  case 0x0B: return "437";             // LOCALE_IDEFAULTCODEPAGE (OEM)
  case 0x0E: return ".";               // LOCALE_SDECIMAL
  case 0x0F: return ",";               // LOCALE_STHOUSAND
  case 0x10: return "3;0";             // LOCALE_SGROUPING
  case 0x14: return "$";               // LOCALE_SCURRENCY
  case 0x1001: return "English";       // LOCALE_SENGLANGUAGE
  case 0x1002: return "United States"; // LOCALE_SENGCOUNTRY
  case 0x1004: return "1252";          // LOCALE_IDEFAULTANSICODEPAGE
  case 0x59: return "en";              // LOCALE_SISO639LANGNAME
  case 0x5A: return "US";              // LOCALE_SISO3166CTRYNAME
  default: return 0;
  }
}
IMP(kernel32, GetLocaleInfoA) {
  const char *v = locale_value((u32)ARG(1)); u32 n = (u32)ARG(3);
  if (!v) { SET_LAST_ERROR(1004); RET(0); return; }   // ERROR_INVALID_FLAGS
  u32 need = (u32)strlen(v) + 1;
  if (!n) { RET(need); return; }
  if (n < need) { SET_LAST_ERROR(122); RET(0); return; }
  memcpy(GSTR(ARG(2)), v, need); RET(need);
}
IMP(kernel32, GetLocaleInfoW) {
  const char *v = locale_value((u32)ARG(1)); u32 n = (u32)ARG(3);
  if (!v) { SET_LAST_ERROR(1004); RET(0); return; }
  u32 need = (u32)strlen(v) + 1;
  if (!n) { RET(need); return; }
  if (n < need) { SET_LAST_ERROR(122); RET(0); return; }
  for (u32 i = 0; i < need; i++) M16(ARG(2) + 2 * i) = (u8)v[i];
  RET(need);
}
// (callback, flags): the callback sees each installed locale's id as hex text; there is one
IMP(kernel32, EnumSystemLocalesA) {
  static u64 text; if (!text) { text = (uptr)calloc(1, 16); strcpy(GSTR(text), "00000409"); }
  if (ARG(0)) rt_guest_call(c, ARG(0), text, 0, 0, 0);
  RET(1);
}
// CompareStringW(locale, flags, a, length, b, length): code unit by code unit; NORM_IGNORECASE (1) folds ASCII
IMP(kernel32, CompareStringW) {
  const wchar16 *a = GWSTR(ARG(2)), *b = GWSTR(ARG(4)); s32 na = (s32)ARG(3), nb = (s32)ARG(5);
  if (na < 0) na = (s32)rt_wcslen(a); if (nb < 0) nb = (s32)rt_wcslen(b);
  int fold = (u32)ARG(1) & 1;
  for (s32 i = 0; i < na && i < nb; i++) {
    u32 x = a[i], y = b[i]; if (fold) { if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32; }
    if (x != y) { RET(x < y ? 1 : 3); return; }
  }
  RET(na < nb ? 1 : na > nb ? 3 : 2);
}

// The ...Ex functions name the locale ("en-US", or 0 / "" / "!x-sys-default-locale" for the user's) where the others
// have its id: the same answers. CompareStringEx (name, flags, a, length, b, length, version, reserved, param).
IMP(kernel32, CompareStringEx) { imp_kernel32_CompareStringW(c); }
IMP(kernel32, LCMapStringEx) { imp_kernel32_LCMapStringW(c); }   // (name, flags, src, length, dst, size, version, reserved, param)
IMP(kernel32, EnumSystemLocalesW) {
  static u64 text; if (!text) { text = (uptr)calloc(1, 32); const char *t = "00000409"; for (int i = 0; i < 9; i++) M16(text + 2 * i) = (u8)t[i]; }
  if (ARG(0)) rt_guest_call(c, ARG(0), text, 0, 0, 0);
  RET(1);
}
IMP(kernel32, EnumSystemLocalesEx) { // (callback (name, flags, param), flags, param, reserved): "en-US"
  static u64 text; if (!text) { text = (uptr)calloc(1, 32); const char *t = "en-US"; for (int i = 0; i < 6; i++) M16(text + 2 * i) = (u8)t[i]; }
  if (ARG(0)) rt_guest_call(c, ARG(0), text, 1, ARG(2), 0);
  RET(1);
}
IMP(kernel32, GetUserDefaultLocaleName) { const char *t = "en-US"; if ((s32)ARG(1) < 6) { RET(0); return; } for (int i = 0; i < 6; i++) M16(ARG(0) + 2 * i) = (u8)t[i]; RET(6); }
typedef struct { u16 o[256]; s32 n; } Pict;
static void pict_c(Pict *x, u16 ch) { if (x->n < 255) x->o[x->n++] = ch; }
// A locale's id and its name. Known: US English (0x0409, "en-US"), the user's and the system's (0, 0x0400, 0x0800; no name or
// "!x-sys-default-locale"), English alone (9, "en"), and the invariant one (0x7F, ""). Others are not installed here:
// ERROR_INVALID_PARAMETER, as Windows answers for a name or an id it does not know
static int locale_named(Cpu *c, u64 name) { // 1 US English, 2 English, 3 invariant, 0 another
  if (!name) return 1;
  char n[90]; u32 i = 0; for (; i < 89 && M16(name + 2 * i); i++) { u16 ch = M16(name + 2 * i); n[i] = ch < 128 ? (char)ch : '?'; } n[i] = 0;
  (void)c; return !n[0] ? 3 : !strcasecmp(n, "en-US") || !strcasecmp(n, "!x-sys-default-locale") ? 1 : !strcasecmp(n, "en") ? 2 : 0;
}
static void name_out(Cpu *c, const char *t, u64 out, s32 cap) { // the characters with the zero, or how many it needs
  s32 n = (s32)strlen(t) + 1;
  if (cap && !out) { SET_LAST_ERROR(87); RET(0); return; }
  if (cap && cap < n) { SET_LAST_ERROR(122); RET(0); return; }
  if (cap) for (s32 i = 0; i < n; i++) M16(out + 2 * i) = (u8)t[i];
  RET(n);
}
IMP(kernel32, LCIDToLocaleName) { // (id, name, characters, flags)
  u32 id = (u32)ARG(0); const char *t = id == 0x0409 || !id || id == 0x0400 || id == 0x0800 ? "en-US" : id == 9 ? "en" : id == 0x7F ? "" : 0;
  if (!t) { SET_LAST_ERROR(87); RET(0); return; }
  name_out(c, t, ARG(1), (s32)ARG(2));
}
IMP(kernel32, LocaleNameToLCID) { // (name, flags): "en" is the specific locale it stands for, unless LOCALE_ALLOW_NEUTRAL_NAMES (0x08000000)
  int k = locale_named(c, ARG(0)); if (!k) { SET_LAST_ERROR(87); RET(0); return; }
  RET(k == 3 ? 0x7F : k == 2 && ((u32)ARG(1) & 0x08000000u) ? 9 : 0x0409);
}
IMP(kernel32, ResolveLocaleName) { // (name, resolved name, characters): the installed locale nearest to it: English's is en-US, another language has none ("")
  char lang[4] = {0}; if (ARG(0)) for (int i = 0; i < 3 && M16(ARG(0) + 2 * i); i++) lang[i] = (char)(M16(ARG(0) + 2 * i) | 32);
  name_out(c, !ARG(0) || (lang[0] == 'e' && lang[1] == 'n' && (!lang[2] || lang[2] == '-')) ? "en-US" : "", ARG(1), (s32)ARG(2));
}
// (MUI_LANGUAGE_ID 4 or MUI_LANGUAGE_NAME 8, the default; &languages, list or 0, &characters): one, each with its zero
// and one more at the end
IMP(kernel32, GetUserPreferredUILanguages) {
  u32 f = (u32)ARG(0); u64 out = ARG(2), size = ARG(3); const char *t = f & 4 ? "0409" : "en-US"; u32 n = (u32)strlen(t) + 2;
  if (!ARG(1) || !size || (f & 12) == 12 || (!out && M32(size))) { SET_LAST_ERROR(87); RET(0); return; }
  M32(ARG(1)) = 1;
  if (!out) { M32(size) = n; RET(1); return; }
  if (M32(size) < n) { M32(size) = n; SET_LAST_ERROR(122); RET(0); return; }
  for (u32 i = 0; i < n; i++) M16(out + 2 * i) = i < n - 2 ? (u8)t[i] : 0;
  M32(size) = n; RET(1);
}
// (locale's name, flags, number's text, NUMBERFMT * or CURRENCYFMT * or 0, buffer, characters): digits, one '.' and a minus
// sign before them, as US English writes them, or as the structure says: digits after the point, a leading zero, digits a group
// (3; 32: threes, then twos), the point, the separator, the place of a minus sign (0 to 4), and money's sign and its
// places: 0 to 3 for a positive amount, 0 to 15 for a negative one. Rounded half up, as Windows does
static void number_format(Cpu *c, int money) {
  static const char *const minus[5] = {"(1)", "-1", "- 1", "1-", "1 -"};
  static const char *const plus[4] = {"$1", "1$", "$ 1", "1 $"};
  static const char *const debt[16] = {"($1)", "-$1", "$-1", "$1-", "(1$)", "-1$", "1-$", "1$-", "-1 $", "-$ 1", "1 $-", "$ 1-", "$ -1", "1- $", "($ 1)", "(1 $)"};
  u64 f = ARG(3), out = ARG(4); s32 cap = (s32)ARG(5); char in[128]; u32 i = 0, digits = 2, lead = 1, group = 3, neg = money ? 0 : 1, pos = 0;
  wchar16 point[4] = {'.'}, sep[4] = {','}, sign[8] = {'$'};
  if (!ARG(2) || !locale_named(c, ARG(0)) || (f && (u32)ARG(1)) || cap < 0 || (cap && !out)) { SET_LAST_ERROR(f && (u32)ARG(1) ? 1004 : 87); RET(0); return; }
  for (; i < 127 && M16(ARG(2) + 2 * i); i++) { u16 ch = M16(ARG(2) + 2 * i); in[i] = ch < 128 ? (char)ch : '?'; }
  in[i] = 0; char *p = in; int below = *p == '-'; if (below) p++;
  size_t whole = strspn(p, "0123456789"); char *frac = p + whole; if (*frac == '.') { *frac++ = 0; if (strspn(frac, "0123456789") != strlen(frac)) whole = 0, frac[0] = 'x'; }
  if (f) {
    u64 t = f + (PTR_SIZE == 8 ? 16 : 12), after = t + 2 * PTR_SIZE;   // the texts' pointers, then the places
    digits = M32(f); lead = M32(f + 4); group = M32(f + 8); neg = M32(after); if (money) pos = M32(after + 4);
    u64 texts[3] = {MP(t), MP(t + PTR_SIZE), money ? MP(after + 8) : 0}; wchar16 *to[3] = {point, sep, sign}; int room[3] = {3, 3, 5};
    for (int k = 0; k < (money ? 3 : 2); k++) { if (!texts[k]) { SET_LAST_ERROR(87); RET(0); return; } int j = 0; for (; j < room[k] && M16(texts[k] + 2 * j); j++) to[k][j] = M16(texts[k] + 2 * j); to[k][j] = 0; }
  }
  if (p[whole] || (*frac && *frac == 'x') || (!whole && !*frac) || digits > 9 || lead > 1 || (group > 9 && group != 32) || neg > (money ? 15u : 4u) || pos > 3 || i == 127) { SET_LAST_ERROR(87); RET(0); return; }
  // the digits in a row with `digits` of them after the point, rounded
  char d[160]; size_t n = 0; d[n++] = '0'; memcpy(d + n, p, whole); n += whole;
  size_t fl = strlen(frac); for (u32 k = 0; k < digits; k++) d[n++] = k < fl ? frac[k] : '0';
  if (digits < fl && frac[digits] >= '5') for (size_t k = n; k-- > 0;) { if (d[k] != '9') { d[k]++; break; } d[k] = '0'; }
  size_t w = n - digits, s = 0; while (s < w && d[s] == '0') s++;
  int zero = 1; for (size_t k = 0; k < n; k++) if (d[k] != '0') zero = 0;
  if (zero) below = 0;
  Pict x; x.n = 0; const char *shape = money ? (below ? debt[neg] : plus[pos]) : below ? minus[neg] : "1";
  for (; *shape; shape++) {
    if (*shape == '$') { for (int k = 0; sign[k]; k++) pict_c(&x, sign[k]); continue; }
    if (*shape != '1') { pict_c(&x, (u8)*shape); continue; }
    if (s == w && lead) pict_c(&x, '0');
    for (size_t k = s; k < w; k++) {
      size_t left = w - k;
      if (k > s && group && (group == 32 ? left == 3 || (left > 3 && (left - 3) % 2 == 0) : left % group == 0)) for (int j = 0; sep[j]; j++) pict_c(&x, sep[j]);
      pict_c(&x, (u8)d[k]);
    }
    if (digits) { for (int k = 0; point[k]; k++) pict_c(&x, point[k]); for (size_t k = w; k < n; k++) pict_c(&x, (u8)d[k]); }
  }
  x.o[x.n++] = 0;
  if (cap && cap < x.n) { SET_LAST_ERROR(122); RET(0); return; }
  if (cap) for (s32 k = 0; k < x.n; k++) M16(out + 2 * k) = x.o[k];
  RET(x.n);
}
// GetDateFormat / GetTimeFormat (lcid, flags, SYSTEMTIME * or 0 for now, format or 0, buffer, size), in US English: the
// format's letters as Microsoft's page "Day, Month, Year, and Era Format Pictures" and its one for the time have them.
// Without a format: "M/d/yyyy", or the long date or the year and month the flags ask for; "h:mm:ss tt", less what they
// leave out. The day of the week is worked out from the date, as there; a date that is none is ERROR_INVALID_PARAMETER.
// Not done: flags given with a format are not refused, and the locale is not looked at
static void pict_s(Pict *x, const char *t) { while (*t) pict_c(x, (u8)*t++); }
static void pict_n(Pict *x, int v, int digits) { char b[16]; snprintf(b, sizeof b, "%0*d", digits, v); pict_s(x, b); }
static const char *const day_names[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const month_names[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
static void pict_name(Pict *x, const char *t, int whole) { if (whole) pict_s(x, t); else for (int i = 0; i < 3; i++) pict_c(x, (u8)t[i]); }
static void pict_run(Pict *x, const u16 *f, const struct tm *t, int time) {
  while (*f) {
    u16 ch = *f; int k = 1; while (f[k] == ch) k++;
    if (ch == '\'') { // text; two quotes in it are one
      for (f++; *f; f++) { if (*f != '\'') pict_c(x, *f); else if (f[1] == '\'') pict_c(x, *f++); else { f++; break; } }
      continue;
    }
    int two = k > 1 ? 2 : 1;
    if (!time && ch == 'd') { if (k > 2) pict_name(x, day_names[t->tm_wday], k > 3); else pict_n(x, t->tm_mday, two); }
    else if (!time && ch == 'M') { if (k > 2) pict_name(x, month_names[t->tm_mon], k > 3); else pict_n(x, t->tm_mon + 1, two); }
    else if (!time && ch == 'y') { if (k > 2) pict_n(x, t->tm_year + 1900, 4); else pict_n(x, t->tm_year % 100, two); }
    else if (!time && ch == 'g') pict_s(x, "A.D.");
    else if (time && ch == 'h') pict_n(x, t->tm_hour % 12 ? t->tm_hour % 12 : 12, two);
    else if (time && ch == 'H') pict_n(x, t->tm_hour, two);
    else if (time && ch == 'm') pict_n(x, t->tm_min, two);
    else if (time && ch == 's') pict_n(x, t->tm_sec, two);
    else if (time && ch == 't') pict_s(x, k > 1 ? (t->tm_hour < 12 ? "AM" : "PM") : t->tm_hour < 12 ? "A" : "P");
    else for (int i = 0; i < k; i++) pict_c(x, ch);
    f += k;
  }
}
static void picture(Cpu *c, int time, int wide) {
  u64 st = ARG(2), fmt = ARG(3), out = ARG(4); s32 cap = (s32)ARG(5); u32 flags = (u32)ARG(1);
  struct tm t; memset(&t, 0, sizeof t);
  if (st) {
    t.tm_year = M16(st) - 1900; t.tm_mon = M16(st + 2) - 1; t.tm_mday = M16(st + 6);
    if (time) { t.tm_year = 70; t.tm_mon = 0; t.tm_mday = 1; }   // (only the time is read)
    struct tm d = t; time_t v = timegm(&d);                       // (the day of the week; 31 April comes out as 1 May)
    t.tm_hour = M16(st + 8); t.tm_min = M16(st + 10); t.tm_sec = M16(st + 12); t.tm_wday = d.tm_wday; (void)v;
    if (d.tm_mday != t.tm_mday || d.tm_mon != t.tm_mon || (!time && M16(st) < 1601) || (time && (t.tm_hour > 23 || t.tm_min > 59 || t.tm_sec > 59))) { SET_LAST_ERROR(87); RET(0); return; }
  } else { time_t v = (time_t)((s64)(rt_now_us() / 1000000) - rt_zone_bias_now() * 60); gmtime_r(&v, &t); }
  u16 f[256]; s32 n = 0; Pict x; x.n = 0;
  if (fmt) for (; n < 255; n++) { u16 ch = wide ? M16(fmt + 2 * n) : M8(fmt + n); if (!ch) break; f[n] = ch; }
  else {
    char b[32]; const char *p = flags & 2 ? "dddd, MMMM d, yyyy" : flags & 8 ? "MMMM yyyy" : "M/d/yyyy";   // DATE_LONGDATE, DATE_YEARMONTH
    if (time) { // TIME_NOMINUTESORSECONDS 1, TIME_NOSECONDS 2, TIME_NOTIMEMARKER 4, TIME_FORCE24HOURFORMAT 8
      snprintf(b, sizeof b, "%s%s%s%s", flags & 8 ? "H" : "h", flags & 1 ? "" : ":mm", flags & 3 ? "" : ":ss", flags & 4 ? "" : " tt"); p = b;
    }
    for (; p[n]; n++) f[n] = (u8)p[n];
  }
  f[n] = 0; pict_run(&x, f, &t, time); x.o[x.n++] = 0;
  if (cap && cap < x.n) { SET_LAST_ERROR(122); RET(0); return; }
  if (cap) for (s32 i = 0; i < x.n; i++) if (wide) M16(out + 2 * i) = x.o[i]; else M8(out + i) = (u8)x.o[i];
  RET(x.n);
}
IMP(kernel32, GetDateFormatA) { picture(c, 0, 0); }
IMP(kernel32, GetDateFormatW) { picture(c, 0, 1); }
IMP(kernel32, GetTimeFormatA) { picture(c, 1, 0); }
IMP(kernel32, GetTimeFormatW) { picture(c, 1, 1); }
// the forms that name the locale: the same (GetDateFormatEx's calendar, the seventh argument, is not looked at)
IMP(kernel32, GetDateFormatEx) { picture(c, 0, 1); }
IMP(kernel32, GetTimeFormatEx) { picture(c, 1, 1); }
IMP(kernel32, GetNumberFormatEx) { number_format(c, 0); }
IMP(kernel32, GetCurrencyFormatEx) { number_format(c, 1); }
