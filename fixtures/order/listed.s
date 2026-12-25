# SPDX-License-Identifier: GPL-2.0-or-later
# order.c's two threads, and the program's load configuration with its volatile metadata: the list of instructions
# (`listed` before one adds it) whose loads and stores other threads rely on the order of. Visual C++ writes the same
# (docs/spec/platforms/windows.md, "Order between threads").
.intel_syntax noprefix
.macro listed
at\@:
.pushsection .volmd,"dr"
.rva at\@
.popsection
.endm
.section .volmd,"dr"
list:
.text
# put(rcx: lines, edx: n): in each of n places, x = 1, then y = 1 (y is 128 bytes behind x: a cache line of its own).
# The y of a place further on is made this CPU's before, so that its store has nothing to wait for and x's may have
.macro put name, mark
.globl \name
\name:
1:
  mov qword ptr [rcx + 8 * 256 + 128 + 8], 1
  mov qword ptr [rcx], 1
  \mark
  mov qword ptr [rcx + 128], 1
  add rcx, 256
  dec edx
  jne 1b
  ret
.endm
# get(the same): how often y is 1 and x, read after it, is not. The x of a place further on is read before, so that its
# load has nothing to wait for and y's may have
.macro get name, mark
.globl \name
\name:
  xor eax, eax
1:
  mov r8, [rcx + 8 * 256]
  \mark
  mov r9, [rcx + 128]
  mov r10, [rcx]
  cmp r10, r9
  adc eax, 0
  add rcx, 256
  dec edx
  jne 1b
  ret
.endm
.macro nothing
.endm
put put_listed, listed
get get_listed, listed
put put_plain, nothing
get get_plain, nothing
# odd(rcx, rdx): each form a listed instruction can have, at addresses aligned and not
.globl odd
odd:
  push rbx
  xor eax, eax
  listed
  movzx r8d, byte ptr [rcx + 1]
  add rax, r8
  listed
  movsx r8, word ptr [rcx + 3]
  add rax, r8
  listed
  mov r8d, [rcx + 5]
  add rax, r8
  listed
  mov r8, [rcx + 11]
  add rax, r8
  listed
  movsxd r8, dword ptr [rcx + 16]
  add rax, r8
  listed
  mov [rcx + 25], r8
  listed
  mov word ptr [rcx + 36], 0x1234
  listed
  mov byte ptr [rcx + 39], al
  listed
  add dword ptr [rcx + 40], 7
  adc rax, 0
  listed
  cmp qword ptr [rcx + 48], rax
  adc rax, 5
  listed
  inc qword ptr [rcx + 49]
  listed
  lock xadd [rcx + 56], rax
  listed
  xchg [rcx + 60], ax
  listed
  movups xmm0, [rcx + 7]
  listed
  movaps [rdx], xmm0
  listed
  movsd xmm1, qword ptr [rcx + 21]
  listed
  movsd qword ptr [rdx + 17], xmm1
  listed
  movss xmm2, dword ptr [rcx + 24]
  listed
  movd dword ptr [rdx + 26], xmm2
  lea rbx, [rip + three]
  mov [rdx + 8], rbx
  listed
  call qword ptr [rdx + 8]
  mov qword ptr [rdx + 8], rax
  pop rbx
  ret
three: add rax, 3
  ret
code_end:
.section .volmd,"dr"
list_end:
.section .rdata,"dr"
.balign 8
# {size, version, the list: RVA, bytes, the ranges of code it covers: RVA, bytes}
metadata: .long 24, 0x80028002
.rva list
.long list_end - list
.rva ranges
.long 8
ranges: .rva put_listed
.long code_end - put_listed
.globl _load_config_used
.balign 16
_load_config_used:
.long 0x140
.fill 0xFC, 1, 0
.quad metadata
.fill 0x140 - 0x108, 1, 0
