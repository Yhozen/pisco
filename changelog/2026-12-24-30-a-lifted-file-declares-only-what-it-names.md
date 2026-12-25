---
title: A lifted file declares only the functions it names
---
With `--split` every C file declared every lifted function. For a program of 377,432 functions that is 9 MB in each file,
a third of the C at 64 files and more than half at 160. Each file but the first now declares the functions its code names. The first
has the table of them all.
