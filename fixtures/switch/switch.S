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

// d3dcompiler_47's switch at 0x40d59: its index table's block reached by `cmp eax,0x30; jbe` from above, a compare
// of another path just before it in address order (`cmp eax,0; ja`), which had bounded the index table at 1
        .globl sw8
        .def sw8; .scl 2; .type 32; .endef
        .seh_proc sw8
sw8:
        .seh_endprologue
        lea r8, [rip + __ImageBase]
        mov eax, ecx
        cmp eax, 0x30
        jbe .Lsw8_table
        cmp eax, 1000
        je .Lsw8_other              // (decoded before .Lsw8_table: the lifter pops the last branch's target first)
        mov eax, -1
        ret
.Lsw8_other:
        xor eax, eax
        cmp eax, 0
        ja .Lsw8_default
        mov eax, -2
        ret
.Lsw8_table:
        movzx eax, byte ptr [r8 + rax + idx8@IMGREL]
        mov ecx, dword ptr [r8 + rax*4 + tab8@IMGREL]
        add rcx, r8
        jmp rcx
.Lsw8_case0: mov eax, 800
        ret
.Lsw8_case1: mov eax, 801
        ret
.Lsw8_case2: mov eax, 802
        ret
.Lsw8_case3: mov eax, 803
        ret
.Lsw8_case4: mov eax, 804
        ret
.Lsw8_default: mov eax, -1
        ret
        .p2align 2
tab8:   .long .Lsw8_case0@IMGREL, .Lsw8_case1@IMGREL, .Lsw8_case2@IMGREL, .Lsw8_case3@IMGREL, .Lsw8_case4@IMGREL
idx8:
  .byte 0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0,3,1,4,2
  .byte 0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0,3,1,4,2,0,3,1,4
        .seh_endproc

// two switches in one function, each table's base a `lea` of the image base just before it: the lifter shared the
// cases of jumps whose tables the same `lea` names (bionic's memcmp, one table for 11 jumps), and the image base
// is every MSVC table's: each of d3dcompiler_47's switches had taken the other switches' cases of its function
        .globl sw9
        .def sw9; .scl 2; .type 32; .endef
        .seh_proc sw9
sw9:
        .seh_endprologue
        cmp ecx, 1
        ja .Lsw9_second
        lea r8, [rip + __ImageBase]
        movsxd rax, ecx
        mov edx, dword ptr [r8 + rax*4 + tab9a@IMGREL]
        add rdx, r8
        jmp rdx
.Lsw9_second:
        lea eax, [rcx - 2]
        cmp eax, 2
        ja .Lsw9_default
        lea r9, [rip + __ImageBase]
        cdqe
        mov edx, dword ptr [r9 + rax*4 + tab9b@IMGREL]
        add rdx, r9
        jmp rdx
.Lsw9_case0: mov eax, 900
        ret
.Lsw9_case1: mov eax, 901
        ret
.Lsw9_case2: mov eax, 902
        ret
.Lsw9_case3: mov eax, 903
        ret
.Lsw9_case4: mov eax, 904
        ret
.Lsw9_default: mov eax, -1
        ret
        .p2align 2
tab9a:  .long .Lsw9_case0@IMGREL, .Lsw9_case1@IMGREL
tab9b:  .long .Lsw9_case2@IMGREL, .Lsw9_case3@IMGREL, .Lsw9_case4@IMGREL
        .seh_endproc

// MSVC's C runtime memset (fmodstudio.dll at RVA 0x1037f0, LF3): the sum lands in the base register, not in the
// one the entry was loaded into (`mov eax,[r9+r8*4+rva]; add r9,rax; ...; mov rax,r11; jmp r9`), the bound a
// `jbe` from the function's start to the table's block, the table in another section (_RDATA there). A leaf with
// no unwind information; each case follows the one before's `ret` with no padding, so none looks like a function
        .globl sw10
        .def sw10; .scl 2; .type 32; .endef
sw10:
        mov r11d, 1000
        movsxd r8, ecx
        cmp r8, 4
        jbe .Lsw10_small
        mov eax, -1
        ret
.Lsw10_small:
        lea r9, [rip + __ImageBase]
        mov eax, dword ptr [r9 + r8*4 + tab10@IMGREL]
        add r9, rax
        mov rax, r11
        jmp r9
.Lsw10_case0: ret
.Lsw10_case1: add eax, 1
        ret
.Lsw10_case2: add eax, 2
        ret
.Lsw10_case3: add eax, 3
        ret
.Lsw10_case4: add eax, 4
        ret
        .section .rdata,"dr"
        .p2align 2
tab10:  .long .Lsw10_case4@IMGREL, .Lsw10_case3@IMGREL, .Lsw10_case2@IMGREL, .Lsw10_case1@IMGREL, .Lsw10_case0@IMGREL

        .text
// a switch without a table, each case the load of another global, after which the cases meet again and what is left of
// x is not kept (Unreal Engine's visibility of a widget). Clang makes a table of the globals' addresses of it, each the
// symbol of guest memory plus an offset, and wasm-ld writes 0 for that symbol in data (tools/build-app.sh: no switch
// becomes a table of its answers). A leaf with no unwind information
        .globl sw11
        .def sw11; .scl 2; .type 32; .endef
sw11:
        test ecx, ecx
        je .Lsw11_case0
        sub ecx, 1
        je .Lsw11_case1
        sub ecx, 1
        je .Lsw11_case2
        sub ecx, 1
        je .Lsw11_case3
        cmp ecx, 1
        jne .Lsw11_case0
        mov eax, dword ptr [rip + val11 + 16]
        jmp .Lsw11_end
.Lsw11_case3: mov eax, dword ptr [rip + val11 + 12]
        jmp .Lsw11_end
.Lsw11_case2: mov eax, dword ptr [rip + val11 + 8]
        jmp .Lsw11_end
.Lsw11_case1: mov eax, dword ptr [rip + val11 + 4]
        jmp .Lsw11_end
.Lsw11_case0: mov eax, dword ptr [rip + val11]
.Lsw11_end: xor ecx, ecx
        ret
        .data
        .p2align 2
val11:  .long 1100, 1117, 1134, 1151, 1168

        .text
// LF4: flags into a chunk. MSVC's shrink-wrapping makes a chunk of a function an entry of its own (its .pdata entry,
// its unwind information chained to the function's), entered after a compare whose flags it reads: ezFoundation's
// ReplaceSubString (`cmp ebp,r12d; jne chunk` ... `chunk: mov [rsp+0x70],r14; jbe`). fl1 enters its chunk by a
// `jne`, fl2 by a `jmp` to a chunk that jumps on to another chunk, fl3 by a `jmp` after a `comiss` (ezTerrainPlugin's
// `comiss; jmp chunk` ... `chunk: seta al`). The chunks are at the end of the file.
        .globl fl1
        .def fl1; .scl 2; .type 32; .endef
fl1:
        push rbx
        mov ebx, ecx
        cmp ebx, 500
        jne .Lfl1_chunk
        mov eax, 1100
        pop rbx
        ret
.Lfl1_end:

        .globl fl2
        .def fl2; .scl 2; .type 32; .endef
fl2:
        push rbx
        mov ebx, ecx
        cmp ebx, 1000
        jmp .Lfl2_chunk1
.Lfl2_end:

        .globl fl3
        .def fl3; .scl 2; .type 32; .endef
fl3:
        push rbx
        cvtsi2ss xmm0, ecx
        mov eax, 700
        cvtsi2ss xmm1, eax
        comiss xmm0, xmm1
        jmp .Lfl3_chunk
.Lfl3_end:

// LF4's flags still pass where a jump goes to another function's entry: fl4 jumps after its compare to code with an
// exception-table entry of its own, not chained to fl4's (since LF5, fl1 to fl3's chunks are their functions' code)
        .globl fl4
        .def fl4; .scl 2; .type 32; .endef
fl4:
        push rbx
        mov ebx, ecx
        cmp ebx, 1000
        jmp .Lfl4_other
.Lfl4_end:

// LF5: a loop across the chunks of one function (ezCore's bounding box at RVA 0x254230, a min/max ladder whose
// `jmp`s go to the middle of a chunk). lp1's first chunk holds the loop's head and runs on into its second. Every turn
// jumps from the second chunk to the middle of the third (far away, at the end of the file: .Llp1_m1, or its start on
// an odd turn), which jumps back to the middle of the second (.Llp1_back); the back edge `jl` crosses the second
// chunk's start. Each `jmp` into another chunk, or to an address such a jump had made an entry, was a call that does
// not come back: every turn nested two calls, and a few million turns overflowed Node's stack.
        .globl lp1
        .def lp1; .scl 2; .type 32; .endef
lp1:
        push rbx
        mov edx, ecx
        xor eax, eax
        xor ebx, ebx
        test edx, edx
        jle .Llp1_done
.Llp1_head:
        add eax, ebx
.Llp1_end:
.Llp1_chunk:
        test bl, 1
        jnz .Llp1_cold
        add eax, 7
        jmp .Llp1_m1
.Llp1_back:
        inc ebx
        cmp ebx, edx
        jl .Llp1_head
.Llp1_done:
        pop rbx
        ret
.Llp1_chunk_end:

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

// fl1's and fl2's chunks: each starts with what writes no flags, as MSVC's (the save of a register it shrink-wrapped)
.Lfl1_chunk:
        mov qword ptr [rsp + 16], r14
        jbe .Lfl1_below
        mov eax, 1101
        pop rbx
        ret
.Lfl1_below:
        mov eax, 1102
        pop rbx
        ret
.Lfl1_chunk_end:
.Lfl2_chunk1:
        mov qword ptr [rsp + 16], r14
        jmp .Lfl2_chunk2
.Lfl2_chunk1_end:
.Lfl2_chunk2:
        mov eax, 1200
        jl .Lfl2_less
        mov eax, 1201
.Lfl2_less:
        pop rbx
        ret
.Lfl2_chunk2_end:
.Lfl3_chunk:
        seta al
        movzx eax, al
        add eax, 1300
        pop rbx
        ret
.Lfl3_chunk_end:
.Lfl4_other:
        mov eax, 1400
        jle .Lfl4_le
        mov eax, 1401
.Lfl4_le:
        pop rbx
        ret
.Lfl4_other_end:
// lp1's third chunk: entered at its start on an odd turn, in its middle on an even one
.Llp1_cold:
        sub eax, 3
.Llp1_m1:
        test bl, 2
        jz .Llp1_b
        xor eax, 0x5a5a
        jmp .Llp1_back
.Llp1_b:
        lea eax, [rax + rbx*2]
        jmp .Llp1_back
.Llp1_cold_end:

        .section .xdata,"dr"
        .p2align 2
.Lsw6_unwind:                        // version 1, a 1-byte prologue, one code: push rbx (UWOP_PUSH_NONVOL, rbx)
        .byte 1, 1, 1, 0
        .byte 1, 0x30
        .short 0
.Lsw6_cold_unwind:                   // version 1, UNW_FLAG_CHAININFO, no codes; then the function's entry
        .byte 0x21, 0, 0, 0
        .long sw6@IMGREL, .Lsw6_end@IMGREL, .Lsw6_unwind@IMGREL
.Lfl_unwind:                         // fl1, fl2, fl3: push rbx, as sw6's
        .byte 1, 1, 1, 0
        .byte 1, 0x30
        .short 0
.Lfl1_chunk_unwind:
        .byte 0x21, 0, 0, 0
        .long fl1@IMGREL, .Lfl1_end@IMGREL, .Lfl_unwind@IMGREL
.Lfl2_chunk_unwind:
        .byte 0x21, 0, 0, 0
        .long fl2@IMGREL, .Lfl2_end@IMGREL, .Lfl_unwind@IMGREL
.Lfl3_chunk_unwind:
        .byte 0x21, 0, 0, 0
        .long fl3@IMGREL, .Lfl3_end@IMGREL, .Lfl_unwind@IMGREL
.Llp1_chunk_unwind:
        .byte 0x21, 0, 0, 0
        .long lp1@IMGREL, .Llp1_end@IMGREL, .Lfl_unwind@IMGREL
        .section .pdata,"dr"
        .p2align 2
        .long sw6@IMGREL, .Lsw6_end@IMGREL, .Lsw6_unwind@IMGREL
        .long .Lsw6_cold@IMGREL, .Lsw6_cold_end@IMGREL, .Lsw6_cold_unwind@IMGREL
        .long fl1@IMGREL, .Lfl1_end@IMGREL, .Lfl_unwind@IMGREL
        .long fl2@IMGREL, .Lfl2_end@IMGREL, .Lfl_unwind@IMGREL
        .long fl3@IMGREL, .Lfl3_end@IMGREL, .Lfl_unwind@IMGREL
        .long .Lfl3_chunk@IMGREL, .Lfl3_chunk_end@IMGREL, .Lfl3_chunk_unwind@IMGREL
        .long .Lfl1_chunk@IMGREL, .Lfl1_chunk_end@IMGREL, .Lfl1_chunk_unwind@IMGREL
        .long .Lfl2_chunk1@IMGREL, .Lfl2_chunk1_end@IMGREL, .Lfl2_chunk_unwind@IMGREL
        .long .Lfl2_chunk2@IMGREL, .Lfl2_chunk2_end@IMGREL, .Lfl2_chunk_unwind@IMGREL
        .long fl4@IMGREL, .Lfl4_end@IMGREL, .Lfl_unwind@IMGREL
        .long .Lfl4_other@IMGREL, .Lfl4_other_end@IMGREL, .Lfl_unwind@IMGREL
        .long lp1@IMGREL, .Llp1_end@IMGREL, .Lfl_unwind@IMGREL
        .long .Llp1_chunk@IMGREL, .Llp1_chunk_end@IMGREL, .Llp1_chunk_unwind@IMGREL
        .long .Llp1_cold@IMGREL, .Llp1_cold_end@IMGREL, .Llp1_chunk_unwind@IMGREL
