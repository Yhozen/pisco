# The Atari 800XL platform (`atari-800xl`)

**Experimental. This page may change without a new schema.**

`base/atari-800xl:1` runs an Atari 800XL cartridge: Atari's standard 16 KB one, at 0x8000-0xBFFF. Its 6502 code is
lifted to WebAssembly (`crates/lifter/src/atari2600.rs`, `--platform atari-800xl`) and the machine is imitated by
`rt/atari-800xl/`: ANTIC (the display list, a line at a time; DLIs and the VBI), GTIA (players, missiles, priorities,
collisions, colours), POKEY (four voices, RANDOM) and the PIA (the joysticks). There is no OS ROM: what the OS does for
a cartridge is done by the runtime at the OS's addresses (its reset, the cartridge's init and start, its NMI handler,
SYSVBV's vertical blank with the shadow registers, XITVBV, SETVBV). A cartridge that calls other OS routines stops,
saying where. [Montezuma's Revenge](../../montezumas-revenge.md) is its first app.

A recipe has the cartridge as one `[[input]]` (known by its sha256), an `[[extract]]` of kind `file`, and `[run]`
`exe` alone (no display, no arguments), as on the 2600 (`recipes/montezumas-revenge-800xl/`). The page's keys: the arrows (or W A S D) and Space are joystick 0, F2 START, F3 SELECT, F4 OPTION.
