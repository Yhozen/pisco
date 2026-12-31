// SPDX-License-Identifier: GPL-2.0-or-later
// A 32-bit program that calls the Windows functions a 2016 game's start needed and the 32-bit runtime lacked
// (BioShock Remastered, docs/bioshock.md): the version of Windows three ways, kernel32's lstr* and atoms, times,
// names and folders, seeking in a file, the wide (W) window functions with class longs, properties and messages, a device-dependent
// bitmap from a DIB, XInput 1.3 by ordinal, DirectInput's Unicode interface, the Universal C runtime's start-up
// tables with 4-byte entries, and GOG Galaxy's SDK as it answers with no client installed. Since: what Prey's demo
// (docs/prey-demo.md) needed of the same kind, DirectInput 7 and the local and global heaps' ReAlloc, and the full
// game's (docs/prey.md) Windows Sockets calls by wsock32's ordinals (that line was also printed by a program of
// its own under Wine 10.0, the same), whole path names, version.dll's ANSI functions on its own resource, clipboard
// formats, and the video adapter's memory through Windows Management.
// This program printed those last lines, the heaps' and dinput.dll's (but for GetCapabilities) under Wine 11.22 too
// (with a stand-in for Galaxy.dll), the same but for two: GetAdaptersInfo with a size is 111 there, on a machine that
// has an adapter, and CreateInstanceEnum of a class there is not succeeds (Windows documents WBEM_E_INVALID_CLASS).
// The screen's lines (Strife's engine needed them, docs/strife.md) are the same under Wine 11.22.
// It prints one line per check. expected.txt is what each function is documented to answer on Windows for the
// machine the runtime describes (Windows XP SP3 unless a recipe's registry says another; the user "player", the
// computer "PISCO", a classic frame of 3 pixels and a caption of 26); each line was checked by hand against the
// documentation, the older ones without Wine (there was none on the machine they were written on). Where the
// runtime answers less than Windows the check is left out and the runtime's file says so (DirectInput's ANSI
// interface from a Unicode object, lstrcmp's word sort beyond ASCII letters). No C runtime of its own (build.sh).
typedef unsigned int u32; typedef int s32; typedef unsigned short u16; typedef unsigned char u8; typedef unsigned long long u64;
#define W32(ret) __declspec(dllimport) ret __stdcall
W32(void *) GetStdHandle(u32); W32(int) WriteFile(void *, const void *, u32, u32 *, void *); W32(void) ExitProcess(u32);
W32(u32) GetLastError(void); W32(void) SetLastError(u32);
__declspec(dllimport) int sprintf(char *, const char *, ...);
// the version
W32(int) GetVersionExA(void *); W32(int) GetVersionExW(void *); W32(u32) GetVersion(void);
W32(u64) VerSetConditionMask(u64, u32, u8); W32(int) VerifyVersionInfoW(void *, u32, u64); W32(int) VerifyVersionInfoA(void *, u32, u64);
// the processors
W32(void) GetSystemInfo(void *); W32(void *) GetCurrentProcess(void); W32(void *) GetCurrentThread(void); W32(int) GetProcessAffinityMask(void *, u32 *, u32 *);
W32(u32) SetThreadAffinityMask(void *, u32); W32(u32) GetActiveProcessorCount(u16);
// strings, atoms, times, names
W32(int) WSAStartup(u16, void *); W32(int) WSACleanup(void); W32(void *) getservbyname(const char *, const char *); W32(int) WSAGetLastError(void); W32(void) WSASetLastError(int);
W32(u32) GetAdaptersInfo(void *, u32 *); W32(u32) GetIpForwardTable(void *, u32 *, int);
W32(int) GetDiskFreeSpaceExA(const char *, u64 *, u64 *, u64 *); W32(int) GetDiskFreeSpaceExW(const u16 *, u64 *, u64 *, u64 *); W32(char *) lstrcpyA(char *, const char *); W32(char *) lstrcatA(char *, const char *); W32(int) lstrlenA(const char *); W32(int) lstrlenW(const u16 *); W32(int) lstrcmpA(const char *, const char *); W32(int) lstrcmpW(const u16 *, const u16 *);
W32(u16) GlobalAddAtomW(const u16 *); W32(u16) GlobalAddAtomA(const char *); W32(u16) GlobalDeleteAtom(u16);
W32(int) SystemTimeToFileTime(const u16 *, u64 *); W32(int) LocalFileTimeToFileTime(const u64 *, u64 *);
W32(int) GetComputerNameA(char *, u32 *); W32(int) GetComputerNameW(u16 *, u32 *);
W32(int) GetUserNameW(u16 *, u32 *);
W32(u32) GetSystemDirectoryW(u16 *, u32); W32(u32) GetWindowsDirectoryW(u16 *, u32);
W32(s32) InterlockedExchangeAdd(s32 *, s32); W32(u16) GetSystemDefaultLangID(void);
W32(s32) SHGetFolderPathW(void *, int, void *, u32, u16 *); W32(s32) SHGetFolderPathA(void *, int, void *, u32, char *);
W32(u32) GetFileAttributesA(const char *); W32(int) GetFileAttributesExA(const char *, int, void *);
W32(void *) FindFirstFileExA(const char *, int, void *, int, void *, u32); W32(int) FindClose(void *);
W32(u32) GetDriveTypeW(const u16 *);
// ole32
W32(s32) CLSIDFromString(const u16 *, u8 *); W32(s32) CoCreateGuid(u8 *); W32(void) CoTaskMemFree(void *);
// windows
typedef s32 (__stdcall *WndProc)(void *, u32, u32, s32);
typedef struct { u32 size, style; WndProc proc; s32 cls_extra, wnd_extra; void *instance, *icon, *cursor, *brush; const u16 *menu, *name; void *icon_sm; } WndClassExW;
typedef struct { void *hwnd; u32 message, wparam; s32 lparam; u32 time; s32 x, y; } Msg;
W32(u16) RegisterClassExW(const WndClassExW *); W32(int) GetClassInfoExW(void *, const u16 *, WndClassExW *);
W32(void *) CreateWindowExW(u32, const u16 *, const u16 *, u32, s32, s32, s32, s32, void *, void *, void *, void *);
W32(s32) DefWindowProcW(void *, u32, u32, s32); W32(int) IsWindowUnicode(void *); W32(int) DestroyWindow(void *);
W32(int) SetPropW(void *, const u16 *, void *); W32(void *) GetPropW(void *, const u16 *); W32(void *) GetPropA(void *, const char *); W32(void *) RemovePropW(void *, const u16 *);
W32(u32) GetClassLongW(void *, int); W32(u32) SetClassLongW(void *, int, u32);
W32(s32) GetWindowLongW(void *, int); W32(s32) SetWindowLongW(void *, int, s32);
W32(void *) FindWindowExW(void *, void *, const u16 *, const u16 *); W32(void *) FindWindowExA(void *, void *, const char *, const char *);
W32(int) PostMessageW(void *, u32, u32, s32); W32(int) PeekMessageW(Msg *, void *, u32, u32, u32); W32(s32) DispatchMessageW(const Msg *);
W32(s32) SendMessageW(void *, u32, u32, s32); W32(int) SendMessageTimeoutW(void *, u32, u32, s32, u32, u32, u32 *);
W32(u32) RegisterWindowMessageW(const u16 *); W32(u32) RegisterWindowMessageA(const char *);
W32(int) ClientToScreen(void *, s32 *); W32(int) ScreenToClient(void *, s32 *); W32(int) MapWindowPoints(void *, void *, s32 *, u32);
W32(void *) GetFocus(void); W32(void *) SetActiveWindow(void *); W32(void *) GetParent(void *); W32(int) IsWindowEnabled(void *); W32(int) EnableWindow(void *, int);
W32(int) GetWindowTextW(void *, u16 *, int); W32(int) SetWindowTextW(void *, const u16 *);
W32(u32) GetSysColor(int); W32(void *) GetSysColorBrush(int); W32(int) SystemParametersInfoW(u32, u32, void *, u32);
W32(void *) BeginPaint(void *, void *); W32(int) EndPaint(void *, const void *); W32(int) GetUpdateRect(void *, s32 *, int); W32(int) ShowWindow(void *, int);
W32(void *) CreateDialogParamA(void *, const char *, void *, void *, s32);
W32(void) InitCommonControls(void); W32(int) _TrackMouseEvent(void *);
W32(void *) GetMenu(void *); W32(int) SetMenu(void *, void *);
W32(int) EnumDisplaySettingsA(const char *, u32, void *); W32(void *) CreateWindowStationA(const char *, u32, u32, void *); W32(int) CloseWindowStation(void *);
// gdi32
W32(void *) CreateDIBitmap(void *, const void *, u32, const void *, const void *, u32); W32(int) GetObjectA(void *, int, void *); W32(int) DeleteObject(void *);
W32(void *) CreateFontW(int, int, int, int, int, u32, u32, u32, u32, u32, u32, u32, u32, const u16 *);
// the screen, its modes and its monitor, a wait that messages end, bitmaps from memory, the process's memory (Strife, docs/strife.md)
W32(int) GetSystemMetrics(int); W32(int) EnumDisplaySettingsW(const u16 *, u32, void *); W32(int) EnumDisplaySettingsExW(const u16 *, u32, void *, u32); W32(int) ChangeDisplaySettingsW(void *, u32);
W32(int) EnumDisplayMonitors(void *, const s32 *, int (__stdcall *)(void *, void *, s32 *, s32), s32); W32(void *) MonitorFromWindow(void *, u32); W32(void *) MonitorFromPoint(s32, s32, u32); W32(int) GetMonitorInfoW(void *, void *);
W32(u32) MsgWaitForMultipleObjects(u32, void *const *, int, u32, u32); W32(void *) CreateEventA(void *, int, int, const char *); W32(int) CloseHandle(void *);
W32(u32) GetMessagePos(void); W32(int) GetCursorPos(s32 *); W32(u32) GetDoubleClickTime(void); W32(u32) MapVirtualKeyExW(u32, u32, void *);
W32(void *) CreateBitmap(int, int, u32, u32, const void *); W32(void *) CreateIconIndirect(void *); W32(int) K32GetProcessMemoryInfo(void *, void *, u32);
// whole path names, a version resource, modules by name
W32(u32) GetFullPathNameA(const char *, u32, char *, char **); W32(u32) GetFullPathNameW(const u16 *, u32, u16 *, u16 **);
W32(void *) CreateFileMappingA(void *, void *, u32, u32, u32, const char *); W32(void *) MapViewOfFile(void *, u32, u32, u32, u32); W32(int) SetEndOfFile(void *); W32(int) MoveFileA(const char *, const char *); W32(int) UnmapViewOfFile(const void *); W32(int) GetExitCodeThread(void *, u32 *);
W32(void *) CreateFileA(const char *, u32, u32, void *, u32, u32, void *); W32(int) DeleteFileA(const char *);
W32(u32) GetFileVersionInfoSizeA(const char *, u32 *); W32(int) GetFileVersionInfoA(const char *, u32, u32, void *); W32(int) VerQueryValueA(const void *, const char *, void **, u32 *);
W32(u32) GetModuleFileNameA(void *, char *, u32); W32(void *) LoadLibraryA(const char *); W32(void *) GetProcAddress(void *, const char *);
W32(u32) RegisterClipboardFormatA(const char *);
// XInput 1.3, DirectInput 8 and 7
W32(u32) XInputGetState(u32, void *); W32(u32) XInputSetState(u32, void *);
W32(s32) DirectInput8Create(void *, u32, const u8 *, void **, void *); W32(s32) DirectInputCreateA(void *, u32, void **, void *);
// the local and global heaps, the memory's state
W32(void *) LocalAlloc(u32, u32); W32(void *) LocalReAlloc(void *, u32, u32); W32(u32) LocalSize(void *); W32(void *) LocalFree(void *);
W32(void *) GlobalAlloc(u32, u32); W32(void *) GlobalReAlloc(void *, u32, u32); W32(void *) GlobalLock(void *); W32(int) GlobalUnlock(void *); W32(u32) GlobalSize(void *); W32(void *) GlobalFree(void *);
W32(int) GlobalMemoryStatusEx(void *);
W32(void *) VirtualAlloc(void *, u32, u32, u32); W32(int) VirtualFree(void *, u32, u32);
W32(void *) CreateThread(void *, u32, u32 (__stdcall *)(void *), void *, u32, u32 *); W32(u32) WaitForSingleObject(void *, u32);
W32(void *) OpenThread(u32, int, u32); W32(u32) GetCurrentThreadId(void); W32(u32) GetThreadId(void *); W32(int) CloseHandle(void *); W32(void) Sleep(u32);
// files (a 64-bit offset is two places among a 32-bit program's arguments)
W32(void *) CreateFileA(const char *, u32, u32, void *, u32, u32, void *); W32(int) ReadFile(void *, void *, u32, u32 *, void *); W32(int) DeleteFileA(const char *);
W32(int) SetFilePointerEx(void *, long long, long long *, u32); W32(int) GetFileSizeEx(void *, long long *);
// winmm
W32(u32) waveOutGetNumDevs(void); W32(u32) waveInGetNumDevs(void);
// registered waits, timer queues, event tracing's classic providers, a window station, two of msvcrt's (what Microsoft's
// concurrency runtime and libcurl ask for at a program's start: docs/super-meat-boy.md)
typedef void (__stdcall *WaitFn)(void *, u8);
W32(int) RegisterWaitForSingleObject(void **, void *, WaitFn, void *, u32, u32); W32(int) UnregisterWait(void *); W32(int) UnregisterWaitEx(void *, void *);
W32(void *) CreateTimerQueue(void); W32(int) CreateTimerQueueTimer(void **, void *, WaitFn, void *, u32, u32, u32); W32(int) ChangeTimerQueueTimer(void *, void *, u32, u32); W32(int) DeleteTimerQueue(void *); W32(int) DeleteTimerQueueEx(void *, void *); W32(int) DeleteTimerQueueTimer(void *, void *, void *);
W32(void *) CreateEventA(void *, int, int, const char *); W32(int) SetEvent(void *); W32(u32) SignalObjectAndWait(void *, void *, u32, int); W32(int) GetNumaHighestNodeNumber(u32 *);
W32(void *) CreateSemaphoreA(void *, s32, s32, const char *); W32(void *) CreateMutexA(void *, int, const char *);
W32(u32) RegisterTraceGuidsW(void *, void *, const void *, u32, void *, const u16 *, const u16 *, u64 *); W32(u32) UnregisterTraceGuids(u64); W32(u32) TraceEvent(u64, void *);
W32(void *) CreateWindowStationA(const char *, u32, u32, void *); W32(int) CloseWindowStation(void *);
// the Universal C runtime's start-up tables (cdecl)
typedef int (*InitE)(void); typedef void (*Fn)(void);
__declspec(dllimport) int _initterm_e(InitE *, InitE *); __declspec(dllimport) void _initterm(Fn *, Fn *);
__declspec(dllimport) int _initialize_onexit_table(void *); __declspec(dllimport) int _register_onexit_function(void *, int (*)(void)); __declspec(dllimport) int _execute_onexit_table(void *);
// GOG Galaxy's SDK: cdecl functions with C++ names; interfaces whose methods are thiscall
__declspec(dllimport) void GalaxyInit(const void *) __asm__("?Init@api@galaxy@@YAXABUInitOptions@12@@Z");
__declspec(dllimport) void GalaxyShutdown(void) __asm__("?Shutdown@api@galaxy@@YAXXZ");
__declspec(dllimport) void GalaxyProcessData(void) __asm__("?ProcessData@api@galaxy@@YAXXZ");
__declspec(dllimport) void *GalaxyUser(void) __asm__("?User@api@galaxy@@YAPAVIUser@12@XZ");
__declspec(dllimport) void *GalaxyFriends(void) __asm__("?Friends@api@galaxy@@YAPAVIFriends@12@XZ");
__declspec(dllimport) void *GalaxyStats(void) __asm__("?Stats@api@galaxy@@YAPAVIStats@12@XZ");
__declspec(dllimport) void *GalaxyApps(void) __asm__("?Apps@api@galaxy@@YAPAVIApps@12@XZ");
__declspec(dllimport) void *GalaxyListenerRegistrar(void) __asm__("?ListenerRegistrar@api@galaxy@@YAPAVIListenerRegistrar@12@XZ");

static void out(const char *s) { u32 n = 0, w; while (s[n]) n++; WriteFile(GetStdHandle((u32)-11), s, n, &w, 0); }
static char buf[1024];
#define P(...) do { sprintf(buf, __VA_ARGS__); out(buf); } while (0)
static char nb[4][300];
static const char *narrow(const u16 *w) { static int k; char *b = nb[k++ & 3]; int i = 0; for (; w[i] && i < 299; i++) b[i] = (char)w[i]; b[i] = 0; return b; }
static void zero(void *p, u32 n) { volatile u8 *b = p; while (n--) *b++ = 0; }

static void version(void) {
  struct { u32 size, major, minor, build, platform; char sp[128]; u16 spmajor, spminor, suite; u8 product, reserved; } a;
  struct { u32 size, major, minor, build, platform; u16 sp[128]; u16 spmajor, spminor, suite; u8 product, reserved; } w;
  zero(&a, sizeof a); a.size = 156; int ok = GetVersionExA(&a);
  P("GetVersionExA(156) %d: %u.%u.%u platform %u \"%s\" sp %u.%u product %u\n", ok, a.major, a.minor, a.build, a.platform, a.sp, a.spmajor, a.spminor, a.product);
  zero(&a, sizeof a); a.size = 148; a.spmajor = 0x7777; ok = GetVersionExA(&a);
  P("GetVersionExA(148) %d: %u.%u.%u, after the structure 0x%x\n", ok, a.major, a.minor, a.build, a.spmajor);
  zero(&a, sizeof a); a.size = 100; SetLastError(0); ok = GetVersionExA(&a); P("GetVersionExA(100) %d error %u\n", ok, GetLastError());
  zero(&w, sizeof w); w.size = 284; ok = GetVersionExW(&w);
  P("GetVersionExW(284) %d: %u.%u.%u platform %u \"%s\" sp %u.%u\n", ok, w.major, w.minor, w.build, w.platform, narrow(w.sp), w.spmajor, w.spminor);
  u32 v = GetVersion(); P("GetVersion: %u.%u build %u\n", v & 0xFF, v >> 8 & 0xFF, v >> 16);
  // at least this version (major, minor, service pack major: VER_GREATER_EQUAL 3), as VersionHelpers.h asks
  u64 m = VerSetConditionMask(VerSetConditionMask(VerSetConditionMask(0, 2, 3), 1, 3), 0x20, 3);
  P("VerSetConditionMask: a mask %d\n", m != 0);
  static const struct { u32 major, minor; u16 sp; const char *name; } at[] = {{5, 1, 0, "XP"}, {5, 1, 3, "XP SP3"}, {6, 0, 0, "Vista"}, {6, 1, 0, "7"}, {6, 1, 1, "7 SP1"}, {6, 2, 0, "8"}, {10, 0, 0, "10"}};
  for (u32 i = 0; i < sizeof at / sizeof at[0]; i++) {
    zero(&w, sizeof w); w.size = 284; w.major = at[i].major; w.minor = at[i].minor; w.spmajor = at[i].sp; SetLastError(0);
    ok = VerifyVersionInfoW(&w, 2 | 1 | 0x20, m); P("at least Windows %s: %d error %u\n", at[i].name, ok, ok ? 0 : GetLastError());
  }
  // the A form, its service pack 128 bytes nearer: the same seven answers, and a service pack the system does not have
  P("VerifyVersionInfoA, the same:");
  for (u32 i = 0; i <= sizeof at / sizeof at[0]; i++) {
    int more = i == sizeof at / sizeof at[0];
    zero(&a, sizeof a); a.size = 156; a.major = more ? v & 0xFF : at[i].major; a.minor = more ? v >> 8 & 0xFF : at[i].minor; a.spmajor = more ? 9 : at[i].sp; SetLastError(0);
    ok = VerifyVersionInfoA(&a, 2 | 1 | 0x20, m); if (more) P("; its own version with service pack 9: %d error %u\n", ok, ok ? 0 : GetLastError()); else P(" %d", ok);
  }
  zero(&w, sizeof w); w.size = 284; w.platform = 2; w.product = 1;   // VER_PLATFORMID 8 and VER_PRODUCT_TYPE 0x80, equal: an NT workstation
  P("an NT workstation: %d\n", VerifyVersionInfoW(&w, 8 | 0x80, VerSetConditionMask(VerSetConditionMask(0, 8, 1), 0x80, 1)));
  // the processors the system reports: the recipe's cpu.processors (one when it says nothing), in each function's own form
  u32 si[9]; zero(si, sizeof si); GetSystemInfo(si);   // SYSTEM_INFO: dwActiveProcessorMask at 16, dwNumberOfProcessors at 20
  u32 pm = 0, sm = 0; int got = GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
  u32 was = SetThreadAffinityMask(GetCurrentThread(), 1), none = SetThreadAffinityMask(GetCurrentThread(), 0x80000000u);
  P("processors: GetSystemInfo %u with mask 0x%x, GetProcessAffinityMask %d 0x%x 0x%x, GetActiveProcessorCount %u, a thread's mask was 0x%x, and one with no processor is refused: %d\n",
    si[5], si[4], got, pm, sm, GetActiveProcessorCount(0xFFFF), was, none == 0);
}

static void strings(void) {
  P("lstrlenA %d %d %d, lstrlenW %d %d\n", lstrlenA("rapture"), lstrlenA(""), lstrlenA(0), lstrlenW(L"big daddy"), lstrlenW(0));
  // Windows Sockets by ordinal, as wsock32 numbers them (Prey's network start-up): no services database here
  { u8 wsa[400]; int up = WSAStartup(0x0101, wsa); void *serv = getservbyname("pisco-no-such-service", "udp"); int e = WSAGetLastError();
    WSASetLastError(10050); P("wsock32 WSAStartup %d, getservbyname of none %d error %d, WSASetLastError %d\n", up, serv == 0, e, WSAGetLastError()); WSACleanup(); }
  { u32 size = 0, none = GetAdaptersInfo(0, 0), routes = GetIpForwardTable(0, 0, 0); P("GetAdaptersInfo with no size %u, GetIpForwardTable %u; with one, no adapter: %u\n", none, routes, GetAdaptersInfo(0, &size)); }
  u64 mine = 0, total = 0, avail = 0, w[3] = {0, 0, 0}; int asked = GetDiskFreeSpaceExA("C:\\", &mine, &total, &avail);
  P("GetDiskFreeSpaceExA %d, some of it free %d", asked, avail > 0 && avail <= total && mine <= avail);
  asked = GetDiskFreeSpaceExW(L"C:\\", &w[0], &w[1], &w[2]); P("; GetDiskFreeSpaceExW %d\n", asked && w[0] <= w[1]);
  char two[32]; char *copied = lstrcpyA(two, "big"); P("lstrcpyA %s %d", two, copied == two); copied = lstrcatA(two, " daddy"); P(", lstrcatA %s %d\n", two, copied == two);
  static const char *pairs[][2] = {{"a", "a"}, {"a", "b"}, {"b", "a"}, {"a", "A"}, {"A", "a"}, {"a", "B"}, {"B", "a"}, {"abc", "abd"}, {"abc", "ab"}, {"", "a"}, {"Adam", "adam"}, {"adam", "Atlas"}, {"10", "9"}};
  char *o = buf; o += sprintf(o, "lstrcmpA");
  for (u32 i = 0; i < sizeof pairs / sizeof pairs[0]; i++) o += sprintf(o, " %s:%s=%d", pairs[i][0], pairs[i][1], lstrcmpA(pairs[i][0], pairs[i][1]));
  sprintf(o, "\n"); out(buf);
  P("lstrcmpW %d %d %d %d\n", lstrcmpW(L"plasmid", L"plasmid"), lstrcmpW(L"plasmid", L"Plasmid"), lstrcmpW(L"Plasmid", L"plasmid"), lstrcmpW(L"eve", L"Adam"));
  u16 a = GlobalAddAtomW(L"BioshockViewport"), b = GlobalAddAtomA("bioshockVIEWPORT"), d = GlobalAddAtomW(L"Other");
  P("atoms: the same name twice %d, another differs %d, in the string range %d, an integer atom %u\n", a == b, a != d, a >= 0xC000, GlobalAddAtomW((const u16 *)42));
  P("GlobalDeleteAtom %u %u %u, then gone: %d\n", GlobalDeleteAtom(a), GlobalDeleteAtom(b), GlobalDeleteAtom(d), GlobalDeleteAtom(a) == a);
  s32 n = 40; s32 before = InterlockedExchangeAdd(&n, 2); P("InterlockedExchangeAdd: %d then %d\n", before, n);
  P("GetSystemDefaultLangID 0x%04x\n", GetSystemDefaultLangID());
}

static void times_and_names(void) {
  static const u16 st[][8] = {{1601, 1, 1, 1, 0, 0, 0, 0}, {1970, 1, 4, 1, 0, 0, 0, 0}, {2016, 9, 4, 15, 12, 30, 45, 500}, {2000, 2, 2, 29, 23, 59, 59, 999}, {2001, 2, 4, 29, 0, 0, 0, 0}, {2016, 13, 0, 1, 0, 0, 0, 0}};
  for (u32 i = 0; i < 6; i++) { u64 ft = 0; SetLastError(0); int ok = SystemTimeToFileTime(st[i], &ft); P("SystemTimeToFileTime %u-%02u-%02u: %d 0x%08x%08x error %u\n", st[i][0], st[i][1], st[i][3], ok, (u32)(ft >> 32), (u32)ft, GetLastError()); }
  u64 l = 0x01D20F5E12345678ull, u = 0; LocalFileTimeToFileTime(&l, &u); P("LocalFileTimeToFileTime (the zone is UTC): %d\n", u == l);
  char a[64]; u16 w[64]; u32 n = 64;
  int ok = GetComputerNameA(a, &n); P("GetComputerNameA %d \"%s\" %u\n", ok, a, n);
  n = 64; ok = GetComputerNameW(w, &n); P("GetComputerNameW %d \"%s\" %u\n", ok, narrow(w), n);
  n = 3; SetLastError(0); ok = GetComputerNameA(a, &n); P("GetComputerNameA in 3 bytes: %d, needs %u, error %u\n", ok, n, GetLastError());
  n = 64; ok = GetUserNameW(w, &n); P("GetUserNameW %d \"%s\" %u\n", ok, narrow(w), n);
  n = 2; SetLastError(0); ok = GetUserNameW(w, &n); P("GetUserNameW in 2 characters: %d, needs %u, error %u\n", ok, n, GetLastError());
  u32 r = GetSystemDirectoryW(w, 64); P("GetSystemDirectoryW %u \"%s\"\n", r, narrow(w));
  r = GetWindowsDirectoryW(w, 64); P("GetWindowsDirectoryW %u \"%s\", in 4 characters %u\n", r, narrow(w), GetWindowsDirectoryW(w, 4));
  static const struct { int id; const char *name; } f[] = {{0x1A, "APPDATA"}, {0x1C, "LOCAL_APPDATA"}, {0x05, "PERSONAL"}, {0x23, "COMMON_APPDATA"}, {0x28, "PROFILE"}, {0x7F, "(none)"}};
  for (u32 i = 0; i < 6; i++) { u16 p[260]; s32 hr = SHGetFolderPathW(0, f[i].id, 0, 0, p); P("SHGetFolderPathW %s: 0x%08x \"%s\"\n", f[i].name, (u32)hr, narrow(p)); }
  char p[260]; s32 hr = SHGetFolderPathA(0, 0x1A, 0, 0, p); P("SHGetFolderPathA APPDATA: 0x%08x, there: %d\n", (u32)hr, GetFileAttributesA(p) == 0x10);
  u32 data[9]; ok = GetFileAttributesExA(p, 0, data); P("GetFileAttributesExA of it: %d, a folder %d\n", ok, data[0] == 0x10);
  SetLastError(0); ok = GetFileAttributesExA("C:\\no such file", 0, data); P("GetFileAttributesExA of nothing: %d error %u\n", ok, GetLastError());
  u8 fd[320]; void *h = FindFirstFileExA("C:\\Documents and Settings\\player\\Applic*", 0, fd, 0, 0, 0); P("FindFirstFileExA finds it by a pattern: %d, a folder %d\n", h != (void *)-1, h != (void *)-1 && (*(u32 *)fd & 0x10) != 0); if (h != (void *)-1) FindClose(h);
  // the folder the program is in, looked for by its name (Thief Gold does for each folder of its resource path)
  char own[260]; u32 cut = GetModuleFileNameA(0, own, 260); while (cut && own[cut] != '\\') cut--; own[cut] = 0;
  h = FindFirstFileExA(own, 0, fd, 0, 0, 0); P("FindFirstFileExA finds the program's own folder: %d, a folder %d\n", h != (void *)-1, h != (void *)-1 && (*(u32 *)fd & 0x10) != 0); if (h != (void *)-1) FindClose(h);
  P("GetDriveTypeW C: %u\n", GetDriveTypeW(L"C:\\"));
  u8 g[16], g2[16]; hr = CLSIDFromString(L"{BF798031-483A-4DA2-AA99-5D64ED369700}", g);
  P("CLSIDFromString 0x%08x: %02x%02x%02x%02x %02x%02x %02x%02x %02x%02x...%02x\n", (u32)hr, g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7], g[8], g[9], g[15]);
  P("CLSIDFromString of a word: 0x%08x\n", (u32)CLSIDFromString(L"Rapture", g));
  CoCreateGuid(g); CoCreateGuid(g2); int same = 1; for (int i = 0; i < 16; i++) if (g[i] != g2[i]) same = 0;
  P("CoCreateGuid: version %u, variant %u, two differ %d\n", g[7] >> 4, g[8] >> 6, !same);
  P("waveOutGetNumDevs %u, waveInGetNumDevs %u\n", waveOutGetNumDevs(), waveInGetNumDevs());
}

// ---- whole path names. The program's folder is C:\title, the current one. The last lines ask that a name and its
// whole form are one file, also a name that leaves the folder: Windows has that file above it, the runtime in it ----
static void paths(void) {
  static const char *const names[] = {"", " ", ".", "...", "a.txt", ".\\a.txt", "a\\", "a\\.", "a\\.\\", "a\\..\\b", "a. .", "a\\b .txt. ", "C:.", "C:", "C:a.txt", "C:/x//y/", "C:\\x\\..\\y", "C:\\..\\z", "\\x"};
  char full[300], *part;
  for (u32 i = 0; i < sizeof names / sizeof names[0]; i++) {
    part = full; full[0] = 0; u32 n = GetFullPathNameA(names[i], 300, full, &part);
    P("GetFullPathNameA \"%s\": %u \"%s\", the last name %s\n", names[i], n, full, !n ? "not said" : part ? part : "none");
  }
  struct { u16 *part; u32 after; } s = {0, 0x7777}; u16 w[64]; u32 n = GetFullPathNameW(L"a\\b.txt", 64, w, &s.part);
  P("GetFullPathNameW: %u \"%s\", the last name \"%s\", after its pointer 0x%x\n", n, narrow(w), narrow(s.part), s.after);
  static const char *const files[] = {"pisco-1.tmp", "..\\pisco-2.tmp", "..\\..\\pisco-3.tmp", "C:pisco-4.tmp", "C:\\title\\..\\pisco-5.tmp", "pisco-6.tmp. "};
  for (u32 i = 0; i < sizeof files / sizeof files[0]; i++) {
    void *h = CreateFileA(files[i], 0x40000000, 0, 0, 2, 0x80, 0); int made = h != (void *)-1; if (made) CloseHandle(h);   // GENERIC_WRITE, CREATE_ALWAYS
    GetFullPathNameA(files[i], 300, full, 0); int there = GetFileAttributesA(full) != 0xFFFFFFFFu, gone = DeleteFileA(full);
    P("\"%s\": made %d, there by its whole name %d, deleted by it %d, then gone %d\n", files[i], made, there, gone, GetFileAttributesA(files[i]) == 0xFFFFFFFFu);
  }
}

// ---- version.dll's ANSI functions on the program's own resource (win32api.rc) ----
static void resource(void) {
  static u8 block[4096]; char self[300]; GetModuleFileNameA(0, self, 300);
  u32 handle = 7, size = GetFileVersionInfoSizeA(self, &handle), n = 0; int ok = size && size <= sizeof block && GetFileVersionInfoA(self, 0, size, block);
  P("GetFileVersionInfoSizeA of its exe: some %d, the handle %u; GetFileVersionInfoA %d\n", size > 0, handle, ok);
  if (!ok) return;
  u32 *f = 0; ok = VerQueryValueA(block, "\\", (void **)&f, &n); P("VerQueryValueA \\: %d, %u bytes, file version %u.%u.%u.%u\n", ok, n, f ? f[2] >> 16 : 0, f ? f[2] & 0xFFFF : 0, f ? f[3] >> 16 : 0, f ? f[3] & 0xFFFF : 0);
  static const char *const names[] = {"\\StringFileInfo\\040904b0\\ProductName", "\\StringFileInfo\\040904b0\\CompanyName", "\\StringFileInfo\\040904b0\\Comments"};
  for (u32 i = 0; i < 3; i++) { char *v = 0; n = 7; ok = VerQueryValueA(block, names[i], (void **)&v, &n); P("VerQueryValueA %s: %d, \"%s\", %u characters\n", names[i], ok, v ? v : "", n); }
  SetLastError(0); size = GetFileVersionInfoSizeA("C:\\no such file.dll", &handle); P("GetFileVersionInfoSizeA of nothing: %u error %u\n", size, GetLastError());
}

static u32 seen[16], seen_n, user_message;
static s32 __stdcall proc(void *hwnd, u32 msg, u32 wp, s32 lp) {
  if (seen_n < 16 && (msg == 0x81 || msg == 1 || msg == 0x400 || msg == user_message || msg == 0x0A)) seen[seen_n++] = msg;
  if (msg == 0x400) return (s32)(wp + (u32)lp);
  return DefWindowProcW(hwnd, msg, wp, lp);
}
static void windows(void) {
  WndClassExW k, got; zero(&k, sizeof k); k.size = sizeof k; k.style = 3; k.proc = proc; k.wnd_extra = 8; k.name = L"Win32ApiWindow"; k.instance = (void *)0x400000;
  u16 atom = RegisterClassExW(&k); SetLastError(0);
  u16 again = RegisterClassExW(&k); P("RegisterClassExW: an atom %d, again %u error %u\n", atom >= 0xC000, again, GetLastError());
  zero(&got, sizeof got); got.size = sizeof got;
  int ok = GetClassInfoExW((void *)0x400000, L"win32apiwindow", &got); P("GetClassInfoExW: %d style %u, our procedure %d, extra %d\n", ok != 0, got.style, got.proc == proc, got.wnd_extra);
  SetLastError(0); ok = GetClassInfoExW(0, L"NoSuchClass", &got); P("GetClassInfoExW of no class: %d error %u\n", ok, GetLastError());
  SetLastError(0); void *none = CreateWindowExW(0, L"NoSuchClass", L"x", 0, 0, 0, 10, 10, 0, 0, 0, 0); P("CreateWindowExW of no class: %d error %u\n", none != 0, GetLastError());
  void *w = CreateWindowExW(0, L"Win32ApiWindow", L"Welcome to Rapture", 0x00CF0000, 100, 50, 640, 480, 0, 0, (void *)0x400000, 0);
  P("CreateWindowExW: %d, Unicode %d, saw WM_NCCREATE then WM_CREATE: %d\n", w != 0, IsWindowUnicode(w), seen_n == 2 && seen[0] == 0x81 && seen[1] == 1);
  u16 title[64]; int n = GetWindowTextW(w, title, 64); P("GetWindowTextW %d \"%s\"\n", n, narrow(title));
  SetWindowTextW(w, L"Would you kindly"); n = GetWindowTextW(w, title, 6); P("after SetWindowTextW, in 6 characters: %d \"%s\"\n", n, narrow(title));
  P("FindWindowExW by class %d, by title %d, by another title %d; FindWindowExA by class %d; after it %d\n", FindWindowExW(0, 0, L"Win32ApiWindow", 0) == w, FindWindowExW(0, 0, 0, L"Would you kindly") == w,
    FindWindowExW(0, 0, 0, L"A man chooses") != 0, FindWindowExA(0, 0, "WIN32APIWINDOW", 0) == w, FindWindowExW(0, w, L"Win32ApiWindow", 0) != 0);
  P("SetPropW %d %d, GetPropW %u %u, GetPropA %u, none %u\n", SetPropW(w, L"Depth", (void *)20000), SetPropW(w, (const u16 *)0xC123, (void *)7), (u32)GetPropW(w, L"depth"), (u32)GetPropW(w, (const u16 *)0xC123), (u32)GetPropA(w, "Depth"), (u32)GetPropW(w, L"Height"));
  P("RemovePropW %u, then %u\n", (u32)RemovePropW(w, L"Depth"), (u32)GetPropW(w, L"Depth"));
  P("GetClassLongW: style %u, extra %u, atom %d, procedure %d\n", GetClassLongW(w, -26), GetClassLongW(w, -18), GetClassLongW(w, -32) == atom, GetClassLongW(w, -24) == (u32)proc);
  u32 old = SetClassLongW(w, -12, 0x10011); P("SetClassLongW cursor: was %u, is 0x%x\n", old, GetClassLongW(w, -12));
  s32 o0 = SetWindowLongW(w, 0, 1234), o4 = SetWindowLongW(w, 4, -5); SetLastError(0); s32 o8 = SetWindowLongW(w, 8, 1); u32 e8 = GetLastError();
  P("window extra bytes: were %d %d, are %d %d; past them %d error %u\n", o0, o4, GetWindowLongW(w, 0), GetWindowLongW(w, 4), o8, e8);
  SetWindowLongW(w, -21, 0x5EA); P("GWL_USERDATA 0x%x, GWL_STYLE 0x%08x\n", (u32)GetWindowLongW(w, -21), (u32)GetWindowLongW(w, -16));
  u32 ma = RegisterWindowMessageW(L"WM_BIOSHOCK_TEST"), mb = RegisterWindowMessageA("wm_bioshock_test"), mc = RegisterWindowMessageW(L"WM_ANOTHER");
  P("RegisterWindowMessage: in the registered range %d, the same name the same %d, another differs %d\n", ma >= 0xC000 && ma <= 0xFFFF, ma == mb, mc != ma);
  // clipboard formats have their numbers from the same table; names of any length to 255, and more of them than MFC has
  { char name[300]; for (u32 i = 0; i < 299; i++) name[i] = 'n'; name[299] = 0; SetLastError(0); u32 longer = RegisterWindowMessageA(name), le = GetLastError();
    name[200] = 0; u32 whole = RegisterClipboardFormatA(name); name[199] = 'x'; u32 other = RegisterClipboardFormatA(name); name[199] = 'n'; SetLastError(0); u32 empty = RegisterClipboardFormatA(""), ee = GetLastError();
    P("RegisterClipboardFormatA: a message's name has the message's number %d; 200 characters, again the same %d, another end differs %d; none %u error %u, 299 %u error %u\n",
      RegisterClipboardFormatA("wm_bioshock_test") == ma, whole && RegisterWindowMessageA(name) == whole, other != whole, empty, ee, longer, le);
    static u32 many[100]; int differ = 1; for (u32 i = 0; i < 100; i++) { sprintf(name, "PISCO format %u", i); many[i] = RegisterClipboardFormatA(name); for (u32 j = 0; j < i; j++) differ &= many[j] != many[i]; differ &= many[i] >= 0xC000; }
    P("100 more names: each its own number %d\n", differ); }
  user_message = ma; seen_n = 0;
  P("SendMessageW %d\n", SendMessageW(w, 0x400, 40, 2));
  u32 res = 0; ok = SendMessageTimeoutW(w, 0x400, 1, 2, 2, 1000, &res); P("SendMessageTimeoutW %d result %u\n", ok, res);
  ok = PostMessageW(w, ma, 11, 22); Msg m; zero(&m, sizeof m);
  int got_one = PeekMessageW(&m, w, ma, ma, 1); P("PostMessageW %d, PeekMessageW %d: our message %d, %u %d\n", ok, got_one, m.message == ma, m.wparam, m.lparam);
  DispatchMessageW(&m); P("the procedure saw %u messages, the last ours: %d; nothing more: %d\n", seen_n, seen_n == 3 && seen[2] == ma, PeekMessageW(&m, w, ma, ma, 1) == 0);
  SetLastError(0); ok = PostMessageW((void *)0x12345, 0x400, 0, 0); P("PostMessageW to no window: %d error %u\n", ok, GetLastError());
  s32 pt[2] = {10, 20}; ClientToScreen(w, pt); s32 sx = pt[0], sy = pt[1]; ScreenToClient(w, pt);
  P("ClientToScreen moves a point by the frame: %d; and back: %d,%d\n", sx > 110 && sy > 70, pt[0], pt[1]);
  s32 two[4] = {0, 0, 5, 5}; int d = MapWindowPoints(w, 0, two, 2); P("MapWindowPoints to the screen: the same distance %d, both points %d\n", (d & 0xFFFF) == sx - 10 && (d >> 16 & 0xFFFF) == sy - 20, two[2] - two[0] == 5 && two[0] == sx - 10);
  P("GetParent %u, IsWindowEnabled %d, EnableWindow(0) %d, then %d, EnableWindow(1) %d\n", (u32)GetParent(w), IsWindowEnabled(w), EnableWindow(w, 0), IsWindowEnabled(w), EnableWindow(w, 1) != 0);
  s32 r[4]; P("before it is shown, GetUpdateRect %d", GetUpdateRect(w, r, 0)); ShowWindow(w, 5);
  ok = GetUpdateRect(w, r, 0); u8 ps[64]; void *dc = BeginPaint(w, ps); s32 *pr = (s32 *)(ps + 8);
  P("; shown %d (%d,%d); BeginPaint a DC %d, to paint %d,%d; after EndPaint %d\n", ok, r[2], r[3], dc != 0 && *(void **)ps == dc, pr[2], pr[3], (EndPaint(w, ps), GetUpdateRect(w, r, 0)));
  P("GetFocus is it: %d; SetActiveWindow gives the one before: %d\n", GetFocus() == w, SetActiveWindow(w) == w);
  P("GetSysColor: window 0x%06x, window text 0x%06x, button face 0x%06x, past the last %u; a brush %d, the same again %d\n", GetSysColor(5), GetSysColor(8), GetSysColor(15), GetSysColor(99), GetSysColorBrush(5) != 0, GetSysColorBrush(5) == GetSysColorBrush(5));
  s32 area[4] = {-1, -1, -1, -1}; u32 lines = 0; SystemParametersInfoW(0x30, 0, area, 0); SystemParametersInfoW(0x68, 0, &lines, 0);
  P("SystemParametersInfoW: the work area starts at %d,%d and is the screen %d; %u lines a wheel notch\n", area[0], area[1], area[2] >= 640 && area[3] >= 480, lines);
  SetLastError(0); void *dlg = CreateDialogParamA((void *)0x400000, (const char *)119, 0, 0, 0); P("CreateDialogParamA: %u error %u\n", (u32)dlg, GetLastError());
  InitCommonControls(); u32 tme[4] = {16, 2, (u32)w, 0}; P("_TrackMouseEvent %d\n", _TrackMouseEvent(tme));
  SetLastError(0); int menu = SetMenu(w, (void *)0x1234); u32 menu_error = GetLastError();
  P("GetMenu: %u; SetMenu to none %d, to a handle that is no menu %d error %u\n", (u32)GetMenu(w), SetMenu(w, 0), menu, menu_error);
  P("DestroyWindow %d, then FindWindowExW %u\n", DestroyWindow(w), (u32)FindWindowExW(0, 0, L"Win32ApiWindow", 0));
}

static void bitmaps(void) {
  // a 3x2 8-bit DIB, bottom-up, with a 4-colour table: rows are padded to 4 bytes
  struct { u32 size; s32 w, h; u16 planes, bpp; u32 comp, image, xppm, yppm, used, important; u32 pal[4]; } bi;
  zero(&bi, sizeof bi); bi.size = 40; bi.w = 3; bi.h = 2; bi.planes = 1; bi.bpp = 8; bi.pal[1] = 0xFF0000; bi.pal[2] = 0x00FF00; bi.pal[3] = 0x0000FF;
  static const u8 bits[8] = {1, 2, 3, 0, 3, 2, 1, 0};
  void *b = CreateDIBitmap(0, &bi, 4, bits, &bi, 0);
  struct { s32 type, w, h, pitch; u16 planes, bpp; void *bits; } bm; zero(&bm, sizeof bm);
  int n = GetObjectA(b, sizeof bm, &bm); P("CreateDIBitmap: %d; GetObject %d: %dx%d, %u bits a pixel\n", b != 0, n, bm.w, bm.h, bm.bpp);
  bi.comp = 1; P("CreateDIBitmap of an RLE DIB: %u\n", (u32)CreateDIBitmap(0, &bi, 4, bits, &bi, 0));
  P("DeleteObject %d\n", DeleteObject(b));
  void *f = CreateFontW(-13, 0, 0, 0, 700, 0, 0, 0, 0, 0, 0, 0, 0, L"Tahoma"); u8 lf[60]; zero(lf, 60);
  n = GetObjectA(f, 60, lf); P("CreateFontW: %d; GetObject %d: height %d weight %d face \"%s\"\n", f != 0, n, *(s32 *)lf, *(s32 *)(lf + 16), (char *)lf + 28); DeleteObject(f);
}

// the window station, a window's children and PatBlt (Strife's OpenSSL and engine, docs/strife.md)
W32(void *) GetProcessWindowStation(void); W32(int) GetUserObjectInformationW(void *, int, void *, u32, u32 *); W32(int) EnumChildWindows(void *, int (__stdcall *)(void *, s32), s32);
W32(void *) CreateCompatibleDC(void *); W32(void *) SelectObject(void *, void *); W32(void *) CreateDIBSection(void *, const void *, u32, void **, void *, u32); W32(int) PatBlt(void *, int, int, int, int, u32); W32(int) DeleteDC(void *); W32(void *) CreateSolidBrush(u32);
static int children_seen; static void *child_last;
static int __stdcall on_child(void *w, s32 stop) { children_seen++; child_last = w; return !stop; }
static void station(void) {
  void *ws = GetProcessWindowStation(); u16 name[32]; u32 need = 0, flags[3] = {9, 9, 9}; int ok = GetUserObjectInformationW(ws, 2, name, sizeof name, &need); P("GetUserObjectInformationW, the station: %d \"%s\" %u bytes", ok, narrow(name), need);
  ok = GetUserObjectInformationW(ws, 1, flags, sizeof flags, &need); P("; its flags: %d, visible %u, %u bytes", ok, flags[2], need); SetLastError(0); ok = GetUserObjectInformationW(ws, 2, name, 4, &need); P("; in 4 bytes: %d error %u\n", ok, GetLastError());
  WndClassExW k; zero(&k, sizeof k); k.size = sizeof k; k.proc = DefWindowProcW; k.name = L"Win32ApiChild"; k.instance = (void *)0x400000; RegisterClassExW(&k);
  void *top = CreateWindowExW(0, L"Win32ApiChild", L"top", 0x80000000, 0, 0, 90, 90, 0, 0, 0, 0), *a = CreateWindowExW(0, L"Win32ApiChild", L"a", 0x40000000, 0, 0, 40, 40, top, 0, 0, 0), *b = CreateWindowExW(0, L"Win32ApiChild", L"b", 0x40000000, 0, 0, 9, 9, a, 0, 0, 0);
  EnumChildWindows(top, on_child, 0); P("EnumChildWindows: %d children, the last is the inner one %d", children_seen, child_last == b); children_seen = 0; EnumChildWindows(top, on_child, 1); P("; stopped at the first: %d", children_seen); children_seen = 0; EnumChildWindows(b, on_child, 0); P("; of one with none: %d\n", children_seen); DestroyWindow(top);
  struct { u32 size; s32 w, h; u16 planes, bpp; u32 rest[6]; } bi; zero(&bi, sizeof bi); bi.size = 40; bi.w = 4; bi.h = -2; bi.planes = 1; bi.bpp = 32; u32 *px = 0;
  void *dc = CreateCompatibleDC(0), *bmp = CreateDIBSection(0, &bi, 0, (void **)&px, 0, 0), *old = SelectObject(dc, bmp), *red = CreateSolidBrush(0xFF), *was = SelectObject(dc, red);
  ok = PatBlt(dc, 0, 0, 4, 2, 0xFF0062); P("PatBlt: white %d %x", ok, px[7] & 0xFFFFFF); ok = PatBlt(dc, 1, 0, 2, 1, 0xF00021); P(", the brush %d %x beside %x", ok, px[1] & 0xFFFFFF, px[3] & 0xFFFFFF); ok = PatBlt(dc, 3, 1, -1, -1, 0x42); P(", black from the corner back %d %x beside %x\n", ok, px[7] & 0xFFFFFF, px[6] & 0xFFFFFF);
  SelectObject(dc, was); SelectObject(dc, old); DeleteDC(dc); DeleteObject(bmp); DeleteObject(red);
}

// how much memory the video adapter has, as id Tech 4 asks at its first start
W32(s32) CoInitialize(void *); W32(void) CoUninitialize(void); W32(s32) CoCreateInstance(const void *, void *, u32, const void *, void **);
W32(s32) CoSetProxyBlanket(void *, u32, u32, u16 *, u32, u32, void *, u32); W32(u16 *) SysAllocString(const u16 *); W32(void) SysFreeString(u16 *); W32(s32) VariantClear(void *);
static void video_memory(void) {
  static const u8 clsid[16] = {0x11, 0xF8, 0x90, 0x45, 0x3A, 0x1D, 0xD0, 0x11, 0x89, 0x1F, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24};
  static const u8 iid[16] = {0x87, 0xA6, 0x12, 0xDC, 0x7F, 0x73, 0xCF, 0x11, 0x88, 0x4D, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24};
  typedef u32 (__stdcall *Rel)(void *); typedef s32 (__stdcall *Connect)(void *, u16 *, u16 *, u16 *, u16 *, s32, u16 *, void *, void **);
  typedef s32 (__stdcall *Enum)(void *, u16 *, s32, void *, void **); typedef s32 (__stdcall *Next)(void *, s32, u32, void **, u32 *);
  typedef s32 (__stdcall *Get)(void *, const u16 *, s32, void *, s32 *, s32 *);
#define VT(o, n) ((*(void ***)(o))[n])
  void *loc = 0, *srv = 0, *list = 0, *card = 0, *more = 0; u32 n = 9; struct { u16 vt, pad[3]; s32 v, high; } v; zero(&v, sizeof v);
  CoInitialize(0);
  s32 a = CoCreateInstance(clsid, 0, 5, iid, &loc); P("WMI's locator: 0x%08x\n", a); if (!loc) return;
  u16 *ns = SysAllocString(L"\\\\.\\root\\CIMV2"), *cls = SysAllocString(L"Win32_VideoController"), *no = SysAllocString(L"Win32_NoSuchClass");
  a = ((Connect)VT(loc, 3))(loc, ns, 0, 0, 0, 0, 0, 0, &srv); P("ConnectServer: 0x%08x", a); if (!srv) return;
  P(", CoSetProxyBlanket 0x%08x\n", CoSetProxyBlanket(srv, 10, 0, 0, 3, 3, 0, 0));
  a = ((Enum)VT(srv, 18))(srv, cls, 1, 0, &list); P("CreateInstanceEnum(Win32_VideoController): 0x%08x", a); if (!list) return;
  a = ((Next)VT(list, 4))(list, 10000, 1, &card, &n); P(", Next 0x%08x, %u\n", a, n); if (!card) return;
  a = ((Get)VT(card, 4))(card, L"AdapterRAM", 0, &v, 0, 0); P("AdapterRAM: 0x%08x, VT_I4 %d, over 64 MB %d\n", a, v.vt == 3, v.v >> 20 > 64); VariantClear(&v);
  a = ((Get)VT(card, 4))(card, L"NoSuchProperty", 0, &v, 0, 0); P("a property it has not: 0x%08x", a);
  a = ((Next)VT(list, 4))(list, 10000, 1, &more, &n); P("; the next adapter: 0x%08x, %u", a, n);
  a = ((Enum)VT(srv, 18))(srv, no, 1, 0, &more); P("; a class there is not: 0x%08x\n", a);
  u32 left = ((Rel)VT(card, 2))(card); left += ((Rel)VT(list, 2))(list); left += ((Rel)VT(srv, 2))(srv); left += ((Rel)VT(loc, 2))(loc); P("references left: %u\n", left);
  SysFreeString(ns); SysFreeString(cls); SysFreeString(no); CoUninitialize();
}

// EnumDevices (slot 4 of every DirectInput interface): type, callback, context, flags. DIDEVICEINSTANCEA/W: size, the
// instance's GUID, the product's, type, the two names
static u32 listed, stop_after; static char names9[128];
static s32 __stdcall each_device(const u8 *d, void *wide) {
  char n[16]; u32 i = 0; for (; i < 15 && d[40 + i * (wide ? 2 : 1)]; i++) n[i] = (char)d[40 + i * (wide ? 2 : 1)];
  n[i] = 0; u32 type = *(const u32 *)(d + 36); listed++;
  sprintf(names9 + lstrlenA(names9), " %s %x,", n, type & 0xFF); return listed != stop_after;
}
static void devices(const char *what, void *di, u32 type, int wide, u32 flags, u32 stop) {
  typedef s32 (__stdcall *Enum)(void *, u32, void *, void *, u32); listed = 0; stop_after = stop; names9[0] = 0;
  s32 hr = ((Enum)(*(void ***)di)[4])(di, type, each_device, wide ? (void *)1 : 0, flags); P("EnumDevices, %s: 0x%08x,%s %u in all\n", what, (u32)hr, names9, listed);
}
static void input(void) {
  u8 state[16]; u16 vib[2] = {0, 0};
  P("XInputGetState: pad 0 %u, pad 3 %u, pad 4 %u; XInputSetState pad 0 %u\n", XInputGetState(0, state), XInputGetState(3, state), XInputGetState(4, state), XInputSetState(0, vib));
  static const u8 iid_w[16] = {0x31, 0x80, 0x79, 0xBF, 0x3A, 0x48, 0xA2, 0x4D, 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00};
  static const u8 mouse[16] = {0x60, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00};
  static const u8 dev_w[16] = {0x81, 0x10, 0xD4, 0x54, 0x15, 0xDC, 0x33, 0x48, 0xA4, 0x1B, 0x74, 0x8F, 0x73, 0xA3, 0x81, 0x79};
  typedef s32 (__stdcall *QI)(void *, const u8 *, void **); typedef u32 (__stdcall *Rel)(void *); typedef s32 (__stdcall *Create)(void *, const u8 *, void **, void *);
  void *di = 0; s32 hr = DirectInput8Create((void *)0x400000, 0x0800, iid_w, &di, 0); P("DirectInput8Create (IDirectInput8W): 0x%08x, an object %d\n", (u32)hr, di != 0);
  if (!di) return;
  void **vt = *(void ***)di; void *o = 0;
  s32 qw = ((QI)vt[0])(di, iid_w, &o); if (o) ((Rel)vt[2])(o);
  P("its QueryInterface for IDirectInput8W: 0x%08x, itself %d\n", (u32)qw, o == di);
  void *dev = 0; hr = ((Create)vt[3])(di, mouse, &dev, 0); P("CreateDevice (the mouse): 0x%08x, an object %d\n", (u32)hr, dev != 0);
  if (dev) { void **dv = *(void ***)dev; o = 0; qw = ((QI)dv[0])(dev, dev_w, &o); if (o) ((Rel)dv[2])(o);
    P("its QueryInterface for IDirectInputDevice8W: 0x%08x, itself %d; Release %u\n", (u32)qw, o == dev, ((Rel)dv[2])(dev)); }
  devices("all of them", di, 0, 1, 0, 0); devices("the pointers", di, 2, 1, 0, 0); devices("the game controllers", di, 4, 1, 1, 0);
  devices("all, stopped at the first", di, 0, 1, 0, 1); devices("those with force feedback", di, 0, 1, 0x100, 0); devices("type 5, which there is not", di, 5, 1, 0, 0);
  P("Release %u\n", ((Rel)vt[2])(di));
  // DirectInput 7 (Prey's demo): the same devices through the older interfaces
  static const u8 iid7[16] = {0x84, 0xB6, 0x4C, 0x9A, 0x6D, 0x23, 0xD3, 0x11, 0x8E, 0x9D, 0x00, 0xC0, 0x4F, 0x68, 0x44, 0xAE};
  static const u8 kbd[16] = {0x61, 0x2B, 0x1D, 0x6F, 0xA0, 0xD5, 0xCF, 0x11, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00};
  static const u8 dev7[16] = {0xBC, 0xC6, 0xD7, 0x57, 0x56, 0x23, 0xD3, 0x11, 0x8E, 0x9D, 0x00, 0xC0, 0x4F, 0x68, 0x44, 0xAE};
  P("LoadLibraryA dinput.dll, as an engine finds it: its DirectInputCreateA %d\n", GetProcAddress(LoadLibraryA("dinput.dll"), "DirectInputCreateA") != 0);
  di = 0; hr = DirectInputCreateA((void *)0x400000, 0x0700, &di, 0); P("DirectInputCreateA (version 7): 0x%08x, an object %d\n", (u32)hr, di != 0);
  if (!di) return;
  vt = *(void ***)di; o = 0; qw = ((QI)vt[0])(di, iid7, &o); if (o) ((Rel)vt[2])(o);
  P("its QueryInterface for IDirectInput7A: 0x%08x, itself %d\n", (u32)qw, o == di);
  dev = 0; hr = ((Create)vt[3])(di, kbd, &dev, 0); P("CreateDevice (the keyboard): 0x%08x, an object %d\n", (u32)hr, dev != 0);
  if (dev) { void **dv = *(void ***)dev; o = 0; qw = ((QI)dv[0])(dev, dev7, &o); if (o) ((Rel)dv[2])(o);
    u32 caps[11] = {44}; s32 gc = ((s32 (__stdcall *)(void *, u32 *))dv[3])(dev, caps); P("its GetCapabilities: 0x%08x, type 0x%x, attached %u, axes %u\n", (u32)gc, caps[2], caps[1] & 1, caps[3]);
    P("its QueryInterface for IDirectInputDevice7A: 0x%08x, itself %d; Release %u\n", (u32)qw, o == dev, ((Rel)dv[2])(dev)); }
  devices("all of them, DirectInput 7", di, 0, 0, 0, 0); devices("the keyboards", di, 3, 0, 1, 0); devices("the joysticks", di, 4, 0, 1, 0);
  P("Release %u\n", ((Rel)vt[2])(di));
}

// ---- the display's modes, by number until there is no more; a window station of the program's own ----
static void display(void) {
  static u32 dm[39]; ((u16 *)dm)[18] = 156; u32 n = 0, w = 0, h = 0, less = 0;   // DEVMODEA: dmSize at 36, dmBitsPerPel at 104, then the width and the height
  while (EnumDisplaySettingsA(0, n, dm)) { if (dm[26] != 32) less++; if (dm[27] >= w) { w = dm[27]; h = dm[28]; } n++; }
  P("EnumDisplaySettingsA: the widest mode %ux%u, of other than 32 bits %u; the one after the last %d\n", w, h, less, EnumDisplaySettingsA(0, n, dm));
  void *a = CreateWindowStationA("one", 0, 0x37F, 0), *b = CreateWindowStationA(0, 0, 0x37F, 0); int closed = CloseWindowStation(a); SetLastError(0);
  P("CreateWindowStationA: two, not the same %d; CloseWindowStation %d %d", a && b && a != b, closed, CloseWindowStation(b)); P(", again %d", CloseWindowStation(a)); P(" error %u\n", GetLastError());
}

// ---- the local and global heaps: a block grown with ReAlloc keeps its bytes, and the new ones are zero when asked
// (MFC grows its thread-local slots' table so); the memory's state in 64-bit fields ----
static void heaps(void) {
  u8 *l = LocalAlloc(0x40, 16); l[0] = 7; l[15] = 9;   // LMEM_ZEROINIT
  u8 *l2 = LocalReAlloc(l, 4096, 0x42);   // LMEM_MOVEABLE | LMEM_ZEROINIT
  int zeros = 1; if (l2) for (int i = 16; i < 4096; i++) zeros &= l2[i] == 0;
  P("LocalReAlloc 16 -> 4096 bytes: a block %d, its bytes kept %d, the new ones zero %d, LocalSize at least 4096 %d\n", l2 != 0, l2 && l2[0] == 7 && l2[15] == 9, zeros, l2 && LocalSize(l2) >= 4096);
  if (l2) LocalFree(l2);
  u8 *g = GlobalAlloc(0, 8); g[0] = 5;   // GMEM_FIXED
  u8 *g2 = GlobalReAlloc(g, 100000, 2); P("GlobalReAlloc 8 -> 100000 bytes, moveable: a block %d, its byte kept %d\n", g2 != 0, g2 && g2[0] == 5);
  if (g2) GlobalFree(g2);
  g = GlobalAlloc(2, 8); u8 *at = GlobalLock(g); at[0] = 6; GlobalUnlock(g);   // GMEM_MOVEABLE: it may move without being told so again
  g2 = GlobalReAlloc(g, 100000, 0); at = g2 ? GlobalLock(g2) : 0; P("of a moveable one, with no flags: a block %d, its byte kept %d", g2 != 0, at && at[0] == 6); if (g2) GlobalFree(g2);
  g = GlobalAlloc(0, 8); SetLastError(0); g2 = GlobalReAlloc(g, 100000, 0); P("; of a fixed one, with no flags: a block %d, error %u\n", g2 != 0, GetLastError()); GlobalFree(g2 ? g2 : g);
  l = LocalAlloc(0, 20); for (int i = 0; i < 20; i++) l[i] = 1;
  l = LocalReAlloc(l, 5, 2); l2 = LocalReAlloc(l, 40, 0x42); zeros = 1; for (int i = 5; i < 40; i++) zeros &= l2[i] == 0;
  P("LocalReAlloc 20 -> 5 -> 40 bytes: the first kept %d, the ones it gained zero %d\n", l2[4] == 1, zeros); LocalFree(l2);
  u8 st[64]; zero(st, 64); *(u32 *)st = 64; int ok = GlobalMemoryStatusEx(st);
  P("GlobalMemoryStatusEx: %d; physical memory, some %d, some of it free %d\n", ok, *(u64 *)(st + 8) > 0, *(u64 *)(st + 16) > 0 && *(u64 *)(st + 16) <= *(u64 *)(st + 8));
  *(u32 *)st = 32; SetLastError(0); ok = GlobalMemoryStatusEx(st); P("GlobalMemoryStatusEx with a length of 32: %d, error %u\n", ok, GetLastError());
}

// ---- address space: 2 GiB for a 32-bit program, 4 GiB when its exe is large-address-aware (build.sh links this
// source both ways) ----
static void regions(void) {
  void *b[7]; int n = 0, above = 0;
  for (; n < 7; n++) {   // reserved only: nothing is written
    b[n] = VirtualAlloc(0, 512u << 20, 0x2000, 4); if (!b[n]) break;
    if ((u32)b[n] + ((512u << 20) - 1) >= 0x80000000u) above = 1;
  }
  for (int i = 0; i < n; i++) VirtualFree(b[i], 0, 0x8000);
  P("VirtualAlloc, 512 MiB reserved at a time: four or more %d, one of them above 2 GiB %d\n", n >= 4, above);
}

// ---- a handle of its own to a thread, by the thread's id (Bink asks for its own thread's) ----
static u32 __stdcall thread_body(void *p) { return (u32)p; }
static void threads(void) {
  u32 me = GetCurrentThreadId(); void *h = OpenThread(0x1F03FF, 0, me);
  P("OpenThread (this thread): a handle %d, its thread this one %d, closed %d\n", h != 0 && h != (void *)-2, GetThreadId(h) == me, CloseHandle(h));
  SetLastError(0); h = OpenThread(0x1F03FF, 0, 0x7FFFFFF0); P("OpenThread (no such thread): %u error %u\n", (u32)h, GetLastError());
  // more threads than the runtime lists in its own data (64): the last is found by its id as the first is
  void *t[70]; u32 id[70]; int made = 0, waited = 0;
  for (int i = 0; i < 70; i++) { t[i] = CreateThread(0, 0, thread_body, (void *)i, 0, &id[i]); made += t[i] != 0; }
  for (int i = 0; i < 70; i++) waited += WaitForSingleObject(t[i], 10000) == 0;
  void *first = OpenThread(0x1F03FF, 0, id[0]), *last = OpenThread(0x1F03FF, 0, id[69]);
  P("70 threads: made %d, ended %d; OpenThread finds the first %d and the last %d\n", made, waited, first && GetThreadId(first) == id[0], last && GetThreadId(last) == id[69]);
  CloseHandle(first); CloseHandle(last); for (int i = 0; i < 70; i++) CloseHandle(t[i]);
}

// ---- functions called on another thread when an object is signalled or a time comes ----
typedef struct { void *done; volatile s32 calls, timeouts, other_thread; u32 maker; } Told;
static void __stdcall told(void *p, u8 timeout) { Told *t = p; t->calls++; t->timeouts += timeout != 0; t->other_thread = GetCurrentThreadId() != t->maker; SetEvent(t->done); }
// one that ends its own watch, with an event for its end: the call is under way still, so the event comes after it
typedef struct { void *watch, *queue, *ended, *done; int result; u32 error, early; } Own;
static void __stdcall ends_itself(void *p, u8 timeout) {
  Own *o = p; (void)timeout; SetLastError(0);
  o->result = o->queue ? DeleteTimerQueueTimer(o->queue, o->watch, o->ended) : UnregisterWaitEx(o->watch, o->ended);
  o->error = GetLastError(); o->early = WaitForSingleObject(o->ended, 20); SetEvent(o->done);
}
static void registered(void) {
  void *w = 0, *e = CreateEventA(0, 0, 0, 0), *all = (void *)-1;
  Told t = {CreateEventA(0, 0, 0, 0), 0, 0, 0, GetCurrentThreadId()};
  int ok = RegisterWaitForSingleObject(&w, e, told, &t, 0xFFFFFFFF, 0); u32 quiet = WaitForSingleObject(t.done, 30);
  SetEvent(e); u32 r1 = WaitForSingleObject(t.done, 10000); SetEvent(e); u32 r2 = WaitForSingleObject(t.done, 10000);
  P("RegisterWaitForSingleObject: %d, before the event %u, after it %u, again %u: %d calls, %d for a time-out, on another thread %d\n", ok, quiet, r1, r2, t.calls, t.timeouts, t.other_thread);
  ok = UnregisterWaitEx(w, all); SetEvent(e); quiet = WaitForSingleObject(t.done, 30);
  P("UnregisterWaitEx, waiting for a call under way: %d; the event is then nobody's: %u, %d calls\n", ok, quiet, t.calls);
  t.calls = t.timeouts = 0; WaitForSingleObject(e, 0);
  RegisterWaitForSingleObject(&w, e, told, &t, 20, 8); r1 = WaitForSingleObject(t.done, 10000); SetEvent(e); quiet = WaitForSingleObject(t.done, 60);
  P("once, after 20 ms: %u, %d for a time-out; not again: %u, %d calls\n", r1, t.timeouts, quiet, t.calls); UnregisterWaitEx(w, all); WaitForSingleObject(e, 0);
  void *th = CreateThread(0, 0, thread_body, 0, 0, 0); t.calls = 0; RegisterWaitForSingleObject(&w, th, told, &t, 0xFFFFFFFF, 8); r1 = WaitForSingleObject(t.done, 10000);
  P("a thread's end: %u, %d calls\n", r1, t.calls); UnregisterWaitEx(w, all); CloseHandle(th);
  SetLastError(0); ok = RegisterWaitForSingleObject(&w, 0, told, &t, 0, 0); P("a wait for no object: %d error %u\n", ok, GetLastError());
  // timers
  void *q = CreateTimerQueue(), *tm = 0; t.calls = t.timeouts = 0;
  ok = CreateTimerQueueTimer(&tm, q, told, &t, 10, 10, 0); for (int i = 0; i < 3; i++) WaitForSingleObject(t.done, 10000);
  int made = ok, three = t.calls >= 3; ok = ChangeTimerQueueTimer(q, tm, 0xFFFFFFF0, 0); int gone = DeleteTimerQueueTimer(q, tm, all);
  P("a timer each 10 ms: %d, three calls or more %d, each for a time %d\n", made, three, t.calls == t.timeouts);   // (counted when none runs)
  WaitForSingleObject(t.done, 0); s32 had = t.calls; quiet = WaitForSingleObject(t.done, 40);
  P("changed %d, deleted %d; then no call: %u, %d\n", ok, gone, quiet, t.calls == had);
  Own own = {0, 0, CreateEventA(0, 0, 0, 0), CreateEventA(0, 0, 0, 0)}; void *go = CreateEventA(0, 0, 0, 0);
  RegisterWaitForSingleObject(&own.watch, go, ends_itself, &own, 0xFFFFFFFF, 0); SetEvent(go); r1 = WaitForSingleObject(own.done, 10000); r2 = WaitForSingleObject(own.ended, 10000);
  P("UnregisterWaitEx from its own function: %u, %d error %u, its event in the call %u, after it %u\n", r1, own.result, own.error, own.early, r2);
  own.queue = CreateTimerQueue(); CreateTimerQueueTimer(&own.watch, own.queue, ends_itself, &own, 20, 20, 0); r1 = WaitForSingleObject(own.done, 10000); r2 = WaitForSingleObject(own.ended, 10000);
  P("DeleteTimerQueueTimer from its own function: %u, %d error %u, its event in the call %u, after it %u\n", r1, own.result, own.error, own.early, r2);
  void *tm2 = 0; CreateTimerQueueTimer(&tm, own.queue, told, &t, 10, 10, 0); CreateTimerQueueTimer(&tm2, own.queue, told, &t, 15, 15, 0); r1 = WaitForSingleObject(t.done, 10000);
  ok = DeleteTimerQueueEx(own.queue, all); WaitForSingleObject(t.done, 0); had = t.calls; quiet = WaitForSingleObject(t.done, 60);
  P("DeleteTimerQueueEx with two timers: a call before it %u, %d; then none: %u, %d", r1, ok, quiet, t.calls == had);
  SetLastError(0); ok = DeleteTimerQueueEx(0, 0); r1 = GetLastError(); gone = DeleteTimerQueue(CreateTimerQueue()); P("; no queue: %d error %u; an empty one: %d\n", ok, r1, gone);
  void *place = CreateEventA(0, 0, 0, 0), *next; CloseHandle(place);   // (a new handle takes the first free place: the same one when all are given back)
  for (int i = 0; i < 20; i++) { RegisterWaitForSingleObject(&w, go, told, &t, 0xFFFFFFFF, 0); UnregisterWaitEx(w, all); }
  for (int i = 0; i < 500; i++) { next = CreateEventA(0, 0, 0, 0); CloseHandle(next); if (next == place) break; Sleep(10); }
  P("20 waits registered and unregistered: their handles are given back %d\n", next == place);
  // one object signalled and another waited for
  void *sem = CreateSemaphoreA(0, 0, 1, 0), *mine = CreateMutexA(0, 1, 0);
  r1 = SignalObjectAndWait(e, e, 0, 0); r2 = SignalObjectAndWait(sem, sem, 0, 0); quiet = SignalObjectAndWait(mine, e, 0, 0);
  P("SignalObjectAndWait: an event %u, a semaphore %u, a mutex and an event nobody set %u", r1, r2, quiet);
  SetLastError(0); r1 = SignalObjectAndWait(mine, e, 0, 0); P("; a mutex that is not held %d error %u\n", (s32)r1, GetLastError());
  u32 node = 9; ok = GetNumaHighestNodeNumber(&node); P("GetNumaHighestNodeNumber: %d, %u\n", ok, node);
}

// ---- a provider of events nobody records, the security packages' interface, a window station ----
static u32 __stdcall enabled(u32 code, void *context, u32 *size, void *buffer) { (void)code; (void)context; (void)size; (void)buffer; return 0; }
static int (*vsnw)(u16 *, u32, const u16 *, __builtin_va_list); static u32 (*mblen_)(const char *);   // msvcrt.dll's own, by name: ucrtbase.dll has them too
static int wide_format(u16 *b, u32 n, const u16 *f, ...) { __builtin_va_list v; __builtin_va_start(v, f); int r = vsnw(b, n, f, v); __builtin_va_end(v); return r; }
static void providers(void) {
  static const u8 control[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}; struct { const void *guid; void *handle; } events = {control, 0}; u64 h = 0;
  u32 r = RegisterTraceGuidsW(enabled, 0, control, 1, &events, 0, 0, &h); P("RegisterTraceGuidsW: %u, a handle %d", r, h != 0);
  r = RegisterTraceGuidsW(0, 0, control, 1, &events, 0, 0, &h); P("; with no callback %u; UnregisterTraceGuids %u\n", r, UnregisterTraceGuids(h));
  // SecurityFunctionTableA: the version, then EnumerateSecurityPackagesA, ..., AcquireCredentialsHandleA the third
  void *dll = LoadLibraryA("secur32.dll"); u32 *(__stdcall *init)(void) = (void *)GetProcAddress(dll, "InitSecurityInterfaceA"); u32 *t = init();
  u32 creds[2], expiry[2]; s32 (__stdcall *acquire)(const char *, const char *, u32, void *, void *, void *, void *, u32 *, u32 *) = (void *)t[3];
  P("InitSecurityInterfaceA: a table of version 1 or later %d, the same one again %d; a package there is not: %08x\n", t[0] >= 1, init() == t, (u32)acquire(0, "NoSuchPackage", 2, 0, 0, 0, 0, creds, expiry));
  // psapi.dll by its name, as SDL 2 finds the program's folder; each function called twice, so that a wrong size of its arguments shows
  dll = LoadLibraryA("psapi.dll"); u32 (__stdcall *place)(void *, void *, u16 *, u32) = (void *)GetProcAddress(dll, "GetModuleFileNameExW"); int (__stdcall *all)(u32 *, u32, u32 *) = (void *)GetProcAddress(dll, "EnumProcesses"), (__stdcall *memory)(void *, void *, u32) = (void *)GetProcAddress(dll, "GetProcessMemoryInfo");
  u16 at[300]; char own[300]; static u32 ids[4096]; u32 got = 0, held[10], len = GetModuleFileNameA(0, own, 300), same = 0; for (int k = 0; k < 2; k++) { u32 m = place(GetCurrentProcess(), 0, at, 300), i = 0; while (i < m && at[i] == (u8)own[i]) i++; same += m == len && i == m; }
  int one = all(ids, sizeof ids, &got) && all(ids, sizeof ids, &got), two = memory(GetCurrentProcess(), held, 40) && memory(GetCurrentProcess(), held, 40);
  P("psapi.dll: the program's own path %u of 2, EnumProcesses %d with some %d, GetProcessMemoryInfo %d with some %d\n", same, one, got >= 4, two, held[3] > 0);
  void *station = CreateWindowStationA(0, 0, 0x37F, 0); int ok = CloseWindowStation(station); SetLastError(0); int again = CloseWindowStation((void *)0x7F000000);
  P("CreateWindowStationA: %d, closed %d; a handle that is none: %d error %u\n", station != 0, ok, again, GetLastError());
  void *crt = LoadLibraryA("msvcrt.dll"); vsnw = (void *)GetProcAddress(crt, "_vsnwprintf"); mblen_ = (void *)GetProcAddress(crt, "_mbstrlen");
  u16 w[8]; ok = wide_format(w, 8, L"%d-%s", 42, L"ab"); P("msvcrt's _vsnwprintf: %d \"%s\"", ok, narrow(w)); ok = wide_format(w, 4, L"%d", 1234567); P(", too long for 4: %d, starts '%c%c%c'", ok, w[0], w[1], w[2]);
  w[5] = '!'; ok = wide_format(w, 5, L"%d-%s", 42, L"ab"); P(", into just 5: %d, '%c%c', no zero %d", ok, w[0], w[4], w[5] == '!');
  P("; _mbstrlen %u\n", mblen_("meat"));
}

// ---- the Universal C runtime's tables: 4-byte entries in a 32-bit program ----
static char order[32]; static int order_n;
static int e1(void) { order[order_n++] = 'a'; return 0; } static int e2(void) { order[order_n++] = 'b'; return 7; } static int e3(void) { order[order_n++] = 'c'; return 0; }
static void v1(void) { order[order_n++] = 'x'; } static void v2(void) { order[order_n++] = 'y'; }
static int x1(void) { order[order_n++] = '1'; return 0; } static int x2(void) { order[order_n++] = '2'; return 0; } static int x3(void) { order[order_n++] = '3'; return 0; }
static void ucrt(void) {
  static InitE ok_table[] = {0, e1, 0, e3, 0}, stop_table[] = {e1, e2, e3};
  static Fn fns[] = {0, v1, v2, 0};
  int r = _initterm_e(ok_table, ok_table + 5); order[order_n] = 0; P("_initterm_e: %d, called \"%s\"\n", r, order);
  order_n = 0; r = _initterm_e(stop_table, stop_table + 3); order[order_n] = 0; P("_initterm_e with a failure: %d, called \"%s\"\n", r, order);
  order_n = 0; _initterm(fns, fns + 4); order[order_n] = 0; P("_initterm: called \"%s\"\n", order);
  void *table[3] = {(void *)1, (void *)1, (void *)1}; r = _initialize_onexit_table(table);
  P("_initialize_onexit_table: %d, empty %d\n", r, !table[0] && !table[1] && !table[2]);
  order_n = 0; int a = _register_onexit_function(table, x1), b = _register_onexit_function(table, x2), cc = _register_onexit_function(table, x3);
  for (int i = 0; i < 20; i++) _register_onexit_function(table, x1);   // past the first block
  P("_register_onexit_function: %d %d %d, 23 entries of 4 bytes: %d\n", a, b, cc, (char *)table[1] - (char *)table[0] == 23 * 4);
  r = _execute_onexit_table(table); order[order_n] = 0; P("_execute_onexit_table: %d, called %d, the last three \"%s\"\n", r, order_n, order + order_n - 3);
}

// ---- GOG Galaxy's SDK with no client: nobody is signed in, and a sign-in fails ----
static int failures, failure_reason, successes;
// a thiscall method of ours: `this` arrives in ECX (fastcall with an unused second register argument)
static void __fastcall on_success(void *self, void *edx) { (void)self; (void)edx; successes++; }
static void __fastcall on_failure(void *self, void *edx, int reason) { (void)self; (void)edx; failures++; failure_reason = reason; }
static void __fastcall on_lost(void *self, void *edx) { (void)self; (void)edx; }
static void __fastcall dtor(void *self, void *edx, int flags) { (void)self; (void)edx; (void)flags; }
static void *auth_vtable[4] = {dtor, on_success, on_failure, on_lost};
#define SLOT(o, n) ((*(void ***)(o))[n])
static void galaxy(void) {
  P("before Init: User %u, Apps %u, ListenerRegistrar %u\n", (u32)GalaxyUser(), (u32)GalaxyApps(), (u32)GalaxyListenerRegistrar());
  struct { const char *client_id, *client_secret, *config_path; void *allocator, *thread_factory; const char *storage_path, *host; u16 port; } options;
  zero(&options, sizeof options); options.client_id = "12345678901234567"; options.client_secret = "not a secret"; options.config_path = ".";
  GalaxyInit(&options);
  void *user = GalaxyUser(), *friends = GalaxyFriends(), *stats = GalaxyStats(), *apps = GalaxyApps(), *reg = GalaxyListenerRegistrar();
  P("after Init: five interfaces %d\n", user && friends && stats && apps && reg);
  struct { void **vt; } listener = {auth_vtable}, second = {auth_vtable};
  typedef void (__fastcall *Reg)(void *, void *, int, void *); typedef int (__fastcall *Bool0)(void *, void *);
  typedef void (__fastcall *SignIn)(void *, void *, int, void *); typedef const char *(__fastcall *Lang)(void *, void *, u64);
  typedef u64 *(__fastcall *GetID)(void *, void *, u64 *);
  ((Reg)SLOT(reg, 1))(reg, 0, 7, &listener);   // LISTENER_TYPE AUTH
  P("SignedIn %d\n", ((Bool0)SLOT(user, 1))(user, 0) & 0xFF);
  ((SignIn)SLOT(user, 6))(user, 0, 0, &second);
  P("after SignIn, before ProcessData: failures %d\n", failures);
  GalaxyProcessData(); int first = failures; GalaxyProcessData();
  P("after ProcessData: successes %d, failures %d (once to each listener %d), reason %d; SignedIn %d\n", successes, failures, first == 2 && failures == 2, failure_reason, ((Bool0)SLOT(user, 1))(user, 0) & 0xFF);
  u64 id = 0x1111111111111111ull; u64 *back = ((GetID)SLOT(user, 2))(user, 0, &id); P("GetGalaxyID: no id %d, the result's own address back %d\n", id == 0, back == &id);
  P("GetCurrentGameLanguage: \"%s\"\n", ((Lang)SLOT(apps, 2))(apps, 0, 0));
  ((Reg)SLOT(reg, 2))(reg, 0, 7, &listener);   // Unregister
  ((SignIn)SLOT(user, 6))(user, 0, 0, 0); GalaxyProcessData(); P("a sign-in with no listener left: failures still %d\n", failures);
  GalaxyShutdown(); P("after Shutdown: User %u\n", (u32)GalaxyUser());
}

// SetFilePointerEx (file, a 64-bit offset, &where it stands then or 0, from where): what it says, and where the next byte comes from
static void seek_to(void *f, const char *what, long long by, int ask, u32 how) {
  long long at = -7; char c = '-'; u32 n = 0; SetLastError(0);
  int ok = SetFilePointerEx(f, by, ask ? &at : 0, how); u32 e = GetLastError(); ReadFile(f, &c, 1, &n, 0);
  P("SetFilePointerEx, %s: %d error %u, stands at %lld, then reads %u '%c'\n", what, ok, e, at, n, c);
}
static void files(void) {
  char t[9] = "--------"; u32 n; long long size = 0;
  void *f = CreateFileA("seek.bin", 0xC0000000, 0, 0, 2, 0, 0); WriteFile(f, "abcdefgh", 8, &n, 0);
  seek_to(f, "to 2, and where", 2, 1, 0); seek_to(f, "to 2", 2, 0, 0); seek_to(f, "0 from here, and where", 0, 1, 1); seek_to(f, "3 before the end, and where", -3, 1, 2);
  seek_to(f, "1 before the start, and where", -1, 1, 0); seek_to(f, "to 5000000000, and where", 5000000000ll, 1, 0);
  long long at; SetFilePointerEx(f, -6, &at, 2); WriteFile(f, "XY", 2, &n, 0); GetFileSizeEx(f, &size); SetFilePointerEx(f, 0, 0, 0); ReadFile(f, t, 8, &n, 0);
  P("written at %lld, 6 before the end: \"%s\", %lld bytes\n", at, t, size); CloseHandle(f); DeleteFileA("seek.bin");
  // at an OVERLAPPED's offset (Internal, InternalHigh, Offset, OffsetHigh, hEvent): a read or a write starts there,
  // whatever the file's position, which it leaves after its bytes. A write at an offset of all ones is at the end of
  // the file. A read at the end is an error there (38, ERROR_HANDLE_EOF)
  struct { u32 status, bytes, offset, offset_high; void *event; } ov = {0, 0, 2, 0, 0}; char r[10] = "---------";
  f = CreateFileA("at.bin", 0xC0000000, 0, 0, 2, 0, 0); WriteFile(f, "abcdefgh", 8, &n, 0);
  int ok = WriteFile(f, "XY", 2, &n, &ov); SetFilePointerEx(f, 0, &at, 1);
  P("WriteFile at an OVERLAPPED's offset 2: %d, %u bytes, the file stands at %lld\n", ok, n, at);
  ov.offset = ov.offset_high = 0xFFFFFFFF; ok = WriteFile(f, "ij", 2, &n, &ov); GetFileSizeEx(f, &size); SetFilePointerEx(f, 0, &at, 1);
  P("WriteFile at an offset of all ones: %d, %u bytes, the file has %lld and stands at %lld\n", ok, n, size, at);
  ov.offset = 1; ov.offset_high = 0; ok = ReadFile(f, r, 9, &n, &ov);
  P("ReadFile at offset 1: %d, %u bytes \"%s\", status %u, %u bytes\n", ok, n, r, ov.status, ov.bytes);
  ov.offset = 10; SetLastError(0); ok = ReadFile(f, r, 1, &n, &ov); u32 e = GetLastError();
  P("ReadFile at the end: %d error %u, %u bytes\n", ok, e, n); CloseHandle(f); DeleteFileA("at.bin");
}

static void *seen_monitor; static s32 seen_rect[4], seen_data; static int monitors_seen;
static int __stdcall on_monitor(void *m, void *dc, s32 *r, s32 data) { (void)dc; seen_monitor = m; for (int i = 0; i < 4; i++) seen_rect[i] = r[i]; seen_data = data; monitors_seen++; return 1; }
static void screen(void) {
  s32 w = GetSystemMetrics(0), h = GetSystemMetrics(1); u8 now[220], mode[220];
#define AT(p, o) (*(u32 *)((p) + (o)))
  zero(now, 220); *(u16 *)(now + 68) = 220; int ok = EnumDisplaySettingsExW(0, 0xFFFFFFFF, now, 0);
  P("EnumDisplaySettingsExW, the current mode: %d, the screen's size %d, %u bits\n", ok, AT(now, 172) == (u32)w && AT(now, 176) == (u32)h, AT(now, 168));
  int n = 0, listed = 0; for (;; n++) { zero(mode, 220); *(u16 *)(mode + 68) = 220; if (!EnumDisplaySettingsW(0, (u32)n, mode)) break; listed |= AT(mode, 172) == (u32)w && AT(mode, 176) == (u32)h; }
  P("EnumDisplaySettingsW: more than one mode %d, the current one among them %d\n", n > 1, listed);
  P("ChangeDisplaySettingsW, to the mode it has, as a test: %d, the screen as it was %d\n", ChangeDisplaySettingsW(now, 2), GetSystemMetrics(0) == w && GetSystemMetrics(1) == h);
  ok = EnumDisplayMonitors(0, 0, on_monitor, 77);
  P("EnumDisplayMonitors: %d, monitors %d, the screen's rectangle %d, our data %d\n", ok, monitors_seen, !seen_rect[0] && !seen_rect[1] && seen_rect[2] == w && seen_rect[3] == h, seen_data);
  struct { u32 size; s32 all[4], work[4]; u32 flags; u16 name[32]; } mi; zero(&mi, sizeof mi); mi.size = sizeof mi; ok = GetMonitorInfoW(seen_monitor, &mi);
  P("GetMonitorInfoW: %d, the screen %d, flags %u, \"%s\"\n", ok, mi.all[2] == w && mi.all[3] == h, mi.flags, narrow(mi.name));
  SetLastError(0); mi.size = sizeof mi; ok = GetMonitorInfoW((void *)0x1234567, &mi); P("GetMonitorInfoW of no monitor: %d error %u\n", ok, GetLastError());
  P("MonitorFromPoint %d, MonitorFromWindow %d: the same one\n", MonitorFromPoint(1, 1, 1) == seen_monitor, MonitorFromWindow(0, 1) == seen_monitor);
  void *e = CreateEventA(0, 0, 0, 0), *set = CreateEventA(0, 1, 1, 0), *both[2] = {e, set}; Msg m; while (PeekMessageW(&m, 0, 0, 0, 1)) {}
  u32 a = MsgWaitForMultipleObjects(1, &e, 0, 5, 0x4FF), b = MsgWaitForMultipleObjects(2, both, 0, 5, 0x4FF); PostMessageW(0, 0x400, 1, 2);
  u32 d = MsgWaitForMultipleObjects(1, &e, 0, 5, 0x4FF), f = MsgWaitForMultipleObjects(0, 0, 0, 5, 0x4FF);
  P("MsgWaitForMultipleObjects: nothing %u, the second is set %u, a message %u, and with no handles %u\n", a, b, d, f); CloseHandle(e); CloseHandle(set);
  s32 at[2]; GetCursorPos(at); ok = PeekMessageW(&m, 0, 0x400, 0x400, 1); P("that message: %d, GetMessagePos where the cursor is %d\n", ok, GetMessagePos() == ((u32)(at[0] & 0xFFFF) | (u32)at[1] << 16));
  P("GetDoubleClickTime %u, MapVirtualKeyExW of A %u\n", GetDoubleClickTime(), MapVirtualKeyExW('A', 0, 0));
  static const u32 px[4] = {1, 2, 3, 4}; static const u16 mask[2] = {0, 0}; void *colour = CreateBitmap(2, 2, 1, 32, px), *mono = CreateBitmap(2, 2, 1, 1, mask); u8 bm[24]; zero(bm, 24);
  n = GetObjectA(colour, 24, bm); P("CreateBitmap: %d, %d: %ux%u, %u bytes a row, %u bits\n", colour != 0, n, AT(bm, 4), AT(bm, 8), AT(bm, 12), *(u16 *)(bm + 18));
  struct { int icon; u32 x, y; void *mask, *colour; } ii = {0, 0, 0, mono, colour}; P("CreateIconIndirect, a cursor: %d\n", CreateIconIndirect(&ii) != 0); DeleteObject(colour); DeleteObject(mono);
  u32 pmc[11]; zero(pmc, sizeof pmc); SetLastError(0); ok = K32GetProcessMemoryInfo(GetCurrentProcess(), pmc, 44);
  P("GetProcessMemoryInfo: %d, some memory %d, the most no less %d\n", ok, pmc[3] > 0, pmc[2] >= pmc[3]);
  SetLastError(0); ok = K32GetProcessMemoryInfo(GetCurrentProcess(), pmc, 39); P("GetProcessMemoryInfo in 39 bytes: %d error %u\n", ok, GetLastError());
}

// 240 threads, eight at a time, that end: their stacks are used again (each kept, they would take 240 MiB of a memory that has 4,096
// at most), zeroed, and a handle still says how its thread ended (Strife starts one for each name it looks up,
// docs/strife.md). The places: the 32 that ended last are left alone, and the 70 of threads() take their turn as well
static u32 stack_of[240]; static volatile s32 not_zero;
static u32 __stdcall ends(void *p) {
  volatile u8 room[3000]; int used = 0; for (int i = 0; i < 3000; i++) { used |= room[i]; room[i] = 0xA5; }
  if (used) InterlockedExchangeAdd((s32 *)&not_zero, 1); stack_of[(u32)p] = (u32)room; return 1000 + (u32)p;
}
static void ended_threads(void) {
  int codes = 0, places = 0; void *h[8];
  for (u32 n = 0; n < 240; n += 8) {
    for (u32 i = 0; i < 8; i++) h[i] = CreateThread(0, 0, ends, (void *)(n + i), 0, 0);
    for (u32 i = 0; i < 8; i++) { u32 code = 0; WaitForSingleObject(h[i], 10000); codes += GetExitCodeThread(h[i], &code) && code == 1000 + n + i; CloseHandle(h[i]); }
  }
  for (int i = 0; i < 240; i++) { int j = 0; while (stack_of[j] != stack_of[i]) j++; places += j == i; }
  P("240 threads, eight at a time: %d ended with their code; a new stack not zero: %d; at most 96 places for their stacks %d\n", codes, not_zero, places <= 96);
}

// ---- a large file mapped to be read, and looked at a part at a time: only the parts take memory (Strife's archive is 1.8 GB) ----
static u32 memory_now(void) { u32 m[11]; zero(m, sizeof m); K32GetProcessMemoryInfo(GetCurrentProcess(), m, 44); return m[8]; }   // PagefileUsage
static void *large_map; static volatile long maps_wrong;
static unsigned __stdcall maps_alike(void *arg) {
  (void)arg; for (int i = 0; i < 5000; i++) { char *v = MapViewOfFile(large_map, 4, 0, (5u << 20) + (i & 3) * 65536, 65536); if (!v || v[0] || !UnmapViewOfFile(v)) __sync_fetch_and_add(&maps_wrong, 1); }
  return 0;
}
static void large_mapping(void) {
  enum { MB = 1 << 20 }; static const u32 marks[4] = {0, 5 * MB + 100, 64 * MB, 80 * MB + 10}; u32 n; char t[4][9];
  void *f = CreateFileA("large.bin", 0xC0000000, 0, 0, 2, 0, 0);
  for (int i = 0; i < 4; i++) { sprintf(t[0], "mark-%d.", i); SetFilePointerEx(f, marks[i], 0, 0); WriteFile(f, t[0], 8, &n, 0); }
  CloseHandle(f); f = CreateFileA("large.bin", 0x80000000, 1, 0, 3, 0, 0); u32 before = memory_now();
  void *m = CreateFileMappingA(f, 0, 2, 0, 0, 0); CloseHandle(f);   // PAGE_READONLY; the mapping keeps the file
  const char *a = MapViewOfFile(m, 4, 0, 0, 65536), *b = MapViewOfFile(m, 4, 0, 5 * MB, 65536), *c = MapViewOfFile(m, 4, 0, 64 * MB, 100), *d = MapViewOfFile(m, 4, 0, 80 * MB, 0); CloseHandle(m);
  const char *at[4] = {a, b + 100, c, d + 10}; int right = 0; for (int i = 0; i < 4; i++) { sprintf(t[i], "mark-%d.", i); int same = 1; for (int k = 0; k < 8; k++) same &= at[i][k] == t[i][k]; right += same; }
  P("a file of 80 MiB mapped, both handles closed: views of its parts right %d, the last one's page ends in zeros %d, less than 8 MiB more memory %d\n", right, !d[18] && !d[4095], memory_now() - before < 8 * MB);
  int gone = UnmapViewOfFile(a) + UnmapViewOfFile(b) + UnmapViewOfFile(c) + UnmapViewOfFile(d); P("the views unmapped %d, their memory back %d\n", gone, memory_now() == before);
  f = CreateFileA("large.bin", 0x80000000, 1, 0, 3, 0, 0); m = CreateFileMappingA(f, 0, 8, 0, 0, 0);   // PAGE_WRITECOPY: what is written is the view's own
  char *w = MapViewOfFile(m, 1, 0, 0, 4096), *r = MapViewOfFile(m, 4, 0, 0, 4096); w[0] = 'M'; P("written in a view's own copy: '%c' there, '%c' in another view\n", w[0], r[0]); UnmapViewOfFile(w); UnmapViewOfFile(r);
  SetLastError(0); void *no = MapViewOfFile(m, 4, 0, 4096, 4096); u32 e = GetLastError(); SetLastError(0); void *past = MapViewOfFile(m, 4, 0, 80 * MB, 65536);
  P("a view from 4096 on: %d error %u; one that goes past the end: %d error %u\n", no != 0, e, past != 0, GetLastError()); CloseHandle(m);
  long long pos; char eight[9] = "--------"; SetFilePointerEx(f, 0, 0, 0); ReadFile(f, eight, 8, &n, 0); m = CreateFileMappingA(f, 0, 2, 0, 0, 0); a = MapViewOfFile(m, 4, 0, 5 * MB, 65536); b = MapViewOfFile(m, 4, 0, 5 * MB, 65536); SetFilePointerEx(f, 0, &pos, 1);
  P("a view is made between two reads of the file: read \"%s\", the file stands at %lld\n", eight, pos); UnmapViewOfFile(a); P("of two views alike one is unmapped, the other is there %d\n", b[100] == 'm' && b[105] == '1'); UnmapViewOfFile(b); CloseHandle(f);
  SetLastError(0); int removed = DeleteFileA("large.bin"); e = GetLastError(); SetLastError(0); void *empty = CreateFileA("large.bin", 0x40000000, 0, 0, 2, 0, 0);
  P("a mapped file deleted by its name: %d error %u; made empty: %d error %u\n", removed, e, empty != (void *)-1, GetLastError());
  int moved = MoveFileA("large.bin", "moved.bin"); c = MapViewOfFile(m, 4, 0, 64 * MB, 0); P("renamed: %d; a view made after it is right %d\n", moved, c && c[0] == 'm' && c[5] == '2'); UnmapViewOfFile(c); CloseHandle(m);
  P("with no view and no handle left it is deleted: %d\n", DeleteFileA("moved.bin"));
  f = CreateFileA("large.bin", 0xC0000000, 7, 0, 2, 0, 0); SetFilePointerEx(f, 80 * MB, 0, 0); SetEndOfFile(f); m = CreateFileMappingA(f, 0, 2, 0, 0, "a large file"); a = MapViewOfFile(m, 4, 0, 5 * MB, 65536);
  UnmapViewOfFile(a); CloseHandle(m); CloseHandle(f); P("mapped by a name, and closed: deleted %d\n", DeleteFileA("large.bin"));
  f = CreateFileA("large.bin", 0xC0000000, 7, 0, 2, 0x04000000, 0); SetFilePointerEx(f, 80 * MB, 0, 0); SetEndOfFile(f); void *g = CreateFileA("large.bin", 0x80000000, 7, 0, 3, 0, 0); large_map = CreateFileMappingA(g, 0, 2, 0, 0, 0);
  CloseHandle(f); CloseHandle(g); a = MapViewOfFile(large_map, 1, 0, 5 * MB, 65536); b = MapViewOfFile(large_map, 4, 0, 5 * MB, 65536); *(char *)a = 'x'; P("a view with writes of its own beside one that is read: %d\n", a != b && b[0] == 0); UnmapViewOfFile(a); UnmapViewOfFile(b);
  void *four[4]; for (int i = 0; i < 4; i++) four[i] = CreateThread(0, 0, maps_alike, 0, 0, 0); for (int i = 0; i < 4; i++) { WaitForSingleObject(four[i], 0xFFFFFFFF); CloseHandle(four[i]); }
  CloseHandle(large_map); P("four threads map and unmap the same views: %ld wrong; a file that goes with its handle went with its mapping: %d\n", maps_wrong, DeleteFileA("large.bin") == 0);
}

// Code that writes over its own instructions: a displacement, an immediate and a shift's count are placeholders until
// written, by an instruction with a fixed address (Thief Gold's texture mappers do this for each surface)
__asm__(".intel_syntax noprefix\n.text\n.p2align 4\n"
  "_span: mov eax, [esp+4]\nmov ecx, eax\n"
  "and ecx, 0x7eadbeef\n9: .set and_end, 9b\nshr ecx, 31\n9: .set shr_end, 9b\nmovzx eax, byte ptr [ecx+0x7eadbeef]\n9: .set load_end, 9b\nret\n"
  "_span_set: mov eax, [esp+4]\nmov dword ptr [and_end-4], eax\nmov al, [esp+8]\nmov byte ptr [shr_end-1], al\nmov eax, [esp+12]\nmov dword ptr [load_end-4], eax\nret\n"
  "_pushed: push 0x7eadbeef\n9: .set push_end, 9b\npush 0x11\n9: .set push8_end, 9b\npop eax\npop ecx\nsub eax, ecx\nret\n"
  "_pushed_set: mov eax, [esp+4]\nmov dword ptr [push_end-4], eax\nmov al, [esp+8]\nmov byte ptr [push8_end-1], al\nret\n"
  ".att_syntax\n");
int pushed(void); void pushed_set(u32 all, u32 byte); int span(u32); void span_set(u32 mask, u32 shift, const char *from); W32(int) VirtualProtect(void *, u32, u32, u32 *);
static void own_code(void) {
  u32 was; VirtualProtect((void *)span, 64, 0x40, &was); static const char a[] = "0123456789abcdef", b[] = "ABCDEFGH";
  span_set(0xF00, 8, a); int x = span(0x12345678), y = span(0xFFFFFFFF); span_set(0x70, 4, b);
  P("code written over: %c %c, and again %c %c\n", x, y, span(0x12345678), span(0));
  pushed_set(1000, 0xFF); x = pushed(); pushed_set(5, 0x7F); P("what it pushes written over: %d, and again %d\n", x, pushed());
}

void start(void) {
  version(); strings(); times_and_names(); paths(); resource(); windows(); bitmaps(); screen(); station(); video_memory(); display(); input(); heaps(); files(); regions(); threads(); registered(); providers(); ucrt(); galaxy(); own_code(); ended_threads(); large_mapping();
  ExitProcess(0);
}
