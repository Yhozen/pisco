---
title: "64-bit values in 32-bit programs, in the C runtime"
---
In a 32-bit program a 64-bit argument takes two places on the stack, and a 64-bit result two registers. Nine functions
of the C runtime read one place, or left the result's upper half as it was.

- **Now right in 32-bit programs**: `_time64`, `_mktime64`, `_difftime64`, `_strtoi64`, `_strtoui64`, `_lseeki64`,
  `_filelengthi64`, `_ftelli64` and `_fseeki64`.
- **`strncpy_s` with `_TRUNCATE`** gave a 32-bit program an empty text and an error for one that is too long. It cuts
  it now, as in a 64-bit program.
- **`_mktime64`** answers -1 for a date before 1970, as documented, for both widths.
- **Tests**: `tests/run.sh ucrt` checks all of them in five more lines, for 64 and for 32 bits. `win64api` runs its
  program for 32 bits too, and compares the 12 lines whose functions both bases share.
