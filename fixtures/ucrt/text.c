// SPDX-License-Identifier: GPL-2.0-or-later
// Text-mode streams: a line feed written is CR LF, CR LF read is a line feed, Ctrl-Z is the end; "b", _set_fmode and
// _setmode turn that off, "t" on. What it prints is what it prints under Wine
// (expected-text.txt; build.sh says how it is made).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include <wchar.h>
#include <process.h>
#include <windows.h>
static void hex(const char *what, const char *p, int n) {
  printf("%s: %d", what, n); for (int i = 0; i < n; i++) if (p[i] >= 32 && p[i] < 127) printf(" %c", p[i]); else printf(" %02x", (unsigned char)p[i]); puts("");
}
static void file(const char *what) { char b[256]; FILE *f = fopen("text.txt", "rb"); int n = (int)fread(b, 1, sizeof b, f); fclose(f); hex(what, b, n); }
static void put(const char *p, int n) { FILE *f = fopen("text.txt", "wb"); fwrite(p, 1, n, f); fclose(f); }
#define PUT(s) put(s, sizeof s - 1)
// two threads write lines to one stream: each line stays whole
static FILE *both; static volatile LONG here;
static unsigned __stdcall lines(void *what) { char l[12]; memset(l, *(char *)what, 10); l[10] = '\n'; l[11] = 0; InterlockedIncrement(&here); while (here < 2) Sleep(0); for (int i = 0; i < 2000; i++) fputs(l, both); return 0; }
static void threads(void) {
  both = fopen("text.txt", "w"); HANDLE t[2] = {(HANDLE)_beginthreadex(0, 0, lines, "a", 0, 0), (HANDLE)_beginthreadex(0, 0, lines, "b", 0, 0)};
  WaitForMultipleObjects(2, t, TRUE, INFINITE); fclose(both); both = fopen("text.txt", "rb"); char l[12]; int whole = 0, other = 0;
  while (fread(l, 1, 12, both) == 12) if ((l[0] == 'a' || l[0] == 'b') && !memcmp(l, l + 1, 9) && l[10] == '\r' && l[11] == '\n') whole++; else other++;
  fclose(both); printf("two threads: %d lines whole, %d not\n", whole, other);
}
int main(void) {
  char b[256]; FILE *f; int n;
  f = fopen("text.txt", "w"); n = fprintf(f, "one\n%d\r\n", 2); fputs("three\n", f); fputc('\n', f); n += 100 * (int)fwrite("a\nb", 1, 3, f); fclose(f); printf("written: %d\n", n); file("w");
  f = fopen("text.txt", "wt"); fputs("t\n", f); fclose(f); file("wt");
  f = fopen("text.txt", "at"); fputs("more\n", f); fclose(f); file("at");
  f = fopen("text.txt", "wb"); fputs("b\n", f); fclose(f); file("wb");
  f = fopen("text.txt", "w"); fputws(L"wide\n", f); fclose(f); file("fputws");

  PUT("[Paths]\r\nCD = .\r\nlone\rcr\r\r\nend");
  f = fopen("text.txt", "r"); while (fgets(b, sizeof b, f)) hex("fgets", b, (int)strlen(b)); printf("eof %d\n", feof(f) != 0); fclose(f);
  f = fopen("text.txt", "r"); n = (int)fread(b, 1, sizeof b, f); hex("fread", b, n); fclose(f);
  f = fopen("text.txt", "r"); for (n = 0; (b[n] = (char)fgetc(f)), !feof(f); n++) {} hex("fgetc", b, n); fclose(f);
  f = fopen("text.txt", "r"); while ((n = (int)fread(b, 1, 8, f)) > 0) hex("fread by 8", b, n); fclose(f);
  f = fopen("text.txt", "rb"); n = (int)fread(b, 1, sizeof b, f); hex("rb", b, n); fclose(f);
  f = fopen("text.txt", "r"); int v = -1; n = fscanf(f, "[%[^]]] CD = %s", b, b + 100); printf("fscanf: %d \"%s\" \"%s\"\n", n, b, b + 100); fgetc(f); fgets(b, sizeof b, f); hex("after it", b, (int)strlen(b)); fclose(f);
  f = fopen("text.txt", "r"); fseek(f, 9, SEEK_SET); fgets(b, sizeof b, f); hex("fseek 9", b, (int)strlen(b)); fseek(f, 0, SEEK_END); printf("size by ftell: %ld\n", ftell(f)); fclose(f);
  PUT("12\r\n34\r\n"); f = fopen("text.txt", "r"); while (fscanf(f, "%d", &v) == 1) printf("number %d\n", v); fclose(f);
  PUT("ab\r\n\x1a""cd\r\n"); f = fopen("text.txt", "r"); n = (int)fread(b, 1, sizeof b, f); hex("ctrl-z", b, n); printf("eof %d\n", feof(f) != 0); fclose(f);
  PUT("\r\r\r\n\n\r"); f = fopen("text.txt", "r"); n = (int)fread(b, 1, sizeof b, f); hex("crs", b, n); fclose(f);

  _set_fmode(_O_BINARY); f = fopen("text.txt", "w"); fputs("m\n", f); fclose(f); file("_fmode binary"); f = fopen("text.txt", "wt"); fputs("m\n", f); fclose(f); file("_fmode binary, wt"); _set_fmode(_O_TEXT);
  f = fopen("text.txt", "w"); fputs("x\n", f); fflush(f); n = _setmode(_fileno(f), _O_BINARY); fputs("y\n", f); fflush(f); v = _setmode(_fileno(f), _O_TEXT); fputs("z\n", f); fclose(f); printf("_setmode: %x, then %x\n", n, v); file("_setmode");
  f = freopen("text.txt", "wb", fopen("text.txt", "w")); fputs("r\n", f); fclose(f); file("freopen wb");
  // descriptors: _open's mode, what _dup and _fdopen make of it
  int d = _open("text.txt", _O_CREAT | _O_TRUNC | _O_WRONLY, 0600); n = _write(d, "o\n", 2); v = _dup(d); n += 10 * _write(v, "d\n", 2); _close(v); f = _fdopen(d, "w"); fputs("s\n", f); fclose(f); printf("_write: %d\n", n); file("_open");
  d = _open("text.txt", _O_TRUNC | _O_WRONLY | _O_BINARY); n = _write(d, "o\n", 2); f = _fdopen(d, "w"); fputs("s\n", f); fclose(f); file("_open binary");
  PUT("ab\r\nc\r\r\n\x1a""d"); d = _open("text.txt", _O_RDONLY); n = _read(d, b, 9); hex("_read", b, n); _close(d);
  d = _open("text.txt", _O_RDONLY | _O_BINARY); n = _read(d, b, 9); hex("_read binary", b, n); _close(d);
  // the mode's other ways in: _fmode itself, _dup2, a stream on a descriptor of the other mode, r+ and a+
  _fmode = _O_BINARY; f = fopen("text.txt", "w"); fputs("v\n", f); fclose(f); file("_fmode = binary"); _fmode = _O_TEXT;
  d = _open("text.txt", _O_TRUNC | _O_WRONLY | _O_TEXT); v = _open("other.txt", _O_CREAT | _O_TRUNC | _O_WRONLY | _O_BINARY, 0600); _write(v, "x\n", 2); n = _dup2(d, v); _write(v, "2\n", 2); _close(v); _close(d); printf("_dup2: %d\n", n); file("_dup2 of a text one"); remove("other.txt");
  PUT("ab\r\ncd\r\n"); f = fopen("text.txt", "r+"); fgets(b, sizeof b, f); fseek(f, 0, SEEK_END); fputs("ef\n", f); fclose(f); file("r+");
  f = fopen("text.txt", "a+"); fputs("gh\n", f); fseek(f, 0, SEEK_SET); n = (int)fread(b, 1, sizeof b, f); hex("a+", b, n); fclose(f);
  // wide characters, one byte each in a text stream and two in a binary one. UTF-16 may have a byte 26: no end
  PUT("ab\r\nc"); f = fopen("text.txt", "r"); for (n = 0; (v = fgetwc(f)) != WEOF; n++) b[n] = (char)v; hex("fgetwc", b, n); fclose(f);
  f = fopen("text.txt", "wb"); fputws(L"w\n", f); fclose(f); file("fputws, wb");
  put("A\0\x1a\4B\0", 6); f = fopen("text.txt", "r, ccs=UTF-16LE"); n = (int)fread(b, 1, sizeof b, f); hex("UTF-16", b, n); fclose(f);
  PUT("a\r\nb"); f = fopen("text.txt", "rb, ccs=UTF-8"); n = (int)fread(b, 1, sizeof b, f); hex("UTF-8, rb", b, n); fclose(f);
  // fscanf at a Ctrl-Z stays there, and reads a line end that lies across what it reads at a time
  static char big[9000]; memset(big, 'X', sizeof big); big[0] = 26; put(big, sizeof big); f = fopen("text.txt", "r"); n = fscanf(f, "%99s", b); v = fgetc(f); printf("at a Ctrl-Z: fscanf %d, then fgetc %d\n", n, v); fclose(f);
  memset(big, ' ', sizeof big); memcpy(big + 4090, "12345\r\n67\r\n", 11); put(big, 4101); f = fopen("text.txt", "r"); n = v = -1; fscanf(f, "%d", &n); fscanf(f, "%d", &v); printf("fscanf, far on: %d %d\n", n, v); fclose(f);
  f = fopen("text.txt", "w"); fputs("one\ntwo\n", f); fclose(f); f = fopen("text.txt", "r"); n = fgetc(f); ungetc(n, f); fgets(b, sizeof b, f); hex("after ungetc", b, (int)strlen(b)); printf("ftell %ld\n", ftell(f)); fclose(f);
  threads();
  remove("text.txt");
}
