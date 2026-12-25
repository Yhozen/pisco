---
title: "In Node, a large 32-bit program can list a folder"
---

A 32-bit Windows program that uses more than 2 GiB of memory could end in Node with `RangeError: offset is out of
bounds`: when it listed a folder or read a saved file, the host took the address of the program's memory for a negative
number. The browser did not have this fault.
