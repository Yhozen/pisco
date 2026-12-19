// SPDX-License-Identifier: GPL-2.0-or-later
// imm32.dll on a system without an input method editor (as Windows with IMM turned off): no window has an input
// context, so an app types through WM_CHAR alone (SDL3 then turns its IME support off). For both Windows desktop
// runtimes (moved from the 64-bit one's folder when a 32-bit app asked: BioShock Remastered).
#include "../rt.h"

IMP(imm32, ImmGetContext) { RET(0); }                 // (window): no input context
IMP(imm32, ImmReleaseContext) { RET(ARG(1) != 0); }   // (window, context): there was none to release
IMP(imm32, ImmAssociateContext) { RET(0); }           // (window, context): the context the window had, none
IMP(imm32, ImmCreateContext) { RET(0); }              // (): none can be made
IMP(imm32, ImmDestroyContext) { RET(0); }             // (context): FALSE, it is no context
IMP(imm32, ImmGetCompositionStringW) { RET(0); }      // (context, index, buffer, bytes): nothing is being composed
