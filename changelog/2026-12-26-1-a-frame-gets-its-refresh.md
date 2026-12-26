---
title: "In a page, a present waits for the display's own refreshes"
---
A present that waits for the display did so by a 60 Hz clock, which drifts through the refreshes of a display: some
frames stayed too long, others were never seen. In a page it now ends its wait at a refresh the page sees, where a
whole number of them is within 2 % of the frame asked for: one at 59.94 Hz, two at 120 Hz.

San Andreas at 60 frames a second in Chrome on a Mac with a 120 Hz display, its frame limiter off: 98.6 % of the
frames shown stayed for exactly two refreshes, where it was about 43 %. While the page gets no refreshes from the
browser, the wait is by the clock. `pace=clock` waits so always.
