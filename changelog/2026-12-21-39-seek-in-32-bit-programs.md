---
title: "`SetFilePointerEx` in 32-bit programs"
---
The function takes a 64-bit offset. In a 32-bit program that is two places among the arguments, and the runtime read
one, so it took what follows from the wrong place.

- **What went wrong**: a program that asked for the new position got none, and its file stood past the end. A seek
  back from the end stopped the program (memory access out of bounds). Only a seek from the start that asked for no
  position was right.
- **Now** the offset, the place for the new position and the "from where" are read as Windows passes them. 64-bit
  programs were not affected.
- **`tests/run.sh win32api`** checks six seeks, a write after a seek and what the file then holds, in 7 more lines.
