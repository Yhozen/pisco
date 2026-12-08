// SPDX-License-Identifier: GPL-2.0-or-later
// logd for the Android runtime's machine (docs/android.md): Android's log daemon in its simplest form. liblog sends
// each line as a datagram to /dev/socket/logdw; this prints them on the console as `logcat -v brief` would
// (priority/tag(tid): message), from the given priority up (argument 2, default I). Binary event logs are dropped.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>

int main(int argc, char **argv) {
  const char *path = argc > 1 ? argv[1] : "/dev/socket/logdw";
  int min = argc > 2 ? (int)(strchr("VDIWEF", argv[2][0]) ? strchr("VDIWEF", argv[2][0]) - "VDIWEF" + 2 : 4) : 4;
  int s = socket(AF_UNIX, SOCK_DGRAM, 0);
  struct sockaddr_un a = { .sun_family = AF_UNIX };
  strncpy(a.sun_path, path, sizeof a.sun_path - 1); unlink(path);
  if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof a)) { perror("logd"); return 1; }
  chmod(path, 0666);
  static char buf[65536], line[66000];
  for (;;) {
    ssize_t n = recv(s, buf, sizeof buf - 1, 0);
    if (n < 12) continue;
    buf[n] = 0;
    unsigned id = (unsigned char)buf[0], tid = (unsigned char)buf[1] | (unsigned char)buf[2] << 8;
    if (id == 2 || id == 3 || id == 7) continue;   // events, security, stats: binary
    unsigned pr = (unsigned char)buf[11];
    if ((int)pr < min) continue;
    const char *tag = buf + 12, *msg = tag + strlen(tag) + 1;
    if (msg >= buf + n) msg = "";
    char p = pr < 8 ? "??VDIWEF"[pr] : '?';
    for (const char *l = msg; *l || l == msg;) {
      const char *e = strchr(l, '\n'); size_t k = e ? (size_t)(e - l) : strlen(l);
      int m = snprintf(line, sizeof line, "%c/%s(%u): %.*s\n", p, tag, tid, (int)k, l);
      write(2, line, (size_t)m);
      if (!e) break; l = e + 1;
    }
  }
}
