---
title: The page makes a quarter of the garbage
---
The page's side of the GPU made an object for nearly everything it handled: each range a draw reads of a buffer, each
write, each list of bindings. In Rise of the Tomb Raider's first level that was 175 MB a second. Now it is 42 to 44.

- **The tab's memory stayed at 3.6 to 3.9 GB** in that scene, in four runs. Before, it rose to between 4.4 and 4.9 GB in 6 of
  12 runs; in the others it was 3.6 to 4.0. Four runs are too few to say that the rise is gone.
- **Collecting short-lived garbage takes 4 to 5 ms of a second**, where it took 12 to 13. The game gains less than one
  frame a second by it: the GPU is the limit there.
