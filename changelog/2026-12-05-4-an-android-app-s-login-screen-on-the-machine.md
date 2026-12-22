---
title: an Android app's login screen on the lifted machine
---
A third-party Android app (the owner's; not named here) reaches its login screen on the lifted machine, in Node,
with Android's own ART and framework in one process. Its frame is the native oracle's but for the text cursor's 20
pixels, which blink ([docs/android.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/android.md)).

- **The Node host past 2 GiB**: its WASI calls take their addresses as unsigned.
- **clang 23 and `cvtdq2ps`**: an empty `asm` keeps clang from fusing an i16 interleave with the conversion it
  cannot select.
- **`phminposuw`** in the lifter (FreeType).
- **The first run lifts the 321 libraries the process meets**, about two hours on 8 cores; they are kept for the next.
