// SPDX-License-Identifier: GPL-2.0-or-later
// msvcrt.dll and shell32's CommandLineToArgvW for lifted apps; also the process's exit and the virtual CPU's
// identity. Guest pointers are runtime pointers in wasm32, so most string functions call wasi-libc directly.
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include "rt.h"
#include "vfs.h"

u64 rt_create_thread(Cpu *c, u64 stack, u64 start, u64 param, int suspended, u32 *tid);
const char *rt_command_line = "title.exe";

// ---- strings ----
size_t rt_wcslen(const wchar16 *s) { size_t n = 0; while (s[n]) n++; return n; }
char *rt_narrow(const wchar16 *s) {
  size_t n = rt_wcslen(s); char *o = malloc(n * 3 + 1), *p = o;
  for (size_t i = 0; i < n; i++) {
    u32 cp = s[i];
    if (cp < 0x80) *p++ = (char)cp;
    else if (cp < 0x800) { *p++ = 0xC0 | cp >> 6; *p++ = 0x80 | (cp & 0x3F); }
    else { *p++ = 0xE0 | cp >> 12; *p++ = 0x80 | ((cp >> 6) & 0x3F); *p++ = 0x80 | (cp & 0x3F); }
  }
  *p = 0; return o;
}
wchar16 *rt_widen_guest(const char *s) {
  size_t n = strlen(s); wchar16 *o = malloc((n + 1) * 2);
  for (size_t i = 0; i <= n; i++) o[i] = (u8)s[i];
  return o;
}
// The next code point, as Windows reads UTF-8: a sequence that is broken off is one U+FFFD, for its lead byte and what is
// right after it; a byte that can start none is one too. Nothing after them is lost
u32 rt_utf8_next(const u8 *s, s64 n, s64 *at) {
  s64 i = *at; u32 b = s[i++]; *at = i;
  if (b < 0x80) return b;
  if (b < 0xC2 || b > 0xF4) return 0xFFFD;
  int more = b >= 0xF0 ? 3 : b >= 0xE0 ? 2 : 1; u32 cp = b & (0x3F >> more);
  u8 lo = b == 0xE0 ? 0xA0 : b == 0xF0 ? 0x90 : 0x80, hi = b == 0xED ? 0x9F : b == 0xF4 ? 0x8F : 0xBF;   // (no longer form, no surrogate, none past U+10FFFF)
  for (; more; more--, lo = 0x80, hi = 0xBF) {
    if (i >= n || s[i] < lo || s[i] > hi) { *at = i + (i < n && (s[i] & 0xC0) == 0x80); return 0xFFFD; }   // (a second byte that makes one of these goes with the lead)
    cp = cp << 6 | (s[i++] & 0x3F);
  }
  *at = i; return cp;
}
// The next code point of the A functions' text and of names: UTF-8, half of a surrogate pair as rt_narrow writes it, and
// a byte that starts no sequence (old text, a name an ANSI program gave as bytes) as a letter by itself
u32 rt_text_next(const u8 *s, s64 n, s64 *at) {
  s64 i = *at; u32 cp = rt_utf8_next(s, n, at), b = s[i];
  if (cp != 0xFFFD || (b == 0xEF && *at == i + 3)) return cp;   // (EF BF BD is U+FFFD itself)
  if (b == 0xED && n - i > 2 && (s[i + 1] & 0xE0) == 0xA0 && (s[i + 2] & 0xC0) == 0x80) { *at = i + 3; return 0xD000 | (s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F); }
  *at = i + 1; return b;
}
// The other way from rt_narrow: UTF-8 as UTF-16 (a name of the file system's, which rt_narrow made of what a W
// function was given: one unit for each sequence of up to three bytes, a pair for four). A byte that starts no
// sequence (a name an ANSI program gave as bytes) is a unit by itself. Into `out`, at most `cap` units with the zero
// that ends it; how many units the text is, without the zero
size_t rt_widen(const char *s, wchar16 *out, size_t cap) {
  const u8 *p = (const u8 *)s; size_t n = 0;
#define UNIT(u) do { if (n + 1 < cap) out[n] = (wchar16)(u); n++; } while (0)
  for (s64 i = 0; p[i];) {   // (a zero ends a sequence too)
    u32 cp = rt_text_next(p, INT64_MAX, &i);
    if (cp >= 0x10000) { UNIT(0xD800 + ((cp - 0x10000) >> 10)); UNIT(0xDC00 + ((cp - 0x10000) & 0x3FF)); } else UNIT(cp);
  }
#undef UNIT
  if (cap) out[n < cap ? n : cap - 1] = 0;
  return n;
}

// ---- files ----
int rt_file_write(int fd, const void *p, u32 n) { u32 done = 0; while (done < n) { ssize_t k = write(fd, (const char *)p + done, n - done); if (k <= 0) return done ? (int)done : -1; done += (u32)k; } return (int)done; }
int rt_file_read(int fd, void *p, u32 n) { ssize_t k = read(fd, p, n); return (int)k; }

// FILE*: a 48-byte guest block whose address maps to one of these
typedef struct { u64 g; int fd, eof, err, unget; VFile *vf; int append, text; } Stream;
static Stream streams[256];
static u64 iob;
#define FILE_BYTES (PTR_SIZE == 4 ? 32ull : 48ull)   // sizeof(FILE): what &_iob[n] steps by
static pthread_mutex_t stream_lock = PTHREAD_MUTEX_INITIALIZER;
static Stream *stream(u64 g) { for (int i = 0; i < 256; i++) if (streams[i].g == g && g) return &streams[i]; return 0; }
static u64 stream_new(int fd) {
  pthread_mutex_lock(&stream_lock);
  for (int i = 3; i < 256; i++) if (!streams[i].g) { streams[i] = (Stream){(uptr)calloc(1, 48), fd, 0, 0, -1, 0, 0}; pthread_mutex_unlock(&stream_lock); return streams[i].g; }
  pthread_mutex_unlock(&stream_lock);
  return 0;
}
// ---- descriptors: 0 to 2 are the host's standard ones until _dup2 makes one a file; from 3 up, each a file of the
// app's file system (_open, and each stream fopen opens). Descriptors that _dup2 made share their file and its
// position, and the file is closed when no descriptor and no stream holds it ----
enum { MAX_FDS = 256 };
static VFile *fds[MAX_FDS]; static u8 fd_append[MAX_FDS], fd_text[MAX_FDS];
static pthread_mutex_t fd_lock = PTHREAD_MUTEX_INITIALIZER;
static VFile *fd_file(s64 fd) { return fd >= 0 && fd < MAX_FDS ? fds[fd] : 0; }
VFile *rt_msvcrt_file(int fd) { return fd_file(fd); }   // (for rt/windows-x86/msvcrt32.c)
// a new descriptor for f, or -1 when all are taken
static int fd_new(VFile *f, int append, int text) {
  pthread_mutex_lock(&fd_lock);
  int fd = 3; while (fd < MAX_FDS && fds[fd]) fd++;
  if (fd < MAX_FDS) { fds[fd] = f; fd_append[fd] = (u8)append; fd_text[fd] = (u8)text; } else fd = -1;
  pthread_mutex_unlock(&fd_lock);
  return fd;
}
// f closed, when no descriptor and no stream holds it any more
static void vf_release(VFile *f) {
  if (!f) return;
  int held = 0;
  pthread_mutex_lock(&fd_lock); for (int i = 0; i < MAX_FDS && !held; i++) held = fds[i] == f; pthread_mutex_unlock(&fd_lock);
  pthread_mutex_lock(&stream_lock); for (int i = 0; i < 256 && !held; i++) held = streams[i].g && streams[i].vf == f; pthread_mutex_unlock(&stream_lock);
  if (!held) vfs_close(f);
}
// A descriptor of a file is in text mode (_O_TEXT; fopen without "b") or binary; the host's standard ones are left alone.
// In text mode a line feed is written as CR LF, CR LF is read as a line feed, and Ctrl-Z (26) read is the end, as
// documented (Microsoft, of fopen and _open). A position is the file's. UTF-16 (ccs=, _O_U16TEXT, _O_WTEXT) is not
// translated: its bytes are given as they are
static int file_write(VFile *f, int append, int text, const void *p, u32 n) {
  if (append) *vfs_pos(f) = vfs_size(f);
  const u8 *b = p; u32 lines = 0;
  if (text) for (const u8 *q = b; (q = memchr(q, '\n', n - (u32)(q - b))); q++) lines++;
  if (!lines) return (int)vfs_write(f, p, n);
  // (translated first and written in one piece: two threads' lines do not mix)
  u8 few[512], *to = n + lines <= sizeof few ? few : malloc((size_t)n + lines), *o = to; if (!to) return -1;
  for (u32 i = 0; i < n; i++) { if (b[i] == '\n') *o++ = '\r'; *o++ = b[i]; }
  s64 put = vfs_write(f, to, (u64)(o - to)); if (to != few) free(to);
  return put == o - to ? (int)n : -1;
}
// `n` bytes read from f to p, translated in place: how many are left, *raw how many of the file's they were (a Ctrl-Z
// and what comes after it are not), from[k] where the k-th was
static u32 text_in(VFile *f, u8 *p, u32 n, u32 *raw, u16 *from) {
  u32 k = 0, i = 0;
  for (; i < n && p[i] != 26; i++) {
    if (p[i] == '\r') {
      u8 next = 0; if (i + 1 < n) next = p[i + 1]; else if (vfs_read(f, &next, 1) == 1) --*vfs_pos(f);
      if (next == '\n') continue;
    }
    if (from) from[k] = (u16)i;
    p[k++] = p[i];
  }
  *raw = i; return k;
}
static int file_read(VFile *f, int text, void *p, u32 n) {
  if (!text) return (int)vfs_read(f, p, n);
  for (;;) { // (a CR alone at the end of what was read leaves nothing: once more)
    s64 k = vfs_read(f, p, n); if (k <= 0) return (int)k;
    u32 raw, got = text_in(f, p, (u32)k, &raw, 0);
    if (raw < k) *vfs_pos(f) -= (u64)k - raw;
    if (got || raw < k) return (int)got;
  }
}
// a write to a descriptor: its file, or the host's standard descriptor
static int fd_write(int fd, const void *p, u32 n) { VFile *f = fd_file(fd); return f ? file_write(f, fd_append[fd], fd_text[fd], p, n) : rt_file_write(fd, p, n); }
static int fd_read(int fd, void *p, u32 n) { VFile *f = fd_file(fd); return f ? file_read(f, fd_text[fd], p, n) : rt_file_read(fd, p, n); }
// a stream is a file of the app's file system, or a descriptor (the standard ones). Its mode is its descriptor's, its own
// when there was no descriptor left for it
static int stream_text(Stream *s) { return s->vf && (fd_file(s->fd) == s->vf ? fd_text[s->fd] : s->text); }
static int stream_binary(Stream *s) { return s->vf ? !stream_text(s) : fd_file(s->fd) && !fd_text[s->fd]; }   // (a standard one that _dup2 made a file too)
static int swrite(Stream *s, const void *p, u32 n) { return s->vf ? file_write(s->vf, s->append, stream_text(s), p, n) : fd_write(s->fd, p, n); }
static int sread(Stream *s, void *p, u32 n) { return s->vf ? file_read(s->vf, stream_text(s), p, n) : fd_read(s->fd, p, n); }
static int sputc(Stream *s, int ch) { u8 b = (u8)ch; return swrite(s, &b, 1) == 1 ? (u8)ch : -1; }
static int sgetc(Stream *s) {
  if (s->unget >= 0) { int v = s->unget; s->unget = -1; return v; }
  u8 b; if (sread(s, &b, 1) != 1) { s->eof = 1; return -1; }
  return b;
}
static u64 data_fmode;
u32 rt_ucrt_fmode(void);   // rt/ucrt.c
// text mode or not where neither is asked for: what _fmode says (_O_BINARY 0x8000; text when it was never set)
static int text_default(void) { return !((rt_ucrt_fmode() | (data_fmode ? M32(data_fmode) : 0)) & 0x8000); }
static int text_flags(u32 fl, int other) { return fl & (0x8000 | 0x10000 | 0x20000) ? 0 : fl & (0x4000 | 0x40000) ? 1 : other; }   // _O_BINARY, _O_WTEXT, _O_U16TEXT; _O_TEXT, _O_U8TEXT
static int text_mode(const char *mode) { // "rt", "w+b", "r, ccs=UTF-8": what the letters before a comma say, then the encoding
  const char *ccs = strchr(mode, ','); size_t n = ccs ? (size_t)(ccs - mode) : strlen(mode);
  for (; ccs && *ccs; ccs++) if (!strncasecmp(ccs, "utf-16", 6) || !strncasecmp(ccs, "unicode", 7)) return 0; else if (!strncasecmp(ccs, "utf-8", 5)) return !memchr(mode, 'b', n);
  return !memchr(mode, 'b', n) && (memchr(mode, 't', n) || text_default());
}
static u64 stream_open(Cpu *c, const char *name, const char *mode) {
  int plus = strchr(mode, '+') != 0; u32 access = 0x80000000u, disp = 3;
  if (mode[0] == 'w') { access = 0x40000000u | (plus ? 0x80000000u : 0); disp = 2; }
  else if (mode[0] == 'a') { access = 0x40000000u | (plus ? 0x80000000u : 0); disp = 4; }
  else if (plus) access |= 0x40000000u;
  u32 e; VFile *f = vfs_open(name, access, disp, &e);
  if (!f || vfs_is_dir(f)) { if (f) vfs_close(f); M32(THREAD(c)->teb + TEB_ERRNO) = e == 2 || e == 3 ? 2 : 13; return 0; }
  u64 g = stream_new(-1); Stream *s = stream(g); if (!s) { vfs_close(f); M32(THREAD(c)->teb + TEB_ERRNO) = 24; return 0; }   // EMFILE
  s->vf = f; s->append = mode[0] == 'a'; s->text = text_mode(mode); s->fd = fd_new(f, s->append, s->text);
  return g;
}

// ---- sorting with the app's comparison (both widths: rt_guest_call makes the call as the guest's convention has it) ----
// Each comparison is a call into the app, so the sort is chosen for few of them: binary insertion below 16 items, a
// quicksort (the median of three) above, a heap sort where its partitions go badly (introsort). Every comparison is
// between two items in the app's array, as with Microsoft's qsort: a comparison may look at where its items are.
typedef struct { Cpu *c; u64 base, size, cmp; void (*at)(Cpu *); u8 tmp[256]; } Sort;
static int compare(Sort *s, u64 i, u64 j) { return (s32)rt_guest_call_at(s->c, s->cmp, s->at, s->base + i * s->size, s->base + j * s->size, 0, 0); }
static void swap_items(Sort *s, u64 i, u64 j) { u8 *a = (u8 *)GP(s->base + i * s->size), *b = (u8 *)GP(s->base + j * s->size); for (u64 k = 0; k < s->size; k++) { u8 t = a[k]; a[k] = b[k]; b[k] = t; } }
static void heap_down(Sort *s, u64 lo, u64 root, u64 n) {   // the heap [lo, lo + n)
  for (;;) { u64 l = 2 * root + 1, m = root; if (l < n && compare(s, lo + l, lo + m) > 0) m = l; if (l + 1 < n && compare(s, lo + l + 1, lo + m) > 0) m = l + 1; if (m == root) return; swap_items(s, lo + root, lo + m); root = m; }
}
static void heap_sort(Sort *s, u64 lo, u64 n) {
  for (u64 i = n / 2; i-- > 0;) heap_down(s, lo, i, n);
  for (u64 e = n - 1; e > 0; e--) { swap_items(s, lo, lo + e); heap_down(s, lo, 0, e); }
}
static void insertion_sort(Sort *s, u64 lo, u64 hi) {   // [lo, hi): item i goes after the items before it that are not greater
  for (u64 i = lo + 1; i < hi; i++) {
    u64 a = lo, b = i;
    while (a < b) { u64 m = a + (b - a) / 2; if (compare(s, i, m) < 0) b = m; else a = m + 1; }
    if (a == i) continue;
    u8 *at = (u8 *)GP(s->base + a * s->size), *it = (u8 *)GP(s->base + i * s->size);
    if (s->size <= sizeof s->tmp) { memcpy(s->tmp, it, s->size); memmove(at + s->size, at, (i - a) * s->size); memcpy(at, s->tmp, s->size); }
    else for (u64 k = i; k > a; k--) swap_items(s, k, k - 1);
  }
}
static void quick_sort(Sort *s, u64 lo, u64 hi, int depth) {   // [lo, hi)
  while (hi - lo > 16) {
    if (depth-- == 0) { heap_sort(s, lo, hi - lo); return; }
    u64 mid = lo + (hi - lo) / 2, last = hi - 1;   // the median of three goes to lo: the pivot
    if (compare(s, mid, lo) < 0) swap_items(s, mid, lo);
    if (compare(s, last, mid) < 0) { swap_items(s, last, mid); if (compare(s, mid, lo) < 0) swap_items(s, mid, lo); }
    swap_items(s, lo, mid);
    u64 i = lo, j = hi;   // items equal to the pivot stop both scans: many equal items still split evenly
    for (;;) {
      do i++; while (i < hi && compare(s, i, lo) < 0);
      do j--; while (j > lo && compare(s, j, lo) > 0);
      if (i >= j) break;
      swap_items(s, i, j);
    }
    swap_items(s, lo, j);
    if (j - lo < hi - j - 1) { quick_sort(s, lo, j, depth); lo = j + 1; } else { quick_sort(s, j + 1, hi, depth); hi = j; }
  }
  insertion_sort(s, lo, hi);
}
IMP(msvcrt, qsort) { // (base, count, size, compare)
  Sort s = {c, ARG(0), ARG(2), ARG(3), 0}; u64 n = ARG(1);
  if (n < 2 || !s.size) return;
  s.at = rt_lifted_at(s.cmp);
  int depth = 0; for (u64 k = n; k > 1; k >>= 1) depth += 2;
  quick_sort(&s, 0, n, depth);
}

// ---- printf: the arguments from the call (from argument `idx` on) or from a va_list (`va`) ----
// Win64: every argument takes an 8-byte slot. 32-bit: int, char, pointers 4 bytes, double and long long 8.
// Positional (the _p functions: "%2$s"): each conversion names its argument, 1 to 100, whose place in the va_list
// (base) is offs[n - 1].
typedef struct { Cpu *c; int idx; u64 va; int exp3; int positional; u64 base; u32 offs[100]; } Args; // exp3: msvcrt.dll's exponents of three digits (1e+004); ucrt's have two
static u64 next_arg(Args *a, int bytes) {
#if GUEST_BITS == 32
  Cpu *c = a->c; u64 at = a->va ? a->va : R[RSP] + 4 + 4 * (u64)a->idx;
  u64 v = bytes == 8 ? M64(at) : M32(at);
  if (a->va) a->va += bytes == 8 ? 8 : 4; else a->idx += bytes == 8 ? 2 : 1;
  return v;
#else
  (void)bytes; Cpu *c = a->c;
  if (a->va) { u64 v = M64(a->va); a->va += 8; return v; }
  int i = a->idx++; return ARG(i);   // (ARG names its argument several times: no ++ inside it)
#endif
}
typedef struct { char *buf; size_t cap, len; Stream *out; } Sink;
static void put(Sink *s, const char *p, size_t n) {
  if (s->out) { swrite(s->out, p, (u32)n); s->len += n; return; }
  for (size_t i = 0; i < n; i++, s->len++) if (s->buf && s->len < s->cap) s->buf[s->len] = p[i];
}
// msvcrt.dll writes an exponent with at least three digits (1.5e+004); the host's has two. `spec` is a whole
// conversion ("%-+12.3e"): formatted again without its width, the digit added, then padded to the width.
static int exp3(char *tmp, size_t cap, const char *spec, double v) {
  char bare[32]; size_t k = 0, i = 1; int width = 0, left = 0, zero = 0; bare[k++] = '%';
  for (; strchr("-+ #0", spec[i]) && spec[i]; i++) { if (spec[i] == '-') left = 1; else if (spec[i] == '0') zero = 1; else bare[k++] = spec[i]; }
  for (; isdigit((u8)spec[i]); i++) width = width * 10 + (spec[i] - '0');
  while (spec[i] && k < sizeof bare - 1) bare[k++] = spec[i++];
  bare[k] = 0;
  char body[400]; int n = snprintf(body, sizeof body, bare, v);
  if (n < 0 || n >= (int)sizeof body - 2) return snprintf(tmp, cap, spec, v);
  char *x = strpbrk(body, "eE");
  if (x && (x[1] == '+' || x[1] == '-') && isdigit((u8)x[2]) && isdigit((u8)x[3]) && !x[4]) { memmove(x + 3, x + 2, 3); x[2] = '0'; n++; }
  int pad = width > n ? width - n : 0, sign = body[0] == '-' || body[0] == '+' || body[0] == ' ';
  if ((size_t)(n + pad) >= cap) return snprintf(tmp, cap, spec, v);
  if (left) { memcpy(tmp, body, (size_t)n); memset(tmp + n, ' ', (size_t)pad); }
  else if (zero && isdigit((u8)body[sign])) { memcpy(tmp, body, (size_t)sign); memset(tmp + sign, '0', (size_t)pad); memcpy(tmp + sign + pad, body + sign, (size_t)(n - sign)); }
  else { memset(tmp, ' ', (size_t)pad); memcpy(tmp + pad, body, (size_t)n); }
  tmp[n + pad] = 0; return n + pad;
}
// a positional argument's number ("2$"), read past; 0 when there is none
static int arg_number(const char **f) {
  const char *q = *f; int n = 0;
  while (isdigit((u8)*q) && n < 1000) n = n * 10 + (*q++ - '0');
  if (*q != '$' || n < 1 || n > 100) return 0;
  *f = q + 1; return n;
}
static void at_arg(Args *a, int n) { if (a->positional && n) a->va = a->base + a->offs[n - 1]; }
static void format(Sink *out, const char *f, Args *a) {
  char spec[32], tmp[512];
  while (*f) {
    if (*f != '%') { const char *e = strchr(f, '%'); size_t n = e ? (size_t)(e - f) : strlen(f); put(out, f, n); f += n; continue; }
    if (f[1] == '%') { put(out, "%", 1); f += 2; continue; }
    size_t k = 0; spec[k++] = *f++;
    int pos = a->positional ? arg_number(&f) : 0;
    while (strchr("-+ #0", *f) && k < 8) spec[k++] = *f++;
    int width = -1, prec = -1;
    if (*f == '*') { f++; if (a->positional) at_arg(a, arg_number(&f)); width = (s32)next_arg(a, 4); } else while (isdigit((u8)*f) && k < 14) spec[k++] = *f++;
    if (*f == '.') { f++; if (*f == '*') { f++; if (a->positional) at_arg(a, arg_number(&f)); prec = (s32)next_arg(a, 4); } else { prec = 0; while (isdigit((u8)*f)) prec = prec * 10 + (*f++ - '0'); } }
    int big = 0, wide = 0, half = 0;
    for (;;) {
      if (*f == 'l' && f[1] == 'l') { big = 8; f += 2; }
      else if (*f == 'I' && f[1] == '6' && f[2] == '4') { big = 8; f += 3; }
      else if (*f == 'I' && f[1] == '3' && f[2] == '2') { f += 3; }
      else if (*f == 'j') { big = 8; f++; }
      else if (*f == 'I' || *f == 'z' || *f == 't') { big = PTR_SIZE; f++; }
      else if (*f == 'l' || *f == 'w') { wide = 1; f++; }
      else if (*f == 'h') { half++; f++; }
      else if (*f == 'L') f++;
      else break;
    }
    char conv = *f ? *f++ : 0;
    if (width >= 0) k += (size_t)snprintf(spec + k, sizeof spec - k, "%d", width);
    if (prec >= 0) k += (size_t)snprintf(spec + k, sizeof spec - k, ".%d", prec);
    int n = 0;
    at_arg(a, pos);
    switch (conv) {
    case 'd': case 'i': {
      s64 v = big == 8 ? (s64)next_arg(a, 8) : half == 1 ? (s16)next_arg(a, 4) : half > 1 ? (s8)next_arg(a, 4) : (s32)next_arg(a, 4);
      memcpy(spec + k, "lld", 4); n = snprintf(tmp, sizeof tmp, spec, v); break;
    }
    case 'u': case 'x': case 'X': case 'o': {
      u64 v = big == 8 ? next_arg(a, 8) : half == 1 ? (u16)next_arg(a, 4) : half > 1 ? (u8)next_arg(a, 4) : (u32)next_arg(a, 4);
      spec[k] = 'l'; spec[k + 1] = 'l'; spec[k + 2] = conv; spec[k + 3] = 0; n = snprintf(tmp, sizeof tmp, spec, v); break;
    }
    case 'p': n = snprintf(tmp, sizeof tmp, PTR_SIZE == 8 ? "%016llX" : "%08llX", next_arg(a, PTR_SIZE)); break;
    case 'e': case 'E': case 'f': case 'F': case 'g': case 'G': case 'a': case 'A': {
      u64 bits = next_arg(a, 8); double v; memcpy(&v, &bits, 8);
      spec[k] = conv; spec[k + 1] = 0; n = snprintf(tmp, sizeof tmp, spec, v);
      if (a->exp3 && conv != 'a' && conv != 'A') n = exp3(tmp, sizeof tmp, spec, v);
      break;
    }
    case 'c': case 'C': { char ch = (char)next_arg(a, 4); spec[k] = 'c'; spec[k + 1] = 0; n = snprintf(tmp, sizeof tmp, spec, ch); break; }
    case 's': case 'S': {
      u64 p = next_arg(a, PTR_SIZE); char *str = 0;
      if (!p) str = strdup("(null)"); else if (wide || conv == 'S') str = rt_narrow(GWSTR(p));
      spec[k] = 's'; spec[k + 1] = 0;
      int need = snprintf(0, 0, spec, str ? str : GSTR(p));
      char *big_buf = need < (int)sizeof tmp ? tmp : malloc((size_t)need + 1);
      snprintf(big_buf, (size_t)need + 1, spec, str ? str : GSTR(p));
      put(out, big_buf, (size_t)need);
      if (big_buf != tmp) free(big_buf);
      free(str); continue;
    }
    case 'n': { u64 p = next_arg(a, PTR_SIZE); if (p) M32(p) = (u32)out->len; continue; }
    default: put(out, spec, k); if (conv) put(out, &conv, 1); continue;
    }
    if (n > (int)sizeof tmp - 1) n = sizeof tmp - 1;
    put(out, tmp, (size_t)n);
  }
}

// ---- startup, exit ----
static u64 atexit_fns[256]; static int atexit_n;
static pthread_mutex_t exit_lock = PTHREAD_MUTEX_INITIALIZER;
static int exiting;
static void run_atexit(Cpu *c) {
  pthread_mutex_lock(&exit_lock);
  if (exiting) { pthread_mutex_unlock(&exit_lock); return; }
  exiting = 1;
  pthread_mutex_unlock(&exit_lock);
  while (atexit_n > 0) rt_guest_call(c, atexit_fns[--atexit_n], 0, 0, 0, 0);
}

static u64 data_initenv, data_commode, lconv_g, locale_c;
// (the runtime's own data and no block: one more block here moves every block of a 32-bit app after it, and Tag's trace with them: docs/speed.md)
static u32 data_mb_cur_max = 1;
// the 32-bit C runtime's tables (rt/windows-x86/msvcrt32.c: _iob, __pioinfo); other bases have none
__attribute__((weak)) u64 rt_msvcrt32_data(const char *name) { (void)name; return 0; }
u64 rt_data_import(const char *name) {
  { u64 d = rt_msvcrt32_data(name); if (d) return d; }
  if (!strcmp(name, "msvcrt.dll!__initenv")) return data_initenv;
  if (!strcmp(name, "msvcrt.dll!_commode")) return data_commode;
  if (!strcmp(name, "msvcrt.dll!_fmode")) return data_fmode;
  if (!strcmp(name, "msvcrt.dll!__mb_cur_max")) return (uptr)&data_mb_cur_max;
  return 0;
}
void rt_crt_init(void) {
  data_initenv = (uptr)calloc(1, 16); MP(data_initenv) = (uptr)calloc(1, 16);
  data_commode = (uptr)calloc(1, 8); data_fmode = (uptr)calloc(1, 8);
  iob = (uptr)calloc(3, FILE_BYTES);
  for (int i = 0; i < 3; i++) streams[i] = (Stream){iob + FILE_BYTES * (u64)i, i, 0, 0, -1};
  locale_c = (uptr)strdup("C");
  // struct lconv: ten char* fields, then the monetary chars
  lconv_g = (uptr)calloc(1, 128);
  MP(lconv_g) = (uptr)strdup(".");
  for (int i = 1; i < 10; i++) MP(lconv_g + PTR_SIZE * i) = (uptr)strdup("");
  memset((void *)GP(lconv_g + 80), 127, 8);
}

// the next argument of a command line, as the C runtime splits one: spaces and tabs end it but between
// quotes; of the backslashes before a quote each two are one, and an odd one makes the quote a character of the
// argument. Written over the line itself; 0 at its end
static char *next_argument(char **line) {
  char *p = *line; while (*p == ' ' || *p == '\t') p++;
  if (!*p) return 0;
  char *start = p, *o = p; int q = 0;
  while (*p && (q || (*p != ' ' && *p != '\t'))) {
    size_t back = strspn(p, "\\");
    if (back && p[back] == '"') { p += back; for (size_t k = 0; k < back / 2; k++) *o++ = '\\'; if (back & 1) *o++ = *p++; continue; }
    if (*p == '"') q = !q; else *o++ = *p;
    p++;
  }
  if (*p) p++;
  *o = 0; *line = p; return start;
}
static u64 argv_g; static int argc_n;
u64 rt_msvcrt_argv(int *out_argc) {
  int argc = 0;
  if (!argv_g) {
    char *cl = strdup(rt_command_line), *p = cl; u64 v = (uptr)calloc(64, 8);   // (an array of the guest's pointers: 4 bytes each for a 32-bit one)
    for (char *w; argc < 63 && (w = next_argument(&p));) MP(v + (u64)PTR_SIZE * (u64)argc++) = (uptr)strdup(w);
    argv_g = v; free(cl); argc_n = argc;
  }
  *out_argc = argc_n;
  return argv_g;
}
u64 rt_msvcrt_environ(void) { return MP(data_initenv); }
u64 rt_msvcrt_iob(int i) { return iob + FILE_BYTES * (u64)i; }
IMP(msvcrt, __getmainargs) {
  int argc; u64 argv = rt_msvcrt_argv(&argc);
  M32(ARG(0)) = (u32)argc; MP(ARG(1)) = argv; MP(ARG(2)) = MP(data_initenv);
  RET(0);
}
// formats to a stream (file != 0) or a buffer; *len: the full length
void rt_msvcrt_format(Cpu *c, u64 file, u64 buf, u64 cap, u64 fmt, u64 va, int *len) {
  Sink o = {GSTR(buf), buf ? cap : 0, 0, file ? stream(file) : 0};
  if (file && !o.out) { *len = -1; return; }
  Args a = {c, 0, va, 0}; format(&o, GSTR(fmt), &a);
  *len = (int)o.len;
}
// The same for the _p functions: the size of each numbered argument first, from the conversion that names it, so
// that each one's place in the va_list is known (Win64: 8 bytes each; 32-bit: 4, or 8 for a double or a long long)
static int arg_bytes(const char **fp, Args *a, u8 *size) {
  const char *f = *fp; int n = arg_number(&f);
  while (*f && strchr("-+ #0", *f)) f++;
  if (*f == '*') { f++; int w = arg_number(&f); if (w) size[w - 1] = 4; } else while (isdigit((u8)*f)) f++;
  if (*f == '.') { f++; if (*f == '*') { f++; int w = arg_number(&f); if (w) size[w - 1] = 4; } else while (isdigit((u8)*f)) f++; }
  int big = 0;
  for (;;) {
    if (*f == 'l' && f[1] == 'l') { big = 8; f += 2; }
    else if (*f == 'I' && f[1] == '6' && f[2] == '4') { big = 8; f += 3; }
    else if (*f == 'I' && f[1] == '3' && f[2] == '2') f += 3;
    else if (*f == 'I' || *f == 'z' || *f == 't') { big = PTR_SIZE; f++; }
    else if (*f == 'j') { big = 8; f++; }
    else if (strchr("lwhL", *f) && *f) f++;
    else break;
  }
  char conv = *f ? *f++ : 0;
  if (n) size[n - 1] = strchr("eEfFgGaA", conv) && conv ? 8 : strchr("sSpn", conv) && conv ? PTR_SIZE : big == 8 ? 8 : 4;
  *fp = f; (void)a; return n;
}
void rt_msvcrt_format_p(Cpu *c, u64 file, u64 buf, u64 cap, u64 fmt, u64 va, int *len) {
  Sink o = {GSTR(buf), buf ? cap : 0, 0, file ? stream(file) : 0};
  if (file && !o.out) { *len = -1; return; }
  Args a = {c, 0, va, 0}; u8 size[100] = {0};
  for (const char *f = GSTR(fmt); *f;) {
    if (*f != '%') { f++; continue; }
    if (f[1] == '%') { f += 2; continue; }
    f++; if (arg_bytes(&f, &a, size)) a.positional = 1;
  }
  a.base = va;
  for (int i = 0, at = 0; i < 100; i++) { a.offs[i] = (u32)at; at += GUEST_BITS == 32 ? (size[i] ? size[i] : 4) : 8; }
  format(&o, GSTR(fmt), &a);
  *len = (int)o.len;
}
// fscanf: the conversions on the stream's next bytes (at most 4 KiB of them), then the stream left just after what they
// read. EOF when the stream is at its end before any; a stream that is not a file (the console) has nothing to read.
int rt_vsscanf_n(Cpu *c, const char *in, const char *f, u64 va, int *consumed);   // rt/ucrt.c
int rt_msvcrt_scan(Cpu *c, u64 file, u64 fmt, u64 va) {
  Stream *s = stream(file); if (!s || !s->vf) return -1;
  char buf[4097]; u16 from[4096]; int n = 0, had = s->unget >= 0;
  if (had) buf[n++] = (char)s->unget;
  u64 *pos = vfs_pos(s->vf), at = *pos;
  u32 want = (u32)(sizeof buf - 1) - (u32)n; s64 k = vfs_read(s->vf, buf + n, want); u32 raw = k > 0 ? (u32)k : 0, got = raw;
  if (raw && stream_text(s)) got = text_in(s->vf, (u8 *)buf + n, raw, &raw, from);
  n += (int)got; buf[n] = 0;
  if (!n) { *pos = at + raw; s->eof = 1; return -1; }   // (at a Ctrl-Z: it stays there)
  int used = 0, r = rt_vsscanf_n(c, buf, GSTR(fmt), va, &used);
  if (had && used) s->unget = -1;
  u32 taken = (u32)(used - (had && used ? 1 : 0));   // of the bytes read here; in text mode, where the next one was in the file
  *pos = at + (!stream_text(s) ? taken : taken < got ? (u64)from[taken] : raw);
  if (used >= n && k < (s64)want) s->eof = 1;
  return r;
}
IMP(msvcrt, __set_app_type) {}
IMP(msvcrt, __setusermatherr) {}
IMP(msvcrt, _initterm) { for (u64 p = ARG(0), e = ARG(1); p < e; p += PTR_SIZE) { u64 f = MP(p); if (f) rt_guest_call(c, f, 0, 0, 0, 0); } }
IMP(msvcrt, atexit) { pthread_mutex_lock(&exit_lock); if (atexit_n < 256) atexit_fns[atexit_n++] = ARG(0); pthread_mutex_unlock(&exit_lock); RET(0); }
IMP(msvcrt, _onexit) { imp_msvcrt_atexit(c); RET(ARG(0)); }
IMP(msvcrt, exit) { u32 code = (u32)ARG(0); run_atexit(c); rt_exit_process(code); }
IMP(msvcrt, _exit) { rt_exit_process((u32)ARG(0)); }
IMP(msvcrt, _cexit) { run_atexit(c); }
IMP(msvcrt, _amsg_exit) { rt_fatal("runtime error R60%02llu", ARG(0)); }
IMP(msvcrt, abort) { rt_fatal("abort() called from 0x%llx", (u64)MP(R[RSP])); }
IMP(msvcrt, _assert) { rt_fatal("assertion failed: %s (%s:%u)", GSTR(ARG(0)), GSTR(ARG(1)), (u32)ARG(2)); }
// (signal, handler): the handler before, SIG_DFL (0) at first; -1 and EINVAL for a number that is no signal, and for SIG_SGE (3)
// and SIG_ACK (4), which the UCRT does not take. SIG_GET (2) asks and changes nothing. Nothing here
// raises one but raise(), as in the UCRT: the handler is set back and called; without one the process ends with 3
static u64 signal_handlers[23];
static int signal_known(s32 s) { return s == 2 || s == 4 || s == 6 || s == 8 || s == 11 || s == 15 || s == 21 || s == 22; }   // SIGINT, ILL, ABRT_COMPAT, FPE, SEGV, TERM, BREAK, ABRT
IMP(msvcrt, signal) {
  s32 s = (s32)ARG(0); u64 h = ARG(1);
  if (!signal_known(s) || h == 3 || h == 4) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(-1); return; }
  if (h == 2) { RET(__atomic_load_n(&signal_handlers[s == 6 ? 22 : s], __ATOMIC_ACQUIRE)); return; }
  RET(__atomic_exchange_n(&signal_handlers[s == 6 ? 22 : s], h, __ATOMIC_ACQ_REL));
}
IMP(ucrtbase, raise) {
  s32 s = (s32)ARG(0);
  if (!signal_known(s)) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(-1); return; }
  u64 *at = &signal_handlers[s == 6 ? 22 : s], h = __atomic_load_n(at, __ATOMIC_ACQUIRE);
  if (h == 1) { RET(0); return; }   // SIG_IGN
  if (!h) { rt_log("raise(%d) without a handler: the process ends with 3", s); rt_exit_process(3); }
  __atomic_store_n(at, 0, __ATOMIC_RELEASE); rt_guest_call(c, h, (u64)s, 0, 0, 0); RET(0);
}
IMP(msvcrt, _errno) { RET(THREAD(c)->teb + TEB_ERRNO); }
IMP(msvcrt, __iob_func) { RET(iob); }
IMP(msvcrt, _beginthreadex) { u32 tid = 0; u64 h = rt_create_thread(c, ARG(1), ARG(2), ARG(3), (ARG(4) & 4) != 0, &tid); if (ARG(5)) M32(ARG(5)) = tid; RET(h); }
IMP(msvcrt, _endthreadex) { rt_thread_exit(c, (u32)ARG(0)); }
// (start, stack size, argument): the thread's handle, or -1 (errno EAGAIN) when it cannot be made. Its procedure
// returns nothing: the thread ends with what was left in its return register, which no one reads
IMP(msvcrt, _beginthread) {
  u32 tid = 0; u64 h = rt_create_thread(c, ARG(1), ARG(0), ARG(2), 0, &tid);
  if (!h) { M32(THREAD(c)->teb + TEB_ERRNO) = 11; RET(~0ull); return; }
  RET(h);
}
IMP(msvcrt, _endthread) { rt_thread_exit(c, 0); }
#if GUEST_BITS == 32
// setjmp / longjmp for 32-bit code. MSVC's jmp_buf: Ebp, Ebx, Edi, Esi, Esp, Eip, the SEH registration, TryLevel,
// a cookie ("VC20"), UnwindFunc, UnwindData[6]; the last word of UnwindData keeps the entry stack pointer of the
// lifted function the setjmp is in. The lifter makes the return address of each call to a setjmp a landing pad
// of that function, so its frame has a landing (rt/cpu.h LANDING): longjmp restores the registers and resumes
// there, as an exception resumes at a pad (rt/windows-x86/seh32.c), with setjmp's result in EAX.
// _setjmp3(jmp_buf, count, unwind function, try level, ...): what MSVC passes for a function with __try or C++
// objects, so that longjmp can run the function's own __finally blocks and destructors above the setjmp.
static void save_jmp(Cpu *c, u64 b, u32 count) {
  u32 reg = M32(THREAD(c)->teb + TEB_SEH);
  M32(b) = (u32)R[RBP]; M32(b + 4) = (u32)R[RBX]; M32(b + 8) = (u32)R[RDI]; M32(b + 12) = (u32)R[RSI];
  M32(b + 16) = (u32)R[RSP] + 4; M32(b + 20) = M32(R[RSP]);          // the caller's ESP after the call, and where it returns
  M32(b + 24) = reg; M32(b + 28) = 0xFFFFFFFFu; M32(b + 32) = 0x56433230u; M32(b + 36) = 0;
  if (count > 7) count = 7;
  if (count) M32(b + 36) = (u32)ARG(2);
  for (u32 k = 1; k < count; k++) M32(b + 28 + (k == 1 ? 0 : 4 * k + 4)) = (u32)ARG(2 + k);   // the try level, then UnwindData
  M32(b + 60) = c->landing ? (u32)c->landing->entry_rsp : 0;
}
IMP(msvcrt, _setjmp3) { save_jmp(c, ARG(0), (u32)ARG(1)); RET(0); }
IMP(msvcrt, _setjmp) { save_jmp(c, ARG(0), 0); RET(0); }
void rt_seh32_unwind(Cpu *c, u32 target, u32 rec, u32 from);
// As Windows' longjmp: the frames between here and the setjmp's are unwound first (their handlers are called with
// the unwinding flag: __finally blocks and destructors run), then the setjmp's own function by its unwind function.
IMP(msvcrt, longjmp) {
  u32 b = (u32)ARG(0), v = (u32)ARG(1) ? (u32)ARG(1) : 1, want = M32(b + 60), from = M32(R[RSP]);
  Landing *l = c->landing;
  while (l && (u32)l->entry_rsp != want) l = l->prev;
  if (!want || !l) rt_fatal("longjmp to 0x%x: the frame its setjmp was called in (entry ESP 0x%x) has no landing", M32(b + 20), want);
  if (M32(b + 24) != M32(THREAD(c)->teb + TEB_SEH)) rt_seh32_unwind(c, M32(b + 24), 0, from);
  if (M32(b + 32) == 0x56433230u && M32(b + 36)) rt_guest_call(c, M32(b + 36), b, 0, 0, 0);
  R[RBP] = M32(b); R[RBX] = M32(b + 4); R[RDI] = M32(b + 8); R[RSI] = M32(b + 12); R[RSP] = M32(b + 16); R[RAX] = v;
  c->landing = l; l->resume = M32(b + 20);
  if (rt_trace) rt_log("longjmp to 0x%x (%u)", M32(b + 20), v);
  rt_turn_enter();   // (it does not come back to the call: [quirks] one_processor)
  longjmp(*(jmp_buf *)l->jb, 1);
}
#else
// setjmp / longjmp for 64-bit code, as for 32-bit code above. MSVC's _JUMP_BUFFER: Frame, Rbx, Rsp, Rbp, Rsi, Rdi,
// R12 to R15, Rip, MxCsr, FpCsr, Spare, Xmm6 to Xmm15 (16 bytes each). Frame is where Windows' longjmp unwinds to
// (running the __finally blocks and destructors on the way); here it keeps the entry stack pointer of the lifted
// function the setjmp is in, whose landing (the lifter makes the return address of a call to a setjmp import a
// landing pad) the longjmp resumes at. No frame's unwind handler runs. The innermost landing at setjmp is its
// caller's own only because of those pads: code lifted before them (crates/lifter SETJMP64) must be lifted again.
void rt_save_jmp(Cpu *c, u64 b) {   // (rt/ucrt.c's __intrinsic_setjmp too)
  M64(b) = c->landing ? c->landing->entry_rsp : 0; M64(b + 8) = R[RBX]; M64(b + 16) = R[RSP] + 8; M64(b + 24) = R[RBP];
  M64(b + 32) = R[RSI]; M64(b + 40) = R[RDI]; for (int i = 0; i < 4; i++) M64(b + 48 + 8 * i) = R[12 + i];
  M64(b + 80) = M64(R[RSP]); M32(b + 88) = c->mxcsr; M16(b + 92) = c->fcw; M16(b + 94) = 0;   // where it returns
  for (int i = 0; i < 10; i++) memcpy((void *)GP(b + 96 + 16 * i), &c->x[6 + i], 16);
}
IMP(msvcrt, _setjmp3) { rt_save_jmp(c, ARG(0)); RET(0); }
IMP(msvcrt, _setjmp) { rt_save_jmp(c, ARG(0)); RET(0); }   // (jmp_buf, frame)
IMP(msvcrt, longjmp) {
  u64 b = ARG(0), want = M64(b), at = M64(b + 80); u32 v = (u32)ARG(1) ? (u32)ARG(1) : 1;
  Landing *l = c->landing;
  while (l && l->entry_rsp != want) l = l->prev;
  if (!want || !l) rt_fatal("longjmp to 0x%llx: the frame its setjmp was called in (entry RSP 0x%llx) has no landing", (unsigned long long)at, (unsigned long long)want);
  R[RBX] = M64(b + 8); R[RSP] = M64(b + 16); R[RBP] = M64(b + 24); R[RSI] = M64(b + 32); R[RDI] = M64(b + 40);
  for (int i = 0; i < 4; i++) R[12 + i] = M64(b + 48 + 8 * i);
  c->mxcsr = M32(b + 88); for (int i = 0; i < 10; i++) memcpy(&c->x[6 + i], (void *)GP(b + 96 + 16 * i), 16);
  R[RAX] = v;
  c->landing = l; l->resume = at;
  if (rt_trace) rt_log("longjmp to 0x%llx (%u)", (unsigned long long)at, v);
  longjmp(*(jmp_buf *)l->jb, 1);
}
// What a MinGW DLL's own C runtime start calls (the 32-bit runtime's are in rt/windows-x86/msvcrt32.c): its atexit
// takes the C runtime's numbered lock and adds the function to the DLL's table, which runs when the DLL is unloaded.
// A lifted DLL is never unloaded: the function is taken and never run.
IMP(msvcrt, __dllonexit) { RET(ARG(0)); }    // (function, &begin, &end)
static pthread_mutex_t crt_locks[64];
static pthread_once_t crt_locks_once = PTHREAD_ONCE_INIT;
static void crt_locks_init(void) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); for (int i = 0; i < 64; i++) pthread_mutex_init(&crt_locks[i], &a); }
IMP(msvcrt, _lock) { pthread_once(&crt_locks_once, crt_locks_init); pthread_mutex_lock(&crt_locks[ARG(0) & 63]); }
IMP(msvcrt, _unlock) { pthread_once(&crt_locks_once, crt_locks_init); pthread_mutex_unlock(&crt_locks[ARG(0) & 63]); }
#endif

// ---- memory ----
IMP(msvcrt, malloc) { RET((uptr)calloc(1, ARG(0) ? ARG(0) : 1)); } // zeroed, as fresh pages from the system are: apps that read memory they never wrote see what they would natively
IMP(msvcrt, calloc) { RET((uptr)calloc(ARG(0) ? ARG(0) : 1, ARG(1) ? ARG(1) : 1)); }
IMP(msvcrt, realloc) { RET((uptr)realloc((void *)GP(ARG(0)), ARG(1))); }
IMP(msvcrt, free) { free((void *)GP(ARG(0))); }
IMP(msvcrt, _aligned_malloc) { u64 al = ARG(1) < 16 ? 16 : ARG(1); RET((uptr)aligned_alloc(al, (ARG(0) + al - 1) & ~(al - 1))); }
IMP(msvcrt, _aligned_free) { free((void *)GP(ARG(0))); }
// (block or 0, size, alignment): another block with what fits of the old one's bytes, which is freed; size 0 frees it
IMP(ucrtbase, _aligned_realloc) {
  void *old = (void *)GP(ARG(0)); u64 n = ARG(1), al = ARG(2) < 16 ? 16 : ARG(2);
  if (al & (al - 1)) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(0); return; }
  if (ARG(0) && !n) { free(old); RET(0); return; }
  void *p = aligned_alloc(al, ((n ? n : 1) + al - 1) & ~(al - 1));
  if (!p) { M32(THREAD(c)->teb + TEB_ERRNO) = 12; RET(0); return; }
  if (ARG(0)) { u64 had = malloc_usable_size(old); memcpy(p, old, had < n ? had : n); free(old); }
  RET((uptr)p);
}
IMP(ucrtbase, _aligned_msize) { if (!ARG(0)) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(-1); return; } RET(malloc_usable_size((void *)GP(ARG(0)))); }   // (block, alignment, offset): the room it has, at least what was asked for
IMP(ucrtbase, _heapchk) { RET(-2); }   // _HEAPOK: the allocator keeps nothing it could check
void imp_kernel32_GetProcessHeap(Cpu *);
IMP(ucrtbase, _get_heap_handle) { imp_kernel32_GetProcessHeap(c); }
IMP(msvcrt, _strdup) { RET((uptr)strdup(GSTR(ARG(0)))); }
IMP(msvcrt, memchr) { RET((uptr)memchr((void *)GP(ARG(0)), (int)ARG(1), ARG(2))); }
IMP(msvcrt, memcmp) { RET((s64)memcmp((void *)GP(ARG(0)), (void *)GP(ARG(1)), ARG(2))); }
IMP(msvcrt, memcpy) { memcpy((void *)GP(ARG(0)), (void *)GP(ARG(1)), ARG(2)); RET(ARG(0)); }
IMP(msvcrt, memmove) { memmove((void *)GP(ARG(0)), (void *)GP(ARG(1)), ARG(2)); RET(ARG(0)); }
IMP(msvcrt, memset) { memset((void *)GP(ARG(0)), (int)ARG(1), ARG(2)); RET(ARG(0)); }
IMP(msvcrt, strlen) { RET(strlen(GSTR(ARG(0)))); }
IMP(msvcrt, strchr) { RET((uptr)strchr(GSTR(ARG(0)), (int)ARG(1))); }
IMP(msvcrt, strrchr) { RET((uptr)strrchr(GSTR(ARG(0)), (int)ARG(1))); }
IMP(msvcrt, strcmp) { RET((s64)strcmp(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(msvcrt, strncmp) { RET((s64)strncmp(GSTR(ARG(0)), GSTR(ARG(1)), ARG(2))); }
IMP(msvcrt, strcpy) { strcpy(GSTR(ARG(0)), GSTR(ARG(1))); RET(ARG(0)); }
IMP(msvcrt, strncpy) { strncpy(GSTR(ARG(0)), GSTR(ARG(1)), ARG(2)); RET(ARG(0)); }
IMP(msvcrt, strcat) { strcat(GSTR(ARG(0)), GSTR(ARG(1))); RET(ARG(0)); }
// (string or NULL to go on, delimiters): the place it goes on from is the thread's, as in Microsoft's C runtime
static __thread char *strtok_at;
IMP(msvcrt, strtok) { RET((uptr)strtok_r(ARG(0) ? GSTR(ARG(0)) : 0, GSTR(ARG(1)), &strtok_at)); }
IMP(msvcrt, strncat) { strncat(GSTR(ARG(0)), GSTR(ARG(1)), ARG(2)); RET(ARG(0)); }   // (dst, src, at most count characters, then a 0)
IMP(msvcrt, _strupr) { for (char *p = GSTR(ARG(0)); *p; p++) if (*p >= 'a' && *p <= 'z') *p -= 32; RET(ARG(0)); }   // ASCII only, as below
IMP(msvcrt, _strlwr) { for (char *p = GSTR(ARG(0)); *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32; RET(ARG(0)); }   // the "C" locale's: ASCII only
IMP(msvcrt, strstr) { RET((uptr)strstr(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(msvcrt, strcoll) { RET((s64)strcmp(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(msvcrt, strxfrm) { size_t n = strlen(GSTR(ARG(1))); if (ARG(2) > n) strcpy(GSTR(ARG(0)), GSTR(ARG(1))); RET(n); }
const char *rt_errno_text(s32 e);   // rt/ucrt.c
IMP(msvcrt, strerror) { RET((uptr)rt_errno_text((s32)ARG(0))); }
// (buffer, size, errno's number): 0, the text cut to the buffer; no buffer or no room: EINVAL
IMP(msvcrt, strerror_s) {
  if (!ARG(0) || !ARG(1)) { RET(22); return; }
  snprintf(GSTR(ARG(0)), (size_t)ARG(1), "%s", rt_errno_text((s32)ARG(2))); RET(0);
}
IMP(msvcrt, getenv) { RET(0); }
// Windows' long is 32 bits, as in wasm32
static void set_end(Cpu *c, u64 endp, const char *start, char *end) { if (endp) MP(endp) = (uptr)end; (void)start; }
IMP(msvcrt, strtol) { char *e; long v = strtol(GSTR(ARG(0)), &e, (int)ARG(2)); set_end(c, ARG(1), 0, e); RET((s64)(s32)v); }
IMP(msvcrt, strtoul) { char *e; unsigned long v = strtoul(GSTR(ARG(0)), &e, (int)ARG(2)); set_end(c, ARG(1), 0, e); RET((u32)v); }
IMP(msvcrt, _strtoi64) { char *e; long long v = strtoll(GSTR(ARG(0)), &e, (int)ARG(2)); set_end(c, ARG(1), 0, e); RET64(v); }
IMP(msvcrt, _strtoui64) { char *e; unsigned long long v = strtoull(GSTR(ARG(0)), &e, (int)ARG(2)); set_end(c, ARG(1), 0, e); RET64(v); }
IMP(msvcrt, strtod) { char *e; double v = strtod(GSTR(ARG(0)), &e); set_end(c, ARG(1), 0, e); DRET(v); }
IMP(msvcrt, atoi) { RET((s64)atoi(GSTR(ARG(0)))); }
IMP(msvcrt, tolower) { RET((s64)tolower((int)ARG(0))); }
IMP(msvcrt, toupper) { RET((s64)toupper((int)ARG(0))); }
IMP(msvcrt, islower) { RET(islower((int)ARG(0)) ? 2 : 0); }
IMP(msvcrt, isupper) { RET(isupper((int)ARG(0)) ? 1 : 0); }
IMP(msvcrt, isspace) { RET(isspace((int)ARG(0)) ? 8 : 0); }
IMP(msvcrt, isdigit) { RET(isdigit((int)ARG(0)) ? 4 : 0); }
IMP(msvcrt, isprint) { s32 v = (s32)ARG(0); RET(v >= 32 && v < 127 ? 0x157 : 0); }   // (_BLANK | _PUNCT | _ALPHA | _DIGIT)
IMP(msvcrt, isalpha) { RET(isalpha((int)ARG(0)) ? 0x103 : 0); }
IMP(msvcrt, isalnum) { RET(isalnum((int)ARG(0)) ? 0x107 : 0); }
IMP(msvcrt, isxdigit) { RET(isxdigit((int)ARG(0)) ? 0x80 : 0); }
IMP(msvcrt, ceil) { DRET(ceil(DA(0))); }
IMP(msvcrt, floor) { DRET(floor(DA(0))); }
IMP(msvcrt, ldexp) { DRET(ldexp(DA(0), (s32)DA_INT(1))); }
IMP(msvcrt, log10) { DRET(log10(DA(0))); }
IMP(msvcrt, log) { DRET(log(DA(0))); }
IMP(msvcrt, exp) { DRET(exp(DA(0))); }
IMP(msvcrt, pow) { DRET(pow(DA(0), DA(1))); }
IMP(msvcrt, sqrt) { DRET(sqrt(DA(0))); }

// ---- wide characters are 16 bits on Windows ----
IMP(msvcrt, wcslen) { RET(rt_wcslen(GWSTR(ARG(0)))); }
IMP(msvcrt, wcscoll) { const wchar16 *a = GWSTR(ARG(0)), *b = GWSTR(ARG(1)); while (*a && *a == *b) { a++; b++; } RET((s64)*a - (s64)*b); }
IMP(msvcrt, wcsxfrm) { size_t n = rt_wcslen(GWSTR(ARG(1))); if (ARG(2) > n) memcpy(GWSTR(ARG(0)), GWSTR(ARG(1)), (n + 1) * 2); RET(n); }
IMP(msvcrt, towlower) { u32 ch = (u16)ARG(0); RET(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch); }
IMP(msvcrt, towupper) { u32 ch = (u16)ARG(0); RET(ch >= 'a' && ch <= 'z' ? ch - 32 : ch); }
IMP(msvcrt, iswctype) {
  u32 ch = (u16)ARG(0), mask = (u16)ARG(1), m = 0;
  if (ch < 128) { if (isupper(ch)) m |= 1; if (islower(ch)) m |= 2; if (isdigit(ch)) m |= 4; if (isspace(ch)) m |= 8; if (ispunct(ch)) m |= 0x10;
    if (iscntrl(ch)) m |= 0x20; if (ch == ' ' || ch == '\t') m |= 0x40; if (isxdigit(ch)) m |= 0x80; if (isalpha(ch)) m |= 0x100; }
  RET(m & mask);
}

// ---- locale: always "C" ----
IMP(msvcrt, setlocale) { RET(locale_c); }
IMP(msvcrt, localeconv) { RET(lconv_g); }
// what a program built with /J (char is unsigned) runs at its start: "not given" in the locale's numbers is 255, not 127
IMP(ucrtbase, __initialize_lconv_for_unsigned_char) { for (int i = 0; i < 8; i++) { u8 *p = (u8 *)GP(lconv_g + 10 * PTR_SIZE + (u64)i); if (*p == 127) *p = 255; } RET(0); }
IMP(msvcrt, ___lc_codepage_func) { RET(0); }
IMP(msvcrt, ___mb_cur_max_func) { RET(1); }
static void tm_from_guest(struct tm *t, u64 g) { memset(t, 0, sizeof *t); int *f = (int *)GP(g); t->tm_sec = f[0]; t->tm_min = f[1]; t->tm_hour = f[2]; t->tm_mday = f[3]; t->tm_mon = f[4]; t->tm_year = f[5]; t->tm_wday = f[6]; t->tm_yday = f[7]; t->tm_isdst = f[8]; }
IMP(msvcrt, strftime) { struct tm t; tm_from_guest(&t, ARG(3)); t.tm_gmtoff = -60 * (rt_zone_standard() + (t.tm_isdst > 0 ? rt_zone_summer() : 0)); RET(strftime(GSTR(ARG(0)), ARG(1), GSTR(ARG(2)), &t)); }
IMP(msvcrt, wcsftime) {
  struct tm t; tm_from_guest(&t, ARG(3)); char *f = rt_narrow(GWSTR(ARG(2))); char buf[512];
  size_t n = strftime(buf, sizeof buf, f, &t); free(f);
  if (n >= ARG(1)) { RET(0); return; }
  for (size_t i = 0; i <= n; i++) GWSTR(ARG(0))[i] = (u8)buf[i];
  RET(n);
}

// ---- stdio ----
#define FILEARG(n) stream(ARG(n))
IMP(msvcrt, fopen) { RET(stream_open(c, GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(msvcrt, _wfopen) { char *n = rt_narrow(GWSTR(ARG(0))), *m = rt_narrow(GWSTR(ARG(1))); RET(stream_open(c, n, m)); free(n); free(m); }
IMP(msvcrt, _fsopen) { RET(stream_open(c, GSTR(ARG(0)), GSTR(ARG(1)))); } // (name, mode, share flag)
IMP(msvcrt, _wfsopen) { char *n = rt_narrow(GWSTR(ARG(0))), *m = rt_narrow(GWSTR(ARG(1))); RET(stream_open(c, n, m)); free(n); free(m); }
IMP(msvcrt, fopen_s) { u64 g = stream_open(c, GSTR(ARG(1)), GSTR(ARG(2))); MP(ARG(0)) = g; RET(g ? 0 : M32(THREAD(c)->teb + TEB_ERRNO)); }
IMP(msvcrt, _wfopen_s) { char *n = rt_narrow(GWSTR(ARG(1))), *m = rt_narrow(GWSTR(ARG(2))); u64 g = stream_open(c, n, m); free(n); free(m); MP(ARG(0)) = g; RET(g ? 0 : M32(THREAD(c)->teb + TEB_ERRNO)); }
IMP(msvcrt, fseek) { Stream *s = stream(ARG(0)); if (!s || !s->vf) { RET(-1); return; } s64 d = (s32)ARG(1); u32 how = (u32)ARG(2); u64 *pos = vfs_pos(s->vf); s64 b = how == 0 ? 0 : how == 1 ? (s64)*pos : (s64)vfs_size(s->vf); if (b + d < 0) { RET(-1); return; } *pos = (u64)(b + d); s->eof = 0; s->unget = -1; RET(0); }
IMP(msvcrt, _fseeki64) { Stream *s = stream(ARG(0)); if (!s || !s->vf) { RET(-1); return; } s64 d = (s64)ARG64(1); u32 how = (u32)AFTER64(2); u64 *pos = vfs_pos(s->vf); s64 b = how == 0 ? 0 : how == 1 ? (s64)*pos : (s64)vfs_size(s->vf); if (b + d < 0) { RET(-1); return; } *pos = (u64)(b + d); s->eof = 0; s->unget = -1; RET(0); }
IMP(msvcrt, ftell) { Stream *s = stream(ARG(0)); RET(s && s->vf ? (s64)(s32)*vfs_pos(s->vf) - (s->unget >= 0) : -1); }
IMP(msvcrt, _ftelli64) { Stream *s = stream(ARG(0)); RET64(s && s->vf ? (s64)*vfs_pos(s->vf) - (s->unget >= 0) : -1); }
IMP(msvcrt, rewind) { Stream *s = stream(ARG(0)); if (s && s->vf) { *vfs_pos(s->vf) = 0; s->eof = 0; s->unget = -1; } }
// ---- descriptors (_open): from 3 up, each a file of the app's file system ----
static void set_errno(Cpu *c, u32 e) { M32(THREAD(c)->teb + TEB_ERRNO) = e; }
// (name, _O_ flags): RDONLY 0, WRONLY 1, RDWR 2, APPEND 8, CREAT 0x100, TRUNC 0x200, EXCL 0x400,
// TEXT 0x4000, BINARY 0x8000. -1 and errno:
// ENOENT 2, EEXIST 17, EACCES 13, EMFILE 24
static s64 fd_open(Cpu *c, const char *name, u32 fl) {
  u32 access = (fl & 3) == 0 ? 0x80000000u : (fl & 3) == 1 ? 0x40000000u : 0xC0000000u;
  u32 disp = fl & 0x100 ? (fl & 0x400 ? 1 : fl & 0x200 ? 2 : 4) : fl & 0x200 ? 5 : 3;   // CREATE_NEW, CREATE_ALWAYS, OPEN_ALWAYS, TRUNCATE_EXISTING, OPEN_EXISTING
  u32 e = 0; VFile *f = vfs_open(name, access, disp, &e);
  if (!f || vfs_is_dir(f)) { if (f) vfs_close(f); set_errno(c, e == 2 || e == 3 ? 2 : e == 80 || e == 183 ? 17 : 13); return -1; }
  int fd = fd_new(f, (fl & 8) != 0, text_flags(fl, text_default()));
  if (fd < 0) { vfs_close(f); set_errno(c, 24); return -1; }
  return fd;
}
IMP(msvcrt, _open) { RET(fd_open(c, GSTR(ARG(0)), (u32)ARG(1))); }   // (name, flags, permission)
// (int *descriptor, name, flags, sharing, permission): errno's value, 0 when it opened. Files are never shared out
IMP(msvcrt, _sopen_s) { if (!ARG(0)) { set_errno(c, 22); RET(22); return; } s64 fd = fd_open(c, GSTR(ARG(1)), (u32)ARG(2)); M32(ARG(0)) = (u32)fd; RET(fd < 0 ? M32(THREAD(c)->teb + TEB_ERRNO) : 0); }
IMP(msvcrt, _wopen) { char *n = rt_narrow(GWSTR(ARG(0))); RET(fd_open(c, n, (u32)ARG(1))); free(n); }
// (name, flags, sharing, mode, int *fd, secure): what the UCRT's _wsopen and _wsopen_s call; 0 or the error, which is errno too
IMP(ucrtbase, _wsopen_dispatch) {
  if (!ARG(4)) { set_errno(c, 22); RET(22); return; }
  M32(ARG(4)) = 0xFFFFFFFFu; if (!ARG(0)) { set_errno(c, 22); RET(22); return; }
  char *n = rt_narrow(GWSTR(ARG(0))); s64 fd = fd_open(c, n, (u32)ARG(1)); free(n);
  M32(ARG(4)) = (u32)fd; RET(fd < 0 ? M32(THREAD(c)->teb + TEB_ERRNO) : 0);
}
IMP(msvcrt, _creat) { RET(fd_open(c, GSTR(ARG(0)), 0x302)); }        // (name, permission): _O_CREAT | _O_TRUNC | _O_RDWR
// (descriptor): another one for its file, with the same position. As for _dup2, a host's standard descriptor is not
// duplicated: -1 and EBADF
IMP(msvcrt, _dup) {
  s32 a = (s32)ARG(0); VFile *f = fd_file(a);
  if (!f) { set_errno(c, 9); RET(-1); return; }
  s64 fd = fd_new(f, fd_append[a], fd_text[a]); if (fd < 0) set_errno(c, 24);
  RET(fd);
}
IMP(msvcrt, _close) {
  s64 fd = (s32)ARG(0);
  pthread_mutex_lock(&fd_lock); VFile *f = fd_file(fd); if (f) fds[fd] = 0; pthread_mutex_unlock(&fd_lock);
  if (f) { vf_release(f); RET(0); return; }
  if (fd >= 0 && fd <= 2) { RET(0); return; }   // the host's standard descriptors stay open
  set_errno(c, 9); RET(-1);   // EBADF
}
int rt_fd_is_file(s64 fd) { return fd_file(fd) != 0; }   // (rt/windows-x64/desktop.c's _isatty)
IMP(msvcrt, _fdopen) { // (descriptor, mode): a stream on it; closing the stream closes the descriptor
  s64 fd = (s32)ARG(0); VFile *f = fd_file(fd);
  u64 g = stream_new((int)fd); Stream *s = stream(g);
  if (s && f) { s->vf = f; s->append = fd_append[fd]; }
  RET(g);
}
IMP(msvcrt, fclose) {
  Stream *s = FILEARG(0); if (!s) { RET(-1); return; }
  if (s->vf) {
    VFile *f = s->vf;
    pthread_mutex_lock(&fd_lock); if (fd_file(s->fd) == f) fds[s->fd] = 0; pthread_mutex_unlock(&fd_lock);
    s->vf = 0; s->g = 0; vf_release(f);
  } else if (s->fd > 2) { close(s->fd); s->g = 0; }
  RET(0);
}
// (name or 0, mode, stream): the stream's file closed and another opened in the same FILE (the standard ones
// too); 0 when it cannot be opened, the stream closed. Without a name only the mode would change: the stream as it is
static u64 stream_reopen(Cpu *c, u64 name, const char *mode, u64 g) {
  Stream *s = stream(g); if (!s) { set_errno(c, 22); return 0; }
  if (!name) return g;
  u64 n = stream_open(c, GSTR(name), mode); Stream *o = stream(n);
  if (s->vf) {
    VFile *f = s->vf;
    pthread_mutex_lock(&fd_lock); if (fd_file(s->fd) == f) fds[s->fd] = 0; pthread_mutex_unlock(&fd_lock);
    s->vf = 0; vf_release(f);
  }
  if (!o) { if (s->fd < 0 || s->fd > 2) s->g = 0; return 0; }
  s->vf = o->vf; s->append = o->append; s->text = o->text; s->eof = s->err = 0; s->unget = -1;
  pthread_mutex_lock(&fd_lock);
  if (s->fd >= 0 && s->fd <= 2) { if (o->fd >= 0) fds[o->fd] = 0; fds[s->fd] = s->vf; fd_append[s->fd] = (u8)s->append; fd_text[s->fd] = (u8)s->text; }
  else s->fd = o->fd;
  pthread_mutex_unlock(&fd_lock);
  free((void *)GP(o->g)); o->vf = 0; o->g = 0;
  return g;
}
IMP(msvcrt, freopen) { RET(stream_reopen(c, ARG(0), GSTR(ARG(1)), ARG(2))); }
IMP(msvcrt, freopen_s) { u64 g = stream_reopen(c, ARG(1), GSTR(ARG(2)), ARG(3)); if (ARG(0)) MP(ARG(0)) = g; RET(g ? 0 : M32(THREAD(c)->teb + TEB_ERRNO)); }   // (&stream, name, mode, stream)
// temporary files: names in C:\WINDOWS\Temp that no file has; tmpfile's is opened "w+b" (and, unlike Windows',
// stays after it is closed)
static void temp_name(char *b, size_t cap) {
  static u32 seq;
  for (;;) { snprintf(b, cap, "C:\\WINDOWS\\Temp\\s%u.tmp", __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED)); if (!vfs_stat(b, 0)) return; }
}
IMP(msvcrt, tmpnam) { // (buffer of L_tmpnam (260) or 0): the name, in the buffer or in the runtime's own
  static u64 own; if (!own) own = (uptr)calloc(1, 260);
  u64 b = ARG(0) ? ARG(0) : own; temp_name(GSTR(b), 260); RET(b);
}
IMP(msvcrt, tmpfile) { char b[260]; temp_name(b, sizeof b); RET(stream_open(c, b, "w+b")); }
// no command processor, so no other program runs: system(0) says there is none; a command fails with ENOENT
IMP(msvcrt, system) { if (!ARG(0)) { set_errno(c, 2); RET(0); return; } rt_log("msvcrt: system \"%s\": other programs are not started", GSTR(ARG(0))); set_errno(c, 2); RET(-1); }
IMP(msvcrt, _popen) { rt_log("msvcrt: _popen \"%s\": other programs are not started", ARG(0) ? GSTR(ARG(0)) : ""); set_errno(c, 2); RET(0); }
IMP(msvcrt, _pclose) { set_errno(c, 22); RET(-1); }   // EINVAL: no stream _popen made
IMP(msvcrt, fflush) { RET(0); }
IMP(msvcrt, setvbuf) { RET(0); }
IMP(msvcrt, setbuf) { }
IMP(msvcrt, _fileno) { Stream *s = FILEARG(0); RET(s ? (u64)s->fd : (u64)-1); }
// (descriptor, descriptor 2): descriptor 2 names the first one's file, after what it named is closed. 0, or -1 and
// EBADF: the first is not open on a file (a host's standard descriptor is not duplicated here), or the second is
// out of range
IMP(msvcrt, _dup2) {
  s32 a = (s32)ARG(0), b = (s32)ARG(1);
  pthread_mutex_lock(&fd_lock);
  VFile *f = fd_file(a), *old = 0;
  if (f && b >= 0 && b < MAX_FDS) { old = fds[b]; fds[b] = f; fd_append[b] = fd_append[a]; fd_text[b] = fd_text[a]; }
  pthread_mutex_unlock(&fd_lock);
  if (!f || b < 0 || b >= MAX_FDS) { set_errno(c, 9); RET(-1); return; }
  if (old && old != f) vf_release(old);
  RET(0);
}
// (descriptor, _O_TEXT 0x4000 or _O_BINARY 0x8000): what it was. The host's standard ones stay as they are
IMP(msvcrt, _setmode) {
  s32 fd = (s32)ARG(0); u32 mode = (u32)ARG(1); if (!fd_file(fd)) { RET(0x4000); return; }
  u32 old = fd_text[fd] ? 0x4000 : 0x8000; fd_text[fd] = (u8)text_flags(mode, fd_text[fd]);
  RET(old);
}
u64 rt_std_handle(int fd);
// (handle, flags): a standard handle's descriptor. A file's handle gets none here: -1 and EBADF
IMP(msvcrt, _open_osfhandle) {
  for (int fd = 0; fd < 3; fd++) if (ARG(0) == rt_std_handle(fd)) { RET(fd); return; }
  rt_log("_open_osfhandle: a descriptor for a file's handle is not made"); set_errno(c, 9); RET(-1);
}
IMP(msvcrt, _get_osfhandle) { s32 fd = (s32)ARG(0); RET(fd >= 0 && fd <= 2 ? rt_std_handle(fd) : 0xFFFFFFFFFFFFFFFFull); }
// _fstat64 and _fstat64i32 (descriptor, buffer): a file's descriptor, a regular file (0x8000) of its size and its time,
// the one _stat64 gives for its name; 0 to 2 that are no file, a character device; any other, -1 and EBADF. The two
// buffers are _stat64's and _stat64i32's (below)
static int fstat_into(Cpu *c, s32 fd, u64 st, int i32) {
  VFile *f = fd_file(fd); memset((void *)GP(st), 0, i32 ? 48 : 56);   // (all 0 with an error too)
  if (!f && (fd < 0 || fd > 2)) { set_errno(c, 9); return -1; }   // EBADF
  M16(st + 6) = f ? 0x8000 : 0x2000;
  if (!f) return 0;
  u64 t = (vfs_mtime(f) - 116444736000000000ull) / 10000000; M16(st + 8) = 1;
  if (i32) { M32(st + 20) = (u32)vfs_size(f); M64(st + 24) = M64(st + 32) = M64(st + 40) = t; }
  else { M64(st + 24) = vfs_size(f); M64(st + 32) = M64(st + 40) = M64(st + 48) = t; }
  return 0;
}
IMP(msvcrt, _fstat64) { RET((s64)fstat_into(c, (s32)ARG(0), ARG(1), 0)); }
IMP(msvcrt, _fstat64i32) { RET((s64)fstat_into(c, (s32)ARG(0), ARG(1), 1)); }
IMP(msvcrt, _filelengthi64) { VFile *f = fd_file((s32)ARG(0)); if (!f) { set_errno(c, 9); RET64(-1); return; } RET64(vfs_size(f)); }
// (descriptor, offset, SEEK_SET 0 / SEEK_CUR 1 / SEEK_END 2): the new position, or -1 and EBADF or EINVAL
IMP(msvcrt, _lseeki64) {
  VFile *f = fd_file((s32)ARG(0)); s64 off = (s64)ARG64(1); u32 how = (u32)AFTER64(2);
  if (!f) { set_errno(c, 9); RET64(-1); return; }
  s64 base = how == 0 ? 0 : how == 1 ? (s64)*vfs_pos(f) : how == 2 ? (s64)vfs_size(f) : -1;
  if (base < 0 || base + off < 0) { set_errno(c, 22); RET64(-1); return; }
  *vfs_pos(f) = (u64)(base + off); RET64(base + off);
}
// the same with 32-bit offsets and sizes (long)
IMP(msvcrt, _lseek) {
  VFile *f = fd_file((s32)ARG(0)); s64 off = (s32)ARG(1); u32 how = (u32)ARG(2);
  if (!f) { set_errno(c, 9); RET(-1); return; }
  s64 base = how == 0 ? 0 : how == 1 ? (s64)*vfs_pos(f) : how == 2 ? (s64)vfs_size(f) : -1;
  if (base < 0 || base + off < 0) { set_errno(c, 22); RET(-1); return; }
  *vfs_pos(f) = (u64)(base + off); RET(base + off);
}
IMP(msvcrt, _filelength) { VFile *f = fd_file((s32)ARG(0)); if (!f) { set_errno(c, 9); RET(-1); return; } RET(vfs_size(f)); }
IMP(ucrtbase, _tell) { VFile *f = fd_file((s32)ARG(0)); if (!f) { set_errno(c, 9); RET(-1); return; } RET((u32)*vfs_pos(f)); }
IMP(msvcrt, _write) {
  s32 fd = (s32)ARG(0);
  if (!fd_file(fd) && (fd < 0 || fd > 2)) { set_errno(c, 9); RET(-1); return; }   // EBADF
  s64 n = fd_write(fd, (void *)GP(ARG(1)), (u32)ARG(2)); if (n < 0) set_errno(c, 13); RET(n);
}
IMP(msvcrt, _read) {
  s32 fd = (s32)ARG(0);
  if (!fd_file(fd) && (fd < 0 || fd > 2)) { set_errno(c, 9); RET(-1); return; }   // EBADF
  s64 n = fd_read(fd, (void *)GP(ARG(1)), (u32)ARG(2)); if (n < 0) set_errno(c, 13); RET(n);
}
IMP(msvcrt, fwrite) {
  Stream *s = FILEARG(3); u64 n = ARG(1) * ARG(2);
  if (!s || !n) { RET(0); return; }
  int k = swrite(s, (void *)GP(ARG(0)), (u32)n);
  RET(k < 0 ? 0 : (u64)k / ARG(1));
}
IMP(msvcrt, fread) {
  Stream *s = FILEARG(3); u64 n = ARG(1) * ARG(2), got = 0;
  if (!s || !n) { RET(0); return; }
  u8 *p = (u8 *)GP(ARG(0));
  if (s->unget >= 0) { p[got++] = (u8)s->unget; s->unget = -1; }
  while (got < n) { int k = sread(s, p + got, (u32)(n - got)); if (k <= 0) { s->eof = 1; break; } got += (u64)k; }
  RET(got / ARG(1));
}
IMP(msvcrt, fputc) { Stream *s = FILEARG(1); RET(s ? (s64)sputc(s, (int)ARG(0)) : -1); }
IMP(msvcrt, putc) { Stream *s = FILEARG(1); RET(s ? (s64)sputc(s, (int)ARG(0)) : -1); }
// wide characters: two bytes in a binary stream; one in a text stream, through the "C" locale (a character above
// 255 is EILSEQ). WEOF is 0xFFFF
static u32 sputwc(Cpu *c, Stream *s, u16 ch) {
  if (!s) return 0xFFFF;
  if (stream_binary(s)) { u8 b[2] = {(u8)ch, (u8)(ch >> 8)}; return swrite(s, b, 2) == 2 ? ch : 0xFFFF; }
  if (ch > 255) { M32(THREAD(c)->teb + TEB_ERRNO) = 42; return 0xFFFF; }
  return sputc(s, ch) < 0 ? 0xFFFF : ch;
}
static u32 sgetwc(Stream *s) {
  if (!s) return 0xFFFF;
  int a = sgetc(s); if (a < 0) return 0xFFFF;
  if (!stream_binary(s)) return (u32)a;
  int b = sgetc(s); return b < 0 ? 0xFFFF : (u32)(a | b << 8);
}
IMP(msvcrt, putwc) { RET(sputwc(c, FILEARG(1), (u16)ARG(0))); }
IMP(msvcrt, fputwc) { RET(sputwc(c, FILEARG(1), (u16)ARG(0))); }
IMP(msvcrt, fputws) { // (text, stream): as fputwc each, in one write
  const u16 *p = GWSTR(ARG(0)); Stream *s = FILEARG(1); u32 n = 0, k = 0; if (!s) { RET(-1); return; }
  while (p[n]) n++;
  if (stream_binary(s)) { RET(swrite(s, p, 2 * n) == (int)(2 * n) ? 0 : -1); return; }
  u8 *b = malloc((size_t)n + 1); if (!b) { RET(-1); return; }
  while (k < n && p[k] < 256) { b[k] = (u8)p[k]; k++; }
  int ok = swrite(s, b, k) == (int)k; free(b);
  if (k < n) { M32(THREAD(c)->teb + TEB_ERRNO) = 42; ok = 0; }   // EILSEQ
  RET(ok ? 0 : -1);
}
IMP(msvcrt, fputs) { Stream *s = FILEARG(1); RET(s && swrite(s, GSTR(ARG(0)), (u32)strlen(GSTR(ARG(0)))) >= 0 ? 0 : -1); }
IMP(msvcrt, puts) { const char *p = GSTR(ARG(0)); fd_write(1, p, (u32)strlen(p)); fd_write(1, "\n", 1); RET(0); }
IMP(msvcrt, getc) { Stream *s = FILEARG(0); RET(s ? (s64)sgetc(s) : -1); }
IMP(msvcrt, getchar) { Stream *s = stream(iob); RET(s ? (s64)sgetc(s) : -1); }   // stdin
IMP(msvcrt, fgetc) { Stream *s = FILEARG(0); RET(s ? (s64)sgetc(s) : -1); }
IMP(msvcrt, getwc) { RET(sgetwc(FILEARG(0))); }
IMP(msvcrt, fgetwc) { RET(sgetwc(FILEARG(0))); }
IMP(msvcrt, ungetc) { Stream *s = FILEARG(1); if (s && (s32)ARG(0) != -1) { s->unget = (u8)ARG(0); s->eof = 0; RET((u8)ARG(0)); } else RET(-1); }
IMP(msvcrt, ungetwc) { Stream *s = FILEARG(1); if (s && (u16)ARG(0) != 0xFFFF) { s->unget = (u8)ARG(0); RET((u16)ARG(0)); } else RET(0xFFFF); }
IMP(msvcrt, feof) { Stream *s = FILEARG(0); RET(s && s->eof); }
IMP(msvcrt, ferror) { Stream *s = FILEARG(0); RET(s && s->err); }
IMP(msvcrt, fgetpos) { Stream *s = stream(ARG(0)); if (!s || !s->vf || !ARG(1)) { RET(-1); return; } M64(ARG(1)) = *vfs_pos(s->vf) - (s->unget >= 0); RET(0); } // fpos_t: a 64-bit offset
IMP(msvcrt, fsetpos) { Stream *s = stream(ARG(0)); if (!s || !s->vf || !ARG(1)) { RET(-1); return; } *vfs_pos(s->vf) = M64(ARG(1)); s->unget = -1; RET(0); }
IMP(msvcrt, vfprintf) { Stream *s = FILEARG(0); if (!s) { RET(-1); return; } Sink o = {0, 0, 0, s}; Args a = {c, 0, ARG(2), 1}; format(&o, GSTR(ARG(1)), &a); RET(o.len); }
IMP(msvcrt, fprintf) { Stream *s = FILEARG(0); if (!s) { RET(-1); return; } Sink o = {0, 0, 0, s}; Args a = {c, 2, 0, 1}; format(&o, GSTR(ARG(1)), &a); RET(o.len); }
IMP(msvcrt, printf) { Sink o = {0, 0, 0, &streams[1]}; Args a = {c, 1, 0, 1}; format(&o, GSTR(ARG(0)), &a); RET(o.len); }
IMP(msvcrt, vprintf) { Sink o = {0, 0, 0, &streams[1]}; Args a = {c, 0, ARG(1), 1}; format(&o, GSTR(ARG(0)), &a); RET(o.len); }
IMP(msvcrt, _vscprintf) { Sink o = {0}; Args a = {c, 0, ARG(1), 1}; format(&o, GSTR(ARG(0)), &a); RET(o.len); }
// msvcrt: -1 and no terminator when the text does not fit
IMP(msvcrt, _vsnprintf) {
  Sink o = {GSTR(ARG(0)), ARG(1), 0, 0}; Args a = {c, 0, ARG(3), 1}; format(&o, GSTR(ARG(2)), &a);
  if (o.len < ARG(1)) { GSTR(ARG(0))[o.len] = 0; RET(o.len); } else RET(-1);
}
IMP(msvcrt, _snprintf) {
  Sink o = {GSTR(ARG(0)), ARG(1), 0, 0}; Args a = {c, 3, 0, 1}; format(&o, GSTR(ARG(2)), &a);
  if (o.len < ARG(1)) { GSTR(ARG(0))[o.len] = 0; RET(o.len); } else RET(-1);
}
// user32's wsprintfA: printf's conversions (Windows' own has fewer, and no floating point), at most 1024 characters
IMP(user32, wsprintfA) { Sink o = {GSTR(ARG(0)), 1023, 0, 0}; Args a = {c, 2, 0, 1}; format(&o, GSTR(ARG(1)), &a); u64 n = o.len < 1023 ? o.len : 1023; GSTR(ARG(0))[n] = 0; RET(n); }
IMP(msvcrt, sprintf) { Sink o = {GSTR(ARG(0)), (size_t)-1, 0, 0}; Args a = {c, 2, 0, 1}; format(&o, GSTR(ARG(1)), &a); GSTR(ARG(0))[o.len] = 0; RET(o.len); }
IMP(msvcrt, vsprintf) { Sink o = {GSTR(ARG(0)), (size_t)-1, 0, 0}; Args a = {c, 0, ARG(2), 1}; format(&o, GSTR(ARG(1)), &a); GSTR(ARG(0))[o.len] = 0; RET(o.len); }

// ---- shell32 ----
// (line, &count): a block with the pointers, a null one after them, and the words. The program's name ends at its closing quote
// or at a blank, and backslashes in it are nothing special. After it, blanks end a word outside quotes; of 2n backslashes
// before a quote n stay, and one more makes the quote a character; the third of quotes in a row is a character and closes them
static int blank(u32 u) { return u == ' ' || u == '\t'; }
IMP(shell32, CommandLineToArgvW) {
  if (!ARG(0) || !ARG(1)) { SET_LAST_ERROR(87); RET(0); return; }   // ERROR_INVALID_PARAMETER
  const wchar16 *s = GWSTR(ARG(0)); wchar16 *own = 0;
  if (!*s) s = own = rt_widen_guest(rt_command_line);   // (an empty line is this program's name)
  size_t len = 0; while (s[len]) len++;
  size_t most = len / 2 + 2; u32 n = 1;                 // (each word after the name has a character and a blank or two quotes)
  u8 *blk = calloc(1, PTR_SIZE * (most + 1) + 2 * (len + 2)); if (!blk) { free(own); SET_LAST_ERROR(8); RET(0); return; }
  wchar16 *w = (wchar16 *)(blk + PTR_SIZE * (most + 1)); MP((uptr)blk) = (uptr)w;
  if (*s == '"') { for (s++; *s && *s != '"';) *w++ = *s++; if (*s) s++; } else while (*s && !blank(*s)) *w++ = *s++;
  for (w++; !own; w++) {
    while (blank(*s)) s++;
    if (!*s) break;
    MP((uptr)blk + PTR_SIZE * n++) = (uptr)w;
    for (int quoted = 0; *s && (quoted || !blank(*s));) {
      u32 back = 0, run = (u32)quoted; for (; *s == '\\'; s++) back++;
      if (*s != '"') { while (back--) *w++ = '\\'; if (*s && (quoted || !blank(*s))) *w++ = *s++; continue; }
      for (u32 k = back / 2; k; k--) *w++ = '\\';
      if (back & 1) *w++ = *s++;
      for (; *s == '"'; s++) if (++run == 3) { *w++ = '"'; run = 0; }
      quoted = run == 1;
    }
  }
  free(own); M32(ARG(1)) = n; RET((uptr)blk);
}

// ---- the rest of the C math library (DA / FA / DRET / FRET in rt.h: the argument and result registers of each width) ----
// (written out: tools/build-app.sh finds runtime functions by their IMP lines)
IMP(msvcrt, sin) { DRET(sin(DA(0))); }
IMP(msvcrt, sinf) { FRET(sinf(FA(0))); }
IMP(msvcrt, cos) { DRET(cos(DA(0))); }
IMP(msvcrt, cosf) { FRET(cosf(FA(0))); }
IMP(msvcrt, tan) { DRET(tan(DA(0))); }
IMP(msvcrt, tanf) { FRET(tanf(FA(0))); }
IMP(msvcrt, asin) { DRET(asin(DA(0))); }
IMP(msvcrt, asinf) { FRET(asinf(FA(0))); }
IMP(msvcrt, acos) { DRET(acos(DA(0))); }
IMP(msvcrt, acosf) { FRET(acosf(FA(0))); }
IMP(msvcrt, atan) { DRET(atan(DA(0))); }
IMP(msvcrt, atanf) { FRET(atanf(FA(0))); }
IMP(msvcrt, sinh) { DRET(sinh(DA(0))); }
IMP(msvcrt, sinhf) { FRET(sinhf(FA(0))); }
IMP(msvcrt, cosh) { DRET(cosh(DA(0))); }
IMP(msvcrt, coshf) { FRET(coshf(FA(0))); }
IMP(msvcrt, tanh) { DRET(tanh(DA(0))); }
IMP(msvcrt, tanhf) { FRET(tanhf(FA(0))); }
IMP(msvcrt, asinh) { DRET(asinh(DA(0))); }
IMP(msvcrt, asinhf) { FRET(asinhf(FA(0))); }
IMP(msvcrt, acosh) { DRET(acosh(DA(0))); }
IMP(msvcrt, acoshf) { FRET(acoshf(FA(0))); }
IMP(msvcrt, atanh) { DRET(atanh(DA(0))); }
IMP(msvcrt, atanhf) { FRET(atanhf(FA(0))); }
IMP(msvcrt, exp2) { DRET(exp2(DA(0))); }
IMP(msvcrt, exp2f) { FRET(exp2f(FA(0))); }
IMP(msvcrt, log2) { DRET(log2(DA(0))); }
IMP(msvcrt, log2f) { FRET(log2f(FA(0))); }
IMP(msvcrt, log1p) { DRET(log1p(DA(0))); }
IMP(msvcrt, log1pf) { FRET(log1pf(FA(0))); }
IMP(msvcrt, expm1) { DRET(expm1(DA(0))); }
IMP(msvcrt, expm1f) { FRET(expm1f(FA(0))); }
IMP(msvcrt, cbrt) { DRET(cbrt(DA(0))); }
IMP(msvcrt, cbrtf) { FRET(cbrtf(FA(0))); }
IMP(msvcrt, round) { DRET(round(DA(0))); }
IMP(msvcrt, roundf) { FRET(roundf(FA(0))); }
IMP(msvcrt, trunc) { DRET(trunc(DA(0))); }
IMP(msvcrt, truncf) { FRET(truncf(FA(0))); }
IMP(msvcrt, rint) { DRET(rint(DA(0))); }
IMP(msvcrt, rintf) { FRET(rintf(FA(0))); }
IMP(msvcrt, nearbyint) { DRET(nearbyint(DA(0))); }
IMP(msvcrt, nearbyintf) { FRET(nearbyintf(FA(0))); }
IMP(msvcrt, fabs) { DRET(fabs(DA(0))); }
IMP(msvcrt, fabsf) { FRET(fabsf(FA(0))); }
IMP(msvcrt, erf) { DRET(erf(DA(0))); }
IMP(msvcrt, erff) { FRET(erff(FA(0))); }
IMP(msvcrt, erfc) { DRET(erfc(DA(0))); }
IMP(msvcrt, erfcf) { FRET(erfcf(FA(0))); }
IMP(msvcrt, tgamma) { DRET(tgamma(DA(0))); }
IMP(msvcrt, tgammaf) { FRET(tgammaf(FA(0))); }
IMP(msvcrt, lgamma) { DRET(lgamma(DA(0))); }
IMP(msvcrt, lgammaf) { FRET(lgammaf(FA(0))); }
IMP(msvcrt, floorf) { FRET(floorf(FA(0))); }
IMP(msvcrt, ceilf) { FRET(ceilf(FA(0))); }
IMP(msvcrt, sqrtf) { FRET(sqrtf(FA(0))); }
IMP(msvcrt, expf) { FRET(expf(FA(0))); }
IMP(msvcrt, logf) { FRET(logf(FA(0))); }
IMP(msvcrt, log10f) { FRET(log10f(FA(0))); }
IMP(msvcrt, atan2) { DRET(atan2(DA(0), DA(1))); }
IMP(msvcrt, atan2f) { FRET(atan2f(FA(0), FA(1))); }
IMP(msvcrt, fmod) { DRET(fmod(DA(0), DA(1))); }
IMP(msvcrt, fmodf) { FRET(fmodf(FA(0), FA(1))); }
IMP(msvcrt, hypot) { DRET(hypot(DA(0), DA(1))); }
IMP(msvcrt, hypotf) { FRET(hypotf(FA(0), FA(1))); }
IMP(msvcrt, fmin) { DRET(fmin(DA(0), DA(1))); }
IMP(msvcrt, fminf) { FRET(fminf(FA(0), FA(1))); }
IMP(msvcrt, fmax) { DRET(fmax(DA(0), DA(1))); }
IMP(msvcrt, fmaxf) { FRET(fmaxf(FA(0), FA(1))); }
IMP(msvcrt, copysign) { DRET(copysign(DA(0), DA(1))); }
IMP(msvcrt, copysignf) { FRET(copysignf(FA(0), FA(1))); }
IMP(msvcrt, remainder) { DRET(remainder(DA(0), DA(1))); }
IMP(msvcrt, remainderf) { FRET(remainderf(FA(0), FA(1))); }
IMP(msvcrt, fdim) { DRET(fdim(DA(0), DA(1))); }
IMP(msvcrt, fdimf) { FRET(fdimf(FA(0), FA(1))); }
IMP(msvcrt, nextafter) { DRET(nextafter(DA(0), DA(1))); }
IMP(msvcrt, nextafterf) { FRET(nextafterf(FA(0), FA(1))); }
IMP(msvcrt, powf) { FRET(powf(FA(0), FA(1))); }
IMP(msvcrt, _hypot) { DRET(hypot(DA(0), DA(1))); }
IMP(msvcrt, _hypotf) { FRET(hypotf(FA(0), FA(1))); }
IMP(msvcrt, _copysign) { DRET(copysign(DA(0), DA(1))); }
IMP(msvcrt, ldexpf) { FRET(ldexpf(FA(0), (int)FA_INT(1))); }
IMP(msvcrt, frexp) { int e; DRET(frexp(DA(0), &e)); M32(DA_INT(1)) = (u32)e; }
IMP(msvcrt, modf) { double ip; DRET(modf(DA(0), &ip)); MF64(DA_INT(1)) = ip; }
IMP(msvcrt, modff) { float ip; FRET(modff(FA(0), &ip)); MF32(FA_INT(1)) = ip; }
IMP(msvcrt, lround) { RET((s64)(s32)lround(DA(0))); }
IMP(msvcrt, lroundf) { RET((s64)(s32)lroundf(FA(0))); }
IMP(msvcrt, llround) { RET64((u64)llround(DA(0))); }
IMP(msvcrt, lrint) { RET((s64)(s32)lrint(DA(0))); }
IMP(msvcrt, lrintf) { RET((s64)(s32)lrintf(FA(0))); }
// wide character classes ("C" locale: ASCII only, as the narrow ones)
IMP(msvcrt, iswspace) { u32 ch = (u16)ARG(0); RET(ch < 128 && isspace((int)ch)); }
IMP(msvcrt, iswalpha) { u32 ch = (u16)ARG(0); RET(ch < 128 && isalpha((int)ch)); }
IMP(msvcrt, iswdigit) { u32 ch = (u16)ARG(0); RET(ch < 128 && isdigit((int)ch)); }
IMP(msvcrt, iswalnum) { u32 ch = (u16)ARG(0); RET(ch < 128 && isalnum((int)ch)); }
IMP(msvcrt, iswupper) { u32 ch = (u16)ARG(0); RET(ch < 128 && isupper((int)ch)); }
IMP(msvcrt, iswlower) { u32 ch = (u16)ARG(0); RET(ch < 128 && islower((int)ch)); }
IMP(msvcrt, iswpunct) { u32 ch = (u16)ARG(0); RET(ch < 128 && ispunct((int)ch)); }
IMP(msvcrt, iswxdigit) { u32 ch = (u16)ARG(0); RET(ch < 128 && isxdigit((int)ch)); }
IMP(msvcrt, iswprint) { u32 ch = (u16)ARG(0); RET(ch >= 32 && ch != 127); }

// ---- the floating-point control word, in the C runtime's own bit layout (float.h's _MCW_*), on the x87's ----
static u32 cw_from_fcw(u16 f) {
  u32 c = 0;
  if (f & 0x01) c |= 0x10; if (f & 0x02) c |= 0x80000; if (f & 0x04) c |= 0x08; if (f & 0x08) c |= 0x04; if (f & 0x10) c |= 0x02; if (f & 0x20) c |= 0x01;
  c |= (u32)((f >> 10) & 3) << 8;                                          // rounding: near, down, up, chop in both
  u32 pc = (f >> 8) & 3; c |= pc == 0 ? 0x20000 : pc == 2 ? 0x10000 : 0;   // precision: _PC_24, _PC_53, _PC_64
  return c;
}
static u16 fcw_from_cw(u32 c, u16 f) {
  f &= (u16)~0x0F3F;
  if (c & 0x10) f |= 0x01; if (c & 0x80000) f |= 0x02; if (c & 0x08) f |= 0x04; if (c & 0x04) f |= 0x08; if (c & 0x02) f |= 0x10; if (c & 0x01) f |= 0x20;
  f |= (u16)(((c >> 8) & 3) << 10);
  u32 pc = c & 0x30000; f |= (u16)((pc == 0x20000 ? 0 : pc == 0x10000 ? 2 : 3) << 8);
  return f;
}
static u32 control87(Cpu *c, u32 value, u32 mask) {
  u32 cw = (cw_from_fcw(c->fcw) & ~mask) | (value & mask);
  c->fcw = fcw_from_cw(cw, c->fcw);
  return cw_from_fcw(c->fcw);
}
IMP(msvcrt, _control87) { RET(control87(c, (u32)ARG(0), (u32)ARG(1))); }
IMP(msvcrt, _controlfp) { RET(control87(c, (u32)ARG(0), (u32)ARG(1) & ~0x80000u)); } // not the denormal mask
IMP(msvcrt, _controlfp_s) { u32 v = control87(c, (u32)ARG(1), (u32)ARG(2) & ~0x80000u); if (ARG(0)) M32(ARG(0)) = v; RET(0); }

// ---- for 64-bit apps too (ezEngine, Lua): conversions, time, files by name, the folder ----
IMP(msvcrt, wcstombs) { // (dst, src, bytes): code page 1252's first 256 characters are Latin-1's
  const wchar16 *s = GWSTR(ARG(1)); u64 n = ARG(2), k = 0;
  for (; s[k]; k++) { if (s[k] > 255) { RET(-1); return; } if (ARG(0)) { if (k >= n) break; M8(ARG(0) + k) = (u8)s[k]; } }
  if (ARG(0) && k < n) M8(ARG(0) + k) = 0;
  RET(k);
}

// (key, base, count, size, compare): a binary search with the app's comparison of the key and an item
IMP(msvcrt, bsearch) {
  u64 lo = 0, hi = ARG(2), size = ARG(3);
  while (lo < hi) {
    u64 mid = lo + (hi - lo) / 2, at = ARG(1) + mid * size; s32 r = (s32)rt_guest_call(c, ARG(4), ARG(0), at, 0, 0);
    if (!r) { RET(at); return; }
    if (r < 0) hi = mid; else lo = mid + 1;
  }
  RET(0);
}
IMP(msvcrt, mbstowcs) { // (dst, src, count): code page 1252's first 256 characters are Latin-1's
  const u8 *s = (const u8 *)GSTR(ARG(1)); u64 n = ARG(2), k = 0;
  for (; s[k]; k++) if (ARG(0)) { if (k >= n) break; M16(ARG(0) + 2 * k) = s[k]; }
  if (ARG(0) && k < n) M16(ARG(0) + 2 * k) = 0;
  RET(k);
}

// ---- strings and characters (the "C" locale) ----
IMP(msvcrt, strspn) { RET(strspn(GSTR(ARG(0)), GSTR(ARG(1)))); }
IMP(msvcrt, strpbrk) { char *p = strpbrk(GSTR(ARG(0)), GSTR(ARG(1))); RET(p ? ARG(0) + (u64)(p - GSTR(ARG(0))) : 0); }
// strpbrk for text in the multibyte code page, which is the system's ANSI one: 65001 or 1252 here (GetACP). Neither has a
// lead byte in the C runtime's sense (_ismbblead), so it goes byte by byte too. Without a text or a
// set: EINVAL, as the reference has it (a program that did it on Windows, in a code page without lead bytes, ended there)
IMP(msvcrt, _mbspbrk) {
  if (!ARG(0) || !ARG(1)) { set_errno(c, 22); RET(0); return; }
  char *p = strpbrk(GSTR(ARG(0)), GSTR(ARG(1))); RET(p ? ARG(0) + (u64)(p - GSTR(ARG(0))) : 0);
}
IMP(msvcrt, ispunct) { s32 v = (s32)ARG(0); RET(v >= 0 && v < 128 && ispunct(v) ? 0x10 : 0); }
IMP(msvcrt, isgraph) { s32 v = (s32)ARG(0); RET(v >= 0 && v < 128 && isgraph(v) ? 0x157 : 0); }
IMP(msvcrt, iscntrl) { s32 v = (s32)ARG(0); RET(v >= 0 && v < 128 && iscntrl(v) ? 0x20 : 0); }
// (dst, size, src, count): at most count characters (_TRUNCATE, the largest size_t: what fits) and a zero; 0, EINVAL 22 or ERANGE 34
IMP(msvcrt, strncpy_s) {
  u64 d = ARG(0), size = ARG(1), n = ARG(3);
  if (!d || !size) { RET(22); return; }
  if (!ARG(2)) { M8(d) = 0; RET(22); return; }
  const char *s = GSTR(ARG(2)); u64 l = strnlen(s, n == GUEST_SIZE_MAX ? size : n);
  if (l >= size) { if (n == GUEST_SIZE_MAX) { memcpy(GSTR(d), s, size - 1); M8(d + size - 1) = 0; RET(80); return; } M8(d) = 0; RET(34); return; }   // STRUNCATE 80
  memcpy(GSTR(d), s, l); M8(d + l) = 0; RET(0);
}

// ---- time: __time64_t is seconds since 1970; the local time's zone: rt/zone.c ----
static s64 unix_now(void) { return (s64)(rt_now_us() / 1000000); }
static void tm_to_guest(const struct tm *t, u64 g) { int *f = (int *)GP(g); f[0] = t->tm_sec; f[1] = t->tm_min; f[2] = t->tm_hour; f[3] = t->tm_mday; f[4] = t->tm_mon; f[5] = t->tm_year; f[6] = t->tm_wday; f[7] = t->tm_yday; f[8] = t->tm_isdst; }
IMP(msvcrt, _time64) { s64 t = unix_now(); if (ARG(0)) M64(ARG(0)) = (u64)t; RET64(t); }
IMP(msvcrt, _gmtime64_s) { // (tm *, &time): 0 or EINVAL
  if (!ARG(0) || !ARG(1) || (s64)M64(ARG(1)) < 0) { if (ARG(0)) memset((void *)GP(ARG(0)), 0xFF, 36); RET(22); return; }
  time_t v = (time_t)M64(ARG(1)); struct tm t; gmtime_r(&v, &t); tm_to_guest(&t, ARG(0)); RET(0);
}
static struct tm local_tm(s64 v) { int summer; time_t l = (time_t)(v - rt_zone_bias(v, &summer) * 60); struct tm t; gmtime_r(&l, &t); t.tm_isdst = summer; return t; }   // (with that date's offset)
IMP(msvcrt, _localtime64_s) { // (tm *, &time): 0 or EINVAL
  if (!ARG(0) || !ARG(1) || (s64)M64(ARG(1)) < 0) { if (ARG(0)) memset((void *)GP(ARG(0)), 0xFF, 36); RET(22); return; }
  struct tm t = local_tm((s64)M64(ARG(1))); tm_to_guest(&t, ARG(0)); RET(0);
}
static u64 tm_buffer(void) { static __thread u64 b; if (!b) b = (uptr)calloc(1, 36); return b; }   // the thread's, as the CRT's
IMP(msvcrt, _gmtime64) { if (!ARG(0) || (s64)M64(ARG(0)) < 0) { RET(0); return; } time_t v = (time_t)M64(ARG(0)); struct tm t; gmtime_r(&v, &t); u64 b = tm_buffer(); tm_to_guest(&t, b); RET(b); }
IMP(msvcrt, _localtime64) { if (!ARG(0) || (s64)M64(ARG(0)) < 0) { RET(0); return; } struct tm t = local_tm((s64)M64(ARG(0))); u64 b = tm_buffer(); tm_to_guest(&t, b); RET(b); }
IMP(msvcrt, _mktime64) { // (tm *, a local time): its fields put right, and the time, or -1
  struct tm t; tm_from_guest(&t, ARG(0)); int summer = t.tm_isdst; t.tm_isdst = 0; s64 v = rt_zone_utc(timegm(&t), summer);
  if (v < 0) { RET64(-1); return; }   // before 1970: as documented
  t = local_tm(v); tm_to_guest(&t, ARG(0)); RET64(v);
}
IMP(msvcrt, _difftime64) { DRET((double)((s64)ARG64(0) - (s64)ARG64(PTR_SIZE == 4 ? 2 : 1))); }
IMP(msvcrt, clock) { RET((s32)(rt_uptime_us() / 1000)); }   // CLOCKS_PER_SEC 1000: since the process started
static u64 asctime_of(const struct tm *t) { // "Sun Dec  6 21:00:00 2026\n" in the thread's buffer
  static __thread u64 b; if (!b) b = (uptr)calloc(1, 32);
  strftime(GSTR(b), 26, "%a %b %e %H:%M:%S %Y\n", t); return b;
}
IMP(msvcrt, asctime) { struct tm t; tm_from_guest(&t, ARG(0)); RET(asctime_of(&t)); }   // (tm *)
IMP(msvcrt, _ctime64) { // (&time): asctime of the local time, or 0
  if (!ARG(0) || (s64)M64(ARG(0)) < 0) { M32(THREAD(c)->teb + TEB_ERRNO) = 22; RET(0); return; }
  struct tm t = local_tm((s64)M64(ARG(0))); RET(asctime_of(&t));
}
IMP(msvcrt, _utime64) { RET(0); }   // (path, times): the times are not kept

// ---- files by name: _stat64 (56 bytes: mode at +6, size at +24, times at +32) and _stat64i32 (48: size at +20, times at +24) ----
static int stat_into(Cpu *c, const char *path, u64 st, int i32) {
  u64 size = 0; u32 k = vfs_stat(path, &size);
  if (!k) { M32(THREAD(c)->teb + TEB_ERRNO) = 2; return -1; }   // ENOENT
  u64 mt = vfs_time(path); if (!mt) mt = 132000000000000000ull;   // the file's own time, or the fixed one of a folder
  s64 t = (s64)((mt - 116444736000000000ull) / 10000000);
  memset((void *)GP(st), 0, i32 ? 48 : 56);
  M16(st + 6) = k == 2 ? 0x41FF : 0x81B6; M16(st + 8) = 1; M32(st) = 2; M32(st + 16) = 2;   // drive C:
  if (i32) { M32(st + 20) = (u32)size; M64(st + 24) = M64(st + 32) = M64(st + 40) = (u64)t; }
  else { M64(st + 24) = size; M64(st + 32) = M64(st + 40) = M64(st + 48) = (u64)t; }
  return 0;
}
IMP(msvcrt, _stat64) { RET((s64)stat_into(c, GSTR(ARG(0)), ARG(1), 0)); }
IMP(msvcrt, _stat64i32) { RET((s64)stat_into(c, GSTR(ARG(0)), ARG(1), 1)); }
IMP(msvcrt, _wstat64) { char *p = rt_narrow(GWSTR(ARG(0))); RET((s64)stat_into(c, p, ARG(1), 0)); free(p); }
IMP(msvcrt, _wstat64i32) { char *p = rt_narrow(GWSTR(ARG(0))); RET((s64)stat_into(c, p, ARG(1), 1)); free(p); }
// ---- streams ----
IMP(msvcrt, fgets) { // (buffer, size, stream): a line with its '\n', or what is left; 0 at the end
  Stream *s = FILEARG(2); s32 n = (s32)ARG(1); u64 b = ARG(0); s32 k = 0;
  if (!s || n <= 0) { RET(0); return; }
  while (k < n - 1) { int v = sgetc(s); if (v < 0) break; M8(b + k++) = (u8)v; if (v == '\n') break; }
  if (!k) { RET(0); return; }
  M8(b + k) = 0; RET(b);
}
IMP(msvcrt, clearerr) { Stream *s = FILEARG(0); if (s) s->eof = s->err = 0; }
// ---- the process's folder and environment: the current folder is the runtime's (GetCurrentDirectoryW's) ----
IMP(msvcrt, _wgetcwd) { // (buffer or 0, size)
  char d[1024]; wchar16 w[1024]; vfs_cwd(d, sizeof d); u64 l = rt_widen(d, w, 1024), b = ARG(0);
  if (!b) b = (uptr)malloc(2 * (l + 1 > ARG(1) ? l + 1 : ARG(1)));
  else if (ARG(1) <= l) { M32(THREAD(c)->teb + TEB_ERRNO) = 34; RET(0); return; }
  memcpy((void *)GP(b), w, 2 * (l + 1));
  RET(b);
}
IMP(msvcrt, _getcwd) { // (buffer or 0, size): the same in UTF-8, as the narrow file functions take names
  char d[1024]; vfs_cwd(d, sizeof d); u64 l = strlen(d), b = ARG(0); s64 size = (s32)ARG(1);
  if (!b) b = (uptr)malloc((s64)l + 1 > size ? l + 1 : (u64)size);
  else if (size <= (s64)l) { M32(THREAD(c)->teb + TEB_ERRNO) = 34; RET(0); return; }
  memcpy((void *)GP(b), d, l + 1); RET(b);
}
IMP(msvcrt, _wgetenv_s) { if (ARG(0)) M64(ARG(0)) = 0; if (ARG(1) && ARG(2)) M16(ARG(1)) = 0; RET(0); }   // (&length, buffer, size, name): no variables are set
IMP(msvcrt, _wputenv_s) { RET(0); }
IMP(msvcrt, _putenv) { RET(ARG(0) && strchr(GSTR(ARG(0)), '=') ? 0 : -1); }   // ("NAME=value"): accepted, not kept (SetEnvironmentVariableW's too)
IMP(msvcrt, _putenv_s) { RET(ARG(0) && ARG(1) ? 0 : 22); }   // (name, value): EINVAL without them
