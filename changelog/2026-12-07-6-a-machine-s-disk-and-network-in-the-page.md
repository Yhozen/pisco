---
title: A machine's disk by ranges and its network in the page
---
A machine's app in the page reads a large disk as the guest uses it and, when asked for (`&SW_NET=1`), has a
network through the computer that serves the page ([docs/player.md](https://github.com/Yhozen/pisco/blob/main/docs/player.md#the-network)).

- **The disk by ranges**: `tools/serve.mjs` answers a Range on a file of an image's drive; it sent the whole file for
  each 64 KB read of a 1.18 GB disk, about 3 s a read. drive.json gives a file over 64 MiB its `pieces` (each MiB's
  sha256), and the page reads such a file a piece at a time and checks each piece.
- **The network**: the guest's frames go into the same user-mode stack as in Node, on the page's thread, and its TCP
  connections and lookups go to the server the page came from as WebSockets. `tools/serve.mjs` and `pisco serve`
  relay them, on 127.0.0.1 only and only for a page of their own origin; nothing on the web relays.
  `tests/run.sh relay` checks both servers.
- A machine with a network starts its clock today (`SW_DATE`): at 2005, certificates were not yet valid.
- An Android app's image draws in the page (it was taken for one that prints, and its canvas hidden).
- `tools/run-chrome.mjs` `TAPS=<s>:<x>,<y>;...`: clicks at those times at those points of the app's screen.
