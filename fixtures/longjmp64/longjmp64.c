// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/longjmp64/longjmp64.c: setjmp and longjmp of a C runtime that is part of the exe (MSVC's /MT), as libpng and FreeType use
// them: the runtime is asked for no longjmp, only to unwind (RtlUnwind with STATUS_LONGJUMP). expected.txt is what Windows 11 prints.
#include <windows.h>
#include <stdio.h>

int own_setjmp(void *buffer, void *frame);
int guarded(void (*f)(void *), void *buffer);
void through(void (*f)(void *), void *x);
static int passes, unwinding;
EXCEPTION_DISPOSITION passed(EXCEPTION_RECORD *r, void *frame, CONTEXT *c, void *d) { passes++; unwinding += (r->ExceptionFlags & 2) != 0; return ExceptionContinueSearch; }

static _Alignas(16) unsigned char buffer[256];
static __attribute__((noinline)) void own_longjmp(void *b, int value) {
  EXCEPTION_RECORD r = {.ExceptionCode = 0x80000026, .NumberParameters = 1}; r.ExceptionInformation[0] = (ULONG_PTR)b;
  RtlUnwind(*(void **)b, *(void **)((char *)b + 0x50), &r, (void *)(ULONG_PTR)value);
}
static void jump(void *b) { own_longjmp(b, 7); }
static void jump_through(void *b) { through(jump, b); }
static void jump_through_two(void *b) { through(jump_through, b); }
static void ends(void *b) { (void)b; }
static void say(const char *what, void (*f)(void *)) {
  passes = unwinding = 0; int v = guarded(f, buffer);
  if (v < 0) printf("%s: no jump\n", what);
  else printf("%s: value %d, the register as setjmp saved it %d, handlers told %d, of an unwind %d\n", what, v & 255, v >> 8, passes, unwinding);
}
// RtlVirtualUnwind on records written here: a function that pushes rbp and takes 32 bytes, and a part of it (its own record, chained to the
// function's) that saves rbx at its frame + 16. Which frame Windows takes, by who names a frame register (rbp - 16): one for both
// records, the part's. Places are counted in stack slots of 8 bytes, each of which holds its own number
static struct { RUNTIME_FUNCTION whole, part; UCHAR w[16], p[24], code[512]; } made = {.w = {1}};
static ULONG64 slots[64];
static void unwinds(const char *what, int function_has, int part_has, int in_prologue) {
  ULONG64 base = (ULONG64)GetModuleHandleA(0), at = (ULONG64)made.code; static _Alignas(16) CONTEXT c; void *data = 0; ULONG64 frame = 0; ULONG start = (ULONG)(at - base);
  for (int i = 0; i < 64; i++) slots[i] = i;
  for (int i = 0; i < 512; i++) made.code[i] = 0x90;
  made.whole = (RUNTIME_FUNCTION){start, start + 256, (ULONG)((ULONG64)made.w - base)}; made.part = (RUNTIME_FUNCTION){start + 256, start + 512, (ULONG)((ULONG64)made.p - base)};
  UCHAR w[] = {1, 8, function_has ? 3 : 2, function_has ? 0x15 : 0, 8, 3, 4, 0x32, 1, 0x50}, p[] = {1 | 4 << 3, 4, 2, part_has ? 0x15 : 0, 4, 0x34, 2, 0};
  if (!function_has) { w[4] = w[6]; w[5] = w[7]; w[6] = w[8]; w[7] = w[9]; }   // (without the code that sets the register)
  for (unsigned i = 0; i < sizeof w; i++) made.w[i] = w[i];
  for (unsigned i = 0; i < sizeof p; i++) made.p[i] = p[i];
  *(RUNTIME_FUNCTION *)(made.p + 8) = made.whole;
  c.ContextFlags = CONTEXT_FULL; c.Rsp = (ULONG64)&slots[8]; c.Rbp = (ULONG64)&slots[40]; c.Rbx = 99; c.Rip = at + 256 + (in_prologue ? 1 : 64);
  RtlVirtualUnwind(0, base, c.Rip, &made.part, &c, &data, &frame, 0);
  printf("%s: frame %d, rbx %d, rbp %d, back to %d, stack %d\n", what, (int)((frame - (ULONG64)slots) / 8), (int)c.Rbx, (int)c.Rbp, (int)c.Rip, (int)((c.Rsp - (ULONG64)slots) / 8));
}
int main(void) {
  unwinds("no frame register", 0, 0, 0); unwinds("the function's only", 1, 0, 0); unwinds("the part's only", 0, 1, 0); unwinds("both", 1, 1, 0); unwinds("both, in the part's prologue", 1, 1, 1);
  say("ends", ends); say("jumps", jump); say("jumps out of a function in two parts", jump_through); say("out of two", jump_through_two); say("again", jump);
  return 0;
}
