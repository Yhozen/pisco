// SPDX-License-Identifier: GPL-2.0-or-later
// MSVC's forms of a switch on x64 (switch.S), the flags a chunk of a function reads (fl1 to fl4) and a loop across
// chunks (lp1), each called for every value around its range and checked against the same function in C. A table the lifter does not find is a `jmp reg` to a case that is no function: the run
// stops there. One line per switch, [PASS] or [FAIL] (tests/regress.sh counts them).
typedef unsigned int u32;
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
int sw1(int), sw2(int), sw3(int), sw4(int), sw5(int), sw6(int), sw7(int), sw8(int), sw9(int), sw10(int), sw11(int);
int fl1(int), fl2(int), fl3(int), fl4(int), lp1(int);

// the index tables of switch.S, by the formulas they were written from
static int ref1(int x) { int i = x - 2; if (i < 0 || i > 47) return -1; int k = (i * 5 + 1) % 6; return k < 5 ? 100 + k : -1; }
static int ref2(int x) { if (x < 0 || x > 299) return -1; int k = (x * x + 3) % 7; return k < 6 ? 200 + k : -1; }
static int ref3(int x) { if (x < 0 || x > 20) return -1; return 300 + (x * 3) % 5; }
static int ref4(int x) { return x < 0 || x > 7 ? -1 : 400 + x; }
static int ref5(int x) { if (x == 1000) return 503; int i = x - 100; return i < 0 || i > 9 ? -1 : 500 + i; }
static int ref6(int x) { static const int t[10] = { 600, 601, 602, 603, 604, -1, 601, 600, 603, 602 }; return (unsigned)x > 9 ? -1 : t[x]; }
static int ref8(int x) { if (x == 1000) return -2; return (unsigned)x > 0x30 ? -1 : 800 + (x * 3) % 5; }
static int ref9(int x) { return (unsigned)x > 4 ? -1 : 900 + x; }
static int ref10(int x) { return (unsigned)x > 4 ? -1 : 1004 - x; }
static int ref11(int x) { return (unsigned)x > 4 ? 1100 : 1100 + 17 * x; }
// flags into a chunk (LF4)
static int rfl1(int x) { return x == 500 ? 1100 : (unsigned)x < 500 ? 1102 : 1101; }
static int rfl2(int x) { return x < 1000 ? 1200 : 1201; }
static int rfl3(int x) { return x > 700 ? 1301 : 1300; }
static int rfl4(int x) { return x > 1000 ? 1401 : 1400; }
// a loop across chunks (LF5)
static int rlp1(int n) {
    u32 a = 0;
    for (int i = 0; i < n; i++) { a += i; if (i & 1) a -= 3; else a += 7; if (i & 2) a ^= 0x5a5a; else a += 2 * i; }
    return (int)a;
}
static int ref7(int x) { if (x == 300) return 799; return (unsigned)x > 40 ? -1 : 700 + (x * 7) % 4; }

static void out(const char *s) { u32 n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((u32)-11), s, n, &w, 0); }
static u32 check(const char *name, int (*f)(int), int (*ref)(int)) {
    int ok = 1;
    for (int x = -300; x <= 1100; x++) if (f(x) != ref(x)) ok = 0;
    out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n");
    return !ok;
}
// and with a million turns, which nested a call or two each in the lifted code before LF5
static u32 check_long(const char *name, int (*f)(int), int (*ref)(int)) {
    int ok = f(1000000) == ref(1000000);
    for (int x = -3; x <= 100 && ok; x++) if (f(x) != ref(x)) ok = 0;
    out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n");
    return !ok;
}

void start(void) {
    u32 bad = 0;
    bad += check("byte index table, the image base as the address's index (ezRendererDX11)", sw1, ref1);
    bad += check("word index table, movsxd before the compare", sw2, ref2);
    bad += check("index table by a lea of it, ja before movsxd", sw3, ref3);
    bad += check("table in a chunk of its own, its compare in the function's first chunk", sw4, ref4);
    bad += check("compare on a path decoded after the jump (zlib's inflate)", sw5, ref5);
    bad += check("jump in a cold chunk chained to its function, a case back in the function (d3dcompiler_47)", sw6, ref6);
    bad += check("index table bounded through a copy, far above (d3dcompiler_47's binary search)", sw7, ref7);
    bad += check("index table reached by a branch, another path's compare above it (d3dcompiler_47 at 0x40d59)", sw8, ref8);
    bad += check("two switches, each with its own lea of the image base: their cases kept apart", sw9, ref9);
    bad += check("the sum in the base register, the table in another section, cases after a ret (MSVC's memset)", sw10, ref10);
    bad += check("a switch without a table, each case the load of another global (Unreal Engine's visibility)", sw11, ref11);
    bad += check("flags into a chained chunk by a jne, read by its jbe (ezFoundation's ReplaceSubString)", fl1, rfl1);
    bad += check("flags by a jmp into a chunk that jumps on to another chunk, read by its jl", fl2, rfl2);
    bad += check("flags of a comiss by a jmp into a chunk, read by its seta (ezTerrainPlugin)", fl3, rfl3);
    bad += check("flags by a jmp into another function's entry, not chained (LF4 after LF5)", fl4, rfl4);
    bad += check_long("a loop across three chunks of a function, a million turns (ezCore's bounding box)", lp1, rlp1);
    ExitProcess(bad);
}
