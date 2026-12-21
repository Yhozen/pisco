---
title: "A loop that waits by reading memory reads it each round"
---
A thread of Rise of the Tomb Raider stood in a loop of three instructions, `L: mov rax,[rcx]; cmp rax,rsi; je L`, until
another thread wrote the value. The lifted C read plain memory that nothing in the loop writes, so clang read it once,
before the loop, and the loop never ended. V8's tick profile named the function: 29,959 of the thread's 37,339 ticks.

- **`REREAD()`**: the lifter finds the loops that only read memory, at the same addresses each round, and puts a
  compiler barrier at their start. A loop whose rounds are all the same takes it at any length, another one up to 16
  instructions.
- **How many**: 17 loops in Rise of the Tomb Raider, 9 in BioShock Remastered, none in Tag, 3 in Narbacular Drop. No
  loop that walks memory (a string's end, a checksum) takes it: 8,784 of those in Rise of the Tomb Raider.
- **`tests/run.sh polls`**: two threads hand a number back and forth through three such loops, at 32 and 64 bits.
- What the lifted C tells the compiler about guest memory, and what is not covered, is in
  [how-it-works.md](https://github.com/Yhozen/pisco/blob/main/docs/how-it-works.md).
