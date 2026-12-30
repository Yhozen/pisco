# SPDX-License-Identifier: GPL-2.0-or-later
# order.c's two threads in a program without volatile metadata: a DS prefix marks the loads and stores whose order other
# threads rely on (docs/spec/platforms/windows.md, "Order between threads"). Its odd() has the forms a marked `mov` can have.
.intel_syntax noprefix
.macro marked
.byte 0x3e
.endm
.macro nothing
.endm
.text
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
put put_listed, marked
get get_listed, marked
put put_plain, nothing
get get_plain, nothing
.globl odd
odd:
  xor eax, eax
  marked
  mov r8b, [rcx + 1]
  movzx r8d, r8b
  add rax, r8
  marked
  mov r8w, [rcx + 3]
  movzx r8d, r8w
  add rax, r8
  marked
  mov r8d, [rcx + 5]
  add rax, r8
  marked
  mov r8, [rcx + 11]
  add rax, r8
  marked
  mov [rcx + 25], r8
  marked
  mov [rcx + 36], ax
  marked
  mov [rcx + 39], al
  marked
  mov dword ptr [rdx + 4], 7
  ret
