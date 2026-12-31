// SPDX-License-Identifier: GPL-2.0-or-later
// A 64-bit program that calls the Windows functions a 2016 game's start needed and the 64-bit runtime lacked (Rise
// of the Tomb Raider, docs/rise-of-the-tomb-raider.md): the version of Windows everywhere it is told (GetVersionEx in
// both forms and sizes, GetVersion, RtlGetVersion, the PEB's fields, VerifyVersionInfo in both forms, the registry), random bytes
// (RtlGenRandom, CryptGenRandom), a named pipe's server end and the security descriptors it is made with (as its
// crash reporter serves one), what else its start asks of the system (its heap's settings, where the user is, file
// locks, module names, folders, the registry, the debugger's search path, its priority, the memory installed), devices and
// a network that are not there (HID, WinINet, the IP helper, the Network List Manager), a class COM does not know, what a program with libuv in it or an older one asks for
// besides (letters made small or large, sockets no one is connected to, WinHTTP's proxy settings, a DLL's name that ends in another's, the folders' ANSI
// names, a file's times, a shader's input signature, files by their names: the current folder, full names, a file
// copied or renamed onto itself, a folder renamed, a file deleted or renamed by its handle), a write at a place as
// Rust's library asks for it (NtWriteFile's ByteOffset), what its start asks of its window and the
// devices (a window's placement, an icon, the cursor, raw input's device names, the timer's periods), the screen as
// DXGI's output and user32's monitor (one screen, by one handle), and its own version resource through version.dll, as
// the game reads its exe's at its start.
// It prints one line per check. expected.txt is what each function is documented to answer on Windows 10 22H2
// (10.0.19045) for a program whose manifest names Windows 10, with the resource of win64api.rc; each line was checked
// by hand against the documentation, and it was not run under Wine or Windows (there was neither on the machine it
// was written on; engine_start's lines were: Wine 11.22 prints them too, but for the error 1421). The version block's size (twice the resource's and 4 bytes more) and the "FE2X" after it are not
// documented: they are what Wine's version.dll does, after Windows. The registry's values are the base's, which the
// test passes as an image of the base would (tests/run.sh win64api). No C runtime of its own (build.sh): msvcrt.dll's
// sprintf.
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <winsock2.h>
#include <windows.h>
#include <winternl.h>
#include <wincrypt.h>
#include <sddl.h>
#include <aclapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <dbghelp.h>
#include <setupapi.h>
#include <hidsdi.h>
#include <wininet.h>
#include <iphlpapi.h>
#include <ole2.h>
#include <netlistmgr.h>
#include <mmsystem.h>
#include <dxgi.h>
#include <d3dcommon.h>
#include <bcrypt.h>
#include <intrin.h>
__declspec(dllimport) DWORD WINAPI K32GetModuleFileNameExA(HANDLE, HMODULE, LPSTR, DWORD);
__declspec(dllimport) DWORD WINAPI K32GetModuleBaseNameA(HANDLE, HMODULE, LPSTR, DWORD);

__declspec(dllimport) int sprintf(char *, const char *, ...);
// winhttp.h and wininet.h cannot both be included
typedef struct { BOOL fAutoDetect; WCHAR *lpszAutoConfigUrl, *lpszProxy, *lpszProxyBypass; } WINHTTP_CURRENT_USER_IE_PROXY_CONFIG;
__declspec(dllimport) BOOL WINAPI WinHttpGetIEProxyConfigForCurrentUser(WINHTTP_CURRENT_USER_IE_PROXY_CONFIG *);
__declspec(dllimport) BOOL WINAPI WinHttpCloseHandle(void *);
NTSYSAPI NTSTATUS NTAPI RtlGetVersion(RTL_OSVERSIONINFOW *);
__declspec(dllimport) BOOLEAN WINAPI SystemFunction036(void *, ULONG);   // RtlGenRandom

static void out(const char *s) { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &n, 0); }
static char line[512];
static void narrow(char *to, const WCHAR *from) { while ((*to++ = (char)*from++)) {} }

static void versions(void) {
  OSVERSIONINFOEXW x = {0}; x.dwOSVersionInfoSize = sizeof x;
  BOOL ok = GetVersionExW((OSVERSIONINFOW *)&x);
  sprintf(line, "GetVersionExW, OSVERSIONINFOEXW (%u bytes): %d, %lu.%lu.%lu, platform %lu, service pack \"%ls\" %u.%u, suites 0x%x, product type %u\n",
    (unsigned)sizeof x, ok, x.dwMajorVersion, x.dwMinorVersion, x.dwBuildNumber, x.dwPlatformId, x.szCSDVersion, x.wServicePackMajor, x.wServicePackMinor, x.wSuiteMask, x.wProductType);
  out(line);
  OSVERSIONINFOW w = {0}; w.dwOSVersionInfoSize = sizeof w;
  ok = GetVersionExW(&w);
  sprintf(line, "GetVersionExW, OSVERSIONINFOW (%u bytes): %d, %lu.%lu.%lu, platform %lu\n", (unsigned)sizeof w, ok, w.dwMajorVersion, w.dwMinorVersion, w.dwBuildNumber, w.dwPlatformId);
  out(line);
  w.dwOSVersionInfoSize = 100; SetLastError(0);
  ok = GetVersionExW(&w);
  sprintf(line, "GetVersionExW with a size of 100: %d (error %lu)\n", ok, GetLastError());
  out(line);
  OSVERSIONINFOEXA a = {0}; a.dwOSVersionInfoSize = sizeof a;
  ok = GetVersionExA((OSVERSIONINFOA *)&a);
  sprintf(line, "GetVersionExA, OSVERSIONINFOEXA (%u bytes): %d, %lu.%lu.%lu, platform %lu, service pack \"%s\", suites 0x%x, product type %u\n",
    (unsigned)sizeof a, ok, a.dwMajorVersion, a.dwMinorVersion, a.dwBuildNumber, a.dwPlatformId, a.szCSDVersion, a.wSuiteMask, a.wProductType);
  out(line);
  sprintf(line, "GetVersion: 0x%08lx\n", GetVersion());
  out(line);
  RTL_OSVERSIONINFOEXW r = {0}; r.dwOSVersionInfoSize = sizeof r;
  NTSTATUS st = RtlGetVersion((RTL_OSVERSIONINFOW *)&r);
  sprintf(line, "RtlGetVersion, RTL_OSVERSIONINFOEXW: 0x%lx, %lu.%lu.%lu, platform %lu, suites 0x%x, product type %u\n",
    (unsigned long)st, r.dwMajorVersion, r.dwMinorVersion, r.dwBuildNumber, r.dwPlatformId, r.wSuiteMask, r.wProductType);
  out(line);
  // any other size: the version and an empty name, and nothing past them (Windows 11 does the same)
  RTL_OSVERSIONINFOEXW o; memset(&o, 0xAA, sizeof o); o.dwOSVersionInfoSize = sizeof(OSVERSIONINFOEXA);
  st = RtlGetVersion((RTL_OSVERSIONINFOW *)&o);
  sprintf(line, "RtlGetVersion, %u bytes: 0x%lx, %lu.%lu.%lu, platform %lu, name 0x%04x 0x%04x, suites 0x%x\n", (unsigned)sizeof(OSVERSIONINFOEXA),
    (unsigned long)st, o.dwMajorVersion, o.dwMinorVersion, o.dwBuildNumber, o.dwPlatformId, o.szCSDVersion[0], o.szCSDVersion[1], o.wSuiteMask);
  out(line);
  // the PEB's OSMajorVersion (+0x118), OSMinorVersion (+0x11C), OSBuildNumber (+0x120), OSPlatformId (+0x124)
  const BYTE *peb = (const BYTE *)NtCurrentTeb()->ProcessEnvironmentBlock;
  sprintf(line, "the PEB: %lu.%lu.%u, platform %lu\n", *(const ULONG *)(peb + 0x118), *(const ULONG *)(peb + 0x11C), *(const USHORT *)(peb + 0x120), *(const ULONG *)(peb + 0x124));
  out(line);
  OSVERSIONINFOEXW want = {0}; want.dwOSVersionInfoSize = sizeof want; want.dwMajorVersion = 10; want.dwMinorVersion = 0;
  ULONGLONG cm = VerSetConditionMask(VerSetConditionMask(0, VER_MAJORVERSION, VER_GREATER_EQUAL), VER_MINORVERSION, VER_GREATER_EQUAL);
  ok = VerifyVersionInfoW(&want, VER_MAJORVERSION | VER_MINORVERSION, cm);
  sprintf(line, "VerifyVersionInfoW, 10.0 or later: %d\n", ok);
  out(line);
  want.dwBuildNumber = 19046; SetLastError(0);
  ok = VerifyVersionInfoW(&want, VER_BUILDNUMBER, VerSetConditionMask(0, VER_BUILDNUMBER, VER_GREATER_EQUAL));
  sprintf(line, "VerifyVersionInfoW, build 19046 or later: %d (error %lu)\n", ok, GetLastError());
  out(line);
  // the A form (its structure 128 bytes shorter): major, minor and both service pack fields
  static const struct { BYTE major, minor, pack, cond; const char *name; } ask[] = {{4, 0, 0, VER_EQUAL, "equal to 4.0"}, {6, 0, 0, VER_GREATER_EQUAL, "6.0 or later"}, {6, 3, 0, VER_GREATER_EQUAL, "6.3 or later"},
    {5, 1, 0, VER_LESS_EQUAL, "5.1 or earlier"}, {10, 0, 0, VER_EQUAL, "equal to 10.0"}, {10, 0, 1, VER_GREATER_EQUAL, "10.0 with service pack 1 or later"}};
  out("VerifyVersionInfoA:");
  for (int i = 0; i < 6; i++) {
    OSVERSIONINFOEXA v = {0}; v.dwOSVersionInfoSize = sizeof v; v.dwMajorVersion = ask[i].major; v.dwMinorVersion = ask[i].minor; v.wServicePackMajor = ask[i].pack;
    static const DWORD part[] = {VER_MAJORVERSION, VER_MINORVERSION, VER_SERVICEPACKMAJOR, VER_SERVICEPACKMINOR};
    cm = 0; for (int j = 0; j < 4; j++) cm = VerSetConditionMask(cm, part[j], ask[i].cond);
    SetLastError(0); ok = VerifyVersionInfoA(&v, VER_MAJORVERSION | VER_MINORVERSION | VER_SERVICEPACKMAJOR | VER_SERVICEPACKMINOR, cm); DWORD le = GetLastError();
    sprintf(line, "%s %s: %d", i ? "," : "", ask[i].name, ok != 0); out(line); if (!ok) { sprintf(line, " (error %lu)", le); out(line); }
  }
  out("\n");
  HKEY k; DWORD major = 0, size = sizeof major; WCHAR build[16] = {0}; DWORD bsize = sizeof build; char b[16];
  LONG e = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0, KEY_READ, &k);
  if (!e) { e = RegQueryValueExW(k, L"CurrentMajorVersionNumber", 0, 0, (BYTE *)&major, &size); if (!e) e = RegQueryValueExW(k, L"CurrentBuildNumber", 0, 0, (BYTE *)build, &bsize); RegCloseKey(k); }
  narrow(b, build);
  sprintf(line, "the registry: %ld, CurrentMajorVersionNumber %lu, CurrentBuildNumber \"%s\"\n", e, major, b);
  out(line);
}

// Random bytes: RtlGenRandom (advapi32's SystemFunction036) and CryptGenRandom. The base's are its repeatable
// generator's (docs/spec/platforms/windows.md), so what is checked is what Windows promises: TRUE, the bytes asked for
// written and none after them, and other bytes the next time.
static const char *filled(const BYTE *a, const BYTE *b, DWORD n) {
  DWORD changed = 0, after = 0, same = 1;
  for (DWORD i = 0; i < n; i++) { changed += a[i] != 0xEE; same &= a[i] == b[i]; }
  for (DWORD i = n; i < n + 3; i++) after += a[i] != 0xEE || b[i] != 0xEE;
  return !changed ? "nothing written" : after ? "bytes written after them" : same ? "the same bytes again" : "the bytes written, the 3 after them untouched; again: other bytes";
}
static void unwritten(BYTE *a, BYTE *b) { for (int i = 0; i < 40; i++) a[i] = b[i] = 0xEE; }
static void randomness(void) {
  BYTE a[40], b[40];
  unwritten(a, b);
  BOOLEAN r1 = SystemFunction036(a, 37), r2 = SystemFunction036(b, 37);
  sprintf(line, "RtlGenRandom (SystemFunction036) of 37 bytes: %d, %d; %s\n", r1, r2, filled(a, b, 37));
  out(line);
  HCRYPTPROV p = 0;
  BOOL ok = CryptAcquireContextW(&p, 0, 0, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT);
  unwritten(a, b);
  BOOL g1 = CryptGenRandom(p, 37, a), g2 = CryptGenRandom(p, 37, b), g0 = CryptGenRandom(p, 0, a);
  sprintf(line, "CryptAcquireContextW (PROV_RSA_FULL, CRYPT_VERIFYCONTEXT): %d; CryptGenRandom of 37 bytes: %d, %d; %s; of none: %d\n", ok, g1, g2, filled(a, b, 37), g0);
  out(line);
  CryptReleaseContext(p, 0);
}

// A named pipe's server end, and the security descriptors it is made with, as a crash reporter serves one (the game's
// Crashpad). No client ever comes here: what is checked is what Windows answers before one does
static const char *relative(const void *sd) { return sd && (*(const WORD *)((const BYTE *)sd + 2) & SE_SELF_RELATIVE) ? "self-relative" : "not self-relative"; }
static void pipes(void) {
  PSECURITY_DESCRIPTOR sd = 0, other = 0; ULONG size = 0;
  BOOL ok = ConvertStringSecurityDescriptorToSecurityDescriptorW(L"S:(ML;;NW;;;LW)", SDDL_REVISION_1, &sd, &size);
  SetLastError(0);
  BOOL ok2 = ConvertStringSecurityDescriptorToSecurityDescriptorW(L"S:(ML;;NW;;;LW)", 2, &other, 0);
  sprintf(line, "ConvertStringSecurityDescriptorToSecurityDescriptorW: %d, revision %u, %s, a size %s; revision 2: %d (error %lu)\n",
    ok, sd ? *(const BYTE *)sd : 0, relative(sd), size ? "given" : "not given", ok2, GetLastError());
  out(line);
  static WCHAR user[] = L"CURRENT_USER"; EXPLICIT_ACCESS_W ea;
  for (unsigned i = 0; i < sizeof ea; i++) ((BYTE *)&ea)[i] = 0xEE;
  BuildExplicitAccessWithNameW(&ea, user, GENERIC_ALL, GRANT_ACCESS, NO_INHERITANCE);
  sprintf(line, "BuildExplicitAccessWithNameW: access 0x%lx, mode %d, inheritance %lu; trustee: form %d, type %d, %s, multiple %s (%d)\n",
    ea.grfAccessPermissions, ea.grfAccessMode, ea.grfInheritance, ea.Trustee.TrusteeForm, ea.Trustee.TrusteeType,
    ea.Trustee.ptstrName == user ? "the name given" : "another name", ea.Trustee.pMultipleTrustee ? "some" : "none", ea.Trustee.MultipleTrusteeOperation);
  out(line);
  PSECURITY_DESCRIPTOR made = 0; ULONG made_size = 0;
  DWORD e = BuildSecurityDescriptorW(0, 0, 1, &ea, 0, 0, sd, &made_size, &made);
  sprintf(line, "BuildSecurityDescriptorW: %lu, %s, a size %s; LocalFree of both: %s\n", e, relative(made), made_size ? "given" : "not given",
    !LocalFree(made) && !LocalFree(sd) ? "NULL" : "not NULL");
  out(line);
  // a file's descriptor (the program's own): its size first, then with a list that keeps nobody out (or an owner's list, on Windows)
  BYTE room[1024]; DWORD need = 0; WCHAR self[300]; GetModuleFileNameW(0, self, 300); SetLastError(0);
  BOOL none = GetFileSecurityW(self, DACL_SECURITY_INFORMATION, 0, 0, &need); DWORD e1 = GetLastError();
  BOOL got = GetFileSecurityW(self, DACL_SECURITY_INFORMATION, room, sizeof room, &need), present = (*(const WORD *)(room + 2) & SE_DACL_PRESENT) != 0;
  SetLastError(0); BOOL missing = GetFileSecurityW(L"C:\\no such file", DACL_SECURITY_INFORMATION, room, sizeof room, &need);
  sprintf(line, "GetFileSecurityW: no room: %d (error %lu), a size %s; with it: %d, %s, a list present %d; a missing file: %d (error %lu)\n",
    none, e1, need ? "given" : "not given", got, relative(room), present, missing, GetLastError());
  out(line);
  SECURITY_ATTRIBUTES sa = {sizeof sa, 0, FALSE};
  HANDLE p = CreateNamedPipeW(L"\\\\.\\pipe\\win64api", PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, &sa);
  OVERLAPPED ov = {0}; ov.hEvent = CreateEventW(0, TRUE, FALSE, 0);
  SetLastError(0);
  BOOL connected = ConnectNamedPipe(p, &ov); DWORD ce = GetLastError();
  HANDLE q = CreateNamedPipeW(L"\\\\.\\pipe\\win64api-sync", PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, 0);
  char buf[4]; DWORD n = 7, m = 7;
  BOOL r = ReadFile(q, buf, sizeof buf, &n, 0); DWORD re = GetLastError();
  BOOL w = WriteFile(q, "x", 1, &m, 0); DWORD we = GetLastError();
  sprintf(line, "CreateNamedPipeW: %s, %s; ConnectNamedPipe, overlapped: %d (error %lu); with no client: ReadFile %d (error %lu, %lu read), WriteFile %d (error %lu, %lu written)\n",
    p != INVALID_HANDLE_VALUE ? "a handle" : "INVALID_HANDLE_VALUE", q != INVALID_HANDLE_VALUE ? "a handle" : "INVALID_HANDLE_VALUE", connected, ce, r, re, n, w, we, m);
  out(line);
  CloseHandle(q); CloseHandle(ov.hEvent); CloseHandle(p);
}

// What else the game's start asks of the system, each as its documentation answers
static void start_system(void) {
  BOOL h1 = HeapSetInformation(GetProcessHeap(), HeapEnableTerminationOnCorruption, 0, 0);
  ULONG lfh = 2; BOOL h2 = HeapSetInformation(GetProcessHeap(), HeapCompatibilityInformation, &lfh, sizeof lfh);
  sprintf(line, "HeapSetInformation, terminate on corruption: %d; the low-fragmentation heap: %d; SetHandleCount(100): %u\n", h1, h2, SetHandleCount(100));
  out(line);
  WCHAR w[64]; char a[64], b[64]; DWORD geo = 0;
  GEOID nation = GetUserGeoID(GEOCLASS_NATION);
  int n1 = GetGeoInfoW(nation, GEO_ISO2, w, 64, 0); narrow(a, w);
  int n0 = GetGeoInfoW(nation, GEO_FRIENDLYNAME, 0, 0, 0);
  int n2 = GetGeoInfoW(nation, GEO_FRIENDLYNAME, w, 64, 0); narrow(b, w);
  SetLastError(0); int n3 = GetGeoInfoW(nation, GEO_FRIENDLYNAME, w, 4, 0); DWORD e3 = GetLastError();
  int n4 = GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IGEOID | LOCALE_RETURN_NUMBER, (WCHAR *)&geo, sizeof geo / sizeof(WCHAR));
  sprintf(line, "GetUserGeoID(GEOCLASS_NATION): %ld; GetGeoInfoW: GEO_ISO2 \"%s\" (%d), GEO_FRIENDLYNAME needs %d, \"%s\" (%d), in 4 characters %d (error %lu); GetLocaleInfoEx LOCALE_IGEOID as a number: %lu (%d)\n",
    nation, a, n1, n0, b, n2, n3, e3, geo, n4);
  out(line);
  WCHAR dir[MAX_PATH]; UINT d1 = GetSystemDirectoryW(dir, MAX_PATH); narrow(a, dir);
  UINT d2 = GetSystemDirectoryW(dir, 5);
  sprintf(line, "GetSystemDirectoryW: \"%s\" (%u); in 5 characters: %u\n", a, d1, d2);
  out(line);
  char path[MAX_PATH], self[MAX_PATH], base[MAX_PATH];
  DWORD m1 = K32GetModuleFileNameExA(GetCurrentProcess(), 0, path, MAX_PATH), m0 = GetModuleFileNameA(0, self, MAX_PATH);
  DWORD m2 = K32GetModuleBaseNameA(GetCurrentProcess(), 0, base, MAX_PATH), m3 = K32GetModuleBaseNameA(GetCurrentProcess(), 0, b, 4);
  sprintf(line, "K32GetModuleFileNameExA: %s GetModuleFileNameA's; K32GetModuleBaseNameA: \"%s\" (%lu), in 4 characters \"%s\" (%lu)\n",
    m1 == m0 && !lstrcmpA(path, self) ? "the same as" : "other than", base, m2, b, m3);
  out(line);
  int s1 = SHCreateDirectoryExW(0, L"C:\\WINDOWS\\Temp\\win64api\\a\\b", 0), s2 = SHCreateDirectoryExW(0, L"C:\\WINDOWS\\Temp\\win64api\\a\\b", 0);
  int s3 = SHCreateDirectoryExW(0, L"win64api\\c", 0);
  HANDLE f = CreateFileW(L"C:\\WINDOWS\\Temp\\win64api\\a\\b\\lock.txt", GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
  OVERLAPPED ov = {0};
  BOOL l1 = LockFileEx(f, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 16, 0, &ov), l2 = UnlockFileEx(f, 0, 16, 0, &ov);
  SetLastError(0); BOOL l3 = LockFileEx((HANDLE)(ULONG_PTR)0x123456, LOCKFILE_EXCLUSIVE_LOCK, 0, 16, 0, &ov); DWORD e4 = GetLastError();
  CloseHandle(f);
  BOOL r1 = DeleteFileW(L"C:\\WINDOWS\\Temp\\win64api\\a\\b\\lock.txt") && RemoveDirectoryW(L"C:\\WINDOWS\\Temp\\win64api\\a\\b")
         && RemoveDirectoryW(L"C:\\WINDOWS\\Temp\\win64api\\a") && RemoveDirectoryW(L"C:\\WINDOWS\\Temp\\win64api");
  sprintf(line, "SHCreateDirectoryExW: %d, again %d, a relative path %d; a file there: LockFileEx %d, UnlockFileEx %d, of no file %d (error %lu); all removed: %d\n", s1, s2, s3, l1, l2, l3, e4, r1);
  out(line);
  HKEY k = 0, k2 = 0; DWORD c1 = 0, c2 = 0;
  LONG e5 = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\PISCO\\win64api", 0, 0, 0, KEY_ALL_ACCESS, 0, &k, &c1);
  LONG e6 = RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\PISCO\\win64api", 0, 0, 0, KEY_ALL_ACCESS, 0, &k2, &c2);
  sprintf(line, "RegCreateKeyExA: %ld, disposition %lu; again: %ld, disposition %lu\n", e5, c1, e6, c2);
  out(line);
  RegCloseKey(k); RegCloseKey(k2);
  BOOL y1 = SymInitialize(GetCurrentProcess(), 0, FALSE), y2 = SymSetSearchPath(GetCurrentProcess(), "C:\\symbols"), y3 = SymCleanup(GetCurrentProcess());
  sprintf(line, "SymInitialize %d, SymSetSearchPath %d, SymCleanup %d\n", y1, y2, y3);
  out(line);
}

// What a window hears when it comes to the front: the order, wParam and lParam, as Windows sends them; a window shown
// without being activated, and a child, hear nothing of it. A game that hears nothing takes itself for one in the
// background and stands still
static HWND front[4]; static char heard[400];
static int place(HWND w) { for (int i = 0; i < 4; i++) if (w && w == front[i]) return i + 1; return 0; }
static LRESULT CALLBACK hears(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  const char *n = m == WM_ACTIVATEAPP ? "ACTIVATEAPP" : m == WM_NCACTIVATE ? "NCACTIVATE" : m == WM_ACTIVATE ? "ACTIVATE" : m == WM_SETFOCUS ? "SETFOCUS" : m == WM_KILLFOCUS ? "KILLFOCUS" : 0;
  if (n && m >= WM_SETFOCUS && m <= WM_KILLFOCUS) sprintf(heard + lstrlenA(heard), " %d:%s(window %d)", place(w), n, place((HWND)wp));
  else if (n && m == WM_ACTIVATE) sprintf(heard + lstrlenA(heard), " %d:%s(%d, window %d)", place(w), n, (int)wp, place((HWND)lp));
  else if (n) sprintf(heard + lstrlenA(heard), " %d:%s(%d)", place(w), n, (int)wp);
  return DefWindowProcW(w, m, wp, lp);
}
static void heard_after(const char *what) {
  sprintf(line, "%s:%s; in front %d, active %d, focus %d\n", what, heard[0] ? heard : " nothing", place(GetForegroundWindow()), place(GetActiveWindow()), place(GetFocus()));
  out(line); heard[0] = 0;
}
static void activation(void) {
  WNDCLASSW wc = {0}; wc.lpfnWndProc = hears; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"hears";
  RegisterClassW(&wc);
  for (int i = 0; i < 4; i++) front[i] = CreateWindowExW(0, L"hears", L"hears", i == 2 ? WS_CHILD : WS_POPUP, 0, 0, 64, 48, i == 2 ? front[0] : 0, 0, wc.hInstance, 0);
  ShowWindow(front[0], SW_SHOW); heard_after("ShowWindow(1, SW_SHOW)");
  ShowWindow(front[0], SW_SHOW); heard_after("the same again");
  ShowWindow(front[1], SW_SHOWNOACTIVATE); heard_after("ShowWindow(2, SW_SHOWNOACTIVATE)");
  ShowWindow(front[3], SW_SHOWNA); heard_after("ShowWindow(4, SW_SHOWNA)");
  ShowWindow(front[2], SW_SHOW); heard_after("ShowWindow(3, a child, SW_SHOW)");
  SetWindowPos(front[1], 0, 0, 0, 80, 60, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); heard_after("SetWindowPos(2, SWP_NOACTIVATE)");
  SetWindowPos(front[1], HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); heard_after("SetWindowPos(2, HWND_TOP)");
  for (int i = 3; i >= 0; i--) DestroyWindow(front[i]);
  heard[0] = 0;
  front[0] = CreateWindowExW(0, L"hears", L"hears", WS_POPUP, 0, 0, 64, 48, 0, 0, wc.hInstance, 0);
  ShowWindow(front[0], SW_SHOW); heard_after("all destroyed, a new window 1 shown");
  DestroyWindow(front[0]); heard[0] = 0;
}

// Whose messages a thread gets: those of the windows it created and those posted to it, in order. GetMessage waits
// for them, and answers 0 for WM_QUIT only
static HWND mine, theirs; static HANDLE begun; static char worker[300];
static DWORD WINAPI reads(void *p) {
  theirs = CreateWindowExW(0, L"hears", L"theirs", WS_POPUP, 0, 0, 64, 48, 0, 0, GetModuleHandleW(0), 0);
  DWORD t0 = GetTickCount(); MSG m;
  SetEvent(begun);
  int n = 0;
  while (GetMessageW(&m, 0, 0, 0)) {
    if (!n++) sprintf(worker, "%s", GetTickCount() - t0 >= 25 ? " waited," : " did not wait,");
    sprintf(worker + lstrlenA(worker), " 0x%x(%d) for %s,", m.message, (int)m.wParam, m.hwnd == theirs ? "its window" : m.hwnd ? "another's window" : "the thread");
  }
  sprintf(worker + lstrlenA(worker), " 0x%x(%d) ends it", m.message, (int)m.wParam);
  return 0;
}
static void messages(void) {
  mine = CreateWindowExW(0, L"hears", L"mine", WS_POPUP, 0, 0, 64, 48, 0, 0, GetModuleHandleW(0), 0);
  begun = CreateEventW(0, 0, 0, 0); DWORD id; HANDLE t = CreateThread(0, 0, reads, 0, 0, &id);
  WaitForSingleObject(begun, INFINITE); Sleep(50);
  PostMessageW(mine, WM_APP, 1, 0); PostMessageW(theirs, WM_APP, 2, 0); PostMessageW(mine, WM_APP, 3, 0); PostMessageW(0, WM_APP, 4, 0);
  PostThreadMessageW(id, WM_APP + 1, 5, 0); PostThreadMessageW(id, WM_QUIT, 6, 0);
  DWORD ended = WaitForSingleObject(t, 5000);
  sprintf(line, "a thread in GetMessageW:%s; %s\n", worker, ended ? "still running" : "ended"); out(line);
  MSG m; line[0] = 0; while (PeekMessageW(&m, 0, 0, 0, PM_REMOVE)) if (m.message >= WM_APP) sprintf(line + lstrlenA(line), " 0x%x(%d)%s", m.message, (int)m.wParam, m.hwnd == mine ? "" : m.hwnd ? " of another's" : " of the thread");
  char seen[200]; sprintf(seen, "%s", line);
  SetLastError(0); BOOL none = PostThreadMessageW(0x7ffffff0, WM_APP, 0, 0); DWORD e = GetLastError();
  PostQuitMessage(7); BOOL g = GetMessageW(&m, 0, 0, 0);
  sprintf(line, "PeekMessageW on the first thread:%s; PostThreadMessageW to no thread: %d (error %lu); after PostQuitMessage(7) GetMessageW: %d, 0x%x(%d)\n", seen, none, e, g, m.message, (int)m.wParam); out(line);
  DestroyWindow(mine);
}

// The names of keys, as a game shows them to the player: by the scan code in lParam, extended keys apart
static void key_names(void) {
  static const LONG keys[] = {0x12 << 16, 0x2A << 16, 0x36 << 16, 0x36 << 16 | 1 << 25, 0x1D << 16, 0x11D << 16, 0x39 << 16, 0x48 << 16, 0x148 << 16, 0x1C << 16, 0x11C << 16, 0x33 << 16, 0x3B << 16, 0x7F << 16};
  sprintf(line, "GetKeyNameTextW:");
  for (int i = 0; i < 14; i++) { WCHAR w[32]; int n = GetKeyNameTextW(keys[i], w, 32); sprintf(line + lstrlenA(line), "%s \"%ls\" %d", i ? "," : "", w, n); }
  WCHAR w[4]; int n = GetKeyNameTextW(0x39 << 16, w, 4); sprintf(line + lstrlenA(line), "; Space in 4 characters: \"%ls\" %d\n", w, n); out(line);
}

// What came after its swap chain
static void after_start(void) {
  SetLastError(0); BOOL p1 = SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS), p2 = SetPriorityClass(GetCurrentProcess(), 3);
  sprintf(line, "SetPriorityClass: %d; of a class there is not: %d (error %lu)\n", p1, p2, GetLastError());
  out(line);
  HANDLE two[2] = {CreateEventW(0, TRUE, FALSE, 0), CreateEventW(0, TRUE, TRUE, 0)};
  DWORD any = WaitForMultipleObjectsEx(2, two, FALSE, 1000, TRUE), all = WaitForMultipleObjectsEx(2, two, TRUE, 0, FALSE);
  sprintf(line, "WaitForMultipleObjectsEx of two events, the second set: any %lu, all %lu\n", any, all);
  out(line);
  CloseHandle(two[0]); CloseHandle(two[1]);
  ULONGLONG kb = 0; MEMORYSTATUSEX ms = {sizeof ms}; GlobalMemoryStatusEx(&ms); BOOL g1 = GetPhysicallyInstalledSystemMemory(&kb);
  SetLastError(0); BOOL g2 = GetPhysicallyInstalledSystemMemory(0);
  sprintf(line, "GetPhysicallyInstalledSystemMemory: %d, not less than GlobalMemoryStatusEx's total: %s; to nowhere: %d (error %lu)\n", g1, kb * 1024 >= ms.ullTotalPhys ? "yes" : "no", g2, GetLastError());
  out(line);
  // a value of the user's key, else the machine's, else the default given if one of the two keys is there
  static const char us[] = "Software\\PISCO\\us";
  HKEY k = 0; RegCreateKeyExA(HKEY_CURRENT_USER, us, 0, 0, 0, KEY_ALL_ACCESS, 0, &k, 0); DWORD seven = 7; RegSetValueExA(k, "Seven", 0, REG_DWORD, (BYTE *)&seven, 4); RegCloseKey(k);
  DWORD v1 = 0, v2 = 0, v3 = 0, type = 0, nine = 9, n1 = 4, n2 = 4, n3 = 4;
  LONG u1 = SHRegGetUSValueA(us, "Seven", &type, &v1, &n1, FALSE, 0, 0);
  LONG u2 = SHRegGetUSValueA(us, "Nothing", 0, &v2, &n2, FALSE, &nine, 4), u3 = SHRegGetUSValueA("Software\\PISCO\\none", "Seven", 0, &v3, &n3, FALSE, 0, 0);
  sprintf(line, "SHRegGetUSValueA: %ld, type %lu, %lu; a value not there, a default given: %ld, %lu; a key not there: %ld\n", u1, type, v1, u2, v2, u3);
  out(line);
}

// The HID devices, found as a program looks for pads: none is listed; and a network with no connection
static const char *said(HRESULT hr) { return hr == S_OK ? "S_OK" : hr == E_NOINTERFACE ? "E_NOINTERFACE" : hr == REGDB_E_CLASSNOTREG ? "REGDB_E_CLASSNOTREG" : hr == E_POINTER ? "E_POINTER" : "another error"; }
// the Network List Manager: there since Windows Vista; of a computer with no network it says so, and none of its answers
// fails. Then a class no one has, asked for twice (a program that polls for one asks for hours)
static void network_list(void) {
  INetworkListManager *m = 0, *same = 0; IUnknown *u = 0; IDispatch *d = 0; void *no = &no;
  CoInitializeEx(0, COINIT_MULTITHREADED);
  HRESULT h = CoCreateInstance(&CLSID_NetworkListManager, 0, CLSCTX_ALL, &IID_INetworkListManager, (void **)&m);
  sprintf(line, "CoCreateInstance of the Network List Manager: %s", said(h)); out(line);
  if (m) {
    VARIANT_BOOL net = 0x5555, any = 0x5555; NLM_CONNECTIVITY how = (NLM_CONNECTIVITY)0x5555;
    HRESULT h1 = INetworkListManager_IsConnectedToInternet(m, &net), h2 = INetworkListManager_IsConnected(m, &any), h3 = INetworkListManager_GetConnectivity(m, &how);
    sprintf(line, "; connected to the internet: %s %d, to a network: %s %d, GetConnectivity: %s 0x%x\n", said(h1), net, said(h2), any, said(h3), (unsigned)how); out(line);
    HRESULT q1 = INetworkListManager_QueryInterface(m, &IID_IUnknown, (void **)&u), q2 = INetworkListManager_QueryInterface(m, &IID_IDispatch, (void **)&d), q3 = INetworkListManager_QueryInterface(m, &IID_INetworkListManager, (void **)&same), q4 = INetworkListManager_QueryInterface(m, &IID_IStream, &no);
    HRESULT c4 = CoCreateInstance(&CLSID_NetworkListManager, 0, CLSCTX_ALL, &IID_IStream, &no);
    sprintf(line, "its interfaces: IUnknown %s, IDispatch %s, its own %s, IStream %s and made as one %s, %s", said(q1), said(q2), said(q3), said(q4), said(c4), no ? "a pointer" : "NULL"); out(line);
    if (u) IUnknown_Release(u); if (d) IDispatch_Release(d); if (same) INetworkListManager_Release(same);
    sprintf(line, "; the last Release: %lu", INetworkListManager_Release(m)); out(line);
  }
  out("\n");
  static const CLSID nobody = {0x12345678, 0x9ABC, 0xDEF0, {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF}};
  void *o1 = &o1, *o2 = &o2; HRESULT n1 = CoCreateInstance(&nobody, 0, CLSCTX_ALL, &IID_IUnknown, &o1), n2 = CoCreateInstance(&nobody, 0, CLSCTX_ALL, &IID_IUnknown, &o2);
  sprintf(line, "CoCreateInstance of a class there is not: %s, %s; again: %s, %s\n", said(n1), o1 ? "a pointer" : "NULL", said(n2), o2 ? "a pointer" : "NULL"); out(line);
  CoUninitialize();
}
// `win64api.exe networks`: the methods the base does not answer. Strict, the run stops at the first with its name; else
// each fails, and a pointer it would have given is NULL whatever it was before. (The last two came with Windows 8.1 and
// are not in mingw's header: the slots after GetConnectivity)
typedef HRESULT (WINAPI *TwoArguments)(void *, void *);
static void networks(void) {
  INetworkListManager *m = 0; CoInitializeEx(0, COINIT_MULTITHREADED); CoCreateInstance(&CLSID_NetworkListManager, 0, CLSCTX_ALL, &IID_INetworkListManager, (void **)&m);
  if (!m) return;
  static const GUID id = {1}; void *g[4] = {g, g, g, g}; TwoArguments *slot = (TwoArguments *)m->lpVtbl;
  HRESULT h[6] = {INetworkListManager_GetNetworks(m, NLM_ENUM_NETWORK_ALL, (IEnumNetworks **)&g[0]), INetworkListManager_GetNetwork(m, id, (INetwork **)&g[1]),
                  INetworkListManager_GetNetworkConnections(m, (IEnumNetworkConnections **)&g[2]), INetworkListManager_GetNetworkConnection(m, id, (INetworkConnection **)&g[3]), slot[14](m, 0), slot[15](m, 0)};
  static const char *const name[] = {"GetNetworks", "GetNetwork", "GetNetworkConnections", "GetNetworkConnection", "SetSimulatedProfileInfo", "ClearSimulatedProfileInfo"};
  for (int i = 0; i < 6; i++) { sprintf(line, "%s: 0x%lx%s\n", name[i], (unsigned long)h[i], i > 3 ? "" : g[i] ? ", a pointer" : ", NULL"); out(line); }
}

// 240 threads, eight at a time, that end by returning or by ExitThread: their stacks are used again (kept, they would take
// 240 MiB), and a handle still says how its thread ended. (Not more: on Linux Node stalls for seconds at a time once it has
// started some 430 workers, whatever becomes of the stacks)
static char *stack_of[240]; static volatile LONG not_zero;
static DWORD WINAPI ends(void *n) {
  volatile char room[3000]; int used = 0; for (int i = 0; i < 3000; i++) { used |= room[i]; room[i] = (char)(n ? (size_t)n | 1 : 1); }
  if (used) InterlockedIncrement(&not_zero); stack_of[(size_t)n] = (char *)room;
  if ((size_t)n % 2) ExitThread(1000 + (DWORD)(size_t)n);
  return 1000 + (DWORD)(size_t)n + (room[2999] == 0);
}
static void ended_threads(void) {
  int codes = 0, places = 0; void *before = VirtualAlloc(0, 1 << 26, MEM_RESERVE, PAGE_NOACCESS), *after; HANDLE h[8];
  for (size_t n = 0; n < 240; n += 8) {
    for (size_t i = 0; i < 8; i++) h[i] = CreateThread(0, 0, ends, (void *)(n + i), 0, 0);
    WaitForMultipleObjects(8, h, TRUE, INFINITE);
    for (size_t i = 0; i < 8; i++) { DWORD code = 0; codes += GetExitCodeThread(h[i], &code) && code == 1000 + n + i; CloseHandle(h[i]); }
  }
  for (int i = 0; i < 240; i++) { int j = 0; while (stack_of[j] != stack_of[i]) j++; places += j == i; }
  after = VirtualAlloc(0, 1 << 26, MEM_RESERVE, PAGE_NOACCESS);
  size_t apart = (size_t)(after > before ? (char *)after - (char *)before : (char *)before - (char *)after) >> 20;
  sprintf(line, "240 threads, eight at a time: %d ended with their code; a new stack not zero: %ld; at most 32 places for their stacks: %s (%d too many); the memory between two regions, below 160 MiB: %s (%d too many)\n", codes, not_zero, places <= 32 ? "yes" : "no", places <= 32 ? 0 : places - 32, apart < 160 ? "yes" : "no", apart < 160 ? 0 : (int)apart - 160); out(line);
  VirtualFree(before, 0, MEM_RELEASE); VirtualFree(after, 0, MEM_RELEASE);
}
static void nothing_there(void) {
  static const GUID hid = {0x4D1E55B2, 0xF16F, 0x11CF, {0x88, 0xCB, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}};
  GUID g = {0}; HidD_GetHidGuid(&g); BOOL same = IsEqualGUID(&g, &hid);
  HDEVINFO set = SetupDiGetClassDevsW(&g, 0, 0, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  SP_DEVICE_INTERFACE_DATA d = {sizeof d}; SetLastError(0); BOOL e1 = SetupDiEnumDeviceInterfaces(set, 0, &g, 0, &d); DWORD le1 = GetLastError();
  sprintf(line, "HidD_GetHidGuid: %s; its devices: %s; SetupDiEnumDeviceInterfaces, the first: %d (error %lu); the set destroyed: %d\n",
    same ? "GUID_DEVINTERFACE_HID" : "another", set != INVALID_HANDLE_VALUE ? "a set" : "no set", e1, le1, SetupDiDestroyDeviceInfoList(set));
  out(line);
  DWORD flags = 0xFF; BOOL c1 = InternetGetConnectedState(&flags, 0);
  HINTERNET s = InternetOpenA("win64api", INTERNET_OPEN_TYPE_PRECONFIG, 0, 0, 0);
  SetLastError(0); HINTERNET u = InternetOpenUrlA(s, "http://example.org/", 0, 0, 0, 0); DWORD le2 = GetLastError();
  BOOL x1 = InternetCloseHandle(s); SetLastError(0); BOOL x2 = InternetCloseHandle(s); DWORD le3 = GetLastError();
  sprintf(line, "InternetGetConnectedState: %d, flags 0x%lx; InternetOpenA: %s; InternetOpenUrlA: %s (error %lu); InternetCloseHandle: %d, again %d (error %lu)\n",
    c1, flags, s ? "a session" : "NULL", u ? "a handle" : "NULL", le2, x1, x2, le3);
  out(line);
  static BYTE table[4096]; ULONG size = sizeof table;
  DWORD r1 = GetIpForwardTable((MIB_IPFORWARDTABLE *)table, &size, FALSE), r2 = GetIpForwardTable((MIB_IPFORWARDTABLE *)table, 0, FALSE);
  sprintf(line, "GetIpForwardTable: %lu; with no size: %lu\n", r1, r2);
  out(line);
}

// What the game's start asks of its window and the devices, each as its documentation answers
static void start_window(void) {
  WNDCLASSW wc = {0}; wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(0); wc.lpszClassName = L"win64api";
  RegisterClassW(&wc);
  HWND w = CreateWindowExW(0, L"win64api", L"win64api", WS_POPUP, 0, 0, 640, 480, 0, 0, wc.hInstance, 0);
  WINDOWPLACEMENT wp = {sizeof wp}; wp.showCmd = SW_SHOWNORMAL; wp.ptMinPosition.x = wp.ptMinPosition.y = -1; wp.ptMaxPosition.x = wp.ptMaxPosition.y = -1;
  wp.rcNormalPosition.left = 10; wp.rcNormalPosition.top = 20; wp.rcNormalPosition.right = 410; wp.rcNormalPosition.bottom = 320;
  BOOL p1 = SetWindowPlacement(w, &wp); RECT r; GetWindowRect(w, &r);
  sprintf(line, "SetWindowPlacement, shown normal at 10,20 400x300: %d; the window at %ld,%ld %ldx%ld, %s; GetSystemMenu of a window without WS_SYSMENU: %s\n",
    p1, r.left, r.top, r.right - r.left, r.bottom - r.top, IsWindowVisible(w) ? "visible" : "hidden", GetSystemMenu(w, FALSE) ? "a menu" : "NULL");
  out(line);
  RECT a = {0, 0, 10, 10}, b = {5, 5, 20, 20}, c = {2, 2, 3, 3}, o;
  BOOL i1 = IntersectRect(&o, &a, &b); RECT o1 = o;
  BOOL i2 = IntersectRect(&o, &a, &c); RECT o2 = o;
  BOOL i3 = IntersectRect(&o, &b, &c);
  sprintf(line, "IntersectRect: %d, %ld,%ld,%ld,%ld; inside one: %d, %ld,%ld,%ld,%ld; of two that share nothing: %d, %ld,%ld,%ld,%ld\n",
    i1, o1.left, o1.top, o1.right, o1.bottom, i2, o2.left, o2.top, o2.right, o2.bottom, i3, o.left, o.top, o.right, o.bottom);
  out(line);
  HANDLE icon = LoadImageW(0, MAKEINTRESOURCEW(32512), IMAGE_ICON, 0, 0, LR_SHARED | LR_DEFAULTSIZE);
  SetLastError(0); HANDLE none = LoadImageW(0, L"C:\\WINDOWS\\Temp\\nothing.ico", IMAGE_ICON, 0, 0, LR_LOADFROMFILE); DWORD le = GetLastError();
  POINT pc, pp, pl; GetCursorPos(&pc); mouse_event(MOUSEEVENTF_MOVE, 0, 0, 0, 0); GetCursorPos(&pp);
  sprintf(line, "mouse_event, a motion of 0, 0: the cursor is %s\n", pp.x == pc.x && pp.y == pc.y ? "where it was" : "elsewhere"); out(line);
  BOOL c1 = GetPhysicalCursorPos(&pp); pl = pp; BOOL c2 = PhysicalToLogicalPoint(w, &pl);
  sprintf(line, "LoadImageW: IDI_APPLICATION %s; a file that is not there %s (error %lu); GetPhysicalCursorPos: %d, %s GetCursorPos's; PhysicalToLogicalPoint: %d, %s\n",
    icon ? "a handle" : "NULL", none ? "a handle" : "NULL", le, c1, pc.x == pp.x && pc.y == pp.y ? "the same as" : "other than", c2, pl.x == pp.x && pl.y == pp.y ? "the same point" : "another point");
  out(line);
  RAWINPUTDEVICELIST list[8]; UINT count = 8, size = 0, got = 0; WCHAR name[256] = {0};
  UINT devices = GetRawInputDeviceList(list, &count, sizeof list[0]);
  for (UINT i = 0; i < devices && i < 8; i++) if (list[i].dwType == RIM_TYPEMOUSE) {
    GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, 0, &size);
    UINT room = 256; got = GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, name, &room);
    break;
  }
  UINT len = 0; while (name[len]) len++;
  sprintf(line, "GetRawInputDeviceInfoW, a mouse's RIDI_DEVICENAME: %u characters needed, %u given, the name %u long and %s\n",
    size, got, len, name[0] == '\\' && name[1] == '\\' && name[2] == '?' && name[3] == '\\' ? "starting \\\\?\\" : "starting otherwise");
  out(line);
  HDEVINFO set = SetupDiGetClassDevsW(0, 0, 0, DIGCF_ALLCLASSES | DIGCF_PRESENT);
  TIMECAPS tc = {0}; MMRESULT t1 = timeGetDevCaps(&tc, sizeof tc), t2 = timeGetDevCaps(&tc, 4);
  sprintf(line, "SetupDiGetClassDevsW, all classes: %s; SetupDiDestroyDeviceInfoList: %d; timeGetDevCaps: %u, periods %u to %u ms; with 4 bytes: %u\n",
    set != INVALID_HANDLE_VALUE ? "a set" : "INVALID_HANDLE_VALUE", SetupDiDestroyDeviceInfoList(set), t1, tc.wPeriodMin, tc.wPeriodMax, t2);
  out(line);
  DestroyWindow(w);
}

// The screen as DXGI's adapter tells of it, and as user32 does: the game lists its monitors by DXGI's outputs, then
// asks user32 of each by the HMONITOR the output names
static void screen(void) {
  IDXGIFactory1 *f = 0; IDXGIAdapter1 *a = 0; IDXGIOutput *o = 0, *none = 0; DXGI_OUTPUT_DESC d = {0};
  HRESULT h1 = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f);
  HRESULT h2 = f ? IDXGIFactory1_EnumAdapters1(f, 0, &a) : E_FAIL;
  HRESULT h3 = a ? IDXGIAdapter1_EnumOutputs(a, 0, &o) : E_FAIL, h4 = a ? IDXGIAdapter1_EnumOutputs(a, 1, &none) : E_FAIL;
  HRESULT h5 = o ? IDXGIOutput_GetDesc(o, &d) : E_FAIL;
  char name[40]; narrow(name, d.DeviceName);
  int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
  RECT *r = &d.DesktopCoordinates;
  sprintf(line, "DXGI: factory 0x%lx, adapter 0 0x%lx, output 0 0x%lx, output 1 0x%lx; output 0: 0x%lx, \"%s\", %s at %ld,%ld, %s\n",
    (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5, name,
    r->left == 0 && r->top == 0 && r->right == sw && r->bottom == sh ? "the screen's size (GetSystemMetrics)" : "another size", r->left, r->top, d.AttachedToDesktop ? "attached" : "not attached");
  out(line);
  POINT p0 = {0, 0}; MONITORINFOEXW mi; mi.cbSize = sizeof mi; char mname[40] = "";
  BOOL got = GetMonitorInfoW(d.Monitor, (MONITORINFO *)&mi); if (got) narrow(mname, mi.szDevice);
  sprintf(line, "its monitor: %s MonitorFromPoint(0,0)'s; GetMonitorInfoW of it: %d, \"%s\", %s, %s\n",
    d.Monitor && d.Monitor == MonitorFromPoint(p0, MONITOR_DEFAULTTONULL) ? "the same as" : "other than", got, mname,
    mi.rcMonitor.left == 0 && mi.rcMonitor.top == 0 && mi.rcMonitor.right == sw && mi.rcMonitor.bottom == sh ? "the screen" : "another rectangle",
    mi.dwFlags & MONITORINFOF_PRIMARY ? "primary" : "not primary");
  out(line);
  if (o) IDXGIOutput_Release(o);
  if (a) IDXGIAdapter1_Release(a);
  if (f) IDXGIFactory1_Release(f);
}

static void resource(void) {
  WCHAR self[MAX_PATH]; GetModuleFileNameW(0, self, MAX_PATH);
  DWORD handle = 7, size = GetFileVersionInfoSizeW(self, &handle);
  static BYTE block[4096];
  BOOL ok = size && size <= sizeof block && GetFileVersionInfoW(self, 0, size, block);
  WORD length = *(WORD *)block;
  sprintf(line, "GetFileVersionInfoSizeW of its exe: %lu, the handle %lu; GetFileVersionInfoW: %d; the block's wLength %u (size = 2 * wLength + 4: %s); after it \"%.4s\"\n",
    size, handle, ok, length, size == 2u * length + 4 ? "yes" : "no", (const char *)block + length);
  out(line);
  VS_FIXEDFILEINFO *f = 0; UINT n = 0;
  ok = VerQueryValueW(block, L"\\", (void **)&f, &n);
  sprintf(line, "VerQueryValueW \\: %d, %u bytes, signature 0x%08lx, file %lu.%lu.%lu.%lu, product %lu.%lu.%lu.%lu, type %lu\n", ok, n, f ? f->dwSignature : 0,
    f ? HIWORD(f->dwFileVersionMS) : 0, f ? LOWORD(f->dwFileVersionMS) : 0, f ? HIWORD(f->dwFileVersionLS) : 0, f ? LOWORD(f->dwFileVersionLS) : 0,
    f ? HIWORD(f->dwProductVersionMS) : 0, f ? LOWORD(f->dwProductVersionMS) : 0, f ? HIWORD(f->dwProductVersionLS) : 0, f ? LOWORD(f->dwProductVersionLS) : 0, f ? f->dwFileType : 0);
  out(line);
  WORD *t = 0; n = 0;
  ok = VerQueryValueW(block, L"\\VarFileInfo\\Translation", (void **)&t, &n);
  sprintf(line, "VerQueryValueW \\VarFileInfo\\Translation: %d, %u bytes, language 0x%04x, code page %u\n", ok, n, t ? t[0] : 0, t ? t[1] : 0);
  out(line);
  static const WCHAR *const names[] = {L"\\StringFileInfo\\040904b0\\ProductName", L"\\stringfileinfo\\040904B0\\productname", L"\\StringFileInfo\\040904b0\\CompanyName"};
  for (int i = 0; i < 3; i++) {
    WCHAR *v = 0; n = 0; char s[64] = "";
    ok = VerQueryValueW(block, names[i], (void **)&v, &n);
    char name[64]; narrow(name, names[i]);
    if (v) narrow(s, v);
    sprintf(line, "VerQueryValueW %s: %d, \"%s\", %u characters\n", name, ok, s, n);
    out(line);
  }
  void *v = 0;
  ok = VerQueryValueW(block, L"\\StringFileInfo\\040904b0\\Nothing", &v, &n);
  sprintf(line, "VerQueryValueW \\StringFileInfo\\040904b0\\Nothing: %d\n", ok);
  out(line);
  // a file that is not there, beside the exe
  WCHAR *slash = self; for (WCHAR *p = self; *p; p++) if (*p == '\\') slash = p + 1;
  static const WCHAR other[] = L"nothing.dll";
  for (int i = 0; i < 12; i++) slash[i] = other[i];
  SetLastError(0);
  size = GetFileVersionInfoSizeW(self, &handle);
  sprintf(line, "GetFileVersionInfoSizeW of a file that is not there: %lu (error %lu)\n", size, GetLastError());
  out(line);
}

// What a program with libuv in it, or an older one, asks for besides
HRESULT WINAPI D3DGetInputSignatureBlob(const void *, SIZE_T, ID3DBlob **);   // (from d3dcompiler_43.dll: build.sh)
static const char *same(const FILETIME *a, const FILETIME *b) { return CompareFileTime(a, b) ? "another time" : "the same"; }
static void append(WCHAR *to, const WCHAR *s) { while (*to) to++; while ((*to++ = *s++)) {} }
// a text's letters made small or large where it lies, one character alone, and a buffer's (its zeros are characters too)
#define ONE(f, ch) (unsigned)(ULONG_PTR)f((WCHAR *)(ULONG_PTR)(ch))
static void letters(void) {
  WCHAR s[] = L"MiXeD Case 123 \xC9\xD7\xDF", t[] = L"MiXeD Case 123 \xE9\xF7\xDF", b[] = L"AbC\0DeF", u[] = L"aBc\0dEf"; char n[32], m[32];
  WCHAR *r1 = CharLowerW(s), *r2 = CharUpperW(t); int e1 = s[15] == 0xE9 && s[16] == 0xD7 && s[17] == 0xDF, e2 = t[15] == 0xC9 && t[16] == 0xF7 && t[17] == 0xDF;
  s[14] = t[14] = 0; narrow(n, s); narrow(m, t);
  sprintf(line, "CharLowerW: \"%s\", %s, an accented letter too: %s; of one character: 0x%x 0x%x 0x%x 0x%x\n", n, r1 == s ? "where it was" : "elsewhere", e1 ? "yes" : "no", ONE(CharLowerW, 'A'), ONE(CharLowerW, 'z'), ONE(CharLowerW, 0xC9), ONE(CharLowerW, '1')); out(line);
  sprintf(line, "CharUpperW: \"%s\", %s, an accented letter too: %s; of one character: 0x%x 0x%x 0x%x 0x%x\n", m, r2 == t ? "where it was" : "elsewhere", e2 ? "yes" : "no", ONE(CharUpperW, 'a'), ONE(CharUpperW, 'Z'), ONE(CharUpperW, 0xE9), ONE(CharUpperW, '1')); out(line);
  DWORD n1 = CharLowerBuffW(b, 6), n2 = CharUpperBuffW(u, 6); narrow(n, b); narrow(m, u); char n4[8], m4[8]; narrow(n4, b + 4); narrow(m4, u + 4);
  sprintf(line, "CharLowerBuffW, 6 of 7 characters: %lu, \"%s\" \"%s\"; CharUpperBuffW: %lu, \"%s\" \"%s\"\n", n1, n, n4, n2, m, m4); out(line);
}
static void older_programs(void) {
  sprintf(line, "MulDiv: %d %d %d %d %d %d; by 0 %d; too large %d\n", MulDiv(7, 1, 2), MulDiv(-7, 1, 2), MulDiv(7, 1, -2), MulDiv(-7, -1, 2), MulDiv(2147483647, 2147483647, 2147483647), MulDiv(10, 1, 3), MulDiv(5, 5, 0), MulDiv(2147483647, 2, 1)); out(line);
  letters();
  char a[MAX_PATH] = "", b[MAX_PATH] = "", t[MAX_PATH] = ""; WCHAR w[MAX_PATH] = {0};
  UINT n1 = GetSystemDirectoryA(a, MAX_PATH), n2 = GetSystemDirectoryA(b, 19), n3 = GetWindowsDirectoryA(b, MAX_PATH), n4 = GetWindowsDirectoryA(0, 0), n5 = GetWindowsDirectoryW(w, MAX_PATH), n6 = GetWindowsDirectoryW(w, 3);
  sprintf(line, "GetSystemDirectoryA: \"%s\" (%u), in 19 characters %u; GetWindowsDirectoryA: \"%s\" (%u), to nowhere %u; W: \"%ls\" (%u), in 3 characters %u\n", a, n1, n2, b, n3, n4, w, n5, n6); out(line);
  DWORD t1 = GetTempPathA(MAX_PATH, t), t2 = GetTempPathW(MAX_PATH, w), t3 = GetTempPathA(1, a); narrow(b, w);
  sprintf(line, "GetTempPathA: %s GetTempPathW's, %s, ending in a backslash: %s; in 1 character: %s\n", lstrcmpA(b, t) ? "other than" : "the same as", t1 == t2 && (int)t1 == lstrlenA(t) ? "its length" : "another length", t1 && t[t1 - 1] == '\\' ? "yes" : "no", t3 == t1 + 1 ? "the size it needs" : "another size"); out(line);
  // a file's times: the last writing's is the one GetFileAttributesExW gives; nothing asked for is an answer too
  append(w, L"win64api.tmp"); HANDLE f = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); DWORD wrote; WriteFile(f, "x", 1, &wrote, 0); CloseHandle(f);
  FILETIME made = {0}, read = {0}, written = {0}, now; WIN32_FILE_ATTRIBUTE_DATA d; GetFileAttributesExW(w, GetFileExInfoStandard, &d); GetSystemTimeAsFileTime(&now);
  f = CreateFileW(w, GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0); BOOL g1 = GetFileTime(f, &made, &read, &written), g2 = GetFileTime(f, 0, 0, 0); CloseHandle(f); DeleteFileW(w);
  SetLastError(0); BOOL g3 = GetFileTime((HANDLE)(ULONG_PTR)0x123456, &made, 0, 0);
  sprintf(line, "GetFileTime: %d, the last writing %s as GetFileAttributesExW's, the other two given %s; none asked for %d; of no file %d (error %lu)\n", g1, same(&written, &d.ftLastWriteTime), made.dwHighDateTime && read.dwHighDateTime ? "yes" : "no", g2, g3, GetLastError()); out(line);
  // the user's folders are there: a program makes its own in one without asking for more
  WCHAR docs[MAX_PATH] = {0}; HRESULT h = SHGetFolderPathW(0, CSIDL_PERSONAL, 0, 0, docs); DWORD at = GetFileAttributesW(docs); append(docs, L"\\win64api"); BOOL m1 = CreateDirectoryW(docs, 0); RemoveDirectoryW(docs);
  WCHAR *saved = 0; HRESULT h2 = SHGetKnownFolderPath(&FOLDERID_SavedGames, 0, 0, &saved); BOOL m2 = 0; if (saved) { w[0] = 0; append(w, saved); append(w, L"\\win64api"); m2 = CreateDirectoryW(w, 0); RemoveDirectoryW(w); }
  sprintf(line, "SHGetFolderPathW, Documents: 0x%lx, %s, a folder made in it %d; SHGetKnownFolderPath, Saved Games: 0x%lx, a folder made in it %d\n", (unsigned long)h, at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY) ? "a folder that is there" : "not there", m1, (unsigned long)h2, m2); out(line);
  // a DLL is known by its whole name, not by a part of it, in whatever folder and in whatever case
  SetLastError(0); HMODULE none = LoadLibraryA("GFSDK_SSAO_D3D11.win64.dll"); DWORD e1 = GetLastError(); HMODULE other = GetModuleHandleA("notkernel32.dll"), k = GetModuleHandleA("KERNEL32"), k2 = GetModuleHandleW(L"C:\\WINDOWS\\system32\\kernel32.dll");
  sprintf(line, "LoadLibraryA of a DLL not there, d3d11 in its name: %s (error %lu); GetModuleHandle: notkernel32.dll %s, KERNEL32 %s, by its path %s; an API set %s\n", none ? "a handle" : "NULL", e1, other ? "a handle" : "NULL", k ? "a handle" : "NULL", k == k2 ? "the same" : "another", LoadLibraryA("api-ms-win-core-synch-l1-2-0.dll") ? "loaded" : "not loaded"); out(line);
  // what libuv looks up in ntdll as it starts, and does not start without
  static const char *const nt[] = {"NtDeviceIoControlFile", "NtQueryInformationFile", "NtSetInformationFile", "NtQueryVolumeInformationFile", "NtQueryDirectoryFile", "NtQuerySystemInformation", "RtlNtStatusToDosError"};
  int found = 0; for (int i = 0; i < 7; i++) found += GetProcAddress(GetModuleHandleA("ntdll.dll"), nt[i]) != 0;
  sprintf(line, "ntdll: %d of the 7 calls libuv needs found; RtlNtStatusToDosError: 0xC0000002 (not implemented) %lu, 0xC0000011 (end of file) %lu\n", found, RtlNtStatusToDosError((NTSTATUS)0xC0000002), RtlNtStatusToDosError((NTSTATUS)0xC0000011)); out(line);
}
static void sockets(void) {
  WSADATA wsa; int s0 = WSAStartup(MAKEWORD(2, 2), &wsa); SOCKET s = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, 0, 0, WSA_FLAG_OVERLAPPED), u = WSASocketA(AF_INET, SOCK_DGRAM, IPPROTO_UDP, 0, 0, 0);
  struct sockaddr_in to = {0}; int len = sizeof to; char byte = 0; WSABUF buf = {1, &byte}; DWORD n = 0, flags = 0;
  int r1 = getpeername(s, (struct sockaddr *)&to, &len), e1 = WSAGetLastError(), r2 = WSASend(s, &buf, 1, &n, 0, 0, 0), e2 = WSAGetLastError(), r3 = WSARecv(s, &buf, 1, &n, &flags, 0, 0), e3 = WSAGetLastError();
  sprintf(line, "WSAStartup %d, WSASocketW %s; not connected: getpeername %d (error %d), WSASend %d (error %d), WSARecv %d (error %d)\n", s0, s != INVALID_SOCKET ? "a socket" : "none", r1, e1, r2, e2, r3, e3); out(line);
  to.sin_family = AF_INET; to.sin_port = 0; to.sin_addr.s_addr = 0x0100007F; u_long on = 1; bind(u, (struct sockaddr *)&to, sizeof to); ioctlsocket(u, FIONBIO, &on);
  int r4 = WSARecv(u, &buf, 1, &n, &flags, 0, 0), e4 = WSAGetLastError();
  static WSAPROTOCOL_INFOW info; static WSAPROTOCOL_INFOA info_a; int size = sizeof info, size_a = sizeof info_a, small = 100;
  int r5 = getsockopt(s, SOL_SOCKET, SO_PROTOCOL_INFOW, (char *)&info, &size), r6 = getsockopt(u, SOL_SOCKET, SO_PROTOCOL_INFOA, (char *)&info_a, &size_a), r7 = getsockopt(s, SOL_SOCKET, SO_PROTOCOL_INFOW, (char *)&info, &small), e7 = WSAGetLastError();
  sprintf(line, "a non-blocking WSARecv of datagrams: %d (error %d); SO_PROTOCOL_INFOW: %d, %d bytes, family %d, type %d, protocol %d; A, of the other: %d, %d bytes, type %d, protocol %d; too small %d (error %d)\n",
    r4, e4, r5, size, info.iAddressFamily, info.iSocketType, info.iProtocol, r6, size_a, info_a.iSocketType, info_a.iProtocol, r7, e7); out(line);
  closesocket(s); closesocket(u); WSASetLastError(10099); int e8 = WSAGetLastError(), r9 = getpeername(s, (struct sockaddr *)&to, &len);
  sprintf(line, "WSASetLastError(10099): %d; getpeername of a closed socket: %d (error %d)\n", e8, r9, WSAGetLastError()); out(line); WSACleanup();
}
static void proxy_and_signature(void) {
  WINHTTP_CURRENT_USER_IE_PROXY_CONFIG p; for (unsigned i = 0; i < sizeof p; i++) ((BYTE *)&p)[i] = 0xEE;
  BOOL b1 = WinHttpGetIEProxyConfigForCurrentUser(&p), empty = (unsigned)p.fAutoDetect <= 1 && !p.lpszAutoConfigUrl && !p.lpszProxy && !p.lpszProxyBypass;   // (fAutoDetect is a setting of the machine's)
   SetLastError(0); BOOL b2 = WinHttpGetIEProxyConfigForCurrentUser(0); DWORD e2 = GetLastError(); SetLastError(0); BOOL b3 = WinHttpCloseHandle(0);
  sprintf(line, "WinHttpGetIEProxyConfigForCurrentUser: %d, %s; to nowhere %d (error %lu); WinHttpCloseHandle of none: %d (error %lu)\n", b1, empty ? "no proxy and no script" : "a proxy or a script", b2, e2, b3, GetLastError()); out(line);
  // a DXBC container of three chunks: the blob has the input signature alone, in a container of its own
  static DWORD c[64]; DWORD k = 11, isgn; c[0] = 0x43425844; c[5] = 1; c[7] = 3;                 // "DXBC", the checksum (below), the version, the size (below), the chunks
  c[8] = k * 4; c[k++] = 0x46454452; c[k++] = 8; c[k++] = 1; c[k++] = 2;                           // RDEF: 8 bytes
  c[9] = k * 4; isgn = k; c[k++] = 0x4E475349; c[k++] = 44; c[k++] = 1; c[k++] = 8; c[k++] = 32; c[k++] = 0; c[k++] = 0; c[k++] = 3; c[k++] = 0; c[k++] = 0x0707; c[k++] = 0x49534F50; c[k++] = 0x4E4F4954; c[k++] = 0;   // ISGN: POSITION, float3
  c[10] = k * 4; c[k++] = 0x58454853; c[k++] = 4; c[k++] = 7; c[6] = k * 4;                       // SHEX: 4 bytes
  // the format's checksum of these bytes, and of the ones without a signature: Windows refuses a container with another
  static const DWORD sum[2][4] = {{0x039E3CDC, 0x2D639EF1, 0x4F824049, 0x8E3E1B90}, {0x592B4CD5, 0x42E9B197, 0x7A2A9A44, 0x9953B50F}};
  for (int i = 0; i < 4; i++) c[1 + i] = sum[0][i];
  ID3DBlob *blob = 0; HRESULT h = D3DGetInputSignatureBlob(c, k * 4, &blob); const DWORD *q = blob ? ID3D10Blob_GetBufferPointer(blob) : 0; DWORD size = blob ? (DWORD)ID3D10Blob_GetBufferSize(blob) : 0;
  int right = q && size == 36 + 52 && q[0] == 0x43425844 && q[5] == 1 && q[6] == size && q[7] == 1 && q[8] == 36; for (int i = 0; right && i < 13; i++) right = q[9 + i] == c[isgn + i];
  c[isgn] = 0x4E47534F; for (int i = 0; i < 4; i++) c[1 + i] = sum[1][i];
  ID3DBlob *no = 0; HRESULT h2 = D3DGetInputSignatureBlob(c, k * 4, &no), h3 = D3DGetInputSignatureBlob(c, k * 4, 0), h4 = D3DGetInputSignatureBlob(0, 0, &no);   // (OSGN: no input signature left)
  sprintf(line, "D3DGetInputSignatureBlob, of d3dcompiler_43.dll: 0x%lx, %lu bytes, the signature alone in a container: %s; of a shader without one 0x%lx; to nowhere 0x%lx; of nothing 0x%lx\n", (unsigned long)h, size, right ? "yes" : "no", (unsigned long)h2, (unsigned long)h3, (unsigned long)h4); out(line);
  if (blob) ID3D10Blob_Release(blob);
}

// What a program asks of the file system by name (rt/vfs.c, rt/files.c): the current folder and the names that depend
// on it, GetFullPathName, the W forms with a letter beyond ASCII, a file copied or renamed onto itself, a handle that
// appends, a folder renamed with its file, a file deleted or renamed by its handle. In the current folder and in the
// user's Documents (on a drive's other folders, for the runtime), every file removed again. From Microsoft's pages:
// GetCurrentDirectory's and GetFullPathName's return values, "If lpBuffer refers to a directory and not a file,
// lpFilePart receives zero", "If you specify "U:" the path returned is the current directory on the "U:\" drive",
// the trimming of dots and spaces (.NET's "File path formats on Windows systems", which names GetFullPathName),
// "The current directory for a process is locked while the process is executing. That prevents the directory from
// being deleted, moved, or renamed", RemoveDirectory's "must specify an empty directory", MoveFile "including its
// children", MoveFileEx's "If lpNewFileName names an existing directory, an error is reported", and of
// FILE_APPEND_DATA "write operations will not overwrite existing data if this flag is specified without
// FILE_WRITE_DATA". Not on a page, and as Windows is known to answer: the sharing violation (32) for the current
// folder and for a file copied onto itself, 0 for an empty name
static BOOL same_w(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void put_file(const WCHAR *name, const char *text) { DWORD n; HANDLE f = CreateFileW(name, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0); WriteFile(f, text, lstrlenA(text), &n, 0); CloseHandle(f); }
static const char *holds(const WCHAR *name, const char *text) {   // whether the file holds this text, or is not there
  char b[64]; DWORD n = 0; HANDLE f = CreateFileW(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  if (f == INVALID_HANDLE_VALUE) return "not there";
  ReadFile(f, b, 63, &n, 0); b[n] = 0; CloseHandle(f);
  return lstrcmpA(b, text) ? "no" : "yes";
}
static const char *there(const WCHAR *name) { return GetFileAttributesW(name) == INVALID_FILE_ATTRIBUTES ? "gone" : "there"; }
static void files(void) {
  // the current folder, and the names that start there
  static char s0[MAX_PATH], s1[MAX_PATH], want[MAX_PATH + 40], b[MAX_PATH + 40]; char small[4] = "###", *part = 0; DWORD e1, e2, e3;   // static: no stack probe without a C runtime
  GetCurrentDirectoryA(MAX_PATH, s0); CreateDirectoryA("w64api-dir", 0); put_file(L"w64api-dir\\in.txt", "inside");
  BOOL c1 = SetCurrentDirectoryA("w64api-dir"); DWORD n1 = GetCurrentDirectoryA(MAX_PATH, s1), n2 = GetCurrentDirectoryA(4, small);
  sprintf(want, "%s%sw64api-dir", s0, s0[lstrlenA(s0) - 1] == '\\' ? "" : "\\");
  WCHAR with_drive[] = L"C:in.txt"; with_drive[0] = (WCHAR)s0[0];
  sprintf(line, "SetCurrentDirectoryA to a folder made in the current one: %d; GetCurrentDirectoryA: %s, %s; in 4 characters: %s; a file in it by its name alone: %s; with the drive before the name and no separator: %s\n",
    c1, lstrcmpA(s1, want) ? "another name" : "that folder's full name", (int)n1 == lstrlenA(s1) ? "its length" : "another length", n2 == n1 + 1 ? "the size it needs" : "another size", holds(L"in.txt", "inside"), holds(with_drive, "inside")); out(line);
  sprintf(want, "%s\\in.txt", s1);
  DWORD g1 = GetFullPathNameA("in.txt", sizeof b, b, &part); int whole = !lstrcmpA(b, want) && (int)g1 == lstrlenA(want), its_part = part == b + lstrlenA(s1) + 1;
  DWORD g2 = GetFullPathNameA("in.txt", 4, small, 0); int needs = (int)g2 == lstrlenA(want) + 1;
  GetFullPathNameA("..\\w64api-dir\\.\\in.txt. .", sizeof b, b, 0); int trimmed = !lstrcmpA(b, want);
  sprintf(want, "%s\\sub\\", s1); part = b; GetFullPathNameA("sub\\", sizeof b, b, &part); int folder = !lstrcmpA(b, want) && !part;
  sprintf(want, "%s\\a\\b", s1); GetFullPathNameA("a.\\b", sizeof b, b, 0); int dot = !lstrcmpA(b, want);
  char drive[3] = {s0[0], ':', 0}, root[4] = {s0[0], ':', '\\', 0}; GetFullPathNameA(drive, sizeof b, b, 0); int current = !lstrcmpA(b, s1);
  part = b; GetFullPathNameA("\\", sizeof b, b, &part); int rooted = !lstrcmpA(b, root) && !part;
  sprintf(line, "GetFullPathNameA there: a file's name in full %s, its file part %s, in 4 characters the size it needs %s; \"..\", \".\" and the dots and spaces a name ends with are left out: %s; a part that ends with a dot, without it: %s; a name that ends with a separator: %s; the drive alone: %s; a separator alone: %s; an empty name: %lu\n",
    whole ? "yes" : "no", its_part ? "yes" : "no", needs ? "yes" : "no", trimmed ? "yes" : "no", dot ? "yes" : "no", folder ? "in full, no file part" : "otherwise", current ? "the current folder" : "otherwise", rooted ? "the drive's root, no file part" : "otherwise", GetFullPathNameA("", sizeof b, b, 0)); out(line);
  // the current folder is not removed; back above it, its file is not found by its name alone
  SetLastError(0); BOOL r1 = RemoveDirectoryA(s1); e1 = GetLastError();
  BOOL c2 = SetCurrentDirectoryA(".."); GetCurrentDirectoryA(MAX_PATH, b); SetLastError(0); HANDLE f = CreateFileA("in.txt", GENERIC_READ, 0, 0, OPEN_EXISTING, 0, 0); e2 = GetLastError();
  SetLastError(0); BOOL r2 = RemoveDirectoryA("w64api-dir"); e3 = GetLastError(); DeleteFileA("w64api-dir\\in.txt"); BOOL r3 = RemoveDirectoryA("w64api-dir");
  sprintf(line, "RemoveDirectoryA of the current folder: %d (error %lu); SetCurrentDirectoryA(\"..\"): %d, %s; the file by its name alone: %s (error %lu); RemoveDirectoryA of the folder with its file in it: %d (error %lu); with the file deleted: %d\n",
    r1, e1, c2, lstrcmpA(b, s0) ? "another folder" : "the folder it started in", f == INVALID_HANDLE_VALUE ? "not found" : "opened", e2, r2, e3, r3); out(line);
  // the W forms, a letter beyond ASCII in the names: UTF-16 out as it came in
  static const WCHAR dirw[] = L"w64api-\x00e9t\x00e9", filew[] = L"n\x00e9.txt";
  static WCHAR w0[MAX_PATH], w1[MAX_PATH], ww[MAX_PATH + 40], wb[MAX_PATH + 40]; WCHAR tiny[3] = {0}, *wpart = 0; static WIN32_FIND_DATAW found;
  GetCurrentDirectoryW(MAX_PATH, w0); CreateDirectoryW(dirw, 0); BOOL c3 = SetCurrentDirectoryW(dirw); DWORD n3 = GetCurrentDirectoryW(MAX_PATH, w1), n4 = GetCurrentDirectoryW(2, tiny);
  append(ww, w0); append(ww, L"\\"); append(ww, dirw); int cw = same_w(w1, ww) && (int)n3 == lstrlenW(ww) && n4 == n3 + 1;
  put_file(filew, "wide"); append(ww, L"\\"); append(ww, filew);
  DWORD g3 = GetFullPathNameW(filew, MAX_PATH + 40, wb, &wpart), g4 = GetFullPathNameW(filew, 3, tiny, 0); int fw = same_w(wb, ww) && (int)g3 == lstrlenW(ww) && wpart == wb + lstrlenW(w1) + 1 && g4 == g3 + 1;
  HANDLE find = FindFirstFileW(L"*.txt", &found); int listed = find != INVALID_HANDLE_VALUE && same_w(found.cFileName, filew); if (find != INVALID_HANDLE_VALUE) FindClose(find);
  const char *opens = holds(wb, "wide"); DeleteFileW(filew); SetCurrentDirectoryW(w0); BOOL r4 = RemoveDirectoryW(dirw);
  sprintf(line, "SetCurrentDirectoryW to a folder with a letter beyond ASCII in its name: %d; GetCurrentDirectoryW: %s; GetFullPathNameW of a file there: %s; FindFirstFileW gives its name: %s; CreateFileW of its full name: %s; the folder removed after: %d\n",
    c3, cw ? "its name, its length in characters" : "otherwise", fw ? "its name, its length, its file part" : "otherwise", listed ? "yes" : "no", lstrcmpA(opens, "yes") ? "not the file" : "the file", r4); out(line);
  // a file onto itself: not copied, and renamed to no effect
  static const WCHAR cn[] = L"w64api-c.dat", capitals[] = L"W64API-C.DAT", dn[] = L"w64api-d.dat";
  put_file(cn, "twelve bytes");
  SetLastError(0); BOOL k1 = CopyFileW(cn, cn, FALSE); e1 = GetLastError(); const char *h1 = holds(cn, "twelve bytes");
  BOOL k2 = CopyFileW(cn, cn, TRUE), k3 = CopyFileW(cn, dn, FALSE);   // (which error the second has is not on a page: not printed)
  sprintf(line, "CopyFileW of a file onto itself: %d (error %lu), the file as it was: %s; failing if it exists: %d; onto another name: %d, the copy the same: %s\n", k1, e1, h1, k2, k3, holds(dn, "twelve bytes")); out(line);
  BOOL m1 = MoveFileExW(cn, cn, MOVEFILE_REPLACE_EXISTING); h1 = holds(cn, "twelve bytes"); BOOL m2 = MoveFileW(cn, capitals); const char *h2 = holds(cn, "twelve bytes");
  SetLastError(0); BOOL m3 = MoveFileW(cn, dn); e3 = GetLastError(); DeleteFileW(cn); DeleteFileW(dn);
  sprintf(line, "MoveFileExW of a file onto its own name, replacing: %d, the file as it was: %s; MoveFileW onto its name in capitals: %d, as it was: %s; onto another file: %d (error %lu)\n", m1, h1, m2, h2, m3, e3); out(line);
  // FILE_APPEND_DATA without FILE_WRITE_DATA: every write is at the end, wherever the file stands
  static const WCHAR log[] = L"w64api-log.txt"; DWORD wrote; put_file(log, "first line\n");
  HANDLE a = CreateFileW(log, FILE_APPEND_DATA, FILE_SHARE_READ, 0, OPEN_ALWAYS, 0, 0); WriteFile(a, "2nd\n", 4, &wrote, 0); SetFilePointer(a, 0, 0, FILE_BEGIN); WriteFile(a, "3rd\n", 4, &wrote, 0); DWORD size = GetFileSize(a, 0); CloseHandle(a);
  sprintf(line, "a file of 11 bytes opened with FILE_APPEND_DATA alone, written, set back to its start and written again: %lu bytes, each write after the last: %s\n", size, holds(log, "first line\n2nd\n3rd\n")); out(line); DeleteFileW(log);
  // a folder renamed: its file goes with it
  static const WCHAR old[] = L"w64api-old", new[] = L"w64api-new";
  CreateDirectoryW(old, 0); put_file(L"w64api-old\\save.dat", "precious"); BOOL mv = MoveFileW(old, new); h1 = holds(L"w64api-new\\save.dat", "precious"); h2 = holds(L"w64api-old\\save.dat", "precious"); const char *t0 = there(old);
  put_file(cn, "x"); BOOL onto = MoveFileExW(cn, new, MOVEFILE_REPLACE_EXISTING); DeleteFileW(cn); DeleteFileW(L"w64api-new\\save.dat"); BOOL r5 = RemoveDirectoryW(new);
  sprintf(line, "MoveFileW of a folder with a file in it: %d; the file under the new name: %s, under the old: %s; the old folder: %s; MoveFileExW of a file onto that folder, replacing: %d; the folder emptied and removed: %d\n", mv, h1, h2, t0, onto, r5); out(line);
  // by its handle, a file outside the program's folder: deleted when it is closed, renamed
  static WCHAR tmp[MAX_PATH + 40], moved[MAX_PATH + 40], sub[MAX_PATH + 40]; SHGetFolderPathW(0, CSIDL_PERSONAL, 0, 0, tmp); append(moved, tmp); append(sub, tmp);
  append(tmp, L"\\w64api-tmp.bin"); append(moved, L"\\w64api-new.bin"); append(sub, L"\\w64api-sub"); const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
  HANDLE h = CreateFileW(tmp, GENERIC_READ | GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, 0); WriteFile(h, "temporary", 9, &wrote, 0); CloseHandle(h); const char *t1 = there(tmp);
  FILE_DISPOSITION_INFO gone = {TRUE}; put_file(tmp, "temporary"); h = CreateFileW(tmp, DELETE, share, 0, OPEN_EXISTING, 0, 0); BOOL d1 = SetFileInformationByHandle(h, FileDispositionInfo, &gone, sizeof gone); CloseHandle(h); const char *t2 = there(tmp);
  static struct { FILE_RENAME_INFO info; WCHAR more[MAX_PATH + 40]; } to; WCHAR *name = (WCHAR *)((char *)&to + FIELD_OFFSET(FILE_RENAME_INFO, FileName));
  to.info.ReplaceIfExists = TRUE; to.info.RootDirectory = 0; to.info.FileNameLength = 2 * lstrlenW(moved); for (int i = 0; i <= lstrlenW(moved); i++) name[i] = moved[i];
  put_file(tmp, "temporary"); h = CreateFileW(tmp, DELETE, share, 0, OPEN_EXISTING, 0, 0); BOOL d2 = SetFileInformationByHandle(h, FileRenameInfo, &to, sizeof to); CloseHandle(h); const char *t3 = there(tmp); h1 = holds(moved, "temporary"); DeleteFileW(moved); DeleteFileW(tmp);
  CreateDirectoryW(sub, 0); h = CreateFileW(sub, DELETE, share, 0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, 0); BOOL d3 = SetFileInformationByHandle(h, FileDispositionInfo, &gone, sizeof gone); CloseHandle(h); const char *t4 = there(sub); RemoveDirectoryW(sub);
  sprintf(line, "in the user's Documents, a file opened with FILE_FLAG_DELETE_ON_CLOSE and closed: %s; SetFileInformationByHandle, FileDispositionInfo: %d, and closed: %s; FileRenameInfo: %d, the old name: %s, the new name has the file: %s; FileDispositionInfo for an empty folder: %d, and closed: %s\n", t1, d1, t2, d2, t3, h1, d3, t4); out(line);
}

#ifdef _WIN64
// NtWriteFile's ByteOffset, as a program with Rust's library in it writes at a place (rt/files.c). Microsoft's page
// for ZwWriteFile: an explicit ByteOffset "automatically changes the current file position to that ByteOffset value,
// performs the write operation, and then updates the position according to the number of bytes actually written"; no
// ByteOffset, or a high part of -1 with a low part of FILE_USE_FILE_POINTER_POSITION, is "the current file position
// offset"; with FILE_WRITE_TO_END_OF_FILE the write is "at the current end of file". For 64 bits alone: the runtime
// reads this call's arguments where a 64-bit program has them. Not among the lines Windows runs
NTSTATUS NTAPI NtWriteFile(HANDLE, HANDLE, void *, void *, IO_STATUS_BLOCK *, const void *, ULONG, LARGE_INTEGER *, ULONG *);
static void nt_write(void) {
  static const WCHAR name[] = L"w64api-nt.bin"; put_file(name, "abcdefgh");
  HANDLE f = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0); IO_STATUS_BLOCK io = {0}; LARGE_INTEGER at, zero = {0}, p1 = {0};
  at.QuadPart = 2; NTSTATUS s1 = NtWriteFile(f, 0, 0, 0, &io, "XY", 2, &at, 0); ULONG_PTR n1 = io.Information; SetFilePointerEx(f, zero, &p1, FILE_CURRENT);
  NTSTATUS s2 = NtWriteFile(f, 0, 0, 0, &io, "Z", 1, 0, 0);
  at.HighPart = -1; at.LowPart = 0xfffffffe; NTSTATUS s3 = NtWriteFile(f, 0, 0, 0, &io, "P", 1, &at, 0);   // FILE_USE_FILE_POINTER_POSITION
  at.LowPart = 0xffffffff; NTSTATUS s4 = NtWriteFile(f, 0, 0, 0, &io, "END", 3, &at, 0); ULONG_PTR n4 = io.Information;   // FILE_WRITE_TO_END_OF_FILE
  CloseHandle(f);
  sprintf(line, "NtWriteFile of 2 bytes at a ByteOffset of 2, in a file of 8: status 0x%lx, %lu written, the file then stands at %lu; of 1 with no ByteOffset: 0x%lx; of 1 at FILE_USE_FILE_POINTER_POSITION: 0x%lx; of 3 at FILE_WRITE_TO_END_OF_FILE: 0x%lx, %lu written; each where the page says: %s\n",
    (unsigned long)s1, (unsigned long)n1, (unsigned long)p1.QuadPart, (unsigned long)s2, (unsigned long)s3, (unsigned long)s4, (unsigned long)n4, holds(name, "abXYZPghEND")); out(line); DeleteFileW(name);
}
#endif

// What the processors are to each other, in both forms. The first line is the same on any Windows: every record as long as
// its kind is, and the cores' masks together, the packages', the nodes' and the group's the same processors, none in two
// cores. The second says how many there are, which is the recipe's cpu.processors
typedef struct { DWORD n[5], logical, bad; ULONG_PTR cores, packages, nodes, group, twice; DWORD kib[4]; } Relations;
static void relation(Relations *r, int kind, ULONG_PTR mask, const CACHE_DESCRIPTOR *k) {
  r->n[kind]++;
  if (kind == RelationProcessorCore) { r->twice |= r->cores & mask; r->cores |= mask; while (mask) { r->logical++; mask &= mask - 1; } }
  else if (kind == RelationProcessorPackage) r->packages |= mask; else if (kind == RelationNumaNode) r->nodes |= mask; else if (kind == RelationGroup) r->group |= mask;
  else if (k->Level > 3 || !k->LineSize || !k->Size) r->bad++; else r->kib[k->Level == 1 ? k->Type == CacheInstruction : k->Level] = k->Size >> 10;
}
static Relations told[2];
static void processors(BOOL say) {
  RtlSecureZeroMemory(told, sizeof told);
  static BYTE buf[65536]; const char *w[2]; DWORD len = 0, need, e[3]; BOOL ok[4]; int i = 0;
  SetLastError(0); ok[0] = GetLogicalProcessorInformationEx(RelationAll, 0, &len); e[0] = GetLastError(); need = len;
  len = need - 1; SetLastError(0); ok[1] = GetLogicalProcessorInformationEx(RelationAll, (void *)buf, &len); e[1] = GetLastError(); i = len == need;
  len = sizeof buf; ok[2] = need <= sizeof buf && GetLogicalProcessorInformationEx(RelationAll, (void *)buf, &len);
  for (DWORD at = 0; ok[2] && at < len;) {
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *x = (void *)(buf + at); Relations *r = &told[0]; DWORD size = 0;
    if (x->Relationship == RelationCache) { CACHE_DESCRIPTOR k = {x->Cache.Level, x->Cache.Associativity, x->Cache.LineSize, x->Cache.CacheSize, x->Cache.Type}; relation(r, RelationCache, x->Cache.GroupMask.Mask, &k); size = 8 + sizeof x->Cache; }
    else if (x->Relationship == RelationGroup) { relation(r, RelationGroup, x->Group.GroupInfo[0].ActiveProcessorMask, 0); size = 8 + sizeof x->Group; }
    else if (x->Relationship == RelationNumaNode) { relation(r, RelationNumaNode, x->NumaNode.GroupMask.Mask, 0); size = 8 + sizeof x->NumaNode; }
    else if (x->Relationship == RelationProcessorCore || x->Relationship == RelationProcessorPackage) { relation(r, x->Relationship, x->Processor.GroupMask[0].Mask, 0); size = 8 + sizeof x->Processor; if (x->Processor.GroupCount != 1) r->bad++; }
    else size = x->Size;   // (a kind of a later Windows)
    if (x->Size != size) told[0].bad++;
    if (!x->Size) break;
    at += x->Size;
  }
  DWORD cores = 0; len = 0; GetLogicalProcessorInformationEx(RelationProcessorCore, 0, &cores);
  SetLastError(0); ok[3] = GetLogicalProcessorInformation(0, &len); e[2] = GetLastError();
  if (len <= sizeof buf && GetLogicalProcessorInformation((void *)buf, &len)) for (DWORD k = 0; k < len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION); k++) {
    SYSTEM_LOGICAL_PROCESSOR_INFORMATION *x = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION *)(void *)buf + k;
    if (x->Relationship < RelationGroup) relation(&told[1], x->Relationship, x->ProcessorMask, &x->Cache);
  }
  told[1].group = told[0].group;   // (it knows no groups)
  for (int k = 0; k < 2; k++) { Relations *r = &told[k]; w[k] = !r->bad && !r->twice && r->cores && r->cores == r->group && r->packages == r->group && r->nodes == r->group ? "yes" : "no"; }
  sprintf(line, "GetLogicalProcessorInformationEx: with no buffer %d (error %u), in a byte too few %d (error %u), the size the same: %s, then %d; every record of its size, each processor in one core, one package and one node: %s; the cores alone: %s; GetLogicalProcessorInformation: with no buffer %d (error %u), then the same: %s\n",
    ok[0], (unsigned)e[0], ok[1], (unsigned)e[1], i ? "yes" : "no", ok[2], w[0], cores == told[0].n[RelationProcessorCore] * (8 + sizeof(PROCESSOR_RELATIONSHIP)) ? "yes" : "no", ok[3], (unsigned)e[2], w[1]);
  if (say) out(line);
}
static void processor_caches(void) {
  // The same caches by CPUID (not for `answers`: a real PC's cores may have other caches each, and AMD's tell of theirs elsewhere): leaf 4, and the second level's in leaf 0x80000006, which programs of Intel's compiler read
  unsigned r[4], kib[4] = {0}, l2; int lines = 1;
  for (int k = 0; k < 8; k++) {
    __cpuidex((int *)r, 4, k); unsigned type = r[0] & 31, level = r[0] >> 5 & 7; if (!type || level > 3) break;
    kib[level == 1 ? type == 2 : level] = ((r[1] >> 22) + 1) * ((r[1] >> 12 & 1023) + 1) * ((r[1] & 4095) + 1) / 64 * (r[2] + 1) / 16; lines &= (r[1] & 4095) == 63;
  }
  __cpuid((int *)r, 0x80000006); l2 = r[2] >> 16;
  sprintf(line, "CPUID's caches are those: %s; lines of 64 bytes: %s; the second level's in leaf 0x80000006 too: %s\n", !memcmp(kib, told[0].kib, sizeof kib) ? "yes" : "no", lines && (r[2] & 255) == 64 ? "yes" : "no", l2 && l2 == kib[2] ? "yes" : "no");
  out(line);
}
static void processor_counts(void) {
  for (int k = 0; k < 2; k++) { Relations *r = &told[k];
    sprintf(line, "%s: %u processors in %u cores, %u package, %u node, %u group; %u caches: %u and %u KiB of data and instructions, %u KiB, %u KiB\n", k ? "the older form" : "the processors", (unsigned)r->logical, (unsigned)r->n[0], (unsigned)r->n[3],
      (unsigned)r->n[1], (unsigned)r->n[4], (unsigned)r->n[2], (unsigned)r->kib[0], (unsigned)r->kib[1], (unsigned)r->kib[2], (unsigned)r->kib[3]); out(line); }
}
#ifdef _WIN64
// What a small engine of 2014 and Steam's own library ask as they start (docs/crimsonland.md): a mutex by its name, random bytes from a
// provider of its own, the access list of an object everyone may open, and a window by its ANSI functions
static LRESULT CALLBACK plain_proc(HWND w, UINT m, WPARAM a, LPARAM b) { return m == WM_APP ? (LRESULT)(a + (WPARAM)b) : DefWindowProcA(w, m, a, b); }
static LRESULT CALLBACK other_proc(HWND w, UINT m, WPARAM a, LPARAM b) { return m == WM_APP + 1 ? 77 : CallWindowProcA(plain_proc, w, m, a, b); }
static void engine_start(void) {
  SetLastError(0); HANDLE m0 = OpenMutexA(SYNCHRONIZE, FALSE, "win64api none"); DWORD e0 = GetLastError();
  HANDLE m1 = CreateMutexA(0, FALSE, "win64api mutex"), m2 = OpenMutexA(SYNCHRONIZE, FALSE, "win64api mutex"), m3 = OpenMutexW(SYNCHRONIZE, FALSE, L"win64api mutex"); DWORD got = WaitForSingleObject(m2, 0); BOOL let = ReleaseMutex(m1);
  sprintf(line, "OpenMutex of a name no one made: %s (error %lu); of one made: A %s, W %s, waited for by one handle %lu and let go by another %d\n", m0 ? "a handle" : "NULL", e0, m2 ? "a handle" : "NULL", m3 ? "a handle" : "NULL", got, let); out(line);
  BCRYPT_ALG_HANDLE rng = 0; unsigned char r[32] = {0}; int some = 0; NTSTATUS b0 = BCryptOpenAlgorithmProvider(&rng, BCRYPT_RNG_ALGORITHM, 0, 0), b1 = BCryptGenRandom(rng, r, 32, 0), b2 = BCryptCloseAlgorithmProvider(rng, 0);
  for (int i = 0; i < 32; i++) some |= r[i];
  sprintf(line, "BCryptOpenAlgorithmProvider(RNG): 0x%lx, 32 bytes 0x%lx, %s, closed 0x%lx\n", b0, b1, some ? "not all zero" : "all zero", b2); out(line);
  SID_IDENTIFIER_AUTHORITY world = SECURITY_WORLD_SID_AUTHORITY; PSID all = 0; ACL *acl = 0; SECURITY_DESCRIPTOR sd; EXPLICIT_ACCESSA x = {0};
  BOOL a0 = AllocateAndInitializeSid(&world, 1, SECURITY_WORLD_RID, 0, 0, 0, 0, 0, 0, 0, &all);
  x.grfAccessPermissions = 0x1F0003; x.grfAccessMode = SET_ACCESS; x.Trustee.TrusteeForm = TRUSTEE_IS_SID; x.Trustee.TrusteeType = TRUSTEE_IS_WELL_KNOWN_GROUP; x.Trustee.ptstrName = (LPSTR)all;
  DWORD a1 = SetEntriesInAclA(1, &x, 0, &acl); BOOL a2 = InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION), a3 = SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE);
  ACCESS_ALLOWED_ACE *ace = (ACCESS_ALLOWED_ACE *)(acl + 1); unsigned char *sid = (unsigned char *)&ace->SidStart;
  sprintf(line, "an access list for everyone: SID %d, list %lu (revision %u, %u bytes, %u entry), its entry of type %u and %u bytes, access 0x%lx, to S-%u-%u-%lu; in a descriptor %d %d, control 0x%x, the list in it: %s\n", a0, a1, acl->AclRevision, acl->AclSize, acl->AceCount,
    ace->Header.AceType, ace->Header.AceSize, ace->Mask, sid[0], sid[7], *(DWORD *)(sid + 8), a2, a3, sd.Control, sd.Dacl == acl ? "yes" : "no"); out(line);
  SECURITY_ATTRIBUTES sa = {sizeof sa, &sd, FALSE}; HANDLE e = CreateEventA(&sa, TRUE, FALSE, 0); void *gone = FreeSid(all); HLOCAL freed = LocalFree(acl);
  sprintf(line, "an event with that descriptor: %s; FreeSid %s, LocalFree of the list %s\n", e ? "a handle" : "NULL", gone ? "failed" : "NULL", freed ? "failed" : "NULL"); out(line);
  DEVMODEA da; DEVMODEW dw; memset(&da, 0, sizeof da); memset(&dw, 0, sizeof dw); da.dmSize = sizeof da; dw.dmSize = sizeof dw;
  BOOL d0 = EnumDisplaySettingsA(0, ENUM_CURRENT_SETTINGS, &da), d1 = EnumDisplaySettingsW(0, ENUM_CURRENT_SETTINGS, &dw);
  sprintf(line, "EnumDisplaySettingsA: %d, W: %d, the same mode: %s, %lu bits; MapVirtualKeyA('A') 0x%x\n", d0, d1, da.dmPelsWidth == dw.dmPelsWidth && da.dmPelsHeight == dw.dmPelsHeight && da.dmDisplayFrequency == dw.dmDisplayFrequency ? "yes" : "no", da.dmBitsPerPel, MapVirtualKeyA('A', MAPVK_VK_TO_VSC)); out(line);
  WNDCLASSEXA c = {0}; c.cbSize = sizeof c; c.lpfnWndProc = plain_proc; c.hInstance = GetModuleHandleA(0); c.lpszClassName = "win64api plain";
  ATOM atom = RegisterClassExA(&c); HWND w = CreateWindowExA(0, "win64api plain", "first", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, 0, 0, c.hInstance, 0);
  char t[2][32] = {"", ""}; int n0 = GetWindowTextA(w, t[0], 32); BOOL set = SetWindowTextA(w, "second title"); int n1 = GetWindowTextA(w, t[1], 7);
  LRESULT s0 = SendMessageA(w, WM_APP, 30, 12); LONG_PTR was = SetWindowLongPtrA(w, GWLP_WNDPROC, (LONG_PTR)other_proc); LRESULT s1 = SendMessageA(w, WM_APP, 30, 13), s2 = SendMessageA(w, WM_APP + 1, 0, 0);
  sprintf(line, "a window by the ANSI functions: class %s, title \"%s\" (%d), then %d \"%s\" (%d in 7 characters); a message %d; its procedure replaced, the one before: %s, called through CallWindowProcA %d, the new one's %d\n", atom ? "yes" : "no", t[0], n0, set, t[1], n1, (int)s0,
    was == (LONG_PTR)plain_proc ? "ours" : "another", (int)s1, (int)s2); out(line);
  SetLastError(0); char item[8] = "x"; UINT i0 = GetDlgItemTextA(w, 5, item, 8); DWORD i1 = GetLastError(); SetLastError(0); BOOL i2 = SetDlgItemTextA(w, 5, "y"); DWORD i3 = GetLastError();
  RECT q; BOOL q0 = SetRect(&q, 1, -2, 3, 4); HCURSOR arrow = LoadCursorA(0, (LPCSTR)IDC_ARROW); SetCursor(0); HCURSOR c0 = SetCursor(arrow), c1 = SetCursor(0), c2 = SetCursor(0);
  sprintf(line, "a control it has not: text of %u characters \"%s\" (error %lu), set %d (error %lu); ValidateRect %d; a format no one put on the clipboard %d; SetRect %d: %ld %ld %ld %ld; SetCursor's one before: %s, %s, %s\n", i0, item, i1, i2, i3, ValidateRect(w, 0), IsClipboardFormatAvailable(0xC7FF),
    q0, q.left, q.top, q.right, q.bottom, c0 ? "a cursor" : "none", c1 == arrow ? "the arrow" : "another", c2 ? "a cursor" : "none"); out(line);
  DestroyWindow(w); CloseHandle(e); CloseHandle(m1); CloseHandle(m2); CloseHandle(m3);
}
#endif
// `win64api.exe answers`: these alone, whose lines are the same on Windows (.github/workflows/answers-windows.yml)
static int asked(const char *word) { const char *s = GetCommandLineA(); int n = lstrlenA(s), w = lstrlenA(word); while (n && s[n - 1] == ' ') n--; if (n <= w || s[n - w - 1] != ' ') return 0; for (int i = 0; i < w; i++) if (s[n - w + i] != word[i]) return 0; return 1; }
void start(void) {
  if (asked("networks")) { networks(); ExitProcess(0); }
  if (asked("answers")) { older_programs(); sockets(); proxy_and_signature(); files(); processors(TRUE); ExitProcess(0); }
  versions();
  randomness();
  pipes();
  start_system();
  activation();
  messages();
  key_names();
  after_start();
  nothing_there();
  network_list();
  ended_threads();
  start_window();
  screen();
  resource();
#ifdef _WIN64
  nt_write();
  engine_start();
#endif
  processors(FALSE);
  processor_counts(); processor_caches();
  older_programs();
  sockets();
  proxy_and_signature();
  files();
  processors(TRUE);
  ExitProcess(0);
}
