---
title: "GOG Galaxy by the version the game has"
---
GOG moved methods inside its Galaxy SDK from one version to the next. PISCO knew one order, that of 1.152.10. A game
with 1.150 then reached the wrong methods, and its sign-in ended the run. PISCO now looks at the version of the game's own
`Galaxy64.dll` and answers in that version's order. Two are known, 1.150 and 1.152.10; another one stops with its number.
A program that loads the DLL by its path finds it too. As before, nobody is signed in, and nothing is said about ownership.
