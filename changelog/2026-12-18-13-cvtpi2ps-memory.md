---
title: cvtpi2ps from memory
---
The lifter turned `cvtpi2ps xmm, mm` into C but stopped on `cvtpi2ps xmm, m64`, the same conversion with its two
integers read from memory. FMOD Ex 4.44's resamplers use the memory form (15 places in BioShock Remastered's
`fmodex.dll`), so a sound at another rate than the output's stopped the app. Both forms are now lifted;
`fixtures/mmx` prints each (`tests/run.sh win32`).
