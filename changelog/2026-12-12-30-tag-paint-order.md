---
title: Why Tag's work depends on its heap's addresses
---
#294 made Tag's trace hold by starting a 32-bit app's heap at a fixed boundary. This entry says why Tag needed it.
Tag draws its paint each frame in the order of a `std::map` keyed by object address. When two painted objects swap
places, D3DX's effect cache keeps another texture in the sampler at the end of the frame, and the next frame makes
one texture `AddRef` and `Release` more or fewer. Draws, `SetTexture` calls and frames stay the same. So the trace
moved with anything that moved the heap: the session's path given whole, one more variable, or 16 bytes more runtime
data. It is not a value read before it was written, since filling the heap with 0xCD did not stop it.

- **Checked with #294**: Tag gives the recorded lines with the session's path given whole, with an extra 64-byte
  variable, and with 4,000 bytes more runtime data.
- **The held fixes**: with a fixed heap start, the `fscale` fix and the atomics fix gave the lines of the build
  without them. They change the length of the runtime's data, not what Tag does.
- **The runtime's part**: a shift of the heap by 64 KiB or 1 MiB also moved the trace, which Tag's map cannot
  explain. `rt/kernel32.c`'s `HeapSize` table is hashed on absolute addresses and grows on the guest's heap, so where
  the heap starts changes the guest's layout. So #294 holds only while the data and environment stay below the next
  1 MiB boundary (767,216 bytes of room for Tag); past it, the trace moves.
