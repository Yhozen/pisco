---
title: "A 64-bit program's window is told when it comes to the front"
---
The runtime of 64-bit programs showed a window without a word that the program was now the active one. Rise of the
Tomb Raider took itself for a program in the background: its menu stood still 0.3 seconds after it appeared.

- **What is sent**: when a window is shown, or placed by `SetWindowPos`, without "do not activate", it hears
  `WM_ACTIVATEAPP`, `WM_NCACTIVATE`, `WM_ACTIVATE` and `WM_SETFOCUS`, once. When another window of the program comes
  to the front, the one before hears that it no longer is, and `GetForegroundWindow`, `GetActiveWindow` and
  `GetFocus` name the new one. Child windows and windows shown with `SW_SHOWNA` or `SW_SHOWNOACTIVATE` hear nothing.
- **A window created visible** hears it when the program first asks for a message.
- The console's titles use the same window and hear the same.
- **`tests/run.sh win64api`** checks the order and the arguments.
