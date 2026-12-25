---
title: The player's page loads its own code only
---

Two options of the page named a script to load from any address: `agentfs=<url>` (the module that keeps an app's state
in a file) and, on the page that builds in a tab, `bundle=<url>` (the compiler). Both are gone: the page takes these two
from beside itself and nowhere else. Nothing of ours used the options.

A test in Chrome opens such links and checks that nothing is asked of the other address. If you keep an exported player
on a web server, export it again.
