---
title: Windows text that is no UTF-8 keeps its letters
---

Faults in how a Windows program's text becomes UTF-16, and back:

- A letter that is no UTF-8 took the one to three letters after it with it. In text that is said to be UTF-8 each break is now
  one replacement character (U+FFFD), as on Windows, and what follows stays. Text that is right reads as before.
- A 64-bit program's old text, one byte a letter, keeps its accents and what follows them.
- A program that asks whether a text is UTF-8 is now told when it is not. It was always told yes.
- Half of a surrogate pair took the letter after it with it on the way to UTF-8. It is now one replacement character.
- In a 32-bit program, for a letter an old code page lacks the program gets the character it asked for in its place, and is
  told that one was lost. A buffer that is too short is filled before the call fails.

A test program's lines are checked on Windows itself, as a 32-bit and as a 64-bit program.
