---
title: "Functions a number hid in a 32-bit DLL that was moved"
---

PISCO finds much of a 32-bit program by its pointers: a word in its data that holds the address of code may name a
function. DLLs are moved to low addresses beside the program, and there many words that are no pointers look like one:
two letters of UTF-16 text, or two numbers of a table. Such a false function can begin one byte before a real one and
read over it, and the real one was left out.

Windows gets a list of every address in a DLL that can be moved. For a DLL that was moved, a word in data, or a number
in a `push` or `mov`, now counts as a pointer into it only if that list names it.

Found with Super Hexagon. With its DLLs it has 142 functions fewer: 147 are gone, and five of SDL2 are there that were
missing. Tag has 146 fewer. The list names none of the functions that are gone. Programs and DLLs that stay where they
were linked are read as before.
