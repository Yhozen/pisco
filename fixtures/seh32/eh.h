// SPDX-License-Identifier: GPL-2.0-or-later
// std::exception with Visual C++ 2012's layout. With CRT_EXCEPTION its members are the C runtime DLL's
// (msvcr110.dll exports them); without, support.cpp's.
#include "win.h"
#ifdef CRT_EXCEPTION
#define EXCEPTION_API __declspec(dllimport)
#else
#define EXCEPTION_API
#endif
namespace std {
class EXCEPTION_API exception {
public:
  exception() throw();
  explicit exception(const char *const &what) throw();
  exception(const exception &) throw();
  exception &operator=(const exception &) throw();
  virtual ~exception() throw();
  virtual const char *what() const throw();
private:
  const char *_Mywhat; bool _Mydofree;
  void unused() { (void)_Mydofree; }
};
}
