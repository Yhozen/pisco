---
title: "GPU back end: draws whose root constants change"
---
- `web/gpu/backend.js`: a root constants binding is its values' slot, without the rest of a binding's work, and the slot's
  binding object is made once. A group that differs from the last draw's only in that slot is found by the slot,
  without a key. The values are written from one array kept across segments. A program of 4,000 draws a frame, each
  with its own push constants: 147-151 frames a second, was 125-127.
