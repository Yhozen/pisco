// SPDX-License-Identifier: GPL-2.0-or-later
// imm32.dll on a system without an input method editor (as Windows with IMM turned off): no window has an input
// context, so an app types through WM_CHAR alone (SDL3 then turns its IME support off).
#include "../rt.h"

IMP(imm32, ImmGetContext) { RET(0); }                 // (window): no input context
IMP(imm32, ImmReleaseContext) { RET(ARG(1) != 0); }   // (window, context): there was none to release
IMP(imm32, ImmAssociateContext) { RET(0); }           // (window, context): the context the window had, none
