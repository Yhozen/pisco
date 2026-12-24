---
title: "Files read ahead in the page"
---
The page reads a large file by pieces of 1 MiB as the app gets to them, and the app's thread stands still for each: a
round trip in the middle of a frame. Prey's television, a film inside a pack, stopped the game that way.

- **A file read a little at a time, with pauses, has its next pieces fetched before the app gets to them**
  (`web/browser/ahead.js`): one to four, by the page, which also checks their hashes. A film of 6 MiB from a server
  250 ms away: seven waits before, two after, where it starts. By the reads that Prey made in Node, its film's 11 waits
  are 3, for the same 11 MiB. A file being loaded is read without pauses, and has nothing fetched ahead: up to Prey's
  first level, 1 MiB more than before.
- **A piece the browser has had is not downloaded again.** Our servers sent no `ETag`, and Chrome keeps no part of a
  file without one. Prey's first half minute asked the server for 98 MiB in a first session and 58 MiB in each one
  after it; now for 101 MiB, then for nothing.
- `tools/serve.mjs` and `pisco open` answer a `Range` whose `If-Range` names another body with the whole file.
