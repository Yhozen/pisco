---
title: "The lifter reads 64-bit jump tables again once their function is decoded"
---
The lifter reads a 64-bit program's jump table when it decodes the `jmp`. It may get there before the branch that
holds the table's bound. GOG's `steam_api64` (a JSON lexer, MSVC's two-level switch) is reached that way through a
`jmp` past its `cmp ecx,0xf5; ja`. The first read took its bound from an older compare of another value, and kept 11
of 44 cases. Rise of the Tomb Raider's start then jumped to a case that had not been lifted.

- **The second read**: once a function is decoded, each table read when its `jmp` was decoded is read again. Its
  new targets are added only when the read is sure and every one of them is code of the function's own ranges.
  Tables only grow. The table kept for a split function's other chunks stays the first read's unless it grows.
- **What it changes**: in Rise of the Tomb Raider's six images, two tables (the exe's 4 to 7 cases, `steam_api64`'s
  11 to 44) and two new functions. 32 other 64-bit programs lift to the same bytes as before: the 64-bit fixtures,
  vkQuake, three of ezEngine's samples and `d3dcompiler_47`. 32-bit programs do not take this path.
