// SPDX-License-Identifier: GPL-2.0-or-later
__declspec(dllimport) int twice(int);
__declspec(dllexport) int play(int n) { return twice(n) + 1; }
