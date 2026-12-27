// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit app that calls msvcrt.dll's printf family with its arguments in the call (not through a va_list), more
// than the four that fit in registers, doubles among them, and msvcrt.dll's qsort with comparisons of its own. It
// prints one line per check; the expected output (expected.txt) is what it prints under Wine, less the \r that Wine's
// msvcrt.dll puts before each \n of a stdout in text mode (ours writes the host's console as it is):
//   tools/oracle-wine/oracle.sh run fixtures out/crt64/crt64.exe | tr -d '\r' > fixtures/crt64/expected.txt
// No C runtime of its own: the entry point is ours and every C function comes from msvcrt.dll (build.sh). MinGW's own
// printf goes through vfprintf with a va_list, so an app built against its C runtime does not reach these paths.
// Last, what _fstat64 and _fstat64i32 say of an open file, beside _stat64 and _stat64i32 of its name, and of descriptors
// that are not open. The last two lines are not Wine's: expected.txt has them by hand. errno after those is EBADF (9), as
// Microsoft's page of _fstat64 says (Wine leaves it 0), the buffer is cleared (Wine leaves it as it was), and msvcrt.dll
// has both functions of 48 bytes.
typedef unsigned long long u64; typedef long long s64; typedef unsigned int u32;
__declspec(dllimport) int printf(const char *, ...);
__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) int _snprintf(char *, u64, const char *, ...);
__declspec(dllimport) int fprintf(void *, const char *, ...);
__declspec(dllimport) char *__iob_func(void);   // msvcrt.dll's FILE array: stdin, stdout, stderr, 48 bytes each
__declspec(dllimport) void qsort(void *, u64, u64, int (*)(const void *, const void *));
__declspec(dllimport) int strcmp(const char *, const char *);
__declspec(dllimport) __attribute__((noreturn)) void exit(int);
typedef struct { u32 dev; unsigned short ino, mode; short nlink, uid, gid; u32 rdev; s64 size, atime, mtime, ctime; } Stat64;        // 56 bytes
typedef struct { u32 dev; unsigned short ino, mode; short nlink, uid, gid; u32 rdev; int size; s64 atime, mtime, ctime; } Stat64i32;   // 48 bytes
__declspec(dllimport) int *_errno(void); __declspec(dllimport) s64 _time64(s64 *);
__declspec(dllimport) int _open(const char *, int, ...); __declspec(dllimport) int _write(int, const void *, u32);
__declspec(dllimport) int _close(int); __declspec(dllimport) int _unlink(const char *);
__declspec(dllimport) int _stat64(const char *, Stat64 *); __declspec(dllimport) int _fstat64(int, Stat64 *);
__declspec(dllimport) void *GetModuleHandleA(const char *); __declspec(dllimport) void *GetProcAddress(void *, const char *);
// _stat64i32 and _fstat64i32 are looked for: Wine's msvcrt.dll has neither. Where one is not there, the 48 bytes
// are made of what the one of 56 says, which is what they are on Windows
static int (*stat_i32)(const char *, Stat64i32 *), (*fstat_i32)(int, Stat64i32 *);
static int shorter(int r, const Stat64 *s, Stat64i32 *d) {
  if (!r) { d->dev = s->dev; d->mode = s->mode; d->nlink = s->nlink; d->rdev = s->rdev; d->size = (int)s->size; d->atime = s->atime; d->mtime = s->mtime; d->ctime = s->ctime; }
  return r;
}
static int stat64i32(const char *name, Stat64i32 *d) { Stat64 s; return stat_i32 ? stat_i32(name, d) : shorter(_stat64(name, &s), &s, d); }
static int fstat64i32(int fd, Stat64i32 *d) { Stat64 s; return fstat_i32 ? fstat_i32(fd, d) : shorter(_fstat64(fd, &s), &s, d); }

int _fltused;   // MSVC's compilers ask for it where floating point is used; its C runtime would define it
static volatile double one = 1.0, half = 0.5; // not folded by the compiler
static char buf[512];

static int by_int(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b; return (x > y) - (x < y); }
static int by_int_down(const void *a, const void *b) { return by_int(b, a); }
typedef struct { u32 key; char name[8]; } Item;   // 12 bytes: neither a pointer's size nor a power of two
static int by_key(const void *a, const void *b) { return (int)((const Item *)a)->key - (int)((const Item *)b)->key; }
static int by_string(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static u32 calls; static int counted(const void *a, const void *b) { calls++; return by_int(a, b); }

void start(void) {
  // integers past the four register slots: each must be its own argument, in order
  printf("ints %d %d %d %d %d %d %d %d\n", 1, 2, 3, 4, 5, 6, 7, 8);
  // doubles in the register slots (xmm1 to xmm3 and their integer twins) and on the stack
  printf("doubles %.3f %.3f %.3f %.3f %.3f\n", one, 2 * one, 3 * one, 4 * one, 5 * one);
  // every width and kind mixed: int, double, long long, unsigned, %e, %I64x, %g, %x, a string, a char, flags
  printf("mixed %d|%5.2f|%lld|%u|%e|%I64x|%g|%x|%s|%c|%-6d|%+.3f|%%\n", -7, 3.14159 * one, -1234567890123ll, 4000000000u,
         12345.678 * one, 0x123456789abcdefull, 0.0001 * one, 0xbeef, "str", 'Z', 42, 2 * one);
  { int n = sprintf(buf, "%s=%d, %s=%.2f, %s=%lld, %s=%p", "a", 10, "b", half, "c", (s64)1 << 40, "d", (void *)0x1234);
    printf("sprintf %d [%s]\n", n, buf); }
  { int n = _snprintf(buf, 12, "%d-%d-%d-%d-%d", 111, 222, 333, 444, 555); buf[12] = 0;
    printf("_snprintf %d [%.12s]\n", n, buf); }
  fprintf(__iob_func() + 48, "fprintf %s %d %.1f %s %d\n", "to stdout", 5, 6.5 * one, "and", 7);
  // qsort: ints both ways, 12-byte records, pointers to strings, and the counts that need no comparison
  { int v[] = {42, -3, 17, 0, 99, -50, 17, 8, 1000, -1}; enum { N = sizeof v / sizeof *v };
    qsort(v, N, sizeof *v, by_int); printf("qsort up");
    for (int i = 0; i < N; i++) printf(" %d", v[i]);
    qsort(v, N, sizeof *v, by_int_down); printf("\nqsort down");
    for (int i = 0; i < N; i++) printf(" %d", v[i]);
    printf("\n"); }
  { Item it[] = {{30, "thirty"}, {10, "ten"}, {50, "fifty"}, {20, "twenty"}, {40, "forty"}};
    qsort(it, 5, sizeof *it, by_key); printf("qsort records");
    for (int i = 0; i < 5; i++) printf(" %u:%s", it[i].key, it[i].name);
    printf("\n"); }
  { const char *s[] = {"pear", "apple", "fig", "banana", "cherry", "date"};
    qsort(s, 6, sizeof *s, by_string); printf("qsort strings %s %s %s %s %s %s\n", s[0], s[1], s[2], s[3], s[4], s[5]); }
  // longer arrays (the quicksort's partitions), many equal items, sorted and reversed input, records of 300 bytes
  { static int big[1000]; u32 x = 12345;
    for (int pass = 0; pass < 4; pass++) {
      for (int i = 0; i < 1000; i++) { x = x * 1103515245u + 12345u; big[i] = pass == 0 ? (int)(x >> 16) % 5000 : pass == 1 ? (int)(x >> 16) % 7 : pass == 2 ? i : 1000 - i; }
      qsort(big, 1000, sizeof *big, by_int);
      int ok = 1; u32 sum = 0; for (int i = 0; i < 1000; i++) { if (i && big[i - 1] > big[i]) ok = 0; sum = sum * 31 + (u32)big[i]; }
      printf("qsort 1000 (%s): %s, %08x\n", pass == 0 ? "random" : pass == 1 ? "7 values" : pass == 2 ? "sorted" : "reversed", ok ? "in order" : "NOT in order", sum);
    } }
  { static struct { u32 key; char pad[296]; } rec[40]; u32 x = 7;
    for (int i = 0; i < 40; i++) { x = x * 1103515245u + 12345u; rec[i].key = (x >> 16) % 100; rec[i].pad[0] = (char)i; rec[i].pad[295] = (char)(i ^ 0x5a); }
    qsort(rec, 40, sizeof *rec, by_key);
    int ok = 1; for (int i = 0; i < 40; i++) { if (i && rec[i - 1].key > rec[i].key) ok = 0; if ((char)(rec[i].pad[0] ^ 0x5a) != rec[i].pad[295]) ok = 0; }
    printf("qsort 40 records of %u bytes: %s\n", (u32)sizeof *rec, ok ? "in order, whole" : "NOT in order or torn"); }
  { int one_item = 5, none = 9; calls = 0;
    qsort(&one_item, 1, sizeof one_item, counted); qsort(&none, 0, sizeof none, counted);
    printf("qsort of 1 and 0 items: %d %d, %u comparisons\n", one_item, none, calls); }
  // a file of 5 bytes while it is open, and its name's answer; the bytes after each buffer stay
  { static struct { Stat64 s; u32 after; } a, an; static struct { Stat64i32 s; u32 after; } b, bn; const char *name = "crt64.tmp";
    a.after = an.after = b.after = bn.after = 0xA5A5A5A5;
    void *crt = GetModuleHandleA("msvcrt.dll"); stat_i32 = (int (*)(const char *, Stat64i32 *))GetProcAddress(crt, "_stat64i32"); fstat_i32 = (int (*)(int, Stat64i32 *))GetProcAddress(crt, "_fstat64i32");
    int fd = _open(name, 0x8302, 0600); _write(fd, "hello", 5);   // _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY
    int r = _fstat64(fd, &a.s), r32 = fstat64i32(fd, &b.s), n = _stat64(name, &an.s), n32 = stat64i32(name, &bn.s); s64 now = _time64(0);
    printf("_fstat64 %d: type %x, %d links, %d bytes, written just now %d, after it %x\n", r, a.s.mode & 0xF000, a.s.nlink, (int)a.s.size, now - a.s.mtime >= 0 && now - a.s.mtime < 60, a.after);
    printf("_fstat64i32 %d: type %x, %d links, %d bytes, written just now %d, after it %x\n", r32, b.s.mode & 0xF000, b.s.nlink, b.s.size, now - b.s.mtime >= 0 && now - b.s.mtime < 60, b.after);
    printf("the name's times are the descriptor's: %d %d (%d %d)\n", an.s.mtime == a.s.mtime && an.s.ctime == a.s.ctime, bn.s.mtime == b.s.mtime && bn.s.ctime == b.s.ctime, n, n32);
    _close(fd); _unlink(name);
    int none[] = {fd, -1, 77, 100000}, e[8], left = 0;
    for (int i = 0; i < 4; i++) { a.s.size = b.s.size = 1; *_errno() = 0; int k = _fstat64(none[i], &a.s); e[i] = *_errno(); *_errno() = 0; int k32 = fstat64i32(none[i], &b.s); e[4 + i] = *_errno(); left += (int)a.s.size + b.s.size;
      printf("_fstat64 of %s: %d; _fstat64i32: %d\n", i ? i == 1 ? "-1" : i == 2 ? "77" : "100000" : "a closed one", k, k32); }
    printf("errno after each:"); for (int i = 0; i < 8; i++) printf(" %d", e[i]);
    printf("; sizes left in the buffers %d", left);
    printf("\nmsvcrt.dll has _stat64i32 %d, _fstat64i32 %d\n", stat_i32 != 0, fstat_i32 != 0); }
  exit(0);   // msvcrt's exit flushes stdout
}
