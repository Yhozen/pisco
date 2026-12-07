// SPDX-License-Identifier: GPL-2.0-or-later
// MSVC's switches on x64, written out as MSVC emits them (no compiler but MSVC makes them: clang and GCC make
// one table of offsets). Each is `int swN(int x)`; switch.c checks them against the same switches in C.
// The tables are in .text after their function, as MSVC places them; their entries are offsets from the
// image base (`@IMGREL`). The index tables are the formulas of switch.c's ref1, ref2 and ref3, written out.
        .intel_syntax noprefix
        .text

// ezRendererDX11's form: a byte index table, then a table of offsets, the image base in r13 and the address's
// index register (`[rax+r13+itab]`), `ja` before the `cdqe`
        .globl sw1
        .def sw1; .scl 2; .type 32; .endef
        .seh_proc sw1
sw1:
        push r13
        .seh_pushreg r13
        .seh_endprologue
        lea r13, [rip + __ImageBase]
        mov eax, ecx
        add eax, -2
        cmp eax, 0x2f
        ja .Lsw1_default
        cdqe
        movzx eax, byte ptr [rax + r13 + idx1@IMGREL]
        mov ecx, dword ptr [r13 + rax*4 + tab1@IMGREL]
        add rcx, r13
        jmp rcx
.Lsw1_case0: mov eax, 100
        jmp .Lsw1_end
.Lsw1_case1: mov eax, 101
        jmp .Lsw1_end
.Lsw1_case2: mov eax, 102
        jmp .Lsw1_end
.Lsw1_case3: mov eax, 103
        jmp .Lsw1_end
.Lsw1_case4: mov eax, 104
        jmp .Lsw1_end
.Lsw1_default: mov eax, -1
.Lsw1_end: pop r13
        ret
        .p2align 2
tab1:   .long .Lsw1_case0@IMGREL, .Lsw1_case1@IMGREL, .Lsw1_case2@IMGREL, .Lsw1_case3@IMGREL, .Lsw1_case4@IMGREL, .Lsw1_default@IMGREL
idx1:
  .byte 1,0,5,4,3,2,1,0,5,4,3,2,1,0,5,4,3,2,1,0,5,4,3,2
  .byte 1,0,5,4,3,2,1,0,5,4,3,2,1,0,5,4,3,2,1,0,5,4,3,2
        .seh_endproc

// a table of words for the index, the image base in rdx, `movsxd` before the compare
        .globl sw2
        .def sw2; .scl 2; .type 32; .endef
        .seh_proc sw2
sw2:
        .seh_endprologue
        lea rdx, [rip + __ImageBase]
        movsxd rax, ecx
        cmp ecx, 299
        ja .Lsw2_default
        movzx eax, word ptr [rdx + rax*2 + idx2@IMGREL]
        mov ecx, dword ptr [rdx + rax*4 + tab2@IMGREL]
        add rcx, rdx
        jmp rcx
.Lsw2_case0: mov eax, 200
        ret
.Lsw2_case1: mov eax, 201
        ret
.Lsw2_case2: mov eax, 202
        ret
.Lsw2_case3: mov eax, 203
        ret
.Lsw2_case4: mov eax, 204
        ret
.Lsw2_case5: mov eax, 205
        ret
.Lsw2_default: mov eax, -1
        ret
        .p2align 2
tab2:   .long .Lsw2_case0@IMGREL, .Lsw2_case1@IMGREL, .Lsw2_case2@IMGREL, .Lsw2_case3@IMGREL, .Lsw2_case4@IMGREL, .Lsw2_case5@IMGREL, .Lsw2_default@IMGREL
idx2:
  .short 3,4,0,5,5,0,4,3,4,0,5,5,0,4,3,4
  .short 0,5,5,0,4,3,4,0,5,5,0,4,3,4,0,5
  .short 5,0,4,3,4,0,5,5,0,4,3,4,0,5,5,0
  .short 4,3,4,0,5,5,0,4,3,4,0,5,5,0,4,3
  .short 4,0,5,5,0,4,3,4,0,5,5,0,4,3,4,0
  .short 5,5,0,4,3,4,0,5,5,0,4,3,4,0,5,5
  .short 0,4,3,4,0,5,5,0,4,3,4,0,5,5,0,4
  .short 3,4,0,5,5,0,4,3,4,0,5,5,0,4,3,4
  .short 0,5,5,0,4,3,4,0,5,5,0,4,3,4,0,5
  .short 5,0,4,3,4,0,5,5,0,4,3,4,0,5,5,0
  .short 4,3,4,0,5,5,0,4,3,4,0,5,5,0,4,3
  .short 4,0,5,5,0,4,3,4,0,5,5,0,4,3,4,0
  .short 5,5,0,4,3,4,0,5,5,0,4,3,4,0,5,5
  .short 0,4,3,4,0,5,5,0,4,3,4,0,5,5,0,4
  .short 3,4,0,5,5,0,4,3,4,0,5,5,0,4,3,4
  .short 0,5,5,0,4,3,4,0,5,5,0,4,3,4,0,5
  .short 5,0,4,3,4,0,5,5,0,4,3,4,0,5,5,0
  .short 4,3,4,0,5,5,0,4,3,4,0,5,5,0,4,3
  .short 4,0,5,5,0,4,3,4,0,5,5,0
        .seh_endproc

// the index table's address in a register of its own (a `lea` of it), the image base in r8, `ja` before `movsxd`
        .globl sw3
        .def sw3; .scl 2; .type 32; .endef
        .seh_proc sw3
sw3:
        .seh_endprologue
        lea r9, [rip + idx3]
        lea r8, [rip + __ImageBase]
        cmp ecx, 20
        ja .Lsw3_default
        movsxd rax, ecx
        movzx eax, byte ptr [r9 + rax]
        mov ecx, dword ptr [r8 + rax*4 + tab3@IMGREL]
        add rcx, r8
        jmp rcx
.Lsw3_case0: mov eax, 300
        ret
.Lsw3_case1: mov eax, 301
        ret
.Lsw3_case2: mov eax, 302
        ret
.Lsw3_case3: mov eax, 303
        ret
.Lsw3_case4: mov eax, 304
        ret
.Lsw3_default: mov eax, -1
        ret
        .p2align 2
tab3:   .long .Lsw3_case0@IMGREL, .Lsw3_case1@IMGREL, .Lsw3_case2@IMGREL, .Lsw3_case3@IMGREL, .Lsw3_case4@IMGREL
idx3:
  .byte 0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0
        .seh_endproc

// a function in two chunks, each with an exception-table entry of its own (MSVC's shrink-wrapping): the compare
// and the `lea` of the image base in the first, the jump through the table in the second
        .globl sw4
        .def sw4; .scl 2; .type 32; .endef
        .seh_proc sw4
sw4:
        push rbx
        .seh_pushreg rbx
        .seh_endprologue
        lea r8, [rip + __ImageBase]
        mov ebx, ecx
        cmp ecx, 7
        ja .Lsw4_default
        .seh_endproc
        .seh_proc sw4_chunk
sw4_chunk:
        .seh_endprologue
        movsxd rax, ebx
        mov ecx, dword ptr [r8 + rax*4 + tab4@IMGREL]
        add rcx, r8
        jmp rcx
.Lsw4_case0: mov eax, 400
        jmp .Lsw4_end
.Lsw4_case1: mov eax, 401
        jmp .Lsw4_end
.Lsw4_case2: mov eax, 402
        jmp .Lsw4_end
.Lsw4_case3: mov eax, 403
        jmp .Lsw4_end
.Lsw4_case4: mov eax, 404
        jmp .Lsw4_end
.Lsw4_case5: mov eax, 405
        jmp .Lsw4_end
.Lsw4_case6: mov eax, 406
        jmp .Lsw4_end
.Lsw4_case7: mov eax, 407
        jmp .Lsw4_end
.Lsw4_default: mov eax, -1
.Lsw4_end: pop rbx
        ret
        .p2align 2
tab4:   .long .Lsw4_case0@IMGREL, .Lsw4_case1@IMGREL, .Lsw4_case2@IMGREL, .Lsw4_case3@IMGREL, .Lsw4_case4@IMGREL, .Lsw4_case5@IMGREL, .Lsw4_case6@IMGREL, .Lsw4_case7@IMGREL
        .seh_endproc

// zlib's inflate: a compare of another value (`cmp eax,1000; jne`) on the path decoded first, the switch's own
// compare on a path decoded after the jump
        .globl sw5
        .def sw5; .scl 2; .type 32; .endef
        .seh_proc sw5
sw5:
        .seh_endprologue
        mov eax, ecx
        cmp eax, 1000
        jne .Lsw5_other
        mov eax, 3
        jmp .Lsw5_switch
.Lsw5_other: add eax, -100
        cmp eax, 9
        ja .Lsw5_default
.Lsw5_switch: lea rdx, [rip + __ImageBase]
        cdqe
        mov ecx, dword ptr [rdx + rax*4 + tab5@IMGREL]
        add rcx, rdx
        jmp rcx
.Lsw5_case0: mov eax, 500
        ret
.Lsw5_case1: mov eax, 501
        ret
.Lsw5_case2: mov eax, 502
        ret
.Lsw5_case3: mov eax, 503
        ret
.Lsw5_case4: mov eax, 504
        ret
.Lsw5_case5: mov eax, 505
        ret
.Lsw5_case6: mov eax, 506
        ret
.Lsw5_case7: mov eax, 507
        ret
.Lsw5_case8: mov eax, 508
        ret
.Lsw5_case9: mov eax, 509
        ret
.Lsw5_default: mov eax, -1
        ret
        .p2align 2
tab5:   .long .Lsw5_case0@IMGREL, .Lsw5_case1@IMGREL, .Lsw5_case2@IMGREL, .Lsw5_case3@IMGREL, .Lsw5_case4@IMGREL, .Lsw5_case5@IMGREL, .Lsw5_case6@IMGREL, .Lsw5_case7@IMGREL, .Lsw5_case8@IMGREL, .Lsw5_case9@IMGREL
        .seh_endproc

// d3dcompiler_47's cold chunk: the compare and the `lea` of the image base in the function, the jump through the
// table in a chunk far from it (at the end of this file) whose unwind information is chained to the function's,
// entered by a `jmp`; a case is back in the function. The assembler has no directive for a chained entry: the
// exception-table entries and unwind information are written out (.pdata, .xdata at the end)
        .globl sw6
        .def sw6; .scl 2; .type 32; .endef
sw6:
        push rbx
        lea r8, [rip + __ImageBase]
        mov eax, ecx
        cmp eax, 9
        ja .Lsw6_default
        jmp .Lsw6_cold
.Lsw6_case0: mov eax, 600
        pop rbx
        ret
.Lsw6_default: mov eax, -1
        pop rbx
        ret
.Lsw6_end:

// d3dcompiler_47's switch split by a binary search: the index table's index r8, its compare on a copy (`mov eax,r8d`)
// in a block reached by one branch from far above, out of reach of the instructions just before it
        .globl sw7
        .def sw7; .scl 2; .type 32; .endef
        .seh_proc sw7
sw7:
        .seh_endprologue
        lea r10, [rip + __ImageBase]
        mov r8d, ecx
        mov eax, r8d
        cmp r8d, 300
        jbe .Lsw7_low
        .rept 70
        lea rdx, [rdx + 1]
        .endr
        mov eax, -1
        ret
.Lsw7_low:
        je .Lsw7_300
        cmp eax, 40
        ja .Lsw7_default
        movzx eax, byte ptr [r10 + r8 + idx7@IMGREL]
        mov ecx, dword ptr [r10 + rax*4 + tab7@IMGREL]
        add rcx, r10
        jmp rcx
.Lsw7_case0: mov eax, 700
        ret
.Lsw7_case1: mov eax, 701
        ret
.Lsw7_case2: mov eax, 702
        ret
.Lsw7_case3: mov eax, 703
        ret
.Lsw7_300: mov eax, 799
        ret
.Lsw7_default: mov eax, -1
        ret
        .p2align 2
tab7:   .long .Lsw7_case0@IMGREL, .Lsw7_case1@IMGREL, .Lsw7_case2@IMGREL, .Lsw7_case3@IMGREL
idx7:
  .byte 0,3,2,1,0,3,2,1,0,3,2,1,0,3,2,1,0,3,2,1,0,3,2,1
  .byte 0,3,2,1,0,3,2,1,0,3,2,1,0,3,2,1,0
        .seh_endproc

        .text
// sw6's cold chunk
.Lsw6_cold:
        cdqe
        mov ecx, dword ptr [r8 + rax*4 + tab6@IMGREL]
        add rcx, r8
        jmp rcx
.Lsw6_case1: mov eax, 601
        pop rbx
        ret
.Lsw6_case2: mov eax, 602
        pop rbx
        ret
.Lsw6_case3: mov eax, 603
        pop rbx
        ret
.Lsw6_case4: mov eax, 604
        pop rbx
        ret
        .p2align 2
tab6:   .long .Lsw6_case0@IMGREL, .Lsw6_case1@IMGREL, .Lsw6_case2@IMGREL, .Lsw6_case3@IMGREL, .Lsw6_case4@IMGREL
        .long .Lsw6_default@IMGREL, .Lsw6_case1@IMGREL, .Lsw6_case0@IMGREL, .Lsw6_case3@IMGREL, .Lsw6_case2@IMGREL
.Lsw6_cold_end:

        .section .xdata,"dr"
        .p2align 2
.Lsw6_unwind:                        // version 1, a 1-byte prologue, one code: push rbx (UWOP_PUSH_NONVOL, rbx)
        .byte 1, 1, 1, 0
        .byte 1, 0x30
        .short 0
.Lsw6_cold_unwind:                   // version 1, UNW_FLAG_CHAININFO, no codes; then the function's entry
        .byte 0x21, 0, 0, 0
        .long sw6@IMGREL, .Lsw6_end@IMGREL, .Lsw6_unwind@IMGREL
        .section .pdata,"dr"
        .p2align 2
        .long sw6@IMGREL, .Lsw6_end@IMGREL, .Lsw6_unwind@IMGREL
        .long .Lsw6_cold@IMGREL, .Lsw6_cold_end@IMGREL, .Lsw6_cold_unwind@IMGREL
