---
title: A program is told how its processors belong together
---

Windows has two functions that say which processors are cores, which caches they have and which package they are in.
PISCO refused one and did not have the other, so a program that counts its cores this way found none. Both now answer:
as many cores as the recipe says, in one package, with the caches of the processor PISCO describes.
