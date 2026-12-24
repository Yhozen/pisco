---
title: "In a page, a present waits for the display's own refreshes"
---
A present that waits for the display did so by a 60 Hz clock. In a page it now ends its wait at a refresh the page
sees, where a whole number of them is within 2 % of the frame asked for: one at 59.94 Hz, two at 120 Hz.

In headless Chrome, at exactly 60 Hz, that makes no difference that was measured. The difference expected is on
displays at another rate, and is simulated only (`tests/run.sh refresh`). `pace=clock` waits as before.
