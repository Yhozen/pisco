---
title: A DOS program that writes over its own code, in more ways
---

Games on the Build engine (NAM, Duke Nukem 3D) draw with loops that write shift counts, strides and addresses into
their own instructions first. The lifter knew this from Daggerfall, whose written code lies among its data. It now
finds it in a program's code too, and reads each written field from memory where the instruction runs.

- **Through a register**: an address loaded first and written through within the next eight instructions (Apogee's
  sound library).
- **A byte that changes the instruction**: `mov ah, [edi]` made `mov al, [edi]` by its ModRM byte. Both are lifted, and
  the byte in memory says which one runs. This is done for instructions of one kind that touch no flag.
- **Anything else stops the app**: each written byte the lifted code does not read is compared, where the
  instruction runs, with the byte that was lifted. Before, the lifter only said so and the old instruction ran.
- **`shld` and `shrd`** took their count from the file, even where the program had written another.
- **A jump to one of many pieces of code of one size**, with no table: its shift says how far apart they are.
- **`popf` and `popfd`** set the interrupt flag, and a **stack in a selector with a base** is where the program put it.

- **A routine that is copied and run where it was copied** (Daggerfall's lighting): only what lies in the copy reads
  its fields there. A routine elsewhere that it calls, and an interrupt that comes meanwhile, read their own. (The copy
  calling its own original is not told apart, and a part of less than 8 bytes is not seen.)

- **A routine behind a table**, in a program's data, whose address is only stored in a field and called there. Four of
  Daggerfall's texture mappers were missing, and the game stopped in its first dungeon when it needed one ("no lifted
  function").
- **`loop` and `jcxz` that count in CX**: Daggerfall's questions for a character's class stopped at one.

A store the lifter does not find still runs the old code: one whose address is worked out further away, has an index, or
is a string instruction's. `SW_SMC=1` shows the bytes that changed. Where a selector's limit reaches past its own base,
an ESP can be an offset or a saved address; it is taken as an offset, and the log says so.

For Windows programs two things change: a written count of a `shld` or `shrd` is read too, and `loop`, `loope`, `loopne`
and `jcxz` with the prefix 67h count in CX (they counted in ECX).
