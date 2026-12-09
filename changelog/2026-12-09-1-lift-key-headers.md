---
title: A change to rt/avx.h now lifts and compiles again
---
`pisco build` keeps each lift's C and objects under a lift key. The key hashed `rt/cpu.h` and `rt/modules.h` only,
but lifted x86 C also reads `rt/avx.h` (`rt/cpu.h` includes it), and a cartridge's lifted C reads
`rt/atari-2600/atari.h` or `rt/atari-800xl/a8.h`. A change to one of those kept the old objects
([docs/images.md](https://github.com/Yhozen/pisco/blob/main/docs/images.md)).

- **Now**: the key holds every runtime header the platform's lifted C reads, following its `#include`s. Checked with
  hello32: a comment added to `rt/avx.h` gives a new lift key, and the build lifts and compiles again.
- **`tools/build-app.sh`** compiles lifted C again when `rt/avx.h` or `rt/modules.h` is newer than its object, as it
  did for `rt/cpu.h`.
- **Once**: every cached lift is made again on the first build with this `pisco`.
