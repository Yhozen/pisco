---
title: "The C runtime: what a 2016 game's start needs"
---
Rise of the Tomb Raider's exe calls the Universal C runtime through its API sets. Its start reaches functions the
runtime did not answer, or answered only in part:

- **Descriptors that share a file**: `_dup2` makes one descriptor name another's file. A file is closed only when no
  descriptor and no stream holds it any more. `freopen` of a standard stream keeps its descriptor, so after
  `freopen(..., stderr)`, `_write(2, ...)` goes to the file, as on Windows. `_write` and `_read` give `EBADF` for a
  descriptor that is not open.
- **Positional printf**: `__stdio_common_vsprintf_p` (`_sprintf_p` and its kin) takes `%2$s`, and widths and
  precisions from numbered arguments (`%1$*2$d`).
- **`swscanf`** (`__stdio_common_vswscanf`) reads through the narrow scanner. A literal is matched against the wide
  character itself, and `%s`, `%c` and `%[` store wide strings, as the wide forms do.
- **Threads and the end**: `_beginthread` and `_endthread`. `set_terminate` keeps a handler per thread, and
  `terminate()` calls it before the run stops.
- **`_strlwr`**, for the "C" locale.
- **`tests/run.sh ucrt`** runs a second program, `fixtures/ucrt/start.c`. Its 8 lines are what the documentation
  says, checked by hand.
