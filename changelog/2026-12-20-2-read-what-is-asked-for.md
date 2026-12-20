---
title: BioShock Remastered's sharp textures arrive in half a minute, not minutes
---
The game's large textures are 700 KB pieces of files of 50 MB. For each one the page fetched the whole file, and the
server compressed it first: a second a texture, with hundreds in the queue when a level starts.

- **The page reads what an app asks for.** A file of more than 1 MiB, of an app run from a folder, is fetched a MiB at
  a time as the app reads it; one read of many MB is one request for each 16 MiB. It was so above 64 MiB only.
- **The local server sends such a folder's files as they are**, not compressed: they go no further than the machine.
- Standing at Welcome to Rapture's start, a texture waits 8 ms for its file instead of 1 second, and a save by hand is
  stored in 1.6 s instead of 4.

`tests/run.sh pagereads` checks it with a program of our own, also against a server that does not answer ranges and
with files cut short or removed while the app runs.
