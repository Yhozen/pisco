---
title: The mask of what is above zero is right in every build
---

Programs often ask which of 16 bytes are above zero, and get the answer as a mask of bits: compressors, searches in text,
video decoders. In a build with the compiler flag that our recipes for large programs name
(`-enable-gvn-memdep=false`), some of these masks said which bytes are below zero instead. The lifted code was right;
the compiler (LLVM 23.1, in wasi-sdk 34) has a rule that turns the mask of `x < 0` into the sign bits of `x`, and it
took `0 < x` for the same thing. PISCO now hands it the mask in a way the rule does not apply to.

Found in Gothic 1 Remake: Nyras Prologue: it packs the map its people walk by while you play and unpacks it again, and
every larger piece came out broken. A new line in the `loops` test asks for the first byte, 32-bit and 64-bit number
above and below zero in 4,000 lists. With the flag and without this change, 3,189 of its checks failed.
