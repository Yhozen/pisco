---
title: A DOS program that writes over its own code, in more ways
---

Games on the Build engine (NAM, Duke Nukem 3D) draw with loops that write shift counts, strides and addresses into
their own instructions first. The lifter knew this from Daggerfall, whose written code lies among its data. It now
finds it in a program's code too, and reads each written field from memory where the instruction runs.

- **Through a register**: an address loaded first and written through a few instructions later (Apogee's sound library).
- **A byte that changes the instruction**: `mov ah, [edi]` made `mov al, [edi]` by its ModRM byte. Both are lifted, and
  the byte in memory says which one runs. A value nobody wrote as a constant stops the app.
- **`shld` and `shrd`** took their count from the file, even where the program had written another. A field the lifted
  code does not read is now said when the program is lifted, and stops the app if it gets there.
- **A jump to one of many pieces of code of one size**, with no table: its shift says how far apart they are.
- **`popfd`** sets the interrupt flag, and a **stack in a selector with a base** is where the program put it.

Only DOS programs change: Windows programs give the same C as before.
