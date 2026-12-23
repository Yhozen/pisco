---
title: A debug aid that names the draw that first writes a NaN, an infinity or a value over a limit
---
`&floatscan=<seconds>` in the page's address counts such values in every float texture after each draw of two frames, and
logs the draw's shaders, the texture, the first texel and what the draw read. With one more value it logs every draw,
clear and copy in order. It found why Rise of the Tomb Raider's London scene turned white. Off, a draw pays one comparison.
