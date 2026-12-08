# SPDX-License-Identifier: GPL-2.0-or-later
# void run_native(uint64_t regs[16], void (*fn)(void)): calls fn with the sixteen registers as regs has them (but
# RSP: fn runs on this stack), and writes back what fn left in them. For tools/proofs/x86/native.c, which runs a
# test function's bytes on this machine's CPU.
.intel_syntax noprefix
.text
.globl run_native
run_native:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    mov [rip+native_regs], rdi
    mov [rip+native_fn], rsi
    mov rax, [rdi]
    mov rcx, [rdi+8]
    mov rdx, [rdi+16]
    mov rbx, [rdi+24]
    mov rbp, [rdi+40]
    mov rsi, [rdi+48]
    mov r8, [rdi+64]
    mov r9, [rdi+72]
    mov r10, [rdi+80]
    mov r11, [rdi+88]
    mov r12, [rdi+96]
    mov r13, [rdi+104]
    mov r14, [rdi+112]
    mov r15, [rdi+120]
    mov rdi, [rdi+56]
    call [rip+native_fn]
    push rdi
    mov rdi, [rip+native_regs]
    mov [rdi], rax
    mov [rdi+8], rcx
    mov [rdi+16], rdx
    mov [rdi+24], rbx
    mov [rdi+40], rbp
    mov [rdi+48], rsi
    pop rax
    mov [rdi+56], rax
    mov [rdi+64], r8
    mov [rdi+72], r9
    mov [rdi+80], r10
    mov [rdi+88], r11
    mov [rdi+96], r12
    mov [rdi+104], r13
    mov [rdi+112], r14
    mov [rdi+120], r15
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret
.bss
native_regs: .quad 0
native_fn: .quad 0
.section .note.GNU-stack,"",@progbits
