---
title: "Functions that hid behind a table or a text in 32-bit programs"
---

A 32-bit Windows program keeps the tables of its `switch`es, and short texts, between its functions. Three cases made
PISCO read such bytes as code, or as more of a table than there is, and leave out the function behind them. The program
then stopped when it called that function ("no lifted function").

- **A text before a function.** The bytes of a short text can read as instructions. Code that writes into its own code
  segment does not exist in these programs, so a text that reads so is no longer taken for code.
- **A table's end.** A program that can be moved lists every address in it. An entry of a table that is not in that list
  now ends the table: one of 7 entries was read as 256.
- **A call that does not return, right before the function's own table.** The function now ends there.

Found with Strife, LUFTRAUSERS and SteamWorld Dig. The lifted code itself has the same form as before.
