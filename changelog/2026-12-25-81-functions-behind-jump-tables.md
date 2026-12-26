---
title: "Functions that hid behind a table or a text in 32-bit programs"
---

A 32-bit Windows program keeps the tables of its `switch`es, and short texts, between its functions. Three cases made
PISCO read such bytes as code, or as more of a table than there is, and leave out the function behind them. The program
then stopped when it called that function ("no lifted function").

- **A text before a function.** The bytes of a short text can read as instructions. A function that starts with a write
  into its own code segment does not exist in these programs, so a text that reads so is no longer taken for one.
- **A table's end.** A program that can be moved lists every address in it. A table whose first slot is in that list now
  ends at the first slot that is not. MinGW's `printf` has a table of 91 slots that was read as 256, on into the table
  of the function behind it. (A slot of 0 does not end a table, and a program whose list does not name the table is read
  as before.)
- **A call that does not return, right before the function's own table.** The function now ends where the table starts.

Found with Strife, LUFTRAUSERS and SteamWorld Dig. Strife's `cgame.dll` with the DLLs it loads has 159,235 functions,
20 more than before, and none is lost; of its 1,468 tables two have fewer cases, `printf`'s, which were another's.
DOS and 64-bit programs are read as before.
