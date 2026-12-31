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
int main(void) {
  say("ends", ends); say("jumps", jump); say("jumps out of a function in two parts", jump_through); say("out of two", jump_through_two); say("again", jump);
  return 0;
}
