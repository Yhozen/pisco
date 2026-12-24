---
title: "In a browser, a game held to the display follows the display itself"
---
A game that waits for the display (Direct3D 9's and DXGI's vertical sync) waited by the clock: 60 frames a second,
but not the display's 60. Two frames came between the same two refreshes now and then, and the first was never
seen.

- **The page now gives each frame a refresh of its own**, and the game goes on at that refresh. San Andreas's menu
  in headless Chrome, 21 s: 722 frames, all shown, 712 of them one refresh after the one before. By the clock 563 of
  750 were shown, and 188 never.
- **Displays of other rates**: every second refresh at 120 Hz, every fourth at 240 Hz. Where a frame is not a whole
  number of refreshes (75 Hz, 144 Hz) the game waits by the clock as before, and the page gives each frame the next
  refresh no frame has: every frame is seen. On a display slower than the game asks, 50 Hz, the game keeps its rate
  by the clock and some frames are never seen, as before. These were run with times of a test's own, not on such
  displays.
- **A game slower than the display** is not held to half its rate: a frame that comes after its refresh is shown at
  the next, and the game does not wait. Nor when it is the page that needs longer than a refresh for a frame.
- **`pace=clock`** in the page's address is the wait by the clock alone. Not measured on a real display yet.
