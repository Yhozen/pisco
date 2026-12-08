#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""mulhu.py <h>: rt/cpu.h's mulhu64 for halves of h bits (h = 32 is the function itself), as a question for an SMT
solver in SMT-LIB 2 (QF_BV): is there an a and a b for which it is not the high half of the product computed with
4h bits? `unsat` is the proof. tools/proofs/run.sh smt times solvers on it; tools/proofs/lean/Pisco.lean has the
proof that needs none."""
import sys

h = int(sys.argv[1])
w = 2 * h
bv = lambda n: f'(_ bv{n} {w})'
print(f'''(set-logic QF_BV)
(declare-const a (_ BitVec {w}))
(declare-const b (_ BitVec {w}))
(define-fun al () (_ BitVec {w}) ((_ zero_extend {h}) ((_ extract {h - 1} 0) a)))
(define-fun ah () (_ BitVec {w}) (bvlshr a {bv(h)}))
(define-fun bl () (_ BitVec {w}) ((_ zero_extend {h}) ((_ extract {h - 1} 0) b)))
(define-fun bh () (_ BitVec {w}) (bvlshr b {bv(h)}))
(define-fun lo () (_ BitVec {w}) (bvmul al bl))
(define-fun m () (_ BitVec {w}) (bvmul ah bl))
(define-fun n () (_ BitVec {w}) (bvmul al bh))
(define-fun mid () (_ BitVec {w}) (bvadd m n))
(define-fun c1 () (_ BitVec {w}) (ite (bvult mid m) {bv(1)} {bv(0)}))
(define-fun mid2 () (_ BitVec {w}) (bvadd mid (bvlshr lo {bv(h)})))
(define-fun c2 () (_ BitVec {w}) (ite (bvult mid2 mid) {bv(1)} {bv(0)}))
(define-fun mulhu () (_ BitVec {w}) (bvadd (bvadd (bvmul ah bh) (bvlshr mid2 {bv(h)})) (bvshl (bvadd c1 c2) {bv(h)})))
(define-fun high () (_ BitVec {w}) ((_ extract {2 * w - 1} {w}) (bvmul ((_ zero_extend {w}) a) ((_ zero_extend {w}) b))))
(assert (not (= mulhu high)))
(check-sat)''')
