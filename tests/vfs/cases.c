// SPDX-License-Identifier: GPL-2.0-or-later
// tests/vfs: rt/vfs.c by itself, built as an app's runtime is (wasm32, a 32-bit guest) and run in Node with a host of
// its own (host.mjs): what a program of fixtures/ cannot set up. One case a run, named by the first argument:
//   image    an app from an image, its exe in C:\App\Bin (SW_EXE): the current folder moved by its real name, by "..",
//            to the drive's root; each name must open what its full name (GetFullPathName) opens
//   title    the same for an app whose folder is known as C:\title alone
//   room     a file of the folder, a kept file and one of 4 GiB opened for writing with no block of memory large
//            enough for their bytes: the open must fail, and the host must never be asked to copy to no block
//   fits     the same file opened with room for it
//   grow     a file written a MiB at a time, and a write refused at an offset
//   temp     files written and deleted, each under a new name
//   kept     what the host is told to keep: a file renamed onto its own name, a folder renamed with a kept file in it;
//            a folder with an open file below it and a drive's root, which are not renamed or removed
#include "rt.h"
#include "vfs.h"
#include <stdio.h>
#include <stdarg.h>
#define MiB (1u << 20)
int rt_trace = 0;
void rt_log(const char *fmt, ...) { va_list a; va_start(a, fmt); printf("  log: "); vprintf(fmt, a); printf("\n"); va_end(a); }

static void where(void) { char c[1024]; vfs_cwd(c, sizeof c); printf("    the current folder: %s\n", c); }
static const char *what(const char *n) { u64 s = 0; u32 k = vfs_stat(n, &s); return k == 1 ? "a file" : k == 2 ? "a folder" : "not there"; }
// a name: the path it opens, and its full name when that opens another
static void name(const char *n) {
  char full[1100] = "", p1[1024] = "(no path)", p2[1024] = "(no path)";
  vfs_full(n, full, sizeof full); vfs_path(n, p1, sizeof p1); vfs_path(full, p2, sizeof p2);
  printf("    %s is %s, %s; in full %s", n, p1, what(n), full);
  if (strcmp(p1, p2)) printf(", WHICH IS %s, %s", p2, what(full));
  printf("\n");
}
static void go(const char *to) { u32 e = vfs_chdir(to); printf("  SetCurrentDirectory(%s): %u\n", to, e); where(); }
static int put(const char *g, const char *text) { u32 e; VFile *f = vfs_open(g, 0x40000000u, 2, &e); if (!f) return (int)e; vfs_write(f, text, strlen(text)); vfs_close(f); return 0; }
static void show(const char *g) {
  u64 s = 0; u32 k = vfs_stat(g, &s), e;
  if (k != 1) { printf("    %s: %s\n", g, k == 2 ? "a folder" : "not there"); return; }
  VFile *f = vfs_open(g, 0x80000000u, 3, &e); char b[64] = {0}; s64 n = f ? vfs_read(f, b, 63) : -1; if (f) vfs_close(f);
  printf("    %s: a file, %llu bytes \"%.*s\"\n", g, s, (int)(n > 0 ? n : 0), b);
}
static void first4(VFile *f) { u8 b[4] = {0}; *vfs_pos(f) = 0; s64 n = vfs_read(f, b, 4); printf("%lld bytes read: %02x %02x %02x %02x", n, b[0], b[1], b[2], b[3]); }
static u8 piece[MiB];

int main(int argc, char **argv) {
  const char *c = argc > 1 ? argv[1] : ""; u32 e = 0;
  setvbuf(stdout, 0, _IONBF, 0);
  if (!strcmp(c, "image")) {
    printf("image: an app from an image, its exe in C:\\App\\Bin\n");
    go("C:\\App\\Bin"); name("x.dll"); name("..\\Data\\a.pak"); name("data\\a.txt");
    go(".."); name("Data\\a.pak"); name("Bin\\x.dll");
    go("Bin\\data"); name("a.txt"); name("..\\x.dll"); name("C:a.txt"); name("..\\..\\Data\\a.pak");
    go("\\"); name("readme.txt"); name("App\\Data\\a.pak");
    go("//data");
    go("\\\\?\\C:\\App\\Data"); name("a.pak");
    go("C:\\title\\data"); name("a.txt"); name("..\\..\\x.dll");
  } else if (!strcmp(c, "title")) {
    printf("title: an app whose folder is C:\\title\n");
    where(); name("readme.txt"); name("C:readme.txt"); name("..\\readme.txt");
    go("data"); name("a.txt"); name("C:a.txt"); name("..\\readme.txt"); name("S:a.sav"); name("\\\\?\\C:\\title\\readme.txt");
    go(".."); name("readme.txt");
    go(".."); name("data\\a.txt");
    go("nothing");
    go("readme.txt");
    go("S:\\"); name("a.sav"); name("C:readme.txt"); name("S:a.sav");
    go("C:\\title\\data\\"); name("a.txt");
    go("\\"); name("readme.txt");
    go("\\data"); name("a.txt"); go("C:\\title"); go("\\app\\data"); name("a.pak"); go("\\nothing"); go("\\");   // (the folder's own `data`, as CreateFile("\\data\\a.txt") opens it; one only the drive has; one nobody has)
    go("//data"); name("readme.txt");
  } else if (!strcmp(c, "room") || !strcmp(c, "fits")) {
    int take = !strcmp(c, "room") ? 200 : 20; u64 size = 0; vfs_stat("big.dat", &size);
    void *held = malloc((size_t)take * MiB);
    printf("%s: %d MiB of the memory's 256 %s; big.dat, a file of the folder, has %llu bytes\n", c, take, held ? "taken" : "REFUSED", size);
    VFile *f = vfs_open("big.dat", 0xC0000000u, 3, &e);   // GENERIC_READ | GENERIC_WRITE, OPEN_EXISTING
    printf("  opened to read and write: %s, error %u", f ? "a handle" : "no handle", e); if (f) { printf("; "); first4(f); vfs_close(f); } printf("\n");
    if (!strcmp(c, "fits")) return 0;
    f = vfs_open("big.dat", 0x80000000u, 3, &e);
    printf("  opened to read: %s, error %u; ", f ? "a handle" : "no handle", e); if (f) first4(f); printf("\n");
    if (f) { s64 w = vfs_write(f, "x", 1); int t = vfs_truncate(f, 1); vfs_close(f); printf("  written through that handle: %lld; made 1 byte long: %d\n", w, t); }
    e = vfs_rename("big.dat", "T:\\big.dat", 0); printf("  renamed to T:\\big.dat: error %u; big.dat is %s\n", e, what("big.dat"));
    f = vfs_open("S:\\kept.dat", 0xC0000000u, 3, &e);
    printf("  S:\\kept.dat, a kept file of as many bytes, opened to read and write: %s, error %u\n", f ? "a handle" : "no handle", e); if (f) vfs_close(f);
    f = vfs_open("S:\\kept.dat", 0x80000000u, 3, &e);
    printf("  opened to read: %s, error %u; ", f ? "a handle" : "no handle", e); if (f) { first4(f); vfs_close(f); } printf("\n");
    vfs_stat("huge.dat", &size); f = vfs_open("huge.dat", 0xC0000000u, 3, &e);
    printf("  huge.dat, %llu bytes, opened to read and write: %s, error %u\n", size, f ? "a handle" : "no handle", e); if (f) vfs_close(f);
    f = vfs_open("big.dat", 0x40000000u, 2, &e);   // GENERIC_WRITE, CREATE_ALWAYS: none of its bytes are wanted
    printf("  big.dat made again (CREATE_ALWAYS): %s, error %u, %llu bytes\n", f ? "a handle" : "no handle", e, f ? vfs_size(f) : 0);
    if (f) { s64 w = vfs_write(f, "new", 3); vfs_close(f); printf("  3 bytes written to it: %lld\n", w); show("big.dat"); }
  } else if (!strcmp(c, "grow")) {
    printf("grow: a file written a MiB at a time, in a memory of at most %s MiB\n", argc > 2 ? argv[2] : "?");
    VFile *f = vfs_open("T:\\grow.bin", 0xC0000000u, 2, &e); u32 n = 0, want = argc > 3 ? (u32)atoi(argv[3]) : 0;
    while (vfs_write(f, piece, MiB) == MiB) n++;
    printf("  %s MiB or more written before there was no room: %s\n", argc > 3 ? argv[3] : "?", n >= want ? "yes" : "NO");
    if (n < want) printf("  (%u MiB)\n", n);
    printf("  the file then has what was written, and stands at its end: %s\n", vfs_size(f) == (u64)n * MiB && *vfs_pos(f) == (u64)n * MiB ? "yes" : "NO");
    vfs_close(f); vfs_remove("T:\\grow.bin", 0);
    f = vfs_open("T:\\end.bin", 0xC0000000u, 2, &e); vfs_write(f, "abcd", 4);
    s64 r1 = vfs_write_at(f, 0x40000000ull, "x", 1); u64 p1 = *vfs_pos(f); s64 r2 = vfs_write_at(f, 0x7FFFFFFFull, "x", 1); u64 p2 = *vfs_pos(f);
    printf("  a write of 1 byte at 1 GiB: %lld, the file stands at %llu; at 2 GiB less 1: %lld, the file stands at %llu; it has %llu bytes\n", r1, p1, r2, p2, vfs_size(f));
    s64 r3 = vfs_write_at(f, 6, "gh", 2); printf("  a write of 2 at 6: %lld, the file stands at %llu", r3, *vfs_pos(f)); vfs_close(f); printf("\n"); show("T:\\end.bin");
  } else if (!strcmp(c, "temp")) {
    int i, files = 40; char g[64];
    for (i = 1; i <= files; i++) {
      snprintf(g, sizeof g, "T:\\tmp%03d.bin", i); VFile *f = vfs_open(g, 0xC0000000u, 2, &e); int ok = 1;
      for (int k = 0; k < 8 && ok; k++) ok = vfs_write(f, piece, MiB) == MiB;
      vfs_close(f); u32 r = vfs_remove(g, 0);
      if (!ok || r) { printf("temp: file %d of 8 MiB had no room (deleting it: error %u)\n", i, r); break; }
    }
    if (i > files) printf("temp: %d files of 8 MiB written and deleted, each before the next, in a memory of at most 256 MiB\n", files);
    put("T:\\again.txt", "first"); vfs_remove("T:\\again.txt", 0); put("T:\\again.txt", "second"); show("T:\\again.txt");
    VFile *f = vfs_open("T:\\open.txt", 0xC0000000u, 2, &e); vfs_write(f, "before", 6); e = vfs_remove("T:\\open.txt", 0);
    s64 w = vfs_write_at(f, 0, "after", 5); printf("  a file deleted while it is open: error %u; then 5 bytes written through its handle: %lld\n", e, w); vfs_close(f); show("T:\\open.txt");
  } else if (!strcmp(c, "kept")) {
    printf("kept: what the host is told to keep\n");
    show("S:\\small.sav");
    e = vfs_rename("S:\\small.sav", "S:\\small.sav", 1); printf("  S:\\small.sav renamed onto its own name, replacing: error %u\n", e); show("S:\\small.sav");
    e = vfs_rename("S:\\small.sav", "S:\\SMALL.SAV", 0); printf("  onto its name in capitals, not replacing: error %u\n", e); show("S:\\small.sav");
    int w = put("S:\\a.dat", "another"); u32 e1 = vfs_rename("S:\\a.dat", "S:\\small.sav", 0), e2 = vfs_rename("S:\\a.dat", "S:\\small.sav", 1);
    printf("  S:\\a.dat written: error %d; renamed onto S:\\small.sav, not replacing: error %u; replacing: error %u\n", w, e1, e2);
    show("S:\\small.sav"); show("S:\\a.dat");
    VFile *k = vfs_open("S:\\profile\\slot1.sav", 0x80000000u, 3, &e); e2 = vfs_rename("S:\\profile", "S:\\player", 0); char kb[16] = {0}; s64 kn = k ? vfs_read(k, kb, 15) : -1; if (k) vfs_close(k);
    printf("  the folder S:\\profile renamed while slot1.sav, kept in it, is open for reading: error %u; that handle then reads %lld bytes \"%s\"\n", e2, kn, kb);
    e1 = vfs_mkdir("S:\\profile\\notes"); w = put("S:\\profile\\notes\\n.txt", "a note"); e = vfs_rename("S:\\profile", "S:\\player", 0);
    printf("  the folder S:\\profile, with slot1.sav kept in it and notes\\n.txt written now (error %u, %d), renamed S:\\player: error %u\n", e1, w, e);
    show("S:\\player"); show("S:\\player\\slot1.sav"); show("S:\\player\\notes\\n.txt"); show("S:\\profile"); show("S:\\profile\\slot1.sav"); show("S:\\profile\\notes\\n.txt");
    e = vfs_rename("S:\\player", "T:\\player", 0); printf("  S:\\player renamed T:\\player, where nothing is kept: error %u\n", e); show("T:\\player\\slot1.sav"); show("S:\\player\\slot1.sav");
    e = vfs_rename("data", "data2", 0); printf("  the folder data, of the app's own files, renamed: error %u\n", e); show("data\\a.txt"); show("data2");
    e1 = vfs_mkdir("T:\\e"); e = vfs_rename("T:\\e", "T:\\f", 0); printf("  an empty folder T:\\e made (error %u) and renamed T:\\f: error %u\n", e1, e); show("T:\\e"); show("T:\\f");
    e1 = vfs_rename("T:\\f", "T:\\player", 1); e2 = vfs_rename("T:\\player\\slot1.sav", "T:\\f", 1);
    printf("  T:\\f renamed onto the folder T:\\player, replacing: error %u; T:\\player\\slot1.sav onto the folder T:\\f, replacing: error %u\n", e1, e2);
    e = vfs_rename("T:\\player", "T:\\player\\notes\\player", 0); printf("  T:\\player renamed into itself: error %u\n", e);
    VFile *f = vfs_open("T:\\player\\notes\\n.txt", 0xC0000000u, 3, &e); e1 = vfs_rename("T:\\player", "T:\\q", 0); if (f) vfs_close(f);
    f = vfs_open("T:\\player\\notes\\n.txt", 0x80000000u, 3, &e); e2 = vfs_rename("T:\\player", "T:\\q", 0); char rb[16] = {0}; s64 rn = f ? vfs_read(f, rb, 15) : -1; if (f) vfs_close(f);
    u32 closed = vfs_rename("T:\\player", "T:\\q", 0);
    printf("  T:\\player renamed T:\\q with a file below it open for writing: error %u; open for reading: error %u, and that handle then reads %lld bytes \"%s\"; with it closed: error %u\n", e1, e2, rn, rb, closed); show("T:\\q\\notes\\n.txt");
    e = vfs_chdir("T:\\q\\notes"); e1 = vfs_rename("T:\\q", "T:\\r", 0); e2 = vfs_remove("T:\\q\\notes", 1);
    printf("  SetCurrentDirectory(T:\\q\\notes): %u; T:\\q renamed: error %u; T:\\q\\notes removed: error %u\n", e, e1, e2);
    e = vfs_chdir("T:\\"); e1 = vfs_remove("T:\\q", 1); printf("  SetCurrentDirectory(T:\\): %u; T:\\q removed with what it holds: error %u\n", e, e1);
    e = vfs_remove("T:\\q\\notes\\n.txt", 0); e1 = vfs_remove("T:\\q\\notes", 1); e2 = vfs_remove("T:\\q\\slot1.sav", 0); u32 e3 = vfs_remove("T:\\q", 1);
    printf("  its file, its folder, its other file, then T:\\q: error %u, %u, %u, %u\n", e, e1, e2, e3); show("T:\\q");
    e = vfs_remove("C:\\title\\data", 1); printf("  the folder C:\\title\\data, which holds a file of the app's own, removed: error %u\n", e);
    e = vfs_remove("C:\\title\\data\\a.txt", 0); e1 = vfs_remove("C:\\title\\data", 1); printf("  that file deleted: error %u; then the folder: error %u\n", e, e1); show("C:\\title\\data");
    w = put("X:\\one.txt", "here"); e = vfs_remove("X:\\", 1); vfs_remove("X:\\one.txt", 0); e1 = vfs_remove("X:\\", 1); e2 = vfs_rename("X:\\", "S:\\moved", 0); w = put("X:\\two.txt", "here");
    printf("  X:\\, a drive's root, removed with a file in it: error %u; with nothing in it: error %u; renamed S:\\moved: error %u; X:\\ is then %s; a file made there: error %d\n", e, e1, e2, what("X:\\"), w);
  } else { printf("no case %s\n", c); return 1; }
  return 0;
}
