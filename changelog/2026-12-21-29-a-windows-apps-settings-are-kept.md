---
title: A Windows app's settings are kept
---
Many Windows programs keep their options in the registry. Here what a program wrote there was gone at its next start, so its options were too. Now what it writes or deletes under `HKEY_CURRENT_USER` is kept with its saves, in 32-bit and 64-bit programs, in the page and in Node.

- It is stored a second after the last change, not at each: sixty values in a row are one store.
- It is stored whole or not at all, as a save is. A tab closed at once loses at most the last changes.
- What is kept is only what the program changed. What it was given (the base's values and the recipe's) stays the image's.
- Values of other types than numbers and texts are still not taken.
- New functions: `RegDeleteValue`, `RegDeleteKey`, `RegFlushKey`, and the wide forms of `RegCreateKeyEx` and `RegSetValueEx`.
