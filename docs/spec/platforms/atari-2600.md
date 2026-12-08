# The Atari 2600 platform (`atari-2600`)

**Experimental. This page may change without a new schema.**

`base/atari-2600:1` runs an Atari 2600 cartridge: the 6507's code lifted to WebAssembly (`crates/lifter/src/atari2600.rs`)
and the machine imitated by `rt/atari-2600/`: the cartridge and its bank switching, the RIOT (128 bytes of RAM, the
interval timer, the joystick and the console's switches) and the TIA (the picture, drawn as the beam goes, and two
sound voices). [Montezuma's Revenge](../../montezumas-revenge.md) is its first app.

## The recipe

A cartridge is one file, the user's ROM, known by its sha256: an `[[input]]` and an `[[extract]]` of kind `file`. It has
no header to know it by: the platform says what it is, and a builder must lift it as a cartridge. The cartridges read
are of 2 KB, 4 KB and 8 KB; an 8 KB one is Parker Brothers' E0 when its code uses E0's switches, else Atari's F8.

`[run]` has `exe` (where the ROM is on the drive) and nothing else of its own: no display (the picture is the TIA's,
160 pixels by 210 lines from the 36th after VSYNC ends, as ALE crops Stella's; shown 4 by 2), no arguments.

```toml
[[input]]
id = "rom"
file = "montezuma_revenge.bin"
sha256 = "69d363a747549817599cace65572700dab9ea33f3a5f91979454fdfbeaa837c0"

[[extract]]
kind = "file"
input = "rom"

[run]
exe = 'C:\Atari\montezuma_revenge.bin'
```

## Running

The page's keys are the joystick and the console: the arrows (or W A S D), Space for the button, F1 select, F2 reset. A session or
`SW_KEYS` gives the same keys. `SW_TRACE=3` logs the RAM at the end of each VSYNC, where Stella's (ALE's) is read:
`tools/oracle-stella/oracle.py` compares the two, and the pictures (`SW_DUMP_RAW` against ALE's `getScreenRGB`);
`tests/run.sh montezuma2600` does both for Montezuma, and plays its session through `pisco run`.
