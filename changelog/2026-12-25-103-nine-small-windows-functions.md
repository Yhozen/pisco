---
title: Nine small Windows functions
---

Nine functions that games for Windows ask for and the runtime did not have. Volgarr the Viking imports them all.

- **Text**: `lstrcpynA`, and `wsprintfW` with Windows' own rules, which are not the C runtime's
- **Windows and the pointer**: `GetWindowInfo`, `OffsetRect`, `CreateCursor`, `DestroyCursor`. A game that makes a blank
  cursor to hide the pointer has no arrow drawn over it in 64-bit games
- **DirectInput 7**: `DirectInputCreateEx`
- **Refused, as nothing here can do them**: `SendInput` (a program makes no input) and `SetCaretPos` (there is no text
  caret). They fail with Windows' error, and the log says so once

32-bit and 64-bit games get the same answers. In 64-bit games `GetWindowInfo` now also gives the window's class.
Text in broken UTF-8 no longer loses the letters after the broken one when a game turns it into Windows' own.
A test program prints 94 lines, and Windows itself prints the same but for the two where `SendInput` does its work.
