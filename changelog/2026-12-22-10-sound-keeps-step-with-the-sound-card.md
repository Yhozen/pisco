---
title: "Sound keeps in step with the sound card"
---
An app's sound was mixed by the computer's clock and played by the sound card's. The two differ by some millionths,
and nothing made up for it: the 50 ms kept between them ran out, or grew until a piece was left out. With a card
200 millionths fast there were gaps after 3 minutes; with one 20 millionths fast it takes 42.

The page now sees how much is left, and the mixer mixes a little more or a little less of the app's sound, at most
2 in 1000. No sample is changed, lost or played twice. In a test on a made-up time, with the card 200 millionths
fast and slow for 20 minutes, the 50 ms stay between 46 and 54. Images built before go on as they were.

After a stop of the whole page (a computer that slept, a page the browser kept while you were on another) the mixer
mixed all it had missed at once: 37 ms of work after a minute on an M1. It now goes on from where it was.
