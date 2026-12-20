---
title: Kept files are read from the host, not held in memory
---
Every file the host kept for an app was copied into the app's memory when it started, opened or not. A 32-bit game
has 4 GiB for everything, and BioShock Remastered's saves grow with the levels visited: twenty late ones would be
80 MiB or more, taken before the menu.

- **Now** the host names the kept files and their sizes, and the app's reads are answered from the host part by part
  (a new host function, `store_read_at`; 64 KiB at a time when the app reads in small pieces). A file is copied into the app's memory only when the app opens it for
  writing without emptying it, or renames it.
- **Measured** with the game in Node and 200 MiB of kept files it never opens: 1,249 MiB of the module's memory at
  the start before, 1,048 MiB now.
- Node reads from the `SW_SAVES` folder. The page still holds the bytes itself, outside the app's memory, and now
  once: they were copied to each of the app's threads.
- `tests/run.sh userfolders`: a fourth, traced run copies only the one file it opens for writing.
