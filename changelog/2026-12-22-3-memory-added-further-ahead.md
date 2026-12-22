---
title: "An app's memory is added further ahead"
---
The runtime keeps at least 256 MiB of an app's memory ready before anyone asks for it, instead of 32. It is untouched, so it costs
addresses and no memory in Node, or in Chrome on a Mac. In Node this makes it rarer that a thread meets memory it does not know of yet.
