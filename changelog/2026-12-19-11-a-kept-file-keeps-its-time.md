---
title: A kept file keeps its time
---
A file a Windows program wrote and the host kept came back in the next run with a fixed time in 2019. BioShock
Remastered compares the time of its settings files with the time of the defaults they were made from: at every start
but the first it found its own settings older than the defaults and asked, twice, whether to put the options back.

- **Now** a kept file has the time the host stored it, which is when the program closed or renamed it: the time of
  its file in the browser's storage (OPFS), or in Node's `SW_SAVES` folder. A new host function, `store_time`, says
  it.
- The game's two questions are gone.
- `tests/run.sh userfolders userfoldersgfx`: a file's time is the one it had when the run before closed it, and
  later than the program's own file, for 32 and 64 bits, in Node and in Chrome. It failed on all four before.
