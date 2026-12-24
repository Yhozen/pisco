// SPDX-License-Identifier: GPL-2.0-or-later
// A DLL the app loads itself (LoadLibrary), as an engine loads its plugins; it imports helper.dll.
extern "C" __declspec(dllimport) int helper_value();
extern "C" __declspec(dllexport) int plugin_value() { return helper_value() * 6; }
// its own data, which a DLL loaded again has from its file again
static int count;
extern "C" __declspec(dllexport) int plugin_count() { return ++count; }
// the file name it has while its DllMain runs, when an engine's DLL may ask for its folder
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(void *, char *, unsigned long);
static char attached_as[300];
extern "C" __declspec(dllexport) const char *plugin_path() { return attached_as; }
extern "C" int __stdcall DllMain(void *self, unsigned long reason, void *) { if (reason == 1) GetModuleFileNameA(self, attached_as, sizeof attached_as); return 1; }
