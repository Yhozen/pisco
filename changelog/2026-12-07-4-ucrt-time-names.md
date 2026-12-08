---
title: Testing Chambers' C runtime functions
---
Testing Chambers' `ezPlayer.exe` (ezEngine 26.9) imports 14 functions of the Universal C runtime that the 64-bit
runtime did not answer. Now it does, before the image is built.

- `_Getdays`, `_Getmonths`, `_Gettnames` and their wide forms: the "C" locale's day and month names, as msvcp140's
  `time_get` and `time_put` read them
- `_Strftime` and `_Wcsftime`, with a locale's names and pictures or the "C" locale's
- `_wremove`, `_wrename`, `_wrmdir`, `_wchdir`, with errno as the UCRT sets it
- `fgetwc` and `fputwc`: two bytes a character in a binary stream, one in a text stream

`fixtures/ucrt` calls each of them; its 183 lines are what it prints under Wine.
