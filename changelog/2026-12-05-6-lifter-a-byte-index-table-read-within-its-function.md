---
title: The lifter, a byte-indexed jump table read within its function
---
AR2 let a jump table indexed by a byte have up to 256 entries, read while they are code (ART's verifier). busybox's
`cmdtxt` indexes its table by a byte too, and its read went past the table's end into the next tables: 81 entries for
about 25, one of them inside a `cmp` of `expand_one_var`, decoded as a far jump through a 6-byte operand (`M48`,
which no runtime defines). cowsay's and neofetch's images, which carry that busybox, no longer linked.

- Such a read now stops at the first entry outside the function, or not where an instruction starts in a sweep of
  it. `cmdtxt`'s table is 23 entries; the lifted busybox has no `M48`.
- A table's case in another part of the function (GCC's `.cold`) is cut from such a read, and found as a miss.
