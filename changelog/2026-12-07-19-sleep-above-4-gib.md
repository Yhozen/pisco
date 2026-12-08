---
title: A sleep from a thread above 4 GiB
video: ez-testing-chambers-walked-2026-12-08
---
In a wasm64 build with the high heap, every thread but the first has its stack above 4 GiB. Our port of the C library
had left `poll_oneoff`'s pointers cut to 32 bits (its declaration is on two lines, and the port read one), so a
sleep from such a thread read a time of 0 from below 4 GiB and did not wait: the mixer's thread and any thread of the
app in `Sleep` span, and the host wrote a word of zeros at the wrong address each time. Found in a Chrome trace of
ezEngine's Testing Chambers, which now draws 36 frames a second on an M1 up to its first checkpoint (34 before)
with three cores less busy. The port is fixed and checks itself; the library's folder is now
`~/tools/wasm64-sysroot-34.1` (`tools/setup-toolchain.sh wasm64` builds it, about a minute), and
`tests/run.sh memory64` has a thread that sleeps and looks at the time. That step's first check also links again
(`rt_again`, which the lifter calls since the loops' change).

The picture: the session's `walked` checkpoint on the M1, with the fixed library.
