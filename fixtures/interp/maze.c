// SPDX-License-Identifier: GPL-2.0-or-later
// our own library: one function whose flow does not follow calls and returns, and a loop to time
__declspec(dllexport) __declspec(naked) unsigned twisty(unsigned n) {
  __asm__(
    "movl 4(%esp), %ecx\n"
    "xorl %eax, %eax\n"
    "1:\n"
    "calll 2f\n"           // a call used as a jump: the return address is thrown away
    "2:\n"
    "addl $4, %esp\n"
    "addl %ecx, %eax\n"
    "pushl $3f\n"          // a jump written as push and ret
    "retl\n"
    "3:\n"
    "decl %ecx\n"
    "jnz 1b\n"
    "retl\n");
}
__declspec(dllexport) unsigned bench(unsigned n) {
  static unsigned t[4096]; unsigned a = 1;
  for (unsigned i = 0; i < 4096; i++) t[i] = i * 2654435761u;
  for (unsigned i = 0; i < n; i++) { a = a * 33 + t[(a >> 7) & 4095]; t[i & 4095] ^= a; if (a & 1) a += i; }
  return a;
}
int __stdcall DllMainCRTStartup(void *h, unsigned r, void *x) { (void)h; (void)r; (void)x; return 1; }
