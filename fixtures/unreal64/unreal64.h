// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>
void line(const char *fmt, ...);
const char *narrow(const wchar_t *w);   // for a line: one of four buffers, in turn
void copy(wchar_t *to, const wchar_t *from);   // to its zero
int same(const void *a, const void *b, size_t n);
