---
title: "GPU back end: a group found by its root constants' slot written into the last draw's memo"
---
- `web/gpu/backend.js`: when a draw's bind group differs from the last draw's only in its root constants' slot and is
  found by that slot, the memo of the last draw's group gets the new slot and group written in, not a new object and
  array. vkdraws: 447.1-453.6 frames a second, was 436.1-443.4.
