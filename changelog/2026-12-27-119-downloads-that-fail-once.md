---
title: A download that fails once is tried again
---
`pisco` fetches its compiler from its publisher when it first needs it. When the connection drops, or the server says
"not now" (403, 408, 429 or 5xx), it now waits 1, 3 and 9 seconds and tries again, and says so. A dead link (404) is
refused at once, and says 404. The sha256 is checked as before, and a file with another one is not kept.

The pull requests' tests fetched four things each time, with one try or from a server that was down: `clang-wasm`,
wasi-sdk's archive, and the archives of CBMC and TLA+. They now come from the caches that main fills, and are checked by
sha256 there too. What is still fetched is tried again.
