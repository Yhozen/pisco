// SPDX-License-Identifier: GPL-2.0-or-later
// dnsproxyd for the Android runtime's machine (docs/android.md): netd's DNS proxy in its simplest form, as
// android/dnsproxyd.py is on the oracle's machine. bionic's getaddrinfo asks netd over /dev/socket/dnsproxyd; this
// answers with musl's resolver (the initramfs's /etc/resolv.conf: the machine's network, Node's name server).
//   request: "getaddrinfo HOST SERV FLAGS FAMILY SOCKTYPE PROTOCOL NETID" and a NUL ("^" for a null string)
//   answer:  "222\0", per address BE32 1, flags, family, socktype, protocol, addrlen, the sockaddr; then BE32 0.
//            "401\0" and BE32 of the error when there is none. Other commands get the failure.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>

static char out[65536]; static size_t n;
static void put(const void *p, size_t k) { if (n + k <= sizeof out) { memcpy(out + n, p, k); n += k; } }
static void be32(int v) { unsigned u = htonl((unsigned)v); put(&u, 4); }

static void answer(char *line) {
  char *w[9] = { 0 }; int k = 0;
  for (char *t = strtok(line, " "); t && k < 9; t = strtok(0, " ")) w[k++] = t;
  n = 0;
  if (k < 7 || strcmp(w[0], "getaddrinfo")) { put("401", 4); be32(7); return; }
  struct addrinfo h = { .ai_flags = 0, .ai_family = atoi(w[4]) > 0 ? atoi(w[4]) : AF_UNSPEC, .ai_socktype = atoi(w[5]) > 0 ? atoi(w[5]) : 0, .ai_protocol = atoi(w[6]) > 0 ? atoi(w[6]) : 0 }, *res;
  int e = getaddrinfo(strcmp(w[1], "^") ? w[1] : 0, strcmp(w[2], "^") ? w[2] : 0, &h, &res);
  if (e) { fprintf(stderr, "dnsproxyd: %s: %s\n", w[1], gai_strerror(e)); put("401", 4); be32(7); return; }
  put("222", 4);
  for (struct addrinfo *a = res; a; a = a->ai_next) {
    be32(1); be32(0); be32(a->ai_family); be32(a->ai_socktype); be32(a->ai_protocol); be32((int)a->ai_addrlen);
    put(a->ai_addr, a->ai_addrlen); be32(0);
  }
  be32(0);
  freeaddrinfo(res);
}

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "/dev/socket/dnsproxyd";
  int s = socket(AF_UNIX, SOCK_STREAM, 0);
  struct sockaddr_un a = { .sun_family = AF_UNIX };
  strncpy(a.sun_path, path, sizeof a.sun_path - 1); unlink(path);
  if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 16)) { perror("dnsproxyd"); return 1; }
  chmod(path, 0666);
  for (;;) {
    int c = accept(s, 0, 0); if (c < 0) continue;
    char buf[4096]; size_t got = 0;
    while (got < sizeof buf - 1) { ssize_t r = read(c, buf + got, sizeof buf - 1 - got); if (r <= 0) break; got += (size_t)r; if (memchr(buf, 0, got)) break; }
    buf[got] = 0;
    if (memchr(buf, 0, got + 1)) { answer(buf); for (size_t k = 0; k < n;) { ssize_t r = write(c, out + k, n - k); if (r <= 0) break; k += (size_t)r; } }
    close(c);
  }
}
