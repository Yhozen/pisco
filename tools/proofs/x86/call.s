# SPDX-License-Identifier: GPL-2.0-or-later
# void run_native(uint64_t regs[16], void (*fn)(void)): calls fn with the sixteen registers as regs has them (but
# RSP: fn runs on this stack), YMM0-15 and MXCSR as the bytes after them have them (run.h's Run from its r: 16
# XMM registers at +128, the upper halves of the YMM ones at +384, MXCSR at +640), and writes back what fn left in
# all of them. For tools/proofs/x86/native.c, which runs a test function's bytes on this machine's CPU. Needs AVX.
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
    stmxcsr [rip+host_mxcsr]
    vmovdqu xmm0, [rdi+128]
    vinsertf128 ymm0, ymm0, [rdi+384], 1
    vmovdqu xmm1, [rdi+144]
    vinsertf128 ymm1, ymm1, [rdi+400], 1
    vmovdqu xmm2, [rdi+160]
    vinsertf128 ymm2, ymm2, [rdi+416], 1
    vmovdqu xmm3, [rdi+176]
    vinsertf128 ymm3, ymm3, [rdi+432], 1
    vmovdqu xmm4, [rdi+192]
    vinsertf128 ymm4, ymm4, [rdi+448], 1
    vmovdqu xmm5, [rdi+208]
    vinsertf128 ymm5, ymm5, [rdi+464], 1
    vmovdqu xmm6, [rdi+224]
    vinsertf128 ymm6, ymm6, [rdi+480], 1
    vmovdqu xmm7, [rdi+240]
    vinsertf128 ymm7, ymm7, [rdi+496], 1
    vmovdqu xmm8, [rdi+256]
    vinsertf128 ymm8, ymm8, [rdi+512], 1
    vmovdqu xmm9, [rdi+272]
    vinsertf128 ymm9, ymm9, [rdi+528], 1
    vmovdqu xmm10, [rdi+288]
    vinsertf128 ymm10, ymm10, [rdi+544], 1
    vmovdqu xmm11, [rdi+304]
    vinsertf128 ymm11, ymm11, [rdi+560], 1
    vmovdqu xmm12, [rdi+320]
    vinsertf128 ymm12, ymm12, [rdi+576], 1
    vmovdqu xmm13, [rdi+336]
    vinsertf128 ymm13, ymm13, [rdi+592], 1
    vmovdqu xmm14, [rdi+352]
    vinsertf128 ymm14, ymm14, [rdi+608], 1
    vmovdqu xmm15, [rdi+368]
    vinsertf128 ymm15, ymm15, [rdi+624], 1
    ldmxcsr [rdi+640]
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
    stmxcsr [rdi+640]
    ldmxcsr [rip+host_mxcsr]
    vmovdqu [rdi+128], xmm0
    vextractf128 [rdi+384], ymm0, 1
    vmovdqu [rdi+144], xmm1
    vextractf128 [rdi+400], ymm1, 1
    vmovdqu [rdi+160], xmm2
    vextractf128 [rdi+416], ymm2, 1
    vmovdqu [rdi+176], xmm3
    vextractf128 [rdi+432], ymm3, 1
    vmovdqu [rdi+192], xmm4
    vextractf128 [rdi+448], ymm4, 1
    vmovdqu [rdi+208], xmm5
    vextractf128 [rdi+464], ymm5, 1
    vmovdqu [rdi+224], xmm6
    vextractf128 [rdi+480], ymm6, 1
    vmovdqu [rdi+240], xmm7
    vextractf128 [rdi+496], ymm7, 1
    vmovdqu [rdi+256], xmm8
    vextractf128 [rdi+512], ymm8, 1
    vmovdqu [rdi+272], xmm9
    vextractf128 [rdi+528], ymm9, 1
    vmovdqu [rdi+288], xmm10
    vextractf128 [rdi+544], ymm10, 1
    vmovdqu [rdi+304], xmm11
    vextractf128 [rdi+560], ymm11, 1
    vmovdqu [rdi+320], xmm12
    vextractf128 [rdi+576], ymm12, 1
    vmovdqu [rdi+336], xmm13
    vextractf128 [rdi+592], ymm13, 1
    vmovdqu [rdi+352], xmm14
    vextractf128 [rdi+608], ymm14, 1
    vmovdqu [rdi+368], xmm15
    vextractf128 [rdi+624], ymm15, 1
    vzeroupper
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
host_mxcsr: .long 0
.section .note.GNU-stack,"",@progbits
