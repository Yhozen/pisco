// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/file-waits: a Windows program whose threads use files while a read waits for the disk (or the server), for
// tests/file-waits.sh: a game streams its pack from some threads and saves, or opens a small file, on others. Each part
// starts a read of slow*.bin on another thread, which the test's host answers late, and does something else meanwhile.
// The 32-bit word at offset n of a slow file is n / 4 * 2654435761 + 7, so what is read is known by its place.
// Its lines: what the parts found, the same in every run; and "ms <part> <n>...", the times, which the test judges.
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <string.h>

#define K 1024
#define M (1024 * 1024)
static double now(void) { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000 / (double)f.QuadPart; }
// where the `n` bytes at p are from: the offset, or -1 when they are of no one place
static long long place(const unsigned char *p, unsigned n) {
  unsigned w; memcpy(&w, p, 4); unsigned first = (w - 7) * 244002641u;   // (2654435761's inverse: the word's number)
  for (unsigned i = 0; i < n / 4; i++) { memcpy(&w, p + i * 4, 4); if (w != (first + i) * 2654435761u + 7) return -1; }
  return (long long)first * 4;
}
static HANDLE file(const char *name, DWORD access, DWORD how, DWORD flags) {
  HANDLE h = CreateFileA(name, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0, how, flags, 0);
  if (h == INVALID_HANDLE_VALUE) { printf("cannot open %s: %lu\n", name, GetLastError()); fflush(stdout); ExitProcess(1); }
  return h;
}

// one read on a thread of its own: of 64 KB, at an offset (an OVERLAPPED) or from where the file stands
typedef struct { HANDLE h, thread, begun; long long at; int count; unsigned char b[64 * K]; DWORD got[4], error; BOOL ok; long long from[4]; double ms; volatile LONG over; } Read;
static Read reads[8]; static int by_nt;
NTSTATUS NTAPI NtReadFile(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
static DWORD WINAPI reader(void *arg) {
  Read *r = arg; r->ok = TRUE; double t = now(); SetEvent(r->begun);
  for (int i = 0; i < r->count && r->ok; i++) {
    if (by_nt) {
      IO_STATUS_BLOCK s = {0}; LARGE_INTEGER at; at.QuadPart = r->at; NTSTATUS e = NtReadFile(r->h, 0, 0, 0, &s, r->b, sizeof r->b, &at, 0);
      r->ok = e >= 0; r->got[i] = (DWORD)s.Information; r->from[i] = r->got[i] ? place(r->b, r->got[i]) : -2; continue;
    }
    OVERLAPPED o = {0}; o.Offset = (DWORD)r->at; o.OffsetHigh = (DWORD)(r->at >> 32); o.hEvent = r->at >= 0 ? CreateEventA(0, TRUE, FALSE, 0) : 0;
    r->ok = ReadFile(r->h, r->b, sizeof r->b, &r->got[i], r->at >= 0 ? &o : 0);
    if (!r->ok && GetLastError() == ERROR_IO_PENDING) r->ok = GetOverlappedResult(r->h, &o, &r->got[i], TRUE);
    r->error = r->ok ? 0 : GetLastError(); r->from[i] = r->got[i] ? place(r->b, r->got[i]) : -2; if (o.hEvent) CloseHandle(o.hEvent);
  }
  r->ms = now() - t; InterlockedExchange(&r->over, 1); return 0;
}
static Read *start(int i, HANDLE h, long long at, int count) {
  Read *r = &reads[i]; memset(r, 0, sizeof *r); r->h = h; r->at = at; r->count = count; r->begun = CreateEventA(0, TRUE, FALSE, 0);
  r->thread = CreateThread(0, 0, reader, r, 0, 0); return r;
}
static void under_way(Read *r) { WaitForSingleObject(r->begun, INFINITE); Sleep(60); }   // (the read is with the host by then)
static void done(Read *r) { WaitForSingleObject(r->thread, INFINITE); CloseHandle(r->thread); CloseHandle(r->begun); }
static void said(const char *what, Read *r) { printf("%s: read %s, %lu bytes from %lld\n", what, r->ok ? "well" : "ill", r->got[0], r->from[0]); }

static unsigned char small[4 * K];
enum { C_SIZE, C_READ, C_OPEN, C_WRITE, C_ATTRIBUTES, C_CLOSE, C_EVENT, CALLS };
static DWORD WINAPI signals(void *arg) { HANDLE *e = arg; while (WaitForSingleObject(e[0], INFINITE) == WAIT_OBJECT_0 && !e[2]) SetEvent(e[1]); return 0; }

typedef struct { HANDLE h; int id, wrong; volatile LONG *left; } Many;
static DWORD WINAPI many_reads(void *arg) {
  Many *m = arg; unsigned char *b = HeapAlloc(GetProcessHeap(), 0, 64 * K); unsigned x = 12345 + m->id;
  for (int i = 0; i < 200; i++) {
    x = x * 1103515245 + 12345; long long at = (x >> 8) % (4 * M - 64 * K) & ~3u; OVERLAPPED o = {0}; o.Offset = (DWORD)at; o.hEvent = CreateEventA(0, TRUE, FALSE, 0); DWORD got = 0;
    BOOL ok = ReadFile(m->h, b, 64 * K, 0, &o) || GetLastError() == ERROR_IO_PENDING; ok = ok && GetOverlappedResult(m->h, &o, &got, TRUE);
    if (!ok || got != 64 * K || place(b, got) != at) m->wrong++;
    CloseHandle(o.hEvent);
  }
  HeapFree(GetProcessHeap(), 0, b); InterlockedDecrement(m->left); return 0;
}

// a read with an event in its OVERLAPPED
typedef struct { HANDLE h, begun; OVERLAPPED o; BOOL ok; } Evented;
static DWORD WINAPI evented(void *arg) { Evented *v = arg; SetEvent(v->begun); v->ok = ReadFile(v->h, reads[0].b, 64 * K, 0, &v->o); return 0; }

int main(void) {
  DWORD n; double t;
  // the others: the longest of each call while a read waits. (Every file is opened and read once before: what a host
  // asks for the first time is another wait)
  HANDLE slow = file("slow.bin", GENERIC_READ, OPEN_EXISTING, 0), fast = file("fast.bin", GENERIC_READ, OPEN_EXISTING, 0), note = file("note.txt", GENERIC_WRITE, CREATE_ALWAYS, 0);
  ReadFile(fast, small, sizeof small, &n, 0); GetFileAttributesA("fast.bin");
  HANDLE e[3] = {CreateEventA(0, FALSE, FALSE, 0), CreateEventA(0, FALSE, FALSE, 0), 0}, pair = CreateThread(0, 0, signals, e, 0, 0);
  double longest[CALLS] = {0}; int rounds = 0; Read *r = start(0, slow, 0, 1); under_way(r);
#define TIMED(k, call) do { t = now(); call; t = now() - t; if (t > longest[k]) longest[k] = t; } while (0)
  while (!r->over) {
    LARGE_INTEGER size, zero = {0}; HANDLE h = 0; OVERLAPPED at = {0};
    TIMED(C_SIZE, GetFileSizeEx(fast, &size)); SetFilePointerEx(fast, zero, 0, FILE_BEGIN);
    TIMED(C_READ, ReadFile(fast, small, sizeof small, &n, 0));
    TIMED(C_OPEN, h = file("fast.bin", GENERIC_READ, OPEN_EXISTING, 0));
    TIMED(C_WRITE, WriteFile(note, "note", 4, &n, &at));
    TIMED(C_ATTRIBUTES, GetFileAttributesA("fast.bin"));
    TIMED(C_CLOSE, CloseHandle(h));
    TIMED(C_EVENT, { SetEvent(e[0]); WaitForSingleObject(e[1], INFINITE); });
    rounds++; Sleep(1);
  }
  done(r); said("others", r); printf("ms others %.0f", r->ms); for (int i = 0; i < CALLS; i++) printf(" %.0f", longest[i]); printf(" %d\n", rounds);
  e[2] = e[0]; SetEvent(e[0]); WaitForSingleObject(pair, INFINITE);

  // together: four reads by one handle at offsets of their own, each of a piece no one has read
  HANDLE many = file("slow.bin", GENERIC_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED); t = now();
  for (int i = 0; i < 4; i++) start(i, many, (long long)(i + 2) * M + 4096, 1);
  for (int i = 0; i < 4; i++) done(&reads[i]);
  t = now() - t; for (int i = 0; i < 4; i++) said("together", &reads[i]);
  printf("ms together %.0f\n", t); CloseHandle(many);

  // by ntdll's own call, as Rust's standard library reads: two threads at offsets of their own by one handle that is
  // not for overlapped reads, each in one step; and the handle closed meanwhile. (The offsets are more than 1 MiB
  // apart: in the page each read is a request of its own)
  HANDLE nt = file("slow7.bin", GENERIC_READ, OPEN_EXISTING, 0); by_nt = 1; start(0, nt, 4096, 1); start(1, nt, M + 8192, 1);
  under_way(&reads[0]); under_way(&reads[1]); CloseHandle(nt); for (int i = 0; i < 2; i++) { done(&reads[i]); said("by ntdll", &reads[i]); }
  by_nt = 0;

  // in turn: two threads read one handle from where it stands: each part is read once, and the file stands after them
  HANDLE turn = file("slow2.bin", GENERIC_READ, OPEN_EXISTING, 0); LARGE_INTEGER to = {0}, stands; to.QuadPart = M; SetFilePointerEx(turn, to, 0, FILE_BEGIN);
  start(0, turn, -1, 4); start(1, turn, -1, 4); done(&reads[0]); done(&reads[1]);
  int parts = 0, rising = 1; for (int i = 0; i < 2; i++) for (int k = 0; k < 4; k++) { long long at = reads[i].from[k] - M; if (at >= 0 && at % (64 * K) == 0 && at < 512 * K) parts |= 1 << at / (64 * K); if (k && reads[i].from[k] <= reads[i].from[k - 1]) rising = 0; }
  to.QuadPart = 0; SetFilePointerEx(turn, to, &stands, FILE_CURRENT); printf("in turn: parts %02x, each thread's %s, the file stands at %lld\n", parts, rising ? "rising" : "OUT OF ORDER", stands.QuadPart);
  CloseHandle(turn);

  // its event closed while it is read, and others made, one with the same handle: the read's end sets none of them
  { static Evented v; HANDLE other[8]; int same = 0, set = 0;
    v.h = file("slow3.bin", GENERIC_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED); v.begun = CreateEventA(0, TRUE, FALSE, 0); v.o.Offset = M + 512 * K; v.o.hEvent = CreateEventA(0, TRUE, FALSE, 0);
    HANDLE thread = CreateThread(0, 0, evented, &v, 0, 0); WaitForSingleObject(v.begun, INFINITE); Sleep(60); CloseHandle(v.o.hEvent);
    for (int i = 0; i < 8; i++) { other[i] = CreateEventA(0, TRUE, FALSE, 0); same += other[i] == v.o.hEvent; }
    WaitForSingleObject(thread, INFINITE); CloseHandle(thread); CloseHandle(v.begun); CloseHandle(v.h);
    for (int i = 0; i < 8; i++) { set += WaitForSingleObject(other[i], 0) == WAIT_OBJECT_0; CloseHandle(other[i]); }
    printf("its event closed: read %s, %lu bytes from %lld; of 8 events made meanwhile %d has its handle, %d set\n", v.ok ? "well" : "ill", (DWORD)v.o.InternalHigh, place(reads[0].b, 64 * K), same, set); }

  // closed by another thread while it is read; and closed with a deletion to do
  HANDLE h = file("slow.bin", GENERIC_READ, OPEN_EXISTING, 0); r = start(0, h, 6 * M + 8, 1); under_way(r);
  t = now(); BOOL closed = CloseHandle(h); double close_ms = now() - t; int before = !r->over;
  DWORD kind = GetFileType(h); done(r); said("closed", r); printf("closed: %d, then the handle is %s\n", closed, kind ? "STILL A FILE'S" : "no file's");
  h = file("slow3.bin", GENERIC_READ | DELETE, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE); r = start(0, h, M, 1); under_way(r); CloseHandle(h); done(r); said("closed and deleted", r);
  kind = GetFileAttributesA("slow3.bin"); printf("closed and deleted: the file is %s\n", kind == INVALID_FILE_ATTRIBUTES ? "gone" : "STILL THERE");

  // renamed by its handle, and by its name; deleted; opened to write and written: while it is read
  h = file("slow4.bin", GENERIC_READ | DELETE, OPEN_EXISTING, 0); r = start(0, h, M, 1); under_way(r);
  { struct { FILE_RENAME_INFO i; wchar_t more[32]; } v; memset(&v, 0, sizeof v); wcscpy(v.i.FileName, L"moved4.bin"); v.i.FileNameLength = 20;
    BOOL ok = SetFileInformationByHandle(h, FileRenameInfo, &v, sizeof v); done(r); said("renamed", r);
    to.QuadPart = 65536; SetFilePointerEx(h, to, 0, FILE_BEGIN); ReadFile(h, small, sizeof small, &n, 0);
    printf("renamed: %d, the handle reads on from %lld, the old name is %s, the new %s\n", ok, place(small, n), GetFileAttributesA("slow4.bin") == INVALID_FILE_ATTRIBUTES ? "gone" : "STILL THERE", GetFileAttributesA("moved4.bin") == INVALID_FILE_ATTRIBUTES ? "MISSING" : "there"); }
  CloseHandle(h);
  h = file("slow5.bin", GENERIC_READ, OPEN_EXISTING, 0); r = start(0, h, M, 1); under_way(r); BOOL gone = DeleteFileA("slow5.bin"); done(r); said("deleted", r); printf("deleted: %d, the file is %s\n", gone, GetFileAttributesA("slow5.bin") == INVALID_FILE_ATTRIBUTES ? "gone" : "STILL THERE"); CloseHandle(h);
  h = file("slow6.bin", GENERIC_READ, OPEN_EXISTING, 0); r = start(0, h, M, 1); under_way(r);
  { HANDLE w = file("slow6.bin", GENERIC_WRITE, OPEN_EXISTING, 0); to.QuadPart = M; SetFilePointerEx(w, to, 0, FILE_BEGIN); memset(small, 'w', sizeof small); WriteFile(w, small, sizeof small, &n, 0); CloseHandle(w); }
  done(r); said("written", r); memset(small, 0, sizeof small); to.QuadPart = M; SetFilePointerEx(h, to, 0, FILE_BEGIN); ReadFile(h, small, sizeof small, &n, 0); printf("written: the next read has %lu of '%c'\n", n, small[4095]); CloseHandle(h);
  printf("ms closed %.0f %d\n", close_ms, before);

  // many at once: 4 threads read plain.bin, by one handle, 200 times each at places of their own, while this one opens,
  // reads, writes, renames, closes and deletes other files
  HANDLE plain = file("plain.bin", GENERIC_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED), many4[4]; Many m[4]; volatile LONG left = 4; int bad = 0, own = 0;
  for (int i = 0; i < 4; i++) { m[i] = (Many){plain, i, 0, &left}; many4[i] = CreateThread(0, 0, many_reads, &m[i], 0, 0); }
  do {
    HANDLE w = file("own.txt", GENERIC_WRITE, CREATE_ALWAYS, 0); WriteFile(w, small, 1000, &n, 0); CloseHandle(w); char name[32]; wchar_t wide[32]; snprintf(name, sizeof name, "own%d.txt", own & 7); swprintf(wide, 32, L"own%d.txt", own & 7);
    if (!MoveFileExW(L"own.txt", wide, MOVEFILE_REPLACE_EXISTING)) bad++;
    w = file(name, GENERIC_READ, OPEN_EXISTING, 0); LARGE_INTEGER size; GetFileSizeEx(w, &size); if (size.QuadPart != 1000 || !ReadFile(w, small, sizeof small, &n, 0) || n != 1000) bad++; CloseHandle(w);
    if (own & 1 && !DeleteFileA(name)) bad++;
    w = file("plain.bin", GENERIC_READ, OPEN_EXISTING, 0); if (!ReadFile(w, small, sizeof small, &n, 0) || place(small, n) != 0) bad++; CloseHandle(w); memset(small, 'o', sizeof small); own++;
  } while (left);
  int wrong = 0; for (int i = 0; i < 4; i++) { WaitForSingleObject(many4[i], INFINITE); wrong += m[i].wrong; }
  printf("many at once: %d of 800 reads wrong, %d of the other thread's calls\n", wrong, bad); CloseHandle(plain);
  fflush(stdout); return 0;
}
