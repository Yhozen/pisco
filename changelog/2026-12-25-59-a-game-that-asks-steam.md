---
title: A game that asks Steam gets your Steam's answer
---

Some games ask Steam at their start whether they may run, and end when they may not. PISCO had no answer to give, and
would not make one up. Now `pisco run` and `pisco open` ask the Steam client running on your computer, the way Steam's
own DLL does, and pass its answer on.

Only Steam's yes is a yes. No Steam, nobody signed in, a refusal, an error and no reply are all a no, and the game is
told so. There is no option that says yes, and no yes is kept: each start asks again. The game asked about is the one
its recipe names beside the sha256 of its files. A web site has nobody to ask, so there the answer is no.

PISCO still reads no login and never talks to Steam's servers itself. Achievements, the Workshop and Steam's cloud stay
off.

It is built for 32-bit Windows games, with the parts of Steam's API that Shadow Warrior Classic Redux calls. The
question was tried with a probe on a signed-in Steam on Linux: two games of the account were accepted, and one it does
not have was refused. The program in this release was tested without Steam and against a stand-in, and has not been
tried on a Mac.
