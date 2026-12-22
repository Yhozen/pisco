---
title: "Sound keeps in step with the sound card"
---
An app's sound was mixed by the computer's clock and played by the sound card's, and nothing made up for a difference.
In 7 minutes of a small program in Chrome on an M1 the card's own clock was right to 2 millionths, but Chrome missed
some 5 ms now and then, 0.11 s in all. The 50 ms kept between mixer and card grew to 153, or a piece of 0.12 s was
left out. A card that is really faster is worse: at 200 millionths there were gaps after 3 minutes in a test on a made-up time.

The page now sees how much is left, and the mixer mixes a little more or a little less of the app's sound, at most
2 in 1000. No sample is changed, lost or played twice. In the same 7 minutes the ring held 51 to 56 ms (a minute's
mean) and nothing was left out. Images built before go on as they were.

After a stop of the whole page (a computer that slept, a page the browser kept while you were on another) the mixer
mixed all it had missed at once: 37 ms of work after a minute on an M1. It now goes on from where it was.
