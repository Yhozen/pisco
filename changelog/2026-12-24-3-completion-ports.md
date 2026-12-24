---
title: Windows programs can use I/O completion ports
---
A completion port is a queue that threads wait on. Windows puts a note in it when a file has been read or written, and a program can
put its own there. Libraries such as libuv are built on it. The runtime said it had none, and a program that needs one
stopped at its start. It has them now, for 32-bit and 64-bit programs. A test program of our own checks them against
Microsoft's documentation, and the same program runs on Windows to check the test.
