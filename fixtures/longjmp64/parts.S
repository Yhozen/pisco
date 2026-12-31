# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/longjmp64/parts.S: what C cannot be made to give for certain (longjmp64.c has the rest)
    .text
# int own_setjmp(buffer, frame): what a setjmp of Microsoft's C runtime leaves in its documented _JUMP_BUFFER, linked into the program
    .globl own_setjmp
own_setjmp:
    movq %rdx, (%rcx)
    movq %rbx, 0x08(%rcx)
    leaq 8(%rsp), %rax
    movq %rax, 0x10(%rcx)
    movq %rbp, 0x18(%rcx)
    movq %rsi, 0x20(%rcx)
    movq %rdi, 0x28(%rcx)
    movq %r12, 0x30(%rcx)
    movq %r13, 0x38(%rcx)
    movq %r14, 0x40(%rcx)
    movq %r15, 0x48(%rcx)
    movq (%rsp), %rax
    movq %rax, 0x50(%rcx)
    stmxcsr 0x58(%rcx)
    fnstcw 0x5c(%rcx)
    movdqa %xmm6, 0x60(%rcx)
    movdqa %xmm7, 0x70(%rcx)
    movdqa %xmm8, 0x80(%rcx)
    movdqa %xmm9, 0x90(%rcx)
    movdqa %xmm10, 0xa0(%rcx)
    movdqa %xmm11, 0xb0(%rcx)
    movdqa %xmm12, 0xc0(%rcx)
    movdqa %xmm13, 0xd0(%rcx)
    movdqa %xmm14, 0xe0(%rcx)
    movdqa %xmm15, 0xf0(%rcx)
    xorl %eax, %eax
    ret

# int guarded(f, buffer): setjmp, then f(buffer). What setjmp gave the second time, and 256 when rbx is what it was at the setjmp
    .globl guarded
    .seh_proc guarded
guarded:
    pushq %rbx
    .seh_pushreg %rbx
    pushq %rsi
    .seh_pushreg %rsi
    pushq %rdi
    .seh_pushreg %rdi
    subq $0x20, %rsp
    .seh_stackalloc 0x20
    .seh_endprologue
    movq %rcx, %rsi
    movq %rdx, %rdi
    movl $0x1234, %ebx
    movq %rdi, %rcx
    movq %rsp, %rdx
    callq own_setjmp
    testl %eax, %eax
    jne 1f
    movl $0x9999, %ebx
    movq %rdi, %rcx
    callq *%rsi
    movl $-1, %eax
    jmp 2f
1:  xorl %ecx, %ecx
    cmpl $0x1234, %ebx
    sete %ch
    orl %ecx, %eax
2:  addq $0x20, %rsp
    popq %rdi
    popq %rsi
    popq %rbx
    ret
    .seh_endproc

# void through(f, x): f(x), called from the function's second part, whose unwind record is chained to the first's: MSVC gives a part
# that saves more registers one of its own. The first part's handler is the whole function's. (The records by hand: the assembler
# has no words for chained ones)
    .globl through
through:
    pushq %rbx
    pushq %rbp
    subq $0x58, %rsp
prologue_a:
    testq %rcx, %rcx
    je part_c
part_b:
    movq %rsi, 0x48(%rsp)
prologue_b:
    movq %rcx, %rax
    movq %rdx, %rcx
    movl $1, %ebx
    movl $2, %ebp
    movl $3, %esi
    callq *%rax
    movq 0x48(%rsp), %rsi
part_c:
    addq $0x58, %rsp
    popq %rbp
    popq %rbx
    ret
end_c:
    .section .pdata, "dr"
    .p2align 2
    .rva through, part_b, record_a
    .rva part_b, part_c, record_b
    .rva part_c, end_c, record_c
    .section .xdata, "dr"
    .p2align 2
record_a:                                        # version 1, a handler for unwinds; the prologue's bytes, three codes, no frame register
    .byte 0x11, prologue_a - through, 3, 0
    .byte prologue_a - through, 0xA2             # rsp less 0x58
    .byte 2, 0x50                                # push rbp
    .byte 1, 0x30                                # push rbx
    .short 0
    .rva passed
    .p2align 2
record_b:                                        # version 1, chained; one code of two slots
    .byte 0x21, prologue_b - part_b, 2, 0
    .byte prologue_b - part_b, 0x64              # rsi saved at 9 * 8
    .short 9
    .rva through, part_b, record_a
    .p2align 2
record_c:
    .byte 0x21, 0, 0, 0
    .rva through, part_b, record_a
