// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
// what Wine needs of a kernel and CPU, one line each (wine-11.x: signal_x86_64.c, virtual.c, server/)
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>
#define SAY(ok, ...) do { printf("%s ", (ok) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)
struct udesc { uint32_t entry, base, limit, flags; };
static volatile uint32_t tls_word = 0x1234abcd;
// 64-bit -> 32-bit (cs 0x23) -> read fs:0 -> back
__attribute__((noinline)) static uint32_t far32(uint32_t fs_sel, void *low) {
  uint8_t *p = low; uint32_t n = 0;
#define B(...) do { uint8_t b[] = {__VA_ARGS__}; memcpy(p + n, b, sizeof b); n += sizeof b; } while (0)
#define D(v) do { uint32_t d = (uint32_t)(v); memcpy(p + n, &d, 4); n += 4; } while (0)
  uint16_t cs64; __asm__("mov %%cs,%0" : "=r"(cs64));
  B(0x66, 0x8e, 0xe7);                 // mov %di, %fs
  B(0x64, 0xa1); D(0);                 // mov %fs:0, %eax
  B(0xea); D((uintptr_t)low + 64); B(cs64 & 0xff, cs64 >> 8);   // ljmp back to 64-bit
  uint8_t *q = p + 64; q[0] = 0xc3;    // ret (64-bit)
  struct __attribute__((packed)) { uint32_t off; uint16_t sel; } to = {(uint32_t)(uintptr_t)low, 0x23};
  uint32_t r;
  uint8_t *stack = (uint8_t *)low + 0x8000;
  __asm__ volatile("mov %%rsp, %%r12\n\t mov %3, %%rsp\n\t lea 1f(%%rip), %%rax\n\t push %%rax\n\t ljmpl *%1\n1:\n\t mov %%r12, %%rsp"
                   : "=a"(r) : "m"(to), "D"(fs_sel), "r"(stack - 16) : "r12", "memory");
  return r;
}
static volatile long segv_err, segv_cs, segv_at;
static void on_segv(int s, siginfo_t *i, void *u) {
  ucontext_t *c = u; segv_err = c->uc_mcontext.gregs[REG_ERR]; segv_cs = c->uc_mcontext.gregs[REG_CSGSFS] & 0xffff; segv_at = (long)i->si_addr;
  mprotect((void *)((uintptr_t)i->si_addr & ~4095UL), 4096, PROT_READ | PROT_WRITE);
}
int main(void) {
  printf("probe: pointers %zu bytes, page %ld\n", sizeof(void *), sysconf(_SC_PAGESIZE));
  // signals
  { static char alt[65536]; stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt}; int a = sigaltstack(&ss, 0);
    struct sigaction sa = {0}; sa.sa_sigaction = on_segv; sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART; int b = sigaction(SIGSEGV, &sa, 0);
    volatile char *g = mmap(0, 4096, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (g != MAP_FAILED) g[5] = 1;
    SAY(!a && !b && segv_at == (long)g + 5 && (segv_err & 2), "signal: a write fault resumes; err %ld cs 0x%lx", segv_err, segv_cs); }
  // gs base
  { static long gs_word = 77; long v = 0; long r = syscall(SYS_arch_prctl, 0x1001 /*SET_GS*/, &gs_word); if (!r) __asm__("mov %%gs:0, %0" : "=r"(v)); SAY(!r && v == 77, "arch_prctl SET_GS: %ld, read %ld", r, v); }
  // fixed mappings
  { void *a = mmap((void *)0x7ffe0000, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    SAY(a == (void *)0x7ffe0000, "fixed map at 0x7ffe0000: %p %s", a, a == MAP_FAILED ? strerror(errno) : "");
    void *b = mmap((void *)0x7ffe0000, 0x1000, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    SAY(b == MAP_FAILED && errno == EEXIST, "NOREPLACE refuses an overlap: %p", b);
    void *c = mmap((void *)0x110000000UL, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); SAY(c == (void *)0x110000000UL, "map above 4 GiB: %p", c);
    void *d = mmap((void *)0x140000000UL, 0x2000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0); SAY(d == (void *)0x140000000UL, "32 MiB at 0x140000000 (Launcher.exe's base): %p", d);
    void *e = mmap((void *)0x200000000UL, 0x1f0000000UL, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0); SAY(e != MAP_FAILED, "reserve about 8 GiB: %s", e == MAP_FAILED ? strerror(errno) : "done"); }
  // fd passing + shared memory + fork + epoll
  { int sv[2]; int r = socketpair(AF_UNIX, SOCK_STREAM, 0, sv); SAY(!r, "unix socketpair: %s", r ? strerror(errno) : "done");
    int fd = syscall(SYS_memfd_create, "x", 0); SAY(fd >= 0, "memfd_create: %s", fd < 0 ? strerror(errno) : "done");
    if (fd >= 0) ftruncate(fd, 4096);
    pid_t k = fork(); SAY(k >= 0, "fork: %s", k < 0 ? strerror(errno) : "done");
    char ctl[CMSG_SPACE(sizeof(int))], one = 'x'; struct iovec io = {&one, 1}; struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = ctl, .msg_controllen = sizeof ctl};
    if (k == 0) { struct cmsghdr *h = CMSG_FIRSTHDR(&m); h->cmsg_level = SOL_SOCKET; h->cmsg_type = SCM_RIGHTS; h->cmsg_len = CMSG_LEN(sizeof(int)); memcpy(CMSG_DATA(h), &fd, sizeof fd);
      char *p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (p != MAP_FAILED) strcpy(p, "from child"); sendmsg(sv[1], &m, 0); _exit(0); }
    int ep = epoll_create1(0); struct epoll_event ev = {.events = EPOLLIN}, out; int a = epoll_ctl(ep, EPOLL_CTL_ADD, sv[0], &ev), n = epoll_wait(ep, &out, 1, 5000); SAY(!a && n == 1, "epoll sees the socket: %d %d", a, n);
    ssize_t got = recvmsg(sv[0], &m, MSG_DONTWAIT); struct cmsghdr *h = got > 0 ? CMSG_FIRSTHDR(&m) : 0; int rfd = -1; if (h && h->cmsg_type == SCM_RIGHTS) memcpy(&rfd, CMSG_DATA(h), sizeof rfd);
    char *p = rfd >= 0 ? mmap(0, 4096, PROT_READ, MAP_SHARED, rfd, 0) : MAP_FAILED; SAY(p != MAP_FAILED && !strcmp(p, "from child"), "SCM_RIGHTS: a file passed between processes and shared memory read: fd %d", rfd); waitpid(k, 0, 0); }
  // 32-bit mode
  { void *low = mmap((void *)0x60000000, 0x10000, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    struct udesc d = {(uint32_t)-1, (uint32_t)0x60009000, 0xfffff, 0x51 /* 32-bit, pages, usable */}; memcpy((char *)low + 0x9000, (const void *)&tls_word, 4);
    struct udesc *dl = (void *)((char *)low + 0xa000); *dl = d; long r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(243L), "b"((long)(uintptr_t)dl) : "memory", "r8", "r9", "r10", "r11");
    SAY(r == 0, "set_thread_area through int 0x80 from 64-bit code: %ld entry %d", r, (int)dl->entry);
    uint32_t sel = r == 0 ? (dl->entry << 3) | 3 : 0x2b;
    uint32_t got = far32(sel, low); SAY(got == (r == 0 ? 0x1234abcd : got), "far jump to 32-bit (cs 0x23) and back, fs:0 = 0x%x", got); }
  printf("probe: done\n");
  return 0;
}
