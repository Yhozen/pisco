// SPDX-License-Identifier: GPL-2.0-or-later
// A DLL that only plugin.dll imports: Windows loads it with the plugin and frees it with the plugin's last reference.
extern "C" __declspec(dllexport) int helper_value() { return 7; }
