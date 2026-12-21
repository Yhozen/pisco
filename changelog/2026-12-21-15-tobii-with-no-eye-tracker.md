---
title: "Tobii's Stream Engine, with no eye tracker"
---
`base/windows-x64` has a library `tobii`. It answers for `stream_engine.dll`, the client library of Tobii's eye
trackers, as it answers on a PC with no tracker. Rise of the Tomb Raider's exe imports nine of its functions. At
its start it calls three: `tobii_initialize` with no allocator and no log of its own, then
`tobii_enumerate_local_device_urls`, which finds no tracker, and `tobii_terminate`. Each gives
`TOBII_ERROR_NO_ERROR`. The game makes a device's context only when a tracker was found. `tobii_context_create`
and the five functions that take a context are not answered, so they stop the run.

`tests/run.sh win64libs` runs a second program, `fixtures/win64libs/tobii.c`, which calls the library as the game
does: 3 lines. With the argument `unanswered` it calls `tobii_context_create`, and the run must stop with that name.
