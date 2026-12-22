---
title: A texture that is cleared and then only read shows the clear, not what it held before
---
A clear of a render target waits for the next draw into it, so that both are one pass. A draw that only sampled that
texture did not count, and read what the texture held before the clear. In Rise of the Tomb Raider's London scene an
empty layer was laid over the picture so, with an older picture in it, again each frame, until all was white. The clear
is now made before the read.
