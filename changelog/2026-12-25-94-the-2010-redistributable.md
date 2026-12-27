---
title: A recipe can take the C++ runtime of 2010 from Microsoft's own setup program
---

A game built with Visual C++ 2010 needs `msvcr100.dll` and `msvcp100.dll`, which Steam installs apart from the game. A
recipe's `cab` step now reads them from Microsoft's `vcredist_x86.exe` of 2010, fetched from Microsoft, as it reads those
of 2012 and later. A person no longer has to look for the two files.
