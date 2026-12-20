// SPDX-License-Identifier: GPL-2.0-or-later
// A DLL the app is linked to with --delayload: the first call loads it, and the linker's helper in the app writes the
// function's address to a slot of its own.
static int calls;
extern "C" __declspec(dllexport) int later_value() { return 500 + ++calls; }
