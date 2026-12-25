// SPDX-License-Identifier: GPL-2.0-or-later
// The app's local time (Windows apps). SW_TZ says the zone, as the TZ of POSIX does: "STD-9" (nine hours east of UTC),
// "STD-1DST-2,M3.5.0/2,M10.5.0/3" (summer time from the last Sunday of March, 2:00, to that of October, 3:00, each by
// the clocks before the change). Without it, or with one that is not read, local time is UTC. The hosts give it on their
// own clock only. Everything that tells local time asks here, so that no two functions disagree:
//   - what the offset is at a moment (rt_zone_bias): the C library's _localtime64, SystemTimeToTzSpecificLocalTime;
//   - what it is now, for a time of any date (FileTimeToLocalFileTime and its opposite, as Windows documents them).
// The one rule holds for every year.
#include "rt.h"

typedef struct { s32 month, week, wday, sec; } Change;            // the week-th such day of the month (5: the last), seconds into it
typedef struct { s32 std, dst, summer; Change start, end; } Zone;  // minutes west of UTC; summer: there is a summer time

static s64 days_from(s64 y, s64 m, s64 d) { // since 1970-01-01, of the Gregorian calendar
  y -= m <= 2; s64 era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
static s64 change_at(const Change *c, s64 year) { // in seconds since 1970, by the clocks before the change
  s64 first = days_from(year, c->month, 1), next = c->month == 12 ? days_from(year + 1, 1, 1) : days_from(year, c->month + 1, 1);
  s64 day = first + (c->wday - (first + 4) % 7 + 7) % 7 + (c->week - 1) * 7;   // (1970-01-01 was a Thursday)
  while (day >= next) day -= 7;
  return day * 86400 + c->sec;
}
static int in_summer(const Zone *z, s64 utc) {
  if (!z->summer) return 0;
  time_t local = (time_t)(utc - z->std * 60); struct tm t; gmtime_r(&local, &t); s64 y = t.tm_year + 1900ll;
  s64 start = change_at(&z->start, y) + z->std * 60, end = change_at(&z->end, y) + z->dst * 60;
  return start < end ? utc >= start && utc < end : utc >= start || utc < end;
}

static int number(const char **p, s32 *v) { if (**p < '0' || **p > '9') return 0; for (*v = 0; **p >= '0' && **p <= '9' && *v < 10000; ++*p) *v = *v * 10 + (**p - '0'); return 1; }
static int clock_time(const char **p, s32 *sec) { // [+-]h[:mm[:ss]]
  s32 sign = 1, h, m = 0, s = 0; if (**p == '-') { sign = -1; ++*p; } else if (**p == '+') ++*p;
  if (!number(p, &h) || h > 24) return 0;
  if (**p == ':') { ++*p; if (!number(p, &m) || m > 59) return 0; if (**p == ':') { ++*p; if (!number(p, &s) || s > 59) return 0; } }
  *sec = sign * (h * 3600 + m * 60 + s); return 1;
}
static int name(const char **p) {
  const char *a = *p; if (*a == '<') { while (**p && **p != '>') ++*p; if (!**p) return 0; ++*p; return 1; }
  while ((**p | 32) >= 'a' && (**p | 32) <= 'z') ++*p;
  return *p - a >= 3;
}
static int change(const char **p, Change *c) { // ,Mm.w.d[/time]
  if (**p != ',' || (*p)[1] != 'M') return 0;
  *p += 2; c->sec = 7200;
  if (!number(p, &c->month) || **p != '.') return 0;
  ++*p; if (!number(p, &c->week) || **p != '.') return 0;
  ++*p; if (!number(p, &c->wday)) return 0;
  if (**p == '/') { ++*p; if (!clock_time(p, &c->sec)) return 0; }
  return c->month >= 1 && c->month <= 12 && c->week >= 1 && c->week <= 5 && c->wday <= 6 && c->sec >= 0 && c->sec < 86400;
}
static int parse(const char *p, Zone *z) {
  s32 v; if (!name(&p) || !clock_time(&p, &v)) return 0;
  z->std = z->dst = v / 60; if (!*p) return 1;
  if (!name(&p)) return 0;
  z->dst = z->std - 60; if (*p != ',') { if (!clock_time(&p, &v)) return 0; z->dst = v / 60; }
  z->summer = 1; return change(&p, &z->start) && change(&p, &z->end) && !*p;
}
static Zone here; static pthread_once_t here_once = PTHREAD_ONCE_INIT;
static void here_read(void) {
  const char *e = getenv("SW_TZ"); Zone z = {0}; if (!e || !*e) return;
  if (parse(e, &z)) here = z; else rt_log("SW_TZ=%s is not read (rt/zone.c says its form): local time is UTC", e);
}
static const Zone *zone(void) { pthread_once(&here_once, here_read); return &here; }

s32 rt_zone_bias(s64 utc, int *summer) { const Zone *z = zone(); int s = in_summer(z, utc); if (summer) *summer = s; return s ? z->dst : z->std; }
s32 rt_zone_bias_now(void) { return rt_zone_bias((s64)(rt_now_us() / 1000000), 0); }
s32 rt_zone_standard(void) { return zone()->std; }
s32 rt_zone_summer(void) { return zone()->dst - zone()->std; }   // what summer time adds: -60, or 0 without one
// a local time's moment. summer: whether it is meant as summer time, below 0 when that is not known. Then the hour that
// comes twice is the second one, standard time, and one that is left out is read an hour earlier
s64 rt_zone_utc(s64 local, int summer) {
  const Zone *z = zone(); s64 utc = local + z->std * 60;
  return z->summer && (summer > 0 || (summer < 0 && in_summer(z, utc))) ? local + z->dst * 60 : utc;
}

IMP(kernel32, FileTimeToLocalFileTime) { M64(ARG(1)) = M64(ARG(0)) - (s64)rt_zone_bias_now() * 600000000; RET(1); }
// TIME_ZONE_INFORMATION (172 bytes): the bias, then a name (left empty: the host does not know Windows'), the date it
// begins and what it adds, for the standard time and for the summer's. A date's year is 0: every year, its day the week
#define TZI_STD_DATE 68
#define TZI_STD_BIAS 84
#define TZI_DST_DATE 152
#define TZI_DST_BIAS 168
static void put_change(u64 at, const Change *c) { M16(at + 2) = (u16)c->month; M16(at + 4) = (u16)c->wday; M16(at + 6) = (u16)c->week; M16(at + 8) = (u16)(c->sec / 3600); M16(at + 10) = (u16)(c->sec / 60 % 60); M16(at + 12) = (u16)(c->sec % 60); }
IMP(kernel32, GetTimeZoneInformation) {
  const Zone *z = zone(); u64 i = ARG(0); memset((void *)GP(i), 0, 172); M32(i) = (u32)z->std;
  if (!z->summer) { RET(0); return; }   // TIME_ZONE_ID_UNKNOWN: there is no other time in the year
  put_change(i + TZI_STD_DATE, &z->end); put_change(i + TZI_DST_DATE, &z->start); M32(i + TZI_DST_BIAS) = (u32)(z->dst - z->std);
  int summer; rt_zone_bias((s64)(rt_now_us() / 1000000), &summer); RET(summer ? 2 : 1);   // TIME_ZONE_ID_DAYLIGHT, _STANDARD
}
// DYNAMIC_TIME_ZONE_INFORMATION (432 bytes): the same, then the zone's key in the registry (+172, 128 characters) and
// whether summer time is turned off (+428). Only the key of a zone that is UTC all year is known: "UTC", Windows' own
void imp_kernel32_GetTimeZoneInformation(Cpu *);
IMP(kernel32, GetDynamicTimeZoneInformation) {
  const Zone *z = zone(); u64 i = ARG(0); memset((void *)GP(i + 172), 0, 260);
  if (!z->std && !z->summer) for (int k = 0; k < 3; k++) M16(i + 172 + 2 * k) = (u8)"UTC"[k];
  imp_kernel32_GetTimeZoneInformation(c);
}
// (zone or 0 for the app's, SYSTEMTIME *utc, SYSTEMTIME *local): with the offset of that date. A zone whose dates name a
// year (one change, not a yearly rule) is taken as one without summer time
static int read_change(u64 at, Change *c) {
  c->month = M16(at + 2); c->wday = M16(at + 4); c->week = M16(at + 6); c->sec = M16(at + 8) * 3600 + M16(at + 10) * 60 + M16(at + 12);
  return !M16(at) && c->month >= 1 && c->month <= 12 && c->week >= 1 && c->week <= 5 && c->wday <= 6;
}
IMP(kernel32, SystemTimeToTzSpecificLocalTime) {
  u64 g = ARG(0), in = ARG(1), out = ARG(2); Zone z = *zone();
  if (g) {
    s32 bias = (s32)M32(g); z.std = bias + (s32)M32(g + TZI_STD_BIAS); z.dst = bias + (s32)M32(g + TZI_DST_BIAS);
    z.summer = read_change(g + TZI_STD_DATE, &z.end) & read_change(g + TZI_DST_DATE, &z.start); if (!z.summer) z.std = z.dst = bias;
  }
  s64 utc = days_from(M16(in), M16(in + 2), M16(in + 6)) * 86400 + M16(in + 8) * 3600 + M16(in + 10) * 60 + M16(in + 12);
  if (M16(in + 2) < 1 || M16(in + 2) > 12) { SET_LAST_ERROR(87); RET(0); return; }
  time_t local = (time_t)(utc - (in_summer(&z, utc) ? z.dst : z.std) * 60); struct tm t; gmtime_r(&local, &t); u16 ms = M16(in + 14);
  M16(out) = (u16)(t.tm_year + 1900); M16(out + 2) = (u16)(t.tm_mon + 1); M16(out + 4) = (u16)t.tm_wday; M16(out + 6) = (u16)t.tm_mday;
  M16(out + 8) = (u16)t.tm_hour; M16(out + 10) = (u16)t.tm_min; M16(out + 12) = (u16)t.tm_sec; M16(out + 14) = ms; RET(1);
}
