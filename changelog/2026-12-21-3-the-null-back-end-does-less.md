---
title: The null GPU back end does less for each record
---
In Node the null GPU back end made a trace line's text for every record with no trace asked for, gave a promise for
each record, walked its list of buffers at each one made or destroyed, and kept the format of every resource ever
made. It does none of these now. Narbacular Drop's level takes 16 to 19 % less CPU time a frame on GitHub's runners
(three runs), and 11 to 17 % less than at 0.4.0, against which the nightly's speed check had failed it.
