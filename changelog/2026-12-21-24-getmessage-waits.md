---
title: "GetMessage waits, and a thread gets its own messages"
---
For a 64-bit Windows program `GetMessage` answered 0 when no message was there, which means "the program ends". Rise
of the Tomb Raider reads its window's messages in a thread that ends at that 0, so its menu heard no key.

- **`GetMessage` waits** until there is a message, and answers 0 for `WM_QUIT` only.
- **Whose messages**: a thread gets those of the windows it created and those posted to it (`PostThreadMessage`, now
  there, and `PostQuitMessage`). `PeekMessage` and `MsgWaitForMultipleObjects` follow the same rule.
- **The names of keys**: `GetKeyNameText` gives them as the US keyboard has them ("Space", "Right Ctrl"). It gave
  nothing, and the game's hints read "Press and hold []".
- `SHRegGetUSValue` no longer passes over the user's key when the upper half of its flag's stack slot is not zero.
- The console's titles keep the answer they had: they cannot be run here.
- **`tests/run.sh win64api`** checks these, on the host's clock and on the virtual one.
