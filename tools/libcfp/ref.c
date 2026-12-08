// SPDX-License-Identifier: GPL-2.0-or-later
// tools/libcfp/ref.c: a program that links the helpers tools/libc-fingerprints.py takes the bytes of (zig cc, each -O)
#define _GNU_SOURCE
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>
typedef void *(*F)(void);
volatile F tab[] = {(F)memcpy,(F)memmove,(F)memset,(F)strlen,(F)memcmp,(F)bcmp,(F)strcmp,(F)strncmp,(F)strchr,(F)strrchr,(F)memchr,(F)strnlen,(F)strcpy,(F)strncpy,(F)stpcpy,(F)strcasecmp,(F)strncasecmp,(F)toupper,(F)tolower,(F)strchrnul,(F)strstr};
int main(int argc,char**argv){ printf("%p\n",(void*)tab[argc]); return 0; }
