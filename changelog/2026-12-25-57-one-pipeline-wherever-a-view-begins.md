---
title: Gothic stands still a third as long for its shaders
---

A game compiles its shaders the first time it draws with them, and the picture waits. PISCO did more of that than it had
to, in games that keep many small arrays in one buffer, as Unreal Engine does. The place where an array begins was a part
of the compiled program, so each new place was compiled again. And when it looked ahead in the frame, it prepared programs
for the wrong kind of numbers, which nothing then used.

Both are gone. The first walk through the camp of Gothic 1 Remake: Nyras Prologue compiles 838 programs instead of 1,522,
and waits 9.5 s for them in all instead of 29.8 s, on an M1. The nine seconds without a new picture in the middle of it are gone.
