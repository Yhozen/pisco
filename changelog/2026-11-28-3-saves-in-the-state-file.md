---
title: An app's saves in its state file
---
What a Windows or console app saves (S:\, and a desktop app's own folder) is kept in the same AgentFS file as a
machine's snapshots, under `/saves/<app>/`. It follows the user from Node to the page and back.

- **Node**: `SW_STATE=<file>`. The app's thread waits until each save is written, so what an app saves as it quits
  is kept.
- **The page**: `&state=1` (`pisco-<app>.db` in OPFS). `&pull=1` and `&push=1` exchange the file with the server,
  and the old OPFS folder's files are copied in the first time.
- **Checked** by `tests/run.sh saves`: a small Windows program counts its runs with `SW_SAVES`, with `SW_STATE`, in
  the same file as a machine's snapshot, then in Chrome, then in Node again.
- **Research**: what resuming a running game would take, a snapshot or a replay of its input
  ([docs/research/game-state.md](https://github.com/Yhozen/pisco/blob/main/docs/research/game-state.md)). Doom
  replays 203 s of play in 35 s in Node, and two replays draw the same 7,156 frames.
