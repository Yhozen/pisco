---
title: The browser keeps no copy of an app served from a folder
---
`tools/serve.mjs` serves the page and an app's folders from this machine, for development and for playing a game
that has no image yet. It told the browser to check each file again (`no-cache`) but sent nothing to check it by, so
the browser asked for every file again and kept a copy all the same.

- **Measured** with BioShock Remastered in Chrome, a new profile: 987 MiB of browser cache after 19 minutes of play,
  726 MiB after 6.5 minutes: a second copy of what the game had read, on the same disk, never used.
- **Now** a file of a folder given on the command line (`/files/<n>/`) is sent with `no-store`, whole or as a
  `Range`. Files named by their hash are still kept for good, and the page's own files are still checked each time.
- `tests/run.sh servecache` checks the three kinds.
