---
title: the native host can record how a run went
---
For development: with `SW_DEBUG_RUN=<folder>` the native host writes down each frame's time and its own counters, a file every ten
seconds. It opens no connection, and PISCO Play and `pisco run` never ask for it.

- **Tags** tell a run from another: `SW_DEBUG_TAGS=benchmark=forest,rays=0`.
- `tools/debug-run.mjs` prints runs beside each other.
- **An app that ends by itself in a window** now ends its process too. On a Mac it stayed after the last frame.
- **Horizon runs on the native host**, on an M1 over Metal, without a change. Its own benchmark and the recording say the same of the
  same frames.
