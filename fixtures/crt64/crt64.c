// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit app that calls msvcrt.dll's printf family with its arguments in the call (not through a va_list), more
// than the four that fit in registers, doubles among them, and msvcrt.dll's qsort with comparisons of its own. It
// prints one line per check; the expected output (expected.txt) is what it prints under Wine, less the \r that Wine's
// msvcrt.dll puts before each \n of a stdout in text mode (ours writes the host's console as it is):
//   tools/oracle-wine/oracle.sh run fixtures out/crt64/crt64.exe | tr -d '\r' > fixtures/crt64/expected.txt
// No C runtime of its own: the entry point is ours and every C function comes from msvcrt.dll (build.sh). MinGW's own
// printf goes through vfprintf with a va_list, so an app built against its C runtime does not reach these paths.
typedef unsigned long long u64; typedef long long s64; typedef unsigned int u32;
__declspec(dllimport) int printf(const char *, ...);
__declspec(dllimport) int sprintf(char *, const char *, ...);
__declspec(dllimport) int _snprintf(char *, u64, const char *, ...);
__declspec(dllimport) int fprintf(void *, const char *, ...);
__declspec(dllimport) char *__iob_func(void);   // msvcrt.dll's FILE array: stdin, stdout, stderr, 48 bytes each
__declspec(dllimport) void qsort(void *, u64, u64, int (*)(const void *, const void *));
__declspec(dllimport) int strcmp(const char *, const char *);
__declspec(dllimport) __attribute__((noreturn)) void exit(int);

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
  exit(0);   // msvcrt's exit flushes stdout
}
