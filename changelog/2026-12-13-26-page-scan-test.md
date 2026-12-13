---
title: "tests/shadow.mjs: scan"
---
- `tests/shadow.mjs` checks `scan` (web/gpu/shadow.js) against a loop of `same` over each page: 600 ranges for each
  of the module and the JS loop, 32-bit and 64-bit guest memory, starting and ending inside pages, with changes at
  pages' edges among them; and an empty range.
