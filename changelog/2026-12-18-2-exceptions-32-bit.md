---
title: "Exceptions in 32-bit Windows programs"
---
A 32-bit Windows program can now raise, catch and unwind exceptions (`docs/how-it-works.md`, "Exceptions in 32-bit
code"). Until now a raise stopped the app.

- **The system's part**, as ntdll does it: `RaiseException` calls the handlers registered at `fs:[0]`, `RtlUnwind`
  unwinds to a frame. The handlers are the app's own code, or Microsoft's: with `msvcr110.dll` lifted beside a
  program, its `__try`, its C++ `throw` and `catch`, and its `setjmp` and `longjmp` run through that DLL's code.
  For a program on the runtime's own `msvcrt.dll` the runtime has the handlers itself.
- **Checked** with two programs of our own, built by clang as Visual C++ builds them (`fixtures/seh32`,
  `tests/run.sh seh32 seh32dll`): 43 and 76 lines of output, the same three ways: on the runtime's `msvcrt.dll`, on
  Microsoft's `msvcr110.dll` and `msvcp110.dll` lifted, and from the same exe files run on Windows by a GitHub runner.
- **llvm-mingw's 32-bit C++ exceptions** work as well: its DWARF unwinder runs as lifted code. Two fixtures that
  stopped at their first throw pass (`tests/run.sh win32`: 7 of 7 each).
- **Cost**: only a function that can be resumed in changes, 33 of Tag's 7,429. Each call of one costs under 1 ns
  more in Node.
- **Not done**: a fault of the CPU (an access violation, a division by zero) is still not an exception the app can
  catch; `docs/status.md`, Known limits, has the rest.
