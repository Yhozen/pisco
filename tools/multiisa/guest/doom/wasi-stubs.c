// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// What wasi-libc lacks for doomgeneric (straight-to-wasm build): system()
// (i_system.c's error dialog, never reached without a GUI).
int system(const char *cmd) { (void)cmd; return -1; }
