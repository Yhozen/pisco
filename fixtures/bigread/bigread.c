// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/bigread: a Windows program that reads its app's files back through the runtime's file system (rt/vfs.c:
// the host's read_file, by ranges), for tests/run.sh bigapp, a generated app of gigabytes (docs/images.md#large-apps),
// and tests/run.sh pagereads, what a page asks a web server for.
//   bigread [file...]                           each file, or every file below its folder when none is named:
//                                               "file <path> <size> <hash>", then "files <count> <bytes>"
//   bigread ranges <file> <offset> <length>...  those ranges of the file (SetFilePointerEx): "range <offset> <length> <hash>";
//                                               "-- <file> <offset> <length>..." after them: of another file, "in <file>" first
//   bigread overlapped <file> <offset> <length>...  the same ranges, each of at most 1 MiB, by a handle opened with
//                                               FILE_FLAG_OVERLAPPED: all asked for (ReadFile with an OVERLAPPED and its
//                                               event), then GetOverlappedResult of the last first: "overlapped <offset>
//                                               <length> <hash>", or "error <n>"
//   bigread size <file>                         its size by GetFileSizeEx, GetFileSize, GetFileAttributesEx,
//                                               FindFirstFile and by moving to its end: "size <n> <n> <n> <n> <n>", then
//                                               where SetFilePointer(Ex) says it stands: "at <n>..."
//   bigread once <file>                         the whole file with one ReadFile: "once <size> <hash>"
//   bigread stream <file> <offset> <length> <ms> that range as a video's player reads it, 64 KB and then <ms> of sleep:
//                                               "stream <offset> <length> <hash>", then "waits <ms>...", the reads that
//                                               took longer than 60 ms, in order
//   bigread ini                                 config.ini in its folder: read, "run=<n>" added, read again: "ini <lines> <last line>"
// <hash>: 32-bit FNV-1a over the bytes' 32-bit little-endian words, the last short word padded with zeros, in hex.
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char buf[1 << 20];
static unsigned long long files, bytes;

static unsigned fnv(unsigned h, const unsigned char *p, DWORD n) {
  DWORD i = 0;
  for (; i + 4 <= n; i += 4) { unsigned w; memcpy(&w, p + i, 4); h = (h ^ w) * 16777619u; }
  if (i < n) { unsigned w = 0; memcpy(&w, p + i, n - i); h = (h ^ w) * 16777619u; }
  return h;
}
static void fail(const char *what, const char *path) { printf("bigread: %s %s (%lu)\n", what, path, GetLastError()); fflush(stdout); ExitProcess(1); }
// `len` bytes of an open file from where it is (all of it when len is -1): their hash, and how many there were
static unsigned hash(HANDLE h, const char *path, long long len, unsigned long long *got) {
  unsigned x = 2166136261u; *got = 0;
  for (;;) {
    DWORD want = len < 0 || len - (long long)*got > (long long)sizeof buf ? sizeof buf : (DWORD)(len - (long long)*got), n = 0;
    if (want == 0) break;
    if (!ReadFile(h, buf, want, &n, 0)) fail("cannot read", path);
    if (n == 0) break;
    x = fnv(x, buf, n); *got += n;
  }
  return x;
}
static void one(const char *path) {
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  if (h == INVALID_HANDLE_VALUE) fail("cannot open", path);
  LARGE_INTEGER size; GetFileSizeEx(h, &size);
  unsigned long long got; unsigned x = hash(h, path, -1, &got); CloseHandle(h);
  if (got != (unsigned long long)size.QuadPart) { printf("bigread: %s: %llu bytes read, its size is %lld\n", path, got, size.QuadPart); ExitProcess(1); }
  char shown[MAX_PATH]; snprintf(shown, sizeof shown, "%s", path[0] == '.' && path[1] == '\\' ? path + 2 : path);
  for (char *c = shown; *c; c++) if (*c == '\\') *c = '/';
  printf("file %s %llu %08x\n", shown, got, x);
  files++; bytes += got;
}
static void walk(const char *dir) {
  char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%s\\*", dir);
  WIN32_FIND_DATAA f; HANDLE s = FindFirstFileA(pat, &f);
  if (s == INVALID_HANDLE_VALUE) return;
  do {
    if (!strcmp(f.cFileName, ".") || !strcmp(f.cFileName, "..")) continue;
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", dir, f.cFileName);
    if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) walk(p); else one(p);
  } while (FindNextFileA(s, &f));
  FindClose(s);
}

int main(int argc, char **argv) {
  if (argc == 3 && !strcmp(argv[1], "once")) {
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[2]);
    DWORD size = GetFileSize(h, 0), n = 0; unsigned char *all = malloc(size ? size : 1);
    if (!all || !ReadFile(h, all, size, &n, 0)) fail("cannot read", argv[2]);
    CloseHandle(h);
    printf("once %lu %08x\n", n, fnv(2166136261u, all, n));
  } else if (argc > 1 && !strcmp(argv[1], "ranges")) {
    if (argc < 5) { printf("bigread ranges <file> <offset> <length>...\n"); return 2; }
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[2]);
    for (int i = 3; i + 1 < argc; i += 2) {
      if (!strcmp(argv[i], "--")) {   // (another file: its name, then its first offset is at i + 2)
        CloseHandle(h); h = CreateFileA(argv[i + 1], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
        if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[i + 1]);
        printf("in %s\n", argv[i + 1]); continue;
      }
      LARGE_INTEGER at; at.QuadPart = _strtoi64(argv[i], 0, 10); long long len = _strtoi64(argv[i + 1], 0, 10);
      if (!SetFilePointerEx(h, at, 0, FILE_BEGIN)) fail("cannot seek in", argv[2]);
      unsigned long long got; unsigned x = hash(h, argv[2], len, &got);
      printf("range %lld %llu %08x\n", at.QuadPart, got, x);
    }
    CloseHandle(h);
  } else if (argc > 4 && !strcmp(argv[1], "overlapped")) {
    enum { MOST = 32 }; static OVERLAPPED o[MOST]; unsigned char *b[MOST]; DWORD e[MOST]; int n = 0;
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[2]);
    for (int i = 3; i + 1 < argc && n < MOST; i += 2, n++) {
      unsigned long long at = _strtoui64(argv[i], 0, 10); DWORD len = strtoul(argv[i + 1], 0, 10); b[n] = malloc(len);
      o[n].Offset = (DWORD)at; o[n].OffsetHigh = (DWORD)(at >> 32); o[n].hEvent = CreateEventA(0, TRUE, FALSE, 0);
      e[n] = ReadFile(h, b[n], len, 0, &o[n]) ? 0 : GetLastError(); if (e[n] == ERROR_IO_PENDING) e[n] = 0;
    }
    for (int i = n - 1; i >= 0; i--) {
      unsigned long long at = (unsigned long long)o[i].OffsetHigh << 32 | o[i].Offset; DWORD got = 0;
      if (!e[i] && !GetOverlappedResult(h, &o[i], &got, TRUE)) e[i] = GetLastError();
      if (e[i]) printf("overlapped %llu error %lu\n", at, e[i]); else printf("overlapped %llu %lu %08x\n", at, got, fnv(2166136261u, b[i], got));
      if (!e[i] && WaitForSingleObject(o[i].hEvent, 0) != WAIT_OBJECT_0) printf("its event is not set\n");
    }
    CloseHandle(h);
  } else if (argc == 3 && !strcmp(argv[1], "size")) {
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[2]);
    LARGE_INTEGER a, zero = {0}, end, to; DWORD high = 0, low = GetFileSize(h, &high); GetFileSizeEx(h, &a); SetFilePointerEx(h, zero, &end, FILE_END);
    WIN32_FILE_ATTRIBUTE_DATA d = {0}; GetFileAttributesExA(argv[2], GetFileExInfoStandard, &d); WIN32_FIND_DATAA f = {0}; FindClose(FindFirstFileA(argv[2], &f));
#define BOTH(hi, lo) ((unsigned long long)(hi) << 32 | (DWORD)(lo))
    printf("size %lld %llu %llu %llu %lld\nat", a.QuadPart, BOTH(high, low), BOTH(d.nFileSizeHigh, d.nFileSizeLow), BOTH(f.nFileSizeHigh, f.nFileSizeLow), end.QuadPart);
    to.QuadPart = -5000000000ll; SetFilePointerEx(h, to, &to, FILE_END); printf(" %lld", to.QuadPart);              // back over 4 GiB
    to.QuadPart = 4000000000ll; SetFilePointerEx(h, to, &to, FILE_CURRENT); printf(" %lld", to.QuadPart);           // on
    LONG up = 1; low = SetFilePointer(h, 7, &up, FILE_BEGIN); printf(" %llu", BOTH(up, low));                       // 4 GiB + 7
    up = -1; low = SetFilePointer(h, -8, &up, FILE_CURRENT); printf(" %llu", BOTH(up, low));                        // 4 GiB - 1
    DWORD n = 0; ReadFile(h, buf, 3, &n, 0); to.QuadPart = 0; SetFilePointerEx(h, to, &to, FILE_CURRENT); printf(" %lld\n", to.QuadPart);
    CloseHandle(h);
  } else if (argc == 6 && !strcmp(argv[1], "stream")) {
    HANDLE h = CreateFileA(argv[2], GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", argv[2]);
    LARGE_INTEGER at, f, a, b; at.QuadPart = _strtoi64(argv[3], 0, 10); long long len = _strtoi64(argv[4], 0, 10), got = 0;
    if (!SetFilePointerEx(h, at, 0, FILE_BEGIN)) fail("cannot seek in", argv[2]);
    static int waits[1000]; int nwaits = 0; unsigned x = 2166136261u; QueryPerformanceFrequency(&f);
    while (got < len) {
      DWORD n = 0, want = len - got < 65536 ? (DWORD)(len - got) : 65536;
      QueryPerformanceCounter(&a);
      if (!ReadFile(h, buf, want, &n, 0)) fail("cannot read", argv[2]);
      QueryPerformanceCounter(&b);
      int ms = (int)((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart); if (ms > 60 && nwaits < 1000) waits[nwaits++] = ms;
      if (!n) break;
      x = fnv(x, buf, n); got += n; Sleep((DWORD)atoi(argv[5]));
    }
    CloseHandle(h); printf("stream %lld %lld %08x\nwaits", at.QuadPart, got, x);
    for (int i = 0; i < nwaits; i++) printf(" %d", waits[i]);
    printf("\n");
  } else if (argc > 1 && !strcmp(argv[1], "ini")) {
    HANDLE h = CreateFileA("config.ini", GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open", "config.ini");
    DWORD n = 0; ReadFile(h, buf, sizeof buf - 64, &n, 0); buf[n] = 0;
    int runs = 0; for (char *p = (char *)buf; (p = strstr(p, "run=")); p += 4) runs++;
    char line[32]; int len = snprintf(line, sizeof line, "run=%d\r\n", runs + 1); DWORD put = 0;
    SetFilePointer(h, 0, 0, FILE_END);
    if (!WriteFile(h, line, (DWORD)len, &put, 0) || put != (DWORD)len) fail("cannot write", "config.ini");
    CloseHandle(h);
    h = CreateFileA("config.ini", GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) fail("cannot open again", "config.ini");
    n = 0; ReadFile(h, buf, sizeof buf - 1, &n, 0); buf[n] = 0; CloseHandle(h);
    int lines = 0; char *last = (char *)buf;
    for (char *p = (char *)buf; *p; p++) if (*p == '\n') { lines++; *p = 0; if (p[1]) last = p + 1; else break; }
    for (char *p = last; *p; p++) if (*p == '\r') *p = 0;
    printf("ini %d %s\n", lines, last);
  } else {
    if (argc > 1) for (int i = 1; i < argc; i++) one(argv[i]); else walk(".");
    printf("files %llu %llu\n", files, bytes);
  }
  fflush(stdout);
  return 0;
}
