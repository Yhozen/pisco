-- SPDX-License-Identifier: GPL-2.0-or-later
/-
Facts PISCO's lifted code relies on, as theorems Lean's kernel checks (tools/proofs/run.sh lean; Lean 4.36, no library
but the one Lean ships). Three kinds:

  1. rt/cpu.h's flag formulas for an addition and a subtraction are the manual's flags, at 8, 16, 32 and 64 bits.
  2. The comparisons the lifter writes in place of flags (Lazy::cond in crates/lifter/src/main.rs) are the manual's
     conditions.
  3. mulhu64 of rt/cpu.h, written with 32-bit halves and carries as comparisons, is the high half of the 128-bit
     product. The SAT solvers do not finish this one (docs/research/formal-verification.md has the times); here it
     is a short argument over the integers.

The C and the Rust are transcribed here by hand: what Lean proves is about these definitions. The proofs of
tools/proofs/x86 run on the files themselves. Kinds 1 and 2 are bit-blasting (`bv_decide`: a SAT solver finds the
proof, Lean checks its certificate), which wants a width in digits, so each is stated for a width and proved at four.
-/
import Std.Tactic.BVDecide

set_option linter.unusedSimpArgs false

namespace Pisco

structure Flags where
  cf : Bool
  af : Bool
  zf : Bool
  sf : Bool
  of : Bool

def Flags.same (f g : Flags) : Bool := f.cf == g.cf && f.af == g.af && f.zf == g.zf && f.sf == g.sf && f.of == g.of

def bit (b : Bool) : BitVec w := if b then 1 else 0

/-! ## The manual: flags are read off the result computed with one more bit

CF is the carry (borrow) out of the unsigned operation, OF says the signed result does not fit, AF is the carry out
of the low four bits. -/

def addSpec (a b : BitVec w) (ci : Bool) : BitVec w × Flags :=
  let wide := a.zeroExtend (w + 1) + b.zeroExtend (w + 1) + bit ci
  let swide := a.signExtend (w + 1) + b.signExtend (w + 1) + bit ci
  let low : BitVec 5 := (a.truncate 4).zeroExtend 5 + (b.truncate 4).zeroExtend 5 + bit ci
  let r := wide.truncate w
  (r, { cf := wide.msb, af := low.msb, zf := r == 0, sf := r.msb, of := swide != r.signExtend (w + 1) })

def subSpec (a b : BitVec w) (ci : Bool) : BitVec w × Flags :=
  let wide := a.zeroExtend (w + 1) - b.zeroExtend (w + 1) - bit ci
  let swide := a.signExtend (w + 1) - b.signExtend (w + 1) - bit ci
  let low : BitVec 5 := (a.truncate 4).zeroExtend 5 - (b.truncate 4).zeroExtend 5 - bit ci
  let r := wide.truncate w
  (r, { cf := wide.msb, af := low.msb, zf := r == 0, sf := r.msb, of := swide != r.signExtend (w + 1) })

/-! ## rt/cpu.h, the ARITH macro -/

/-- `add##N`: `r = a + b + ci; cf = ci ? r <= a : r < a; of = ((a ^ r) & (b ^ r)) >> MSB; af = ((a ^ b ^ r) >> 4) & 1` -/
def addC (a b : BitVec w) (ci : Bool) : BitVec w × Flags :=
  let r := a + b + bit ci
  (r, { cf := if ci then r.ule a else r.ult a, af := (a ^^^ b ^^^ r).getLsbD 4, zf := r == 0, sf := r.msb,
        of := ((a ^^^ r) &&& (b ^^^ r)).msb })

/-- `subc##N`: `r = a - b - ci; cf = ci ? a <= b : a < b; of = ((a ^ b) & (a ^ r)) >> MSB` -/
def subcC (a b : BitVec w) (ci : Bool) : BitVec w × Flags :=
  let r := a - b - bit ci
  (r, { cf := if ci then a.ule b else a.ult b, af := (a ^^^ b ^^^ r).getLsbD 4, zf := r == 0, sf := r.msb,
        of := ((a ^^^ b) &&& (a ^^^ r)).msb })

/-- `subz##N`, a subtraction with no borrow in: `cf = a < b; of = (r >> MSB) ^ ((S)a < (S)b)` -/
def subzC (a b : BitVec w) : BitVec w × Flags :=
  let r := a - b
  (r, { cf := a.ult b, af := (a ^^^ b ^^^ r).getLsbD 4, zf := r == 0, sf := r.msb, of := r.msb != a.slt b })

def same (x y : BitVec w × Flags) : Bool := x.1 == y.1 && x.2.same y.2

def ArithOk (w : Nat) : Prop := ∀ (a b : BitVec w) (ci : Bool),
  same (addC a b ci) (addSpec a b ci) ∧ same (subcC a b ci) (subSpec a b ci) ∧ same (subzC a b) (subSpec a b false)

macro "arith" : tactic =>
  `(tactic| (intro a b ci; simp only [same, Flags.same, addC, addSpec, subcC, subzC, subSpec, bit]; bv_decide))

theorem arith8 : ArithOk 8 := by arith
theorem arith16 : ArithOk 16 := by arith
theorem arith32 : ArithOk 32 := by arith
theorem arith64 : ArithOk 64 := by arith

/-! ## The lifter, Lazy::cond

After `cmp a, b` (or `sub`) the sixteen conditions that have a comparison, against the manual's reading of the flags:
b is CF, be is CF or ZF, l is SF ≠ OF, le is ZF or SF ≠ OF, s is SF, e is ZF; the other half are their negations. -/

def LazySub (w : Nat) : Prop := ∀ a b : BitVec w,
  let f := (subSpec a b false).2
  f.zf = (a == b) ∧ f.cf = a.ult b ∧ (f.cf || f.zf) = a.ule b ∧ (f.sf != f.of) = a.slt b ∧
  (f.zf || (f.sf != f.of)) = a.sle b ∧ f.sf = (a - b).slt 0

/-- After `add a, b` with `r` its result: e, s from `r`; b is `r < a`, be is `r < a | r == 0`. -/
def LazyAdd (w : Nat) : Prop := ∀ a b : BitVec w,
  let (r, f) := addSpec a b false
  r = a + b ∧ f.zf = (r == 0) ∧ f.sf = r.slt 0 ∧ f.cf = r.ult a ∧ (f.cf || f.zf) = (r.ult a || r == 0)

/-- After `inc a` (`dec a`): e and s from the result; the lifter leaves the rest to the flags. -/
def LazyIncDec (w : Nat) : Prop := ∀ a : BitVec w,
  let (r, f) := addSpec a 1 false
  let (r', f') := subSpec a 1 false
  r = a + 1 ∧ f.zf = (r == 0) ∧ f.sf = r.slt 0 ∧ r' = a - 1 ∧ f'.zf = (r' == 0) ∧ f'.sf = r'.slt 0

macro "lazy" : tactic =>
  `(tactic| (simp only [LazySub, LazyAdd, LazyIncDec, addSpec, subSpec, bit]; intros; bv_decide))

theorem lazySub8 : LazySub 8 := by lazy
theorem lazySub16 : LazySub 16 := by lazy
theorem lazySub32 : LazySub 32 := by lazy
theorem lazySub64 : LazySub 64 := by lazy
theorem lazyAdd8 : LazyAdd 8 := by lazy
theorem lazyAdd16 : LazyAdd 16 := by lazy
theorem lazyAdd32 : LazyAdd 32 := by lazy
theorem lazyAdd64 : LazyAdd 64 := by lazy
theorem lazyIncDec8 : LazyIncDec 8 := by lazy
theorem lazyIncDec16 : LazyIncDec 16 := by lazy
theorem lazyIncDec32 : LazyIncDec 32 := by lazy
theorem lazyIncDec64 : LazyIncDec 64 := by lazy

/-! ## A place where rt/cpu.h was not the manual: `rol` of 8 bits by a count of 8

Until 2026-12-08 `rol##N` masked the count with MSB and returned when nothing was left (`n &= MSB; if (!n) return
a;`). The manual masks the count with 31 first: a count of 8 rotates a byte all the way round, which leaves the byte
and sets CF to its low bit. The proofs of tools/proofs/x86 found this from the lifted C; `rol8_cf_differed` is the
same fact, small enough to evaluate. `rol##N` now masks as the manual does, and `rol8_cf` proves its CF for every
byte, count and CF before. -/

/-- CF after `rol` of a byte: the manual (the count masked to five bits; CF is the result's low bit when it is not 0) -/
def rol8SpecCf (a : BitVec 8) (n : BitVec 8) (cf : Bool) : Bool :=
  if n &&& 31 == 0 then cf else (a.rotateLeft ((n &&& 31).toNat % 8)).getLsbD 0

/-- CF after `rol8` of rt/cpu.h before the fix -/
def rol8OldCf (a : BitVec 8) (n : BitVec 8) (cf : Bool) : Bool :=
  if n &&& 7 == 0 then cf else (a.rotateLeft (n &&& 7).toNat).getLsbD 0

theorem rol8_cf_differed : rol8OldCf 1 8 false ≠ rol8SpecCf 1 8 false := by decide

/-- CF after `rol8` of rt/cpu.h: `n &= 31; if (!n) return a; u8 m = n & MSB; U r = m ? <rotated by m> : a;
f->cf = r & 1;` -/
def rol8CCf (a : BitVec 8) (n : BitVec 8) (cf : Bool) : Bool :=
  if n &&& 31 == 0 then cf
  else (if (n &&& 31) &&& 7 == 0 then a else a.rotateLeft ((n &&& 31) &&& 7).toNat).getLsbD 0

/-- the count `rol8` rotates by is the manual's, for each of the 256 counts -/
theorem rol8_amount : ∀ n : BitVec 8, ((n &&& 31) &&& 7).toNat = (n &&& 31).toNat % 8 := by decide

theorem rol8_cf (a n : BitVec 8) (cf : Bool) : rol8CCf a n cf = rol8SpecCf a n cf := by
  unfold rol8CCf rol8SpecCf
  rw [← rol8_amount n]
  split
  · rfl
  · split
    · next h => simp_all
    · rfl

/-! ## mulhu64

`mulhu64(a, b)` of rt/cpu.h is ⌊a·b / 2^64⌋. Over bit vectors this is the equivalence of two multipliers. Over the
integers it is two steps: the four partial products are opaque numbers below 2^64 and everything else is linear
(`omega`), then the product of the two sums of halves is those four numbers (`Nat.mul_add` and friends). -/

/-- `u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32; lo = al * bl, m = ah * bl, n = al * bh, mid = m + n,
c1 = mid < m, mid2 = mid + (lo >> 32), c2 = mid2 < mid; return ah * bh + (mid2 >> 32) + ((c1 + c2) << 32);` -/
def mulhu64 (a b : BitVec 64) : BitVec 64 :=
  let al := (a.setWidth 32).setWidth 64
  let ah := a >>> 32
  let bl := (b.setWidth 32).setWidth 64
  let bh := b >>> 32
  let lo := al * bl
  let m := ah * bl
  let n := al * bh
  let mid := m + n
  let c1 : BitVec 64 := bit (mid.ult m)
  let mid2 := mid + (lo >>> 32)
  let c2 : BitVec 64 := bit (mid2.ult mid)
  ah * bh + (mid2 >>> 32) + ((c1 + c2) <<< 32)

theorem bit_toNat (c : Bool) : (bit c : BitVec 64).toNat = if c then 1 else 0 := by cases c <;> rfl

theorem expand (ah al bh bl : Nat) :
    (ah * 2^32 + al) * (bh * 2^32 + bl) = ah * bh * 2^64 + (ah * bl + al * bh) * 2^32 + al * bl := by
  grind

theorem mulhu64_spec (a b : BitVec 64) : (mulhu64 a b).toNat = a.toNat * b.toNat / 2^64 := by
  have low : ∀ x : Nat, x % 2^32 % 2^64 = x % 2^32 := by intro x; omega
  -- every operation on a u64 as the operation on numbers, then mod 2^64
  simp only [mulhu64, BitVec.toNat_add, BitVec.toNat_mul, BitVec.toNat_ushiftRight, BitVec.toNat_shiftLeft,
    BitVec.toNat_setWidth, bit_toNat, BitVec.ult, Nat.shiftRight_eq_div_pow, Nat.shiftLeft_eq, decide_eq_true_eq, low]
  have hA := a.isLt
  have hB := b.isLt
  generalize a.toNat = A at *
  generalize b.toNat = B at *
  -- the four partial products are below 2^64 ...
  have h0 : A % 2^32 * (B % 2^32) ≤ (2^32 - 1) * (2^32 - 1) := Nat.mul_le_mul (by omega) (by omega)
  have h1 : A / 2^32 * (B % 2^32) ≤ (2^32 - 1) * (2^32 - 1) := Nat.mul_le_mul (by omega) (by omega)
  have h2 : A % 2^32 * (B / 2^32) ≤ (2^32 - 1) * (2^32 - 1) := Nat.mul_le_mul (by omega) (by omega)
  have h3 : A / 2^32 * (B / 2^32) ≤ (2^32 - 1) * (2^32 - 1) := Nat.mul_le_mul (by omega) (by omega)
  -- ... and the product is their sum, each at its place
  have key : A * B = A / 2^32 * (B / 2^32) * 2^64 + (A / 2^32 * (B % 2^32) + A % 2^32 * (B / 2^32)) * 2^32
      + A % 2^32 * (B % 2^32) := by
    have eA : A / 2^32 * 2^32 + A % 2^32 = A := Nat.div_add_mod' A (2^32)
    have eB : B / 2^32 * 2^32 + B % 2^32 = B := Nat.div_add_mod' B (2^32)
    have e := expand (A / 2^32) (A % 2^32) (B / 2^32) (B % 2^32)
    rw [eA, eB] at e
    exact e
  rw [key]
  -- what is left is linear in the four products
  generalize A % 2^32 * (B % 2^32) = p0 at *
  generalize A / 2^32 * (B % 2^32) = p1 at *
  generalize A % 2^32 * (B / 2^32) = p2 at *
  generalize A / 2^32 * (B / 2^32) = p3 at *
  split <;> split <;> omega

end Pisco

/- What each rests on. `bv_decide` adds one axiom per use: Lean's kernel trusts that the compiled checker of the SAT
solver's certificate said yes. The integer proof rests on Lean's three usual axioms only. -/
#print axioms Pisco.arith64
#print axioms Pisco.lazySub64
#print axioms Pisco.rol8_cf
#print axioms Pisco.mulhu64_spec
