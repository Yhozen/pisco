// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit app that calls the C runtime functions Rise of the Tomb Raider's start needed and the base did not answer
// (docs/rise-of-the-tomb-raider.md): descriptors that share a file (_dup2) and a standard stream reopened on a file
// (freopen keeps its descriptor), printf's positional forms (_sprintf_p), _strlwr, a thread by _beginthread,
// swscanf, strtok, strncat, _isatty, wcstoul, the classes of a double (_dtest, _dsign, _finite, _isnan), abs, and
// _access, _rmdir of a folder that holds a file, wcstok_s, _mbspbrk, _wcsnicmp, _wcsupr, strerror, strerror_s, fprintf_s, a float's class and sign, strtold, and set_terminate with the terminate() that calls its handler. It prints one line per check;
// start.txt is what each function is documented to do (Microsoft's C runtime reference), checked by hand: it was not
// run under Wine or Windows (there was neither on the machine it was written on). Its files are made in the current
// folder and removed again. The last check ends the program from the terminate handler.
#include <assert.h>
#include <io.h>
#include <direct.h>
#include <sys/timeb.h>
#include <time.h>
#include <float.h>
#include <math.h>
#include <mbstring.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <process.h>
#include <windows.h>

typedef void (__cdecl *terminate_handler)(void);
__declspec(dllimport) terminate_handler __cdecl set_terminate(terminate_handler);
__declspec(dllimport) void __cdecl terminate(void);

// the file's bytes as text, at most 63 of them
static const char *contents(const char *name) {
  static char b[64]; FILE *f = fopen(name, "rb"); size_t n = f ? fread(b, 1, 63, f) : 0; if (f) fclose(f);
  b[n] = 0; for (size_t i = 0; i < n; i++) if (b[i] == '\n') b[i] = '|';
  return f ? b : "(no file)";
}

static void descriptors(void) {
  // a stream's descriptor duplicated: both write to the one file, which stays open while either holds it
  FILE *f = fopen("start-dup.txt", "wb"); int fd = _fileno(f);
  int r1 = _dup2(fd, 20);
  int w1 = _write(20, "abc", 3);
  fflush(f); int c1 = fclose(f);
  int w2 = _write(20, "def", 3), c2 = _close(20);
  errno = 0; int w3 = _write(20, "x", 1); int e3 = errno;
  errno = 0; int r2 = _dup2(21, 22); int e2 = errno;
  printf("_dup2 of a stream's descriptor (%s): %d; _write to the copy %d; fclose %d; _write again %d, _close %d; then _write %d (errno %d); _dup2 of a descriptor not open: %d (errno %d); the file: \"%s\"\n",
         fd >= 3 ? "3 or more" : "under 3", r1, w1, c1, w2, c2, w3, e3, r2, e2, contents("start-dup.txt"));
  // stderr reopened on a file: it keeps descriptor 2, so _write(2) goes to the file too
  FILE *e = freopen("start-err.txt", "w", stderr);
  fprintf(stderr, "by fprintf\n"); fflush(stderr);
  int w4 = _write(2, "by _write\n", 10), fd2 = _fileno(stderr);
  fclose(stderr);
  printf("freopen of stderr: %s, its descriptor %d; _write(2) %d; the file: \"%s\"\n", e == stderr ? "stderr" : "another stream", fd2, w4, contents("start-err.txt"));
  remove("start-dup.txt"); remove("start-err.txt");
}

static void positional(void) {
  char b[64]; int n1 = _sprintf_p(b, sizeof b, "%2$s %1$s %3$d", "one", "two", 3);
  char c[64]; int n2 = _sprintf_p(c, sizeof c, "[%1$*2$d] %3$.2f", 42, 6, 1.5);
  printf("_sprintf_p: \"%s\" (%d); \"%s\" (%d)\n", b, n1, c, n2);
}

static void strings(void) {
  char s[] = "MiXeD Case 123";
  printf("_strlwr: \"%s\"\n", _strlwr(s));
  unsigned v = 0, p = 0; int n1 = swscanf(L"HID\\VID_046D&PID_C52B&MI_00", L"HID\\VID_%4X&PID_%4X", &v, &p);
  wchar_t w[16] = {0}; char a[16] = {0}; wchar_t three[4] = {0};
  int n2 = swscanf(L"name: Lara Croft", L"name: %ls %hs", w, a);
  int n3 = swscanf(L"abcdef", L"%3c", three);
  int n4 = swscanf(L"VID_xyz", L"PID_%4X", &v);
  printf("swscanf: %d, VID 0x%04x PID 0x%04x; %d, \"%ls\" (wide) \"%s\" (narrow); %%3c %d, \"%ls\"; a literal that differs: %d\n", n1, v, p, n2, w, a, n3, three, n4);
}

// (declared here, and called through the import: the compiler answers some of them itself from the headers' forms)
__declspec(dllimport) short __cdecl _dtest(double *);
__declspec(dllimport) int __cdecl _dsign(double);
static void more_strings(void) {
  char list[] = ",one,,two;three", left[8] = "abc"; const char *t1 = strtok(list, ","), *t2 = strtok(0, ",;"), *t3 = strtok(0, ","), *t4 = strtok(0, ",");
  char *(__cdecl *volatile cat)(char *, const char *, size_t) = strncat;
  printf("strtok: \"%s\" \"%s\" \"%s\", then %s; strncat of 2 characters: \"%s\"", t1, t2, t3, t4 ? t4 : "NULL", cat(left, "defgh", 2));
  printf(", of 9: \"%s\"\n", cat(left, "x", 9));
  FILE *f = fopen("start-tty.txt", "wb"); int t = _isatty(_fileno(f)); fclose(f); remove("start-tty.txt");
  errno = 0; int none = _isatty(99);
  printf("_isatty: of a file %d; of a descriptor not open %d (errno %d)\n", t, none, errno);
  static const wchar_t *const in[] = {L"  0x1Fg", L"077", L"4294967295", L"4294967296", L"-1", L"xyz", L"12 3"}; static const int base[] = {16, 0, 10, 10, 10, 10, 10};
  printf("wcstoul:");
  for (int i = 0; i < 7; i++) { wchar_t *e = 0; errno = 0; unsigned long v = wcstoul(in[i], &e, base[i]); printf(" \"%ls\" base %d: %lu, %d read, errno %d%s", in[i], base[i], v, (int)(e - in[i]), errno, i < 6 ? ";" : "\n"); }
}
static void __cdecl ignored(const wchar_t *expression, const wchar_t *function, const wchar_t *file, unsigned line, uintptr_t reserved) {}
static void number_texts(void) {
  char t[70]; wchar_t w[70]; static const int v[] = {0, 255, 7, -255, -2147483647 - 1}; static const int base[] = {16, 10, 2, 36};
  printf("_itoa_s in bases 16, 10, 2, 36:");
  for (int i = 0; i < 5; i++) for (int k = 0; k < 4; k++) { errno_t e = _itoa_s(v[i], t, sizeof t, base[k]); printf(" %s%s", t, e ? "?" : ""); }
  char hex[3]; strcpy(hex, "zz"); errno_t fits = _itoa_s(0xAB, hex, 3, 16); printf("\n_itoa_s, two digits in 3 bytes: %d \"%s\"", fits, hex);
  // (Windows calls the invalid parameter handler for an error; a program that has its own goes on)
  _set_invalid_parameter_handler(ignored);
  strcpy(hex, "zz"); errno = 0; errno_t small = _itoa_s(0xABC, hex, 3, 16); printf(", three: %d \"%s\" errno %d", small, hex, errno);
  strcpy(hex, "zz"); errno_t bad = _itoa_s(5, hex, 3, 1); printf(", base 1: %d \"%s\", no text: %d\n", bad, hex, _itoa_s(5, 0, 3, 10));
  _ltoa_s(-9, t, 70, 10); printf("_ltoa_s %s", t); _ultoa_s(4294967295u, t, 70, 10); printf(", _ultoa_s %s", t);
  _i64toa_s(-5000000000LL, t, 70, 10); printf(", _i64toa_s %s", t); _ui64toa_s(~0ull, t, 70, 10); printf(", _ui64toa_s %s", t);
  _itow_s(-255, w, 70, 16); printf(", _itow_s %ls", w); _ui64tow_s(1ull << 63, w, 70, 16); printf(", _ui64tow_s %ls\n", w);
  printf("_itoa, _i64toa: %s", _itoa(-12, t, 16)); printf(" %s", _itoa(-12, t, 10)); printf(" %s", _i64toa(-5000000000LL, t, 10)); printf(" %s", _i64toa(-1, t, 16));
  printf("; _atoi64: %lld %lld %lld %lld\n", _atoi64("  -5000000000x"), _atoi64("9223372036854775808"), _atoi64("x"), _atoi64("+7"));
  char list[] = ";one,;two;", *at = 0; const char *a = strtok_s(list, ",;", &at), *b = strtok_s(0, ",;", &at), *n = strtok_s(0, ",;", &at), *m = strtok_s(0, ",;", &at);
  printf("strtok_s: \"%s\" \"%s\", then %s, %s\n", a, b, n ? n : "NULL", m ? m : "NULL");
  wchar_t s[8] = L"xxxxxxx"; errno_t r1 = wcsncpy_s(s, 8, L"abcdef", 3); printf("wcsncpy_s: %d \"%ls\"", r1, s);
  errno_t r2 = wcsncat_s(s, 8, L"ghijklmn", _TRUNCATE); printf("; wcsncat_s, what fits: %d \"%ls\"", r2, s);
  errno_t r3 = wcsncat_s(s, 8, L"y", 1); printf(", no room: %d \"%ls\"\n", r3, s);
  int (__cdecl *volatile cmp)(const wchar_t *, const wchar_t *) = wcscmp; int (__cdecl *volatile icmp)(const wchar_t *, const wchar_t *) = _wcsicmp;
  wchar_t *(__cdecl *volatile copy)(wchar_t *, const wchar_t *, size_t) = wcsncpy; wchar_t *(__cdecl *volatile cat)(wchar_t *, const wchar_t *) = wcscat;
  copy(s, L"ab", 7); cat(s, L"cd");
  printf("wcscmp: %d %d; _wcsicmp: %d %d; wcsncpy and wcscat: \"%ls\"\n", cmp(L"a", L"b"), cmp(L"a", L"a"), icmp(L"Lara", L"lARA"), icmp(L"a", L"B") < 0, s);
  // the edges: too small a text (ERANGE 34, the text empty), a null pointer or a size of 0 (EINVAL 22), _TRUNCATE (STRUNCATE 80, what fits)
  wcscpy(s, L"old"); r1 = wcsncpy_s(s, 4, L"abcdef", 4); printf("wcsncpy_s, too small: %d \"%ls\"", r1, s); r1 = wcsncpy_s(s, 4, L"abcdef", _TRUNCATE); printf("; _TRUNCATE: %d \"%ls\"", r1, s);
  r1 = wcsncpy_s(s, 8, L"abc", _TRUNCATE); printf(", when all fits: %d \"%ls\"", r1, s); r1 = wcsncpy_s(s, 8, 0, 3); printf("; no source: %d \"%ls\"", r1, s);
  printf("; no text: %d, size 0: %d\n", wcsncpy_s(0, 8, L"abc", 3), wcsncpy_s(s, 0, L"abc", 3));
  wcscpy(w, L"zz"); r1 = _itow_s(1234, w, 4, 10); printf("_itow_s, too small: %d \"%ls\"; no text: %d; size 0: %d; base 37: %d \"%ls\"\n", r1, w, _itow_s(1, 0, 4, 10), _itow_s(1, w, 0, 10), _itow_s(1, w, 4, 37), w);
  r1 = _i64toa_s(-1234, t, 5, 10); printf("_i64toa_s, too small for its zero: %d \"%s\"", r1, t); r1 = _i64toa_s(-1234, t, 6, 10); printf("; enough: %d \"%s\"\n", r1, t);
  size_t took = 9; errno_t r4 = mbstowcs_s(&took, s, 8, "abcdefgh", 3); printf("mbstowcs_s: %d \"%ls\" %d", r4, s, (int)took);
  r4 = mbstowcs_s(&took, s, 8, "abcdefgh", _TRUNCATE); printf("; what fits: %d \"%ls\" %d", r4, s, (int)took);
  r4 = mbstowcs_s(&took, s, 8, "abcdefgh", 8); printf("; no room: %d \"%ls\" %d", r4, s, (int)took); r4 = mbstowcs_s(&took, 0, 0, "abcdefgh", 0); printf("; its size: %d %d\n", r4, (int)took);
  struct __timeb64 now; memset(&now, 0xAA, sizeof now); __time64_t before = _time64(0); errno_t r5 = _ftime64_s(&now);
  printf("_ftime64_s: %d, the time %s, milliseconds %s; without a place %d\n", r5, now.time - before <= 1 ? "is _time64's" : "is another", now.millitm < 1000 ? "below 1000" : "wrong", _ftime64_s(0));
  FILE *there = fopen("there.txt", "w"); fclose(there); errno = 0; int is = _waccess(L"there.txt", 0), not = _waccess(L"not-there.txt", 0); printf("_waccess: of a file %d, of none %d (errno %d)\n", is, not, errno); remove("there.txt");
  FILETIME f1 = {0xFFFFFFFF, 1}, f2 = {0, 2}; printf("CompareFileTime: %ld %ld %ld\n", CompareFileTime(&f1, &f2), CompareFileTime(&f1, &f1), CompareFileTime(&f2, &f1));
  OFSTRUCT of = {0}; fclose(fopen("there.txt", "w")); int found = OpenFile("there.txt", &of, OF_EXIST), why = of.nErrCode; SetLastError(0); int gone = OpenFile("nothing.txt", &of, OF_EXIST);
  printf("OpenFile, is it there: %s (error %d), %d (error %d, %lu)\n", found != HFILE_ERROR ? "yes" : "no", why, gone, of.nErrCode, GetLastError()); remove("there.txt");
  SYSTEMTIME day = {2026, 12, 1, 21, 0, 0, 0, 0}; char date[16] = ""; int need = GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &day, 0, date, 16); printf("GetDateFormatA: %d \"%s\"\n", need, date);
}
static void pictures(void) {
  // GetDateFormat's and GetTimeFormat's formats, by Microsoft's pages of the pictures. The day of the week given (Wednesday) is wrong: the date's own is used
  SYSTEMTIME at = {2026, 1, 3, 5, 0, 7, 9, 0}, pm = {0, 0, 0, 0, 13, 5, 30, 0}, none = {2026, 2, 0, 30, 0, 0, 0, 0}; static const char *const dates[] = {"yyyy", "yy", "yyyy-MM-dd", "d/M/y", "ddd dddd MMM MMMM", "'day' d 'o''clock'"}, *const times[] = {"HH:mm:ss", "h:m:s t", "hh tt", "H"};
  char t[64]; wchar_t w[64]; printf("dates:"); for (int i = 0; i < 6; i++) printf(" %d \"%s\"", GetDateFormatA(LOCALE_USER_DEFAULT, 0, &at, dates[i], t, 64), t);
  printf("\nlong: %d \"%s\"", GetDateFormatA(LOCALE_USER_DEFAULT, DATE_LONGDATE, &at, 0, t, 64), t); printf("; wide: %d \"%ls\"\ntimes:", GetDateFormatW(LOCALE_USER_DEFAULT, 0, &at, L"dd.MM.yyyy", w, 64), w);
  for (int i = 0; i < 4; i++) { printf(" %d \"%s\"", GetTimeFormatA(LOCALE_USER_DEFAULT, 0, &at, times[i], t, 64), t); printf(" \"%s\"", GetTimeFormatA(LOCALE_USER_DEFAULT, 0, &pm, times[i], t, 64) ? t : "-"); }
  printf("; none: \"%s\"", GetTimeFormatA(LOCALE_USER_DEFAULT, 0, &pm, 0, t, 64) ? t : "-"); printf(", no seconds, 24 hours, no marker: \"%s\"\n", GetTimeFormatA(LOCALE_USER_DEFAULT, TIME_NOSECONDS | TIME_FORCE24HOURFORMAT | TIME_NOTIMEMARKER, &pm, 0, t, 64) ? t : "-");
  SetLastError(0); int small = GetDateFormatA(LOCALE_USER_DEFAULT, 0, &at, "yyyy", t, 4); DWORD e1 = GetLastError(); int wrong = GetDateFormatA(LOCALE_USER_DEFAULT, 0, &none, "yyyy", t, 64); DWORD e2 = GetLastError();
  printf("its size: %d; too small: %d (error %lu); 30 February: %d (error %lu)\n", GetDateFormatA(LOCALE_USER_DEFAULT, 0, &at, "yyyy", 0, 0), small, e1, wrong, e2);
}
// functions added later, called through the import (the headers and the compiler answer some of them otherwise)
__declspec(dllimport) short __cdecl _fdtest(float *);
__declspec(dllimport) int __cdecl _fdsign(float);
static void later(void) {
  FILE *there = fopen("there.txt", "w"); fclose(there); errno = 0; int is = _access("there.txt", 0), rw = _access("there.txt", 6), e0 = errno, not = _access("not-there.txt", 0);
  printf("_access: of a file %d, to read and write it %d (errno %d), of none %d (errno %d)\n", is, rw, e0, not, errno); remove("there.txt");
  _mkdir("there-dir"); there = fopen("there-dir\\in.txt", "w"); fclose(there); errno = 0; int held = _rmdir("there-dir"); e0 = errno; remove("there-dir\\in.txt");   // (ENOTEMPTY is 41)
  printf("_rmdir: of a folder with a file in it %d (errno %d), with the file removed %d\n", held, e0, _rmdir("there-dir"));
  wchar_t *(__cdecl *volatile tok)(wchar_t *, const wchar_t *, wchar_t **) = wcstok_s; wchar_t list[] = L";one,;two;", *at = 0; const wchar_t *a = tok(list, L",;", &at), *b = tok(0, L",;", &at), *n = tok(0, L",;", &at), *m = tok(0, L",;", &at);
  printf("wcstok_s: \"%ls\" \"%ls\", then %ls, %ls", a, b, n ? n : L"NULL", m ? m : L"NULL"); at = 0; errno = 0; n = tok(0, L",", &at); printf("; no text and no place: %ls (errno %d)\n", n ? n : L"NULL", errno);
  unsigned char *(__cdecl *volatile mbspbrk)(const unsigned char *, const unsigned char *) = (unsigned char *(__cdecl *)(const unsigned char *, const unsigned char *))_mbspbrk; const unsigned char *path = (const unsigned char *)"C:\\a/b", *sep = (const unsigned char *)"\\/";
  printf("_mbspbrk: of a path \"%s\", of a bare name %s", (const char *)mbspbrk(path, sep), mbspbrk((const unsigned char *)"winmm.dll", sep) ? "a place" : "NULL"); printf(", with an empty set %s\n", mbspbrk(path, (const unsigned char *)"") ? "a place" : "NULL");
  // (not asked: no text, or no set. The reference says NULL and EINVAL; the program ended there on Windows, 2026-12-24)
  int (__cdecl *volatile nicmp)(const wchar_t *, const wchar_t *, size_t) = _wcsnicmp; wchar_t *(__cdecl *volatile upper)(wchar_t *) = _wcsupr; wchar_t s[] = L"MiXeD Case 123";
  printf("_wcsnicmp: %d %d %d %d %d", nicmp(L"Lara", L"lARD", 3), nicmp(L"Lara", L"lARD", 4) < 0, nicmp(L"b", L"A", 1) > 0, nicmp(L"ab", L"AB", 9), nicmp(L"a", L"b", 0)); printf("; _wcsupr: \"%ls\"\n", upper(s));
  static const char *const name[] = {"0", "-1.5", "1e-40", "infinity", "a NaN", "-0"}; volatile float v[] = {0.0f, -1.5f, 1e-40f, HUGE_VALF, HUGE_VALF * 0.0f, -0.0f};
  printf("a float's class and sign, by _fdtest and _fdsign:"); for (int i = 0; i < 6; i++) { float f = v[i]; printf(" %s: %d", name[i], _fdtest(&f)); if (i != 4) printf(" %s", _fdsign(f) ? "negative" : "not"); printf(i < 5 ? ";" : "\n"); }
  double (__cdecl *told)(const char *, char **) = (double (__cdecl *)(const char *, char **))GetProcAddress(GetModuleHandleA("ucrtbase.dll"), "strtold"); char *end = 0; double d = told ? told(" -12.5e1x", &end) : 0;   // (a long double is a double in Microsoft's C)
  printf("strtold: %.3f, then \"%s\"; of no number %.1f\n", d, end ? end : "?", told ? told("x", 0) : -1);
}
static void numbers(void) {
  volatile double v[] = {0.0, -1.5, 1e-310, HUGE_VAL, -HUGE_VAL * 0.0, -0.0};
  static const char *const name[] = {"0", "-1.5", "1e-310", "infinity", "a NaN", "-0"};
  int (__cdecl *volatile finite)(double) = _finite; int (__cdecl *volatile nan)(double) = _isnan; int (__cdecl *volatile absolute)(int) = abs;
  printf("a double's class, by _dtest, _finite, _isnan, _dsign:");
  for (int i = 0; i < 6; i++) { double d = v[i]; printf(" %s: %d %d %d", name[i], _dtest(&d), finite(d) != 0, nan(d) != 0); if (i != 4) printf(" %s", _dsign(d) ? "negative" : "not"); printf(i < 5 ? ";" : "\n"); }
  printf("abs: %d %d %d\n", absolute(-7), absolute(7), absolute(-2147483647));
}

// 64-bit integers as arguments and results: two places on the stack and two registers in a 32-bit program
static void wide_numbers(void) {
  char *end, t[8]; long long a = _strtoi64("-5000000000x", &end, 10); printf("_strtoi64 %lld, then \"%s\"", a, end);
  printf(" %lld; _strtoui64 %llu\n", _strtoi64("0x1ffffffff", 0, 0), _strtoui64("18446744073709551615", 0, 10));
  int f = _open("start-wide.txt", _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, 0600); _write(f, "abcdefgh", 8); char c = '?';
  long long at = _lseeki64(f, 2, SEEK_SET); _read(f, &c, 1); printf("_lseeki64: 2 from the start %lld '%c'", at, c);
  at = _lseeki64(f, -3, SEEK_END); _read(f, &c, 1); printf(", 3 before the end %lld '%c'", at, c); at = _lseeki64(f, -4, SEEK_CUR); _read(f, &c, 1); printf(", 4 back %lld '%c'", at, c);
  at = _lseeki64(f, 5000000000LL, SEEK_SET); printf(", past 4 GiB %lld", at); errno = 0; at = _lseeki64(f, -1, SEEK_SET); printf(", before the start %lld errno %d; _filelengthi64 %lld", at, errno, _filelengthi64(f)); _close(f);
  errno = 0; at = _lseeki64(99, 0, SEEK_CUR); printf("; no such file %lld errno %d %lld\n", at, errno, _filelengthi64(99));
  FILE *s = fopen("start-wide.txt", "rb"); int r = _fseeki64(s, -3, SEEK_END); at = _ftelli64(s); printf("_fseeki64: 3 before the end %d, _ftelli64 %lld, '%c'", r, at, fgetc(s)); r = _fseeki64(s, 1, SEEK_SET); printf(", to 1 %d '%c'", r, fgetc(s));
  r = _fseeki64(s, 5000000000LL, SEEK_SET); at = _ftelli64(s); printf(", past 4 GiB %d %lld", r, at); r = _fseeki64(s, -1, SEEK_SET); printf(", before the start %d\n", r); fclose(s); remove("start-wide.txt");
  __time64_t now, given = _time64(&now); struct tm when = {.tm_year = 200, .tm_mday = 1}; __time64_t later = _mktime64(&when);
  printf("_time64: %s; _mktime64, the year 2100: %s", given == now && now > 1700000000 && now < 100000000000LL ? "the same both ways" : "differs", later > 4102400000LL && later < 4102500000LL ? "right to a day" : "wrong");
  when = (struct tm){.tm_year = 40}; later = _mktime64(&when); printf(", 1940: %lld; _difftime64 %.0f %.0f\n", later, _difftime64(5000000000LL, 1), _difftime64(1, 5000000000LL));
  strcpy(t, "zzzzzzz"); errno_t cut = strncpy_s(t, 5, "abcdefgh", _TRUNCATE); printf("strncpy_s, what fits: %d \"%s\"", cut, t); errno_t small = strncpy_s(t, 5, "abcdefgh", 6); printf(", no room: %d \"%s\"", small, t); errno_t all = strncpy_s(t, 5, "abc", _TRUNCATE); printf(", all of it: %d \"%s\"\n", all, t);
}

// errno's texts are Windows' for Windows' numbers; strerror_s cuts one that does not fit; fprintf_s writes as fprintf
static void error_texts(void) {
  char b[40]; int n[] = {0, 2, 11, 13, 15, 17, 22, 34, 36, 41, 42, 99};
  printf("strerror:"); for (int i = 0; i < (int)(sizeof n / sizeof *n); i++) printf(" %d \"%s\"", n[i], strerror(n[i])); printf("\n");
  int r = strerror_s(b, sizeof b, 2); printf("strerror_s: %d \"%s\"", r, b);
  r = strerror_s(b, 8, 2); printf("; into 8: %d \"%s\"\n", r, b);
  int k = fprintf_s(stdout, "fprintf_s: %s %d\n", "text", 7); printf("which is %d characters\n", k);
}

static HANDLE ran;
static void __cdecl thread(void *arg) { if (arg == (void *)ran) SetEvent(ran); _endthread(); }
static void threads(void) {
  ran = CreateEventW(0, TRUE, FALSE, 0);
  uintptr_t h = _beginthread(thread, 0, (void *)ran);
  DWORD w = WaitForSingleObject(ran, 10000);
  printf("_beginthread: %s; the thread ran with its argument: %s\n", h != (uintptr_t)-1 ? "a handle" : "-1", w == WAIT_OBJECT_0 ? "yes" : "no");
}

static void __cdecl handler(void) { printf("terminate(): the handler ran\n"); fflush(stdout); ExitProcess(0); }
static void __cdecl other(void) {}

int main(int argc, char **argv) {
  if (argc > 1) _wassert(L"lives == 9", L"cat.c", 42);
  descriptors();
  positional();
  strings();
  more_strings();
  number_texts(); pictures();
  later();
  numbers();
  wide_numbers();
  error_texts();
  threads();
  terminate_handler first = set_terminate(other), second = set_terminate(handler);
  printf("set_terminate: %s before, then the one it was given\n", !first && second == other ? "none" : "another");
  fflush(stdout);
  terminate();
  printf("terminate() returned\n");
  return 1;
}
