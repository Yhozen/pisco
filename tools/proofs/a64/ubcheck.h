// SPDX-License-Identifier: GPL-2.0-or-later
// Undefined behaviour in the lifted C, by form: emu.c and fpemu.c are built with clang's -fsanitize=undefined and
// -fsanitize-minimal-runtime, and linked with no sanitizer runtime, so a check that fails calls one of these. It
// counts only while a form's lifted C runs (ub_in), so the harness's own code and the statements are not judged here.
// The C the lifter writes must not depend on what a compiler does with undefined behaviour (signed overflow, shifts
// out of range, ...): clang may assume it never happens, and wasm and native builds may then differ.
#pragma once
static int ub_in;
static const char *ub_what;
#define UB_(n) \
  void __ubsan_handle_##n##_minimal(void) { if (ub_in && !ub_what) ub_what = #n; } \
  void __ubsan_handle_##n##_minimal_abort(void) { if (ub_in && !ub_what) ub_what = #n; }
UB_(add_overflow) UB_(sub_overflow) UB_(mul_overflow) UB_(negate_overflow) UB_(divrem_overflow) UB_(shift_out_of_bounds)
UB_(out_of_bounds) UB_(load_invalid_value) UB_(builtin_unreachable) UB_(missing_return) UB_(vla_bound_not_positive)
UB_(float_cast_overflow) UB_(implicit_conversion) UB_(nonnull_arg) UB_(nonnull_return) UB_(nullability_arg)
UB_(nullability_return) UB_(pointer_overflow) UB_(alignment_assumption) UB_(type_mismatch) UB_(invalid_builtin)
UB_(function_type_mismatch) UB_(invalid_objc_cast) UB_(cfi_check_fail)
#undef UB_
