// SPDX-License-Identifier: GPL-2.0-or-later
// msvcrt.dll as the 32-bit DLLs of old Windows games call it (D3DX first: docs/tag.md lists its imports), beyond the
// core's msvcrt.c: the x87 "_CI" maths, whose argument and result travel on the x87 stack; the C++ runtime's entry
// points (operator new and delete, type_info's destructor, terminate, the frame handler of the fs:[0] chain); the
// low-level I/O tables; conversions, sorting, random numbers, the date and time as text.
#include <ctype.h>
#include <math.h>
#include <time.h>
#include "../rt.h"
#include "../vfs.h"

// ---- the x87 "_CI" functions: ST0 (and ST1 for two arguments) in, ST0 out, nothing on the stack ----
// (each written out: pisco gen imports collects the IMP(...) names as they are written)
IMP(msvcrt, _CIsin) { double x = ST(0); ST(0) = sin(x); }
IMP(msvcrt, _CIcos) { double x = ST(0); ST(0) = cos(x); }
IMP(msvcrt, _CItan) { double x = ST(0); ST(0) = tan(x); }
IMP(msvcrt, _CIasin) { double x = ST(0); ST(0) = asin(x); }
IMP(msvcrt, _CIacos) { double x = ST(0); ST(0) = acos(x); }
IMP(msvcrt, _CIatan) { double x = ST(0); ST(0) = atan(x); }
IMP(msvcrt, _CIsinh) { double x = ST(0); ST(0) = sinh(x); }
IMP(msvcrt, _CIcosh) { double x = ST(0); ST(0) = cosh(x); }
IMP(msvcrt, _CItanh) { double x = ST(0); ST(0) = tanh(x); }
IMP(msvcrt, _CIexp) { double x = ST(0); ST(0) = exp(x); }
IMP(msvcrt, _CIlog) { double x = ST(0); ST(0) = log(x); }
IMP(msvcrt, _CIlog10) { double x = ST(0); ST(0) = log10(x); }
IMP(msvcrt, _CIsqrt) { double x = ST(0); ST(0) = sqrt(x); }
IMP(msvcrt, _CIatan2) { double y = ST(0), x = ST(1); fpop(c); ST(0) = atan2(x, y); }   // atan2(ST1, ST0)
IMP(msvcrt, _CIpow) { double y = ST(0), x = ST(1); fpop(c); ST(0) = pow(x, y); }   // pow(ST1, ST0)
IMP(msvcrt, _CIfmod) { double y = ST(0), x = ST(1); fpop(c); ST(0) = fmod(x, y); }   // fmod(ST1, ST0)

// ---- the functions Visual C++ 2015's compiler calls for the same maths with SSE2: XMM0 (and XMM1) in, XMM0 out ----
IMP(ucrtbase, _libm_sse2_sin_precise) { X[0].pd[0] = sin(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_cos_precise) { X[0].pd[0] = cos(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_tan_precise) { X[0].pd[0] = tan(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_asin_precise) { X[0].pd[0] = asin(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_acos_precise) { X[0].pd[0] = acos(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_atan_precise) { X[0].pd[0] = atan(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_exp_precise) { X[0].pd[0] = exp(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_log_precise) { X[0].pd[0] = log(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_log10_precise) { X[0].pd[0] = log10(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_sqrt_precise) { X[0].pd[0] = sqrt(X[0].pd[0]); }
IMP(ucrtbase, _libm_sse2_pow_precise) { X[0].pd[0] = pow(X[0].pd[0], X[1].pd[0]); }

// ---- the floating-point environment and classes ----
IMP(msvcrt, _clearfp) { u32 s = c->fsw & 0x3F; c->fsw &= ~0x3Fu; // the x87's exception flags, in float.h's bits
  RET((s & 1 ? 0x10 : 0) | (s & 2 ? 0x80000 : 0) | (s & 4 ? 0x08 : 0) | (s & 8 ? 0x04 : 0) | (s & 16 ? 0x02 : 0) | (s & 32 ? 0x01 : 0)); }
IMP(msvcrt, _statusfp) { u32 s = c->fsw & 0x3F; RET((s & 1 ? 0x10 : 0) | (s & 4 ? 0x08 : 0) | (s & 8 ? 0x04 : 0) | (s & 16 ? 0x02 : 0) | (s & 32 ? 0x01 : 0)); }
IMP(msvcrt, _finite) { double v = DA(0); RET(isfinite(v) ? 1 : 0); }
IMP(msvcrt, _isnan) { double v = DA(0); RET(isnan(v) ? 1 : 0); }
IMP(msvcrt, _fpclass) { // _FPCLASS_*: SNAN 1, QNAN 2, NINF 4, NN 8, ND 0x10, NZ 0x20, PZ 0x40, PD 0x80, PN 0x100, PINF 0x200
  double v = DA(0); u64 b; memcpy(&b, &v, 8); int neg = (int)(b >> 63);
  if (isnan(v)) { RET(b & (1ull << 51) ? 2 : 1); return; }
  if (isinf(v)) { RET(neg ? 4 : 0x200); return; }
  if (v == 0) { RET(neg ? 0x20 : 0x40); return; }
  if (fpclassify(v) == FP_SUBNORMAL) { RET(neg ? 0x10 : 0x80); return; }
  RET(neg ? 8 : 0x100);
}

// ---- the C++ runtime ----
IMP(msvcrt, op_new) { RET((uptr)calloc(1, ARG(0) ? ARG(0) : 1)); }      // operator new(size_t)
IMP(msvcrt, op_delete) { free((void *)GP(ARG(0))); }                     // operator delete(void *)
IMP(msvcrt, type_info_dtor) {}                                           // type_info::~type_info (thiscall: this in ECX)
IMP(msvcrt, terminate) { rt_fatal("terminate() called from 0x%x", M32(R[RSP])); }
IMP(msvcrt, _purecall) { rt_fatal("a pure virtual function was called (from 0x%x)", M32(R[RSP])); }
// (_CxxThrowException and __CxxFrameHandler, the frame handler of the fs:[0] chain: seh32.c)
IMP(msvcrt, _XcptFilter) { RET(0); }         // (code, pointers): EXCEPTION_CONTINUE_SEARCH
IMP(msvcrt, __dllonexit) { RET(ARG(0)); }    // (function, &begin, &end): a lifted DLL is never unloaded
ALIAS(msvcrt, "??2@YAPAXI@Z", op_new, 0);
ALIAS(msvcrt, "??3@YAXPAX@Z", op_delete, 0);
ALIAS(msvcrt, "??1type_info@@UAE@XZ", type_info_dtor, 0);
ALIAS(msvcrt, "?terminate@@YAXXZ", terminate, 0);

// ---- locks (the C runtime's numbered ones) ----
static pthread_mutex_t crt_locks[64];
static pthread_once_t crt_locks_once = PTHREAD_ONCE_INIT;
static void crt_locks_init(void) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); for (int i = 0; i < 64; i++) pthread_mutex_init(&crt_locks[i], &a); }
IMP(msvcrt, _lock) { pthread_once(&crt_locks_once, crt_locks_init); pthread_mutex_lock(&crt_locks[ARG(0) & 63]); }
IMP(msvcrt, _unlock) { pthread_once(&crt_locks_once, crt_locks_init); pthread_mutex_unlock(&crt_locks[ARG(0) & 63]); }

// ---- low-level I/O: the descriptor table code reaches through __pioinfo (blocks of 32 ioinfo entries of 36
// bytes: the OS handle, flags, ...), and the FILEs of _iob (32 bytes each on x86) ----
u64 rt_msvcrt_iob(int i);
u32 rt_windows_major(void);   // kernel32_desktop.c
static u64 pioinfo, badioinfo;
u64 rt_msvcrt32_data(const char *name) {
  if (!strcmp(name, "msvcrt.dll!_iob")) return rt_msvcrt_iob(0);
  // variables a program reads through its import table (MinGW's own start-up code in a DLL reads _winmajor): Windows'
  // version, and the "C" locale's bytes a character and code page
  static u32 winmajor, mb_cur_max = 1, lc_codepage;
  if (!strcmp(name, "msvcrt.dll!_winmajor")) { winmajor = rt_windows_major(); return (uptr)&winmajor; }
  if (!strcmp(name, "msvcrt.dll!__mb_cur_max")) return (uptr)&mb_cur_max;
  if (!strcmp(name, "msvcrt.dll!__lc_codepage")) return (uptr)&lc_codepage;
  if (!strcmp(name, "msvcrt.dll!__pioinfo") || !strcmp(name, "msvcrt.dll!__badioinfo")) {
    if (!pioinfo) {
      badioinfo = (uptr)calloc(1, 36); M32(badioinfo) = 0xFFFFFFFFu; M8(badioinfo + 4) = 0x0A;   // FOPEN | FTEXT, no handle
      u64 block = (uptr)calloc(32, 36);
      for (u32 i = 0; i < 3; i++) { M32(block + 36 * i) = 0xFFFFFFF6u - i; M8(block + 36 * i + 4) = 0x81 | (i ? 0x40 : 0); } // the standard handles: FOPEN | FTEXT, FDEV
      pioinfo = (uptr)calloc(64, 4); M32(pioinfo) = (u32)block;
    }
    return !strcmp(name, "msvcrt.dll!__pioinfo") ? pioinfo : badioinfo;
  }
  return 0;
}
IMP(msvcrt, _isatty) { RET(0); }   // no descriptor is a console here

// ---- time_t of 32 bits, which the names without a number have in msvcrt.dll (time: below) ----
IMP(msvcrt, gmtime) { // (&time): the thread's struct tm, or 0 before 1970
  static __thread u64 b; if (!ARG(0) || (s32)M32(ARG(0)) < 0) { RET(0); return; }
  if (!b) b = (uptr)calloc(1, 36);
  time_t v = (time_t)M32(ARG(0)); struct tm t; gmtime_r(&v, &t);
  const int f[9] = {t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday, 0};
  memcpy((void *)GP(b), f, 36); RET(b);
}
// struct _stat, 36 bytes: the mode at +6, links +8, size +20, the three times from +24, all of 32 bits. The values are
// _stat64i32's, but that a program may be run (its name's end says so) and that a name of nothing is an error, as in Wine
VFile *rt_msvcrt_file(int fd);
static void stat32(u64 st, u32 mode, u32 drive, u64 size, u64 filetime) {
  memset((void *)GP(st), 0, 36);
  M32(st) = M32(st + 16) = drive; M16(st + 6) = (u16)mode; M16(st + 8) = 1; M32(st + 20) = (u32)size;
  M32(st + 24) = M32(st + 28) = M32(st + 32) = (u32)((filetime - 116444736000000000ull) / 10000000);
}
IMP(msvcrt, _stat) {
  u64 size = 0; const char *path = GSTR(ARG(0)); size_t n = strlen(path); u32 k = n ? vfs_stat(path, &size) : 0;
  if (!k || (k == 1 && (path[n - 1] == '\\' || path[n - 1] == '/'))) { M32(THREAD(c)->teb + TEB_ERRNO) = 2; RET(-1); return; }   // ENOENT
  const char *e = n > 4 ? path + n - 4 : "";
  u32 run = !strcasecmp(e, ".exe") || !strcasecmp(e, ".com") || !strcasecmp(e, ".bat") || !strcasecmp(e, ".cmd") ? 0111 : 0;
  u64 t = vfs_time(path);
  stat32(ARG(1), k == 2 ? 0x41FF : 0x81B6 | run, 2, size, t ? t : 132000000000000000ull);   // drive C:; a folder has a fixed time
  RET(0);
}
IMP(msvcrt, _fstat) { // (descriptor, _stat *). 0 to 2 are the console, or a file the program put there
  s32 fd = (s32)ARG(0); VFile *f = rt_msvcrt_file(fd);
  if (f) { stat32(ARG(1), 0x81B6, 0, vfs_size(f), vfs_mtime(f)); RET(0); return; }
  if (fd < 0 || fd > 2) { M32(THREAD(c)->teb + TEB_ERRNO) = 9; RET(-1); return; }   // EBADF
  memset((void *)GP(ARG(1)), 0, 36); M16(ARG(1) + 6) = 0x2000; M16(ARG(1) + 8) = 1; RET(0);
}

// ---- conversions ----
static void itoa_into(u64 v, int neg, char *dst, u32 radix) {
  char tmp[72]; int n = 0;
  if (radix < 2 || radix > 36) radix = 10;
  do { u32 d = (u32)(v % radix); tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= radix; } while (v);
  int k = 0; if (neg) dst[k++] = '-';
  while (n) dst[k++] = tmp[--n];
  dst[k] = 0;
}
IMP(msvcrt, _itoa) { s32 v = (s32)ARG(0); u32 r = (u32)ARG(2); int neg = r == 10 && v < 0; itoa_into(neg ? (u64)(-(s64)v) : (u32)v, neg, GSTR(ARG(1)), r); RET(ARG(1)); }
IMP(msvcrt, _ultoa) { itoa_into((u32)ARG(0), 0, GSTR(ARG(1)), (u32)ARG(2)); RET(ARG(1)); }
IMP(msvcrt, _ltoa) { s32 v = (s32)ARG(0); u32 r = (u32)ARG(2); int neg = r == 10 && v < 0; itoa_into(neg ? (u64)(-(s64)v) : (u32)v, neg, GSTR(ARG(1)), r); RET(ARG(1)); }
IMP(msvcrt, atol) { RET((s64)atoi(GSTR(ARG(0)))); }
IMP(msvcrt, atof) { DRET(atof(GSTR(ARG(0)))); }
IMP(msvcrt, isleadbyte) { RET(0); }   // code page 1252 has no lead bytes
IMP(msvcrt, wctomb) { u16 w = (u16)ARG(1); if (!ARG(0)) { RET(0); return; } if (w > 255) { RET(-1); return; } M8(ARG(0)) = (u8)w; RET(1); }
int rt_vsscanf(Cpu *c, const char *in, const char *fmt, u64 va);
IMP(msvcrt, sscanf) { RET((s64)rt_vsscanf(c, GSTR(ARG(0)), GSTR(ARG(1)), R[RSP] + 12)); }   // (buffer, format, ...): cdecl, the pointers after them

// ---- rand: the C runtime's linear congruential generator ----
static u32 rand_state = 1;
IMP(msvcrt, srand) { rand_state = (u32)ARG(0); }
IMP(msvcrt, rand) { rand_state = rand_state * 214013u + 2531011u; RET((rand_state >> 16) & 0x7FFF); }

// ---- the date and time as text, and temporary names ----
static struct tm now_tm(void) { time_t t = (time_t)(rt_uptime_us() / 1000000) + 1199145600; struct tm m; gmtime_r(&t, &m); return m; } // the app's clock from 2008-01-01
IMP(msvcrt, _strdate) { struct tm m = now_tm(); snprintf(GSTR(ARG(0)), 9, "%02d/%02d/%02d", m.tm_mon + 1, m.tm_mday, m.tm_year % 100); RET(ARG(0)); }
IMP(msvcrt, _strtime) { struct tm m = now_tm(); snprintf(GSTR(ARG(0)), 9, "%02d:%02d:%02d", m.tm_hour, m.tm_min, m.tm_sec); RET(ARG(0)); }
IMP(msvcrt, _tempnam) { // (folder, prefix): a malloc'd name in the temporary folder
  static u32 seq; char b[300]; const char *dir = ARG(0) && *GSTR(ARG(0)) ? GSTR(ARG(0)) : "C:\\WINDOWS\\Temp";
  snprintf(b, sizeof b, "%s\\%s%u.tmp", dir, ARG(1) ? GSTR(ARG(1)) : "", ++seq);
  RET((uptr)strdup(b));
}

// ---- what a DLL of Windows itself takes from msvcrt.dll (d3dcompiler_47.dll does) ----
int rt_wide_format(Cpu *c, u64 buf, u64 cap, u64 wfmt, u64 va);
void rt_msvcrt_format(Cpu *c, u64 file, u64 buf, u64 cap, u64 fmt, u64 va, int *len);
IMP(msvcrt, __isascii) { RET((u32)ARG(0) < 128); }
// the x87's top as a 64-bit integer, truncated, in EDX:EAX
static void ftol(Cpu *c) { double v = (double)ST(0); fpop(c); RET64(v >= -9223372036854775808.0 && v < 9223372036854775808.0 ? (u64)(s64)v : 1ull << 63); }
IMP(msvcrt, _ftol2) { ftol(c); }
IMP(msvcrt, _ftol2_sse) { ftol(c); }
IMP(msvcrt, _memicmp) { // (a, b, bytes)
  const u8 *a = (const u8 *)GP(ARG(0)), *b = (const u8 *)GP(ARG(1)); int d = 0;
  for (u32 i = 0, n = (u32)ARG(2); i < n && !d; i++) d = tolower(a[i]) - tolower(b[i]);
  RET((s64)d);
}
IMP(msvcrt, _mbscmp) { int d = strcmp(GSTR(ARG(0)), GSTR(ARG(1))); RET((s64)((d > 0) - (d < 0))); }   // code page 1252: a character is a byte
IMP(msvcrt, _mbstrlen) { RET(strlen(GSTR(ARG(0)))); }
IMP(msvcrt, memcpy_s) { // (to, its size, from, bytes)
  u32 cap = (u32)ARG(1), n = (u32)ARG(3);
  if (!n) { RET(0); return; }
  if (!ARG(0)) { RET(22); return; }   // EINVAL
  if (!ARG(2) || n > cap) { memset((void *)GP(ARG(0)), 0, cap); RET(ARG(2) ? 34 : 22); return; }   // ERANGE
  memcpy((void *)GP(ARG(0)), (void *)GP(ARG(2)), n); RET(0);
}
// The _s ones empty the buffer when the text does not fit, and answer -1; with a count of _TRUNCATE (-1) they cut it
// short. The runtime of Windows ends the program for sprintf_s's; here it is the empty text.
IMP(msvcrt, sprintf_s) { // (buffer, size, format, ...)
  int len; u32 cap = (u32)ARG(1); rt_msvcrt_format(c, 0, ARG(0), cap, ARG(2), R[RSP] + 16, &len);
  if (len >= 0 && (u32)len < cap) { M8(ARG(0) + (u32)len) = 0; RET((s64)len); } else { if (cap) M8(ARG(0)) = 0; RET(-1); }
}
IMP(msvcrt, swprintf_s) { // (buffer, size in characters, format, ...)
  int n = rt_wide_format(c, ARG(0), (u32)ARG(1), ARG(2), R[RSP] + 16);
  if (n < 0 && ARG(1)) M16(ARG(0)) = 0;
  RET((s64)n);
}
IMP(msvcrt, _snwprintf_s) { // (buffer, size, count, format, ...)
  u32 cap = (u32)ARG(1), max = (u32)ARG(2); int n = rt_wide_format(c, ARG(0), max < cap ? max + 1 : cap, ARG(3), R[RSP] + 20);
  if (n < 0 && cap && max != 0xFFFFFFFFu && max >= cap) M16(ARG(0)) = 0;
  RET((s64)n);
}
IMP(msvcrt, _vsnwprintf) { // (buffer, count, format, va_list): no terminator when the text fills the buffer
  // (in a block of its own: rt_wide_format makes 4,095 characters at most, whatever the count says)
  u32 cap = (u32)ARG(1); u64 t = (uptr)malloc(2 * 4096); int n = rt_wide_format(c, t, 4096, ARG(2), ARG(3));
  if (ARG(0) && cap) memcpy((void *)GP(ARG(0)), (void *)GP(t), 2 * ((u32)n < cap ? (u64)n + 1 : cap));
  free((void *)GP(t)); RET(ARG(0) && (u32)n > cap ? -1 : (s64)n);   // (no buffer: the length it needs)
}
IMP(msvcrt, _wgetenv) { RET(0); }   // as getenv: none is set
IMP(msvcrt, time) { u32 t = (u32)(rt_now_us() / 1000000); if (ARG(0)) M32(ARG(0)) = t; RET(t); }   // 32 bits of _time64
