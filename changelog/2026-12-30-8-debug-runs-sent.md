---
title: a debug run is started, kept and sent by one launcher
---
For development: `node tools/debug.mjs run <image>` starts an app on the native host as a debug run and sends its files as they
come. PISCO Play and `pisco` never start it, and send nothing.

- **It is still there when the app is not.** It keeps what the app printed, each line with its time, and how the app ended: a
  driver's crash no longer loses the end of a run.
- **Marks** name moments by a line the app prints, so that a benchmark's frames are read without the loading before them:
  `--mark begin='flight begins'`, then `tools/debug-run.mjs --from-mark begin`.
- **The computer's power** is in the run: on its charger or on its battery.
- **A developer's own computer takes runs**: `node tools/debug.mjs collect`, with the addresses and the answers of the debug Worker.
  One table of requests is sent to both in the tests. Behind `tailscale serve` the other computers of a tailnet send to it without a
  key, and it passes their runs on to the Worker.
- **The real game** is a run too (`--outside`): its log, its end and its own report, to compare with.
- **A run goes to the places it was started for**, and to no other: one sent to a developer's computer is not sent to the Worker
  because a later run is.
- **This computer's own names** (its user, the user's folder, the computer) are written as `~` in a run, wherever they stand as a
  word; before, only the folder below `Users` or `home` was. Only what a computer or an app wrote is masked: a run's own words
  (its format, its tags, a mark's name) stay, whoever the person is.
- **A Ctrl-C is the app's alone.** At a terminal the launcher gives the app no second one. A program the app left behind is not
  ended for printing to nobody: the run is written at the app's end, and the launcher stays while that program has the output.
- **A place that gives no answer** has ten seconds, also when it takes the request and says nothing.
- The debug Worker answers an address of two slashes (`PUT //`) with 404, as any address that is none. It answered 500.
