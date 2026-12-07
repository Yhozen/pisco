---
title: neofetch on an iPhone
---
neofetch stopped on an iPhone with "Out of memory" (exit 123). Each of its 82
forks made a shared memory of 4 GiB in the page, and WebKit sets address space aside for a memory's maximum: it gives
about 13 of them at once. The memories of processes that had ended were not freed while neofetch ran, and the 13th
fork was refused one. Playwright's WebKit on Linux stops the same way, in `web/kernel.mjs`'s `proc_fork`.

- **A memory goes to the next process**: the page makes a fork's copy and an execve's memory while the process waits
  (`web/browser/main.js`); a process that has ended leaves its worker, and its memory goes to the next one of its size;
  an execve's program gets the process's own. neofetch's run makes 5 memories, against 93.
- **A refusal is said**: a fork's memory falls back to a smaller maximum as the first process's does (down to 128 MiB
  now); one the browser refuses at every size stops the app with "fork: the host could not start a process", and an
  execve's fails with ENOMEM. Before, the fork trapped with "Out of memory".
- In that WebKit, neofetch, cowsay and fastfetch print what Chrome prints, neofetch byte for byte its recorded
  output, also with 12 memories of 4 GiB taken before it starts. Not yet tried on an iPhone.
