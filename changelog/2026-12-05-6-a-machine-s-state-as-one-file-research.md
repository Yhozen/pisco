---
title: a machine's state as one file (research)
---
Can a running app be one file that goes on wherever it is opened? A stack of pull requests (#85 to #90) tried it on
the lifted Linux and measured it ([docs/research/state-as-a-file.md](https://github.com/Yhozen/pisco/blob/f97c12f24e3d/docs/research/state-as-a-file.md)).

- **A running Linux in one AgentFS file** (SQLite): snapshotted, then gone on from in another process, Chrome to
  Node and back.
- **After the first snapshot, only what changed**: the demo image's autosave copied 158 of 1,092 chunks, and the
  machine waited 1.3 to 1.8 ms.
- **Synced through a Turso sync server on this machine**: a second snapshot with 3 of 64 chunks changed pushed
  59 KiB. Turso's cloud was not checked.
- **Not on `main`**: the code is kept at the tag `research/state-stack`. It comes back in pieces, state off unless
  asked for.
