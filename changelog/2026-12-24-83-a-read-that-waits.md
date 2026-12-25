---
title: A read that waits holds up no other thread
---
A Windows app's files had one lock, held while a read waited for the disk or the server. A thread that streamed a large
pack stopped every other thread's file calls; closing the file being read stopped every thread that waited for anything.

- **The lock is let go during the read.** With reads that take 600 ms, another thread's longest file call went from
  539 ms to 2 ms, and four reads by one handle from 2,472 ms to 661 ms (Node; 660 ms in Chrome).
- **A file that is closed, renamed, deleted or written while it is read** is read well: a handle's file lives until its
  read is over, as on Windows.
- **`NtReadFile`**, which Rust's standard library uses, starts at the offset it is given though another thread reads
  the same file. Two such reads at once could give one of them the other's place.
- **In the page** a folder's files are asked for past the browser's cache, which sends one request for a file at a time.
- **Files of more than 4 GiB** were right already, and now have a test: 7.66 GB, read around 2 GiB, 4 GiB and the end.
