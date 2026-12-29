// SPDX-License-Identifier: GPL-2.0-or-later
// ucrtbase.dll (the api-ms-win-crt-* API sets resolve here). Functions with msvcrt's semantics are found in
// msvcrt.c: the import lookup falls back to it (see find_import in process.c).
#include <errno.h>
#include <math.h>
#include <wchar.h>
#include "rt.h"

extern const char *rt_command_line;
u64 rt_msvcrt_iob(int i);
u64 rt_msvcrt_argv(int *argc);
u64 rt_msvcrt_environ(void);
u64 rt_msvcrt_stream_fd(u64 file);
void rt_msvcrt_format(Cpu *c, u64 file, u64 buf, u64 cap, u64 fmt, u64 va, int *len);

static u64 commode, fmode, argc_g, argv_g, environ_g;
static void init_globals(void) {
  if (argc_g) return;
  int argc; u64 argv = rt_msvcrt_argv(&argc);
  argc_g = (uptr)calloc(1, 8); M32(argc_g) = (u32)argc;
  argv_g = (uptr)calloc(1, 8); MP(argv_g) = argv;
  environ_g = (uptr)calloc(1, 8); MP(environ_g) = rt_msvcrt_environ();
  commode = (uptr)calloc(1, 8); fmode = (uptr)calloc(1, 8);
}
IMP(ucrtbase, __acrt_iob_func) { RET(rt_msvcrt_iob((int)ARG(0))); }
IMP(ucrtbase, __p__commode) { init_globals(); RET(commode); }
IMP(ucrtbase, __p__fmode) { init_globals(); RET(fmode); }
IMP(ucrtbase, __p___argc) { init_globals(); RET(argc_g); }
IMP(ucrtbase, __p___argv) { init_globals(); RET(argv_g); }
IMP(ucrtbase, __p__environ) { init_globals(); RET(environ_g); }
// the environment has no variables: a list that ends at once
IMP(ucrtbase, __p__wenviron) { static u64 list, at; if (!at) { list = (uptr)calloc(1, 8); u64 p = (uptr)calloc(1, 8); MP(p) = list; at = p; } RET(at); }
IMP(ucrtbase, _configure_narrow_argv) { init_globals(); RET(0); }
IMP(ucrtbase, _configure_wide_argv) { RET(0); }
IMP(ucrtbase, _initialize_narrow_environment) { init_globals(); RET(0); }
IMP(ucrtbase, _initialize_wide_environment) { RET(0); }
IMP(ucrtbase, _get_initial_narrow_environment) { init_globals(); RET(MP(environ_g)); }
IMP(ucrtbase, _set_app_type) {}
IMP(ucrtbase, _set_invalid_parameter_handler) { RET(0); }
IMP(ucrtbase, _set_new_mode) { RET(0); }
// (category, locale or null): the only locale is "C", as setlocale's (msvcrt.c)
IMP(ucrtbase, _wsetlocale) { static u64 name; if (!name) { name = (uptr)calloc(2, 2); M16(name) = 'C'; } RET(name); }
IMP(ucrtbase, _heapmin) { RET(0); }   // (nothing to give back)
// (dst, size, src, count): at most count characters (_TRUNCATE: what fits) after dst's, and a zero; 0, EINVAL 22, ERANGE 34, STRUNCATE 80
IMP(ucrtbase, strncat_s) {
  u64 size = ARG(1), n = ARG(3); char *d = GSTR(ARG(0));
  if (!ARG(0) || !size) { RET(22); return; }
  u64 l = strnlen(d, size); if (l == size) { d[0] = 0; RET(22); return; }
  if (!ARG(2)) { if (!n) { RET(0); return; } d[0] = 0; RET(22); return; }
  u64 room = size - l - 1, k = strnlen(GSTR(ARG(2)), n == GUEST_SIZE_MAX ? room + 1 : n);
  if (k > room) { if (n == GUEST_SIZE_MAX) { memcpy(d + l, GSTR(ARG(2)), room); d[size - 1] = 0; RET(80); return; } d[0] = 0; RET(34); return; }
  memcpy(d + l, GSTR(ARG(2)), k); d[l + k] = 0; RET(0);
}
IMP(ucrtbase, _configthreadlocale) { RET(2); }
IMP(ucrtbase, _fpreset) {}
IMP(ucrtbase, _seh_filter_exe) { RET(0); } // EXCEPTION_CONTINUE_SEARCH
IMP(ucrtbase, _lock_file) {}
IMP(ucrtbase, _unlock_file) {}
IMP(ucrtbase, _crt_atexit) { extern void imp_msvcrt_atexit(Cpu *); imp_msvcrt_atexit(c); }
IMP(ucrtbase, _crt_at_quick_exit) { RET(0); }   // (function): accepted; nothing calls quick_exit here, so it never runs
// rand: the C runtime's linear congruential generator, one state for every thread (UCRT keeps one a thread)
static u32 rand_state = 1;
IMP(ucrtbase, srand) { __atomic_store_n(&rand_state, (u32)ARG(0), __ATOMIC_RELAXED); }
IMP(ucrtbase, rand) {
  u32 s = __atomic_load_n(&rand_state, __ATOMIC_RELAXED), n;
  do n = s * 214013u + 2531011u; while (!__atomic_compare_exchange_n(&rand_state, &s, n, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
  RET((n >> 16) & 0x7FFF);
}
IMP(ucrtbase, _register_onexit_function) {
  // an _onexit_table_t: first / last / end pointers into a malloc'd array (the guest's pointers: 4 bytes in a 32-bit app)
  u64 t = ARG(0), fn = ARG(1);
  u64 first = MP(t), last = MP(t + PTR_SIZE), end = MP(t + 2 * PTR_SIZE);
  if (last == end) { u64 n = first ? (end - first) / PTR_SIZE : 0, cap = n ? 2 * n : 8;
    u64 p = (uptr)realloc((void *)GP(first), cap * PTR_SIZE); last = p + PTR_SIZE * n; first = p; end = p + PTR_SIZE * cap; }
  MP(last) = fn; MP(t) = first; MP(t + PTR_SIZE) = last + PTR_SIZE; MP(t + 2 * PTR_SIZE) = end;
  RET(0);
}
IMP(ucrtbase, _initialize_onexit_table) { memset((void *)GP(ARG(0)), 0, 3 * PTR_SIZE); RET(0); }
IMP(ucrtbase, _execute_onexit_table) {
  u64 t = ARG(0), first = MP(t), last = MP(t + PTR_SIZE);
  while (last > first) { last -= PTR_SIZE; u64 f = MP(last); if (f) rt_guest_call(c, f, 0, 0, 0, 0); }
  RET(0);
}
IMP(ucrtbase, _initterm_e) {
  for (u64 p = ARG(0), e = ARG(1); p < e; p += PTR_SIZE) { u64 f = MP(p); if (f) { u32 r = (u32)rt_guest_call(c, f, 0, 0, 0, 0); if (r) { RET(r); return; } } }
  RET(0);
}
IMP(ucrtbase, strnlen) { RET(strnlen(GSTR(ARG(0)), ARG(1))); }
IMP(ucrtbase, wcsnlen) { const wchar16 *s = GWSTR(ARG(0)); u64 n = 0; while (n < ARG(1) && s[n]) n++; RET(n); }
IMP(ucrtbase, mbrtowc) { if (!ARG(1)) { RET(0); return; } u8 ch = M8(ARG(1)); if (ARG(0)) M16(ARG(0)) = ch; RET(ch ? 1 : 0); }
IMP(ucrtbase, wcrtomb) { if (!ARG(0)) { RET(1); return; } u16 w = (u16)ARG(1); M8(ARG(0)) = w < 128 ? (u8)w : '?'; RET(1); }
IMP(ucrtbase, _errno) { RET(THREAD(c)->teb + TEB_ERRNO); }
// (string, end or 0, base): the "C" locale's. Leading white space, a sign, then digits, all ASCII; the first other
// character ends the number. Windows' unsigned long is 32 bits: a value above it is ULONG_MAX with ERANGE, and a minus
// sign negates the value (in 32 bits). No digits: 0, and the end is the string's start.
IMP(ucrtbase, wcstoul) {
  const wchar16 *w = GWSTR(ARG(0)); char buf[128]; size_t n = 0;
  while (n < sizeof buf - 1 && w[n] && w[n] < 128) { buf[n] = (char)w[n]; n++; }
  buf[n] = 0;
  char *p = buf; while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
  int neg = *p == '-'; if (*p == '+' || *p == '-') p++;
  char *e = p; unsigned long long v = 0;
  if (*p != '+' && *p != '-' && *p != ' ' && !(*p >= '\t' && *p <= '\r')) { errno = 0; v = strtoull(p, &e, (int)ARG(2)); }
  if (e == p) { if (ARG(1)) MP(ARG(1)) = ARG(0); RET(0); return; }
  if (ARG(1)) MP(ARG(1)) = ARG(0) + 2 * (u64)(e - buf);
  if (errno == ERANGE || v > 0xFFFFFFFFull) { M32(THREAD(c)->teb + TEB_ERRNO) = 34; RET(0xFFFFFFFFu); return; }
  RET(neg ? (u32)-(u32)v : (u32)v);
}

// printf family: __stdio_common_v*printf(options, ..., format, locale, va_list)
// The options word is 64 bits wide: in a 32-bit call it takes two stack slots, so the arguments after it are one
// slot further than ARG counts.
#if GUEST_BITS == 32
#define OPT M64(R[RSP] + 4)
#define OA(n) ARG((n) + 1)
#else
#define OPT ARG(0)
#define OA(n) ARG(n)
#endif
// option bit 1 (_CRT_INTERNAL_PRINTF_STANDARD_SNPRINTF_BEHAVIOR): C99 snprintf results
IMP(ucrtbase, __stdio_common_vfprintf) { int n; rt_msvcrt_format(c, OA(1), 0, 0, OA(2), OA(4), &n); RET(n); }
IMP(ucrtbase, __stdio_common_vfprintf_s) { int n; rt_msvcrt_format(c, OA(1), 0, 0, OA(2), OA(4), &n); RET(n); }   // (as above; the checks of its arguments are not made)
IMP(ucrtbase, __stdio_common_vsprintf) {
  u64 opt = OPT, buf = OA(1), cap = OA(2); int n;
  rt_msvcrt_format(c, 0, buf, cap, OA(3), OA(5), &n);
  if (!buf || !cap) { RET(n); return; }
  if ((u64)n < cap) { M8(buf + n) = 0; RET(n); return; }
  M8(buf + cap - 1) = 0;
  RET((opt & 2) ? (u64)n : (u64)-1);
}
// the same with positional arguments ("%2$s %1$d"; _p's: all or none of a format's conversions name theirs)
void rt_msvcrt_format_p(Cpu *c, u64 file, u64 buf, u64 cap, u64 fmt, u64 va, int *len);
IMP(ucrtbase, __stdio_common_vsprintf_p) {
  u64 opt = OPT, buf = OA(1), cap = OA(2); int n;
  rt_msvcrt_format_p(c, 0, buf, cap, OA(3), OA(5), &n);
  if (!buf || !cap) { RET(n); return; }
  if ((u64)n < cap) { M8(buf + n) = 0; RET(n); return; }
  M8(buf + cap - 1) = 0;
  RET((opt & 2) ? (u64)n : (u64)-1);
}
IMP(ucrtbase, __stdio_common_vsnprintf_s) {
  u64 buf = OA(1), cap = OA(2), max = OA(3); int n;
  rt_msvcrt_format(c, 0, buf, cap < max ? cap : max + 1, OA(4), OA(6), &n);
  if ((u64)n < cap && (u64)n <= max) { M8(buf + n) = 0; RET(n); } else { if (cap) M8(buf + (max < cap ? max : cap - 1)) = 0; RET(-1); }
}
IMP(ucrtbase, __stdio_common_vsprintf_s) {
  u64 buf = OA(1), cap = OA(2); int n;
  rt_msvcrt_format(c, 0, buf, cap, OA(3), OA(5), &n);
  if ((u64)n < cap) { M8(buf + n) = 0; RET(n); } else { if (cap) M8(buf) = 0; RET(-1); }
}
IMP(ucrtbase, __stdio_common_vfwprintf) { RET(0); }
// wide printf: the format narrowed with Microsoft's wide meanings made explicit (%s and %c: wide, %S: narrow),
// formatted by the narrow formatter, then widened into the caller's buffer. Returns the length, or -1 when
// `cap` (in characters) is too small; the result is truncated and terminated then.
int rt_wide_format(Cpu *c, u64 buf, u64 cap, u64 wfmt, u64 va) {
  const wchar16 *w = GWSTR(wfmt); size_t n = rt_wcslen(w);
  char *f = malloc(2 * n + 1), *o = f;
  for (size_t i = 0; i < n; i++) {
    *o++ = (char)w[i];
    if (w[i] != '%') continue;
    if (i + 1 < n && w[i + 1] == '%') { *o++ = '%'; i++; continue; }
    size_t j = i + 1; int sized = 0;
    while (j < n && strchr("-+ #0123456789.*", (char)w[j])) *o++ = (char)w[j++];
    while (j < n && strchr("hlLwIjzt0123456789", (char)w[j])) { sized = 1; *o++ = (char)w[j++]; }
    if (j < n) { char k = (char)w[j]; if (!sized && (k == 's' || k == 'c')) *o++ = 'l'; if (k == 'S') k = 's'; else if (k == 'C') k = 'c'; *o++ = k; }
    i = j;
  }
  *o = 0;
  int len; u64 tmp = (uptr)malloc(4096);
  rt_msvcrt_format(c, 0, tmp, 4096, (uptr)f, va, &len);
  if (len > 4095) len = 4095;
  M8(tmp + len) = 0;
  int ok = buf && (u64)len < cap;
  if (buf && cap) { u64 k = ok ? (u64)len : cap - 1; for (u64 i = 0; i < k; i++) M16(buf + 2 * i) = M8(tmp + i); M16(buf + 2 * k) = 0; }
  free(f); free((void *)GP(tmp));
  return ok || !buf ? len : -1;
}
IMP(ucrtbase, __stdio_common_vswprintf) { int n = rt_wide_format(c, OA(1), OA(2), OA(3), OA(5)); RET((s64)n); } // (options, buffer, count, format, locale, va_list)
IMP(ucrtbase, __stdio_common_vswprintf_s) { int n = rt_wide_format(c, OA(1), OA(2), OA(3), OA(5)); RET((s64)n); }
IMP(ucrtbase, __stdio_common_vsnwprintf_s) { // (options, buffer, count, max, format, locale, va_list)
  u64 cap = OA(2), max = OA(3); int n = rt_wide_format(c, OA(1), max + 1 < cap ? max + 1 : cap, OA(4), OA(6)); RET((s64)n);
}
u32 rt_ucrt_fmode(void) { return fmode ? M32(fmode) : 0; }
IMP(ucrtbase, _set_fmode) { init_globals(); M32(fmode) = (u32)ARG(0); RET(0); }
IMP(ucrtbase, __setusermatherr) {}
IMP(ucrtbase, _query_app_type) { RET(1); }
// set_terminate(handler): the handler before; each thread has its own, as the UCRT's. terminate() calls the thread's
// handler, then stops the run (a handler must not return)
static __thread u64 terminate_handler;
IMP(ucrtbase, set_terminate) { u64 old = terminate_handler; terminate_handler = ARG(0); RET(old); }
IMP(ucrtbase, terminate) {
  u64 from = (u64)MP(R[RSP]);
  if (terminate_handler) rt_guest_call(c, terminate_handler, 0, 0, 0, 0);
  rt_fatal("terminate() called from 0x%llx", from);
}
IMP(ucrtbase, _invalid_parameter_noinfo) { rt_fatal("CRT invalid parameter (from 0x%llx)", (u64)MP(R[RSP])); }
IMP(ucrtbase, _invalid_parameter_noinfo_noreturn) { rt_fatal("CRT invalid parameter (from 0x%llx)", (u64)MP(R[RSP])); }

// ---- strings, numbers, files Doom-era C code asks for ----
#include <ctype.h>
#include <strings.h>
#include "vfs.h"
int rt_file_write(int fd, const void *p, u32 n);
IMP(ucrtbase, _stricmp) { RET((s64)strcasecmp(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(ucrtbase, _strnicmp) { RET((s64)strncasecmp(GSTR(ARG(0)), GSTR(ARG(1)), (size_t)ARG(2))); }
IMP(ucrtbase, putchar) { char ch = (char)ARG(0); rt_file_write(1, &ch, 1); RET((u8)ch); }
IMP(ucrtbase, atof) { double v = atof(GSTR(ARG(0))); DRET(v); }
IMP(ucrtbase, _mkdir) { u32 e = vfs_mkdir(GSTR(ARG(0))); RET(e && e != 183 ? -1 : 0); }
// 0, or -1 and errno from the system's error, as the UCRT maps it: ENOENT, EACCES, EEXIST, ENOTEMPTY, else EINVAL.
// Microsoft, of _rmdir: "ENOTEMPTY: Given path isn't a directory, the directory isn't empty, or the directory is
// either the current working directory or the root directory" and "EACCES: A program has an open handle to the
// directory". A folder that holds something is ERROR_DIR_NOT_EMPTY (145) here; the current folder is a sharing
// violation (32), which the UCRT is known to map to EACCES (the page names both for it: unsure)
static s64 file_result(Cpu *c, u32 e) {
  if (!e) return 0;
  M32(THREAD(c)->teb + TEB_ERRNO) = e == 2 || e == 3 ? 2 : e == 5 || e == 32 ? 13 : e == 80 || e == 183 ? 17 : e == 145 ? 41 : 22;
  return -1;
}
// the wide forms: the name as UTF-8, as the kernel32 W functions take it
#define WIDE_NAME(call) do { char *n = rt_narrow(GWSTR(ARG(0))); RET(file_result(c, call)); free(n); } while (0)
IMP(ucrtbase, remove) { RET(file_result(c, vfs_remove(GSTR(ARG(0)), 0))); }
static u32 crt_error(Cpu *c, u32 e) { if (e) M32(THREAD(c)->teb + TEB_ERRNO) = e; return e; }   // e, and it is errno
// (path, 0: is it there, 2, 4 and 6: to write, to read, both): every file there is can be read and written
IMP(ucrtbase, _access) { u64 size; int there = vfs_stat(GSTR(ARG(0)), &size) != 0; if (!there) crt_error(c, 2); RET(there ? 0 : -1); }
IMP(ucrtbase, _waccess) { char *n = rt_narrow(GWSTR(ARG(0))); u64 size; int there = vfs_stat(n, &size) != 0; free(n); if (!there) crt_error(c, 2); RET(there ? 0 : -1); }
IMP(ucrtbase, _unlink) { RET(file_result(c, vfs_remove(GSTR(ARG(0)), 0))); }
IMP(ucrtbase, _wunlink) { WIDE_NAME(vfs_remove(n, 0)); }
IMP(ucrtbase, _wremove) { WIDE_NAME(vfs_remove(n, 0)); }
IMP(ucrtbase, _rmdir) { RET(file_result(c, vfs_remove(GSTR(ARG(0)), 1))); }
IMP(ucrtbase, _wrmdir) { WIDE_NAME(vfs_remove(n, 1)); }
IMP(ucrtbase, _chdir) { RET(file_result(c, vfs_chdir(GSTR(ARG(0))))); }
IMP(ucrtbase, _chdrive) { u32 d = (u32)ARG(0); if (d == 3) { RET(0); return; } M32(THREAD(c)->teb + TEB_ERRNO) = d < 1 || d > 26 ? 22 : 13; RET(-1); }   // 3 is C:, the only drive
IMP(ucrtbase, _wchdir) { WIDE_NAME(vfs_chdir(n)); }
IMP(ucrtbase, rename) { RET(file_result(c, vfs_rename(GSTR(ARG(0)), GSTR(ARG(1)), 0))); }
IMP(ucrtbase, _wrename) { char *a = rt_narrow(GWSTR(ARG(0))), *b = rt_narrow(GWSTR(ARG(1))); RET(file_result(c, vfs_rename(a, b, 0))); free(a); free(b); }
// sscanf: each conversion of the format is done by the host's sscanf on the rest of the input, then stored
// through the guest pointer from the argument list (pointer-sized slots)
int rt_vsscanf(Cpu *c, const char *in, const char *f, u64 va); // msvcrt's sscanf too (rt/windows-x86/msvcrt32.c)
int rt_vsscanf_n(Cpu *c, const char *in, const char *f, u64 va, int *consumed);   // and how many characters it read
int rt_msvcrt_scan(Cpu *c, u64 file, u64 fmt, u64 va);   // fscanf: the same on a stream's next bytes (rt/msvcrt.c)
IMP(ucrtbase, __stdio_common_vsscanf) { RET((s64)rt_vsscanf(c, GSTR(OA(1)), GSTR(OA(3)), OA(5))); } // (options, buffer, count, format, locale, va_list)
IMP(ucrtbase, __stdio_common_vfscanf) { RET((s64)rt_msvcrt_scan(c, OA(1), OA(2), OA(4))); }   // (options, FILE *, format, locale, va_list)
static int scan(Cpu *c, const char *in, const char *f, u64 va, int *consumed, const wchar16 *win, const wchar16 *wf);
int rt_vsscanf(Cpu *c, const char *in, const char *f, u64 va) { int n; return rt_vsscanf_n(c, in, f, va, &n); }
int rt_vsscanf_n(Cpu *c, const char *in, const char *f, u64 va, int *consumed) { return scan(c, in, f, va, consumed, 0, 0); }
// (options, buffer, its length in characters or -1, format, locale, va_list): swscanf and its kin. The text and the
// format are narrowed a character for a character (one that is not ASCII becomes 0x80, which no number, space or
// ASCII literal is) and read by the narrow scanner below; a literal is matched against the wide character itself, and
// %s, %c and %[ store the characters as they were, wide (%hs, %hc and %h[ narrow, as in the narrow forms)
static char *narrow_1to1(const wchar16 *w, size_t n) { char *s = malloc(n + 1); for (size_t i = 0; i < n; i++) s[i] = w[i] < 0x80 ? (char)w[i] : (char)0x80; s[n] = 0; return s; }
IMP(ucrtbase, __stdio_common_vswscanf) {
  const wchar16 *w = GWSTR(OA(1)), *wf = GWSTR(OA(3)); size_t n = rt_wcslen(w); if (OA(2) < n) n = OA(2);
  char *in = narrow_1to1(w, n), *f = narrow_1to1(wf, rt_wcslen(wf)); int used;
  int r = scan(c, in, f, OA(5), &used, w, wf);
  free(in); free(f); RET((s64)r);
}
// win, wf: the wide text and format the narrow ones were made from (above), or 0
static int scan(Cpu *c, const char *in, const char *f, u64 va, int *consumed, const wchar16 *win, const wchar16 *wf) {
  const char *start = in, *f0 = f; int assigned = 0;
  while (*f) {
    if (isspace((u8)*f)) { while (isspace((u8)*in)) in++; f++; continue; }
    if (*f != '%' || f[1] == '%') { if (*f == '%') f++; if (*in != *f || (win && win[in - start] != wf[f - f0])) break; in++; f++; continue; }
    const char *spec = f++; int suppress = 0; if (*f == '*') { suppress = 1; f++; }
    const char *digits = f; while (isdigit((u8)*f)) f++;
    int width = f > digits ? atoi(digits) : 0;
    int size = 0; // 0 int, 1 short, 2 char, 3 long long
    if (*f == 'h') { size = 1; f++; if (*f == 'h') { size = 2; f++; } } else if (*f == 'l') { f++; if (*f == 'l') { size = 3; f++; } else size = 4; } else if (*f == 'I' && f[1] == '6' && f[2] == '4') { size = 3; f += 3; } else if (*f == 'z' || *f == 'j') { size = 3; f++; }
    char conv = *f; const char *end = f + 1;
    if (conv == '[') { end = f + 1; if (*end == '^') end++; if (*end == ']') end++; while (*end && *end != ']') end++; if (*end) end++; }
    if (!conv) break;
    char one[64]; size_t n = (size_t)(end - spec); if (n > 50) break;
    memcpy(one, spec, n); one[n] = 0;
    // the host conversion with our own sizes: widths and suppression stay as written
    char host[80]; int k = 0; for (size_t i = 0; i < n; i++) { char ch = one[i]; if (ch == 'h' || ch == 'l' || ch == 'I' || ch == 'z' || ch == 'j' || (ch == '6' && one[i + 1] == '4' && i > 0 && one[i - 1] == 'I') || (ch == '4' && i > 1 && one[i - 1] == '6' && one[i - 2] == 'I')) continue; host[k++] = ch; }
    host[k] = 0;
    char fmt2[96]; snprintf(fmt2, sizeof fmt2, "%s%%n", host);
    int used = -1;
    if (conv == 'n') { if (!suppress) { u64 p = MP(va); va += PTR_SIZE; M32(p) = (u32)(in - start); } f = end; continue; }
    if (suppress) { if (strchr("diouxX", conv)) { long long v; snprintf(fmt2, sizeof fmt2, "%%lld%%n"); sscanf(in, fmt2, &v, &used); } else if (strchr("feEgGaA", conv)) { double v; sscanf(in, "%lf%n", &v, &used); } else { char tmp[1024]; snprintf(fmt2, sizeof fmt2, "%s%%n", host); sscanf(in, fmt2, tmp, &used); } if (used < 0) break; in += used; f = end; continue; }
    u64 p = MP(va); va += PTR_SIZE;
    if (strchr("di", conv)) { long long v; char h2[96]; snprintf(h2, sizeof h2, "%.*sll%c%%n", (int)(strlen(host) - 1), host, conv); if (sscanf(in, h2, &v, &used) < 1 || used < 0) break; if (size == 3) M64(p) = (u64)v; else if (size == 1) M16(p) = (u16)v; else if (size == 2) M8(p) = (u8)v; else M32(p) = (u32)v; }
    else if (strchr("ouxX", conv)) { unsigned long long v; char h2[96]; snprintf(h2, sizeof h2, "%.*sll%c%%n", (int)(strlen(host) - 1), host, conv); if (sscanf(in, h2, &v, &used) < 1 || used < 0) break; if (size == 3) M64(p) = v; else if (size == 1) M16(p) = (u16)v; else if (size == 2) M8(p) = (u8)v; else M32(p) = (u32)v; }
    else if (strchr("feEgGaA", conv)) { double v; if (sscanf(in, "%lf%n", &v, &used) < 1 || used < 0) break; if (size == 4) MF64(p) = v; else MF32(p) = (float)v; }
    else if (win && size != 1) {   // a wide string: read narrow, then its characters copied from the wide text
      char *tmp = malloc(strlen(in) + 2); int got = sscanf(in, fmt2, tmp, &used);
      if (got < 1 || used < 0) { free(tmp); break; }
      size_t len = conv == 'c' ? (size_t)(width ? width : 1) : strlen(tmp);
      size_t at = (size_t)(in - start) + (size_t)used - len;
      for (size_t i = 0; i < len; i++) M16(p + 2 * i) = win[at + i];
      if (conv != 'c') M16(p + 2 * len) = 0;
      free(tmp);
    }
    else { if (sscanf(in, fmt2, GSTR(p), &used) < 1 || used < 0) break; }
    in += used; assigned++; f = end;
  }
  *consumed = (int)(in - start);
  (void)c; return assigned;
}
IMP(user32, MessageBoxW) { char *t = rt_narrow(GWSTR(ARG(1))), *cap = ARG(2) ? rt_narrow(GWSTR(ARG(2))) : 0; rt_log("message box: %s%s%s", cap ? cap : "", cap ? ": " : "", t); free(t); free(cap); RET(1); }
IMP(user32, MessageBoxA) { rt_log("message box: %s", GSTR(ARG(1))); RET(1); }

// ---- the "C" locale, as the C++ runtime (msvcp140) asks for it ----
static u64 ctype_table; // 257 shorts: [0] for EOF, then 0..255
IMP(ucrtbase, __pctype_func) {
  if (!ctype_table) {
    u16 *t = calloc(257, 2);
    for (int ch = 0; ch < 128; ch++) {
      u16 v = 0;
      if (ch >= 'A' && ch <= 'Z') v |= 0x101; if (ch >= 'a' && ch <= 'z') v |= 0x102; if (ch >= '0' && ch <= '9') v |= 0x4;
      if (ch == ' ' || (ch >= 9 && ch <= 13)) v |= 0x8; if (ch < 32 || ch == 127) v |= 0x20; if (ch == ' ' || ch == 9) v |= 0x40;
      if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) v |= 0x80;
      if (ch > 32 && ch < 127 && !(v & 0x107)) v |= 0x10; // punctuation
      t[ch + 1] = v;
    }
    ctype_table = (uptr)(t + 1);
  }
  RET(ctype_table);
}
IMP(ucrtbase, ___lc_locale_name_func) { static u64 names; if (!names) names = (uptr)calloc(6, 8); RET(names); } // every category: NULL ("C")
IMP(ucrtbase, ___lc_codepage_func) { RET(0); }
IMP(ucrtbase, ___mb_cur_max_func) { RET(1); }
IMP(ucrtbase, _lock_locales) {}
IMP(ucrtbase, _unlock_locales) {}
// (stream, &base, &ptr, &count): the stream's buffer as the C++ runtime peeks at it. Ours has no buffer the
// app can see: an empty one, so basic_filebuf goes through fgetc / fputc / fread / fwrite.
IMP(ucrtbase, _get_stream_buffer_pointers) {
  static u64 cells; if (!cells) cells = (uptr)calloc(4, 8); // a null pointer and a zero count to point at
  if (ARG(1)) MP(ARG(1)) = cells; if (ARG(2)) MP(ARG(2)) = cells + 8; if (ARG(3)) MP(ARG(3)) = cells + 16;
  RET(0);
}
extern const char *rt_command_line;
IMP(ucrtbase, _get_wide_winmain_command_line) { // the command line after the program name, as WinMain gets it
  static u64 p; if (!p) { const char *s = rt_command_line; int q = 0; while (*s && (q || (*s != ' ' && *s != '\t'))) { if (*s == '"') q = !q; s++; } while (*s == ' ' || *s == '\t') s++; p = (uptr)rt_widen_guest(s); }
  RET(p);
}
IMP(ucrtbase, _get_narrow_winmain_command_line) { // the same, narrow
  static u64 p; if (!p) { const char *s = rt_command_line; int q = 0; while (*s && (q || (*s != ' ' && *s != '\t'))) { if (*s == '"') q = !q; s++; } while (*s == ' ' || *s == '\t') s++; p = (uptr)strdup(s); }
  RET(p);
}
// ---- a number as text, in a base of 2 to 36: digits, then small letters; a minus sign in base 10 only. In another base
// an int or a long is its 32 bits and an __int64 its 64. The _s forms (value, text, its size in characters, base)
// return 0, EINVAL without a text, a size or such a base, ERANGE when it does not fit (Microsoft's page
// says EINVAL there; Wine's tests, run on Windows, say ERANGE); the text is then empty. The
// others (value, text, base) return the text ----
static u32 number_text(char out[66], u64 v, u32 radix, int negative) {
  char t[66]; u32 n = 0, k = 0;
  if (radix < 2 || radix > 36) { out[0] = 0; return 0; }
  if (negative) { v = 0 - v; out[k++] = '-'; }
  do { t[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[v % radix]; v /= radix; } while (v);
  while (n) out[k++] = t[--n];
  out[k] = 0; return k;
}
static void put_chars(u64 to, const char *t, u32 n, int wide) { for (u32 i = 0; i < n; i++) if (wide) M16(to + 2 * i) = (u8)t[i]; else M8(to + i) = (u8)t[i]; }
// (text, base and size are the caller's to find: after a 64-bit value they are one place further on in a 32-bit app)
static void number_to(Cpu *c, u64 v, int negative, int wide, u64 to, u32 radix) {
  char t[66]; u32 n = number_text(t, v, radix, negative && radix == 10);
  put_chars(to, t, n + 1, wide); if (!n) crt_error(c, 22); RET(to);
}
static void number_to_s(Cpu *c, u64 v, int negative, int wide, u64 to, u64 size, u32 radix) {
  char t[66];
  if (!to || !size) { RET(crt_error(c, 22)); return; }
  u32 n = number_text(t, v, radix, negative && radix == 10), e = !n ? 22 : n >= size ? 34 : 0;
  put_chars(to, e ? "" : t, e ? 1 : n + 1, wide); RET(crt_error(c, e));
}
// (an int's bits in another base than 10: 32 of them)
#define INT_ARG(radix) ((u32)(radix) == 10 ? (u64)(s64)(s32)ARG(0) : (u64)(u32)ARG(0)), (s32)ARG(0) < 0
IMP(ucrtbase, _itoa) { number_to(c, INT_ARG(ARG(2)), 0, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _itoa_s) { number_to_s(c, INT_ARG(ARG(3)), 0, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _ltoa) { number_to(c, INT_ARG(ARG(2)), 0, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _ltoa_s) { number_to_s(c, INT_ARG(ARG(3)), 0, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _ultoa) { number_to(c, (u32)ARG(0), 0, 0, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _ultoa_s) { number_to_s(c, (u32)ARG(0), 0, 0, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _i64toa) { number_to(c, ARG64(0), (s64)ARG64(0) < 0, 0, AFTER64(1), (u32)AFTER64(2)); }
IMP(ucrtbase, _i64toa_s) { number_to_s(c, ARG64(0), (s64)ARG64(0) < 0, 0, AFTER64(1), AFTER64(2), (u32)AFTER64(3)); }
IMP(ucrtbase, _ui64toa) { number_to(c, ARG64(0), 0, 0, AFTER64(1), (u32)AFTER64(2)); }
IMP(ucrtbase, _ui64toa_s) { number_to_s(c, ARG64(0), 0, 0, AFTER64(1), AFTER64(2), (u32)AFTER64(3)); }
IMP(ucrtbase, _itow) { number_to(c, INT_ARG(ARG(2)), 1, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _itow_s) { number_to_s(c, INT_ARG(ARG(3)), 1, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _ltow) { number_to(c, INT_ARG(ARG(2)), 1, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _ltow_s) { number_to_s(c, INT_ARG(ARG(3)), 1, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _ultow) { number_to(c, (u32)ARG(0), 0, 1, ARG(1), (u32)ARG(2)); }
IMP(ucrtbase, _ultow_s) { number_to_s(c, (u32)ARG(0), 0, 1, ARG(1), ARG(2), (u32)ARG(3)); }
IMP(ucrtbase, _i64tow) { number_to(c, ARG64(0), (s64)ARG64(0) < 0, 1, AFTER64(1), (u32)AFTER64(2)); }
IMP(ucrtbase, _i64tow_s) { number_to_s(c, ARG64(0), (s64)ARG64(0) < 0, 1, AFTER64(1), AFTER64(2), (u32)AFTER64(3)); }
IMP(ucrtbase, _ui64tow) { number_to(c, ARG64(0), 0, 1, AFTER64(1), (u32)AFTER64(2)); }
IMP(ucrtbase, _ui64tow_s) { number_to_s(c, ARG64(0), 0, 1, AFTER64(1), AFTER64(2), (u32)AFTER64(3)); }
// (what was asked, file, line): an assertion of the app's own that failed. abort's end, with its text
IMP(ucrtbase, _wassert) { char *what = rt_narrow(GWSTR(ARG(0))), *file = rt_narrow(GWSTR(ARG(1))); rt_fatal("assertion failed: %s (%s:%u)", what, file, (u32)ARG(2)); }
IMP(ucrtbase, _atoi64) { RET64(strtoll(GSTR(ARG(0)), 0, 10)); }
// (text or 0, separators, &where): strtok with its place in the caller's hands; without separators or a place, or with
// neither a text nor a place to go on from, NULL and EINVAL
IMP(ucrtbase, strtok_s) {
  if (!ARG(2) || !ARG(1) || (!ARG(0) && !MP(ARG(2)))) { crt_error(c, 22); RET(0); return; }
  char *p = ARG(0) ? GSTR(ARG(0)) : GSTR(MP(ARG(2))); const char *sep = GSTR(ARG(1));
  p += strspn(p, sep); char *e = p + strcspn(p, sep);
  u64 token = *p ? (u64)(uptr)p : 0;
  if (*e) *e++ = 0;
  MP(ARG(2)) = (u64)(uptr)e; RET(token);
}
IMP(ucrtbase, wcstok_s) {   // the same on wide text
  if (!ARG(2) || !ARG(1) || (!ARG(0) && !MP(ARG(2)))) { crt_error(c, 22); RET(0); return; }
  wchar16 *p = ARG(0) ? GWSTR(ARG(0)) : GWSTR(MP(ARG(2))), *sep = GWSTR(ARG(1)), *e;
  #define IN_SEP(ch) ({ wchar16 *q_ = sep; while (*q_ && *q_ != (ch)) q_++; *q_ != 0; })
  while (*p && IN_SEP(*p)) p++;
  for (e = p; *e && !IN_SEP(*e);) e++;
  #undef IN_SEP
  u64 token = *p ? (u64)(uptr)p : 0;
  if (*e) *e++ = 0;
  MP(ARG(2)) = (u64)(uptr)e; RET(token);
}
IMP(ucrtbase, wcscmp) { const wchar16 *a = GWSTR(ARG(0)), *b = GWSTR(ARG(1)); while (*a && *a == *b) { a++; b++; } RET(*a == *b ? 0 : *a < *b ? (u64)-1 : 1); }
IMP(ucrtbase, wcscpy) { wchar16 *s = GWSTR(ARG(1)); memmove(GWSTR(ARG(0)), s, (rt_wcslen(s) + 1) * 2); RET(ARG(0)); }
IMP(ucrtbase, wcscat) { wchar16 *d = GWSTR(ARG(0)), *s = GWSTR(ARG(1)); memmove(d + rt_wcslen(d), s, (rt_wcslen(s) + 1) * 2); RET(ARG(0)); }
IMP(ucrtbase, wcsncpy) { wchar16 *d = GWSTR(ARG(0)), *s = GWSTR(ARG(1)); u64 n = ARG(2), i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; RET(ARG(0)); }
// (dst, its size, src, count) copied or put behind what is there: at most count characters and a zero; with _TRUNCATE
// (~0) what fits, and STRUNCATE (80) when that was not all
static void wide_n(Cpu *c, int append) {
  u64 size = ARG(1), n = ARG(3); wchar16 *d = GWSTR(ARG(0)), *s = GWSTR(ARG(2));
  if (!ARG(0) || !size) { RET(!n && !ARG(0) && !size ? 0 : crt_error(c, 22)); return; }
  u64 at = 0; if (append) while (at < size && d[at]) at++;
  if (at == size || (!ARG(2) && n)) { d[0] = 0; RET(crt_error(c, 22)); return; }
  u64 l = 0; if (n) while (l < n && s[l] && at + l < size) l++;
  if (at + l >= size) { if (n != GUEST_SIZE_MAX) { d[0] = 0; RET(crt_error(c, 34)); return; } l = size - 1 - at; memcpy(d + at, s, l * 2); d[at + l] = 0; RET(80); return; }
  memcpy(d + at, s, l * 2); d[at + l] = 0; RET(0);
}
IMP(ucrtbase, wcsncpy_s) { wide_n(c, 0); }
IMP(ucrtbase, wcsncat_s) { wide_n(c, 1); }
// (&characters written with the zero, dst, its size, src, count): mbstowcs with wcsncpy_s's rules; without a dst, the
// characters it takes
IMP(ucrtbase, mbstowcs_s) {
  u64 done = ARG(0), to = ARG(1), size = ARG(2), n = ARG(4), l = 0; const u8 *s = (const u8 *)GSTR(ARG(3));
  if (done) MP(done) = 0;
  if ((!to) != (!size) || !ARG(3)) { if (to && size) M16(to) = 0; RET(crt_error(c, 22)); return; }
  while (s[l] && (!to || (l < n && l < size))) l++;
  int cut = to && l >= size;
  if (cut) { if (n != GUEST_SIZE_MAX) { M16(to) = 0; RET(crt_error(c, 34)); return; } l = size - 1; }
  if (to) { for (u64 i = 0; i < l; i++) M16(to + 2 * i) = s[i]; M16(to + 2 * l) = 0; }
  if (done) MP(done) = l + 1;
  RET(cut ? 80 : 0);
}
// struct __timeb64: seconds since 1970, then as 16 bits the milliseconds, minutes west of UTC, daylight saving time
static void ftime_to(u64 at) { u64 us = rt_now_us(); int summer; rt_zone_bias((s64)(us / 1000000), &summer); M64(at) = us / 1000000; M16(at + 8) = (u16)(us / 1000 % 1000); M16(at + 10) = (u16)rt_zone_standard(); M16(at + 12) = (u16)summer; }
IMP(ucrtbase, _ftime64) { if (ARG(0)) ftime_to(ARG(0)); else crt_error(c, 22); RET(0); }
IMP(ucrtbase, _ftime64_s) { if (ARG(0)) ftime_to(ARG(0)); RET(ARG(0) ? 0 : crt_error(c, 22)); }
static u32 lower_ascii(u32 x) { return x >= 'A' && x <= 'Z' ? x + 32 : x; }   // (the "C" locale's letters)
static void wide_icmp(Cpu *c) { const wchar16 *a = GWSTR(ARG(0)), *b = GWSTR(ARG(1)); while (*a && lower_ascii(*a) == lower_ascii(*b)) { a++; b++; } RET((s64)lower_ascii(*a) - (s64)lower_ascii(*b)); }
IMP(ucrtbase, _wcsnicmp) {   // (a, b, count)
  const wchar16 *a = GWSTR(ARG(0)), *b = GWSTR(ARG(1)); u64 n = ARG(2);
  for (; n; n--, a++, b++) { int d = (int)lower_ascii(*a) - (int)lower_ascii(*b); if (d || !*a) { RET((s64)d); return; } }
  RET(0);
}
IMP(ucrtbase, _wcsupr) { for (wchar16 *s = GWSTR(ARG(0)); *s; s++) if (*s >= 'a' && *s <= 'z') *s -= 32; RET(ARG(0)); }
IMP(ucrtbase, _wcsicmp) { wide_icmp(c); }
IMP(ucrtbase, _wcsicoll) { wide_icmp(c); }
IMP(ucrtbase, wcscat_s) { // (dst, size, src)
  wchar16 *d = GWSTR(ARG(0)), *s = GWSTR(ARG(2)); u64 n = ARG(1), l = rt_wcslen(d), k = rt_wcslen(s);
  if (!ARG(0) || !ARG(2) || l + k + 1 > n) { if (ARG(0) && n) d[0] = 0; RET(34); return; } // ERANGE
  memcpy(d + l, s, (k + 1) * 2); RET(0);
}
IMP(ucrtbase, wcscpy_s) { wchar16 *d = GWSTR(ARG(0)), *s = GWSTR(ARG(2)); u64 n = ARG(1), k = rt_wcslen(s); if (!ARG(0) || !ARG(2) || k + 1 > n) { if (ARG(0) && n) d[0] = 0; RET(34); return; } memcpy(d, s, (k + 1) * 2); RET(0); }
IMP(ucrtbase, strcpy_s) { char *d = GSTR(ARG(0)); const char *s = GSTR(ARG(2)); u64 n = ARG(1), k = strlen(s); if (!ARG(0) || !ARG(2) || k + 1 > n) { if (ARG(0) && n) d[0] = 0; RET(34); return; } memcpy(d, s, k + 1); RET(0); }
IMP(ucrtbase, strcat_s) { char *d = GSTR(ARG(0)); const char *s = GSTR(ARG(2)); u64 n = ARG(1), l = strlen(d), k = strlen(s); if (!ARG(0) || !ARG(2) || l + k + 1 > n) { if (ARG(0) && n) d[0] = 0; RET(34); return; } memcpy(d + l, s, k + 1); RET(0); }
// _wsplitpath_s(path, drive, n, dir, n, name, n, ext, n) and _wmakepath_s(out, n, drive, dir, name, ext)
static int wput(u64 dst, u64 cap, const wchar16 *s, size_t len) { if (!dst) return 0; if (len + 1 > cap) { if (cap) M16(dst) = 0; return 34; } for (size_t i = 0; i < len; i++) M16(dst + 2 * i) = s[i]; M16(dst + 2 * len) = 0; return 0; }
IMP(ucrtbase, _wsplitpath_s) {
  const wchar16 *p = GWSTR(ARG(0)); size_t n = rt_wcslen(p), at = 0;
  size_t drive = n >= 2 && p[1] == ':' ? 2 : 0, last = drive, dot = n;
  for (size_t i = drive; i < n; i++) if (p[i] == '\\' || p[i] == '/') last = i + 1;
  for (size_t i = n; i > last; i--) if (p[i - 1] == '.') { dot = i - 1; break; }
  int e = wput(ARG(1), ARG(2), p, drive) | wput(ARG(3), ARG(4), p + drive, last - drive)
        | wput(ARG(5), ARG(6), p + last, dot - last) | wput(ARG(7), ARG(8), p + dot, n - dot);
  (void)at; RET(e ? 34 : 0);
}
IMP(ucrtbase, _wmakepath_s) {
  u64 out = ARG(0), cap = ARG(1); u64 parts[4] = {ARG(2), ARG(3), ARG(4), ARG(5)};
  wchar16 buf[1024]; size_t k = 0;
  for (int i = 0; i < 4; i++) {
    if (!parts[i]) continue; const wchar16 *s = GWSTR(parts[i]); size_t l = rt_wcslen(s); if (!l) continue;
    if (i == 3 && s[0] != '.' && k < 1023) buf[k++] = '.';
    for (size_t j = 0; j < l && k < 1023; j++) buf[k++] = s[j];
    if (i == 1 && buf[k - 1] != '\\' && buf[k - 1] != '/' && k < 1023) buf[k++] = '\\';
    if (i == 0 && l == 1 && k < 1023) buf[k++] = ':';
  }
  RET(wput(out, cap, buf, k));
}

// ---- floating-point classes: _dclass / _fdclass / _ldclass (long double is double on Windows) ----
// FP_INFINITE 1, FP_NAN 2, FP_NORMAL -1, FP_SUBNORMAL -2, FP_ZERO 0 (Microsoft's values, as a short)
static s16 fp_class(int k) { return k == FP_INFINITE ? 1 : k == FP_NAN ? 2 : k == FP_NORMAL ? -1 : k == FP_SUBNORMAL ? -2 : 0; }
IMP(ucrtbase, _dclass) { RET((u16)fp_class(fpclassify(DA(0)))); }
IMP(ucrtbase, _ldclass) { RET((u16)fp_class(fpclassify(DA(0)))); }
IMP(ucrtbase, _fdclass) { RET((u16)fp_class(fpclassify(FA(0)))); }
// _dtest(double *): the same classes, of the double it points to
IMP(ucrtbase, _dtest) { double v; memcpy(&v, (void *)GP(ARG(0)), 8); RET((u16)fp_class(fpclassify(v))); }
// _dsign(x): nonzero (the sign bit in the top word, 0x8000) when x is negative, -0 and negative NaNs too
IMP(ucrtbase, _dsign) { RET(signbit(DA(0)) ? 0x8000 : 0); }
// the same two for a float
IMP(ucrtbase, _fdtest) { float v; memcpy(&v, (void *)GP(ARG(0)), 4); RET((u16)fp_class(fpclassify(v))); }
IMP(ucrtbase, _fdsign) { RET(signbit(FA(0)) ? 0x8000 : 0); }
IMP(ucrtbase, _finite) { RET(isfinite(DA(0)) ? 1 : 0); }
IMP(ucrtbase, _isnan) { RET(isnan(DA(0)) ? 1 : 0); }
#if PTR_SIZE == 8   // (the 32-bit base has its own: rt/windows-x86/msvcrt32.c)
IMP(ucrtbase, _fpclass) { // _FPCLASS_*: SNAN 1, QNAN 2, NINF 4, NN 8, ND 0x10, NZ 0x20, PZ 0x40, PD 0x80, PN 0x100, PINF 0x200
  double v = DA(0); u64 b; memcpy(&b, &v, 8); int neg = (int)(b >> 63);
  RET(isnan(v) ? (b & (1ull << 51) ? 2 : 1) : isinf(v) ? (neg ? 4 : 0x200) : v == 0 ? (neg ? 0x20 : 0x40) : fpclassify(v) == FP_SUBNORMAL ? (neg ? 0x10 : 0x80) : neg ? 8 : 0x100);
}
IMP(ucrtbase, _clearfp) { u32 s = c->mxcsr & 0x3F; c->mxcsr &= ~0x3Fu;   // MXCSR's exception flags, in float.h's bits
  RET((s & 1 ? 0x10 : 0) | (s & 2 ? 0x80000 : 0) | (s & 4 ? 0x08 : 0) | (s & 8 ? 0x04 : 0) | (s & 16 ? 0x02 : 0) | (s & 32 ? 0x01 : 0)); }
#endif
IMP(ucrtbase, abs) { RET((u32)((s32)ARG(0) < 0 ? -(u32)ARG(0) : (u32)ARG(0))); }

// ---- rand_s, and advapi32's random bytes (rt/windows/crypt.c): the app's random numbers never come from the host,
// so that a run can be repeated and set against Wine's (docs/spec/platforms/windows.md: not for secrets). SW_RANDOM gives the first values (hex, separated by commas: the ones Wine's log shows an app got,
// docs/desire.md); after them, a generator seeded by SW_SEED (decimal or 0x hex, default 1). ----
static pthread_mutex_t rand_lock = PTHREAD_MUTEX_INITIALIZER;
u32 rt_random32(void) {
  static int ready; static u32 given[64], ngiven, next_given; static u64 state;
  pthread_mutex_lock(&rand_lock);
  if (!ready) {
    ready = 1;
    const char *e = getenv("SW_RANDOM");
    for (const char *p = e; p && *p && ngiven < 64;) { char *end; unsigned long v = strtoul(p, &end, 16); if (end == p) break; given[ngiven++] = (u32)v; p = *end ? end + 1 : end; }
    const char *s = getenv("SW_SEED"); state = s ? strtoull(s, 0, 0) : 1;
    if (ngiven) rt_log("rand_s: the first %u values from SW_RANDOM", ngiven);
  }
  u32 v;
  if (next_given < ngiven) v = given[next_given++];
  else { state += 0x9e3779b97f4a7c15ull; u64 z = state; z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull; z = (z ^ (z >> 27)) * 0x94d049bb133111ebull; v = (u32)((z ^ (z >> 31)) >> 32); }
  pthread_mutex_unlock(&rand_lock);
  return v;
}
IMP(ucrtbase, rand_s) { if (!ARG(0)) { RET(22); return; } M32(ARG(0)) = rt_random32(); RET(0); } // EINVAL without a pointer

// ---- the rest of what Microsoft's msvcp140 and an app's start-up reach ----
IMP(ucrtbase, _register_thread_local_exe_atexit_callback) {} // thread-local destructors at exit: there is one thread, and the process ends
IMP(ucrtbase, _c_exit) {}
IMP(ucrtbase, _seh_filter_dll) { RET(0); } // EXCEPTION_CONTINUE_SEARCH
IMP(ucrtbase, _set_new_handler) { RET(0); }
IMP(ucrtbase, _callnewh) { RET(0); } // no new handler: operator new fails
IMP(ucrtbase, _invoke_watson) { rt_fatal("_invoke_watson: the C runtime found an invalid parameter (called from 0x%llx)", (unsigned long long)MP(R[RSP])); }
IMP(ucrtbase, ___lc_collate_cp_func) { RET(GUEST_BITS == 32 ? 1252 : 65001); }
IMP(ucrtbase, atol) { RET((u64)(s64)(s32)atol(GSTR(ARG(0)))); }
IMP(ucrtbase, strtold) { const char *s = GSTR(ARG(0)); char *e; double v = strtod(s, &e); if (ARG(1)) MP(ARG(1)) = ARG(0) + (u64)(e - s); DRET(v); }   // (a long double is a double on Windows)
IMP(ucrtbase, strtof) { const char *s = GSTR(ARG(0)); char *e; float v = strtof(s, &e); if (ARG(1)) MP(ARG(1)) = ARG(0) + (u64)(e - s); FRET(v); }
IMP(ucrtbase, btowc) { s32 ch = (s32)ARG(0); RET(ch < 0 || ch > 255 ? 0xffff : (u16)ch); }
IMP(ucrtbase, wctob) { u16 ch = (u16)ARG(0); RET(ch > 255 ? (u32)-1 : ch < 128 ? ch : (u32)(s32)(signed char)ch); }   // EOF; a char's value, which is signed
IMP(ucrtbase, strcspn) { RET(strcspn(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(ucrtbase, __strncnt) { const char *s = GSTR(ARG(0)); u64 n = ARG(1), i = 0; while (i < n && s[i]) i++; RET(i); }
IMP(ucrtbase, wcsncmp) { const wchar16 *a = GWSTR(ARG(0)), *b = GWSTR(ARG(1)); u64 n = ARG(2); for (u64 i = 0; i < n; i++) { if (a[i] != b[i]) { RET(a[i] < b[i] ? (u64)-1 : 1); return; } if (!a[i]) break; } RET(0); }
IMP(ucrtbase, _wcsdup) { if (!ARG(0)) { RET(0); return; } u64 n = (rt_wcslen(GWSTR(ARG(0))) + 1) * 2; void *p = malloc(n); if (p) memcpy(p, GWSTR(ARG(0)), n); RET((uptr)p); }
// the C99 names of msvcrt's _strtoi64 and _strtoui64; a locale object that is never looked into (the "C" locale's
// functions below ignore it); setjmp as msvcrt's (rt/msvcrt.c)
IMP(ucrtbase, strtoll) { char *e; long long v = strtoll(GSTR(ARG(0)), &e, (int)ARG(2)); if (ARG(1)) MP(ARG(1)) = ARG(0) + (u64)(e - GSTR(ARG(0))); RET64(v); }
IMP(ucrtbase, strtoull) { char *e; unsigned long long v = strtoull(GSTR(ARG(0)), &e, (int)ARG(2)); if (ARG(1)) MP(ARG(1)) = ARG(0) + (u64)(e - GSTR(ARG(0))); RET64(v); }
IMP(ucrtbase, _create_locale) { RET((uptr)calloc(1, 64)); }
IMP(ucrtbase, _free_locale) { if (ARG(0)) free((void *)GP(ARG(0))); }
IMP(ucrtbase, _mbtowc_l) { if (!ARG(1)) { RET(0); return; } if (!ARG(2)) { RET((u64)-1); return; } u8 b = M8(ARG(1)); if (ARG(0)) M16(ARG(0)) = b; RET(b ? 1 : 0); }
#if GUEST_BITS == 64
void rt_save_jmp(Cpu *c, u64 b);   // rt/msvcrt.c
IMP(ucrtbase, __intrinsic_setjmp) { rt_save_jmp(c, ARG(0)); RET(0); }   // (jmp_buf, frame)
#else
IMP(ucrtbase, __intrinsic_setjmp) { RET(0); }
#endif

// ---- what an Unreal Engine 5 program asks for besides (tests/run.sh unreal64) ----
// the texts of errno, as Microsoft lists them (_sys_errlist): the host's numbers are not Windows'
static const char *const error_texts[] = {
  "No error", "Operation not permitted", "No such file or directory", "No such process", "Interrupted function call", "Input/output error",
  "No such device or address", "Arg list too long", "Exec format error", "Bad file descriptor", "No child processes", "Resource temporarily unavailable",
  "Not enough space", "Permission denied", "Bad address", "Unknown error", "Resource device", "File exists", "Improper link", "No such device",
  "Not a directory", "Is a directory", "Invalid argument", "Too many open files in system", "Too many open files", "Inappropriate I/O control operation",
  "Unknown error", "File too large", "No space left on device", "Invalid seek", "Read-only file system", "Too many links", "Broken pipe", "Domain error",
  "Result too large", "Unknown error", "Resource deadlock avoided", "Unknown error", "Filename too long", "No locks available",
  "Function not implemented", "Directory not empty", "Illegal byte sequence", "Unknown error",
};
enum { ERROR_TEXTS = sizeof error_texts / sizeof error_texts[0] };   // the last one is every other number's
const char *rt_errno_text(s32 e) { return error_texts[e >= 0 && e < ERROR_TEXTS ? e : ERROR_TEXTS - 1]; }
// (buffer, size, number): cut to the room there is; EINVAL without any
IMP(ucrtbase, strerror_s) {
  if (!ARG(0) || !ARG(1)) { RET(crt_error(c, 22)); return; }
  const char *t = rt_errno_text((s32)ARG(2)); u64 n = strlen(t); if (n > ARG(1) - 1) n = ARG(1) - 1;
  memcpy(GSTR(ARG(0)), t, n); GSTR(ARG(0))[n] = 0; RET(0);
}
IMP(ucrtbase, __sys_nerr) { static u64 at; if (!at) { u64 p = (uptr)calloc(1, 8); M32(p) = ERROR_TEXTS - 1; at = p; } RET(at); }
IMP(ucrtbase, __sys_errlist) {
  static u64 at; if (!at) { u64 p = (uptr)calloc(ERROR_TEXTS, PTR_SIZE); for (int i = 0; i < ERROR_TEXTS; i++) MP(p + (u64)i * PTR_SIZE) = (uptr)error_texts[i]; at = p; }
  RET(at);
}
void imp_kernel32_GetCurrentProcessId(Cpu *);
IMP(ucrtbase, _getpid) { imp_kernel32_GetCurrentProcessId(c); }
// (&length, buffer, size, name): no variables are set, as getenv says: a length of 0 and an empty text
IMP(ucrtbase, getenv_s) { if (!ARG(0) || (!ARG(1) && ARG(2))) { RET(crt_error(c, 22)); return; } MP(ARG(0)) = 0; if (ARG(1) && ARG(2)) M8(ARG(1)) = 0; RET(0); }
IMP(ucrtbase, _cputs) { const char *s = GSTR(ARG(0)); rt_file_write(1, s, (u32)strlen(s)); RET(0); }   // (the console is standard output here)
