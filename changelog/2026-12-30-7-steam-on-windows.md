---
title: Steam says yes on Windows
---

A game that asks Steam whether it may start can now be answered on Windows. `pisco-steam` puts the question to the Steam
the person is signed in to there, with the same calls and the same rules as on Linux: only its yes is a yes. Before, the
answer on Windows was always no.

`pisco` also finds the games Steam has installed on Windows by itself. In WSL without a Steam for Linux, the
question goes to the Steam of the Windows around it when Windows' `pisco-steam.exe` lies beside the Linux one. No
release brings both yet.
