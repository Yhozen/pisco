---
title: PISCO on this computer, for a page
---
`pisco` gets what the store's library and build pages will stand on. The pages themselves are not built yet.

- **A build you can follow:** `pisco install --json` prints one event a line for each step, named as a person would
  name it: getting the compiler, downloading (with its bytes), checking, unpacking, reading its code, compiling piece
  n of m, adding the system it expects, putting it together. Each step says how long it took. The 408 s of compiling
  that printed nothing now have a count.
- **`pisco serve`:** `http://127.0.0.1:7472/` with an API under `/v1/`: the installed apps and the space they take,
  the catalogue, installs by name or by a dropped file with their events as a stream, cancel, remove. A token guards
  what changes something. Only the store's web page may ask it one thing: is PISCO here, and which version.
  docs/spec/local.md is the contract.
- **Stopping is safe:** a cancelled install, or a Ctrl-C, leaves the app as it was. What was finished (a download,
  the compiler, compiled pieces) is kept, and what was half made is removed.
- **Saves survive:** `pisco open` always uses port 7472. The page keeps an app's saves by its address, so a second
  run finds what the first one saved. Before, each run took a new port and lost them.
- **No Node to see and play an app:** `pisco open` now serves the player and the app itself, as the same files a web
  server would serve. Node is needed only by `pisco run`.
- **No extractor to install:** Inno Setup installers and cabinets are read inside `pisco`, on Linux and macOS,
  x86-64 and arm64. Tag's first build on a clean machine used to stop for cabextract. Tag's and Narbacular Drop's
  files come out byte for byte as innoextract and cabextract gave them, and their locks still match.
