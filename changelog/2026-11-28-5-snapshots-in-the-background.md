---
title: Snapshots in the background, and going back in a click
---
A running Linux is now snapshotted every few seconds without anyone asking, and the machine waits for it about a
millisecond and a half: the runtime marks the pages it writes, so a snapshot after the first copies only what
changed (158 of 1092 chunks for the demo image, 60 KiB new). Going back to an earlier snapshot in the page takes
an eighth of a second, without a reload.

- **Dirty pages**: a TLB entry lets a page be written only once the runtime has marked it; the host asks which chunks
  to copy (`rt_snapshot_plan`, a SIMD scan). The first snapshot's pause is 17 to 68 ms instead of 0.4 to 1.4 s.
- **Autosaves**: `SW_AUTOSAVE=<seconds>` in Node, `&autosave=` in the page (and when the page is hidden); the newest
  30 stay, older ones and the chunks only they held are deleted.
- **Chunks of 16 KiB**: a second snapshot writes 27 % less than with 64 KiB. S0's files are still read.
- **Going on in the page**: `window.pisco.restoreAt(id)`, the panel or the timeline; recent chunks come from memory.
  A file fetched from the server goes on 4.3 s after the page opened (8.9 s before): the state is read while the
  module compiles, 256 chunks a statement.

Measured and not adopted: `init_on_free=1` and dropping the caches, which leave the snapshot as big (free memory is
zeros already). Still missing: manifests that list only what changed, and leaving out what the image already has.
