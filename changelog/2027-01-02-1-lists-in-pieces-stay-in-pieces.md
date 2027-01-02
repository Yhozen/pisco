---
title: Lists sent in pieces on a Mac stay in pieces
---
On Apple's GPUs the page sends a long list in pieces, which made Gothic 1 Remake 4 to 15 % faster there. Since 2027-01-01 the page also joined lists that follow each other in one
submit, for games with 70 lists a frame, and it joined those pieces again. Now it joins lists only after a frame of more than 16 of them, and never pieces. An app
with a few lists a frame no longer waits up to 2 ms for a fence. A performance audit found it. What it gains on a Mac is not measured yet.
