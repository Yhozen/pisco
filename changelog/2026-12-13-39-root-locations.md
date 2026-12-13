---
title: "GPU back end: a pipeline's binding locations kept for the root signature its last draw had"
---
- `web/gpu/backend.js`: `bindGroups` keeps, on the pipeline's plan, the root signature its last draw had and where
  each binding is in it, so a draw with the same root signature makes no lookup by it. vkdraws: 450.0-461.7 frames a
  second, was 445.7-449.6; vksets 276.0-277.7, was 262.1-278.6.
