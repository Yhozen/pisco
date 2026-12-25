// SPDX-License-Identifier: GPL-2.0-or-later
// The C runtime's functions (ucrtbase.dll)
#include "unreal64.h"
typedef struct { int quot, rem; } div_t_;
int _wtoi(const wchar_t *); long _wtol(const wchar_t *); long long _wtoi64(const wchar_t *); double _wtof(const wchar_t *);
long wcstol(const wchar_t *, wchar_t **, int); unsigned long wcstoul(const wchar_t *, wchar_t **, int); double wcstod(const wchar_t *, wchar_t **); float wcstof(const wchar_t *, wchar_t **);
long long _wcstoi64(const wchar_t *, wchar_t **, int); unsigned long long _wcstoui64(const wchar_t *, wchar_t **, int);
long _strtol_l(const char *, char **, int, void *); unsigned long _strtoul_l(const char *, char **, int, void *); double _strtod_l(const char *, char **, void *); float _strtof_l(const char *, char **, void *);
long long _strtoi64_l(const char *, char **, int, void *); unsigned long long _strtoui64_l(const char *, char **, int, void *);
float logbf(float); double logb(double); div_t_ div(int, int);
wchar_t *wcschr(const wchar_t *, wchar_t); wchar_t *wcsrchr(const wchar_t *, wchar_t); wchar_t *wcsstr(const wchar_t *, const wchar_t *);
int *_errno(void); void _tzset(void); long *__timezone(void); int *__daylight(void); long *__dstbias(void); char **__tzname(void);
int getenv_s(size_t *, char *, size_t, const char *); wchar_t ***__p__wenviron(void);
int strerror_s(char *, size_t, int); char *strerror(int); int _getpid(void);
typedef void (*Handler)(int); Handler signal(int, Handler); int raise(int);
void *_aligned_malloc(size_t, size_t); void *_aligned_realloc(void *, size_t, size_t); size_t _aligned_msize(void *, size_t, size_t); void _aligned_free(void *);
int _heapchk(void); intptr_t _get_heap_handle(void); void *malloc(size_t); size_t _msize(void *); void free(void *);
int _creat(const char *, int); int _open(const char *, int, ...); int _dup(int); int _write(int, const void *, unsigned); int _read(int, void *, unsigned); long long _lseeki64(int, long long, int); int _close(int); int _unlink(const char *); int _wunlink(const wchar_t *);
char *_getcwd(char *, int); int _wchdir(const wchar_t *); void __initialize_lconv_for_unsigned_char(void);

static volatile int caught;
static void on_signal(int s) { caught = s; }
void part_crt(void) {
  wchar_t *e; const wchar_t *t; char *n; const char *u; int *err = _errno();
  line("_wtoi: %d %d %d", _wtoi(L"  42x"), _wtoi(L"-17"), _wtoi(L"none"));
  *err = 0; line("_wtoi of a number too large: %d, errno %d", _wtoi(L"99999999999"), *err);
  line("_wtoi64: %lld, _wtol: %ld", _wtoi64(L"-9000000000000"), _wtol(L"+7"));
  line("_wtof: %g %g", _wtof(L" 2.5e3 m"), _wtof(L"-.125"));
  t = L"0x1Fz"; line("wcstol base 16: %ld, stopped at %d", wcstol(t, &e, 16), (int)(e - t));
  t = L"0777 "; line("wcstol base 0: %ld, stopped at %d", wcstol(t, &e, 0), (int)(e - t));
  t = L"  word"; line("wcstol of no number: %ld, stopped at %d", wcstol(t, &e, 10), (int)(e - t));
  *err = 0; line("wcstol past the end: %ld, errno %d", wcstol(L"-3000000000", 0, 10), *err);
  *err = 0; line("wcstoul of -1: %lu, errno %d", wcstoul(L"-1", 0, 10), *err);
  *err = 0; line("wcstol base 1: %ld, errno %d", wcstol(L"1", 0, 1), *err);
  t = L"zz!"; line("_wcstoi64 base 36: %lld, stopped at %d", _wcstoi64(t, &e, 36), (int)(e - t));
  *err = 0; line("_wcstoui64: %llu, errno %d", _wcstoui64(L"18446744073709551616", 0, 10), *err);
  t = L"1.5e+2,3"; line("wcstod: %g, stopped at %d", wcstod(t, &e), (int)(e - t));
  t = L"1e"; line("wcstod of 1e: %g, stopped at %d", wcstod(t, &e), (int)(e - t));
  *err = 0; line("wcstod past the end: %g, errno %d", wcstod(L"1e999", 0), *err);
  t = L"infinity"; line("wcstod of infinity: %g, stopped at %d", wcstod(t, &e), (int)(e - t));
  line("wcstof: %.9g", wcstof(L"0.1", 0));
  u = "0b"; line("_strtol_l: %ld, stopped at %d", _strtol_l(u, &n, 16, 0), (int)(n - u));
  line("_strtoul_l: %lu, _strtoi64_l: %lld, _strtoui64_l: %llu", _strtoul_l("4294967295", 0, 10, 0), _strtoi64_l("-5", 0, 10, 0), _strtoui64_l("ffffffffffffffff", 0, 16, 0));
  line("_strtod_l: %.17g, _strtof_l: %.9g", _strtod_l("0.1", 0, 0), _strtof_l("0.1", 0, 0));
  div_t_ d = div(-7, 2); line("div: %d %d", d.quot, d.rem);
  line("logbf: %g %g %g, logb: %g", logbf(10), logbf(-0.3f), logbf(1e-45f), logb(1024.5));
  t = L"a.b.c"; line("wcschr: %d, wcsrchr: %d, the end: %d, none: %d", (int)(wcschr(t, '.') - t), (int)(wcsrchr(t, '.') - t), (int)(wcschr(t, 0) - t), wcschr(t, 'x') != 0);
  line("wcsstr: %d, of nothing: %d, none: %d", (int)(wcsstr(t, L"b.c") - t), (int)(wcsstr(t, L"") - t), wcsstr(t, L"b.d") != 0);
  { TIME_ZONE_INFORMATION z; DWORD k = GetTimeZoneInformation(&z); _tzset();
    line("_tzset: the bias is the system's: %d, the daylight's: %d, two names: %d", *__timezone() == (z.Bias + z.StandardBias) * 60, !*__daylight() || *__dstbias() == (z.DaylightBias - z.StandardBias) * 60, __tzname()[0] && __tzname()[1]);
    (void)k; }
  // the environment has no variables here, so what is asked for is what no system has
  { size_t need = 9; char v[8] = "x"; line("getenv_s, not set: %d, %d, \"%s\"", getenv_s(&need, v, sizeof v, "UNREAL64_NONE"), (int)need, v); wchar_t **env = *__p__wenviron(); int k = 0; while (env && env[k]) k++; line("__p__wenviron is a list that ends: %d", env != 0); }
  { char b[64]; line("strerror_s: %d \"%s\"", strerror_s(b, sizeof b, 2), b); line("strerror_s, cut: %d \"%s\"", strerror_s(b, 8, 22), b); line("strerror: \"%s\"", strerror(13)); }
  line("_getpid is GetCurrentProcessId: %d", _getpid() == (int)GetCurrentProcessId());
  line("signal: %d", signal(15, on_signal) == 0); line("raise: %d, caught %d", raise(15), caught); caught = 0;
  line("a handler is called once: %d", signal(15, on_signal) == 0);
  signal(15, on_signal); line("SIG_GET asks and changes nothing: %d %d", signal(15, (Handler)2) == on_signal, signal(15, 0) == on_signal);
  *err = 0; line("signal of no signal: %d, errno %d", signal(99, on_signal) == (Handler)-1, *err);
  { char *p = _aligned_malloc(100, 64); for (int i = 0; i < 100; i++) p[i] = (char)i; p = _aligned_realloc(p, 5000, 64); int ok = !((uintptr_t)p & 63); for (int i = 0; i < 100; i++) ok &= p[i] == (char)i;
    line("_aligned_realloc: kept and aligned %d, _aligned_msize at least: %d", ok, _aligned_msize(p, 64, 0) >= 5000); p = _aligned_realloc(p, 0, 64); line("_aligned_realloc to 0: %d", p == 0);
    p = _aligned_realloc(0, 32, 32); line("_aligned_realloc of nothing: %d", p && !((uintptr_t)p & 31)); _aligned_free(p); }
  line("_heapchk: %d, _get_heap_handle is the process's: %d", _heapchk(), (HANDLE)_get_heap_handle() == GetProcessHeap());
  { char b[8] = {0}; int f = _creat("unreal64.tmp", 0x180); line("_creat: %d", f >= 3); line("_write: %d", _write(f, "abcdef", 6)); _close(f);
    f = _open("unreal64.tmp", 0x8000); int g = _dup(f); line("_dup: another number %d", g != f && g >= 3); _read(f, b, 2); int k = _read(g, b + 2, 4); line("the two share a place: %d \"%s\"", k, b);
    _close(f); _lseeki64(g, 1, 0); b[1] = 0; k = _read(g, b, 1); line("one closed, the other reads: %d \"%s\"", k, b); _close(g);
    line("_unlink: %d", _unlink("unreal64.tmp")); *err = 0; line("again: %d, errno %d", _wunlink(L"unreal64.tmp"), *err); }
  { char a[260], b[260]; GetCurrentDirectoryA(260, a); line("_getcwd: %d", _getcwd(b, 260) == b && !lstrcmpA(a, b)); *err = 0; line("_getcwd, too small: %d, errno %d", _getcwd(b, 1) != 0, *err); n = _getcwd(0, 0); line("_getcwd, its own memory: %d", n && !lstrcmpA(a, n)); free(n); }
  __initialize_lconv_for_unsigned_char(); line("__initialize_lconv_for_unsigned_char returned");
}
