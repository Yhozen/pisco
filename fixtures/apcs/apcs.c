// SPDX-License-Identifier: GPL-2.0-or-later
// apcs.exe: what a DLL asks that waits for its threads and looks for another program (GOG's Galaxy64.dll): calls queued to a thread
// (QueueUserAPC) and the waits that make them, SignalObjectAndWait, a completion port's alertable wait; the service control manager and a
// service that is not there; an event of another program; the name of the program itself. expected.txt is Windows 11's, for a program without
// an administrator's rights (.github/workflows/answers-windows.yml runs it on Windows again, but for the services: its runner is one).
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
static int ran; static HANDLE done;
static void CALLBACK apc(ULONG_PTR p) { ran = ran * 10 + (int)p; }
static void CALLBACK sets(ULONG_PTR p) { ran = ran * 10 + 7; SetEvent((HANDLE)p); }
static void CALLBACK more(ULONG_PTR p) { ran = ran * 10 + (int)p; if (p < 5) QueueUserAPC(more, GetCurrentThread(), p + 1); }
static DWORD WINAPI sleeper(void *p) { SetEvent(done); DWORD r = SleepEx(INFINITE, TRUE); *(DWORD *)p = r; return 5; }
static DWORD WINAPI waiter(void *p) { SetEvent(done); DWORD r = WaitForSingleObjectEx((HANDLE)p, 10000, TRUE); return r; }
static DWORD WINAPI plain(void *p) { SetEvent(done); DWORD r = WaitForSingleObject((HANDLE)p, 200); r = r * 10 + ran; SleepEx(0, TRUE); return r * 10 + ran; }
static DWORD WINAPI first(void *p) { (void)p; return 100 + ran; }
static void sc(const char *what, DWORD access) { SetLastError(0); SC_HANDLE m = OpenSCManagerA(0, 0, access); printf("OpenSCManagerA %s: %s error %lu\n", what, m ? "a handle" : "0", GetLastError());
  if (!m) return;
  if (access != SC_MANAGER_CONNECT) { CloseServiceHandle(m); return; }
  SetLastError(0); SC_HANDLE s = OpenServiceA(m, "NoSuchServiceOfPisco", SERVICE_QUERY_STATUS); printf("  OpenServiceA of none: %d error %lu\n", s != 0, GetLastError());
  SetLastError(0); s = OpenServiceA(m, "", SERVICE_QUERY_STATUS); printf("  of no name: %d error %lu\n", s != 0, GetLastError());
  SetLastError(0); s = OpenServiceA(m, "a/b", SERVICE_QUERY_STATUS); printf("  of a bad name: %d error %lu\n", s != 0, GetLastError());
  SetLastError(0); s = OpenServiceA(m, 0, SERVICE_QUERY_STATUS); printf("  of NULL: %d error %lu\n", s != 0, GetLastError());
  SetLastError(0); printf("  close %d error %lu\n", CloseServiceHandle(m), GetLastError()); }
static void services(void) { sc("CONNECT", SC_MANAGER_CONNECT); sc("ENUMERATE", 4); sc("CREATE_SERVICE", 2); sc("LOCK", 8); sc("QUERY_LOCK", 0x10); sc("BOOT", 0x20); sc("ALL_ACCESS", SC_MANAGER_ALL_ACCESS); sc("GENERIC_READ", GENERIC_READ); sc("GENERIC_WRITE", GENERIC_WRITE); sc("GENERIC_EXECUTE", GENERIC_EXECUTE); sc("GENERIC_ALL", GENERIC_ALL); sc("0", 0); sc("MAXIMUM_ALLOWED", MAXIMUM_ALLOWED);
  SetLastError(0); SC_HANDLE m = OpenSCManagerA(0, "ServicesActive", 1); printf("ServicesActive: %d error %lu\n", m != 0, GetLastError()); SetLastError(0); m = OpenSCManagerA(0, "Other", 1); printf("Other: %d error %lu\n", m != 0, GetLastError());
  SetLastError(0); SC_HANDLE s = OpenServiceA(0, "x", 4); printf("OpenServiceA(0): %d error %lu\n", s != 0, GetLastError()); SERVICE_STATUS st; SetLastError(0); printf("QueryServiceStatus(0): %d error %lu\n", QueryServiceStatus(0, &st), GetLastError());
  SetLastError(0); printf("StartServiceA(0): %d error %lu\n", StartServiceA(0, 0, 0), GetLastError()); SetLastError(0); printf("ControlService(0): %d error %lu\n", ControlService(0, 1, &st), GetLastError()); SetLastError(0); printf("CloseServiceHandle(0): %d error %lu\n", CloseServiceHandle(0), GetLastError());
  HANDLE e = OpenEventA(EVENT_ALL_ACCESS, 0, "NoSuchEvent.pisco"); printf("OpenEventA none: %d error %lu\n", e != 0, GetLastError());
  CreateEventA(0, 0, 0, "Event.pisco"); e = OpenEventA(EVENT_ALL_ACCESS, 0, "Event.pisco"); printf("one of its own: %d\n", e != 0);
  char b[300]; DWORD n = 300; printf("QueryFullProcessImageNameA: %d", QueryFullProcessImageNameA(GetCurrentProcess(), 0, b, &n)); printf(" %d\n", n == strlen(b)); n = 3; printf("  too small: %d error %lu, %lu\n", QueryFullProcessImageNameA(GetCurrentProcess(), 0, b, &n), GetLastError(), n);
  }
int main(void) {
  done = CreateEventA(0, 0, 0, 0); HANDLE e = CreateEventA(0, 1, 0, 0), t; DWORD r, code;
  printf("nothing queued: SleepEx %lu", SleepEx(0, TRUE)); printf(", WaitForSingleObjectEx %lu\n", WaitForSingleObjectEx(e, 0, TRUE));
  printf("queued: %lu", QueueUserAPC(apc, GetCurrentThread(), 1)); QueueUserAPC(apc, GetCurrentThread(), 2); SleepEx(0, FALSE); printf(", not run by SleepEx(0, FALSE): %d", ran); r = WaitForSingleObject(e, 0); printf(" nor by a plain wait: %lu %d", r, ran);
  r = SleepEx(INFINITE, TRUE); printf("; SleepEx: 0x%lx, ran %d\n", r, ran); ran = 0;
  SetEvent(e); QueueUserAPC(apc, GetCurrentThread(), 3); r = WaitForSingleObjectEx(e, 1000, TRUE); printf("an event that is set, and a call: 0x%lx ran %d", r, ran); r = SleepEx(0, TRUE); printf(", then 0x%lx ran %d\n", r, ran); ran = 0;
  ResetEvent(e); QueueUserAPC(sets, GetCurrentThread(), (ULONG_PTR)e); r = WaitForSingleObjectEx(e, 1000, TRUE); printf("a call that sets the event: 0x%lx ran %d", r, ran); r = WaitForSingleObjectEx(e, 1000, TRUE); printf(", then 0x%lx\n", r); ResetEvent(e); ran = 0;
  QueueUserAPC(more, GetCurrentThread(), 1); r = SleepEx(0, TRUE); printf("a call that queues another: 0x%lx ran %d", r, ran); r = SleepEx(0, TRUE); printf(", then 0x%lx ran %d\n", r, ran); ran = 0;
  DWORD got = 0; t = CreateThread(0, 0, sleeper, &got, 0, 0); WaitForSingleObject(done, INFINITE); Sleep(50); printf("another thread in SleepEx: queued %lu", QueueUserAPC(apc, t, 4)); WaitForSingleObject(t, 5000); GetExitCodeThread(t, &code); printf(", it got 0x%lx, ran %d, ended %lu", got, ran, code);
  SetLastError(0); r = QueueUserAPC(apc, t, 4); printf("; to a thread that has ended: %lu error %lu\n", r, GetLastError()); CloseHandle(t); ran = 0;
  t = CreateThread(0, 0, waiter, e, 0, 0); WaitForSingleObject(done, INFINITE); Sleep(50); QueueUserAPC(apc, t, 6); WaitForSingleObject(t, 5000); GetExitCodeThread(t, &code); printf("in WaitForSingleObjectEx: 0x%lx, ran %d\n", code, ran); CloseHandle(t); ran = 0;
  t = CreateThread(0, 0, plain, e, 0, 0); WaitForSingleObject(done, INFINITE); Sleep(50); QueueUserAPC(apc, t, 1); WaitForSingleObject(t, 5000); GetExitCodeThread(t, &code); printf("in a plain wait, then SleepEx: %lu\n", code); CloseHandle(t); ran = 0;
  t = CreateThread(0, 0, first, 0, CREATE_SUSPENDED, 0); QueueUserAPC(apc, t, 8); ResumeThread(t); WaitForSingleObject(t, 5000); GetExitCodeThread(t, &code); printf("queued before the thread starts: %lu\n", code); CloseHandle(t); ran = 0;
  SetLastError(0); r = QueueUserAPC(apc, 0, 1); printf("no thread: %lu error %lu", r, GetLastError()); SetLastError(0); r = QueueUserAPC(apc, e, 1); printf("; an event: %lu error %lu\n", r, GetLastError());
  // SignalObjectAndWait
  HANDLE e2 = CreateEventA(0, 0, 0, 0); r = SignalObjectAndWait(e2, e2, 1000, FALSE); printf("SignalObjectAndWait: %lu", r); QueueUserAPC(apc, GetCurrentThread(), 1); r = SignalObjectAndWait(e2, e, 1000, TRUE); printf(", alertable 0x%lx ran %d, signalled %lu", r, ran, WaitForSingleObject(e2, 0)); ran = 0;
  HANDLE m = CreateMutexA(0, 1, 0), s = CreateSemaphoreA(0, 0, 1, 0); r = SignalObjectAndWait(m, e, 0, FALSE); printf(", a mutex let go: %lu", r); SetLastError(0); r = SignalObjectAndWait(m, e, 0, FALSE); printf(", one not held: 0x%lx error %lu", r, GetLastError()); r = SignalObjectAndWait(s, s, 0, FALSE); printf(", a semaphore: %lu", r);
  SetLastError(0); r = SignalObjectAndWait(GetCurrentThread(), e, 0, FALSE); printf(", a thread: 0x%lx error %lu\n", r, GetLastError());
  // a completion port's Ex, WSAWait
  HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, 0, 0, 0); OVERLAPPED_ENTRY oe[2]; ULONG k = 9; QueueUserAPC(apc, GetCurrentThread(), 2); SetLastError(0); r = GetQueuedCompletionStatusEx(port, oe, 2, &k, 1000, TRUE); printf("GetQueuedCompletionStatusEx: %lu error %lu, %lu, ran %d\n", r, GetLastError(), k, ran); ran = 0;
  services(); fflush(stdout); return 0;
}
