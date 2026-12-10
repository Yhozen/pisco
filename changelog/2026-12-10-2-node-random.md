---
title: Node 24.23 and an app's random bytes
---
Node 24.23 refuses `crypto.getRandomValues` on a view of a `SharedArrayBuffer`, and the Node host filled an app's
`random_get` that way: every app whose C library asked for random bytes (musl's `arc4random_buf` among them) stopped
at its start, and CI's `linux` and `avx` steps failed. The bytes are now made in a buffer of their own and copied
in, 64 KiB at a time, as the page's worker already did.
