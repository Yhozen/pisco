// SPDX-License-Identifier: GPL-2.0-or-later
// Forms of a switch in 32-bit code, by hand, each called for every value it is for and checked against the same function in C.
// A case the lifter did not find has no code, and the run stops there. One line each.
// fork, wide, neg: a compare on one way in says something of the value less 1 (or more 1), in another register: 1 to 4; 1 to
//   12, past the table's end; -1 to 2. On the other way in a call made the value, so only the compare before the jump tells
//   how long the table is.
// longer: a table of four; its index comes from an index table of 61, whose own compare says nothing of the table's length,
//   or from a call.
// from_4, from_2: no compare at all (a default that never comes); the lowest case is 4, or 2, so the index table is named
//   by a place that many bytes before it, which lies in the table's last entry.
typedef unsigned int u32;
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
int fork(int), wide(int), neg(int), longer(int, int), from_0(int), from_2(int), from_4(int);
int __cdecl kept(int x) { volatile int y = x; return y; }
int __cdecl and3(int x) { volatile int y = x & 3; return y; }
__asm__(".text\n"
  ".p2align 4\n.globl _fork\n_fork:\n movl 4(%esp),%ecx\n leal -1(%ecx),%edx\n cmpl $3,%edx\n jbe 1f\n pushl %ecx\n call _kept\n addl $4,%esp\n movl %eax,%ecx\n"
  "1: movl %ecx,%edx\n cmpl $9,%ecx\n movl 8(%esp),%ecx\n ja 9f\n jmp *7f(,%edx,4)\n"
  "20: movl $100,%eax\n ret\n""21: movl $101,%eax\n ret\n""22: movl $102,%eax\n ret\n""23: movl $103,%eax\n ret\n""24: movl $104,%eax\n ret\n""25: movl $105,%eax\n ret\n""26: movl $106,%eax\n ret\n""27: movl $107,%eax\n ret\n""28: movl $108,%eax\n ret\n""29: movl $109,%eax\n ret\n"
  "9: movl $-1,%eax\n ret\n.p2align 2\n7: .long 20b,21b,22b,23b,24b,25b,26b,27b,28b,29b\n"
  ".p2align 4\n.globl _wide\n_wide:\n movl 4(%esp),%ecx\n leal -1(%ecx),%edx\n cmpl $11,%edx\n jbe 1f\n pushl %ecx\n call _kept\n addl $4,%esp\n movl %eax,%ecx\n"
  "1: movl %ecx,%edx\n cmpl $9,%ecx\n movl 8(%esp),%ecx\n ja 9f\n jmp *7f(,%edx,4)\n"
  "20: movl $100,%eax\n ret\n""21: movl $101,%eax\n ret\n""22: movl $102,%eax\n ret\n""23: movl $103,%eax\n ret\n""24: movl $104,%eax\n ret\n""25: movl $105,%eax\n ret\n""26: movl $106,%eax\n ret\n""27: movl $107,%eax\n ret\n""28: movl $108,%eax\n ret\n""29: movl $109,%eax\n ret\n"
  "9: movl $-1,%eax\n ret\n.p2align 2\n7: .long 20b,21b,22b,23b,24b,25b,26b,27b,28b,29b\n"
  ".p2align 4\n.globl _neg\n_neg:\n movl 4(%esp),%ecx\n leal 1(%ecx),%edx\n cmpl $3,%edx\n jbe 1f\n pushl %ecx\n call _kept\n addl $4,%esp\n movl %eax,%ecx\n"
  "1: movl %ecx,%edx\n cmpl $9,%ecx\n movl 8(%esp),%ecx\n ja 9f\n jmp *7f(,%edx,4)\n"
  "20: movl $100,%eax\n ret\n""21: movl $101,%eax\n ret\n""22: movl $102,%eax\n ret\n""23: movl $103,%eax\n ret\n""24: movl $104,%eax\n ret\n""25: movl $105,%eax\n ret\n""26: movl $106,%eax\n ret\n""27: movl $107,%eax\n ret\n""28: movl $108,%eax\n ret\n""29: movl $109,%eax\n ret\n"
  "9: movl $-1,%eax\n ret\n.p2align 2\n7: .long 20b,21b,22b,23b,24b,25b,26b,27b,28b,29b\n"
  ".p2align 4\n.globl _longer\n_longer:\n movl 4(%esp),%eax\n cmpl $60,%eax\n ja 9f\n testb $1,8(%esp)\n jne 2f\n movzbl 8f(%eax),%eax\n jmp 1f\n"
  "2: pushl %eax\n call _and3\n addl $4,%esp\n1: jmp *7f(,%eax,4)\n"
  "20: movl $100,%eax\n ret\n21: movl $101,%eax\n ret\n22: movl $102,%eax\n ret\n23: movl $103,%eax\n ret\n9: movl $-1,%eax\n ret\n"
  ".p2align 2\n7: .long 20b,21b,22b,23b\n8: .rept 15\n .byte 0,1,2,3\n .endr\n .byte 0\n"
  ".p2align 4\n.globl _from_0\n_from_0:\n movl 4(%esp),%ecx\n movzbl 8f-0(%ecx),%edx\n jmp *7f(,%edx,4)\n"
  "20: movl $200,%eax\n ret\n""21: movl $201,%eax\n ret\n""22: movl $202,%eax\n ret\n"
  ".p2align 2\n7: .long 20b,21b,22b\n8: .byte 0,1,1,0,2\n"
  ".p2align 4\n.globl _from_2\n_from_2:\n movl 4(%esp),%ecx\n movzbl 8f-2(%ecx),%edx\n jmp *7f(,%edx,4)\n"
  "20: movl $200,%eax\n ret\n""21: movl $201,%eax\n ret\n""22: movl $202,%eax\n ret\n"
  ".p2align 2\n7: .long 20b,21b,22b\n8: .byte 0,1,1,0,2\n"
  ".p2align 4\n.globl _from_4\n_from_4:\n movl 4(%esp),%ecx\n movzbl 8f-4(%ecx),%edx\n jmp *7f(,%edx,4)\n"
  "20: movl $200,%eax\n ret\n""21: movl $201,%eax\n ret\n""22: movl $202,%eax\n ret\n"
  ".p2align 2\n7: .long 20b,21b,22b\n8: .byte 0,1,1,0,2\n"
  ".p2align 4\n");
static int ten(int x) { return (u32)x > 9 ? -1 : 100 + x; }
static int four(int x) { return (u32)x > 60 ? -1 : 100 + (x & 3); }
static int longer_table(int x) { return longer(x, 0); }
static int longer_call(int x) { return longer(x, 1); }
static int three(int k) { static const unsigned char t[5] = {0, 1, 1, 0, 2}; return 200 + t[k]; }
static void out(const char *s) { u32 n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((u32)-11), s, n, &w, 0); }
static void check(const char *name, int (*f)(int), int (*ref)(int), int from, int to, int less) {
  int ok = 1;
  for (int x = from; x <= to; x++) if (f(x) != ref(x - less)) ok = 0;
  out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n");
}
void __cdecl start(void) {
  check("fork", fork, ten, -2, 14, 0); check("wide", wide, ten, -2, 14, 0); check("neg", neg, ten, -2, 14, 0);
  check("longer, by its table", longer_table, four, -1, 62, 0); check("longer, by a call", longer_call, four, -1, 62, 0);
  check("from_0", from_0, three, 0, 4, 0); check("from_2", from_2, three, 2, 6, 2); check("from_4", from_4, three, 4, 8, 4);
  ExitProcess(0);
}
