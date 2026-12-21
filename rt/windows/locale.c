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
// GetDateFormatW / GetTimeFormatW (lcid, flags, SYSTEMTIME * or 0 for now, format or 0, buffer, size): the US
// short forms "M/d/yyyy" and "h:mm:ss tt"; a format given is not read (the short form is written)
static int write_wide(Cpu *c, const char *t, u64 out, s32 cap) {
  s32 need = (s32)strlen(t) + 1;
  if (!cap) return need;
  if (cap < need) { SET_LAST_ERROR(122); return 0; }
  for (s32 i = 0; i < need; i++) M16(out + 2 * i) = (u8)t[i];
  return need;
}
static int write_narrow(Cpu *c, const char *t, u64 out, s32 cap) {
  s32 need = (s32)strlen(t) + 1;
  if (cap && cap < need) { SET_LAST_ERROR(122); return 0; }
  if (cap) memcpy(GSTR(out), t, (size_t)need);
  return need;
}
static struct tm systemtime(u64 st) { // SYSTEMTIME: year, month, weekday, day, hour, minute, second, ms (16-bit each)
  struct tm t; memset(&t, 0, sizeof t);
  if (st) { t.tm_year = M16(st) - 1900; t.tm_mon = M16(st + 2) - 1; t.tm_wday = M16(st + 4); t.tm_mday = M16(st + 6); t.tm_hour = M16(st + 8); t.tm_min = M16(st + 10); t.tm_sec = M16(st + 12); }
  else { time_t v = (time_t)(rt_now_us() / 1000000); gmtime_r(&v, &t); }
  return t;
}
static const char *date_text(char b[32], struct tm t) { snprintf(b, 32, "%d/%d/%d", t.tm_mon + 1, t.tm_mday, t.tm_year + 1900); return b; }
IMP(kernel32, GetDateFormatA) { char b[32]; RET(write_narrow(c, date_text(b, systemtime(ARG(2))), ARG(4), (s32)ARG(5))); }
IMP(kernel32, GetDateFormatW) { char b[32]; date_text(b, systemtime(ARG(2))); RET(write_wide(c, b, ARG(4), (s32)ARG(5))); }
IMP(kernel32, GetTimeFormatW) { struct tm t = systemtime(ARG(2)); char b[32]; snprintf(b, sizeof b, "%d:%02d:%02d %s", t.tm_hour % 12 ? t.tm_hour % 12 : 12, t.tm_min, t.tm_sec, t.tm_hour < 12 ? "AM" : "PM"); RET(write_wide(c, b, ARG(4), (s32)ARG(5))); }
