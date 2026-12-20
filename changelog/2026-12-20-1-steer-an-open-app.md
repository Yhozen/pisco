---
title: An app that is open in Chrome can be steered step by step
---
A scripted session plays its keys and mouse by the clock from the start. Where an app's own timing differs from run
to run it drifts, and finding the way through a game took a session edited and played again for each step.

- `STEER=1 node tools/run-chrome.mjs ...` prints Chrome's DevTools port.
- `node tools/steer.mjs <port> 'tap Enter ; wait 500 ; snap out/page'` sends the open app keys, relative mouse motion
  and buttons, and takes pictures: one step, a look, the next step.
- `node tools/where.mjs <port>` samples the app's threads for two seconds and prints where each is: for an app that
  has stopped answering.

Both work for any app the page runs. `tests/run.sh steer` checks them on a program of our own that prints every
input message it gets.
