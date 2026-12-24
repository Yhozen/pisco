---
title: Less memory for games with thousands of shaders
---
The page made a WebGPU shader module for each shader and kept them all, and Chrome's GPU process keeps a lot for each.
A pipeline does not need its modules once it is made, so the page now lets them go, but for the 128 used last. On a test
program with 3,000 pipelines the GPU process went from about 675 MB to about 280 MB.
