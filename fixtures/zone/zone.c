// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/zone/zone.c: local time in a Windows app, by every function that tells it. tests/run.sh ucrt runs it in a
// northern zone, a southern one, one of a half hour without summer time, in none, and with a rule that cannot be read
// (SW_TZ). What is expected follows from the zones' rules and Microsoft's pages; the moments are fixed, a minute before
// and after the changes of 2026.
#include <windows.h>
#include <stdio.h>
#include <time.h>
#include <sys/timeb.h>

#define T(t) ((unsigned long long)(t) * 10000000 + 116444736000000000ull)
static FILETIME ft(unsigned long long v) { FILETIME f = {(DWORD)v, (DWORD)(v >> 32)}; return f; }
static unsigned long long of(FILETIME f) { return (unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime; }
static void show(const char *what, const SYSTEMTIME *s) { printf("%s%02d-%02d %02d:%02d", what, s->wMonth, s->wDay, s->wHour, s->wMinute); }
static void date(const char *what, const SYSTEMTIME *s) { printf("; %s: year %d month %d week %d day %d at %d:%02d", what, s->wYear, s->wMonth, s->wDay, s->wDayOfWeek, s->wHour, s->wMinute); }

int main(void) {
  TIME_ZONE_INFORMATION z; memset(&z, 1, sizeof z); GetTimeZoneInformation(&z);
  printf("bias %ld, standard %ld, summer %ld, names \"%ls\" \"%ls\"", z.Bias, z.StandardBias, z.DaylightBias, z.StandardName, z.DaylightName);
  date("standard time", &z.StandardDate); date("summer time", &z.DaylightDate); printf("\n");
  // the year's moments (UTC): in January and July, and a minute before and after each change of the two zones
  static const __time64_t at[] = {1768478400, 1784116800, 1774745940, 1774746000, 1792889940, 1792890000, 1775318340, 1775318400, 1791043140, 1791043200};
  for (int i = 0; i < 10; i++) {
    struct tm l, u; _localtime64_s(&l, &at[i]); _gmtime64_s(&u, &at[i]); char a[40], b[40], o[12]; strftime(a, 40, "%m-%d %H:%M", &l); strftime(b, 40, "%m-%d %H:%M", &u); strftime(o, 12, "%z", &l);
    FILETIME f = ft(T(at[i])); SYSTEMTIME s, w; FileTimeToSystemTime(&f, &s); SystemTimeToTzSpecificLocalTime(NULL, &s, &w);
    struct tm m = l; __time64_t back = _mktime64(&m); m = l; m.tm_isdst = -1; __time64_t guess = _mktime64(&m);
    printf("%s UTC: %s%s %s, back %s", b, a, l.tm_isdst ? " summer" : "", o, back == at[i] ? "right" : "WRONG"); if (guess != at[i]) printf(", without its isdst %+lld s", (long long)(guess - at[i]));
    show("; by SYSTEMTIME ", &w); printf("\n");
  }
  // a file's time is shown with the offset of now, whatever its date: the same distance in January and in July
  FILETIME jan = ft(T(at[0])), jul = ft(T(at[1])), a, b, c; FileTimeToLocalFileTime(&jan, &a); FileTimeToLocalFileTime(&jul, &b); LocalFileTimeToFileTime(&a, &c);
  long long now = ((long long)of(a) - (long long)T(at[0])) / 600000000, now2 = ((long long)of(b) - (long long)T(at[1])) / 600000000;
  SYSTEMTIME s, l; FILETIME fs, fl; GetSystemTime(&s); GetLocalTime(&l); SystemTimeToFileTime(&s, &fs); SystemTimeToFileTime(&l, &fl);
  __time64_t t = _time64(0); struct tm lt; _localtime64_s(&lt, &t); struct __timeb64 tb; _ftime64(&tb);
  long long d = (long long)of(fl) - (long long)of(fs), apart = (d + (d < 0 ? -300000000 : 300000000)) / 600000000, bias = -(z.Bias + (lt.tm_isdst ? z.DaylightBias : z.StandardBias));
  printf("file times: %s, back %s; GetLocalTime: %s; now is what the zone says: %s; _ftime64: %d %s\n", now == now2 ? "one offset for both" : "TWO OFFSETS", of(c) == T(at[0]) ? "right" : "WRONG",
         apart == now ? "the same offset" : "ANOTHER", now == bias ? "yes" : "NO", tb.timezone, !tb.dstflag == !lt.tm_isdst ? "with its summer time" : "WRONG");
  // a zone of the caller's own: New York's, whatever the app's is; a local time that is left out, and one that comes twice
  TIME_ZONE_INFORMATION ny = {300, L"", {0, 11, 0, 1, 2, 0, 0, 0}, 0, L"", {0, 3, 0, 2, 2, 0, 0, 0}, -60}; SYSTEMTIME w; printf("New York:");
  static const __time64_t n[] = {1772953140, 1772953200, 1793512740, 1793512800};
  for (int i = 0; i < 4; i++) { FILETIME f = ft(T(n[i])); FileTimeToSystemTime(&f, &s); SystemTimeToTzSpecificLocalTime(&ny, &s, &w); show(" ", &w); }
  printf("\n"); return 0;
}
