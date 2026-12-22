---
title: "New memory is known to a thread before it fills it"
---
An app with many threads could end with "memory access out of bounds" in `calloc` in Node: a thread that the system had stopped
for a moment did not know yet of the memory the others had added. Seen once in CI; the runtime looks now before it fills a block.
