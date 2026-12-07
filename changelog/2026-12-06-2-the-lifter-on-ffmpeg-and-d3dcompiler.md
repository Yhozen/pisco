---
title: The lifter on FFmpeg and d3dcompiler_47
---
The lifter no longer stops on OpenMW's FFmpeg DLLs and lifts Microsoft's `d3dcompiler_47.dll` in 13 seconds; before,
it did not finish in 15 minutes. In the 65 modules of ezEngine and OpenMW that lifted before, the AVX instructions
left as traps go from 3,518 to 197, and all not lifted from 4,072 to 580.

- `avcodec-62.dll` and `swresample-6.dll` panicked on FMA4's `vfmaddps` (AMD's, no digits in its name): it is a trap
  now, as XOP is
- `d3dcompiler_47.dll`: a two-level switch's bound came from a compare of another value (up to 0x270f0004), and the
  index table was read one byte at a time; a bound past 64 Ki is dropped
- lifted: AVX2's masked moves (`vpmaskmovd`, `vmaskmovps`), non-temporal moves, gathers, `vfmaddsub` and `vfmsubadd`,
  `vphaddd` and SSSE3's `phaddd`, `pmulhrsw` and `psign`, `vpmuldq`, `vldmxcsr`; `tests/avx.sh` checks 166 results
  and 48 SSE ones against the CPU
- still traps: AVX-512 (EVEX), AES-NI, FMA4 and XOP
