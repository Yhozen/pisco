---
title: Montezuma's Revenge, the review's fixes, and the 800XL's oracle and recipe
---
What the review of the Atari 2600 and 800XL runtimes left open, and what the 800XL was missing to be built and
checked like the 2600.

- **The 2600's sound**: AUDC 2's noise steps twice every 31 ticks, 13 and 18 apart, so its waveform is Stella's.
- **The 800XL's vertical blank**: skips its second stage when `CRITIC` is set or the interrupted code had I set, as
  the OS does; the cartridge starts with interrupts on, as the OS leaves them.
- **The 800XL as an image**: a recipe (`recipes/montezumas-revenge-800xl`, locked) built by `pisco build`, and a session
  played to its end by `pisco run`.
- **The 800XL's oracle**: atari800 5.2.0 built from source, with its built-in AltirraOS (no Atari ROM). The session's
  pictures, measured against it: 19 of 595 the same so far.
- **Tests with no game files**: a 2600 cartridge and an 800XL cartridge of our own, made by the tests, lifted, and their
  RAM checked against values worked out by hand (`tests/run.sh atari2600 atari800xl`, by default).
