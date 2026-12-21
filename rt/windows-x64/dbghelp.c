// SPDX-License-Identifier: GPL-2.0-or-later
// dbghelp.dll, as on a machine with no symbols: the symbol handler starts and stops, every lookup finds nothing,
// stacks are not walked (the lifted code keeps no frames: RtlCaptureStackBackTrace captures none) and no dump is
// written. ezEngine's stack tracer loads it at start (an assertion fails without it) and asks it only when it prints
// a stack.
#include "rt.h"

static u32 options;
IMP(dbghelp, SymInitialize) { RET(1); }
IMP(dbghelp, SymInitializeW) { RET(1); }
IMP(dbghelp, SymCleanup) { RET(1); }
IMP(dbghelp, SymSetOptions) { options = (u32)ARG(0); RET(options); }
IMP(dbghelp, SymGetOptions) { RET(options); }
IMP(dbghelp, SymSetSearchPathW) { RET(1); }
IMP(dbghelp, SymSetSearchPath) { RET(1); }
IMP(dbghelp, SymRefreshModuleList) { RET(1); }
// lookups: ERROR_MOD_NOT_FOUND (126), and nothing written
IMP(dbghelp, SymLoadModule64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymLoadModuleExW) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymFromAddr) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymFromAddrW) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetSymFromAddr64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetLineFromAddr64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetLineFromAddrW64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetModuleInfo64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetModuleInfoW64) { SET_LAST_ERROR(126); RET(0); }
IMP(dbghelp, SymGetModuleBase64) { RET(0); }
IMP(dbghelp, SymFunctionTableAccess64) { RET(0); }
IMP(dbghelp, StackWalk64) { RET(0); }
IMP(dbghelp, StackWalkEx) { RET(0); }
IMP(dbghelp, UnDecorateSymbolName) { if (ARG(2)) M8(ARG(1)) = 0; RET(0); }
IMP(dbghelp, MiniDumpWriteDump) { SET_LAST_ERROR(50); RET(0); }   // ERROR_NOT_SUPPORTED
IMP(dbghelp, ImageNtHeader) { RET(0); }
