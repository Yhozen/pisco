---
title: a machine's state in the page
---
With `&state=<name>` the player keeps a lifted Linux in one AgentFS file in the browser's OPFS, and goes on from the
last snapshot when the page loads again
([docs/player.md](https://github.com/Yhozen/pisco/blob/main/docs/player.md#the-apps-state-version-2)).

- **A shell came back with its files and variables**: in a second page, `got 42 kept`.
- **The page around can ask** for a snapshot, the list of snapshots, or a restore: version 2 of the player's
  messages.
- **Off means off**: without `&state=` the page fetches nothing of it. Where the 16 MB bundle is not served, the
  player says `no-state` and runs the app without it.
