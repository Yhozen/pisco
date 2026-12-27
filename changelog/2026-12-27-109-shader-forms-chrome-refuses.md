---
title: .NET games: three shader forms that Chrome refused
---

The shader translator of .NET Framework games wrote three rare forms of GLSL in a way Chrome does not take. `a ^^ b` and a
call with two comparisons, `g(a < b, c > d)`, are written correctly now. The comma operator, `(a, b)`, is refused with a
message. Hammerwatch's shaders use none of them.

When there is no Chrome, `tools/run-chrome.mjs` says so in one line and removes the profile it had made.
