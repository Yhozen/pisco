---
title: "run-chrome takes a free port, and its server ends with it"
---
- `tools/run-chrome.mjs` drew its server's port at random from 8000 to 8999, with Chrome's debugging port 1000 above
  it, without looking whether either was free. A `tools/serve.mjs` left from an earlier run, whose `run-chrome` a
  `timeout` had killed, still held its port. A run that drew that port then got the old server's app:
  `tests/gfx/vulkan.sh` saw vktextures print vkcopy's lines. It now takes the first pair from a random one on where
  both ports are free (`PORT` still chooses its own).
- `tools/serve.mjs --parent <pid>` ends the server once that process is gone; `run-chrome` passes its own pid. Killed
  with `kill -9`, its server was gone 3 s later. With 1,998 of the 2,000 ports held by another process, it found the
  free pair and vkcopy printed its lines.
