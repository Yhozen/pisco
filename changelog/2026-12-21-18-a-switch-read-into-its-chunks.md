---
title: "The lifter reads a switch's table into its function's other chunks"
---
Rise of the Tomb Raider's strict run stopped at a case its lifted code did not have. The switch at 0x14039d09b is
indexed by `and eax,0xf`: 16 entries. Entries 0 and 9 go to its default, which MSVC moved into a chained chunk of the
function. A table bounded only by what its index can hold is read while its entries are code of the function. The
lifter took the function to be the chunk that holds the `jmp`. It stopped at entry 9, and four cases named only by
the entries after it were not lifted.

- **The function's code**: on a 64-bit PE, such a read now takes the function as all its chunks (the exception
  table's chained entries), both for where an entry may land and for where an instruction starts.
- **What it changes**: two switches of the game. This one has 11 targets where 7 were read. The one in the function
  at 0x14039f950 has 6 where 1 was read: its first four entries go to its default, in a chunk. The other programs compared
  lift to the same code.
