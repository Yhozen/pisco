/* SPDX-License-Identifier: GPL-2.0-or-later */
/* WASI has no processes to wait for: what llvh's Unix support names, for it to compile */
#pragma once
#include <sys/types.h>
#define WNOHANG 1
#define WIFEXITED(s) 1
#define WEXITSTATUS(s) ((s) & 0xff)
#define WIFSIGNALED(s) 0
#define WTERMSIG(s) 0
#define WIFSTOPPED(s) 0
