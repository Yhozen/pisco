---
title: ART on the lifted machine
---
Android's own ART runs on Linux 6.18 lifted, in Node: `dalvikvm` prints a hello program, its second thread's line
too, and exits 0. The machine is a new base, `base/android-x64`, and `recipes/android` is its kernel, initramfs and
disk ([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)).

- **The lifter, for bionic and ART**: SSE4.1, SSE3, `crc32`, `pclmulqdq`, `movbe`; `cmpxchg16b` in a machine's
  image; jump tables added by `lea` and tables shared by several jumps; ART's long jumps through a `ret`.
- **Libraries lifted when first met**, a small one first from where the machine met it, then whole; a miss lifts it
  again with that address a function's start, and a relift compiles only the pieces that changed (linker64: 68 s
  against 189 s).
- **ART interprets everything, from no boot image**: its assembly interpreter's computed jumps are not followed.
