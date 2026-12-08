(* SPDX-License-Identifier: GPL-2.0-or-later

   The facts of ../lean/Pisco.lean again, in Rocq 9.3 with its standard library only (tools/proofs/run.sh rocq), to
   compare the two provers on the same ground (docs/research/formal-verification.md):

   1. The lifter's comparisons after `cmp` (Lazy::cond) are the manual's conditions, for every width at once: a
      register is an integer below 2M, and M is any positive number. Linear arithmetic (`lia`) does it.
   2. rt/cpu.h's overflow formula for an addition, ((a ^ r) & (b ^ r)) >> MSB, at 8 bits: by running all 65,536
      cases. Rocq's distribution has no bit-blasting tactic, so 64 bits want a library or a proof bit by bit.
   3. mulhu64 of rt/cpu.h is the high half of the product: the same argument as in Lean.

   The C is transcribed by hand here, as in the Lean file. *)
From Stdlib Require Import ZArith Lia Bool List.
Open Scope Z_scope.
(* `lia` takes a division or a remainder by a number as its quotient and remainder *)
Ltac Zify.zify_post_hook ::= Z.to_euclidean_division_equations.

(** * 1. The conditions after a subtraction, at every width *)

Section Width.
Variable M : Z.   (* half the modulus: 2^7, 2^15, 2^31, 2^63, or any other positive number *)
Hypothesis HM : 0 < M.

(* the manual: CF is the borrow, OF says the signed difference does not fit, SF and ZF are read off the result *)
Definition wrap (x : Z) : Z := x mod (2 * M).
Definition signed (a : Z) : Z := if a <? M then a else a - 2 * M.
Definition fits (x : Z) : bool := (- M <=? x) && (x <? M).
Definition sub_cf (a b : Z) : bool := a - b <? 0.
Definition sub_of (a b : Z) : bool := negb (fits (signed a - signed b)).
Definition sub_sf (a b : Z) : bool := M <=? wrap (a - b).
Definition sub_zf (a b : Z) : bool := wrap (a - b) =? 0.

Lemma wrap_sub a b : 0 <= a < 2 * M -> 0 <= b < 2 * M ->
  wrap (a - b) = if a <? b then a - b + 2 * M else a - b.
Proof.
  intros Ha Hb. unfold wrap. destruct (Z.ltb_spec a b); symmetry.
  - apply Z.mod_unique with (q := -1); lia.
  - apply Z.mod_unique with (q := 0); lia.
Qed.

Ltac flags := intros; unfold sub_cf, sub_of, sub_sf, sub_zf, fits, signed; rewrite ?wrap_sub by assumption;
  repeat match goal with |- context [?x <? ?y] => destruct (Z.ltb_spec x y) | |- context [?x <=? ?y] => destruct (Z.leb_spec x y)
                       | |- context [?x =? ?y] => destruct (Z.eqb_spec x y) end; simpl; try reflexivity; try lia.

Theorem lazy_e a b : 0 <= a < 2 * M -> 0 <= b < 2 * M -> sub_zf a b = (a =? b).
Proof. flags. Qed.
Theorem lazy_b a b : 0 <= a < 2 * M -> 0 <= b < 2 * M -> sub_cf a b = (a <? b).
Proof. flags. Qed.
Theorem lazy_be a b : 0 <= a < 2 * M -> 0 <= b < 2 * M -> sub_cf a b || sub_zf a b = (a <=? b).
Proof. flags. Qed.
Theorem lazy_l a b : 0 <= a < 2 * M -> 0 <= b < 2 * M -> xorb (sub_sf a b) (sub_of a b) = (signed a <? signed b).
Proof. flags. Qed.
Theorem lazy_le a b : 0 <= a < 2 * M -> 0 <= b < 2 * M ->
  sub_zf a b || xorb (sub_sf a b) (sub_of a b) = (signed a <=? signed b).
Proof. flags. Qed.
End Width.

(** * 2. A formula on bits, at 8 bits, by running every case *)

Definition add_of_c (a b : Z) : bool := let r := (a + b) mod 256 in Z.testbit (Z.land (Z.lxor a r) (Z.lxor b r)) 7.
Definition add_of_manual (a b : Z) : bool := negb (fits 128 (signed 128 a + signed 128 b)).
Definition all256 (p : Z -> bool) : bool := forallb p (map Z.of_nat (seq 0 256)).

Theorem add_of_8 : all256 (fun a => all256 (fun b => Bool.eqb (add_of_c a b) (add_of_manual a b))) = true.
Proof. vm_compute. reflexivity. Qed.

(** * 3. mulhu64: each C operation on a u64 is the operation on integers, then mod 2^64 *)

Definition W32 := 4294967296.
Definition W64 := 18446744073709551616.

Definition mulhu (a b : Z) : Z :=
  let al := a mod W32 in let ah := a / W32 in let bl := b mod W32 in let bh := b / W32 in
  let lo := (al * bl) mod W64 in let m := (ah * bl) mod W64 in let n := (al * bh) mod W64 in
  let mid := (m + n) mod W64 in
  let c1 := if mid <? m then 1 else 0 in
  let mid2 := (mid + lo / W32) mod W64 in
  let c2 := if mid2 <? mid then 1 else 0 in
  ((ah * bh) mod W64 + mid2 / W32 + ((c1 + c2) * W32) mod W64) mod W64.

Theorem mulhu_spec a b : 0 <= a < W64 -> 0 <= b < W64 -> mulhu a b = a * b / W64.
Proof.
  intros Ha Hb. unfold mulhu.
  assert (Hal : 0 <= a mod W32 < W32) by (apply Z.mod_pos_bound; reflexivity).
  assert (Hbl : 0 <= b mod W32 < W32) by (apply Z.mod_pos_bound; reflexivity).
  assert (Hah : 0 <= a / W32 < W32) by (unfold W32, W64 in *; lia).
  assert (Hbh : 0 <= b / W32 < W32) by (unfold W32, W64 in *; lia).
  assert (Ea : a = a / W32 * W32 + a mod W32) by (unfold W32; lia).
  assert (Eb : b = b / W32 * W32 + b mod W32) by (unfold W32; lia).
  set (al := a mod W32) in *. set (ah := a / W32) in *. set (bl := b mod W32) in *. set (bh := b / W32) in *.
  assert (H0 : 0 <= al * bl <= (W32 - 1) * (W32 - 1)) by (split; [apply Z.mul_nonneg_nonneg | apply Z.mul_le_mono_nonneg]; lia).
  assert (H1 : 0 <= ah * bl <= (W32 - 1) * (W32 - 1)) by (split; [apply Z.mul_nonneg_nonneg | apply Z.mul_le_mono_nonneg]; lia).
  assert (H2 : 0 <= al * bh <= (W32 - 1) * (W32 - 1)) by (split; [apply Z.mul_nonneg_nonneg | apply Z.mul_le_mono_nonneg]; lia).
  assert (H3 : 0 <= ah * bh <= (W32 - 1) * (W32 - 1)) by (split; [apply Z.mul_nonneg_nonneg | apply Z.mul_le_mono_nonneg]; lia).
  assert (Key : a * b = ah * bh * W64 + (ah * bl + al * bh) * W32 + al * bl).
  { rewrite Ea, Eb at 1. unfold W64, W32. ring. }
  rewrite Key.
  generalize dependent (al * bl). generalize dependent (ah * bl). generalize dependent (al * bh). generalize dependent (ah * bh).
  intros p3 H3 p2 H2 p1 H1 p0 H0 _. clear Ea Eb Hal Hbl Hah Hbh Ha Hb.
  rewrite (Z.mod_small p0), (Z.mod_small p1), (Z.mod_small p2), (Z.mod_small p3) by (unfold W32, W64 in *; lia).
  unfold W32, W64 in *.
  repeat match goal with |- context [?x <? ?y] => destruct (Z.ltb_spec x y) end; lia.
Qed.

(* what the three rest on: nothing but Rocq's own logic *)
Print Assumptions lazy_le.
Print Assumptions add_of_8.
Print Assumptions mulhu_spec.
