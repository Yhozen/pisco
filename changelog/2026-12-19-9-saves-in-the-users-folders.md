---
title: A Windows game's saves are kept
---
A Windows program keeps its saves and settings under its user's folders: application data, documents, saved games.
Until now PISCO kept only what a program wrote in its own folder and on `S:\`, so such a game lost its saves when
its run ended: BioShock Remastered wrote its autosave, listed it, and had none after a reload.

- **Kept now**, for 32-bit and 64-bit Windows apps: the files written below `C:\Documents and Settings\`, `C:\Users\`
  and `C:\ProgramData\`, in the browser's storage (OPFS) and in Node's `SW_SAVES` folder (under `@c`). Temporary
  files are not kept.
- **Whole or not at all**: a run stopped while a file is stored leaves the file of before. Node now writes beside
  the file and renames it; the page's stream already replaced the file only when closed.
- **The contract** is in the specification: [what is kept](https://github.com/Yhozen/pisco/blob/main/docs/spec/platforms/windows.md#what-is-kept).
- **The test** (`tests/run.sh userfolders userfoldersgfx`) is a program of our own that runs three times, in Node
  and in headless Chrome, as a 32-bit and as a 64-bit program: each run finds the counts, the save of 300,000 bytes
  and the open file of the run before, and no temporary file.
