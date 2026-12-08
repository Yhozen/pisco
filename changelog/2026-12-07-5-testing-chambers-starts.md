---
title: Testing Chambers starts
---
ezEngine's Testing Chambers (`ezPlayer.exe` with twelve plugins) now starts in Node and reads its FMOD configuration.

- The runtime had room for 8,192 imports. Testing Chambers has 12,923, and the ones past the end were written over
  the runtime's locks, so its first thread waited for ever. There is room for 32,768 now, and an image with more
  stops with a message.
- `fxsave` and `fxrstor` are lifted in programs too, not only in machines' images: FMOD reads the SSE state's
  mask with `fxsave`.
