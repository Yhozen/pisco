---
title: A Windows program can start another and wait for it
---
A 32-bit Windows app can now start a program that sits beside its exe and wait for it, which is how many games' launchers
work. It needs a module made of that program too, and works in Node only: in a browser, and for any other program, starting
still fails as before.
