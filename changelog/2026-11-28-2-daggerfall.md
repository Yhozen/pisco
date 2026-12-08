---
title: Daggerfall, a DOS game, into its first dungeon, with sound and music
---
The Elder Scrolls II: Daggerfall (1996, free on Steam) runs lifted: `FALL.EXE` is a 32-bit DOS program under the
CauseWay extender, and pisco lifts it to WebAssembly and runs it on a new DOS runtime, with no emulator. In Node and
in the page (headless Chrome) it goes through character creation into Privateer's Hold, where the player walks
and turns in the textured, lit dungeon, as on DOSBox. The game's files stay outside the repository
(`tools/daggerfall-dir.sh`). [docs/daggerfall.md](docs/daggerfall.md) has the details.

- **LE programs and a DOS runtime** (`base/dos`): DPMI, the BIOS, int 21h, int 33h, the timer and keyboard
  interrupts, VGA mode 13h.
- **Self-modifying code lifted**:
  - fields a program writes into its own instructions are read where they run;
  - routines cut short by a written `ret` are checked;
  - code copied to the heap and run there uses the copy's fields.
  - placeholders many instructions share (100000) are fields too: the texture-mapping spans.
- **Odd control flow**: overlapping instructions, and "calls" that discard their own return address.
- **Sound**: HMI's drivers, code the game loads at run time, are lifted with it and found by their bytes. A Sound
  Blaster plays what they send, and an OPL3 (Nuked OPL3, LGPL-2.1-or-later) plays the dungeon's FM music.

Still missing: saving and loading a game in the page.
