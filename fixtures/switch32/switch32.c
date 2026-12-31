// SPDX-License-Identifier: GPL-2.0-or-later
// Forms of a switch in 32-bit code, by hand, each called for every value it is for and checked against the same function in C.
// A case the lifter did not find has no code, and the run stops there. One line each.
// fork_lea, fork_cmp: a compare on one way in (of the value less 1 in another register; of the value itself) says 1 to 4 or
//   0 to 3; on the other way in a call made the value, so only the compare before the jump tells how long the table is.
// from_4, from_2: no compare at all (a default that never comes); the lowest case is 4, or 2, so the index table is named
//   by a place that many bytes before it, which lies in the table's last entry.
typedef unsigned int u32;
__declspec(dllimport) void *__stdcall GetStdHandle(u32);
__declspec(dllimport) int __stdcall WriteFile(void *, const void *, u32, u32 *, void *);
__declspec(dllimport) void __stdcall ExitProcess(u32);
int fork_lea(int), fork_cmp(int), from_0(int), from_2(int), from_4(int);
int __cdecl kept(int x) { volatile int y = x; return y; }
__asm__(".text\n"
  ".p2align 4\n.globl _fork_lea\n_fork_lea:\n movl 4(%esp),%ecx\n leal -1(%ecx),%edx\n cmpl $3,%edx\n jbe 1f\n pushl %ecx\n call _kept\n addl $4,%esp\n movl %eax,%ecx\n"
  "1: movl %ecx,%edx\n cmpl $9,%ecx\n movl 8(%esp),%ecx\n ja 9f\n jmp *7f(,%edx,4)\n"
  "20: movl $100,%eax\n ret\n""21: movl $101,%eax\n ret\n""22: movl $102,%eax\n ret\n""23: movl $103,%eax\n ret\n""24: movl $104,%eax\n ret\n""25: movl $105,%eax\n ret\n""26: movl $106,%eax\n ret\n""27: movl $107,%eax\n ret\n""28: movl $108,%eax\n ret\n""29: movl $109,%eax\n ret\n"
  "9: movl $-1,%eax\n ret\n.p2align 2\n7: .long 20b,21b,22b,23b,24b,25b,26b,27b,28b,29b\n"
  ".p2align 4\n.globl _fork_cmp\n_fork_cmp:\n movl 4(%esp),%ecx\n cmpl $3,%ecx\n jbe 1f\n pushl %ecx\n call _kept\n addl $4,%esp\n movl %eax,%ecx\n"
  "1: movl %ecx,%edx\n cmpl $9,%ecx\n movl 8(%esp),%ecx\n ja 9f\n jmp *7f(,%edx,4)\n"
  "20: movl $100,%eax\n ret\n""21: movl $101,%eax\n ret\n""22: movl $102,%eax\n ret\n""23: movl $103,%eax\n ret\n""24: movl $104,%eax\n ret\n""25: movl $105,%eax\n ret\n""26: movl $106,%eax\n ret\n""27: movl $107,%eax\n ret\n""28: movl $108,%eax\n ret\n""29: movl $109,%eax\n ret\n"
  "9: movl $-1,%eax\n ret\n.p2align 2\n7: .long 20b,21b,22b,23b,24b,25b,26b,27b,28b,29b\n"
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
static int three(int k) { static const unsigned char t[5] = {0, 1, 1, 0, 2}; return 200 + t[k]; }
static void out(const char *s) { u32 n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((u32)-11), s, n, &w, 0); }
static void check(const char *name, int (*f)(int), int (*ref)(int), int from, int to, int less) {
  int ok = 1;
  for (int x = from; x <= to; x++) if (f(x) != ref(x - less)) ok = 0;
  out(ok ? "[PASS] " : "[FAIL] "); out(name); out("\n");
}
void __cdecl start(void) {
  check("fork_lea", fork_lea, ten, 0, 12, 0); check("fork_cmp", fork_cmp, ten, 0, 12, 0);
  check("from_0", from_0, three, 0, 4, 0); check("from_2", from_2, three, 2, 6, 2); check("from_4", from_4, three, 4, 8, 4);
  ExitProcess(0);
}
