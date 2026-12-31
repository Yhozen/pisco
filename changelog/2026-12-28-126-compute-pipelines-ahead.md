---
title: A game's compute pipelines are made before it needs them
---
The page keeps a record of the pipelines a game drew with, and makes them again when the game starts the next time. A
compute pipeline was not in it, so each one was made when the game first asked, with the picture standing still. They are
in the record now, the page's own and the one a recipe ships. In a test program with 12 of them, each 400 ms in the making, the
wait went from about 600 ms to 2. On a first visit to Gothic 1 Remake's mine the game waited 9 to 10 seconds for pipelines in
all; with a record that has them it waits less than one.
