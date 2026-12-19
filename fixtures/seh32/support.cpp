// SPDX-License-Identifier: GPL-2.0-or-later
// What MSVC's static runtime would add: the type_info vtable (RTTI type descriptors point at it), operator delete,
// and what a function that may not throw calls when an exception leaves it.
#include "eh.h"
extern "C" const void *type_info_vftable[2] __asm__("??_7type_info@@6B@");
extern "C" const void *type_info_vftable[2] = {0, 0};
void operator delete(void *) noexcept {}
void operator delete(void *, unsigned int) noexcept {}
__declspec(dllimport) void __cdecl terminate();
extern "C" void __cdecl __std_terminate() { terminate(); }
#ifndef CRT_EXCEPTION
namespace std {
exception::exception() throw() : _Mywhat(0), _Mydofree(false) {}
exception::exception(const char *const &what) throw() : _Mywhat(what), _Mydofree(false) {}
exception::exception(const exception &o) throw() : _Mywhat(o._Mywhat), _Mydofree(false) {}
exception &exception::operator=(const exception &o) throw() { _Mywhat = o._Mywhat; return *this; }
exception::~exception() throw() {}
const char *exception::what() const throw() { return _Mywhat ? _Mywhat : "Unknown exception"; }
}
#endif
