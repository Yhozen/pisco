---
title: "GPU back end: a command list read through a view of the ring"
---
- `web/gpu/backend.js`: `execute` reads a list's words through a view of the ring, not a copy. The ring's room is
  reused only once the record is handled, after `execute`, and no record keeps a view of its words past itself. The
  copy was 4.6 % of vkdraws' page; vkdraws: 373.0-376.4 frames a second against 355.4-365.8 in interleaved runs.
