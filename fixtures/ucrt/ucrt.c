// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit app that calls the Universal C runtime's functions ezEngine's ezPlayer.exe imports and the base did not
// answer before EZ4: the wide file functions (_wchdir, _wremove, _wrename, _wrmdir), fgetwc and fputwc in binary and
// text mode, and the time names msvcp140's time_get and time_put use (_Getdays, _Getmonths, _Gettnames, their _W_
// forms, _Strftime and _Wcsftime with the C locale's data and with data of its own). It prints one line per check;
// the expected output (expected.txt) is what it prints under Wine:
//   tools/oracle-wine/oracle.sh run fixtures out/ucrt/ucrt.exe > fixtures/ucrt/expected.txt
// Its files are made in the current folder and removed again.
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
#include <direct.h>
#include <windows.h>

__declspec(dllimport) char *__cdecl _Getdays(void);
__declspec(dllimport) char *__cdecl _Getmonths(void);
__declspec(dllimport) void *__cdecl _Gettnames(void);
__declspec(dllimport) wchar_t *__cdecl _W_Getdays(void);
__declspec(dllimport) wchar_t *__cdecl _W_Getmonths(void);
__declspec(dllimport) void *__cdecl _W_Gettnames(void);
__declspec(dllimport) size_t __cdecl _Strftime(char *, size_t, const char *, const struct tm *, void *);
__declspec(dllimport) size_t __cdecl _Wcsftime(wchar_t *, size_t, const wchar_t *, const struct tm *, void *);

// the UCRT's __lc_time_data: 43 narrow strings, the calendar type, a reference count, the same 43 strings wide, the
// locale's name
typedef struct { char *s[43]; int caltype; long refcount; wchar_t *w[43]; wchar_t *locale; } TimeData;

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, (DWORD)strlen(s), &n, 0); }
static char line[2048];
#define say(...) do { snprintf(line, sizeof line, __VA_ARGS__); out(line); out("\n"); } while (0)
// a wide string as ASCII, other characters as \uXXXX
static const char *ascii(const wchar_t *w) {
  static char b[4][1024]; static int k; char *o = b[k++ & 3], *p = o;
  if (!w) return "(null)";
  for (; *w && p < o + 1000; w++) { if (*w >= 32 && *w < 127) *p++ = (char)*w; else p += sprintf(p, "\\u%04x", *w); }
  *p = 0; return o;
}
static struct tm at(int y, int mon, int d, int h, int m, int s, int wday, int yday) {
  struct tm t = {0}; t.tm_year = y - 1900; t.tm_mon = mon - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = m; t.tm_sec = s;
  t.tm_wday = wday; t.tm_yday = yday; return t;
}

static const char *formats[] = {
  "%a|%A|%b|%B|%d|%H|%I|%j|%m|%M|%p|%S|%U|%w|%W|%y|%Y|%%",
  "%c|%x|%X", "%#c|%#x|%#X",
  "%#d|%#H|%#I|%#j|%#m|%#M|%#S|%#U|%#W|%#y|%#Y|%#a|%#p|%#%",
  "%C|%D|%e|%F|%g|%G|%h|%r|%R|%T|%u|%V|[%n]|[%t]",
  "", "plain text", "%Y-%m-%dT%H:%M:%S",
};

int main(void) {
  // ---- the names ----
  char *d = _Getdays(), *m = _Getmonths();
  say("_Getdays %s", d); say("_Getmonths %s", m); free(d); free(m);
  wchar_t *wd = _W_Getdays(), *wm = _W_Getmonths();
  say("_W_Getdays %s", ascii(wd)); say("_W_Getmonths %s", ascii(wm)); free(wd); free(wm);
  TimeData *t = _Gettnames();
  for (int i = 0; i < 43; i++) say("_Gettnames s[%d] %s w[%d] %s", i, t->s[i], i, ascii(t->w[i]));
  say("_Gettnames caltype %d locale %s", t->caltype, ascii(t->locale));
  TimeData *tw = _W_Gettnames();
  say("_W_Gettnames s[0] %s w[42] %s locale %s", tw->s[0], ascii(tw->w[42]), ascii(tw->locale));
  free(tw);

  // ---- _Strftime and _Wcsftime with the C locale's data (0), then strftime and wcsftime ----
  struct tm days[] = { at(2026, 12, 7, 21, 5, 9, 1, 340), at(2027, 1, 1, 0, 0, 0, 5, 0), at(2024, 12, 30, 12, 30, 0, 1, 364),
                       at(2021, 1, 3, 11, 59, 59, 0, 2), at(1999, 7, 4, 13, 7, 3, 0, 184) };
  char b[512]; wchar_t wb[512], wf[256];
  for (unsigned k = 0; k < sizeof days / sizeof *days; k++)
    for (unsigned f = 0; f < sizeof formats / sizeof *formats; f++) {
      size_t n = _Strftime(b, sizeof b, formats[f], &days[k], 0);
      mbstowcs(wf, formats[f], 256);
      size_t wn = _Wcsftime(wb, 512, wf, &days[k], 0);
      say("tm%u f%u: %zu [%s] wide %zu [%s]", k, f, n, b, wn, ascii(wb));
      char s[512]; wchar_t ws[512];
      size_t sn = strftime(s, sizeof s, formats[f], &days[k]), swn = wcsftime(ws, 512, wf, &days[k]);
      say("tm%u f%u: strftime %zu [%s] wcsftime %zu [%s]", k, f, sn, s, swn, ascii(ws));
    }
  // a buffer too small: 0, an empty string, ERANGE. One that just fits: the length
  errno = 0; memset(b, 'x', 16); size_t n = _Strftime(b, 7, "%Y-%m-%d", &days[0], 0);
  say("too small: %zu [%s] errno %d", n, b, errno);
  errno = 0; n = _Strftime(b, 11, "%Y-%m-%d", &days[0], 0); say("fits: %zu [%s] errno %d", n, b, errno);
  errno = 0; wmemset(wb, L'x', 16); n = _Wcsftime(wb, 7, L"%Y-%m-%d", &days[0], 0);
  say("wide too small: %zu [%s] errno %d", n, ascii(wb), errno);
  errno = 0; n = _Wcsftime(wb, 11, L"%Y-%m-%d", &days[0], 0); say("wide fits: %zu [%s] errno %d", n, ascii(wb), errno);

  // ---- with data of its own: _Gettnames's block with some names and pictures changed ----
  t->s[1] = "Lun"; t->s[8] = "Lunes"; t->s[25] = "Diciembre"; t->s[38] = "de la manana"; t->s[39] = "de la tarde";
  t->s[40] = "d/M/yyyy"; t->s[41] = "dddd d 'de' MMMM 'de' yyyy"; t->s[42] = "h:mm:ss tt";
  t->w[1] = L"Lun"; t->w[8] = L"Lunes"; t->w[25] = L"Diciembre"; t->w[38] = L"de la ma\x00f1\x0061na"; t->w[39] = L"de la tarde";
  t->w[40] = L"dd.MM.yy"; t->w[41] = L"ddd, d MMM yyyy"; t->w[42] = L"HH 'h' mm";
  const char *own[] = { "%a|%A|%b|%B|%p", "%c|%x|%X", "%#c|%#x", "%I %p|%r" };
  for (unsigned k = 0; k < 2; k++)
    for (unsigned f = 0; f < sizeof own / sizeof *own; f++) {
      size_t sn = _Strftime(b, sizeof b, own[f], &days[k], t);
      mbstowcs(wf, own[f], 256);
      size_t wn = _Wcsftime(wb, 512, wf, &days[k], t);
      say("own tm%u f%u: %zu [%s] wide %zu [%s]", k, f, sn, b, wn, ascii(wb));
    }
  free(t);

  // ---- streams: fputwc and fgetwc, binary (two bytes a character) and text (one, through the C locale) ----
  FILE *f = _wfopen(L"ez4-a.bin", L"wb");
  say("binary fputwc %x %x", fputwc(L'A', f), fputwc(0x263a, f));
  fseek(f, 0, SEEK_END); say("binary size %ld", ftell(f)); fclose(f);
  f = _wfopen(L"ez4-a.bin", L"rb");
  wint_t a = fgetwc(f), b2 = fgetwc(f), e = fgetwc(f); say("binary fgetwc %x %x %x eof %d", a, b2, e, feof(f) != 0); fclose(f);
  f = _wfopen(L"ez4-a.bin", L"rb"); fgetc(f); a = fgetwc(f), b2 = fgetwc(f);
  say("binary fgetwc from byte 1: %x %x eof %d", a, b2, feof(f) != 0); fclose(f);
  f = _wfopen(L"ez4-t.txt", L"w");
  a = fputwc(L'h', f); b2 = fputwc(L'i', f); errno = 0; e = fputwc(L'\x00e9', f);
  say("text fputwc %x %x %x errno %d", a, b2, e, errno);
  fseek(f, 0, SEEK_END); say("text size %ld", ftell(f)); fclose(f);
  f = _wfopen(L"ez4-t.txt", L"r");
  a = fgetwc(f); b2 = fgetwc(f); wint_t c3 = fgetwc(f); e = fgetwc(f);
  say("text fgetwc %x %x %x %x eof %d", a, b2, c3, e, feof(f) != 0); fclose(f);

  // ---- files by wide name ----
  errno = 0; say("_wchdir . %d errno %d", _wchdir(L"."), errno);
  errno = 0; say("_wchdir missing %d errno %d", _wchdir(L"ez4-missing"), errno);
  errno = 0; say("_wrename %d errno %d", _wrename(L"ez4-a.bin", L"ez4-\x00e9t\x00e9.bin"), errno);
  f = _wfopen(L"ez4-\x00e9t\x00e9.bin", L"rb"); say("renamed opens %d", f != 0); if (f) fclose(f);
  f = _wfopen(L"ez4-a.bin", L"rb"); say("old name opens %d", f != 0); if (f) fclose(f);
  errno = 0; say("_wrename missing %d errno %d", _wrename(L"ez4-missing", L"ez4-b"), errno);
  errno = 0; say("_wrename onto a file %d errno %d", _wrename(L"ez4-\x00e9t\x00e9.bin", L"ez4-t.txt"), errno);
  errno = 0; say("_wremove %d errno %d", _wremove(L"ez4-\x00e9t\x00e9.bin"), errno);
  errno = 0; say("_wremove again %d errno %d", _wremove(L"ez4-\x00e9t\x00e9.bin"), errno);
  say("CreateDirectoryW %d", CreateDirectoryW(L"ez4-dir", 0));
  errno = 0; say("_wchdir folder %d errno %d", _wchdir(L"ez4-dir"), errno);
  errno = 0; say("_wchdir back %d errno %d", _wchdir(L".."), errno);
  errno = 0; say("_wremove a folder %d errno %d", _wremove(L"ez4-dir"), errno);
  errno = 0; say("_wrmdir a file %d errno %d", _wrmdir(L"ez4-t.txt"), errno);
  errno = 0; say("_wrmdir %d errno %d", _wrmdir(L"ez4-dir"), errno);
  errno = 0; say("_wrmdir again %d errno %d", _wrmdir(L"ez4-dir"), errno);
  // the narrow forms
  errno = 0; say("_mkdir %d errno %d", _mkdir("ez4-dir2"), errno);
  errno = 0; say("_chdir %d errno %d", _chdir("ez4-dir2"), errno);
  errno = 0; say("_chdir back %d errno %d", _chdir(".."), errno);
  errno = 0; say("_chdir missing %d errno %d", _chdir("ez4-missing"), errno);
  errno = 0; say("_rmdir %d errno %d", _rmdir("ez4-dir2"), errno);
  errno = 0; say("_rmdir again %d errno %d", _rmdir("ez4-dir2"), errno);
  errno = 0; say("rename missing %d errno %d", rename("ez4-missing", "ez4-b"), errno);
  errno = 0; say("remove %d errno %d", remove("ez4-t.txt"), errno);
  errno = 0; say("remove again %d errno %d", remove("ez4-t.txt"), errno);
  return 0;
}
