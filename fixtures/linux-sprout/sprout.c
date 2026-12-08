// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/linux-sprout: sprout, a garden that grows in a terminal: the demo image's live workload
// (recipes/linux-demo, docs/linux.md). A gardener walks on the ground and plants seeds; plants grow a segment at a
// time, branch, leaf and bloom; a sun and a moon cross the sky; a bee wanders by day and a firefly by night. Its
// status line counts the frames, the days and the time since the machine booted, so the same frame goes on after
// a snapshot is resumed somewhere else; what grows depends on the keys, so two machines resumed from one snapshot
// grow apart.
//
// The console is a 16550 the kernel writes a byte at a time, so the output is small: the screen is a grid of
// cells, and a frame writes only the cells that changed (about 70 bytes); every KEYFRAME frames it clears the
// screen and writes every cell that is not blank (about 1 KB), so the last 4 KB of the console draw the whole screen
// (a host that goes on from a snapshot shows them first).
//
//   sprout                 the garden; its state from /tmp/sprout.state when that is there, kept there at the end
//   sprout --bench <n>     <n> bytes to the console in lines of 64, and how fast they went
// Keys: left and right walk, space plants, up rains, r draws everything again, s (or q, or Ctrl-C) ends it.
// Environment: sprout_frames=<n> ends it after n frames (the kernel passes `sprout_frames=` on its command line to
// /init); sprout_fresh=1 does not read the kept state.
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define W 44             // the screen's width
#define H 17             // its rows: the status, the sky, the garden, the ground, the counts, the keys
#define SKY 1
#define TOP 2            // the garden's first row
#define GROUND 14
#define MAXP 12          // plants at once
#define MAXT 6           // growing tips a plant has at once
#define DAY 240          // frames a day (a minute)
#define DUSK 168         // the frame of a day night falls at
#define FRAME_MS 250
#define KEYFRAME 20
#define STATE "/tmp/sprout.state"

typedef struct { int8_t x, y, on; } Tip;
typedef struct { uint8_t x, alive, ntips, colour, flower; uint16_t age; uint32_t rng; Tip tip[MAXT]; } Plant;
typedef struct {
  uint32_t magic; uint64_t frame, keys, out_bytes; uint32_t rng;
  uint8_t cx, rain; uint16_t blooms, planted, composted;
  Plant p[MAXP];
  uint8_t cell[H][W], col[H][W]; int8_t owner[H][W];   // what grew, and which plant it is of
  int8_t bx, by;   // the bee (the firefly at night)
} State;
#define MAGIC (0x53505230u + (uint32_t)sizeof(State))
static State g;

// colours: an SGR each
enum { C0, STEM, LEAF, SUN, BEE, PINK, RED, RAIN, MAN, DIM, SOIL, MOON, BLUE, NCOL };
static const char *sgr[NCOL] = { "0", "32", "92", "93", "33", "95", "91", "94", "97", "2", "33", "37", "96" };
static const uint8_t flowers[] = { '*', '@', 'o', '&', '%' }, petals[] = { PINK, RED, SUN, BLUE, MAN };

static uint32_t rnd(uint32_t *s) { uint32_t x = *s; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return *s = x; }
static uint64_t now_ms(clockid_t id) { struct timespec t; clock_gettime(id, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }

// ---- the garden ----
static int empty(int x, int y) { return x >= 0 && x < W && y >= TOP && y < GROUND && !g.cell[y][x]; }
static void put(int x, int y, uint8_t ch, uint8_t c, int who) { g.cell[y][x] = ch; g.col[y][x] = c; g.owner[y][x] = (int8_t)who; }
static void compost(int i) {
  for (int y = TOP; y < GROUND; y++) for (int x = 0; x < W; x++) if (g.cell[y][x] && g.owner[y][x] == i) g.cell[y][x] = 0;
  g.p[i].alive = 0; g.composted++;
}
static int plant(int x) {
  for (int i = 0; i < MAXP; i++) if (g.p[i].alive && g.p[i].x == x) return 0;
  int slot = -1;
  for (int i = 0; i < MAXP && slot < 0; i++) if (!g.p[i].alive) slot = i;
  if (slot < 0) {   // full: the oldest plant that has done growing makes room
    int old = -1;
    for (int i = 0; i < MAXP; i++) { int done = 1; for (int k = 0; k < g.p[i].ntips; k++) done &= !g.p[i].tip[k].on; if (done && (old < 0 || g.p[i].age > g.p[old].age)) old = i; }
    if (old < 0) return 0;
    compost(old); slot = old;
  }
  Plant *p = &g.p[slot]; memset(p, 0, sizeof *p);
  p->x = (uint8_t)x; p->alive = 1; p->rng = rnd(&g.rng) | 1; p->ntips = 1; p->tip[0] = (Tip){ (int8_t)x, GROUND, 1 };
  uint32_t r = rnd(&p->rng); p->flower = flowers[r % sizeof flowers]; p->colour = petals[(r >> 8) % sizeof petals];
  g.planted++; return 1;
}
static void grow(int i) {
  Plant *p = &g.p[i]; int k, n = 0;
  for (k = 0; k < p->ntips; k++) n += p->tip[k].on;
  if (!n) return;
  uint32_t r = rnd(&p->rng); int pick = (int)(r % (uint32_t)n);
  for (k = 0; k < p->ntips; k++) if (p->tip[k].on && pick-- == 0) break;
  Tip *t = &p->tip[k]; r = rnd(&p->rng);
  int dx = r % 4 == 0 ? -1 : r % 4 == 1 ? 1 : 0, nx = t->x + dx, ny = t->y - 1, height = GROUND - ny;
  p->age++;
  if (!empty(nx, ny) || (height > 5 && (r >> 8) % 14 == 0) || p->age > 90) {   // it blooms where it is
    if (t->y < GROUND) put(t->x, t->y, p->flower, p->colour, i); else if (empty(t->x, GROUND - 1)) put(t->x, GROUND - 1, p->flower, p->colour, i);
    t->on = 0; g.blooms++; return;
  }
  put(nx, ny, dx == 0 ? '|' : dx < 0 ? '\\' : '/', STEM, i);
  t->x = (int8_t)nx; t->y = (int8_t)ny;
  if ((r >> 12) % 5 == 0) { int lx = nx + ((r >> 16) & 1 ? 1 : -1); if (empty(lx, ny)) put(lx, ny, (r >> 16) & 1 ? ')' : '(', LEAF, i); }
  if ((r >> 20) % 6 == 0 && p->ntips < MAXT) p->tip[p->ntips++] = (Tip){ (int8_t)nx, (int8_t)ny, 1 };
}
static void tick(void) {
  uint64_t f = ++g.frame; unsigned d = (unsigned)(f % DAY);
  if (d % (DAY / 2) == 0) plant((int)(rnd(&g.rng) % W));   // a seed falls by itself twice a day
  for (int i = 0; i < MAXP; i++) if (g.p[i].alive && (f + (uint64_t)i * 3) % (g.rain ? 2 : 5) == 0) grow(i);
  if (g.rain) g.rain--;
  // the bee: a step a frame, towards nowhere in particular, in the air
  uint32_t r = rnd(&g.rng); int nx = g.bx + (int)(r % 3) - 1, ny = g.by + (int)((r >> 4) % 3) - 1;
  if (nx >= 0 && nx < W && ny >= TOP && ny < GROUND - 1) { g.bx = (int8_t)nx; g.by = (int8_t)ny; }
}

// ---- the screen: cells, and what the terminal shows ----
static uint8_t nc[H][W], na[H][W], sc[H][W], sa[H][W];
static char out[16384]; static int on;
static void text(int row, const char *s, uint8_t c) { for (int x = 0; x < W && *s; x++, s++) { nc[row][x] = (uint8_t)*s; na[row][x] = c; } }
static void compose(void) {
  memset(nc, ' ', sizeof nc); memset(na, 0, sizeof na);
  unsigned d = (unsigned)(g.frame % DAY); int night = d >= DUSK; char s[96];
  uint64_t up = now_ms(CLOCK_BOOTTIME) / 1000;
  snprintf(s, sizeof s, "sprout  frame %07llu  day %-3llu up %02llu:%02llu:%02llu", (unsigned long long)g.frame, (unsigned long long)(g.frame / DAY + 1),
           (unsigned long long)(up / 3600), (unsigned long long)(up / 60 % 60), (unsigned long long)(up % 60));
  text(0, s, MAN);
  if (night) { for (int x = 3; x < W; x += 7) { nc[SKY][x] = '.'; na[SKY][x] = DIM; } int mx = (int)((d - DUSK) * (W - 1) / (DAY - DUSK)); nc[SKY][mx] = 'C'; na[SKY][mx] = MOON; }
  else { int sx = (int)(d * (W - 1) / DUSK); nc[SKY][sx] = 'O'; na[SKY][sx] = SUN; }
  for (int y = TOP; y < GROUND; y++) for (int x = 0; x < W; x++) if (g.cell[y][x]) { nc[y][x] = g.cell[y][x]; na[y][x] = g.col[y][x]; }
  if (g.rain) for (int x = g.cx - 3; x <= g.cx + 3; x++) { int y = TOP + (int)((g.frame + (uint64_t)(x * 5 + 40)) % (GROUND - TOP)); if (x >= 0 && x < W && nc[y][x] == ' ') { nc[y][x] = ':'; na[y][x] = RAIN; } }
  if (nc[g.by][g.bx] == ' ' && (!night || g.frame % 3)) { nc[g.by][g.bx] = night ? '*' : '+'; na[g.by][g.bx] = night ? LEAF : BEE; }
  for (int x = 0; x < W; x++) { nc[GROUND][x] = '='; na[GROUND][x] = SOIL; }
  nc[GROUND][g.cx] = '@'; na[GROUND][g.cx] = MAN;
  int n = 0; for (int i = 0; i < MAXP; i++) n += g.p[i].alive;
  snprintf(s, sizeof s, "plants %2d/%d  blooms %-4u keys %-5llu%s", n, MAXP, g.blooms, (unsigned long long)g.keys, g.rain ? "rain" : "");
  text(GROUND + 1, s, C0);
  text(GROUND + 2, "<- -> walk  space plant  ^ rain  s shell", DIM);
}
static void emit(const char *s, int n) { if (on + n < (int)sizeof out) { memcpy(out + on, s, (size_t)n); on += n; } }
static void emits(const char *s) { emit(s, (int)strlen(s)); }
static void flush_out(void) { int k = 0; while (k < on) { ssize_t w = write(1, out + k, (size_t)(on - k)); if (w <= 0) break; k += (int)w; } g.out_bytes += (uint64_t)on; on = 0; }
static void draw(int all) {
  compose();
  char b[32]; int cr = -1, cc = -1, ca = -1;
  if (all) { emits("\033[0m\033[?25l\033[H\033[2J"); memset(sc, ' ', sizeof sc); memset(sa, 0, sizeof sa); ca = 0; }
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    if (nc[y][x] == sc[y][x] && na[y][x] == sa[y][x]) continue;
    if (cr != y || cc != x) { int n = cr == y && x > cc && x - cc < 4 ? 0 : snprintf(b, sizeof b, "\033[%d;%dH", y + 1, x + 1);
      if (n) emit(b, n); else for (int k = cc; k < x; k++) { if (sa[y][k] != ca) { emit(b, snprintf(b, sizeof b, "\033[%sm", sgr[sa[y][k]])); ca = sa[y][k]; } emit((char *)&sc[y][k], 1); } }
    if (na[y][x] != ca) { emit(b, snprintf(b, sizeof b, "\033[%sm", sgr[na[y][x]])); ca = na[y][x]; }
    emit((char *)&nc[y][x], 1); sc[y][x] = nc[y][x]; sa[y][x] = na[y][x]; cr = y; cc = x + 1;
  }
  if (on) { if (ca) emits("\033[0m"); emit(b, snprintf(b, sizeof b, "\033[%d;1H", H + 1)); }
  flush_out();
}

static int bench(long n) {
  char line[64]; for (int i = 0; i < 63; i++) line[i] = (char)('a' + i % 26); line[63] = '\n';
  uint64_t t0 = now_ms(CLOCK_MONOTONIC); long left = n;
  while (left > 0) { int k = left < 64 ? (int)left : 64; if (write(1, line + 64 - k, (size_t)k) != k) return 1; left -= k; }
  uint64_t ms = now_ms(CLOCK_MONOTONIC) - t0;
  printf("bench: %ld bytes in %llu ms: %llu bytes/s\n", n, (unsigned long long)ms, (unsigned long long)(ms ? (uint64_t)n * 1000 / ms : 0));
  return 0;
}

int main(int argc, char **argv) {
  if (argc > 2 && !strcmp(argv[1], "--bench")) return bench(atol(argv[2]));
  const char *e = getenv("sprout_frames"); long limit = e ? atol(e) : 0;
  int fd = (e = getenv("sprout_fresh")) && *e == '1' ? -1 : open(STATE, O_RDONLY);
  if (fd < 0 || read(fd, &g, sizeof g) != sizeof g || g.magic != MAGIC) {
    memset(&g, 0, sizeof g); g.magic = MAGIC; g.rng = 0x9E3779B9u; g.cx = W / 2 - 4; g.bx = W / 2; g.by = TOP + 4; plant(W / 2);
  }
  if (fd >= 0) close(fd);
  struct termios old, raw; int tty = tcgetattr(0, &old) == 0;
  if (tty) { raw = old; raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON | ISTRIP | INLCR | IGNCR); raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_oflag &= ~(tcflag_t)OPOST; raw.c_cc[VMIN] = 0; raw.c_cc[VTIME] = 0; tcsetattr(0, TCSANOW, &raw); }
  draw(1);
  uint64_t next = now_ms(CLOCK_MONOTONIC) + FRAME_MS; long frames = 0; int quit = 0, eof = 0;
  while (!quit && (!limit || frames < limit)) {
    uint64_t t = now_ms(CLOCK_MONOTONIC);
    if (t >= next) { tick(); frames++; next += FRAME_MS; if (next < t) next = t + FRAME_MS; draw(g.frame % KEYFRAME == 0); continue; }
    struct pollfd pf = { 0, POLLIN, 0 };   // (keys, until the input ends: then only the clock)
    if (poll(&pf, eof ? 0 : 1, (int)(next - t)) <= 0 || !(pf.revents & (POLLIN | POLLHUP))) continue;
    // a byte at a time, up to the key that ends it: what was typed after it is the shell's
    unsigned char k[16]; ssize_t n = 0; int redraw = 0;
    while (n < (ssize_t)sizeof k && read(0, k + n, 1) == 1) if (strchr("sq\003", k[n++]) && (n < 2 || k[n - 2] != '[')) break;
    if (n == 0) { eof = 1; continue; }
    for (ssize_t i = 0; i < n; i++) {
      unsigned char c = k[i];
      if (c == 27 && i + 2 < n && k[i + 1] == '[') { c = k[i + 2]; i += 2; c = c == 'D' ? 'h' : c == 'C' ? 'l' : c == 'A' ? 'k' : 0; }
      if (!c) continue;
      g.keys++;
      if (c == 'h' || c == 'a') { if (g.cx > 0) g.cx--; } else if (c == 'l' || c == 'd') { if (g.cx < W - 1) g.cx++; }
      else if (c == ' ') plant(g.cx); else if (c == 'k' || c == 'w') g.rain = 24;
      else if (c == 'r' || c == 12) redraw = 1; else if (c == 's' || c == 'q' || c == 3) quit = 1;
      else g.keys--;
    }
    if (!quit) draw(redraw);
  }
  if (tty) tcsetattr(0, TCSANOW, &old);
  printf("\033[0m\033[?25h\033[H\033[2J");
  fd = open(STATE, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd >= 0) { if (write(fd, &g, sizeof g) != sizeof g) {} close(fd); }
  printf("sprout: %llu frames, %llu bytes written (%llu a frame); kept in " STATE ", `sprout` goes on\n",
         (unsigned long long)g.frame, (unsigned long long)g.out_bytes, (unsigned long long)(g.frame ? g.out_bytes / g.frame : 0));
  return 0;
}
