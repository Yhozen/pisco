// SPDX-License-Identifier: GPL-2.0-or-later
// kernel32, advapi32, ole32, setupapi and the controllers: the process, its files, the system it is on
#include "unreal64.h"
#include <psapi.h>
#include <tlhelp32.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <ole2.h>
#include <oleauto.h>
#include <xinput.h>
#ifndef GetProcessMemoryInfo
#define GetProcessMemoryInfo K32GetProcessMemoryInfo
#endif
typedef DWORD(WINAPI *StateFn)(DWORD, XINPUT_STATE *);
static DWORD WINAPI hold(void *p) { EnterCriticalSection(p); Sleep(30); LeaveCriticalSection(p); return 0; }
void part_system(void) {
  { CRITICAL_SECTION s; InitializeCriticalSection(&s); DWORD a = SetCriticalSectionSpinCount(&s, 4000), b = SetCriticalSectionSpinCount(&s, 100); line("SetCriticalSectionSpinCount: before 0: %d, then the 4000 a PC of several processors keeps, or 0: %d", a == 0, b == 4000 || b == 0);
    HANDLE t = CreateThread(0, 0, hold, &s, 0, 0); Sleep(5); EnterCriticalSection(&s); line("the section still works"); LeaveCriticalSection(&s); WaitForSingleObject(t, INFINITE); CloseHandle(t); DeleteCriticalSection(&s); }
  // GetProcAddress by number
  { HMODULE x = LoadLibraryA("xinput1_4.dll"); FARPROC by2 = GetProcAddress(x, (LPCSTR)2), by3 = GetProcAddress(x, (LPCSTR)3);
    line("xinput1_4: loaded %d, #2 %d, #3 %d, #100 %d", x != 0, by2 != 0, by3 != 0, GetProcAddress(x, (LPCSTR)100) != 0);
    line("by name the same: %d %d", GetProcAddress(x, "XInputGetState") != 0, GetProcAddress(x, "XInputSetState") != 0);
    SetLastError(0); FARPROC none = GetProcAddress(x, (LPCSTR)999); DWORD e = GetLastError(); line("#999: %d, error %lu", none != 0, e);
    XINPUT_STATE st; XINPUT_VIBRATION v = {0}; line("#2 with no controller: %lu, #3: %lu, user 9: %lu", ((StateFn)by2)(0, &st), ((DWORD(WINAPI *)(DWORD, XINPUT_VIBRATION *))by3)(1, &v), ((StateFn)by2)(9, &st));
    line("XInputGetCapabilities with no controller: %lu", ((DWORD(WINAPI *)(DWORD, DWORD, XINPUT_CAPABILITIES *))GetProcAddress(x, "XInputGetCapabilities"))(0, 1, (XINPUT_CAPABILITIES *)&st));
    IErrorInfo *i = (IErrorInfo *)8; line("oleaut32 #200, imported by its number: GetErrorInfo %ld, %d", GetErrorInfo(0, &i), i != 0); }
  { HMODULE x = LoadLibraryA("xaudio2_9redist.dll"); line("xaudio2_9redist: loaded %d, #1 is XAudio2Create %d", x != 0, GetProcAddress(x, (LPCSTR)1) != 0 && GetProcAddress(x, (LPCSTR)1) == GetProcAddress(x, "XAudio2Create")); }
  // the process
  { BOOL in = 5; line("IsProcessInJob: %d, %d", IsProcessInJob(GetCurrentProcess(), 0, &in), in);
    JOBOBJECT_BASIC_LIMIT_INFORMATION j; SetLastError(0); BOOL ok = QueryInformationJobObject(0, JobObjectBasicLimitInformation, &j, sizeof j, 0); DWORD e = GetLastError(); line("QueryInformationJobObject of no job: %d, error %lu", ok, e);
    PROCESS_MEMORY_COUNTERS m = {sizeof m}; line("GetProcessMemoryInfo: %d, a working set %d, no more than its peak %d", K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m), m.WorkingSetSize > 0, m.WorkingSetSize <= m.PeakWorkingSetSize);
    DWORD a = 0, b = 0; GetProcessHandleCount(GetCurrentProcess(), &a); HANDLE ev = CreateEventW(0, 0, 0, 0); GetProcessHandleCount(GetCurrentProcess(), &b); CloseHandle(ev); line("GetProcessHandleCount: one more with an event: %d", b == a + 1);
    line("GetProcessId: %d", GetProcessId(GetCurrentProcess()) == GetCurrentProcessId());
    wchar_t f[260], g[260]; DWORD n = 260; GetModuleFileNameW(0, f, 260); line("QueryFullProcessImageNameW is GetModuleFileNameW: %d", QueryFullProcessImageNameW(GetCurrentProcess(), 0, g, &n) && !lstrcmpW(f, g) && n == (DWORD)lstrlenW(f));
    line("GetModuleFileNameExW: %d", K32GetModuleFileNameExW(GetCurrentProcess(), 0, g, 260) == (DWORD)lstrlenW(f) && !lstrcmpW(f, g));
    HMODULE mods[64]; DWORD need = 0; line("EnumProcessModulesEx: %d, the program first %d", K32EnumProcessModulesEx(GetCurrentProcess(), mods, sizeof mods, &need, 3), need >= 8 && mods[0] == GetModuleHandleW(0));
    STARTUPINFOA si = {sizeof si}; PROCESS_INFORMATION pi; char cmd[] = "C:\\none\\other.exe"; SetLastError(0); ok = CreateProcessA(0, cmd, 0, 0, 0, 0, 0, 0, &si, &pi); e = GetLastError(); line("CreateProcessA: %d, error %lu", ok, e); }
  { HANDLE r = CreateMemoryResourceNotification(LowMemoryResourceNotification); BOOL low = 5; line("the memory is not low: %d, %d %d", r != 0, QueryMemoryResourceNotification(r, &low), low); CloseHandle(r); }
  { DWORD old = 7; line("SetThreadErrorMode: %d, before %lu", SetThreadErrorMode(SEM_FAILCRITICALERRORS, &old), old); SetThreadErrorMode(old, &old); line("and then %lu", old); }
  { wchar_t d[64] = L"x"; line("GetDllDirectoryW: %lu \"%s\"", GetDllDirectoryW(64, d), narrow(d)); line("SetDllDirectoryW: %d", SetDllDirectoryW(L"C:\\dlls")); line("GetDllDirectoryW: %lu \"%s\"", GetDllDirectoryW(64, d), narrow(d)); SetDllDirectoryW(0); }
  { ULONG top = 9; UCHAR node = 9; ULONGLONG mask = 0; line("GetNumaHighestNodeNumber: %d, %lu", GetNumaHighestNodeNumber(&top), top); line("GetNumaNodeProcessorMask: %d, a mask %d", GetNumaNodeProcessorMask(0, &mask), mask != 0); (void)node; }
  { PROCESSOR_NUMBER p = {9, 9, 9}; line("GetThreadIdealProcessorEx: %d, group %d", GetThreadIdealProcessorEx(GetCurrentThread(), &p), p.Group); }
  { SYSTEM_POWER_STATUS p; line("GetSystemPowerStatus: %d, line %d, battery flags %d, %d%%", GetSystemPowerStatus(&p), p.ACLineStatus, p.BatteryFlag, p.BatteryLifePercent); }
  { ULONGLONG a = 0, b = 0; QueryUnbiasedInterruptTime(&a); Sleep(20); QueryUnbiasedInterruptTime(&b); line("QueryUnbiasedInterruptTime goes on: %d", b - a >= 150000); }
  { DYNAMIC_TIME_ZONE_INFORMATION z; TIME_ZONE_INFORMATION y; DWORD a = GetDynamicTimeZoneInformation(&z), b = GetTimeZoneInformation(&y); line("GetDynamicTimeZoneInformation agrees: %d", a == b && z.Bias == y.Bias && !lstrcmpW(z.StandardName, y.StandardName) && !z.DynamicDaylightTimeDisabled); }
  // languages
  { wchar_t w[85]; ULONG n = 0, cch = 85; line("LCIDToLocaleName: %d %s", LCIDToLocaleName(0x409, w, 85, 0), narrow(w));
    line("LocaleNameToLCID: 0x%lX", LocaleNameToLCID(L"en-US", 0)); line("ResolveLocaleName: %d %s", ResolveLocaleName(L"en-XX", w, 85), narrow(w)); SetLastError(0); LCID l = LocaleNameToLCID(L"no such name", 0); DWORD e = GetLastError(); line("of no locale: %lu, error %lu", l, e);
    line("GetUserPreferredUILanguages: %d, %lu, %s, %lu characters", GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &n, w, &cch), n, narrow(w), cch);
    line("GetNumberFormatEx: %d", GetNumberFormatEx(L"en-US", 0, L"-1234567.891", 0, w, 85)); line("which is %s", narrow(w)); GetCurrencyFormatEx(L"en-US", 0, L"1234.5", 0, w, 85); line("GetCurrencyFormatEx: %s", narrow(w)); GetCurrencyFormatEx(L"en-US", 0, L"-1234.5", 0, w, 85); line("below zero: %s", narrow(w));
    SYSTEMTIME s = {2024, 2, 4, 29, 13, 5, 9, 0}; GetDateFormatEx(L"en-US", 0, &s, L"dddd, d MMMM yyyy", w, 85, 0); line("GetDateFormatEx: %s", narrow(w)); GetTimeFormatEx(L"en-US", 0, &s, L"HH:mm:ss", w, 85); line("GetTimeFormatEx: %s", narrow(w)); }
  // files
  { wchar_t w[300], dir[300], tmp[300]; GetTempPathW(300, dir); line("GetTempFileNameW: %d", GetTempFileNameW(dir, L"une", 0, tmp) != 0); line("the file is there: %d", GetFileAttributesW(tmp) != INVALID_FILE_ATTRIBUTES);
    line("GetLongPathNameW: %d", GetLongPathNameW(tmp, w, 300) == (DWORD)lstrlenW(tmp) && !lstrcmpW(w, tmp)); SetLastError(0); DWORD n = GetLongPathNameW(L"C:\\none\\x", w, 300), e = GetLastError(); line("of no file: %lu, error %lu", n, e);
    HANDLE f = CreateFileW(tmp, GENERIC_READ | GENERIC_WRITE, 7, 0, OPEN_EXISTING, 0, 0); DWORD k; WriteFile(f, "hello", 5, &k, 0);
    n = GetFinalPathNameByHandleW(f, w, 300, 0); line("GetFinalPathNameByHandleW: %d", n == (DWORD)lstrlenW(tmp) + 4 && same(w, L"\\\\?\\", 8) && !lstrcmpW(w + 4, tmp)); line("its room without a buffer: %d", GetFinalPathNameByHandleW(f, w, 0, 0) == n + 1);
    HANDLE g = ReOpenFile(f, GENERIC_READ, 7, 0); char b[8] = {0}; ReadFile(g, b, 5, &k, 0); line("ReOpenFile reads from the start: %lu \"%s\"", k, b); CloseHandle(g);
    OVERLAPPED o = {0}; o.hEvent = CreateEventW(0, 1, 0, 0); HANDLE a = CreateFileW(tmp, GENERIC_READ, 7, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0); k = 0; ReadFile(a, b, 5, 0, &o); line("GetOverlappedResultEx: %d, %lu bytes", GetOverlappedResultEx(a, &o, &k, 1000, 0), k);
    SetLastError(0); BOOL c = CancelIoEx(a, 0); e = GetLastError(); line("CancelIoEx with nothing under way: %d, error %lu", c, e); CloseHandle(a); CloseHandle(f);
    HANDLE p = CreateNamedPipeW(L"\\\\.\\pipe\\unreal64", PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, 0, 1, 64, 64, 0, 0); ResetEvent(o.hEvent); ConnectNamedPipe(p, &o); SetLastError(0); c = GetOverlappedResultEx(p, &o, &k, 10, 0); e = GetLastError(); line("a pipe nobody opens: %d, error %lu", c, e);
    c = CancelIoEx(p, &o); line("CancelIoEx: %d, its event %lu", c, WaitForSingleObject(o.hEvent, 0)); SetLastError(0); c = GetOverlappedResult(p, &o, &k, 0); e = GetLastError(); line("then: %d, error %lu", c, e); CloseHandle(p); CloseHandle(o.hEvent);
    char na[300], nb[310]; for (int i = 0; i < 300; i++) if (!(na[i] = (char)tmp[i])) break; wsprintfA(nb, "%s.moved", na); line("MoveFileExA: %d", MoveFileExA(na, nb, MOVEFILE_REPLACE_EXISTING)); line("moved: %d %d", GetFileAttributesA(na) == INVALID_FILE_ATTRIBUTES, GetFileAttributesA(nb) != INVALID_FILE_ATTRIBUTES); DeleteFileA(nb); }
  { wchar_t v[64], dir[300], ini[330]; GetTempPathW(300, dir); copy(ini, dir); copy(ini + lstrlenW(ini), L"unreal64.ini"); DeleteFileW(ini);
    GetPrivateProfileStringW(L"Section", L"Key", L"missing", v, 64, ini); line("an .ini that is not there: %s", narrow(v)); line("WritePrivateProfileStringW: %d %d", WritePrivateProfileStringW(L"Section", L"Key", L"some value", ini), WritePrivateProfileStringW(L"Section", L"Number", L"-42", ini));
    WritePrivateProfileStringW(L"Other", L"Key", L"x", ini); WritePrivateProfileStringW(L"Section", L"Key", L"changed", ini); line("GetPrivateProfileStringW: %lu", GetPrivateProfileStringW(L"section", L"KEY", L"", v, 64, ini)); line("which is %s", narrow(v)); line("GetPrivateProfileIntW: %d, not there %d", (int)GetPrivateProfileIntW(L"Section", L"Number", 1, ini), (int)GetPrivateProfileIntW(L"Section", L"None", 5, ini));
    DWORD k = GetPrivateProfileStringW(0, 0, 0, v, 64, ini); line("the sections: %lu %d", k, same(v, L"Section\0Other\0", 30)); k = GetPrivateProfileStringW(L"Section", 0, 0, v, 64, ini); line("a section's names: %lu %d", k, same(v, L"Key\0Number\0", 24)); k = GetPrivateProfileStringW(0, 0, 0, v, 10, ini); line("cut: %lu %d", k, same(v, L"Section\0\0", 20));
    // a file of another's, with a comment and an empty line, which stay
    HANDLE f = CreateFileW(ini, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); const char *was = "; made by hand\r\n[a]\r\nx=1\r\n\r\n[b]\r\ny=\"2 3\"\r\n"; WriteFile(f, was, lstrlenA(was), &k, 0); CloseHandle(f);
    GetPrivateProfileStringW(L"b", L"y", 0, v, 64, ini); line("without its quotes: %s", narrow(v)); WritePrivateProfileStringW(L"a", L"x", L"9", ini); char b[80] = {0}; f = CreateFileW(ini, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0); ReadFile(f, b, 79, &k, 0); CloseHandle(f); line("the rest of the file stays: %d", !lstrcmpA(b, "; made by hand\r\n[a]\r\nx=9\r\n\r\n[b]\r\ny=\"2 3\"\r\n")); DeleteFileW(ini); }
  // resources of the program
  { HRSRC r = FindResourceW(0, MAKEINTRESOURCEW(7), RT_RCDATA); HGLOBAL h = LoadResource(0, r); line("FindResourceW by number: %d, %lu bytes, %d", r != 0, SizeofResource(0, r), h && same(LockResource(h), "seven", 5));
    r = FindResourceW(0, L"Notes", L"#10"); h = LoadResource(0, r); line("by name: %d, %lu bytes, %d", r != 0, SizeofResource(0, r), h && same(LockResource(h), "by name", 7));
    SetLastError(0); r = FindResourceW(0, L"absent", RT_RCDATA); DWORD e = GetLastError(); line("no such name: %d, error %lu", r != 0, e); SetLastError(0); r = FindResourceW(0, L"absent", RT_BITMAP); e = GetLastError(); line("no such type: %d, error %lu", r != 0, e); }
  // the registry, COM, devices
  { HKEY k; RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\PISCO unreal64", 0, 0, 0, KEY_ALL_ACCESS, 0, &k, 0); DWORD five = 5; RegSetValueExW(k, L"Text", 0, REG_SZ, (const BYTE *)L"ab", 6); RegSetValueExW(k, L"Number", 0, REG_DWORD, (const BYTE *)&five, 4);
    for (DWORD i = 0;; i++) { wchar_t w[32], d[16] = {0}; DWORD n = 32, t = 0, s = sizeof d; LONG e = RegEnumValueW(k, i, w, &n, 0, &t, (BYTE *)d, &s); if (e) { line("RegEnumValueW %lu: %ld", i, e); break; } line("RegEnumValueW %lu: %s, %lu characters, type %lu, %lu bytes", i, narrow(w), n, t, s); }
    wchar_t w[32]; DWORD n = 3; line("a name's room too small: %ld", RegEnumValueW(k, 0, w, &n, 0, 0, 0, 0)); RegDeleteValueW(k, L"Text"); RegDeleteValueW(k, L"Number"); RegCloseKey(k); RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\PISCO unreal64"); }
  { IID i; HRESULT r = IIDFromString(L"{00000000-0000-0000-C000-000000000046}", &i); line("IIDFromString: 0x%08lX, IUnknown %d", r, IsEqualGUID(&i, &IID_IUnknown)); line("of no text of an id: 0x%08lX", IIDFromString(L"{0000}", &i)); wchar_t w[40]; line("StringFromGUID2: %d", StringFromGUID2(&IID_IUnknown, w, 40)); line("which is %s, too small %d", narrow(w), StringFromGUID2(&IID_IUnknown, w, 38));
    CoInitializeEx(0, COINIT_MULTITHREADED); line("CoInitializeSecurity: 0x%08lX", CoInitializeSecurity(0, -1, 0, 0, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, 0, EOAC_NONE, 0)); STGMEDIUM m = {TYMED_HGLOBAL}; m.hGlobal = GlobalAlloc(GMEM_MOVEABLE, 10); ReleaseStgMedium(&m); line("ReleaseStgMedium: %lu %d", m.tymed, m.hGlobal == 0); }
  { HDEVINFO s = SetupDiGetClassDevsExW(0, L"DISPLAY", 0, DIGCF_ALLCLASSES, 0, 0, 0); SP_DEVINFO_DATA d = {sizeof d}; SetLastError(0); BOOL ok = SetupDiEnumDeviceInfo(s, 0, &d); DWORD e = GetLastError(); line("SetupDiGetClassDevsExW: %d, nothing in it: %d, error %lu", s != INVALID_HANDLE_VALUE, ok, e); wchar_t w[64]; line("CM_Get_Device_IDW: %lu", CM_Get_Device_IDW(0, w, 64, 0)); SetupDiDestroyDeviceInfoList(s); }
  { LUID a, b; line("AllocateLocallyUniqueId: %d %d, two: %d", AllocateLocallyUniqueId(&a), AllocateLocallyUniqueId(&b), a.LowPart != b.LowPart || a.HighPart != b.HighPart); }
  line("GetConsoleWindow: %d", GetConsoleWindow() != 0);
}
