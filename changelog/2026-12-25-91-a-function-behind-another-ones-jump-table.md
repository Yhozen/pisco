---
title: "A function right behind another one's jump table is lifted"
---
In a 32-bit program, a function that only a pointer in data names was dropped when it sat right behind a jump table
and the code before the table, also named only by a pointer, ended in a call that does not return. The table was read
as that code's instructions, and the last of them took the function's first bytes. An app stopped when it called the
function. The tables of the functions found are now marked as data first. POSTAL's program has two functions of this
kind. One is still dropped when the code before the table is called directly.
