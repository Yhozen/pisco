---
title: "The lifter bounds a switch by a register its function keeps a constant in"
---
Rise of the Tomb Raider's bit reader (0x140bcc900) keeps a switch's bound in ESI. It sets `mov esi,7` at its entry and
again after the blocks that use ESI for something else. The compare, `cmp eax,esi; ja default`, is in a chained chunk
after a join. No single path leads back from it to a `mov`, so the lifter found no bound and left the `jmp` to the
runtime, which stopped the game.

- **The bound**: when nothing else bounds a 64-bit table, and no range lets it be read without a bound, the lifter
  follows that one register forward over the function and its chained chunks. Only the registers a call keeps
  qualify (RBX, RBP, RSI, RDI, R12 to R15). A `mov` of a constant sets it. Any other write leaves it unknown. The
  compare bounds the table when the register holds the same constant there on every path.
- **Its check**: the bound's entries must all be read, and each must be code inside the function's ranges, or the
  table is not kept. Only a table left unresolved before can change.
- **What it changes**: in Rise of the Tomb Raider's six images, 959 tables to 960 and 109 `jmp reg` left to 108; one
  function's C changed. 32 other 64-bit programs lift to the same bytes: the 64-bit fixtures this Mac builds, vkQuake,
  three of ezEngine's samples and `d3dcompiler_47`. 32-bit programs do not take this path (Tag, Narbacular Drop and
  crt32: the same bytes). The game's lift took 10.0 to 10.2 s before and after.
