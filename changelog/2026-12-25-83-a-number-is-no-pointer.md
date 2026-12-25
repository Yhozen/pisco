---
title: "Functions a number hid in a 32-bit DLL that was moved"
---

PISCO finds much of a 32-bit program by its pointers: a word that holds the address of code may name a function. DLLs
are moved to low addresses beside the program, and there many words that are no pointers look like one: two letters of
UTF-16 text, or two numbers of a table. Such a false function can begin one byte before a real one and read over it,
and the real one was left out.

Windows gives a DLL that can be moved a list of every address in it. In a DLL that was moved, a word is now a pointer
into it only if that list names the word.

Found with Super Hexagon. With its DLLs it has 142 functions fewer: 147 false ones are gone, and five real ones of
SDL2 are there that were missing. None of the 147 is named by the list. Tag has 83 fewer, all of them false. Programs
and DLLs that stay where they were linked are read as before.
