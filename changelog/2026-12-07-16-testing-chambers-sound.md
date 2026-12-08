---
title: Testing Chambers' sound, against Wine's
video: ez-testing-chambers-video-2026-12-08
---
ezEngine's Testing Chambers plays its sound through FMOD, on our WASAPI and mixer. Recorded from a run of its
session on the virtual clock and measured second by second beside Wine's recordings: the room's ambience at -24.3 dB
for Wine's -25.9 and -25.0, the same peak (-10.9 dB), the same on both channels. The shot at the end of the session
is in ours (left -17.7 dB, right -22.4 dB); Wine on a software renderer was drawing one frame in minutes when the
click came. The first recording was silence: in Node each thread kept its own place in the file, and ezEngine's
threads wrote over each other. `tools/wav-levels.mjs` is the meter. On 64-bit Windows `PropVariantClear` now frees a
string or a blob: the one that was linked only cleared the struct, so a device's name stayed allocated.

The video: the session's first 65 seconds with their sound, in Chrome on an M1's GPU (the build of 2026-12-08).
