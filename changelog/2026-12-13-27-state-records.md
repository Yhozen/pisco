---
title: "GPU back end: tables, blend factors and stencil references read without a view"
---
- `web/gpu/backend.js` reads `L_TABLE`, `L_BLEND_FACTOR` and `L_STENCIL_REF` from the list's words, before the view
  other records get. A table that names the handle it had keeps its object; a blend factor or stencil reference equal
  to the one set is not set on the pass again. vkQuake sends 367 tables and 58 of each of the others a frame, the
  blend factor changed once: 884.8-901.2 frames a second, was 855.1-867.6.
