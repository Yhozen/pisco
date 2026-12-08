---
title: FMOD's memset switch
---
Testing Chambers stopped in `fmodstudio.dll`'s `memset`, on a case of a switch the lifter had not recognised.

- the lifter recovers a switch whose sum lands in the base register: `mov eax,[r9+r8*4+rva]; add r9,rax; jmp r9`
  (the static C runtime's `memset`, in `fmod.dll` and `fmodstudio.dll`)
- every `jmp reg` left in Testing Chambers' 41 modules sorted by what the jump's register holds: 912 left, of 914;
  none is a switch. 715 read a pointer from a global (698 are Jolt's allocator hooks), 88 one from memory through a
  register, 15 copy an argument, 51 are thunks or chunks entered with the register set
- `tools/check-tables.py`: 0 wrong and 0 missing cases in each of the 41 modules; only FMOD's two DLLs lift to
  other C
- `fixtures/switch`: the form as `sw10`, its table in `.rdata`
