---
title: Text files have Windows' line ends
---
A Windows app that opens a file in text mode now gets what Windows gives it: CR LF is read as a line feed, a line feed
is written as CR LF, and Ctrl-Z ends the file. `fopen`, `_open`, `_setmode`, `_set_fmode` and `freopen` choose the mode,
in 32 and 64 bits. Until now every file was binary, and an app that read a settings file's lines got a CR at the end of
each (POSTAL looked for its files in folders whose names ended in one). `fputws` is there too.

A file an app wrote in text mode before this has bare line feeds, which read as before. If it holds a CR LF or a Ctrl-Z
as data, it is now read as Windows would read it: shorter, or up to the Ctrl-Z.
