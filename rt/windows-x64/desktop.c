// SPDX-License-Identifier: GPL-2.0-or-later
// The desktop around a 64-bit Windows app's window (first for ezEngine: docs/ezengine.md): one monitor of 1920x1080 at
// 96 dpi and its one mode, the system's metrics and settings, the cursor (shown, free, where the app puts it), raw
// input (registered; its data comes as messages that are never sent), the machine's memory and times, the user's
// name and folders, and the event tracing (ETW) and job APIs, which answer that they are not there.
#include "rt.h"

enum { SCREEN_W = 1920, SCREEN_H = 1080, HMONITOR1 = 0x10010 };
static void put_wide(u64 to, const char *s, u32 max) { u32 i = 0; for (; s[i] && i + 1 < max; i++) M16(to + 2 * i) = (u8)s[i]; M16(to + 2 * i) = 0; }

// ---- the monitor ----
IMP(user32, GetSystemMetrics) {
  switch ((s32)ARG(0)) {
  case 0: case 16: case 78: RET(SCREEN_W); return;   // SM_CXSCREEN, SM_CXFULLSCREEN, SM_CXVIRTUALSCREEN
  case 1: case 17: case 79: RET(SCREEN_H); return;   // SM_CYSCREEN, SM_CYFULLSCREEN, SM_CYVIRTUALSCREEN
  case 19: RET(1); return;                            // SM_MOUSEPRESENT
  case 43: RET(3); return;                            // SM_CMOUSEBUTTONS
  case 75: RET(1); return;                            // SM_MOUSEWHEELPRESENT
  case 80: RET(1); return;                            // SM_CMONITORS
  case 36: case 37: RET(4); return;                   // SM_CXDOUBLECLK, SM_CYDOUBLECLK
  default: RET(0); return;                            // frames, captions, borders: the window has none
  }
}
IMP(user32, GetSystemMetricsForDpi) { imp_user32_GetSystemMetrics(c); }
// (hdc, clip rect, procedure, data): the procedure is called once, for the one monitor (its rectangle in guest memory)
IMP(user32, EnumDisplayMonitors) {
  static u64 r; if (!r) { r = (uptr)calloc(1, 16); M32(r + 8) = SCREEN_W; M32(r + 12) = SCREEN_H; }
  if (ARG(2)) rt_guest_call(c, ARG(2), HMONITOR1, ARG(0), r, ARG(3));
  RET(1);
}
IMP(user32, MonitorFromWindow) { RET(HMONITOR1); }
IMP(user32, MonitorFromPoint) { RET(HMONITOR1); }
IMP(user32, MonitorFromRect) { RET(HMONITOR1); }
// MONITORINFO(EXW): size, monitor rect (+4), work rect (+20), flags (+36: MONITORINFOF_PRIMARY), device name (+40, EX: 104 bytes)
IMP(user32, GetMonitorInfoW) {
  u64 m = ARG(1); u32 size = M32(m);
  if ((u32)ARG(0) != HMONITOR1 || (size != 40 && size != 104)) { RET(0); return; }
  memset((void *)GP(m + 4), 0, size - 4);
  M32(m + 12) = SCREEN_W; M32(m + 16) = SCREEN_H; M32(m + 28) = SCREEN_W; M32(m + 32) = SCREEN_H; M32(m + 36) = 1;
  if (size == 104) put_wide(m + 40, "\\\\.\\DISPLAY1", 32);
  RET(1);
}
IMP(user32, GetMonitorInfoA) {
  u64 m = ARG(1); u32 size = M32(m);
  if ((u32)ARG(0) != HMONITOR1 || (size != 40 && size != 72)) { RET(0); return; }
  memset((void *)GP(m + 4), 0, size - 4);
  M32(m + 12) = SCREEN_W; M32(m + 16) = SCREEN_H; M32(m + 28) = SCREEN_W; M32(m + 32) = SCREEN_H; M32(m + 36) = 1;
  if (size == 72) strcpy(GSTR(m + 40), "\\\\.\\DISPLAY1");
  RET(1);
}
// (device name or 0, index, DISPLAY_DEVICEW *, flags): one adapter with one monitor. DISPLAY_DEVICEW: size, name (+4),
// string (+68), state flags (+324), id (+328), key (+584); 840 bytes.
IMP(user32, EnumDisplayDevicesW) {
  u64 d = ARG(2);
  if (ARG(1) != 0 || !d || M32(d) < 840) { RET(0); return; }
  memset((void *)GP(d + 4), 0, 836);
  if (!ARG(0)) { put_wide(d + 4, "\\\\.\\DISPLAY1", 32); put_wide(d + 68, "PISCO WebGPU display", 128); M32(d + 324) = 0x1 | 0x4; put_wide(d + 328, "PCI\\VEN_0000&DEV_0000", 128); }
  else { put_wide(d + 4, "\\\\.\\DISPLAY1\\Monitor0", 32); put_wide(d + 68, "Generic PnP Monitor", 128); M32(d + 324) = 0x1 | 0x2; put_wide(d + 328, "MONITOR\\PSC0000", 128); }
  RET(1);
}
// (device, mode index or ENUM_CURRENT_SETTINGS / ENUM_REGISTRY_SETTINGS, DEVMODEW *): one mode, 1920x1080x32 at 60 Hz.
// DEVMODEW: size (+68), fields (+72), bits per pixel (+168), width (+172), height (+176), frequency (+184); 220 bytes.
IMP(user32, EnumDisplaySettingsW) {
  u32 i = (u32)ARG(1); u64 d = ARG(2);
  if (i != 0 && i < 0xFFFFFFFEu) { RET(0); return; }
  memset((void *)GP(d), 0, 220); put_wide(d, "PISCO WebGPU display", 32); M16(d + 68) = 220;
  M32(d + 72) = 0x40000 | 0x80000 | 0x100000 | 0x400000; M32(d + 168) = 32; M32(d + 172) = SCREEN_W; M32(d + 176) = SCREEN_H; M32(d + 184) = 60;
  RET(1);
}
IMP(user32, EnumDisplaySettingsExW) { imp_user32_EnumDisplaySettingsW(c); }
IMP(user32, ChangeDisplaySettingsW) { RET(0); }     // DISP_CHANGE_SUCCESSFUL: the mode stays what it is
IMP(user32, ChangeDisplaySettingsExW) { RET(0); }
// The display configuration API (monitor names): not there (ERROR_NOT_SUPPORTED); callers fall back to EnumDisplayDevices
IMP(user32, GetDisplayConfigBufferSizes) { RET(50); }
IMP(user32, QueryDisplayConfig) { RET(50); }
IMP(user32, DisplayConfigGetDeviceInfo) { RET(50); }
// (action, uint, pointer, flags): the work area is the screen; what else is asked is answered with nothing set
IMP(user32, SystemParametersInfoW) {
  u32 a = (u32)ARG(0); u64 p = ARG(2);
  if (a == 0x30 && p) { M32(p) = 0; M32(p + 4) = 0; M32(p + 8) = SCREEN_W; M32(p + 12) = SCREEN_H; }   // SPI_GETWORKAREA
  else if (a == 3 && p) { M32(p) = 6; M32(p + 4) = 10; M32(p + 8) = 1; }                          // SPI_GETMOUSE
  else if (a == 0x68 && p) M32(p) = 3;                                                            // SPI_GETWHEELSCROLLLINES
  else if (p && (a == 0x10 || a == 0x2A || a == 0x3A || a == 0x34 || a == 0x32)) M32(p) = 0;
  RET(1);
}
IMP(user32, GetDoubleClickTime) { RET(500); }
IMP(user32, MessageBeep) { RET(1); }
IMP(user32, SetProcessDPIAware) { RET(1); }
IMP(user32, SetProcessDpiAwarenessContext) { RET(1); }

// ---- the cursor: shown, free to leave the window; where the app puts it is where it is ----
static s32 cursor_shown;
IMP(user32, ShowCursor) { RET((u32)(cursor_shown += ARG(0) ? 1 : -1)); }   // the display count
IMP(user32, ClipCursor) { RET(1); }
IMP(user32, SetCursorPos) { RET(1); }
IMP(user32, SetCursor) { RET(0); }
// ---- raw input: devices can be registered; no WM_INPUT is ever sent, so there is no data to read ----
IMP(user32, RegisterRawInputDevices) { RET(1); }
IMP(user32, GetRawInputData) { if (ARG(3)) M32(ARG(3)) = 0; RET(0); }
// (lParam's scan code, buffer, size): the key's name, from its scan code: not known, an empty name
IMP(user32, GetKeyNameTextW) { if (ARG(2)) M16(ARG(1)) = 0; RET(0); }
IMP(gdi32, GetStockObject) { RET(0x80000000u + ((u32)ARG(0) & 0xFF)); }   // a handle nothing draws with

// ---- the machine ----
// MEMORYSTATUSEX: 8 GB, most of it free; the 128 TB address space of 64-bit Windows
IMP(kernel32, GlobalMemoryStatusEx) {
  u64 p = ARG(0); if (M32(p) != 64) { SET_LAST_ERROR(87); RET(0); return; }
  M32(p + 4) = 25; M64(p + 8) = 8ull << 30; M64(p + 16) = 6ull << 30; M64(p + 24) = 16ull << 30; M64(p + 32) = 14ull << 30;
  M64(p + 40) = 0x7FFFFFFE0000ull; M64(p + 48) = 0x7FFF00000000ull; M64(p + 56) = 0;
  RET(1);
}
// (idle, kernel, user FILETIMEs): the time since the start as the user's, nothing idle or in the kernel
IMP(kernel32, GetSystemTimes) {
  u64 ft = rt_uptime_us() * 10;
  if (ARG(0)) M64(ARG(0)) = 0;
  if (ARG(1)) M64(ARG(1)) = 0;
  if (ARG(2)) M64(ARG(2)) = ft;
  RET(1);
}
// (frames to skip, frames, buffer, hash): the lifted code keeps no frames to walk: none captured
IMP(kernel32, RtlCaptureStackBackTrace) { if (ARG(3)) M32(ARG(3)) = 0; RET(0); }
IMP(kernel32, SetConsoleTextAttribute) { RET(1); }
IMP(kernel32, SetConsoleCtrlHandler) { RET(1); }
IMP(kernel32, AttachConsole) { SET_LAST_ERROR(6); RET(0); }   // there is no parent console
// (buffer, &size): the machine's name, "PISCO"; the size without the zero
IMP(kernel32, GetComputerNameA) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } strcpy(GSTR(ARG(0)), "PISCO"); M32(ARG(1)) = 5; RET(1); }
IMP(kernel32, GetComputerNameW) { u32 n = M32(ARG(1)); if (n < 6) { M32(ARG(1)) = 6; SET_LAST_ERROR(111); RET(0); return; } put_wide(ARG(0), "PISCO", 6); M32(ARG(1)) = 5; RET(1); }
// (buffer, &size): the user, "player" (the base's C:\Users\player); the size with the zero
IMP(advapi32, GetUserNameA) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } strcpy(GSTR(ARG(0)), "player"); RET(1); }
IMP(advapi32, GetUserNameW) { u32 n = M32(ARG(1)); M32(ARG(1)) = 7; if (n < 7) { SET_LAST_ERROR(122); RET(0); return; } put_wide(ARG(0), "player", 7); RET(1); }
// Privileges: the process's token can't be opened (ERROR_ACCESS_DENIED); a caller goes on without large pages
IMP(advapi32, OpenProcessToken) { SET_LAST_ERROR(5); RET(0); }
IMP(advapi32, LookupPrivilegeValueW) { SET_LAST_ERROR(1313); RET(0); }   // ERROR_NO_SUCH_PRIVILEGE
IMP(advapi32, AdjustTokenPrivileges) { SET_LAST_ERROR(6); RET(0); }
// Event tracing: providers register (a handle that writes nowhere); sessions and traces can't be started (access denied)
IMP(advapi32, EventRegister) { if (ARG(3)) M64(ARG(3)) = 0x45540001; RET(0); }   // (guid, callback, context, &handle)
IMP(advapi32, EventUnregister) { RET(0); }
IMP(advapi32, EventSetInformation) { RET(0); }
IMP(advapi32, EventWriteTransfer) { RET(0); }
IMP(advapi32, EventWrite) { RET(0); }
IMP(advapi32, StartTraceA) { RET(5); }
IMP(advapi32, StartTraceW) { RET(5); }
IMP(advapi32, ControlTraceA) { RET(4201); }   // ERROR_WMI_INSTANCE_NOT_FOUND
IMP(advapi32, ControlTraceW) { RET(4201); }
IMP(advapi32, EnableTraceEx2) { RET(5); }
IMP(advapi32, TraceSetInformation) { RET(5); }
IMP(advapi32, OpenTraceA) { RET(~0ull); }      // INVALID_PROCESSTRACE_HANDLE
IMP(advapi32, OpenTraceW) { RET(~0ull); }
IMP(advapi32, ProcessTrace) { RET(6); }
IMP(advapi32, CloseTrace) { RET(6); }

// ---- the user's folders: under C:\Users\player (the base's), by KNOWNFOLDERID (its first 32 bits) ----
static const char *known_folder(u32 id) {
  switch (id) {
  case 0x3EB685DB: return "C:\\Users\\player\\AppData\\Roaming";   // FOLDERID_RoamingAppData
  case 0xF1B32785: return "C:\\Users\\player\\AppData\\Local";     // FOLDERID_LocalAppData
  case 0xFDD39AD0: return "C:\\Users\\player\\Documents";          // FOLDERID_Documents
  case 0xB4BFCC3A: return "C:\\Users\\player\\Desktop";            // FOLDERID_Desktop
  case 0x5E6C858F: return "C:\\Users\\player";                     // FOLDERID_Profile
  case 0x4C5C32FF: return "C:\\Users\\player\\Saved Games";        // FOLDERID_SavedGames
  case 0x374DE290: return "C:\\Users\\player\\Downloads";          // FOLDERID_Downloads
  case 0x62AB5D82: return "C:\\ProgramData";                       // FOLDERID_ProgramData
  default: return 0;
  }
}
// (folder id, flags, token, &path): the path in memory CoTaskMemFree gives back
IMP(shell32, SHGetKnownFolderPath) {
  const char *f = known_folder(M32(ARG(0)));
  if (!f) { MP(ARG(3)) = 0; RET(0x80070002u); return; }   // HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)
  MP(ARG(3)) = (uptr)rt_widen_guest(f); RET(0);
}
IMP(ole32, CoTaskMemFree) { free((void *)GP(ARG(0))); }
IMP(ole32, CoTaskMemAlloc) { RET((uptr)malloc(ARG(0) ? ARG(0) : 1)); }
// (GUID *): version 4, from the runtime's random numbers
IMP(ole32, CoCreateGuid) {
  u64 g = ARG(0); for (int i = 0; i < 16; i++) M8(g + i) = (u8)rand();
  M8(g + 7) = (M8(g + 7) & 0x0F) | 0x40; M8(g + 8) = (M8(g + 8) & 0x3F) | 0x80;
  RET(0);
}
IMP(ole32, PropVariantClear) { if (ARG(0)) memset((void *)GP(ARG(0)), 0, 16 + PTR_SIZE); RET(0); }

// ---- jobs: a process can't be put in one (only the app's own process is there) ----
IMP(kernel32, CreateJobObjectW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, AssignProcessToJobObject) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, SetInformationJobObject) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, TerminateJobObject) { SET_LAST_ERROR(6); RET(0); }

// ---- times and the environment ----
// SYSTEMTIME (year, month, weekday, day, hour, minute, second, ms; 16-bit each) to a FILETIME (100 ns since 1601)
IMP(kernel32, SystemTimeToFileTime) {
  u64 st = ARG(0); s64 y = M16(st), m = M16(st + 2), d = M16(st + 6);
  if (m < 1 || m > 12 || d < 1 || d > 31 || M16(st + 8) > 23 || M16(st + 10) > 59 || M16(st + 12) > 59 || M16(st + 14) > 999 || y < 1601) { SET_LAST_ERROR(87); RET(0); return; }
  y -= m <= 2; s64 era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  s64 days = era * 146097 + doe - 719468;   // days since 1970-01-01
  s64 s = days * 86400 + M16(st + 8) * 3600 + M16(st + 10) * 60 + M16(st + 12);
  M64(ARG(1)) = (u64)(s * 10000000 + (s64)M16(st + 14) * 10000 + 116444736000000000ll); RET(1);
}
// The environment is empty (GetEnvironmentVariableW finds nothing): its block is the two zeros that end it
IMP(kernel32, GetEnvironmentStringsW) { RET((uptr)calloc(1, 4)); }
IMP(kernel32, FreeEnvironmentStringsW) { free((void *)GP(ARG(0))); RET(1); }
IMP(kernel32, SetEnvironmentVariableW) { RET(1); }   // accepted, not kept
IMP(kernel32, SetHandleInformation) { RET(1); }
IMP(kernel32, ReadConsoleW) { SET_LAST_ERROR(6); RET(0); }   // there is no console to read
IMP(kernel32, FreeLibraryAndExitThread) { rt_thread_exit(c, (u32)ARG(1)); }   // the library stays

// ---- what this machine does not have, answered as Windows answers when it is not there, so the caller's fallback
// runs: other processes, pipes, completion ports, change notifications for folders, file mappings, links, the
// thread pool's timers and waits, other threads' contexts and the toolhelp list of threads ----
IMP(kernel32, CreateProcessW) { char *n = ARG(1) ? rt_narrow(GWSTR(ARG(1))) : ARG(0) ? rt_narrow(GWSTR(ARG(0))) : strdup(""); rt_log("kernel32: CreateProcess \"%s\": other programs are not started", n); free(n); SET_LAST_ERROR(2); RET(0); }
IMP(kernel32, GetExitCodeProcess) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, GetProcessIdOfThread) { RET(4); }
IMP(kernel32, InitializeProcThreadAttributeList) { if (ARG(3)) MP(ARG(3)) = 64; SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, UpdateProcThreadAttribute) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, DeleteProcThreadAttributeList) {}
IMP(kernel32, CreatePipe) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CreateNamedPipeW) { SET_LAST_ERROR(50); RET(~0ull); }   // INVALID_HANDLE_VALUE
IMP(kernel32, ConnectNamedPipe) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, CreateIoCompletionPort) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, GetQueuedCompletionStatus) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, PostQueuedCompletionStatus) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, GetOverlappedResult) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, CancelIo) { SET_LAST_ERROR(6); RET(0); }
IMP(kernel32, ReadDirectoryChangesW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, ReadDirectoryChangesExW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CreateFileMappingW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CreateSymbolicLinkW) { SET_LAST_ERROR(1314); RET(0); }   // ERROR_PRIVILEGE_NOT_HELD
IMP(kernel32, CreateHardLinkW) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, OpenSemaphoreW) { SET_LAST_ERROR(2); RET(0); }   // no named semaphore of another process
IMP(kernel32, CreateThreadpoolTimer) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, SetThreadpoolTimer) {}
IMP(kernel32, WaitForThreadpoolTimerCallbacks) {}
IMP(kernel32, CloseThreadpoolTimer) {}
IMP(kernel32, CreateThreadpoolWait) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, SetThreadpoolWait) {}
IMP(kernel32, CloseThreadpoolWait) {}
IMP(kernel32, OpenThread) { SET_LAST_ERROR(5); RET(0); }
IMP(kernel32, InitializeContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, CopyContext) { SET_LAST_ERROR(50); RET(0); }
IMP(kernel32, Thread32First) { SET_LAST_ERROR(18); RET(0); }   // ERROR_NO_MORE_FILES
IMP(kernel32, Thread32Next) { SET_LAST_ERROR(18); RET(0); }
IMP(kernel32, K32GetProcessImageFileNameA) { SET_LAST_ERROR(50); RET(0); }
