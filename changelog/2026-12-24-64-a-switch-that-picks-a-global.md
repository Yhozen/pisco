---
title: A switch that picks a global reads it
---

Some functions choose between global values: case 1 loads `[a]`, case 2 loads `[b]`. From four such cases on, clang made
a table of the addresses. An address in lifted code is a symbol plus an offset, and the linker writes 0 for that symbol
in a table, without the offset. So every case but the default read address 0, and got a zero, with no message.

Found with Gothic 1 Remake: Nyras Prologue: every widget that is "visible, but not to the mouse" was invisible, the
main menu among them. Its program had 178 such entries, Shadow of the Tomb Raider's 8.

- `tools/build-app.sh` and `pisco build` compile lifted code with `-switch-to-lookup=false`: no switch becomes a table of its answers. A
  switch that jumps still has its jump table.
- `fixtures/switch` has the form as `sw11`; it failed before, in 32-bit and 64-bit memory.
- `pisco build` sees the other flags and compiles an app anew. With `tools/build-app.sh`, delete the app's `app*.c.o`:
  it goes by dates, and objects from before keep the tables.
