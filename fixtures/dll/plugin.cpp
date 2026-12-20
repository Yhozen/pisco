// SPDX-License-Identifier: GPL-2.0-or-later
// A DLL the app loads itself (LoadLibrary), as an engine loads its plugins; it imports helper.dll.
extern "C" __declspec(dllimport) int helper_value();
extern "C" __declspec(dllexport) int plugin_value() { return helper_value() * 6; }
// its own data, which a DLL loaded again has from its file again
static int count;
extern "C" __declspec(dllexport) int plugin_count() { return ++count; }
