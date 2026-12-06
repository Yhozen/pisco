/* SPDX-License-Identifier: GPL-2.0-or-later */
/* WASI has no users: what llvh's Path support names, for it to compile (getpw* find no one) */
#pragma once
#include <sys/types.h>
struct passwd { char *pw_name, *pw_passwd; uid_t pw_uid; gid_t pw_gid; char *pw_gecos, *pw_dir, *pw_shell; };
static inline struct passwd *getpwuid(uid_t u) { (void)u; return 0; }
static inline struct passwd *getpwnam(const char *n) { (void)n; return 0; }
static inline int getpwuid_r(uid_t u, struct passwd *p, char *b, size_t n, struct passwd **r) { (void)u; (void)p; (void)b; (void)n; *r = 0; return 0; }
static inline uid_t getuid(void) { return 0; }
static inline uid_t geteuid(void) { return 0; }
