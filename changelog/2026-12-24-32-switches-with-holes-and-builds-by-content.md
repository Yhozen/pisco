---
title: Switches with holes in their tables, and builds that compile only what changed
---
Two shapes of MSVC's jump tables were left unresolved, and a program that took such a switch stopped at "no lifted
function". One has an entry of 0 for a case the source says never comes. The other keeps its case on the stack, so the
lifter took its bound from an older compare and read into the padding after the table. Both are read now. In a program of
377,432 functions that is 7 more tables, of 2,581.

With `--split` of 32 and up a function's file follows from its address, so a change of the lifter that touches a few
functions changes a few files. Each went to the smallest file so far, and one longer function moved most of those after
it: all 160 files were compiled again, 21 minutes. `tools/build-app.sh` keeps an object when the C, the headers, the
compiler and its flags are the same as when it was made. It went by dates, so other flags made nothing anew.
