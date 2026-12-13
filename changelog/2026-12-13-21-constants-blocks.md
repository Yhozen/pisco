---
title: "GPU back end: root constants without a typed array each"
---
- `web/gpu/backend.js`: the root constants' values a list sets are blocks of 64 words in one array kept for the run;
  each `L_CONSTANTS` record made a typed array of 256 bytes, a quarter of the page's time at 4,000 draws a frame. That
  program: 187-189 frames a second, was 150-152.
