---
title: "In Node, the memory of a thread that ended comes back"
---

An app's thread runs in a worker of its own. In Node the worker of a thread that had ended stayed until the app ended. The
page already let it go.

It cost some 13 MB for a small program and some 40 MB for a large one. A program that starts and ends 120 threads, one after
another, held 1.6 GB and holds 0.1 GB now. Strife starts about four threads a second in a match: its memory grew by some 170 MB
a second until a computer with 8 GB had none left.

A thread that started another still keeps its worker until that one ends.
