// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit app that leans on msvcrt.dll and kernel32's interlocked lists the way the DLLs of old Windows games do:
// the C math functions (cdecl: doubles on the stack, the result on the x87 stack) and the "_CI" ones (on the x87
// stack both ways), sprintf with doubles and 64-bit integers among 32-bit arguments, strtod, _setjmp3 / longjmp,
// the SList functions on an 8-byte header, a function behind another one's jump table; time, gmtime, _stat and _fstat,
// whose time_t is 32 bits here, and the variables a MinGW library reads through its import table. It prints one line
// per check; the expected output (expected.txt) is what it prints under Wine:
//   tools/oracle-wine/oracle.sh run fixtures out/crt32/crt32.exe > fixtures/crt32/expected.txt
// No C runtime of its own: the entry point is ours and every C function comes from msvcrt.dll (build.sh).
typedef unsigned int u32; typedef unsigned long long u64; typedef long long s64; typedef unsigned short u16;
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
typedef struct Entry { struct Entry *next; u32 value; } Entry;
typedef union { u64 align; struct { Entry *next; u16 depth, sequence; } s; } Header;
__declspec(dllimport) void __stdcall InitializeSListHead(Header *);
__declspec(dllimport) Entry *__stdcall InterlockedPushEntrySList(Header *, Entry *);
__declspec(dllimport) Entry *__stdcall InterlockedPopEntrySList(Header *);
__declspec(dllimport) Entry *__stdcall InterlockedFlushSList(Header *);
__declspec(dllimport) u16 __stdcall QueryDepthSList(Header *);
__declspec(dllimport) double sin(double); __declspec(dllimport) double cos(double); __declspec(dllimport) double tan(double);
__declspec(dllimport) double atan(double); __declspec(dllimport) double atan2(double, double); __declspec(dllimport) double pow(double, double);
__declspec(dllimport) double sqrt(double); __declspec(dllimport) double floor(double); __declspec(dllimport) double ceil(double);
__declspec(dllimport) double fmod(double, double); __declspec(dllimport) double ldexp(double, int); __declspec(dllimport) double frexp(double, int *);
__declspec(dllimport) double modf(double, double *); __declspec(dllimport) double exp(double); __declspec(dllimport) double log(double);
__declspec(dllimport) double log10(double); __declspec(dllimport) double fabs(double); __declspec(dllimport) double asin(double);
__declspec(dllimport) double acos(double); __declspec(dllimport) double strtod(const char *, char **);
__declspec(dllimport) int sprintf(char *, const char *, ...);
// setjmp as MSVC's x86 code calls it, and longjmp (a jmp_buf is 16 ints)
__declspec(dllimport) __attribute__((returns_twice)) int _setjmp3(int *buf, int count);
__declspec(dllimport) __attribute__((noreturn)) void longjmp(int *buf, int value);
typedef struct { int sec, min, hour, mday, mon, year, wday, yday, isdst; } Tm;
typedef struct { u32 dev; u16 ino, mode; short nlink, uid, gid; u32 rdev; int size, atime, mtime, ctime; } Stat;   // struct _stat, 36 bytes
__declspec(dllimport) int time(int *); __declspec(dllimport) Tm *gmtime(const int *);
__declspec(dllimport) int _stat(const char *, Stat *); __declspec(dllimport) int _fstat(int, Stat *);
__declspec(dllimport) int _open(const char *, int, ...); __declspec(dllimport) int _write(int, const void *, u32);
__declspec(dllimport) int *_errno(void); __declspec(dllimport) int _close(int); __declspec(dllimport) int _unlink(const char *);
__declspec(dllimport) extern u32 _winmajor; __declspec(dllimport) extern int __mb_cur_max; __declspec(dllimport) extern u32 __lc_codepage;
// the "_CI" functions' import slots, by their symbols (they have no C prototype: their arguments are on the x87 stack)
extern void *imp_CIsin __asm__("__imp___CIsin"), *imp_CIpow __asm__("__imp___CIpow"), *imp_CIatan2 __asm__("__imp___CIatan2"),
  *imp_CIfmod __asm__("__imp___CIfmod"), *imp_CIsqrt __asm__("__imp___CIsqrt");
__declspec(dllimport) int _snprintf(char *, u32, const char *, ...);

static void out(const char *s) { u32 n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((u32)-11), s, n, &w, 0); }
static char buf[512];
static void d1(const char *name, double v) { sprintf(buf, "%s %.15g\n", name, v); out(buf); }
// A switch's table in the code section, right after code of another function that ends in a call that does not return (as
// a landing pad ends in _Unwind_Resume), and a function right after the table that only a pointer in data names. What
// is read past that call is the table. The cases are where their addresses (01 10 40 00, 09 10 40 00, ...; 01 11 40 00 the second time) read as
// instructions, two entries at a time; the last of an odd number takes the next function's first two bytes
// (twice: the function of the switch named only by a pointer too, and one that is called)
#define TABLE(n) \
  __asm__(".text\n .p2align 8, 0x90\n nop\n1: movl $10, %eax\n ret\n .p2align 3, 0x90\n nop\n2: movl $20, %eax\n ret\n .p2align 3, 0x90\n nop\n9: orl $-1, %eax\n ret\n" \
  "_pick" #n ": movl 4(%esp), %eax\n cmpl $6, %eax\n ja 9b\n jmp *_picks" #n "(,%eax,4)\n" \
  "_gives_up" #n ": pushl $3\n call _leave\n" \
  "_picks" #n ": .long 1b, 2b, 1b, 9b, 2b, 1b, 2b\n" \
  "_behind" #n ": pushl %ebx\n movl 8(%esp), %ebx\n leal 5(%ebx,%ebx), %eax\n popl %ebx\n ret\n"); \
  int pick##n(int); __attribute__((noreturn)) void gives_up##n(void); int behind##n(int);
TABLE(1)
TABLE(2)
__attribute__((noreturn, used)) void leave(int code) { ExitProcess((u32)code); for (;;) {} }
static struct { int (*pick)(int); void (*gives_up)(void); int (*behind)(int); } volatile const by_pointer[2] = {{pick1, gives_up1, behind1}, {pick2, gives_up2, behind2}};
static volatile double one = 1.0, two = 2.0, half = 0.5; // not folded by the compiler

__attribute__((noinline)) static void deeper(int *jb, int v) { longjmp(jb, v); }
__attribute__((noinline)) static void deep_jump(int *jb, int v) { char pad[64]; pad[0] = (char)v; deeper(jb, pad[0]); }

void start(void) {
  d1("sin(1)", sin(one)); d1("cos(1)", cos(one)); d1("tan(1)", tan(one)); d1("atan(2)", atan(two));
  d1("asin(0.5)", asin(half)); d1("acos(0.5)", acos(half)); d1("atan2(1,2)", atan2(one, two)); d1("pow(2,0.5)", pow(two, half));
  d1("sqrt(2)", sqrt(two)); d1("floor(-1.5)", floor(-one - half)); d1("ceil(-1.5)", ceil(-one - half)); d1("fmod(7.5,2)", fmod(7.5 * one, two));
  d1("ldexp(0.75,4)", ldexp(0.75 * one, 4)); d1("exp(1)", exp(one)); d1("log(2)", log(two)); d1("log10(2)", log10(two)); d1("fabs(-2)", fabs(-two));
  { int e = 0; double m = frexp(48 * one, &e); sprintf(buf, "frexp(48) %.15g %d\n", m, e); out(buf); }
  { double ip = 0; double f = modf(3.25 * one, &ip); sprintf(buf, "modf(3.25) %.15g %.15g\n", f, ip); out(buf); }
  { char *end = 0; const char *s = "3.5e2 rest"; double v = strtod(s, &end); sprintf(buf, "strtod %.15g +%d\n", v, (int)(end - s)); out(buf); }
  // the stack holds int, double, long long, int: each read at its own width
  sprintf(buf, "printf %d|%5.2f|%lld|%u|%e|%I64x|%g|%x|%s|%c|%-6d|%+.3f|%%\n", -7, 3.14159 * one, -1234567890123ll, 4000000000u,
          12345.678 * one, 0x123456789abcdefull, 0.0001 * one, 0xbeef, "str", 'Z', 42, two);
  out(buf);
  { int n = _snprintf(buf, 8, "%s", "too long for it"); sprintf(buf, "_snprintf %d\n", n); out(buf); }
  // SList: three pushes, the depth, a pop, a flush
  static Header h; static Entry e[3];
  InitializeSListHead(&h);
  for (u32 i = 0; i < 3; i++) { e[i].value = 10 + i; InterlockedPushEntrySList(&h, &e[i]); }
  sprintf(buf, "slist depth %u\n", (u32)QueryDepthSList(&h)); out(buf);
  Entry *p = InterlockedPopEntrySList(&h); sprintf(buf, "slist pop %u depth %u\n", p ? p->value : 0, (u32)QueryDepthSList(&h)); out(buf);
  Entry *l = InterlockedFlushSList(&h); u32 n = 0, sum = 0; for (; l; l = l->next) { n++; sum += l->value; }
  sprintf(buf, "slist flush %u entries sum %u depth %u empty %d\n", n, sum, (u32)QueryDepthSList(&h), InterlockedPopEntrySList(&h) == 0); out(buf);
  // setjmp / longjmp: a longjmp from a function two calls down comes back with its value; locals kept in memory survive
  { static int jb[16]; static volatile int depth; volatile int seen = 0;
    int r = _setjmp3(jb, 0);
    if (r == 0) { seen = 1; depth = 2; deep_jump(jb, 7); }
    sprintf(buf, "setjmp again %d, seen %d, depth %d\n", r, seen, depth); out(buf);
    r = _setjmp3(jb, 0);
    if (r == 0) longjmp(jb, 0);   // a value of 0 comes back as 1
    sprintf(buf, "longjmp 0 gives %d\n", r); out(buf); }
  // a time_t of 32 bits: the word after it is not touched
  { int t[2] = {0, 0x5A5A5A5A}, r = time(t); sprintf(buf, "time: the same twice %d, the word after it %x\n", r == t[0] && r > 1000000000, t[1]); out(buf);
    static const int at[] = {0, 951782400, 1234567890, 2147483647, -1};
    for (int i = 0; i < 5; i++) { Tm *m = gmtime(&at[i]);
      if (!m) sprintf(buf, "gmtime(%d) 0\n", at[i]);
      else sprintf(buf, "gmtime(%d) %d-%d-%d %d:%d:%d, day %d of the week, %d of the year, dst %d\n", at[i], m->year, m->mon, m->mday, m->hour, m->min, m->sec, m->wday, m->yday, m->isdst);
      out(buf); } }
  { static struct { Stat s; u32 after; } a, b; a.after = b.after = 0x5A5A5A5A; const char *name = "C:\\crt32.tmp";
    sprintf(buf, "_stat of no file %d\n", _stat("C:\\no such file", &a.s)); out(buf);
    int fd = _open(name, 0x8302, 0x180); _write(fd, "seven..", 7);   // _O_RDWR | _O_CREAT | _O_TRUNC | _O_BINARY; read and write
    int rf = _fstat(fd, &b.s); _close(fd); int rs = _stat(name, &a.s), now = time(0);
    sprintf(buf, "_fstat %d: mode %o, %d links, %d bytes, written just now %d, after it %x\n", rf, b.s.mode, b.s.nlink, b.s.size, now - b.s.mtime >= 0 && now - b.s.mtime < 60, b.after); out(buf);
    // descriptors that are none: never opened, past the table's end, closed. (Its errno is not printed: Microsoft's page
    // says EBADF, Wine leaves it alone)
    { const int none[] = {-1, 77, 1000000, fd};
      for (int i = 0; i < 4; i++) { sprintf(buf, "_fstat of no descriptor (%d) %d\n", i, _fstat(none[i], &b.s)); out(buf); } }
    sprintf(buf, "_stat %d: drive %u %u, mode %o, %d links, %d bytes, written just now %d, after it %x\n", rs, a.s.dev, a.s.rdev, a.s.mode, a.s.nlink, a.s.size, now - a.s.mtime >= 0 && now - a.s.mtime < 60, a.after); out(buf);
    rs = _stat("C:\\", &a.s); sprintf(buf, "_stat of a folder %d: mode %o, %d bytes\n", rs, a.s.mode, a.s.size); out(buf);
    _unlink(name);
    // names that are none, and a program's, which may be run
    { static const char *const names[] = {"", "C:\\crt32-a.exe\\", "C:\\crt32-a.exe", "C:\\crt32-a.bat", "C:\\crt32-a.dll"};
      for (int i = 2; i < 5; i++) _close(_open(names[i], 0x8302, 0x180));
      for (int i = 0; i < 5; i++) { *_errno() = 0; a.s.mode = 0; int k = _stat(names[i], &a.s), e = k ? *_errno() : 0; sprintf(buf, "_stat of \"%s\" %d, errno %d, mode %o\n", names[i], k, e, k ? 0 : a.s.mode); out(buf); }
      for (int i = 2; i < 5; i++) _unlink(names[i]); } }
  sprintf(buf, "a character is at most %d byte, code page %u, _winmajor is set %d\n", __mb_cur_max, __lc_codepage, _winmajor >= 5); out(buf);
  // the x87 "_CI" functions: arguments and result on the x87 stack
  { double r1, r2, r3, r4, r5, x = 0.5 * one, y = 3.0 * one;
    __asm__ volatile("fldl %1\n\tcall *%2\n\tfstpl %0" : "=m"(r1) : "m"(x), "m"(imp_CIsin) : "memory", "st", "eax", "ecx", "edx");
    __asm__ volatile("fldl %1\n\tfldl %2\n\tcall *%3\n\tfstpl %0" : "=m"(r2) : "m"(y), "m"(x), "m"(imp_CIpow) : "memory", "st", "eax", "ecx", "edx");
    __asm__ volatile("fldl %1\n\tfldl %2\n\tcall *%3\n\tfstpl %0" : "=m"(r3) : "m"(x), "m"(y), "m"(imp_CIatan2) : "memory", "st", "eax", "ecx", "edx");
    __asm__ volatile("fldl %1\n\tfldl %2\n\tcall *%3\n\tfstpl %0" : "=m"(r4) : "m"(y), "m"(x), "m"(imp_CIfmod) : "memory", "st", "eax", "ecx", "edx");
    __asm__ volatile("fldl %1\n\tcall *%2\n\tfstpl %0" : "=m"(r5) : "m"(y), "m"(imp_CIsqrt) : "memory", "st", "eax", "ecx", "edx");
    sprintf(buf, "_CI sin %.15g pow %.15g atan2 %.15g fmod %.15g sqrt %.15g\n", r1, r2, r3, r4, r5); out(buf); }
  { int k = (int)one; sprintf(buf, "behind a table: pick %d %d %d %d, then %d\n", by_pointer[0].pick(k - 1), by_pointer[0].pick(k), by_pointer[0].pick(3), by_pointer[0].pick(9), by_pointer[0].behind(k)); out(buf);
    sprintf(buf, "behind the table of one that is called: pick %d %d %d %d, then %d\n", pick2(k - 1), pick2(k), pick2(3), pick2(9), by_pointer[1].behind(k + 1)); out(buf); }
  ExitProcess(0);
}
