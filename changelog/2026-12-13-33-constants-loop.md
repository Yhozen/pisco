---
title: "GPU back end: a root constants record's words copied by a loop"
---
- `web/gpu/backend.js`: a root constants record takes the words it does not set from the block before by a plain loop,
  not `copyWithin` (whose cost to start was 4 % of vkdraws' page for a few words). vkdraws: 448.4-450.9 frames a
  second, was 436.6-448.1.
