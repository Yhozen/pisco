---
title: No large dispatch is lost in a browser
---
A Direct3D 12 game can ask its graphics card for more than 65,535 groups of work at once, and a browser then does none of it and says nothing. Since 2027-01-01 the page
split such work, but to save time it looked at a shader's first 32 dispatches and then at one in 256. A large one that came later could be lost, and with it light or
shadows. Now every one is looked at, in all three directions. A performance audit found the fault; a small program of our own shows it, and prints the same in Chrome as on Windows now.
