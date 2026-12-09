# SPDX-License-Identifier: GPL-2.0-or-later
# void run32(void): runs a 32-bit test function on this machine's CPU, in 32-bit mode, from a 64-bit Linux process
# (for tools/proofs/x86/native32.c). Linux gives every process a 32-bit code segment (selector 0x23, __USER32_CS)
# beside its 64-bit one (0x33): a far return to 0x23 switches the CPU to 32-bit (compatibility) mode, and one to 0x33
# switches back. The binary is linked without PIE, so this code, run32_regs and the stack are below 4 GiB.
#
# In:  run32_regs[8] (EAX ECX EDX EBX ESP EBP ESI EDI; ESP is where the return address goes), run32_fn, and run32_fx:
#      the x87 and SSE state the function starts from, as fxrstor reads it (512 bytes)
# Out: run32_regs[8] as the function left them (ESP after its ret), run32_fx as fxsave writes it after the function
# The process's own x87 and SSE state is put back after (fxsave and fxrstor run in compatibility mode as in 64-bit
# mode without REX.W: the 32-bit layout, whose registers are where the 64-bit one has them).
.intel_syntax noprefix
.text
.code64
.globl run32
run32:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    mov [rip+saved_rsp], rsp
    mov ax, ds
    mov [rip+saved_ds], ax
    mov ax, es
    mov [rip+saved_es], ax
    fxsave [rip+host_fx]
    lea rsp, [rip+stack32_top]
    push 0x23
    lea rax, [rip+in32]
    push rax
    retfq
.code32
in32:
    mov ax, ss                      # (DS and ES are 0 in a 64-bit process: in 32-bit mode they must be a segment)
    mov ds, ax
    mov es, ax
    fxrstor [run32_fx]
    mov esp, [run32_regs+16]        # the return address at run32_regs[4], then the function's: its ret comes back
    add esp, 4
    mov eax, offset out32
    push eax
    push dword ptr [run32_fn]
    mov ecx, [run32_regs+4]
    mov edx, [run32_regs+8]
    mov ebx, [run32_regs+12]
    mov ebp, [run32_regs+20]
    mov esi, [run32_regs+24]
    mov edi, [run32_regs+28]
    mov eax, [run32_regs]
    cld
    ret
out32:
    mov [run32_regs], eax
    mov [run32_regs+4], ecx
    mov [run32_regs+8], edx
    mov [run32_regs+12], ebx
    mov [run32_regs+16], esp
    mov [run32_regs+20], ebp
    mov [run32_regs+24], esi
    mov [run32_regs+28], edi
    fxsave [run32_fx]
    mov esp, offset stack32_top
    push 0x33
    mov eax, offset back64
    push eax
    retf
.code64
back64:
    mov rsp, [rip+saved_rsp]
    call run32_segments
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret
# DS and ES, the x87 and SSE as they were in 64-bit mode (native32.c calls it after a #DE too, which leaves 32-bit mode
# by a signal)
.globl run32_segments
run32_segments:
    fxrstor [rip+host_fx]
    mov ax, [rip+saved_ds]
    mov ds, ax
    mov ax, [rip+saved_es]
    mov es, ax
    ret
.bss
.globl run32_regs, run32_fn, run32_fx
.align 16
run32_fx: .space 512
host_fx: .space 512
run32_regs: .space 32
run32_fn: .long 0
saved_rsp: .quad 0
saved_ds: .word 0
saved_es: .word 0
.align 16
stack32: .space 65536
stack32_top:
.section .note.GNU-stack,"",@progbits
