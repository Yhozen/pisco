---
title: Ctrl characters and the keypad, as Windows gives them
---
A review of `WM_CHAR` found keys that made the wrong character or none. Ctrl+Enter now makes 10 and Ctrl+Backspace
0x7F, as Windows' US keyboard table has them (13 and 8 before); Ctrl+[, Ctrl+\ and Ctrl+] make 27, 28 and 29;
Ctrl+Shift+6 and Ctrl+Shift+- make 30 and 31. The keypad's digits and `*` `+` `-` `.` `/` make their characters and
have their virtual keys (`VK_NUMPAD0`.., `VK_ADD`..). The 32-bit `TranslateMessage` returns nonzero for any key
message, as the documentation says. `fixtures/rawinput` plays five more keys and checks each.
