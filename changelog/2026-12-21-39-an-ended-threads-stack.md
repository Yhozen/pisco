---
title: "A thread that has ended gives its stack back"
---
A 64-bit Windows app kept at least 1 MiB for every thread it had ever started. Rise of the Tomb Raider starts one every
five seconds. The stack is now used again by the next thread. 32-bit apps keep theirs, so that their addresses stay the same.
