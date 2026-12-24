---
title: "Shadow of the Tomb Raider: the speech that was missing"
---
Music and effects played in Shadow of the Tomb Raider, mouths moved, and nobody was heard. At its start the game has the
thread pool make its list of installed languages and mounts its archives without waiting for it. In the page a thread
takes about 6 ms to start, so the list was always late and the archives with the speech were left out.

- **`[quirks] pool_work_first = <ms>`** in a recipe, 1 to 1000, for the two Windows bases: `SubmitThreadpoolWork`,
  `TrySubmitThreadpoolCallback` and `QueueUserWorkItem` return when the callback has returned, or after that much time.
  Without the quirk nothing changes (`docs/spec/platforms/windows.md`).
- **Shadow of the Tomb Raider's recipe says 100.** In headless Chrome none of three starts without it mounted the English
  speech, and all ten with it did. The first film's sound was recorded: its spectrograms show
  the voices. Nobody has listened to it yet.
- `fixtures/pool-first` looks right after each of the three calls, with the quirk and without, at 32 and 64 bits
  (`tests/run.sh poolfirst`).
- In a build without the quirk this brings the speech back, probably until the game is closed (a second start was not
  tried): main menu, Options, Audio and Languages, Text Language to another language, confirm, and back to English the
  same way; then a new game.
